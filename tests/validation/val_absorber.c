/*
 * Validation: plane wave at normal incidence on a metal-backed lossy layer (a Dallenbach
 * absorber), the standard test for radar-absorbing material models.
 *
 * x and y are periodic, z is terminated by CPML. A one-sided TFSF face at z = 30 mm injects
 * a +z, x-polarised Ricker pulse. The layer (eps_r = 4, sigma = 1 S/m, d = 5.25 mm) sits on
 * a PEC half-space that runs into the far PML. The metal surface is an E-node plane and the
 * front face an H-node plane, which is where a Yee grid puts a material jump between two E
 * nodes: the discrete layer is then exactly d thick (10.5 cells). The reflection coefficient of the layer is
 *     Zin = j eta tan(k d),   eta = eta0 / n,   k = n w / c,   n = sqrt(eps_r - j sigma/(w eps0))
 *     R = (Zin - eta0) / (Zin + eta0)
 * |R(f)| is measured as |Er(f)| / |Einc(f)| from a probe in the scattered-field region, with
 * Einc from a reference run without the layer and the metal. The layer is a quarter wave
 * thick near 7.5 GHz, where the reflection dips below -30 dB.
 *
 * usage: val_absorber [--gpu]
 */
#include "hem/scene.h"
#include "scene_util.h"
#include "spectrum.h"
#include "val_common.h"

#include <math.h>

#define CELL   0.5e-3
#define LEN_Z  0.12
#define STEPS  4200
#define EPS_R  4.0
#define SIGMA  1.0
#define THICK  5.25e-3
#define Z_FACE 0.03
#define Z_MET  0.085 /* metal surface (an E-node plane) */
#define Z_R    0.01
#define Z_I    0.06
#define TOL    0.03 /* absolute error in |R| */

static void make_scene(HemScene *s, int with_layer) {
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
    pw->box_max[0] = pw->box_max[1] = 4 * CELL;
    pw->box_min[2] = Z_FACE;
    pw->box_max[2] = 10.0; /* beyond the domain: one-sided injection */
    pw->wave.type = HEM_WAVE_RICKER;
    pw->wave.f0 = 6.0e9;
    pw->wave.amplitude = 1.0;
    if (with_layer) {
        HemMaterial m;
        memset(&m, 0, sizeof m);
        snprintf(m.name, sizeof m.name, "absorber");
        m.eps_r = EPS_R;
        m.mu_r = 1.0;
        m.sigma = SIGMA;
        HemShape b;
        memset(&b, 0, sizeof b);
        b.type = HEM_SHAPE_BOX;
        b.material = hem_scene_add_material(s, &m);
        b.min[0] = b.min[1] = -1.0;
        b.max[0] = b.max[1] = 1.0;
        b.min[2] = Z_MET - THICK; /* an H-node plane */
        b.max[2] = Z_MET;
        hem_scene_add_shape(s, &b);
        b.material = HEM_MATERIAL_PEC; /* the metal backing, into the PML */
        b.min[2] = Z_MET;
        b.max[2] = 10.0;
        hem_scene_add_shape(s, &b);
    }
    tu_add_probe(s, HEM_EX, 2 * CELL, 2 * CELL, Z_R); /* 0: scattered-field region */
    tu_add_probe(s, HEM_EX, 2 * CELL, 2 * CELL, Z_I); /* 1: incident (reference run) */
}

static double amp(const float *x, size_t nchan, size_t chan, size_t count, double dt, double f) {
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < count; ++i) {
        const double t = (double)(i + 1) * dt, v = x[i * nchan + chan];
        re += v * cos(2.0 * SPEC_PI * f * t);
        im -= v * sin(2.0 * SPEC_PI * f * t);
    }
    return sqrt(re * re + im * im) * dt;
}

/* minimal complex arithmetic (MSVC has no C99 complex type) */
typedef struct Cx {
    double re, im;
} Cx;

