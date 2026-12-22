/*
 * The world's energy budget across every coupling (hem_world_coupling_energy,
 * hem_world_module_energy, hem_world_energy; docs/world.md, "Energy bookkeeping"), on one
 * cross-domain world:
 *
 *   electromagnetics -> heat    the absorbed power of a 2.45 GHz plane wave in a lossy slab
 *                               (time-averaged, conservative: energy)
 *   heat -> electromagnetics    the slab's temperature into its temperature-dependent
 *                               permittivity (a state: no energy)
 *   heat -> structures          the temperature into a static thermal-stress analysis (a state)
 *   source -> relaxation        a heat source into an energy store on a coarse, misaligned
 *                               grid (energy)
 *   environment -> structures   gravity (an environment fill)
 *
 * Every coupling is reported with what it carries; the energy couplings' sent and received
 * agree; each sender's emitted energy went into its couplings and each receiver took in what
 * was delivered; each receiver's stored change plus losses equals what it took in; the world's
 * unaccounted energy is below 1e-6 of what moved (the tolerance of the existing budget tests).
 * The budget's start survives a checkpoint. (A source that varies within a window shows the
 * time-averaged exchange's own quadrature error as unaccounted energy; the sources here are
 * steady within a window, so the budget closes to rounding.)
 */
#include "hem_test.h"

#include "hem/hem.h"
#include "hem/world.h"
#include "world/modules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char k_scene[] =
    "{\"schema_version\":2,\"name\":\"budget\","
    "\"domain\":{\"min\":[0,0,0],\"max\":[0.004,0.004,0.15],\"cell\":0.001},"
    "\"time\":{\"steps\":1,\"courant\":0.99},"
    "\"boundaries\":{\"x-\":\"periodic\",\"x+\":\"periodic\",\"y-\":\"periodic\","
    "\"y+\":\"periodic\",\"z-\":\"cpml\",\"z+\":\"cpml\"},\"pml\":{\"cells\":12},"
    "\"materials\":[{\"name\":\"food\",\"eps_r\":10,\"sigma\":0.5,"
    "\"thermal\":{\"density\":1000,\"conductivity\":0.5,\"heat_capacity\":3600},"
    "\"mechanical\":{\"youngs_modulus\":1e8,\"poisson_ratio\":0.3,\"thermal_expansion\":1e-4}}],"
    "\"objects\":[{\"name\":\"slab\",\"type\":\"box\",\"material\":\"food\","
    "\"min\":[0,0,0.06],\"max\":[0.004,0.004,0.08]}],"
    "\"plane_wave\":{\"direction\":\"+z\",\"polarization\":\"x\","
    "\"box\":{\"min\":[0,0,0.03],\"max\":[0.004,0.004,10]},"
    "\"waveform\":{\"type\":\"sine\",\"f0\":2.45e9,\"amplitude\":3000}},"
    "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[0,0,-9.81]}},"
    "\"world\":{\"window\":10},"
    "\"regions\":[{\"name\":\"slab\",\"min\":[0,0,0.06],\"max\":[0.004,0.004,0.08],"
    "\"cell\":0.001},{\"name\":\"fine\",\"min\":[0.1,0.1,0.1],\"max\":[0.13,0.12,0.11],"
    "\"cell\":0.002},{\"name\":\"coarse\",\"min\":[0.093,0.087,0.091],\"max\":[0.143,0.137,"
    "0.121],\"cell\":0.0071}],"
    "\"physics\":[{\"name\":\"em\",\"kind\":\"em\",\"device\":\"cpu\",\"temperature_update\":0.5,"
    "\"dependence\":[{\"material\":\"food\",\"eps_r\":{\"T\":[300,320],\"value\":[10,9]}}]},"
    "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"slab\",\"device\":\"cpu\",\"background\":"
    "\"food\",\"scheme\":\"crank_nicolson\",\"initial_temperature\":300,\"tolerance\":1e-12},"
    "{\"name\":\"st\",\"kind\":\"struct\",\"region\":\"slab\",\"device\":\"cpu\",\"analysis\":"
    "\"static\",\"background\":\"food\",\"gravity\":\"environment\",\"reference_temperature\":"
    "300,\"boundaries\":[{\"where\":\"zmin\",\"type\":\"fixed\"}]},"
    "{\"name\":\"src\",\"kind\":\"source\",\"region\":\"fine\",\"power_density\":2e5},"
    "{\"name\":\"store\",\"kind\":\"relaxation\",\"region\":\"coarse\",\"tau\":30}],"
    "\"couplings\":[{\"from\":\"em.loss_density\",\"to\":\"heat.source\",\"kind\":"
    "\"time_averaged\",\"transfer\":\"conservative\"},"
    "{\"from\":\"heat.T\",\"to\":\"em.temperature\"},"
    "{\"from\":\"heat.T\",\"to\":\"st.temperature\"},"
    "{\"from\":\"src.q\",\"to\":\"store.source\",\"kind\":\"time_averaged\",\"transfer\":"
    "\"conservative\"}]}";

