/*
 * Scale invariance on the CPU solver: one scene built at the millimetre scale and again with
 * every length times 1e-5 (10 nm cells), frequencies and conductivities times 1e5 and the
 * source amplitude times 1e-5 (the same current density). Maxwell's equations have no length
 * scale, so after the time step scales too the probe signals must agree step for step.
 * Covers voxelisation, a conformal metal sphere, a lossy dielectric, a thin wire, absorbing
 * boundaries and a soft source.
 */
#include "hem/hem.h"
#include "hem_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STEPS  260
#define NPROBE 3

/* k scales lengths; 1/k frequencies and conductivities; k the amplitude */
static int build(double k, HemScene *s) {
    char txt[4096];
    snprintf(txt, sizeof txt,
             "{\"schema_version\":1,\"name\":\"scale\","
             "\"domain\":{\"min\":[0,0,0],\"max\":[%.17g,%.17g,%.17g],\"cell\":%.17g,"
             "\"conformal\":true},"
             "\"time\":{\"steps\":%d,\"courant\":0.7},\"boundaries\":\"cpml\","
             "\"pml\":{\"cells\":6,\"alpha_max\":%.17g},"
             "\"materials\":[{\"name\":\"lossy\",\"eps_r\":4,\"sigma\":%.17g}],"
             "\"objects\":["
             "{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"pec\","
             "\"center\":[%.17g,%.17g,%.17g],\"radius\":%.17g},"
             "{\"name\":\"slab\",\"type\":\"box\",\"material\":\"lossy\","
             "\"min\":[%.17g,%.17g,%.17g],\"max\":[%.17g,%.17g,%.17g]},"
             "{\"name\":\"wire\",\"type\":\"wire\",\"material\":\"pec\","
             "\"start\":[%.17g,%.17g,%.17g],\"end\":[%.17g,%.17g,%.17g],\"radius\":%.17g}],"
             "\"sources\":[{\"name\":\"s\",\"component\":\"Ez\",\"position\":[%.17g,%.17g,%.17g],"
             "\"waveform\":{\"type\":\"gaussian\",\"f_max\":%.17g,\"amplitude\":%.17g}}],"
             "\"probes\":["
             "{\"name\":\"a\",\"component\":\"Ez\",\"position\":[%.17g,%.17g,%.17g]},"
             "{\"name\":\"b\",\"component\":\"Hy\",\"position\":[%.17g,%.17g,%.17g]},"
             "{\"name\":\"c\",\"component\":\"Ex\",\"position\":[%.17g,%.17g,%.17g]}]}",
             0.03 * k, 0.03 * k, 0.03 * k, 0.001 * k, STEPS, 0.05 / k, 0.5 / k,
             /* ball */ 0.02 * k, 0.02 * k, 0.015 * k, 0.004 * k,
             /* slab */ 0.004 * k, 0.004 * k, 0.010 * k, 0.010 * k, 0.026 * k, 0.014 * k,
             /* wire */ 0.022 * k, 0.008 * k, 0.010 * k, 0.022 * k, 0.008 * k, 0.020 * k,
             0.0001 * k,
             /* source */ 0.012 * k, 0.015 * k, 0.015 * k, 1.5e10 / k, k,
             /* probes */ 0.018 * k, 0.015 * k, 0.015 * k, 0.015 * k, 0.019 * k, 0.015 * k,
             0.012 * k, 0.020 * k, 0.017 * k);
    char err[256] = "";
    if (hem_scene_parse_json(txt, s, err, sizeof err) != 0) {
        fprintf(stderr, "parse (k=%g): %s\n", k, err);
        return -1;
    }
    return 0;
}

static float *run(const HemScene *s, double *dt) {
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_CPU;
    char err[256] = "";
    HemSolver *sv = hem_solver_create(s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "solver: %s\n", err);
        return NULL;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    *dt = info.dt;
    float *out = NULL;
    if (hem_solver_step(sv, STEPS) == STEPS) {
        out = (float *)calloc((size_t)STEPS * NPROBE, sizeof(float));
        if (out && hem_solver_read_probes(sv, out, (size_t)STEPS * NPROBE) != 0) {
            free(out);
            out = NULL;
        }
    }
    hem_solver_destroy(sv);
    return out;
}

static void test_scaled_scene_matches(void) {
    HemScene big, small;
    CHECK(build(1.0, &big) == 0);
    CHECK(build(1e-5, &small) == 0);
    double dt_big = 0.0, dt_small = 0.0;
    float *a = run(&big, &dt_big);
    float *b = run(&small, &dt_small);
    CHECK(a != NULL && b != NULL);
    CHECK_NEAR(dt_small / dt_big, 1e-5, 1e-12);
    if (a && b) {
        for (int p = 0; p < NPROBE; ++p) {
            /* H scales like E / impedance: the same, as the impedance has no length */
            double peak = 0.0, diff = 0.0;
            for (int n = 0; n < STEPS; ++n) {
                const double va = a[n * NPROBE + p], vb = b[n * NPROBE + p];
                peak = fmax(peak, fabs(va));
                diff = fmax(diff, fabs(va - vb));
            }
            printf("  probe %d: peak %.4g, largest difference %.3g of the peak\n", p, peak,
                   peak > 0.0 ? diff / peak : 0.0);
            CHECK(peak > 0.0);
            CHECK(diff <= 2e-3 * peak);
        }
    }
    free(a);
    free(b);
    hem_scene_free(&big);
    hem_scene_free(&small);
}

/* A 10 nm cell is accepted and its node count and time step follow the cell. */
static void test_nano_grid(void) {
    HemScene s;
    CHECK(build(1e-5, &s) == 0);
    int nodes[3];
    hem_scene_grid_nodes(&s, nodes);
    CHECK(nodes[0] == 31 && nodes[1] == 31 && nodes[2] == 31);
    CHECK(hem_scene_dt(&s) > 1e-18 && hem_scene_dt(&s) < 3e-17);
    hem_scene_free(&s);
}

int main(void) {
    RUN_TEST(test_nano_grid);
    RUN_TEST(test_scaled_scene_matches);
    return TEST_EXIT();
}