static Cx cx(double re, double im) {
    Cx z = {re, im};
    return z;
}
static Cx cmul(Cx a, Cx b) {
    return cx(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}
static Cx cdiv(Cx a, Cx b) {
    const double d = b.re * b.re + b.im * b.im;
    return cx((a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d);
}
static Cx csqrt_(Cx z) {
    const double r = sqrt(sqrt(z.re * z.re + z.im * z.im));
    const double t = 0.5 * atan2(z.im, z.re);
    return cx(r * cos(t), r * sin(t));
}
static Cx ctan_(Cx z) { /* tan(x + iy) = (sin 2x + i sinh 2y) / (cos 2x + cosh 2y) */
    const double d = cos(2 * z.re) + cosh(2 * z.im);
    return cx(sin(2 * z.re) / d, sinh(2 * z.im) / d);
}

/* |R| of a PEC-backed layer at normal incidence (e^{jwt} convention). */
static double r_theory(double f) {
    const double w = 2.0 * SPEC_PI * f, eta0 = HEM_MU0 * HEM_C0;
    const Cx n = csqrt_(cx(EPS_R, -SIGMA / (w * HEM_EPS0)));
    const Cx eta = cdiv(cx(eta0, 0), n);
    const Cx kd = cmul(n, cx(w / HEM_C0 * THICK, 0));
    const Cx zin = cmul(cmul(cx(0, 1), eta), ctan_(kd));
    const Cx r = cdiv(cx(zin.re - eta0, zin.im), cx(zin.re + eta0, zin.im));
    return sqrt(r.re * r.re + r.im * r.im);
}

int main(int argc, char **argv) {
    const int use_gpu = val_parse_gpu(argc, argv);
    char err[256];
    HemScene sr, st;
    make_scene(&sr, 0);
    make_scene(&st, 1);
    HemFdtdSetup gr, gt;
    if (hem_fdtd_setup_build(&sr, &gr, err, sizeof err) != 0 ||
        hem_fdtd_setup_build(&st, &gt, err, sizeof err) != 0) {
        fprintf(stderr, "setup: %s\n", err);
        return 1;
    }
    hem_scene_free(&sr);
    hem_scene_free(&st);
    printf("grid %ux%ux%u (x,y periodic), %u steps, %s\n", gt.nx, gt.ny, gt.nz, gt.steps,
           use_gpu ? "gpu" : "cpu");
    double t_ref, t_test;
    float *pr = val_run(&gr, use_gpu, &t_ref);
    float *pt = val_run(&gt, use_gpu, &t_test);
    if (!pr || !pt) {
        fprintf(stderr, "solver run failed\n");
        return 1;
    }
    printf("solver time: reference %.2f s, test %.2f s\n", t_ref, t_test);

    const size_t np = gr.nprobe, N = gr.steps;
    int failures = 0;
    double worst = 0.0;
    char md[4096];
    int len = snprintf(md, sizeof md,
                       "### Metal-backed absorber, eps_r=%.0f sigma=%.1f S/m d=%.2f mm (%s)\n\n"
                       "| f GHz | abs(R) | theory | R dB | theory dB | error | result |\n"
                       "|---|---|---|---|---|---|---|\n",
                       EPS_R, SIGMA, THICK * 1e3, use_gpu ? "GPU" : "CPU");
    for (int fi = 0; fi <= 14; ++fi) {
        const double f = (3.0 + 0.5 * fi) * 1e9;
        const double inc = amp(pr, np, 1, N, gr.dt, f);
        const double R = amp(pt, np, 0, N, gt.dt, f) / inc, th = r_theory(f);
        const double e = fabs(R - th);
        const int pass = isfinite(R) && e < TOL;
        worst = fmax(worst, e);
        failures += !pass;
        printf("f = %4.1f GHz  |R| = %.4f (%6.1f dB)  theory %.4f (%6.1f dB)  err %.4f  %s\n",
               f * 1e-9, R, 20 * log10(R), th, 20 * log10(th), e, pass ? "PASS" : "FAIL");
        if (len < (int)sizeof md - 128) {
            len += snprintf(md + len, sizeof md - (size_t)len,
                            "| %.1f | %.4f | %.4f | %.1f | %.1f | %.4f | %s |\n", f * 1e-9, R, th,
                            20 * log10(R), 20 * log10(th), e, pass ? "PASS" : "FAIL");
        }
    }
    printf("worst |R| error %.4f (limit %.2f)\n", worst, TOL);
    val_summary(md);
    free(pr);
    free(pt);
    hem_fdtd_setup_free(&gr);
    hem_fdtd_setup_free(&gt);
    printf("%s\n", failures ? "VALIDATION FAILED" : "VALIDATION PASSED");
    return failures ? 1 : 0;
}
