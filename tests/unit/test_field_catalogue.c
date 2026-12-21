/*
 * The field catalogue (src/world/quantities.c, docs/world.md "Field catalogue"):
 *
 *   - the catalogue itself: unique ids, units that parse, ports that name known kinds and
 *     quantities, no two ports of a kind for one quantity in one direction;
 *   - every field the built-in modules declare, in worlds that switch on their optional fields
 *     (temperature-dependent EM, conjugate and Boussinesq flow with scalars, static structures
 *     with coupled temperature and gravity, acoustics with c(T), rigid bodies with gravity,
 *     particles, the reference modules), has a port whose quantity's unit has the same
 *     dimensions and whose component count matches;
 *   - coupling ends and field reads written with quantity names ("heat.temperature",
 *     "em.heat_source_density") resolve to the modules' own fields, in the right direction.
 */
#include "hem_test.h"

#include "hem/hem.h"
#include "hem/world.h"
#include "world/modules.h"
#include "world/quantities.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static void test_catalogue(void) {
    const int nq = hem_quantity_count();
    CHECK(nq >= 25);
    for (int i = 0; i < nq; ++i) {
        const HemQuantity *q = hem_quantity_at(i);
        int dims[7];
        CHECK(q->id && q->id[0] && q->title && q->title[0] && q->symbol && q->standard);
        if (q->unit[0]) {
            CHECK(hem_unit_parse(q->unit, dims) == 0);
            CHECK(q->components == 1 || q->components == 3 || q->components == 6);
        }
        for (int j = 0; j < i; ++j) {
            CHECK(strcmp(hem_quantity_at(j)->id, q->id) != 0);
        }
        CHECK(hem_quantity_find(q->id) == q);
        /* power densities are what the coupler counts energy for */
        CHECK(q->power == (q->unit[0] && hem_unit_compatible(q->unit, "W/m^3")));
    }
    CHECK(hem_quantity_find("nothing") == NULL);
    const int np = hem_field_port_count();
    for (int i = 0; i < np; ++i) {
        const HemFieldPort *p = hem_field_port_at(i);
        CHECK(hem_module_kind_find(p->kind) != NULL);
        CHECK(hem_quantity_find(p->quantity) != NULL);
        CHECK(p->when && p->when[0]);
        for (int j = 0; j < i; ++j) {
            const HemFieldPort *o = hem_field_port_at(j);
            if (strcmp(o->kind, p->kind) != 0 || o->provided != p->provided) {
                continue;
            }
            CHECK(strcmp(o->field, p->field) != 0);
            /* one field per quantity and direction, so a quantity name resolves uniquely */
            if (strcmp(o->field, "*") != 0 && strcmp(p->field, "*") != 0) {
                if (strcmp(o->quantity, p->quantity) == 0) {
                    printf("  %s: %s and %s both %s %s\n", p->kind, o->field, p->field,
                           p->provided ? "publish" : "need", p->quantity);
                }
                CHECK(strcmp(o->quantity, p->quantity) != 0);
            }
        }
    }
    /* every module kind that runs in the world has ports */
    for (int k = 0; k < hem_module_kind_count(); ++k) {
        const HemModuleKind *mk = hem_module_kind_at(k);
        int n = 0;
        for (int i = 0; i < np; ++i) {
            n += strcmp(hem_field_port_at(i)->kind, mk->kind) == 0;
        }
        if (!n) {
            printf("  kind %s has no ports\n", mk->kind);
        }
        CHECK(n > 0);
    }
    CHECK(strcmp(hem_field_port_resolve("heat", "temperature", 1), "T") == 0);
    CHECK(strcmp(hem_field_port_resolve("fluid", "temperature", 0), "wall_temperature") == 0);
    CHECK(strcmp(hem_field_port_resolve("fluid", "temperature", -1), "T") == 0);
    CHECK(strcmp(hem_field_port_resolve("em", "heat_source_density", -1), "loss_density") == 0);
    CHECK(hem_field_port_resolve("heat", "stress", -1) == NULL);
    CHECK(hem_field_port_resolve("heat", "T", -1) == NULL); /* not a quantity: no alias */
}

