/*
 * Validation: thin-wire model (Umashankar-Taflove) on a TEM line.
 *
 * A thin PEC wire of radius r runs along the axis of a square PEC tube (side D = 40 mm,
 * 1 mm cells), making a TEM transmission line with
 *     Z0 = 60 ln(R / r),   R = Gamma(1/4)^2 / (4 pi^1.5) D = 0.59017 D
 * (R: conformal radius of the square about its centre, exact for r << D). A 50 ohm lumped
 * port in a one-cell gap of the wire launches a pulse; 50 mm away the line voltage V (sum of
 * Ex d from the wire to the wall; the model's first-cell edge carries the voltage across
 * rho = r..d) and the wire current I (loop integral of H round the wire) give Z0 = V / I, by
 * least squares over the time window before the end-cap reflection returns.
 * Checked for r = 0.05 and 0.25 cells (Z0 within 2.5 %, and the difference within 3 % of
 * 60 ln(r2 / r1)), plus stability of a long run at r = 0.49 cells.
 *
 * usage: val_thinwire [--gpu]
 */
#include "hem/scene.h"
#include "scene_util.h"
#include "spectrum.h"
#include "val_common.h"

#include <math.h>

#define CELL  1.0e-3
#define SIDE  0.040
#define LEN   0.400
#define Z_GAP 0.200
#define Z_M   0.250
#define F_MAX 4.0e9
#define NV    20 /* Ex edges from the wire to the wall */

static double g_courant = 0.99;

static void make_line(HemScene *s, double radius, long steps) {
    hem_scene_init(s);
    snprintf(s->name, sizeof s->name, "validation: thin wire TEM line");
    tu_set_domain(s, 0, 0, 0, SIDE, SIDE, LEN, CELL);
    s->steps = (long)(steps * 0.99 / g_courant);
    s->courant = g_courant;
    HemShape w;
    memset(&w, 0, sizeof w);
    w.type = HEM_SHAPE_WIRE;
    w.material = HEM_MATERIAL_PEC;
    w.min[0] = w.max[0] = 0.5 * SIDE;
    w.min[1] = w.max[1] = 0.5 * SIDE;
    w.min[2] = 0.0;
    w.max[2] = LEN;
    w.radius = radius;
    hem_scene_add_shape(s, &w);
    HemPort p;
    memset(&p, 0, sizeof p);
    snprintf(p.name, sizeof p.name, "gap");
    p.axis = 2;
    p.min[0] = p.max[0] = 0.5 * SIDE;
    p.min[1] = p.max[1] = 0.5 * SIDE;
    p.min[2] = Z_GAP;
    p.max[2] = Z_GAP + CELL;
    p.impedance = 50.0;
    p.excite = 1;
    p.wave.type = HEM_WAVE_GAUSSIAN;
    p.wave.f_max = F_MAX;
    p.wave.amplitude = 1.0;
    hem_scene_add_port(s, &p);
    const double c0 = 0.5 * SIDE;
    for (int k = 0; k < 2; ++k) { /* probes 0..2*NV-1: Ex on the planes z_m and z_m + d */
        for (int i = 0; i < NV; ++i) {
            tu_add_probe(s, HEM_EX, c0 + (i + 0.5) * CELL, c0, Z_M + k * CELL);
        }
    }
    const double zh = Z_M + 0.5 * CELL; /* H loop round the wire edge between the planes */
    tu_add_probe(s, HEM_HY, c0 + 0.5 * CELL, c0, zh);
    tu_add_probe(s, HEM_HY, c0 - 0.5 * CELL, c0, zh);
    tu_add_probe(s, HEM_HX, c0, c0 + 0.5 * CELL, zh);
    tu_add_probe(s, HEM_HX, c0, c0 - 0.5 * CELL, zh);
}

static double z0_theory(double r) {
    return 60.0 * log(0.59017 * SIDE / r);
}

