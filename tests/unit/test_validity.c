/*
 * The knowledge layer, first slice (src/world/validity.c; docs/world.md, "Validity limits"):
 *
 *   - model cards: every module kind that runs in the world (and the scene's FDTD solver) has
 *     assumptions, standards, evidence and at least one limit with its measure, range,
 *     alternative and source; limit ids are unique;
 *   - every limit that HEM checks triggers on a fixture just outside it (about 5 to 20 % past
 *     the bound) and not on the same fixture just inside, with the limit named, the value and
 *     bound, and the alternative: lumped ports against the wavelength, an unresolved skin depth,
 *     the Debye length and the plasma period of a plasma, cells per sound and shear wavelength,
 *     the linear-acoustics amplitude and the Mach number before a run; strain and yield, the
 *     Mach number and the Boussinesq range of a flow, boiling and property tables from a world's
 *     fields after steps.
 */
#include "hem_test.h"

#include "hem/hem.h"
#include "hem/world.h"
#include "world/modules.h"
#include "world/validity.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QE   1.602176634e-19
#define ME   9.1093837015e-31
#define R_GA 8.314462618

static double air_c(double T) {
    return sqrt(1.4 * R_GA * T / 0.0289647);
}

static void test_cards(void) {
    int limits = 0;
    for (int k = 0; k < hem_module_kind_count(); ++k) {
        const HemModuleKind *mk = hem_module_kind_at(k);
        if (strcmp(mk->kind, "source") == 0 || strcmp(mk->kind, "relaxation") == 0) {
            continue; /* reference modules with exact solutions: no physics assumptions */
        }
        if (!hem_model_card_find(mk->kind)) {
            printf("  module kind %s has no model card\n", mk->kind);
        }
        CHECK(hem_model_card_find(mk->kind) != NULL);
    }
    CHECK(hem_model_card_find("fdtd") != NULL);
    for (int i = 0; i < hem_model_card_count(); ++i) {
        const HemModelCard *c = hem_model_card_at(i);
        CHECK(c->title[0] && c->assumptions[0] && c->standards[0] && c->evidence[0]);
        CHECK(c->nlimits >= 1);
        for (int k = 0; k < c->nlimits; ++k) {
            const HemValidityLimit *l = &c->limits[k];
            CHECK(l->id[0] && l->measure[0] && l->holds[0] && l->alternative[0] && l->source[0]);
            CHECK(hem_validity_limit_find(l->id) != NULL);
            ++limits;
        }
    }
    printf("  %d model cards, %d limits\n", hem_model_card_count(), limits);
}

/* ------------------------------------------------------------------ helpers */

static int count_limit(const HemValidityReport *r, const char *limit) {
    int n = 0;
    for (int i = 0; i < r->n; ++i) {
        n += strcmp(r->items[i].limit, limit) == 0;
    }
    return n;
}

static void show(const char *label, const HemValidityReport *r) {
    for (int i = 0; i < r->n; ++i) {
        const HemValidityWarning *w = &r->items[i];
        printf("  %s: %s (%.4g against %.4g) %s Alternative: %s\n", label, w->limit, w->value,
               w->bound, w->text, w->alternative);
        CHECK(w->text[0] && w->alternative[0]);
    }
}

/* The scene's warnings for `limit`: one when `outside`, none when inside. */
static void scene_case(const char *label, const char *json, const char *limit, int outside) {
    HemScene s;
    char err[1024] = "";
    if (hem_scene_parse_json(json, &s, err, sizeof err) != 0) {
        printf("  %s: scene refused: %s\n", label, err);
        CHECK(0);
        return;
    }
    HemValidityReport r;
    hem_validity_scene(&s, &r);
    show(label, &r);
    const int n = count_limit(&r, limit);
    if ((n > 0) != outside) {
        printf("  %s: %s expected %s, got %d warnings\n", label, limit,
               outside ? "a warning" : "none", n);
    }
    CHECK((n > 0) == outside);
    CHECK(r.n == n); /* and nothing else */
    hem_scene_free(&s);
}

/* ------------------------------------------------------------------ before a run */