static HemWorld *build(const char *json) {
    char err[1024] = "";
    HemScene s;
    if (hem_scene_parse_json(json, &s, err, sizeof err) != 0) {
        printf("  scene refused: %s\n", err);
        CHECK(0);
        return NULL;
    }
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    if (!w) {
        printf("  world refused: %s\n", err);
    }
    CHECK(w != NULL);
    return w;
}

/* Every field of a built world maps to a catalogue quantity with matching unit and components. */
static int check_fields(HemWorld *w, const char *label) {
    int checked = 0;
    for (int f = 0; f < hem_world_field_count(w); ++f) {
        HemFieldInfo fi;
        CHECK(hem_world_field_info(w, f, &fi) == 0);
        const char *qid = hem_world_field_quantity(w, f);
        const HemQuantity *q = hem_quantity_find(qid);
        if (!q) {
            printf("  %s: %s (%s) has no catalogue quantity\n", label, fi.name, fi.unit);
            CHECK(0);
            continue;
        }
        if (q->unit[0] && !hem_unit_compatible(q->unit, fi.unit)) {
            printf("  %s: %s is in %s, its quantity %s in %s\n", label, fi.name, fi.unit, q->id,
                   q->unit);
            CHECK(0);
        }
        if (q->components && q->components != fi.components) {
            printf("  %s: %s has %d components, %s has %d\n", label, fi.name, fi.components, q->id,
                   q->components);
            CHECK(0);
        }
        ++checked;
    }
    printf("  %s: %d fields, each with its quantity, unit and components\n", label, checked);
    return checked;
}

static int has_field(HemWorld *w, const char *name, const char *quantity) {
    const int f = hem_world_find_field(w, name);
    return f >= 0 && strcmp(hem_world_field_quantity(w, f), quantity) == 0;
}

/* Thermal hub: heat feeds EM (temperature-dependent material), static structures, acoustics
 * and a conjugate flow; EM feeds heat. Every coupling end is written by quantity. */
static const char k_hub[] =
    "{\"schema_version\":2,\"name\":\"hub\",\"domain\":{\"min\":0,\"max\":0.04,\"cell\":0.004},"
    "\"time\":{\"steps\":1},"
    "\"materials\":[{\"name\":\"al\",\"eps_r\":4,\"sigma\":0.1,\"thermal\":{\"density\":2700,"
    "\"conductivity\":200,\"heat_capacity\":900},\"mechanical\":{\"youngs_modulus\":7e10,"
    "\"poisson_ratio\":0.33,\"thermal_expansion\":2.3e-5},\"acoustic\":{\"sound_speed\":"
    "6000}}],"
    "\"objects\":[{\"name\":\"blk\",\"type\":\"box\",\"material\":\"al\",\"min\":[0.012,0.012,"
    "0.012],\"max\":[0.028,0.028,0.028]}],"
    "\"sources\":[{\"name\":\"s\",\"type\":\"current\",\"component\":\"Ez\",\"position\":[0.006,"
    "0.02,0.02],\"waveform\":{\"type\":\"sine\",\"f0\":1e9,\"amplitude\":1}}],"
    "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[0,0,-9.8]},\"ambient\":{"
    "\"pressure\":101325,\"temperature\":293.15}},"
    "\"world\":{\"window\":0.01},"
    "\"regions\":[{\"name\":\"b\",\"min\":[0.012,0.012,0.012],\"max\":[0.028,0.028,0.028],"
    "\"cell\":0.004},{\"name\":\"room\",\"min\":0,\"max\":0.04,\"cell\":0.004}],"
    "\"physics\":[{\"name\":\"em\",\"kind\":\"em\",\"device\":\"cpu\",\"dependence\":[{"
    "\"material\":\"al\",\"eps_r\":{\"T\":[300,400],\"value\":[4,5]}}]},"
    "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"b\",\"device\":\"cpu\",\"background\":"
    "\"al\"},"
    "{\"name\":\"st\",\"kind\":\"struct\",\"region\":\"b\",\"device\":\"cpu\",\"analysis\":"
    "\"static\",\"gravity\":\"environment\",\"boundaries\":[{\"where\":\"zmin\",\"type\":"
    "\"fixed\"}]},"
    "{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"room\",\"device\":\"cpu\"},"
    "{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"room\",\"device\":\"cpu\",\"velocity_scale\":"
    "0.05,\"thermal\":"
    "\"boussinesq\",\"scalars\":[{\"name\":\"smoke\",\"unit\":\"1\"},{\"name\":\"co2\","
    "\"unit\":\"mol/m^3\"}],\"boundaries\":[{\"where\":\"surface\",\"type\":\"wall\","
    "\"thermal\":\"coupled\"}]}],"
    "\"couplings\":[{\"from\":\"em.heat_source_density\",\"to\":\"heat.heat_source_density\","
    "\"kind\":\"time_averaged\",\"transfer\":\"conservative\"},"
    "{\"from\":\"heat.temperature\",\"to\":\"em.temperature\"},"
    "{\"from\":\"heat.temperature\",\"to\":\"st.temperature\"},"
    "{\"from\":\"heat.temperature\",\"to\":\"ac.temperature\"},"
    "{\"from\":\"heat.temperature\",\"to\":\"fl.temperature\"}]}";

