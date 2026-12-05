/*
 * Validation: dispersive half-spaces (Drude, Lorentz, Debye) at normal incidence.
 *
 * Same set-up as val_fresnel (periodic x/y, one-sided TFSF plane wave along +z,
 * CPML in z). For each material the reflection |R(f)| measured in the
 * scattered-field region is compared with the exact complex Fresnel coefficient
 *     R = (1 - n) / (1 + n),  n = sqrt(eps(w)),  eps from hem_material_eps()
 * over 3-9 GHz. Tolerance: absolute error in |R| below 0.02 (0.03 for Debye,
 * whose explicit exponential update lags E by half a step).
 *
 * usage: val_dispersive [--gpu]
 */
#include "hem/scene.h"
#include "scene_util.h"
#include "spectrum.h"
#include "val_common.h"

#include <math.h>

#define CELL  1.0e-3
#define LEN_Z 0.6
#define STEPS 2400
#define Z_INT 0.25

static void make_scene(HemScene *s, const HemMaterial *m) {
    hem_scene_init(s);
    tu_set_domain(s, 0, 0, 0, 4 * CELL, 4 * CELL, LEN_Z, CELL);
    s->steps = STEPS;
    s->courant = 0.99;
    s->boundary[HEM_FACE_XMIN] = s->boundary[HEM_FACE_XMAX] = HEM_BC_PERIODIC;
    s->boundary[HEM_FACE_YMIN] = s->boundary[HEM_FACE_YMAX] = HEM_BC_PERIODIC;
    s->boundary[HEM_FACE_ZMIN] = s->boundary[HEM_FACE_ZMAX] = HEM_BC_CPML;
    s->pml.cells = 12;
    HemPlaneWave *pw = &s->plane_wave;
    memset(pw, 0, sizeof *pw);
    pw->enabled = 1;
    pw->axis = 2;
    pw->direction = 1;
    pw->polarization = 0;
    pw->has_box = 1;
    pw->box_max[0] = pw->box_max[1] = 1.0;
    pw->box_min[2] = 0.10;
    pw->box_max[2] = 10.0;
    pw->wave.type = HEM_WAVE_RICKER;
    pw->wave.f0 = 6.0e9;
    pw->wave.amplitude = 1.0;
    if (m) {
        HemShape b;
        memset(&b, 0, sizeof b);
        b.type = HEM_SHAPE_BOX;
        b.material = hem_scene_add_material(s, m);
        b.min[0] = b.min[1] = -1.0;
        b.max[0] = b.max[1] = 1.0;
        b.min[2] = Z_INT;
        b.max[2] = 10.0;
        hem_scene_add_shape(s, &b);
    }
    tu_add_probe(s, HEM_EX, 2 * CELL, 2 * CELL, 0.05); /* scattered field */
    tu_add_probe(s, HEM_EX, 2 * CELL, 2 * CELL, 0.20); /* incident (reference) */
}

static double amp(const float *x, size_t nchan, size_t chan, size_t count, double dt, double f) {
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < count; ++i) {
        double t = (double)(i + 1) * dt;
        double v = x[i * nchan + chan];
        re += v * cos(2.0 * SPEC_PI * f * t);
        im -= v * sin(2.0 * SPEC_PI * f * t);
    }
    return sqrt(re * re + im * im) * dt;
}

/* |(1 - n) / (1 + n)| with n the principal square root of eps = er + j ei */
static double fresnel_abs(double er, double ei) {
    double mod = sqrt(er * er + ei * ei);
    double nr = sqrt(0.5 * (mod + er));
    double ni = (ei >= 0.0 ? 1.0 : -1.0) * sqrt(0.5 * (mod - er));
    double ar = 1.0 - nr, ai = -ni, br = 1.0 + nr, bi = ni;
    return sqrt((ar * ar + ai * ai) / (br * br + bi * bi));
}