static void test_em(void) {
    char json[4096];
    /* a lumped port of length L, highest frequency 1 GHz (a sine source) */
    const double lambda = HEM_C0 / 1e9;
    for (int out = 0; out < 2; ++out) {
        const double len = (out ? 1.05 : 0.95) * 0.1 * lambda;
        snprintf(json, sizeof json,
                 "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.05,\"cell\":0.002},"
                 "\"time\":{\"steps\":10},"
                 "\"ports\":[{\"name\":\"A\",\"direction\":\"z\",\"min\":[0.01,0.01,0.005],"
                 "\"max\":[0.01,0.014,%.9g],\"impedance\":50,\"excite\":true,"
                 "\"waveform\":{\"type\":\"sine\",\"f0\":1e9}}]}",
                 0.005 + len);
        scene_case(out ? "port just too long" : "port just short enough", json, "em.lumped_port",
                   out);
    }
    /* a good conductor whose skin depth is the cell at the edge */
    const double cell = 0.001, w = 2.0 * 3.14159265358979323846 * 1e9;
    const double sig_c = 2.0 / (w * HEM_MU0 * cell * cell);
    for (int out = 0; out < 2; ++out) {
        snprintf(json, sizeof json,
                 "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.03,\"cell\":%g},"
                 "\"time\":{\"steps\":10},\"materials\":[{\"name\":\"m\",\"eps_r\":1,\"sigma\":"
                 "%.9g}],\"objects\":[{\"name\":\"plate\",\"type\":\"box\",\"material\":\"m\","
                 "\"min\":[0.01,0.01,0.01],\"max\":[0.02,0.02,0.012]}],"
                 "\"sources\":[{\"name\":\"d\",\"type\":\"current\",\"component\":\"Ez\","
                 "\"position\":[0.005,0.015,0.015],\"waveform\":{\"type\":\"sine\",\"f0\":1e9}}]}",
                 cell, (out ? 1.2 : 0.8) * sig_c);
        scene_case(out ? "skin depth below the cell" : "skin depth above the cell", json,
                   "em.skin_depth", out);
    }
}

static void test_pic(void) {
    char json[4096];
    const double cell = 0.001;
    /* Debye length at the cell for a 1 eV plasma */
    const double n_c = HEM_EPS0 * 1.0 / (cell * cell * QE);
    for (int out = 0; out < 2; ++out) {
        snprintf(json, sizeof json,
                 "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":%g},\"time\":"
                 "{\"steps\":10},\"species\":[{\"name\":\"e\",\"preset\":\"electron\"}],"
                 "\"particle_sources\":[{\"name\":\"pl\",\"type\":\"plasma\",\"species\":\"e\","
                 "\"box\":{\"min\":0,\"max\":0.01},\"density\":%.9g,\"temperature_ev\":1}]}",
                 cell, (out ? 1.2 : 0.8) * n_c);
        scene_case(out ? "Debye length below the cell" : "Debye length above the cell", json,
                   "pic.debye_length", out);
    }
    /* plasma frequency x time step at 0.2, a cold plasma */
    HemScene s;
    char err[512];
    snprintf(json, sizeof json,
             "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":%g},\"time\":"
             "{\"steps\":10}}",
             cell);
    CHECK(hem_scene_parse_json(json, &s, err, sizeof err) == 0);
    const double dt = hem_scene_dt(&s);
    hem_scene_free(&s);
    const double wp = 0.2 / dt;
    const double n_p = wp * wp * HEM_EPS0 * ME / (QE * QE);
    for (int out = 0; out < 2; ++out) {
        snprintf(json, sizeof json,
                 "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":%g},\"time\":"
                 "{\"steps\":10},\"species\":[{\"name\":\"e\",\"preset\":\"electron\"}],"
                 "\"particle_sources\":[{\"name\":\"pl\",\"type\":\"plasma\",\"species\":\"e\","
                 "\"box\":{\"min\":0,\"max\":0.01},\"density\":%.9g}]}",
                 cell, (out ? 1.2 : 0.8) * n_p);
        scene_case(out ? "plasma period too coarse" : "plasma period resolved", json,
                   "pic.plasma_period", out);
    }
}