static void test_hub(void) {
    HemWorld *w = build(k_hub);
    if (!w) {
        return;
    }
    CHECK(check_fields(w, "thermal hub") >= 25);
    /* quantity names and the modules' own names find the same fields */
    CHECK(hem_world_find_field(w, "heat.temperature") == hem_world_find_field(w, "heat.T"));
    CHECK(hem_world_find_field(w, "em.heat_source_density") ==
          hem_world_find_field(w, "em.loss_density"));
    CHECK(hem_world_find_field(w, "fl.temperature") == hem_world_find_field(w, "fl.T"));
    CHECK(hem_world_find_field(w, "st.displacement") == hem_world_find_field(w, "st.u"));
    CHECK(hem_world_find_field(w, "fl.velocity") == hem_world_find_field(w, "fl.u"));
    CHECK(hem_world_find_field(w, "heat.stress") < 0);
    CHECK(has_field(w, "em.e_rms", "electric_field_rms"));
    CHECK(has_field(w, "em.j_rms", "current_density_rms"));
    CHECK(has_field(w, "em.temperature", "temperature"));
    CHECK(has_field(w, "heat.source", "heat_source_density"));
    CHECK(has_field(w, "fl.wall_temperature", "temperature"));
    CHECK(has_field(w, "fl.smoke", "mass_fraction"));
    CHECK(has_field(w, "fl.co2", "amount_concentration"));
    CHECK(has_field(w, "st.stress", "stress"));
    CHECK(has_field(w, "st.gravity", "acceleration"));
    CHECK(has_field(w, "ac.temperature", "temperature"));
    CHECK(has_field(w, "fl.lighthill", "aeroacoustic_source"));
    hem_world_destroy(w);
}

/* The remaining kinds: rigid bodies, particles and the reference modules. */
static const char k_rigid[] =
    "{\"schema_version\":2,\"name\":\"swing\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
    "\"time\":{\"steps\":1},\"materials\":[{\"name\":\"steel\",\"eps_r\":1,\"mechanical\":{"
    "\"density\":7850}}],"
    "\"objects\":[{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"steel\",\"center\":"
    "[0.6,0,0.3],\"radius\":0.05}],"
    "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[0,0,-9.8]}},"
    "\"regions\":[{\"name\":\"r\",\"min\":[-1,-1,-1],\"max\":[1,1,1],\"cell\":0.1},"
    "{\"name\":\"fine\",\"min\":0,\"max\":0.5,\"cell\":0.1}],"
    "\"world\":{\"window\":0.05},"
    "\"physics\":[{\"name\":\"rb\",\"kind\":\"rigid\",\"region\":\"r\",\"gravity\":"
    "\"environment\",\"bodies\":[{\"entity\":\"ball\"}]},"
    "{\"name\":\"a\",\"kind\":\"source\",\"region\":\"fine\"},"
    "{\"name\":\"b\",\"kind\":\"relaxation\",\"region\":\"r\"}],"
    "\"couplings\":[{\"from\":\"a.heat_source_density\",\"to\":\"b.heat_source_density\","
    "\"transfer\":\"conservative\"}]}";