static int measure(double radius, int use_gpu, double *z0) {
    HemScene s;
    make_line(&s, radius, 720);
    char err[256];
    HemFdtdSetup g;
    int rc = hem_fdtd_setup_build(&s, &g, err, sizeof err);
    hem_scene_free(&s);
    if (rc != 0) {
        fprintf(stderr, "setup: %s\n", err);
        return -1;
    }
    double el = 0.0;
    float *pr = val_run(&g, use_gpu, &el);
    if (!pr) {
        hem_fdtd_setup_free(&g);
        return -1;
    }
    const size_t np = g.nprobe;
    /* window: until the pulse reflected by the far end cap reaches the plane */
    const double tau = sqrt(log(10.0)) / (SPEC_PI * F_MAX);
    const double t_end = 1.5 * tau + (2.0 * (LEN - Z_GAP) - (Z_M - Z_GAP)) / HEM_C0;
    double imax = 0.0;
    double *V = (double *)calloc(g.steps, sizeof(double));
    double *I = (double *)calloc(g.steps, sizeof(double));
    for (uint32_t n = 0; n < g.steps; ++n) {
        double v = 0.0;
        for (int k = 0; k < 2; ++k) {
            const float *ex = &pr[(size_t)n * np + (size_t)k * NV];
            double vk = 0.0;
            for (int i = 0; i < NV; ++i) {
                vk += ex[i] * CELL;
            }
            v += 0.5 * vk;
        }
        const float *h = &pr[(size_t)n * np + 2 * NV];
        V[n] = v;
        I[n] = (h[0] - h[1]) * CELL - (h[2] - h[3]) * CELL;
    }
    double svi = 0.0, sii = 0.0;
    for (uint32_t n = 0; n + 1 < g.steps; ++n) {
        imax = fmax(imax, fabs(0.5 * (I[n] + I[n + 1])));
    }
    for (uint32_t n = 0; n + 1 < g.steps; ++n) {
        const double t = (n + 1.0) * g.dt;
        const double i = 0.5 * (I[n] + I[n + 1]); /* H is half a step behind E */
        if (t < t_end && fabs(i) > 0.05 * imax) {
            svi += V[n] * i;
            sii += i * i;
        }
    }
    *z0 = sii > 0.0 ? svi / sii : 0.0;
    {
        double vmax = 0.0, e0 = 0.0, e1 = 0.0, hmx[4] = {0, 0, 0, 0};
        uint32_t nv = 0;
        for (uint32_t n = 0; n < g.steps; ++n) {
            if (fabs(V[n]) > vmax) {
                vmax = fabs(V[n]);
                nv = n;
            }
            e0 = fmax(e0, fabs((double)pr[(size_t)n * np]));
            e1 = fmax(e1, fabs((double)pr[(size_t)n * np + 1]));
            for (int t = 0; t < 4; ++t) {
                hmx[t] = fmax(hmx[t], fabs((double)pr[(size_t)n * np + 2 * NV + t]));
            }
        }
        printf("  diag: vmax %.4e at step %u, imax %.4e, |Ex0| %.4e |Ex1| %.4e, H %.3e %.3e "
               "%.3e %.3e, t_end step %.0f\n",
               vmax, nv, imax, e0, e1, hmx[0], hmx[1], hmx[2], hmx[3], t_end / g.dt);
    }
    printf("r = %.3f mm: %u face corrections, %.2f s, Z0 = %.2f ohm (theory %.2f)\n", radius * 1e3,
           g.nconf, el, *z0, z0_theory(radius));
    free(V);
    free(I);
    free(pr);
    hem_fdtd_setup_free(&g);
    return 0;
}

/* A thick (0.49 cell) wire in a small closed box over many steps must not blow up. */
static int stable_run(int use_gpu, int *stable) {
    HemScene s;
    hem_scene_init(&s);
    tu_set_domain(&s, 0, 0, 0, 0.012, 0.012, 0.030, CELL);
    s.steps = use_gpu ? 6000 : 20000;
    s.courant = 0.99;
    HemShape w;
    memset(&w, 0, sizeof w);
    w.type = HEM_SHAPE_WIRE;
    w.material = HEM_MATERIAL_PEC;
    w.min[0] = w.max[0] = 0.006;
    w.min[1] = w.max[1] = 0.006;
    w.min[2] = 0.004;
    w.max[2] = 0.024;
    w.radius = 0.49 * CELL;
    hem_scene_add_shape(&s, &w);
    HemWaveform wf;
    memset(&wf, 0, sizeof wf);
    wf.type = HEM_WAVE_GAUSSIAN;
    wf.f_max = 20e9;
    wf.amplitude = 1.0;
    tu_add_source(&s, HEM_EZ, 0.009, 0.007, 0.013, &wf);
    tu_add_probe(&s, HEM_EX, 0.0075, 0.006, 0.012);
    tu_add_probe(&s, HEM_HY, 0.0065, 0.006, 0.0145);
    char err[256];
    HemFdtdSetup g;
    if (hem_fdtd_setup_build(&s, &g, err, sizeof err) != 0) {
        fprintf(stderr, "setup: %s\n", err);
        hem_scene_free(&s);
        return -1;
    }
    hem_scene_free(&s);
    float *pr = val_run(&g, use_gpu, NULL);
    if (!pr) {
        hem_fdtd_setup_free(&g);
        return -1;
    }
    double early = 0.0, late = 0.0;
    const size_t q = g.steps / 4;
    *stable = 1;
    for (size_t n = 0; n < g.steps; ++n) {
        for (uint32_t p = 0; p < g.nprobe; ++p) {
            const double v = pr[n * g.nprobe + p];
            if (!isfinite(v)) {
                *stable = 0;
            }
            if (n >= q && n < 2 * q) {
                early = fmax(early, fabs(v));
            } else if (n >= 3 * q) {
                late = fmax(late, fabs(v));
            }
        }
    }
    *stable = *stable && late < 3.0 * early;
    printf("r = 0.49 cells, %u steps: %s (early %.3e, late %.3e)\n", g.steps,
           *stable ? "stable" : "UNSTABLE", early, late);
    free(pr);
    hem_fdtd_setup_free(&g);
    return 0;
}