/* A 6 cm room of air with a 2 cm aluminium block; `physics` the modules. */
static void room(char *buf, size_t size, const char *physics) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"room\","
             "\"domain\":{\"min\":0,\"max\":0.06,\"cell\":0.004},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"al\",\"thermal\":{\"density\":2700,\"conductivity\":{"
             "\"T\":[250,400],\"value\":[230,240]},\"heat_capacity\":900},\"mechanical\":{"
             "\"youngs_modulus\":7e10,\"poisson_ratio\":0.33,\"thermal_expansion\":2.3e-5,"
             "\"yield_strength\":2.7e8},\"phase_change\":{\"melting_point\":933,"
             "\"latent_fusion\":3.97e5,\"boiling_point\":600}}],"
             "\"objects\":[{\"name\":\"blk\",\"type\":\"box\",\"material\":\"al\","
             "\"min\":[0.02,0.02,0.02],\"max\":[0.04,0.04,0.04]}],"
             "\"environment\":{\"ambient\":{\"pressure\":101325,\"temperature\":293.15}},"
             "\"regions\":[{\"name\":\"b\",\"min\":[0.02,0.02,0.02],\"max\":[0.04,0.04,0.04],"
             "\"cell\":0.004},{\"name\":\"r\",\"min\":0,\"max\":0.06,\"cell\":0.004}],"
             "\"physics\":[%s]}",
             physics);
}

static void test_modules(void) {
    char json[8192], phys[1024];
    const double c = air_c(293.15);
    /* cells per sound wavelength */
    const double f_ac = c / (10.0 * 0.004);
    for (int out = 0; out < 2; ++out) {
        snprintf(phys, sizeof phys,
                 "{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"r\",\"sources\":[{\"kind\":"
                 "\"monopole\",\"position\":[0.01,0.01,0.01],\"frequency\":%.9g}]}",
                 (out ? 1.05 : 0.95) * f_ac);
        room(json, sizeof json, phys);
        scene_case(out ? "sound wavelength under 10 cells" : "sound wavelength over 10 cells", json,
                   "acoustics.cells_per_wavelength", out);
    }
    /* linear acoustics: a pressure source at 1 % of rho c^2 */
    const double rho = 101325.0 * 0.0289647 / (R_GA * 293.15);
    for (int out = 0; out < 2; ++out) {
        snprintf(phys, sizeof phys,
                 "{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"r\",\"sources\":[{\"kind\":"
                 "\"pressure\",\"position\":[0.01,0.01,0.01],\"frequency\":100,\"pressure\":"
                 "%.9g}]}",
                 (out ? 1.1 : 0.9) * 0.01 * rho * c * c);
        room(json, sizeof json, phys);
        scene_case(out ? "source past linear acoustics" : "source within linear acoustics", json,
                   "acoustics.linear", out);
    }
    /* cells per shear wavelength in the block */
    const double cs = sqrt(7e10 / (2.0 * 1.33 * 2700.0));
    const double f_s = cs / (10.0 * 0.004);
    for (int out = 0; out < 2; ++out) {
        snprintf(phys, sizeof phys,
                 "{\"name\":\"st\",\"kind\":\"struct\",\"region\":\"b\",\"sources\":[{\"kind\":"
                 "\"force\",\"position\":[0.03,0.03,0.03],\"frequency\":%.9g}]}",
                 (out ? 1.05 : 0.95) * f_s);
        room(json, sizeof json, phys);
        scene_case(out ? "shear wavelength under 10 cells" : "shear wavelength over 10 cells", json,
                   "struct.cells_per_wavelength", out);
    }
    /* Mach number of the flow the scene sets */
    for (int out = 0; out < 2; ++out) {
        snprintf(phys, sizeof phys,
                 "{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"r\",\"velocity_scale\":%.9g}",
                 (out ? 1.05 : 0.95) * 0.3 * c);
        room(json, sizeof json, phys);
        scene_case(out ? "flow above Mach 0.3" : "flow below Mach 0.3", json, "fluid.low_mach",
                   out);
    }
}

/* ------------------------------------------------------------------ after steps */

static HemWorld *build(const char *json, HemScene *s) {
    char err[1024] = "";
    if (hem_scene_parse_json(json, s, err, sizeof err) != 0) {
        printf("  scene refused: %s\n", err);
        CHECK(0);
        return NULL;
    }
    HemWorld *w = hem_world_from_scene(s, err, sizeof err);
    if (!w) {
        printf("  world refused: %s\n", err);
        hem_scene_free(s);
    }
    CHECK(w != NULL);
    return w;
}

