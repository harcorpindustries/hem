/*
 * Validation: conformal PEC on a spherical cavity.
 *
 * A vacuum sphere of radius a = 50 mm carved out of solid PEC is meshed with 2.5 mm cells
 * (20 cells per radius) and excited by a broadband current element. The lowest TM and TE
 * resonances are compared with the analytic values
 *   TM101: k a = 2.743707 (zero of d/dr [r j1(kr)])
 *   TE101: k a = 4.493409 (zero of j1)
 * for the staircased mesh and the conformal (Dey-Mittra) mesh. The conformal run must be
 * within 0.3 % of analytic, more accurate than the staircase, and stay stable.
 *
 * usage: val_conformal [--gpu] [--steps N]
 */
#include "hem/hem.h"
#include "hem/scene.h"

#include "scene_util.h"
#include "spectrum.h"
#include "val_common.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RADIUS 0.05
#define CELL   0.0025
static double COURANT = 0.7;

static const double k_ka[2] = {2.743707, 4.493409};
static const char *const k_mode[2] = {"TM101", "TE101"};

static void build(HemScene *s, long steps, int conformal) {
    hem_scene_init(s);
    snprintf(s->name, sizeof s->name, "validation: spherical cavity");
    const double h = RADIUS + 2 * CELL;
    tu_set_domain(s, -h, -h, -h, h, h, h, CELL);
    s->steps = steps;
    s->courant = COURANT;
    s->conformal = conformal;
    HemShape metal;
    memset(&metal, 0, sizeof metal);
    metal.type = HEM_SHAPE_BOX;
    metal.material = HEM_MATERIAL_PEC;
    for (int a = 0; a < 3; ++a) {
        metal.min[a] = -2.0 * h;
        metal.max[a] = 2.0 * h;
    }
    hem_scene_add_shape(s, &metal);
    HemShape cav;
    memset(&cav, 0, sizeof cav);
    cav.type = HEM_SHAPE_SPHERE;
    cav.material = HEM_MATERIAL_VACUUM;
    cav.radius = RADIUS;
    hem_scene_add_shape(s, &cav);

    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_RICKER;
    w.f0 = 3.4e9;
    w.amplitude = 1.0;
    tu_add_source(s, HEM_EX, 0.0131, -0.0093, 0.0171, &w);
    tu_add_source(s, HEM_EY, 0.0131, -0.0093, 0.0171, &w);
    tu_add_source(s, HEM_EZ, 0.0131, -0.0093, 0.0171, &w);
    tu_add_probe(s, HEM_EX, -0.0213, 0.0187, -0.0119);
    tu_add_probe(s, HEM_EY, -0.0213, 0.0187, -0.0119);
    tu_add_probe(s, HEM_EZ, -0.0213, 0.0187, -0.0119);
    tu_add_probe(s, HEM_HX, 0.0273, 0.0107, -0.0211);
    tu_add_probe(s, HEM_HY, 0.0273, 0.0107, -0.0211);
    tu_add_probe(s, HEM_HZ, 0.0273, 0.0107, -0.0211);
}

typedef struct Result {
    double f[2];
    double err[2];
    int finite, stable;
    uint32_t nconf, clamped;
} Result;

static int run(int conformal, int use_gpu, long steps, Result *r) {
    HemScene scene;
    build(&scene, steps, conformal);
    char err[256];
    HemFdtdSetup setup;
    int rc = hem_fdtd_setup_build(&scene, &setup, err, sizeof err);
    hem_scene_free(&scene);
    if (rc != 0) {
        fprintf(stderr, "setup failed: %s\n", err);
        return -1;
    }
    r->nconf = setup.nconf;
    r->clamped = setup.conf_clamped;
    double elapsed = 0.0;
    float *pr = val_run(&setup, use_gpu, &elapsed);
    if (!pr) {
        fprintf(stderr, "solver run failed\n");
        hem_fdtd_setup_free(&setup);
        return -1;
    }
    const size_t total = (size_t)setup.steps * setup.nprobe;
    r->finite = 1;
    for (size_t i = 0; i < total; ++i) {
        if (!isfinite(pr[i])) {
            r->finite = 0;
            break;
        }
    }
    /* a lossless cavity keeps its energy: the late signal must not outgrow the early one */
    double early = 0.0, late = 0.0;
    const size_t q = setup.steps / 4;
    for (size_t n = q; n < 2 * q; ++n) {
        for (uint32_t p = 0; p < setup.nprobe; ++p) {
            early = fmax(early, fabs((double)pr[n * setup.nprobe + p]));
        }
    }
    for (size_t n = 3 * q; n < setup.steps; ++n) {
        for (uint32_t p = 0; p < setup.nprobe; ++p) {
            late = fmax(late, fabs((double)pr[n * setup.nprobe + p]));
        }
    }
    r->stable = r->finite && late < 3.0 * early;
    for (int m = 0; m < 2; ++m) {
        const double fa = k_ka[m] * HEM_C0 / (2.0 * SPEC_PI * RADIUS);
        r->f[m] = spectrum_peak(pr, setup.nprobe, setup.steps, setup.dt, 0.95 * fa, 1.05 * fa);
        r->err[m] = (r->f[m] - fa) / fa;
    }
    printf("%s: grid %ux%ux%u, %u steps, %u cut faces (%u stabilised), %.2f s\n",
           conformal ? "conformal" : "staircase", setup.nx, setup.ny, setup.nz, setup.steps,
           setup.nconf, setup.conf_clamped, elapsed);
    free(pr);
    hem_fdtd_setup_free(&setup);
    return 0;
}