static HemWorld *build(void) {
    char err[1024] = "";
    HemScene s;
    if (hem_scene_parse_json(k_scene, &s, err, sizeof err) != 0) {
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

static int module_index(HemWorld *w, const char *name) {
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        if (strcmp(hem_world_module_name(w, m), name) == 0) {
            return m;
        }
    }
    return -1;
}

static void check_budget(HemWorld *w, const char *label) {
    const int nc = hem_world_coupling_count(w);
    int energy = 0, states = 0, env = 0;
    for (int c = 0; c < nc; ++c) {
        HemCouplingEnergy e;
        CHECK(hem_world_coupling_energy(w, c, &e) == 0);
        printf("  %s: %-18s -> %-18s %-22s %s sent %.9g J, received %.9g J\n", label, e.from, e.to,
               e.quantity, e.carries_energy ? "energy" : (e.environment ? "environ" : "state "),
               e.sent, e.received);
        CHECK(e.quantity[0] != 0);
        if (e.carries_energy) {
            ++energy;
            CHECK(e.sent > 0.0);
            CHECK_NEAR(e.received, e.sent, 1e-6 * e.sent);
            CHECK(fabs(e.uncovered) <= 1e-6 * e.sent);
        } else {
            CHECK(e.sent == 0.0 && e.received == 0.0);
            env += e.environment;
            states += !e.environment;
        }
    }
    CHECK(energy == 2 && states == 2 && env == 1);
    const int em = module_index(w, "em"), heat = module_index(w, "heat");
    const int store = module_index(w, "store"), src = module_index(w, "src");
    HemModuleEnergy me, mh, ms, mr;
    CHECK(hem_world_module_energy(w, em, &me) == 0);
    CHECK(hem_world_module_energy(w, heat, &mh) == 0);
    CHECK(hem_world_module_energy(w, store, &ms) == 0);
    CHECK(hem_world_module_energy(w, src, &mr) == 0);
    printf("  %s: em emitted %.9g J, its coupling took %.9g J (sent %.9g J); heat received %.9g J, "
           "took in %.9g J, stored "
           "%+.9g J, lost %.9g J\n",
           label, me.out, me.taken, me.sent, mh.received, mh.in, mh.stored_change, mh.lost);
    printf("  %s: source emitted %.9g J, its coupling took %.9g J (sent %.9g J); store received "
           "%.9g J, took in %.9g J, "
           "stored %+.9g J, lost %.9g J\n",
           label, mr.out, mr.taken, mr.sent, ms.received, ms.in, ms.stored_change, ms.lost);
    CHECK_NEAR(me.taken, me.out, 1e-6 * me.out);
    CHECK_NEAR(mh.in, mh.received, 1e-6 * mh.received);
    CHECK_NEAR(mh.stored_change + mh.lost, mh.in, 1e-6 * mh.in);
    CHECK_NEAR(mr.taken, mr.out, 1e-6 * mr.out);
    CHECK_NEAR(ms.in, ms.received, 1e-6 * ms.received);
    CHECK_NEAR(ms.stored_change + ms.lost, ms.in, 1e-6 * ms.in);
    HemWorldEnergy we;
    CHECK(hem_world_energy(w, &we) == 0);
    printf("  %s: %d couplings (%d carry energy), sent %.9g J, received %.9g J, unaccounted "
           "%.3g J (%.2e of what moved)\n",
           label, we.couplings, we.energy_couplings, we.sent, we.received, we.unaccounted,
           we.unaccounted / we.sent);
    CHECK(we.couplings == nc && we.energy_couplings == 2);
    CHECK(we.unaccounted <= 1e-6 * we.sent);
}

static void test_cross_domain(void) {
    HemWorld *w = build();
    if (!w) {
        return;
    }
    for (int k = 0; k < 3; ++k) {
        if (hem_world_step(w, 10.0) != 0) {
            printf("  step failed: %s\n", hem_world_error(w));
            CHECK(0);
            break;
        }
    }
    check_budget(w, "after 30 s");
    /* the budget's start survives a checkpoint: a fresh world loaded from it reports the same */
    void *data = NULL;
    size_t size = 0;
    CHECK(hem_world_save_memory(w, &data, &size) == 0);
    HemWorld *w2 = build();
    if (w2 && data) {
        CHECK(hem_world_load_memory(w2, data, size) == 0);
        const int heat = module_index(w, "heat");
        HemModuleEnergy a, b;
        hem_world_module_energy(w, heat, &a);
        hem_world_module_energy(w2, heat, &b);
        CHECK(a.stored_change == b.stored_change);
        check_budget(w2, "loaded");
    }
    hem_world_free(data);
    hem_world_destroy(w2);
    hem_world_destroy(w);
}

int main(void) {
    RUN_TEST(test_cross_domain);
    return TEST_EXIT();
}