static void fill(HemWorld *w, const char *field, int comp, double v) {
    const int f = hem_world_find_field(w, field);
    HemFieldInfo fi;
    memset(&fi, 0, sizeof fi);
    CHECK(f >= 0 && hem_world_field_info(w, f, &fi) == 0);
    if (f < 0 || fi.components < 1) {
        return;
    }
    float *d = hem_world_field_data(w, f);
    const size_t per = fi.values / (size_t)fi.components;
    for (int m = 0; m < fi.components; ++m) {
        for (size_t q = 0; q < per; ++q) {
            d[(size_t)m * per + q] = (float)(comp < 0 || comp == m ? v : 0.0);
        }
    }
}

/* Build the world, set fields, and check which limits warn after steps. */
typedef struct Set {
    const char *field;
    int comp;
    double value;
} Set;

static void world_case(const char *label, const char *physics, const Set *sets, int nsets,
                       const char *const *want, int nwant) {
    char json[8192];
    room(json, sizeof json, physics);
    HemScene s;
    HemWorld *w = build(json, &s);
    if (!w) {
        return;
    }
    for (int i = 0; i < nsets; ++i) {
        fill(w, sets[i].field, sets[i].comp, sets[i].value);
    }
    HemValidityReport r;
    memset(&r, 0, sizeof r);
    hem_validity_world(&s, w, &r);
    show(label, &r);
    CHECK(r.n == nwant);
    for (int i = 0; i < nwant; ++i) {
        CHECK(count_limit(&r, want[i]) == 1);
    }
    for (int i = 0; i < r.n; ++i) {
        CHECK(r.items[i].after_run == 1);
    }
    hem_world_destroy(w);
    hem_scene_free(&s);
}

static void test_after_steps(void) {
    const char *st = "{\"name\":\"st\",\"kind\":\"struct\",\"region\":\"b\",\"device\":\"cpu\","
                     "\"analysis\":\"static\",\"background\":\"al\",\"boundaries\":[{\"where\":"
                     "\"zmin\",\"type\":\"fixed\"}]}";
    const char *strain[] = {"struct.small_strain"}, *yield[] = {"struct.yield"};
    Set in[] = {{"st.von_mises", 0, 0.0095 * 7e10}, {"st.yield_ratio", 0, 0.95}};
    world_case("strain and stress inside", st, in, 2, NULL, 0);
    Set s_out[] = {{"st.von_mises", 0, 0.0105 * 7e10}, {"st.yield_ratio", 0, 0.95}};
    world_case("strain past 0.01", st, s_out, 2, strain, 1);
    Set y_out[] = {{"st.von_mises", 0, 0.0095 * 7e10}, {"st.yield_ratio", 0, 1.05}};
    world_case("past the yield strength", st, y_out, 2, yield, 1);

    const char *heat = "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"b\",\"device\":\"cpu\","
                       "\"background\":\"al\"}";
    const char *tab[] = {"heat.property_range"}, *boil[] = {"heat.boiling", "heat.property_range"};
    Set t_in[] = {{"heat.T", 0, 390.0}};
    world_case("temperature inside the tables", heat, t_in, 1, NULL, 0);
    Set t_tab[] = {{"heat.T", 0, 410.0}};
    world_case("temperature past the conductivity table", heat, t_tab, 1, tab, 1);
    Set t_boil[] = {{"heat.T", 0, 610.0}};
    world_case("temperature past boiling", heat, t_boil, 1, boil, 2);

    const char *fl = "{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"r\",\"device\":\"cpu\","
                     "\"thermal\":\"boussinesq\",\"velocity_scale\":0.05}";
    const double c = air_c(293.15);
    const char *mach[] = {"fluid.low_mach"}, *bous[] = {"fluid.boussinesq"};
    Set f_in[] = {{"fl.u", 0, 0.29 * c}, {"fl.T", 0, 293.15 * 1.09}};
    world_case("flow inside its limits", fl, f_in, 2, NULL, 0);
    Set f_mach[] = {{"fl.u", 0, 0.31 * c}, {"fl.T", 0, 293.15 * 1.09}};
    world_case("flow past Mach 0.3", fl, f_mach, 2, mach, 1);
    Set f_bous[] = {{"fl.u", 0, 0.29 * c}, {"fl.T", 0, 293.15 * 1.11}};
    world_case("flow past the Boussinesq range", fl, f_bous, 2, bous, 1);
}

int main(void) {
    RUN_TEST(test_cards);
    RUN_TEST(test_em);
    RUN_TEST(test_pic);
    RUN_TEST(test_modules);
    RUN_TEST(test_after_steps);
    return TEST_EXIT();
}