int main(int argc, char **argv) {
    const int use_gpu = val_parse_gpu(argc, argv);
    long steps = 16000;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--steps") == 0 && i + 1 < argc) {
            steps = atol(argv[++i]);
        }
    }
    {
        int sweep = 0; /* TEMP: tuning sweep */
        for (int i = 1; i < argc; ++i) {
            sweep |= strcmp(argv[i], "--sweep") == 0;
        }
        if (sweep) {
            static const double cs[3] = {0.7, 0.5, 0.35};
            static const double cl[4] = {1.0, 0.5, 0.25, 0.0};
            for (int a = 0; a < 3; ++a) {
                for (int b = 0; b < 4; ++b) {
                    COURANT = cs[a];
                    hem_conf_clamp_tuning = cl[b];
                    Result r;
                    memset(&r, 0, sizeof r);
                    long ns = (long)(steps * 0.7 / cs[a]);
                    if (run(1, use_gpu, ns, &r) == 0) {
                        printf("SWEEP S=%.2f clamp=%.2f stable=%d TM %+.3f %% TE %+.3f %% "
                               "clamped %u/%u\n",
                               cs[a], cl[b], r.stable, r.err[0] * 100, r.err[1] * 100, r.clamped,
                               r.nconf);
                    }
                }
            }
            return 0;
        }
    }
    Result st, cf;
    memset(&st, 0, sizeof st);
    memset(&cf, 0, sizeof cf);
    if (run(0, use_gpu, steps, &st) != 0 || run(1, use_gpu, steps, &cf) != 0) {
        return 1;
    }
    int failures = 0;
    if (cf.nconf == 0) {
        printf("no conformal faces were generated\n");
        failures++;
    }
    if (!cf.stable) {
        printf("conformal run is unstable\n");
        failures++;
    }
    char table[1024];
    int len = snprintf(table, sizeof table,
                       "### Conformal PEC: spherical cavity (%s, %ld steps)\n\n"
                       "| mode | analytic GHz | staircase GHz | err | conformal GHz | err | result "
                       "|\n|---|---|---|---|---|---|---|\n",
                       use_gpu ? "GPU" : "CPU", steps);
    for (int m = 0; m < 2; ++m) {
        const double fa = k_ka[m] * HEM_C0 / (2.0 * SPEC_PI * RADIUS);
        const int pass = cf.stable && fabs(cf.err[m]) < 3e-3 && fabs(cf.err[m]) < fabs(st.err[m]);
        failures += !pass;
        printf("%s: analytic %.5f GHz  staircase %.5f GHz (%+.3f %%)  conformal %.5f GHz "
               "(%+.3f %%)  %s\n",
               k_mode[m], fa * 1e-9, st.f[m] * 1e-9, st.err[m] * 100, cf.f[m] * 1e-9,
               cf.err[m] * 100, pass ? "PASS" : "FAIL");
        len += snprintf(table + len, sizeof table - (size_t)len,
                        "| %s | %.5f | %.5f | %+.3f %% | %.5f | %+.3f %% | %s |\n", k_mode[m],
                        fa * 1e-9, st.f[m] * 1e-9, st.err[m] * 100, cf.f[m] * 1e-9, cf.err[m] * 100,
                        pass ? "PASS" : "FAIL");
    }
    val_summary(table);
    printf("%s\n", failures ? "VALIDATION FAILED" : "VALIDATION PASSED");
    return failures ? 1 : 0;
}