int main(int argc, char **argv) {
    const int use_gpu = val_parse_gpu(argc, argv);
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--sweep") == 0) { /* TEMP: calibration sweep */
            static const double rr[6] = {0.1353, 0.25, 0.4, 0.1, 0.05, 0.02};
            static const double cc[6] = {0.99, 0.99, 0.99, 0.6, 0.6, 0.6};
            for (int k = 0; k < 6; ++k) {
                g_courant = cc[k];
                double z = 0.0;
                if (measure(rr[k] * CELL, 0, &z) == 0) {
                    printf("SWEEP r/d %.4f w %.4f S %.2f Z %.3f Z/60-ln(R/d) %.4f\n", rr[k],
                           2.0 / log(1.0 / rr[k]), cc[k], z, z / 60.0 - log(0.59017 * SIDE / CELL));
                }
            }
            return 0;
        }
    }
    const double r[2] = {0.05 * CELL, 0.25 * CELL};
    double z[2];
    for (int i = 0; i < 2; ++i) {
        if (measure(r[i], use_gpu, &z[i]) != 0) {
            fprintf(stderr, "solver run failed\n");
            return 1;
        }
    }
    int stable = 0;
    if (stable_run(use_gpu, &stable) != 0) {
        return 1;
    }
    int failures = !stable;
    char md[1024];
    int len = snprintf(md, sizeof md,
                       "### Thin wire: TEM line impedance (%s)\n\n| radius | Z0 ohm | theory | "
                       "err | result |\n|---|---|---|---|---|\n",
                       use_gpu ? "GPU" : "CPU");
    for (int i = 0; i < 2; ++i) {
        const double th = z0_theory(r[i]), e = (z[i] - th) / th;
        const int pass = isfinite(z[i]) && fabs(e) < 0.025;
        failures += !pass;
        printf("r = %.2f cells: Z0 %.2f ohm, theory %.2f ohm, err %+.2f %%  %s\n", r[i] / CELL,
               z[i], th, e * 100, pass ? "PASS" : "FAIL");
        len += snprintf(md + len, sizeof md - (size_t)len,
                        "| %.2f cells | %.2f | %.2f | %+.2f %% | %s |\n", r[i] / CELL, z[i], th,
                        e * 100, pass ? "PASS" : "FAIL");
    }
    const double dz = z[0] - z[1], dth = 60.0 * log(r[1] / r[0]);
    const int dpass = fabs(dz - dth) / dth < 0.03;
    failures += !dpass;
    printf("Z0 difference %.2f ohm, theory %.2f ohm  %s\n", dz, dth, dpass ? "PASS" : "FAIL");
    len += snprintf(md + len, sizeof md - (size_t)len,
                    "| difference | %.2f | %.2f | %+.2f %% | %s |\n| r = 0.49 cells | %s | | | %s "
                    "|\n",
                    dz, dth, (dz - dth) / dth * 100, dpass ? "PASS" : "FAIL",
                    stable ? "stable" : "unstable", stable ? "PASS" : "FAIL");
    val_summary(md);
    printf("%s\n", failures ? "VALIDATION FAILED" : "VALIDATION PASSED");
    return failures ? 1 : 0;
}