int main(int argc, char **argv) {
    const int use_gpu = val_parse_gpu(argc, argv);
    HemMaterial mats[3];
    memset(mats, 0, sizeof mats);
    snprintf(mats[0].name, HEM_NAME_MAX, "drude");
    mats[0].eps_r = 1.0;
    mats[0].mu_r = 1.0;
    mats[0].npoles = 1;
    mats[0].poles[0].type = HEM_POLE_DRUDE;
    mats[0].poles[0].fp = 8.0e9;
    mats[0].poles[0].gamma = 2.0e9;
    snprintf(mats[1].name, HEM_NAME_MAX, "lorentz");
    mats[1].eps_r = 2.0;
    mats[1].mu_r = 1.0;
    mats[1].npoles = 1;
    mats[1].poles[0].type = HEM_POLE_LORENTZ;
    mats[1].poles[0].delta_eps = 2.0;
    mats[1].poles[0].f0 = 12.0e9;
    mats[1].poles[0].gamma = 2.0e9;
    snprintf(mats[2].name, HEM_NAME_MAX, "debye");
    mats[2].eps_r = 3.0;
    mats[2].mu_r = 1.0;
    mats[2].npoles = 1;
    mats[2].poles[0].type = HEM_POLE_DEBYE;
    mats[2].poles[0].delta_eps = 5.0;
    mats[2].poles[0].tau = 30.0e-12;
    const double tol[3] = {0.02, 0.02, 0.03};

    char err[256];
    HemScene sr;
    make_scene(&sr, NULL);
    HemFdtdSetup gr;
    if (hem_fdtd_setup_build(&sr, &gr, err, sizeof err) != 0) {
        fprintf(stderr, "setup: %s\n", err);
        return 1;
    }
    hem_scene_free(&sr);
    double t;
    float *pr = val_run(&gr, use_gpu, &t);
    if (!pr) {
        fprintf(stderr, "reference run failed\n");
        return 1;
    }
    printf("reference run %.2f s (%s)\n", t, use_gpu ? "gpu" : "cpu");

    int failures = 0;
    char md[4096];
    int len = snprintf(md, sizeof md,
                       "### Dispersive half-spaces, |R| vs exact (%s)\n\n| material | f GHz | "
                       "FDTD | exact | abs err | result |\n|---|---|---|---|---|---|\n",
                       use_gpu ? "GPU" : "CPU");
    for (int mi = 0; mi < 3; ++mi) {
        HemScene st;
        make_scene(&st, &mats[mi]);
        HemFdtdSetup gt;
        if (hem_fdtd_setup_build(&st, &gt, err, sizeof err) != 0) {
            fprintf(stderr, "setup: %s\n", err);
            return 1;
        }
        hem_scene_free(&st);
        float *pt = val_run(&gt, use_gpu, &t);
        if (!pt) {
            fprintf(stderr, "run failed\n");
            return 1;
        }
        printf("%s: %u dispersive nodes, %.2f s\n", mats[mi].name, gt.ndisp, t);
        for (int fi = 0; fi < 7; ++fi) {
            const double f = (3.0 + fi) * 1e9;
            const double R = amp(pt, gt.nprobe, 0, gt.steps, gt.dt, f) /
                             amp(pr, gr.nprobe, 1, gr.steps, gr.dt, f);
            double er, ei;
            hem_material_eps(&mats[mi], f, &er, &ei);
            const double Rx = fresnel_abs(er, ei);
            const double e = fabs(R - Rx);
            const int pass = isfinite(R) && e < tol[mi];
            failures += !pass;
            printf("  f = %.1f GHz  eps = %7.3f %+7.3fj  |R| = %.5f  exact %.5f  err %.4f  %s\n",
                   f * 1e-9, er, ei, R, Rx, e, pass ? "PASS" : "FAIL");
            len += snprintf(md + len, sizeof md - (size_t)len,
                            "| %s | %.1f | %.4f | %.4f | %.4f | %s |\n", mats[mi].name, f * 1e-9, R,
                            Rx, e, pass ? "PASS" : "FAIL");
        }
        free(pt);
        hem_fdtd_setup_free(&gt);
    }
    val_summary(md);
    free(pr);
    hem_fdtd_setup_free(&gr);
    printf("%s\n", failures ? "VALIDATION FAILED" : "VALIDATION PASSED");
    return failures ? 1 : 0;
}