static const char k_particles[] =
    "{\"schema_version\":2,\"name\":\"anode\",\"domain\":{\"min\":0,\"max\":0.02,\"cell\":"
    "0.002},\"time\":{\"steps\":1},"
    "\"materials\":[{\"name\":\"cu\",\"pec\":true,\"thermal\":{\"density\":8960,"
    "\"conductivity\":400,\"heat_capacity\":385}}],"
    "\"objects\":[{\"name\":\"anode\",\"type\":\"box\",\"material\":\"cu\",\"min\":[0.004,"
    "0.004,0.014],\"max\":[0.016,0.016,0.02]}],"
    "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1000}],"
    "\"particle_sources\":[{\"name\":\"gun\",\"type\":\"beam\",\"species\":\"e\",\"center\":"
    "[0.01,0.01,0.004],\"radius\":0.002,\"direction\":\"+z\",\"energy_ev\":2000,\"current\":"
    "0.001}],\"particles\":{\"max\":1000,\"seed\":3},\"world\":{\"window\":1},"
    "\"regions\":[{\"name\":\"a\",\"min\":[0.004,0.004,0.014],\"max\":[0.016,0.016,0.02],"
    "\"cell\":0.002}],"
    "\"physics\":[{\"name\":\"p\",\"kind\":\"particles\",\"device\":\"cpu\"},"
    "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"a\",\"device\":\"cpu\",\"background\":"
    "\"cu\"}],"
    "\"couplings\":[{\"from\":\"p.heat_source_density\",\"to\":\"heat.source\",\"kind\":"
    "\"time_averaged\",\"transfer\":\"conservative\"}]}";

static void test_other_kinds(void) {
    HemWorld *w = build(k_rigid);
    if (w) {
        CHECK(check_fields(w, "rigid and reference") >= 6);
        CHECK(has_field(w, "rb.body_id", "body_index"));
        CHECK(has_field(w, "rb.gravity", "acceleration"));
        CHECK(has_field(w, "b.u", "energy_density"));
        CHECK(hem_world_find_field(w, "b.heat_source_density") ==
              hem_world_find_field(w, "b.source"));
        hem_world_destroy(w);
    }
    w = build(k_particles);
    if (w) {
        CHECK(check_fields(w, "particles") >= 3);
        CHECK(has_field(w, "p.wall_heat", "heat_source_density"));
        hem_world_destroy(w);
    }
}

/* A quantity the module has no port for is refused with the usual message. */
static void test_refusals(void) {
    char json[sizeof k_particles + 64];
    const char *at = strstr(k_particles, "p.heat_source_density");
    CHECK(at != NULL);
    if (!at) {
        return;
    }
    snprintf(json, sizeof json, "%.*sp.temperature%s", (int)(at - k_particles), k_particles,
             at + strlen("p.heat_source_density"));
    char err[1024] = "";
    HemScene s;
    CHECK(hem_scene_parse_json(json, &s, err, sizeof err) == 0);
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    CHECK(w == NULL);
    printf("  refused as it should be: %s\n", err);
    CHECK(strstr(err, "no module provides") != NULL);
    hem_world_destroy(w);
}

int main(void) {
    RUN_TEST(test_catalogue);
    RUN_TEST(test_hub);
    RUN_TEST(test_other_kinds);
    RUN_TEST(test_refusals);
    return TEST_EXIT();
}
