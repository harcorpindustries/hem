/*
 * Validation: zero-thickness sheets under a normally incident plane wave.
 *
 * Same set-up as val_fresnel (x, y periodic, CPML in z, one-sided TFSF face at z = 0.10 m,
 * x-polarised +z Ricker pulse). A sheet across the whole period sits at z = 0.25 m:
 *   resistive sheet Rs:  r = -eta0 / (eta0 + 2 Rs),  t = 2 Rs / (eta0 + 2 Rs)
 *   PEC sheet:           r = -1,                     t = 0
 * |R| and |T| come from scattered-field / transmitted probes divided by the incident
 * spectrum of a run without the sheet. Tolerance 2 % on 3..9 GHz (|T| < 1e-3 for PEC).
 *
 * usage: val_sheet [--gpu]
 */
#include "hem/scene.h"
#include "scene_util.h"
#include "spectrum.h"
#include "val_common.h"

#include <math.h>

#define CELL   1.0e-3
#define LEN_Z  0.6
#define STEPS  2000
#define Z_FACE 0.10
#define Z_S    0.25
#define Z_R    0.05
#define Z_I    0.20
#define Z_T    0.30
#define ETA0   376.730313

/* kind 0: no sheet, 1: resistive, 2: PEC */
static void make_scene(HemScene *s, int kind, double rs) {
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
    pw->box_min[0] = pw->box_min[1] = 0.0;
    pw->box_max[0] = pw->box_max[1] = 4 * CELL;
    pw->box_min[2] = Z_FACE;
    pw->box_max[2] = 10.0;
    pw->wave.type = HEM_WAVE_RICKER;
    pw->wave.f0 = 6.0e9;
    pw->wave.amplitude = 1.0;
    if (kind) {
        HemShape sh;
        memset(&sh, 0, sizeof sh);
        sh.type = HEM_SHAPE_SHEET;
        sh.material = kind == 2 ? HEM_MATERIAL_PEC : HEM_MATERIAL_VACUUM;
        sh.sheet_resistance = kind == 1 ? rs : 0.0;
        sh.min[0] = sh.min[1] = -1.0;
        sh.max[0] = sh.max[1] = 1.0;
        sh.min[2] = sh.max[2] = Z_S;
        hem_scene_add_shape(s, &sh);
    }
    tu_add_probe(s, HEM_EX, 2 * CELL, 2 * CELL, Z_R);
    tu_add_probe(s, HEM_EX, 2 * CELL, 2 * CELL, Z_I);
    tu_add_probe(s, HEM_EX, 2 * CELL, 2 * CELL, Z_T);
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

static float *run_kind(int kind, double rs, int use_gpu, HemFdtdSetup *g) {
    HemScene s;
    make_scene(&s, kind, rs);
    char err[256];
    int rc = hem_fdtd_setup_build(&s, g, err, sizeof err);
    hem_scene_free(&s);
    if (rc != 0) {
        fprintf(stderr, "setup: %s\n", err);
        return NULL;
    }
    return val_run(g, use_gpu, NULL);
}

int main(int argc, char **argv) {
    const int use_gpu = val_parse_gpu(argc, argv);
    const double rs_list[2] = {ETA0 / 2.0, 50.0};
    HemFdtdSetup g0, g1, g2, g3;
    float *p0 = run_kind(0, 0.0, use_gpu, &g0);
    float *p1 = run_kind(1, rs_list[0], use_gpu, &g1);
    float *p2 = run_kind(1, rs_list[1], use_gpu, &g2);
    float *p3 = run_kind(2, 0.0, use_gpu, &g3);
    if (!p0 || !p1 || !p2 || !p3) {
        fprintf(stderr, "solver run failed\n");
        return 1;
    }
    const size_t np = g0.nprobe, N = g0.steps;
    int failures = 0;
    char md[4096];
    int len = snprintf(md, sizeof md,
                       "### Thin sheets at normal incidence (%s)\n\n| sheet | f GHz | abs(R) | "
                       "abs(T) | theory R / T | result |\n|---|---|---|---|---|---|\n",
                       use_gpu ? "GPU" : "CPU");
    const float *runs[3] = {p1, p2, p3};
    for (int r = 0; r < 3; ++r) {
        const double rs = r < 2 ? rs_list[r] : 0.0;
        const double r_th = r < 2 ? ETA0 / (ETA0 + 2.0 * rs) : 1.0;
        const double t_th = r < 2 ? 2.0 * rs / (ETA0 + 2.0 * rs) : 0.0;
        char label[32];
        if (r < 2) {
            snprintf(label, sizeof label, "%.1f ohm/sq", rs);
        } else {
            snprintf(label, sizeof label, "PEC");
        }
        for (int fi = 0; fi < 4; ++fi) {
            const double f = (3.0 + 2.0 * fi) * 1e9;
            const double inc = amp(p0, np, 1, N, g0.dt, f);
            const double R = amp(runs[r], np, 0, N, g0.dt, f) / inc;
            const double T = amp(runs[r], np, 2, N, g0.dt, f) / inc;
            const int pass = isfinite(R) && isfinite(T) && fabs(R - r_th) / r_th < 0.02 &&
                             (t_th > 0.0 ? fabs(T - t_th) / t_th < 0.02 : T < 1e-3);
            failures += !pass;
            printf("%-12s f = %.0f GHz  |R| = %.5f (%.5f)  |T| = %.5f (%.5f)  %s\n", label,
                   f * 1e-9, R, r_th, T, t_th, pass ? "PASS" : "FAIL");
            len += snprintf(md + len, sizeof md - (size_t)len,
                            "| %s | %.0f | %.5f | %.5f | %.4f / %.4f | %s |\n", label, f * 1e-9, R,
                            T, r_th, t_th, pass ? "PASS" : "FAIL");
        }
    }
    val_summary(md);
    free(p0);
    free(p1);
    free(p2);
    free(p3);
    hem_fdtd_setup_free(&g0);
    hem_fdtd_setup_free(&g1);
    hem_fdtd_setup_free(&g2);
    hem_fdtd_setup_free(&g3);
    printf("%s\n", failures ? "VALIDATION FAILED" : "VALIDATION PASSED");
    return failures ? 1 : 0;
}
