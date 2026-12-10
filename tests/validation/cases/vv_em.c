/*
 * V&V report cases: electromagnetics, following IEEE Std 1597.1-2022 (curve comparisons by
 * Feature Selective Validation), the canonical problems of IEEE Std 1597.2-2010 where they
 * apply, and the FDTD code-verification approach of IEC/IEEE 62704-1:2026 for the lossy
 * half-space (SAR) case. Every scene and tolerance is that of the authoritative validation
 * ctest named by the case (tests/validation/val_*.c); the report adds the curves, FSV, grid
 * convergence studies and the comparisons E and u_val.
 *
 * This file: the shared runner, the cavity, the plane-wave half-space cases (Fresnel,
 * dispersive media, absorber, sheets, the lossy-tissue SAR case), the dipole, the CPML and
 * the ports. vv_em_scatter.c: the spheres (RCS), the thin wire, conformal PEC and DFT
 * decimation.
 */
#include "vv_em.h"

#include "hem/hem.h"

#include "fdtd/fdtd_gpu.h"
#include "fdtd/sparams.h"
#include "gpu/gpu_context.h"
#include "scene_util.h"
#include "spectrum.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ shared helpers */

int em_build(HemScene *s, HemFdtdSetup *g, VvResult *r) {
    char err[256] = "";
    const int rc = hem_fdtd_setup_build(s, g, err, sizeof err);
    hem_scene_free(s);
    if (rc != 0) {
        return vv_error(r, "setup refused: %.200s", err);
    }
    return 0;
}

int em_run(const HemFdtdSetup *g, int use_gpu, float **probes, float **dft, VvResult *r) {
    const size_t np = (size_t)g->steps * g->nprobe;
    float *p = NULL, *d = NULL;
    if (probes) {
        *probes = NULL;
    }
    if (dft) {
        *dft = NULL;
    }
    if (probes && np > 0) {
        p = (float *)calloc(np, sizeof(float));
        if (!p) {
            return vv_error(r, "out of memory (probes)");
        }
    }
    if (dft && g->dft_count > 0) {
        d = (float *)calloc((size_t)g->dft_count, sizeof(float));
        if (!d) {
            free(p);
            return vv_error(r, "out of memory (DFT)");
        }
    }
    int ok = 0;
    if (use_gpu) {
        HemGpu gpu;
        HemGpuOptions opt;
        hem_gpu_options_from_env(&opt);
        if (hem_gpu_create_instance(&gpu, &opt) == 0 &&
            hem_gpu_create_device(&gpu, &opt, NULL) == 0) {
            HemFdtdGpu gg;
            if (hem_fdtd_gpu_init(&gg, &gpu, g) == 0) {
                hem_fdtd_gpu_run(&gg, g->steps);
                ok = 1;
                if (p) {
                    ok = ok && hem_fdtd_gpu_read_probes(&gg, p) == 0;
                }
                if (d) {
                    ok = ok && hem_fdtd_gpu_read_dft(&gg, d) == 0;
                }
                hem_fdtd_gpu_destroy(&gg);
            }
        }
        hem_gpu_destroy(&gpu);
    } else {
        HemFdtdCpu cpu;
        if (hem_fdtd_cpu_init(&cpu, g) == 0) {
            hem_fdtd_cpu_run(&cpu, g->steps);
            if (p) {
                memcpy(p, cpu.probe_out, np * sizeof(float));
            }
            if (d) {
                memcpy(d, cpu.dft, (size_t)g->dft_count * sizeof(float));
            }
            hem_fdtd_cpu_free(&cpu);
            ok = 1;
        }
    }
    if (!ok) {
        free(p);
        free(d);
        return vv_error(r, "%s solver run failed", use_gpu ? "GPU" : "CPU");
    }
    if (probes) {
        *probes = p;
    } else {
        free(p);
    }
    if (dft) {
        *dft = d;
    } else {
        free(d);
    }
    return 0;
}

void em_dft(const float *x, size_t nchan, size_t chan, size_t count, double dt, double f,
            double *re, double *im) {
    double a = 0.0, b = 0.0;
    for (size_t i = 0; i < count; ++i) {
        const double t = (double)(i + 1) * dt, v = x[i * nchan + chan];
        a += v * cos(2.0 * EM_PI * f * t);
        b -= v * sin(2.0 * EM_PI * f * t);
    }
    *re = a * dt;
    *im = b * dt;
}

double em_amp(const float *x, size_t nchan, size_t chan, size_t count, double dt, double f) {
    double re = 0.0, im = 0.0;
    em_dft(x, nchan, chan, count, dt, f, &re, &im);
    return sqrt(re * re + im * im);
}

void em_study_mm(VvStudy *st) {
    if (st) {
        snprintf(st->h_label, sizeof st->h_label, "cell (mm)");
        st->h_scale = 1e3;
    }
}

double em_u_num(const VvStudy *st) {
    return st && st->gci.ok ? st->gci.gci21 * fabs(st->phi[0]) / 1.25 : NAN;
}

double em_db20(double v) {
    if (isnan(v)) {
        return NAN;
    }
    return v > 0.0 ? 20.0 * log10(v) : -400.0;
}

double em_db10(double v) {
    if (isnan(v)) {
        return NAN;
    }
    return v > 0.0 ? 10.0 * log10(v) : -400.0;
}

/* minimal complex arithmetic (MSVC has no C99 complex type) */
typedef struct Cx {
    double re, im;
} Cx;

static Cx cx(double re, double im) {
    Cx z;
    z.re = re;
    z.im = im;
    return z;
}
static Cx cadd(Cx a, Cx b) {
    return cx(a.re + b.re, a.im + b.im);
}
static Cx csub(Cx a, Cx b) {
    return cx(a.re - b.re, a.im - b.im);
}
static Cx cmul(Cx a, Cx b) {
    return cx(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}
static Cx cdiv(Cx a, Cx b) {
    const double d = b.re * b.re + b.im * b.im;
    return d > 0.0 ? cx((a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d)
                   : cx(NAN, NAN);
}
static double cabs_(Cx z) {
    return hypot(z.re, z.im);
}
static Cx csqrt_(Cx z) { /* principal root */
    const double m = sqrt(fmax(cabs_(z), 0.0));
    const double t = 0.5 * atan2(z.im, z.re);
    return cx(m * cos(t), m * sin(t));
}
static Cx cexp_(Cx z) {
    const double m = exp(z.re);
    return cx(m * cos(z.im), m * sin(z.im));
}
static Cx clog_(Cx z) {
    return cx(log(fmax(cabs_(z), 1e-300)), atan2(z.im, z.re));
}
static Cx casin_(Cx z) { /* asin z = -j log(j z + sqrt(1 - z^2)) */
    const Cx w = cadd(cmul(cx(0.0, 1.0), z), csqrt_(csub(cx(1.0, 0.0), cmul(z, z))));
    const Cx l = clog_(w);
    return cx(l.im, -l.re);
}
static Cx ctan_(Cx z) { /* tan(x + iy) = (sin 2x + i sinh 2y) / (cos 2x + cosh 2y) */
    const double d = cos(2.0 * z.re) + cosh(2.0 * z.im);
    return cx(sin(2.0 * z.re) / d, sinh(2.0 * z.im) / d);
}
static Cx cexpj(double ph) {
    return cx(cos(ph), sin(ph));
}

/* phases unwrapped in place (radians) */
static void unwrap(double *ph, int n) {
    for (int i = 1; i < n; ++i) {
        while (ph[i] - ph[i - 1] > EM_PI) {
            ph[i] -= 2.0 * EM_PI;
        }
        while (ph[i] - ph[i - 1] < -EM_PI) {
            ph[i] += 2.0 * EM_PI;
        }
    }
}

/* A time-domain FSV comparison: probe chan of run x against scale times probe ref_chan of the
 * reference run. A frequency-flat coefficient (Fresnel, a sheet) makes the reflected or
 * transmitted pulse a scaled, delayed copy of the incident one sampled at the equivalent
 * free-space distance; FSV is meaningful there, while against a constant |R(f)| it is not
 * (a flat curve has no features and its amplitude measure degenerates). */
static void pulse_series(VvResult *r, const char *name, const float *x, size_t chan,
                         const float *ref, size_t ref_chan, size_t nchan, size_t count, double dt,
                         double scale) {
    double *t = (double *)calloc(count, sizeof(double));
    double *a = (double *)calloc(count, sizeof(double));
    double *b = (double *)calloc(count, sizeof(double));
    if (t && a && b) {
        for (size_t i = 0; i < count; ++i) {
            t[i] = (double)(i + 1) * dt * 1e9;
            a[i] = x[i * nchan + chan];
            b[i] = scale * ref[i * nchan + ref_chan];
        }
        vv_series(r, name, "t (ns)", "Ex (V/m)", t, a, b, (int)count, 1);
    }
    free(t);
    free(a);
    free(b);
}

/* The plane-wave set-up shared by the half-space ctests (val_fresnel, val_dispersive,
 * val_sheet, val_absorber): x and y periodic (4 cells), CPML in z, a one-sided TF/SF face at
 * z_face injecting a +z, x-polarised Ricker pulse. */
static void pw_scene(HemScene *s, double cell, double len_z, long steps, int pml, double z_face,
                     double f0) {
    hem_scene_init(s);
    tu_set_domain(s, 0, 0, 0, 4 * cell, 4 * cell, len_z, cell);
    s->steps = steps;
    s->courant = 0.99;
    s->boundary[HEM_FACE_XMIN] = s->boundary[HEM_FACE_XMAX] = HEM_BC_PERIODIC;
    s->boundary[HEM_FACE_YMIN] = s->boundary[HEM_FACE_YMAX] = HEM_BC_PERIODIC;
    s->boundary[HEM_FACE_ZMIN] = s->boundary[HEM_FACE_ZMAX] = HEM_BC_CPML;
    s->pml.cells = pml;
    HemPlaneWave *pw = &s->plane_wave;
    memset(pw, 0, sizeof *pw);
    pw->enabled = 1;
    pw->axis = 2;
    pw->direction = 1;
    pw->polarization = 0;
    pw->has_box = 1;
    pw->box_min[0] = pw->box_min[1] = 0.0;
    pw->box_max[0] = pw->box_max[1] = 4 * cell;
    pw->box_min[2] = z_face;
    pw->box_max[2] = 10.0; /* beyond the domain: one-sided injection */
    pw->wave.type = HEM_WAVE_RICKER;
    pw->wave.f0 = f0;
    pw->wave.amplitude = 1.0;
}

static void slab(HemScene *s, int material, double z0, double z1) {
    HemShape b;
    memset(&b, 0, sizeof b);
    b.type = HEM_SHAPE_BOX;
    b.material = material;
    b.min[0] = b.min[1] = -1.0;
    b.max[0] = b.max[1] = 1.0;
    b.min[2] = z0;
    b.max[2] = z1;
    hem_scene_add_shape(s, &b);
}

/* ------------------------------------------------------------------ cavity */

#define CAV_A 0.20
#define CAV_B 0.15
#define CAV_D 0.10

static const int k_cav_modes[3][3] = {{1, 1, 0}, {1, 0, 1}, {1, 1, 1}};

static double cav_analytic(const int *md) {
    const double x = md[0] / CAV_A, y = md[1] / CAV_B, z = md[2] / CAV_D;
    return 0.5 * HEM_C0 * sqrt(x * x + y * y + z * z);
}

/* the exact resonance of the Yee scheme (val_cavity) */
static double cav_yee(const int *md, double cell, double dt) {
    const double k[3] = {md[0] * EM_PI / CAV_A, md[1] * EM_PI / CAV_B, md[2] * EM_PI / CAV_D};
    double sum = 0.0;
    for (int i = 0; i < 3; ++i) {
        const double s = sin(0.5 * k[i] * cell) / cell;
        sum += s * s;
    }
    const double a = fmin(HEM_C0 * dt * sqrt(sum), 1.0);
    return asin(a) / (EM_PI * dt);
}

/* One grid: the three resonances measured, and the Yee-exact values. Steps keep the physical
 * time of val_cavity (20000 steps at 5 mm). */
static int cavity_grid(double cell, int use_gpu, VvResult *r, double f[3], double fy[3]) {
    HemScene s;
    hem_scene_init(&s);
    tu_set_domain(&s, 0, 0, 0, CAV_A, CAV_B, CAV_D, cell);
    s.steps = (long)floor(20000.0 * 0.005 / cell + 0.5);
    s.courant = 0.99;
    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_RICKER;
    w.f0 = 1.6e9;
    w.amplitude = 1.0;
    tu_add_source(&s, HEM_EX, 0.074, 0.0435, 0.023, &w);
    tu_add_source(&s, HEM_EY, 0.074, 0.0435, 0.023, &w);
    tu_add_source(&s, HEM_EZ, 0.074, 0.0435, 0.023, &w);
    tu_add_probe(&s, HEM_EX, 0.131, 0.1015, 0.067);
    tu_add_probe(&s, HEM_EY, 0.131, 0.1015, 0.067);
    tu_add_probe(&s, HEM_EZ, 0.131, 0.1015, 0.067);
    HemFdtdSetup g;
    if (em_build(&s, &g, r) != 0) {
        return -1;
    }
    float *pr = NULL;
    if (em_run(&g, use_gpu, &pr, NULL, r) != 0) {
        hem_fdtd_setup_free(&g);
        return -1;
    }
    for (int m = 0; m < 3; ++m) {
        const double fa = cav_analytic(k_cav_modes[m]);
        f[m] = spectrum_peak(pr, g.nprobe, g.steps, g.dt, 0.97 * fa, 1.03 * fa);
        fy[m] = cav_yee(k_cav_modes[m], cell, g.dt);
    }
    free(pr);
    hem_fdtd_setup_free(&g);
    return 0;
}

static int run_cavity(const VvContext *ctx, VvResult *r) {
    const int quick = ctx->level == VV_QUICK;
    const double cells[3] = {0.0025, 0.005, 0.01};
    double f110[3] = {0}, h[3] = {0};
    const int first = quick ? 2 : 0;
    for (int gi = 2; gi >= first; --gi) {
        double f[3] = {0}, fy[3] = {0};
        vv_progress(ctx, "PEC cavity, %.1f mm cells", cells[gi] * 1e3);
        if (cavity_grid(cells[gi], ctx->use_gpu, r, f, fy) != 0) {
            return -1;
        }
        for (int m = 0; m < 3; ++m) {
            char q[112];
            const int *md = k_cav_modes[m];
            snprintf(q, sizeof q, "f_%d%d%d against analytic, %.1f mm cells", md[0], md[1], md[2],
                     cells[gi] * 1e3);
            vv_check(r, q, "Hz", f[m], cav_analytic(md), VV_ERR_REL, 5e-3,
                     "val_cavity: 0.5 % against the continuum modes");
            snprintf(q, sizeof q, "f_%d%d%d against the Yee-exact resonance, %.1f mm cells", md[0],
                     md[1], md[2], cells[gi] * 1e3);
            vv_check(r, q, "Hz", f[m], fy[m], VV_ERR_REL, 5e-4,
                     "val_cavity: 0.05 % against the discrete (Yee) dispersion relation");
        }
        f110[gi] = f[0];
        h[gi] = cells[gi];
    }
    if (!quick) {
        const double fa = cav_analytic(k_cav_modes[0]);
        VvStudy *st = vv_study(r, "f_110 resonance", "Hz", h, f110, 3, fa, 2.0, 0.0, "");
        em_study_mm(st);
        if (st) {
            vv_validation(r, "f_110 resonance", "Hz", f110[0], fa, em_u_num(st), 0.0, 0.0,
                          "GCI fine / 1.25 (Celik 2008)");
        }
    }
    vv_note(r, "200 x 150 x 100 mm PEC box, Ricker current element (Ex, Ey, Ez), Courant 0.99. "
               "Steps scale with the cell (10000, 20000, 40000) so every grid simulates the same "
               "190 ns; peaks by a Hann-windowed DFT with golden-section refinement.");
    return 0;
}

/* ------------------------------------------------------------------ Fresnel half-space */

#define FR_EPS  4.0
#define FR_FACE 0.10
#define FR_INT  0.25
#define FR_R    0.05
#define FR_I    0.20
#define FR_T    0.30
#define FR_MON  6.0e9

static void fresnel_scene(HemScene *s, double cell, int with_slab) {
    pw_scene(s, cell, 0.6, (long)floor(2000.0 * 1e-3 / cell + 0.5), 12, FR_FACE, 6.0e9);
    if (with_slab) {
        HemMaterial m;
        memset(&m, 0, sizeof m);
        snprintf(m.name, sizeof m.name, "dielectric");
        m.eps_r = FR_EPS;
        m.mu_r = 1.0;
        slab(s, hem_scene_add_material(s, &m), FR_INT, 10.0);
    }
    tu_add_probe(s, HEM_EX, 2 * cell, 2 * cell, FR_R); /* 0: scattered-field region */
    tu_add_probe(s, HEM_EX, 2 * cell, 2 * cell, FR_I); /* 1: incident (reference run) */
    tu_add_probe(s, HEM_EX, 2 * cell, 2 * cell, FR_T); /* 2: transmitted */
    /* 3, 4: the incident wave at the free-space equivalents of the transmitted path
     * (z_int + n (z_t - z_int)) and of the reflected path (2 z_int - z_r) */
    tu_add_probe(s, HEM_EX, 2 * cell, 2 * cell, FR_INT + sqrt(FR_EPS) * (FR_T - FR_INT));
    tu_add_probe(s, HEM_EX, 2 * cell, 2 * cell, 2.0 * FR_INT - FR_R);
    HemMonitor mon;
    memset(&mon, 0, sizeof mon);
    snprintf(mon.name, sizeof mon.name, "t-plane");
    mon.axis = 2;
    mon.position = FR_T;
    mon.nfreq = 1;
    mon.freq[0] = FR_MON;
    hem_scene_add_monitor(s, &mon);
}

static int run_fresnel(const VvContext *ctx, VvResult *r) {
    const int quick = ctx->level == VV_QUICK;
    const double cells[3] = {0.0005, 0.001, 0.002};
    const double n = sqrt(FR_EPS);
    const double r_th = fabs((1.0 - n) / (1.0 + n)), t_th = 2.0 / (1.0 + n);
    double t6[3] = {0};
    for (int gi = 0; gi < 3; ++gi) {
        if (quick && gi != 1) {
            continue;
        }
        const double cell = cells[gi];
        vv_progress(ctx, "Fresnel half-space, %.1f mm cells", cell * 1e3);
        HemScene sr, st;
        fresnel_scene(&sr, cell, 0);
        fresnel_scene(&st, cell, 1);
        HemFdtdSetup gr, gt;
        if (em_build(&sr, &gr, r) != 0) {
            hem_scene_free(&st);
            return -1;
        }
        if (em_build(&st, &gt, r) != 0) {
            hem_fdtd_setup_free(&gr);
            return -1;
        }
        float *pr = NULL, *pt = NULL, *dft = NULL;
        if (em_run(&gr, ctx->use_gpu, &pr, NULL, r) != 0 ||
            em_run(&gt, ctx->use_gpu, &pt, &dft, r) != 0) {
            free(pr);
            hem_fdtd_setup_free(&gr);
            hem_fdtd_setup_free(&gt);
            return -1;
        }
        const size_t np = gr.nprobe, N = gr.steps;
        t6[gi] = em_amp(pt, np, 2, N, gt.dt, 6e9) / em_amp(pr, np, 1, N, gr.dt, 6e9);
        if (gi == 1) { /* the ctest grid */
            double wr = 0.0, wt = 0.0;
            for (int fi = 0; fi < 7; ++fi) {
                const double f = (3.0 + fi) * 1e9;
                const double inc = em_amp(pr, np, 1, N, gr.dt, f);
                const double R = em_amp(pt, np, 0, N, gt.dt, f) / inc;
                const double T = em_amp(pt, np, 2, N, gt.dt, f) / inc;
                wr = fmax(wr, isfinite(R) ? fabs(R - r_th) / r_th : INFINITY);
                wt = fmax(wt, isfinite(T) ? fabs(T - t_th) / t_th : INFINITY);
            }
            vv_check(r, "largest relative error of |R(f)|, 3..9 GHz (7 frequencies)", "1", wr, 0.0,
                     VV_ERR_ABS, 0.02, "val_fresnel: 2 % on 1 mm cells");
            vv_check(r, "largest relative error of |T(f)|, 3..9 GHz (7 frequencies)", "1", wt, 0.0,
                     VV_ERR_ABS, 0.02, "val_fresnel: 2 % on 1 mm cells");
            enum { NF = 49 };
            double fx[NF] = {0}, rc[NF] = {0}, rr[NF] = {0}, tc[NF] = {0}, tr[NF] = {0};
            for (int i = 0; i < NF; ++i) {
                const double f = 3e9 + 0.125e9 * i;
                const double inc = em_amp(pr, np, 1, N, gr.dt, f);
                fx[i] = f * 1e-9;
                rc[i] = em_amp(pt, np, 0, N, gt.dt, f) / inc;
                tc[i] = em_amp(pt, np, 2, N, gt.dt, f) / inc;
                rr[i] = r_th;
                tr[i] = t_th;
            }
            vv_series(r, "|R(f)|, eps_r = 4 half-space, 1 mm cells", "f (GHz)", "|R|", fx, rc, rr,
                      NF, 0);
            vv_series(r, "|T(f)|, eps_r = 4 half-space, 1 mm cells", "f (GHz)", "|T|", fx, tc, tr,
                      NF, 0);
            pulse_series(r, "reflected pulse against r Einc (2 z_int - z_r), 1 mm cells", pt, 0, pr,
                         4, np, N, gt.dt, (1.0 - n) / (1.0 + n));
            pulse_series(r, "transmitted pulse against t Einc (z_int + n (z_t - z_int)), 1 mm", pt,
                         2, pr, 3, np, N, gt.dt, t_th);
            /* TF/SF leakage in the reference run */
            double peak_inc = 0.0, peak_leak = 0.0;
            for (size_t i = 0; i < N; ++i) {
                peak_inc = fmax(peak_inc, fabs((double)pr[i * np + 1]));
                peak_leak = fmax(peak_leak, fabs((double)pr[i * np + 0]));
            }
            const double leak = peak_inc > 0.0 ? em_db20(peak_leak / peak_inc + 1e-30) : INFINITY;
            vv_check(r, "TF/SF leakage into the scattered-field region (reference run)", "dB", leak,
                     0.0, VV_ERR_UPPER, -60.0, "val_fresnel: below -60 dB");
            /* DFT plane monitor against the host DFT of the probe at the same node */
            const HemFdtdMonitor *m = &gt.mon[0];
            uint32_t ijk[3];
            const double pos[3] = {2 * cell, 2 * cell, FR_T};
            hem_fdtd_node_for(&gt, HEM_EX, pos, ijk);
            const size_t cells_m = (size_t)m->w * m->h, c = ijk[0] + (size_t)m->w * ijk[1];
            const double re = dft[m->offset + c], im = dft[m->offset + cells_m + c];
            const double mon = sqrt(re * re + im * im) * gt.dt;
            const double host = em_amp(pt, np, 2, N, gt.dt, FR_MON);
            vv_check(r, "DFT plane monitor against the probe's DFT at 6 GHz", "1", mon, host,
                     VV_ERR_REL, 1e-3, "val_fresnel: 1e-3 relative (float accumulation)");
        }
        free(pr);
        free(pt);
        free(dft);
        hem_fdtd_setup_free(&gr);
        hem_fdtd_setup_free(&gt);
    }
    if (!quick) {
        VvStudy *st = vv_study(r, "|T| at 6 GHz", "1", cells, t6, 3, t_th, 2.0, 0.0, "");
        em_study_mm(st);
        if (st) {
            vv_validation(r, "|T| at 6 GHz", "1", t6[0], t_th, em_u_num(st), 0.0, 0.0,
                          "GCI fine / 1.25 (Celik 2008)");
        }
    }
    vv_note(r, "x, y periodic (4 cells), CPML in z, one-sided TF/SF face at z = 0.10 m, Ricker "
               "6 GHz; eps_r = 4 from z = 0.25 m into the far PML; |R| and |T| against the "
               "incident spectrum of a run without the dielectric. Steps scale with the cell. "
               "FSV is applied to the reflected and transmitted pulses; against the constant "
               "|R(f)| and |T(f)| it is not meaningful, so those curves are plotted only.");
    return 0;
}

/* ------------------------------------------------------------------ lossy tissue (SAR) */

/* Head-tissue-simulating liquid at 900 MHz (the target values of IEEE Std 1528 and IEC/IEEE
 * 62209-1528) and the density the SAR standards use. */
#define SAR_EPS   41.5
#define SAR_SIGMA 0.97
#define SAR_RHO   1000.0
#define SAR_F     900.0e6
#define SAR_FACE  0.05
#define SAR_REF   0.08 /* incident probe (reference run), an E-node plane on every grid */
#define SAR_DEPTH 0.060
#define SAR_MAXP  64

typedef struct SarGrid {
    double alpha, t0;        /* fitted attenuation (1/m) and surface |E| per V/m incident */
    double alpha_d, t0_d;    /* the discrete-exact (Yee) values */
    int nd;                  /* depths */
    double depth[SAR_MAXP];  /* m */
    double e_abs[SAR_MAXP];  /* |E| per V/m incident */
    double cells_per_lambda; /* in the tissue */
} SarGrid;

/* Continuum wavenumber in the tissue, k = w/c n, n = sqrt(eps_r - j sigma / (w eps0)) */
static Cx sar_k(void) {
    const double w = 2.0 * EM_PI * SAR_F;
    const Cx n = csqrt_(cx(SAR_EPS, -SAR_SIGMA / (w * HEM_EPS0)));
    return cmul(cx(w / HEM_C0, 0.0), n);
}

/* Exact discrete wavenumber of the Yee scheme for propagation along an axis, with the
 * semi-implicit conduction term (E averaged over the step):
 *   (2/d) sin(k d / 2) = (Omega/c) sqrt(eps_r - j sigma cos(w dt / 2) / (Omega eps0)),
 *   Omega = (2/dt) sin(w dt / 2). */
static Cx sar_k_yee(double eps_r, double sigma, double cell, double dt) {
    const double w = 2.0 * EM_PI * SAR_F;
    const double om = 2.0 / dt * sin(0.5 * w * dt);
    const Cx K =
        cmul(cx(om / HEM_C0, 0.0), csqrt_(cx(eps_r, -sigma * cos(0.5 * w * dt) / (om * HEM_EPS0))));
    const Cx a = casin_(cmul(K, cx(0.5 * cell, 0.0)));
    return cmul(a, cx(2.0 / cell, 0.0));
}

static int sar_grid(double cell, int use_gpu, VvResult *r, SarGrid *out) {
    memset(out, 0, sizeof *out);
    const double z_int = 0.1 + 0.5 * cell; /* an H-node plane: no E node lies on the surface */
    HemScene sr, st;
    for (int k = 0; k < 2; ++k) {
        HemScene *s = k ? &st : &sr;
        pw_scene(s, cell, 0.2, 1, 12, SAR_FACE, SAR_F);
        s->steps = (long)ceil(12e-9 / hem_scene_dt(s)); /* 12 ns: the transient has decayed */
        if (k) {
            HemMaterial m;
            memset(&m, 0, sizeof m);
            snprintf(m.name, sizeof m.name, "tissue");
            m.eps_r = SAR_EPS;
            m.mu_r = 1.0;
            m.sigma = SAR_SIGMA;
            slab(s, hem_scene_add_material(s, &m), z_int, 10.0);
        }
        tu_add_probe(s, HEM_EX, 2 * cell, 2 * cell, SAR_REF);
        /* Ex nodes inside the tissue, every 2 mm of depth at most: depth (m - 1/2) cell */
        const int stride = cell < 0.002 ? (int)floor(0.002 / cell + 0.5) : 1;
        for (int m = 1; out->nd < SAR_MAXP; m += stride) {
            const double depth = (m - 0.5) * cell;
            if (depth > SAR_DEPTH + 1e-9) {
                break;
            }
            tu_add_probe(s, HEM_EX, 2 * cell, 2 * cell, z_int + depth);
            if (k) {
                out->depth[out->nd++] = depth;
            }
        }
    }
    HemFdtdSetup gr, gt;
    if (em_build(&sr, &gr, r) != 0) {
        hem_scene_free(&st);
        return -1;
    }
    if (em_build(&st, &gt, r) != 0) {
        hem_fdtd_setup_free(&gr);
        return -1;
    }
    float *pr = NULL, *pt = NULL;
    if (em_run(&gr, use_gpu, &pr, NULL, r) != 0 || em_run(&gt, use_gpu, &pt, NULL, r) != 0) {
        free(pr);
        hem_fdtd_setup_free(&gr);
        hem_fdtd_setup_free(&gt);
        return -1;
    }
    const double inc = em_amp(pr, gr.nprobe, 0, gr.steps, gr.dt, SAR_F);
    /* least-squares line through ln |E| against depth: E = T0 exp(-alpha d) for one decaying
     * wave, in the continuum and on the grid alike */
    double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
    for (int j = 0; j < out->nd; ++j) {
        out->e_abs[j] = em_amp(pt, gt.nprobe, (size_t)j + 1, gt.steps, gt.dt, SAR_F) / inc;
        const double y = log(fmax(out->e_abs[j], 1e-300)), x = out->depth[j];
        sx += x;
        sy += y;
        sxx += x * x;
        sxy += x * y;
    }
    const double nn = out->nd, den = nn * sxx - sx * sx;
    const double slope = den != 0.0 ? (nn * sxy - sx * sy) / den : NAN;
    out->alpha = -slope;
    out->t0 = exp((sy - slope * sx) / fmax(nn, 1.0));
    /* the discrete-exact solution: E nodes ... m = 0 (vacuum), m = 1 ... (tissue); E is
     * continuous at nodes 0 and 1 (the Yee equations about the H node between them), so
     * 1 + r = T and u + r/u = T v with u = exp(-j k1 d), v = exp(-j k2 d); the field at
     * depth (m - 1/2) d is T v^m, so its surface value is T v^(1/2). */
    const Cx k1 = sar_k_yee(1.0, 0.0, cell, gt.dt), k2 = sar_k_yee(SAR_EPS, SAR_SIGMA, cell, gt.dt);
    const Cx mj = cx(0.0, -cell);
    const Cx u = cexp_(cmul(mj, k1)), v = cexp_(cmul(mj, k2));
    const Cx ui = cdiv(cx(1.0, 0.0), u);
    const Cx T = cdiv(csub(u, ui), csub(v, ui));
    out->alpha_d = -k2.im;
    out->t0_d = cabs_(T) * sqrt(cabs_(v));
    out->cells_per_lambda = 2.0 * EM_PI / sar_k().re / cell;
    free(pr);
    free(pt);
    hem_fdtd_setup_free(&gr);
    hem_fdtd_setup_free(&gt);
    return 0;
}

static int run_sar(const VvContext *ctx, VvResult *r) {
    const double cells[3] = {0.0005, 0.001, 0.002};
    const Cx k = sar_k();
    const double w = 2.0 * EM_PI * SAR_F;
    const Cx n = csqrt_(cx(SAR_EPS, -SAR_SIGMA / (w * HEM_EPS0)));
    const double alpha = -k.im;
    const double t_abs = cabs_(cdiv(cx(2.0, 0.0), cadd(cx(1.0, 0.0), n)));
    const double sar0 = SAR_SIGMA * t_abs * t_abs / (2.0 * SAR_RHO);
    double a_meas[3] = {0}, s_meas[3] = {0};
    SarGrid *gs = (SarGrid *)calloc(3, sizeof(SarGrid));
    if (!gs) {
        return vv_error(r, "out of memory");
    }
    const int quick = ctx->level == VV_QUICK;
    const int finest = quick ? 1 : 0;
    for (int gi = 2; gi >= finest; --gi) {
        const double cell = cells[gi];
        vv_progress(ctx, "lossy tissue half-space, %.1f mm cells", cell * 1e3);
        if (sar_grid(cell, ctx->use_gpu, r, &gs[gi]) != 0) {
            free(gs);
            return -1;
        }
        const SarGrid *sg = &gs[gi];
        a_meas[gi] = sg->alpha;
        s_meas[gi] = SAR_SIGMA * sg->t0 * sg->t0 / (2.0 * SAR_RHO);
        /* the tolerance against the continuum: the Yee scheme's own error at this cell
         * (derived, discrete-exact), plus the 0.5 % allowed for the measurement */
        const double da = fabs(sg->alpha_d / alpha - 1.0), dtt = fabs(sg->t0_d / t_abs - 1.0);
        char q[112], src[160];
        snprintf(q, sizeof q, "attenuation alpha against the Yee-exact value, %.1f mm", cell * 1e3);
        vv_check(r, q, "1/m", sg->alpha, sg->alpha_d, VV_ERR_REL, 5e-3,
                 "0.5 %: implementation check against the discrete dispersion relation");
        snprintf(q, sizeof q, "attenuation alpha against the continuum, %.1f mm", cell * 1e3);
        snprintf(src, sizeof src,
                 "derived: Yee dispersion %.3f %% at %.0f cells per wavelength + 0.5 %%",
                 da * 100.0, sg->cells_per_lambda);
        vv_check(r, q, "1/m", sg->alpha, alpha, VV_ERR_REL, da + 5e-3, src);
        snprintf(q, sizeof q, "surface |E| per V/m incident against |t|, %.1f mm", cell * 1e3);
        snprintf(src, sizeof src, "derived: discrete transmission error %.3f %% + 0.5 %%",
                 dtt * 100.0);
        vv_check(r, q, "1", sg->t0, t_abs, VV_ERR_REL, dtt + 5e-3, src);
        snprintf(q, sizeof q, "surface SAR per (V/m)^2 incident, %.1f mm", cell * 1e3);
        snprintf(src, sizeof src, "twice the |E| tolerance (SAR goes with |E|^2): %.3f %%",
                 2.0 * (dtt + 5e-3) * 100.0);
        vv_check(r, q, "W/kg", s_meas[gi], sar0, VV_ERR_REL, 2.0 * (dtt + 5e-3), src);
    }
    /* the profiles on the finest grid */
    const SarGrid *sg = &gs[finest];
    double z[SAR_MAXP] = {0}, ec[SAR_MAXP] = {0}, er[SAR_MAXP] = {0};
    double sc[SAR_MAXP] = {0}, sref[SAR_MAXP] = {0};
    for (int j = 0; j < sg->nd; ++j) {
        z[j] = sg->depth[j] * 1e3;
        ec[j] = sg->e_abs[j];
        er[j] = t_abs * exp(-alpha * sg->depth[j]);
        sc[j] = SAR_SIGMA * ec[j] * ec[j] / (2.0 * SAR_RHO);
        sref[j] = SAR_SIGMA * er[j] * er[j] / (2.0 * SAR_RHO);
    }
    char sname[112];
    snprintf(sname, sizeof sname, "|E(z)| per V/m incident in the tissue, %.1f mm cells",
             cells[finest] * 1e3);
    vv_series(r, sname, "depth (mm)", "|E|", z, ec, er, sg->nd, 1);
    snprintf(sname, sizeof sname, "local SAR(z) = sigma |E|^2 / (2 rho) per (V/m)^2, %.1f mm cells",
             cells[finest] * 1e3);
    vv_series(r, sname, "depth (mm)", "SAR (W/kg)", z, sc, sref, sg->nd, 1);
    VvStudy *ss = NULL;
    if (!quick) {
        VvStudy *sa =
            vv_study(r, "attenuation constant alpha", "1/m", cells, a_meas, 3, alpha, 2.0, 0.0, "");
        em_study_mm(sa);
        ss = vv_study(r, "surface SAR per (V/m)^2 incident", "W/kg", cells, s_meas, 3, sar0, 2.0,
                      0.0, "");
        em_study_mm(ss);
    }
    if (ss) {
        vv_validation(r, "surface SAR per (V/m)^2 incident", "W/kg", s_meas[0], sar0, em_u_num(ss),
                      0.0, 0.0, "GCI fine / 1.25 (Celik 2008)");
    }
    vv_note(r,
            "900 MHz plane wave on eps_r = %.1f, sigma = %.2f S/m, rho = %.0f kg/m^3: n = %.4f - "
            "j%.4f, alpha = %.4f 1/m, |t| = %.5f. Surface on an H-node plane; |E(z)| by DFT over "
            "the incident spectrum; alpha and the surface |E| from a line through ln |E|. "
            "Tolerance: the Yee scheme with the semi-implicit conduction term has the exact "
            "wavenumber (2/d) asin((d/2)(W/c) sqrt(eps_r - j sigma cos(w dt/2)/(W eps0))), "
            "W = (2/dt) sin(w dt/2); E continuous at the two E nodes about the surface gives "
            "the discrete |t|. Their deviation from the continuum (second order) plus 0.5 %% "
            "for the measurement is the tolerance.",
            SAR_EPS, SAR_SIGMA, SAR_RHO, n.re, -n.im, alpha, t_abs);
    free(gs);
    return 0;
}

/* ------------------------------------------------------------------ dipole */

#define DP_CELL  1.0e-3
#define DP_HALF  30
#define DP_STEPS 400

static int run_dipole(const VvContext *ctx, VvResult *r) {
    static const int radii[3] = {8, 14, 20};
    static const double tol[3] = {0.06, 0.03, 0.03};
    HemScene s;
    hem_scene_init(&s);
    const double hw = DP_HALF * DP_CELL;
    tu_set_domain(&s, -hw, -hw, -hw, hw, hw, hw, DP_CELL);
    s.steps = DP_STEPS;
    s.courant = 0.99;
    for (int f = 0; f < 6; ++f) {
        s.boundary[f] = HEM_BC_CPML;
    }
    s.pml.cells = 10;
    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_RICKER;
    w.f0 = HEM_C0 / (50.0 * DP_CELL);
    w.amplitude = 1.0e-3;
    tu_add_source(&s, HEM_EZ, 0.0, 0.0, 0.5 * DP_CELL, &w);
    for (int i = 0; i < 3; ++i) {
        tu_add_probe(&s, HEM_EZ, radii[i] * DP_CELL, 0.0, 0.5 * DP_CELL);
    }
    HemFdtdSetup g;
    if (em_build(&s, &g, r) != 0) {
        return -1;
    }
    float *pv = NULL;
    if (em_run(&g, ctx->use_gpu, &pv, NULL, r) != 0) {
        hem_fdtd_setup_free(&g);
        return -1;
    }
    const double t0 = hem_waveform_delay(&w);
    double peak_num[3] = {0}, peak_ref[3] = {0};
    double *tx = (double *)calloc(g.steps, sizeof(double));
    double *num = (double *)calloc(g.steps, sizeof(double));
    double *ref = (double *)calloc(g.steps, sizeof(double));
    if (!tx || !num || !ref) {
        free(tx);
        free(num);
        free(ref);
        free(pv);
        hem_fdtd_setup_free(&g);
        return vv_error(r, "out of memory");
    }
    for (int ri = 0; ri < 3; ++ri) {
        const double rr = radii[ri] * DP_CELL;
        for (uint32_t k = 0; k < g.steps; ++k) {
            const double t = (double)(k + 1) * g.dt; /* E sample time */
            const double tr = t - rr / HEM_C0;
            const double x = EM_PI * w.f0 * (tr - t0);
            const double ex = exp(-x * x);
            const double I = w.amplitude * (1.0 - 2.0 * x * x) * ex;
            const double dI = w.amplitude * EM_PI * w.f0 * x * (4.0 * x * x - 6.0) * ex;
            const double Q = w.amplitude * (tr - t0) * ex;
            const double e_theta =
                DP_CELL / (4.0 * EM_PI * HEM_EPS0) *
                (dI / (HEM_C0 * HEM_C0 * rr) + I / (HEM_C0 * rr * rr) + Q / (rr * rr * rr));
            tx[k] = t * 1e9;
            ref[k] = -e_theta;
            num[k] = pv[(size_t)k * g.nprobe + (size_t)ri];
            peak_num[ri] = fmax(peak_num[ri], fabs(num[k]));
            peak_ref[ri] = fmax(peak_ref[ri], fabs(ref[k]));
        }
        char q[112], src[160];
        snprintf(q, sizeof q, "relative L2 error of Ez(t), r = %d cells", radii[ri]);
        snprintf(src, sizeof src, "val_dipole: %.0f %%%s", tol[ri] * 100.0,
                 ri == 0 ? " (1/r^3 near field of a one-cell element: O((d/r)^2) error)" : "");
        vv_check(r, q, "1", vv_l2_rel(num, ref, (int)g.steps), 0.0, VV_ERR_ABS, tol[ri], src);
        snprintf(q, sizeof q, "Ez(t) at r = %d cells (equatorial plane)", radii[ri]);
        vv_series(r, q, "t (ns)", "Ez (V/m)", tx, num, ref, (int)g.steps, 1);
    }
    const double dec_num = peak_num[1] / peak_num[2], dec_ref = peak_ref[1] / peak_ref[2];
    vv_check(r, "peak decay r = 14 -> 20 cells against the exact decay", "1", dec_num, dec_ref,
             VV_ERR_REL, 0.02, "val_dipole: 2 %");
    vv_note(r, "z-directed one-cell current element, Ricker at 50 cells per wavelength, 1 mA; "
               "1 mm cells, CPML on all faces, 400 steps. Exact field: near, intermediate and "
               "far terms of the Hertzian dipole at the retarded time.");
    free(tx);
    free(num);
    free(ref);
    free(pv);
    hem_fdtd_setup_free(&g);
    return 0;
}

/* ------------------------------------------------------------------ CPML */

#define CP_CELL     1.0e-3
#define CP_INTERIOR 24
#define CP_NPML     10
#define CP_STEPS    240
#define CP_REF_HALF 75

static void cpml_scene(HemScene *s, int half_cells, int cpml) {
    hem_scene_init(s);
    const double hw = half_cells * CP_CELL;
    tu_set_domain(s, -hw, -hw, -hw, hw, hw, hw, CP_CELL);
    s->steps = CP_STEPS;
    s->courant = 0.99;
    for (int f = 0; f < 6; ++f) {
        s->boundary[f] = cpml ? HEM_BC_CPML : HEM_BC_PEC;
    }
    s->pml.cells = CP_NPML;
    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_RICKER;
    w.f0 = HEM_C0 / (30.0 * CP_CELL);
    w.amplitude = 1.0;
    tu_add_source(s, HEM_EZ, 0.0, 0.0, 0.0, &w);
    const double e = (CP_INTERIOR / 2 - 2) * CP_CELL;
    tu_add_probe(s, HEM_EZ, e, 0.0, 0.0);
    tu_add_probe(s, HEM_EZ, e, e, 0.0);
    tu_add_probe(s, HEM_EX, e, e, e);
    tu_add_probe(s, HEM_EZ, e, e, e);
}

static int run_cpml(const VvContext *ctx, VvResult *r) {
    (void)ctx;
    static const char *const names[4] = {"face (Ez)", "edge (Ez)", "corner (Ex)", "corner (Ez)"};
    HemScene st, sr;
    cpml_scene(&st, CP_INTERIOR / 2, 1);
    cpml_scene(&sr, CP_REF_HALF, 0);
    HemFdtdSetup gt, gr;
    if (em_build(&st, &gt, r) != 0) {
        hem_scene_free(&sr);
        return -1;
    }
    if (em_build(&sr, &gr, r) != 0) {
        hem_fdtd_setup_free(&gt);
        return -1;
    }
    vv_progress(ctx, "CPML: test domain and the large reference");
    float *pt = NULL, *pr = NULL;
    /* the ctest has no GPU variant: CPU reference solver */
    if (em_run(&gt, 0, &pt, NULL, r) != 0 || em_run(&gr, 0, &pr, NULL, r) != 0) {
        free(pt);
        hem_fdtd_setup_free(&gt);
        hem_fdtd_setup_free(&gr);
        return -1;
    }
    double *tx = (double *)calloc(gt.steps, sizeof(double));
    double *a = (double *)calloc(gt.steps, sizeof(double));
    double *b = (double *)calloc(gt.steps, sizeof(double));
    for (uint32_t p = 0; p < gt.nprobe && tx && a && b; ++p) {
        double ref = 0.0, diff = 0.0;
        int finite = 1;
        for (uint32_t k = 0; k < gt.steps; ++k) {
            const double x = pt[(size_t)k * gt.nprobe + p], y = pr[(size_t)k * gr.nprobe + p];
            finite = finite && isfinite(x) && isfinite(y);
            ref = fmax(ref, fabs(y));
            diff = fmax(diff, fabs(x - y));
            tx[k] = (k + 1.0) * gt.dt * 1e9;
            a[k] = x;
            b[k] = y;
        }
        char q[112];
        snprintf(q, sizeof q, "CPML reflection max|E - E_ref| / max|E_ref|, %s", names[p]);
        const double db = finite && ref > 0.0 ? em_db20(diff / ref + 1e-30) : INFINITY;
        vv_check(r, q, "dB", db, 0.0, VV_ERR_UPPER, -60.0, "val_cpml: below -60 dB");
        if (p == 0) {
            vv_series(r, "Ez at the face probe: CPML domain against the large reference", "t (ns)",
                      "Ez (V/m)", tx, a, b, (int)gt.steps, 1);
        }
    }
    vv_note(r, "24-cell interior with 10 CPML cells; probes 2 cells inside the interface (face, "
               "edge, corner); reference: a 150-cell PEC box whose walls cannot reflect back "
               "within 240 steps. A grid convergence study does not apply: the reflection of a "
               "graded CPML is set by its profile and thickness in cells, not by the cell size.");
    free(tx);
    free(a);
    free(b);
    free(pt);
    free(pr);
    hem_fdtd_setup_free(&gt);
    hem_fdtd_setup_free(&gr);
    return 0;
}

/* ------------------------------------------------------------------ dispersive half-spaces */

static void disp_scene(HemScene *s, const HemMaterial *m) {
    pw_scene(s, 1e-3, 0.6, 2400, 12, 0.10, 6.0e9);
    s->plane_wave.box_max[0] = s->plane_wave.box_max[1] = 1.0;
    if (m) {
        slab(s, hem_scene_add_material(s, m), 0.25, 10.0);
    }
    tu_add_probe(s, HEM_EX, 2e-3, 2e-3, 0.05); /* scattered field */
    tu_add_probe(s, HEM_EX, 2e-3, 2e-3, 0.20); /* incident (reference) */
}

/* |(1 - n) / (1 + n)| with n the principal square root of eps = er + j ei */
static double fresnel_abs(double er, double ei) {
    const Cx n = csqrt_(cx(er, ei));
    return cabs_(cdiv(csub(cx(1.0, 0.0), n), cadd(cx(1.0, 0.0), n)));
}

static int run_dispersive(const VvContext *ctx, VvResult *r) {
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
    static const double tol[3] = {0.02, 0.02, 0.03};
    static const char *const short_name[3] = {"Drude", "Lorentz", "Debye"};
    static const char *const label[3] = {"Drude (fp 8 GHz, gamma 2 GHz)",
                                         "Lorentz (eps_inf 2, d_eps 2, f0 12 GHz)",
                                         "Debye (eps_inf 3, d_eps 5, tau 30 ps)"};
    HemScene sr;
    disp_scene(&sr, NULL);
    HemFdtdSetup gr;
    if (em_build(&sr, &gr, r) != 0) {
        return -1;
    }
    float *pr = NULL;
    vv_progress(ctx, "dispersive half-spaces: reference run");
    if (em_run(&gr, ctx->use_gpu, &pr, NULL, r) != 0) {
        hem_fdtd_setup_free(&gr);
        return -1;
    }
    enum { NF = 49 };
    for (int mi = 0; mi < 3; ++mi) {
        vv_progress(ctx, "dispersive half-space: %s", short_name[mi]);
        HemScene st;
        disp_scene(&st, &mats[mi]);
        HemFdtdSetup gt;
        float *pt = NULL;
        if (em_build(&st, &gt, r) != 0) {
            free(pr);
            hem_fdtd_setup_free(&gr);
            return -1;
        }
        if (em_run(&gt, ctx->use_gpu, &pt, NULL, r) != 0) {
            free(pr);
            hem_fdtd_setup_free(&gr);
            hem_fdtd_setup_free(&gt);
            return -1;
        }
        double worst = 0.0;
        for (int fi = 0; fi < 7; ++fi) {
            const double f = (3.0 + fi) * 1e9;
            const double R = em_amp(pt, gt.nprobe, 0, gt.steps, gt.dt, f) /
                             em_amp(pr, gr.nprobe, 1, gr.steps, gr.dt, f);
            double er = 0.0, ei = 0.0;
            hem_material_eps(&mats[mi], f, &er, &ei);
            worst = fmax(worst, isfinite(R) ? fabs(R - fresnel_abs(er, ei)) : INFINITY);
        }
        char q[112], src[160];
        snprintf(q, sizeof q, "largest |R - exact|, %s, 3..9 GHz (7 frequencies)", short_name[mi]);
        snprintf(src, sizeof src, "val_dispersive: %.2f absolute%s", tol[mi],
                 mi == 2 ? " (explicit exponential Debye update lags E by half a step)" : "");
        vv_check(r, q, "1", worst, 0.0, VV_ERR_ABS, tol[mi], src);
        double fx[NF] = {0}, rc[NF] = {0}, rx[NF] = {0};
        for (int i = 0; i < NF; ++i) {
            const double f = 3e9 + 0.125e9 * i;
            double er = 0.0, ei = 0.0;
            hem_material_eps(&mats[mi], f, &er, &ei);
            fx[i] = f * 1e-9;
            rc[i] = em_amp(pt, gt.nprobe, 0, gt.steps, gt.dt, f) /
                    em_amp(pr, gr.nprobe, 1, gr.steps, gr.dt, f);
            rx[i] = fresnel_abs(er, ei);
        }
        snprintf(q, sizeof q, "|R(f)|, %s half-space", label[mi]);
        vv_series(r, q, "f (GHz)", "|R|", fx, rc, rx, NF, 1);
        free(pt);
        hem_fdtd_setup_free(&gt);
    }
    vv_note(r, "As val_fresnel (1 mm cells, 2400 steps); the exact reflection is the complex "
               "Fresnel coefficient (1 - n)/(1 + n) with eps(w) from hem_material_eps.");
    free(pr);
    hem_fdtd_setup_free(&gr);
    return 0;
}

/* ------------------------------------------------------------------ absorber */

#define AB_CELL  0.5e-3
#define AB_EPS   4.0
#define AB_SIGMA 1.0
#define AB_THICK 5.25e-3
#define AB_MET   0.085

static void absorber_scene(HemScene *s, int with_layer) {
    pw_scene(s, AB_CELL, 0.12, 4200, 12, 0.03, 6.0e9);
    if (with_layer) {
        HemMaterial m;
        memset(&m, 0, sizeof m);
        snprintf(m.name, sizeof m.name, "absorber");
        m.eps_r = AB_EPS;
        m.mu_r = 1.0;
        m.sigma = AB_SIGMA;
        slab(s, hem_scene_add_material(s, &m), AB_MET - AB_THICK, AB_MET);
        slab(s, HEM_MATERIAL_PEC, AB_MET, 10.0);
    }
    tu_add_probe(s, HEM_EX, 2 * AB_CELL, 2 * AB_CELL, 0.01); /* scattered-field region */
    tu_add_probe(s, HEM_EX, 2 * AB_CELL, 2 * AB_CELL, 0.06); /* incident (reference run) */
}

/* |R| of a PEC-backed layer at normal incidence (e^{jwt} convention) */
static double absorber_r(double f) {
    const double w = 2.0 * EM_PI * f, eta0 = HEM_MU0 * HEM_C0;
    const Cx n = csqrt_(cx(AB_EPS, -AB_SIGMA / (w * HEM_EPS0)));
    const Cx eta = cdiv(cx(eta0, 0), n);
    const Cx kd = cmul(n, cx(w / HEM_C0 * AB_THICK, 0));
    const Cx zin = cmul(cmul(cx(0, 1), eta), ctan_(kd));
    return cabs_(cdiv(cx(zin.re - eta0, zin.im), cx(zin.re + eta0, zin.im)));
}

static int run_absorber(const VvContext *ctx, VvResult *r) {
    HemScene sr, st;
    absorber_scene(&sr, 0);
    absorber_scene(&st, 1);
    HemFdtdSetup gr, gt;
    if (em_build(&sr, &gr, r) != 0) {
        hem_scene_free(&st);
        return -1;
    }
    if (em_build(&st, &gt, r) != 0) {
        hem_fdtd_setup_free(&gr);
        return -1;
    }
    vv_progress(ctx, "Dallenbach absorber: reference and layer runs");
    float *pr = NULL, *pt = NULL;
    if (em_run(&gr, ctx->use_gpu, &pr, NULL, r) != 0 ||
        em_run(&gt, ctx->use_gpu, &pt, NULL, r) != 0) {
        free(pr);
        hem_fdtd_setup_free(&gr);
        hem_fdtd_setup_free(&gt);
        return -1;
    }
    const size_t np = gr.nprobe, N = gr.steps;
    double worst = 0.0;
    for (int fi = 0; fi <= 14; ++fi) {
        const double f = (3.0 + 0.5 * fi) * 1e9;
        const double R = em_amp(pt, np, 0, N, gt.dt, f) / em_amp(pr, np, 1, N, gr.dt, f);
        worst = fmax(worst, isfinite(R) ? fabs(R - absorber_r(f)) : INFINITY);
    }
    vv_check(r, "largest |R - exact|, 3..10 GHz (15 frequencies)", "1", worst, 0.0, VV_ERR_ABS,
             0.03, "val_absorber: 0.03 absolute");
    enum { NF = 57 };
    double fx[NF] = {0}, rc[NF] = {0}, rx[NF] = {0}, rcd[NF] = {0}, rxd[NF] = {0};
    double fmin_c = 1.0, fmin_x = 1.0, f_c = 0.0, f_x = 0.0;
    for (int i = 0; i < NF; ++i) {
        const double f = 3e9 + 0.125e9 * i;
        fx[i] = f * 1e-9;
        rc[i] = em_amp(pt, np, 0, N, gt.dt, f) / em_amp(pr, np, 1, N, gr.dt, f);
        rx[i] = absorber_r(f);
        rcd[i] = em_db20(rc[i]);
        rxd[i] = em_db20(rx[i]);
        if (rc[i] < fmin_c) {
            fmin_c = rc[i];
            f_c = fx[i];
        }
        if (rx[i] < fmin_x) {
            fmin_x = rx[i];
            f_x = fx[i];
        }
    }
    vv_series(r, "|R(f)| of the metal-backed lossy layer", "f (GHz)", "|R|", fx, rc, rx, NF, 1);
    vv_series(r, "|R(f)| of the metal-backed lossy layer, in dB", "f (GHz)", "|R| (dB)", fx, rcd,
              rxd, NF, 1);
    vv_note(r,
            "eps_r = 4, sigma = 1 S/m, d = 5.25 mm on PEC (0.5 mm cells, the front face an "
            "H-node plane, the metal an E-node plane); exact |R| from the transmission-line "
            "input impedance j eta tan(k d). Deepest null on the 0.125 GHz sampling: FDTD "
            "%.1f dB at %.3f GHz, exact %.1f dB at %.3f GHz.",
            em_db20(fmin_c), f_c, em_db20(fmin_x), f_x);
    free(pr);
    free(pt);
    hem_fdtd_setup_free(&gr);
    hem_fdtd_setup_free(&gt);
    return 0;
}

/* ------------------------------------------------------------------ sheets */

#define SH_ETA0 376.730313

/* kind 0: no sheet, 1: resistive, 2: PEC */
static void sheet_scene(HemScene *s, int kind, double rs) {
    pw_scene(s, 1e-3, 0.6, 2000, 12, 0.10, 6.0e9);
    if (kind) {
        HemShape sh;
        memset(&sh, 0, sizeof sh);
        sh.type = HEM_SHAPE_SHEET;
        sh.material = kind == 2 ? HEM_MATERIAL_PEC : HEM_MATERIAL_VACUUM;
        sh.sheet_resistance = kind == 1 ? rs : 0.0;
        sh.min[0] = sh.min[1] = -1.0;
        sh.max[0] = sh.max[1] = 1.0;
        sh.min[2] = sh.max[2] = 0.25;
        hem_scene_add_shape(s, &sh);
    }
    tu_add_probe(s, HEM_EX, 2e-3, 2e-3, 0.05);
    tu_add_probe(s, HEM_EX, 2e-3, 2e-3, 0.20);
    tu_add_probe(s, HEM_EX, 2e-3, 2e-3, 0.30);
    tu_add_probe(s, HEM_EX, 2e-3, 2e-3, 0.45); /* the reflected path's free-space equivalent */
}

static int run_sheet(const VvContext *ctx, VvResult *r) {
    const double rs_list[2] = {SH_ETA0 / 2.0, 50.0};
    HemFdtdSetup g[4];
    float *p[4] = {NULL, NULL, NULL, NULL};
    int built = 0, rc = 0;
    for (int k = 0; k < 4 && rc == 0; ++k) {
        HemScene s;
        sheet_scene(&s, k == 0 ? 0 : (k < 3 ? 1 : 2), k == 1 || k == 2 ? rs_list[k - 1] : 0.0);
        vv_progress(ctx, "sheets: run %d of 4", k + 1);
        rc = em_build(&s, &g[k], r);
        if (rc == 0) {
            ++built;
            rc = em_run(&g[k], ctx->use_gpu, &p[k], NULL, r);
        }
    }
    if (rc == 0) {
        const size_t np = g[0].nprobe, N = g[0].steps;
        const double dt = g[0].dt;
        enum { NF = 49 };
        for (int k = 1; k < 4; ++k) {
            const double rs = k < 3 ? rs_list[k - 1] : 0.0;
            const double r_th = k < 3 ? SH_ETA0 / (SH_ETA0 + 2.0 * rs) : 1.0;
            const double t_th = k < 3 ? 2.0 * rs / (SH_ETA0 + 2.0 * rs) : 0.0;
            char label[48];
            if (k < 3) {
                snprintf(label, sizeof label, "%.1f ohm/sq sheet", rs);
            } else {
                snprintf(label, sizeof label, "PEC sheet");
            }
            double wr = 0.0, wt = 0.0;
            for (int fi = 0; fi < 4; ++fi) {
                const double f = (3.0 + 2.0 * fi) * 1e9;
                const double inc = em_amp(p[0], np, 1, N, dt, f);
                const double R = em_amp(p[k], np, 0, N, dt, f) / inc;
                const double T = em_amp(p[k], np, 2, N, dt, f) / inc;
                wr = fmax(wr, isfinite(R) ? fabs(R - r_th) / r_th : INFINITY);
                wt = fmax(wt, isfinite(T) ? (t_th > 0.0 ? fabs(T - t_th) / t_th : T) : INFINITY);
            }
            char q[112];
            snprintf(q, sizeof q, "largest relative error of |R|, %s, 3/5/7/9 GHz", label);
            vv_check(r, q, "1", wr, 0.0, VV_ERR_ABS, 0.02, "val_sheet: 2 %");
            if (t_th > 0.0) {
                snprintf(q, sizeof q, "largest relative error of |T|, %s, 3/5/7/9 GHz", label);
                vv_check(r, q, "1", wt, 0.0, VV_ERR_ABS, 0.02, "val_sheet: 2 %");
            } else {
                snprintf(q, sizeof q, "largest |T|, %s, 3/5/7/9 GHz", label);
                vv_check(r, q, "1", wt, 0.0, VV_ERR_UPPER, 1e-3, "val_sheet: |T| < 1e-3 for PEC");
            }
            double fx[NF] = {0}, rcm[NF] = {0}, rrf[NF] = {0}, tcm[NF] = {0}, trf[NF] = {0};
            for (int i = 0; i < NF; ++i) {
                const double f = 3e9 + 0.125e9 * i;
                const double inc = em_amp(p[0], np, 1, N, dt, f);
                fx[i] = f * 1e-9;
                rcm[i] = em_amp(p[k], np, 0, N, dt, f) / inc;
                tcm[i] = em_amp(p[k], np, 2, N, dt, f) / inc;
                rrf[i] = r_th;
                trf[i] = t_th;
            }
            /* flat curves: plotted, and compared by FSV as pulses below */
            snprintf(q, sizeof q, "|R(f)|, %s", label);
            vv_series(r, q, "f (GHz)", "|R|", fx, rcm, rrf, NF, 0);
            snprintf(q, sizeof q, "|T(f)|, %s", label);
            vv_series(r, q, "f (GHz)", "|T|", fx, tcm, trf, NF, 0);
            snprintf(q, sizeof q, "reflected pulse against r Einc, %s", label);
            pulse_series(r, q, p[k], 0, p[0], 3, np, N, dt, -r_th);
            if (t_th > 0.0) {
                snprintf(q, sizeof q, "transmitted pulse against t Einc, %s", label);
                pulse_series(r, q, p[k], 2, p[0], 2, np, N, dt, t_th);
            }
        }
        vv_note(r, "Zero-thickness sheets across the period at z = 0.25 m, 1 mm cells (as "
                   "val_fresnel). Resistive sheet: r = -eta0/(eta0 + 2 Rs), "
                   "t = 2 Rs/(eta0 + 2 Rs); PEC: r = -1, t = 0. FSV compares the reflected and "
                   "transmitted pulses with r and t times the incident pulse (a flat |R(f)| has "
                   "no features for FSV).");
    }
    for (int k = 0; k < 4; ++k) {
        free(p[k]);
        if (k < built) {
            hem_fdtd_setup_free(&g[k]);
        }
    }
    return rc;
}

/* ------------------------------------------------------------------ ports */

#define PT_CELL 1.0e-3
#define PT_NY   4
#define PT_NZ   8
#define PT_LX   0.30
#define PT_X1   0.10
#define PT_X2   0.20
#define PT_R    300.0
#define PT_NF   29 /* 1..8 GHz in 0.25 GHz; every 4th is a ctest frequency */

static int run_ports(const VvContext *ctx, VvResult *r) {
    HemScene s;
    hem_scene_init(&s);
    tu_set_domain(&s, 0, 0, 0, PT_LX, PT_NY * PT_CELL, PT_NZ * PT_CELL, PT_CELL);
    s.steps = 4000;
    s.courant = 0.99;
    s.boundary[HEM_FACE_XMIN] = s.boundary[HEM_FACE_XMAX] = HEM_BC_CPML;
    s.boundary[HEM_FACE_YMIN] = s.boundary[HEM_FACE_YMAX] = HEM_BC_PERIODIC;
    s.pml.cells = 12;
    for (int k = 0; k < 2; ++k) {
        HemPort port;
        memset(&port, 0, sizeof port);
        snprintf(port.name, sizeof port.name, "P%d", k + 1);
        port.axis = 2;
        port.min[0] = port.max[0] = k == 0 ? PT_X1 : PT_X2;
        port.min[1] = 0.0;
        port.max[1] = PT_NY * PT_CELL;
        port.min[2] = 0.0;
        port.max[2] = PT_NZ * PT_CELL;
        port.impedance = PT_R;
        port.wave.type = HEM_WAVE_GAUSSIAN;
        port.wave.f_max = 12e9;
        port.wave.amplitude = 1.0;
        hem_scene_add_port(&s, &port);
    }
    s.sparams.nfreq = PT_NF;
    s.sparams.f_start = 1e9;
    s.sparams.f_stop = 8e9;
    char err[256] = "";
    HemSParams sp;
    vv_progress(ctx, "ports: one run per port");
    if (hem_sp_compute(&s, ctx->use_gpu, &sp, err, sizeof err) != 0) {
        hem_scene_free(&s);
        return vv_error(r, "S-parameters: %.200s", err);
    }
    const double eta = HEM_MU0 * HEM_C0;
    const double Z = eta * (PT_NZ * PT_CELL) / (PT_NY * PT_CELL);
    const double dt = hem_scene_dt(&s), L = PT_X2 - PT_X1;
    hem_scene_free(&s);
    const int nf = sp.nfreq < PT_NF ? sp.nfreq : PT_NF;
    double fx[PT_NF] = {0}, m11[PT_NF] = {0}, m11x[PT_NF] = {0}, m21[PT_NF] = {0};
    double m21x[PT_NF] = {0}, a11[PT_NF] = {0}, a11x[PT_NF] = {0}, a21[PT_NF] = {0};
    double a21x[PT_NF] = {0};
    double w11 = 0.0, w21 = 0.0, wph = 0.0;
    for (int fi = 0; fi < nf; ++fi) {
        const double f = sp.freq[fi];
        const double w = 2.0 * EM_PI * f;
        const double beta =
            2.0 / PT_CELL * asin(fmin(PT_CELL / (HEM_C0 * dt) * sin(0.5 * w * dt), 1.0));
        const double ZL2 = 1.0 / (1.0 / PT_R + 1.0 / Z);
        const Cx G2 = cx((ZL2 - Z) / (ZL2 + Z), 0.0);
        const Cx e2 = cmul(G2, cexpj(-2.0 * beta * L));
        const Cx Zin = cmul(cx(Z, 0.0), cdiv(cadd(cx(1, 0), e2), csub(cx(1, 0), e2)));
        const Cx Z1 = cdiv(cmul(cx(Z, 0), Zin), cadd(cx(Z, 0), Zin));
        const Cx V1 = cdiv(Z1, cadd(Z1, cx(PT_R, 0)));
        const Cx V2 =
            cdiv(cmul(cmul(V1, cadd(cx(1, 0), G2)), cexpj(-beta * L)), cadd(cx(1, 0), e2));
        const Cx S11x = csub(cmul(cx(2, 0), V1), cx(1, 0));
        const Cx S21x = cmul(cx(2, 0), V2);
        fx[fi] = f * 1e-9;
        m11[fi] = hypot(sp.s[fi][0][0][0], sp.s[fi][0][0][1]);
        m21[fi] = hypot(sp.s[fi][1][0][0], sp.s[fi][1][0][1]);
        m11x[fi] = cabs_(S11x);
        m21x[fi] = cabs_(S21x);
        a11[fi] = atan2(sp.s[fi][0][0][1], sp.s[fi][0][0][0]);
        a21[fi] = atan2(sp.s[fi][1][0][1], sp.s[fi][1][0][0]);
        a11x[fi] = atan2(S11x.im, S11x.re);
        a21x[fi] = atan2(S21x.im, S21x.re);
        const double fg = f * 1e-9;
        if (fabs(fg - floor(fg + 0.5)) < 1e-6) { /* the ctest frequencies, 1..8 GHz */
            double dph = a21[fi] - a21x[fi];
            while (dph > EM_PI) {
                dph -= 2.0 * EM_PI;
            }
            while (dph < -EM_PI) {
                dph += 2.0 * EM_PI;
            }
            w11 = fmax(w11, isfinite(m11[fi]) ? fabs(m11[fi] - m11x[fi]) : INFINITY);
            w21 = fmax(w21, isfinite(m21[fi]) ? fabs(m21[fi] - m21x[fi]) : INFINITY);
            wph = fmax(wph, isfinite(dph) ? fabs(dph) * 180.0 / EM_PI : INFINITY);
        }
    }
    vv_check(r, "largest ||S11| - exact|, 1..8 GHz (8 frequencies)", "1", w11, 0.0, VV_ERR_ABS,
             0.02, "val_ports: 0.02");
    vv_check(r, "largest ||S21| - exact|, 1..8 GHz (8 frequencies)", "1", w21, 0.0, VV_ERR_ABS,
             0.02, "val_ports: 0.02");
    vv_check(r, "largest |arg S21 - exact|, 1..8 GHz (8 frequencies)", "deg", wph, 0.0, VV_ERR_ABS,
             2.0, "val_ports: 2 degrees");
    double recip = 0.0, sym = 0.0;
    for (int fi = 0; fi < sp.nfreq; ++fi) {
        recip = fmax(recip, hypot(sp.s[fi][1][0][0] - sp.s[fi][0][1][0],
                                  sp.s[fi][1][0][1] - sp.s[fi][0][1][1]));
        sym = fmax(sym, hypot(sp.s[fi][0][0][0] - sp.s[fi][1][1][0],
                              sp.s[fi][0][0][1] - sp.s[fi][1][1][1]));
    }
    vv_check(r, "reciprocity max |S21 - S12|", "1", recip, 0.0, VV_ERR_ABS, 1e-3,
             "val_ports: 1e-3");
    vv_check(r, "symmetry max |S11 - S22|", "1", sym, 0.0, VV_ERR_ABS, 1e-3, "val_ports: 1e-3");
    unwrap(a11, nf);
    unwrap(a11x, nf);
    unwrap(a21, nf);
    unwrap(a21x, nf);
    for (int fi = 0; fi < nf; ++fi) {
        a11[fi] *= 180.0 / EM_PI;
        a11x[fi] *= 180.0 / EM_PI;
        a21[fi] *= 180.0 / EM_PI;
        a21x[fi] *= 180.0 / EM_PI;
    }
    vv_series(r, "|S11(f)|", "f (GHz)", "|S11|", fx, m11, m11x, nf, 1);
    vv_series(r, "|S21(f)|", "f (GHz)", "|S21|", fx, m21, m21x, nf, 1);
    vv_series(r, "arg S11(f), unwrapped", "f (GHz)", "phase (deg)", fx, a11, a11x, nf, 1);
    vv_series(r, "arg S21(f), unwrapped", "f (GHz)", "phase (deg)", fx, a21, a21x, nf, 1);
    vv_note(r,
            "Two 300 ohm sheet ports 100 mm apart on a parallel-plate line (Z = %.1f ohm per "
            "4-cell period, periodic in y, CPML at both ends), 1 mm cells. Exact: each port a "
            "shunt element on an infinite line, beta from the Yee dispersion relation. The "
            "phase of S11 is compared as a curve (FSV) only: val_ports checks its magnitude.",
            Z);
    hem_sp_free(&sp);
    return 0;
}

/* ------------------------------------------------------------------ the cases */

const VvCase vv_cases_em[] = {
    {.id = "em.cavity",
     .title = "Rectangular PEC cavity resonances",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.1",
     .clause = "code verification against an analytic solution and the discrete (Yee) "
               "dispersion relation; GCI and E with u_val on the f_110 resonance",
     .reference = "f = c/2 sqrt((m/a)^2 + (n/b)^2 + (p/d)^2); Yee: sin^2(w dt/2)/(c dt)^2 = "
                  "sum sin^2(k_i d/2)/d^2 (Taflove and Hagness, Computational "
                  "Electrodynamics, 3rd ed., 2005, ch. 4)",
     .quantity = "TE/TM 110, 101, 111 resonance frequencies",
     .tolerance = "0.5 % against analytic, 0.05 % against Yee-exact (val_cavity)",
     .grids = "quick: 10 mm; full: 10, 5, 2.5 mm (r = 2), same physical time",
     .ctest = "validation.cavity.cpu, validation.cavity.gpu",
     .quick = 1,
     .gpu = 1,
     .run = run_cavity},
    {.id = "em.mie_rcs",
     .title = "Dielectric sphere bistatic RCS against the Mie series",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.2",
     .clause = "canonical scattering problem (sphere RCS); curves compared by FSV "
               "(IEEE 1597.1); GCI on the backscatter",
     .reference = "Mie series (Bohren and Huffman, Absorption and Scattering of Light by "
                  "Small Particles, 1983, BHMIE) at the volume-equivalent radius",
     .quantity = "E- and H-plane RCS (dBsm) against theta at 4, 6 and 8 GHz",
     .tolerance = "1 dB on points within 20 dB of the cut's peak (val_rcs)",
     .grids = "full: 1 mm (checks), 0.75 and 0.5 mm (study); eps_r = 4, a = 12 mm",
     .ctest = "validation.rcs.cpu, validation.rcs.gpu",
     .quick = 0,
     .gpu = 1,
     .run = em_run_mie_rcs},
    {.id = "em.pec_sphere_rcs",
     .title = "PEC sphere bistatic RCS against the Mie series (conformal)",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.2",
     .clause = "canonical scattering problem (PEC sphere RCS); curves compared by FSV "
               "(IEEE 1597.1); GCI on the backscatter",
     .reference = "Mie series of a perfectly conducting sphere, a_n = psi_n'(ka)/xi_n'(ka), "
                  "b_n = psi_n(ka)/xi_n(ka) (Bohren and Huffman 1983, sec. 4.4; Ruck et al., "
                  "Radar Cross Section Handbook, 1970)",
     .quantity = "E- and H-plane RCS (dBsm) against theta at 4, 6 and 8 GHz",
     .tolerance = "1 dB on points within 20 dB of the cut's peak (the val_rcs criterion)",
     .grids = "full: 1 mm (checks), 0.75 and 0.5 mm (study); a = 12 mm, Courant 0.5",
     .ctest = "none (report case; conformal PEC is checked by validation.conformal)",
     .quick = 0,
     .gpu = 0,
     .run = em_run_pec_sphere},
    {.id = "em.fresnel",
     .title = "Plane wave on a dielectric half-space (Fresnel)",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.1",
     .clause = "code verification against an analytic solution; |R(f)| and |T(f)| compared "
               "by FSV; GCI on |T| at 6 GHz",
     .reference = "Fresnel coefficients at normal incidence, r = (1 - n)/(1 + n), t = 2/(1 + n)",
     .quantity = "|R(f)|, |T(f)| 3..9 GHz; TF/SF leakage; DFT monitor",
     .tolerance = "2 % (val_fresnel); leakage below -60 dB; DFT monitor 1e-3",
     .grids = "quick: 1 mm; full: 2, 1, 0.5 mm (r = 2)",
     .ctest = "validation.fresnel.cpu, validation.fresnel.gpu",
     .quick = 1,
     .gpu = 1,
     .run = run_fresnel},
    {.id = "em.sar_halfspace",
     .title = "Plane wave into a lossy tissue half-space at 900 MHz (SAR)",
     .domain = "Electromagnetics",
     .standard = "IEC/IEEE 62704-1",
     .clause = "in the spirit of the standard's FDTD code-verification tests (plane-wave "
               "propagation in a lossy medium); the clause numbering of the 2026 edition "
               "could not be confirmed and is not cited. GCI; E and u_val",
     .reference = "analytic transmission t = 2/(1 + n) and attenuation alpha = (w/c) |Im n| "
                  "of a lossy half-space; SAR = sigma |E|^2 / (2 rho)",
     .quantity = "|E(z)| and local SAR(z) (FSV), alpha, surface |E| and SAR",
     .tolerance = "derived: the Yee scheme's discrete-exact error at each cell + 0.5 %; 0.5 % "
                  "against the discrete-exact values",
     .grids = "quick: 2, 1 mm; full: 2, 1, 0.5 mm (r = 2)",
     .ctest = "none (report case; the propagation scene of validation.fresnel with loss)",
     .quick = 1,
     .gpu = 0,
     .run = run_sar},
    {.id = "em.dipole",
     .title = "Hertzian dipole field in the time domain",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.1",
     .clause = "code verification against an exact solution; waveforms compared by FSV",
     .reference = "exact time-domain field of a current element (near, intermediate and far "
                  "terms; Jackson, Classical Electrodynamics, 3rd ed., 1999, sec. 9.2)",
     .quantity = "Ez(t) at 8, 14 and 20 cells on the equatorial plane; peak decay",
     .tolerance = "relative L2 6 % at 8 cells, 3 % at 14 and 20 cells; decay 2 % (val_dipole)",
     .grids = "1 mm cells, 60^3 interior, 400 steps",
     .ctest = "validation.dipole.cpu, validation.dipole.gpu",
     .quick = 1,
     .gpu = 1,
     .run = run_dipole},
    {.id = "em.cpml",
     .title = "CPML reflection",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.1",
     .clause = "code verification of the absorbing boundary against a reflection-free "
               "reference run; the waveform compared by FSV; GCI not applicable",
     .reference = "the same source in a domain large enough that no reflection returns "
                  "(Roden and Gedney, Microw. Opt. Technol. Lett. 27(5) 334-339, 2000)",
     .quantity = "max |E - E_ref| / max |E_ref| at face, edge and corner probes (dB)",
     .tolerance = "below -60 dB (val_cpml)",
     .grids = "1 mm cells, 24^3 interior, 10 CPML cells; reference 150^3",
     .ctest = "validation.cpml.cpu",
     .quick = 0,
     .gpu = 0,
     .run = run_cpml},
    {.id = "em.dispersive",
     .title = "Dispersive half-spaces: Drude, Lorentz and Debye",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.1",
     .clause = "code verification against an exact frequency-domain solution; |R(f)| "
               "compared by FSV",
     .reference = "complex Fresnel coefficient (1 - n)/(1 + n), n = sqrt(eps(w)) of the pole "
                  "model (hem_material_eps)",
     .quantity = "|R(f)| 3..9 GHz for each material",
     .tolerance = "0.02 absolute (Drude, Lorentz), 0.03 (Debye) (val_dispersive)",
     .grids = "1 mm cells, 2400 steps",
     .ctest = "validation.dispersive.cpu, validation.dispersive.gpu",
     .quick = 1,
     .gpu = 1,
     .run = run_dispersive},
    {.id = "em.absorber",
     .title = "Dallenbach absorber (metal-backed lossy layer)",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.1",
     .clause = "code verification against an exact solution; |R(f)| compared by FSV",
     .reference = "transmission-line input impedance Zin = j eta tan(k d) of a PEC-backed "
                  "layer, R = (Zin - eta0)/(Zin + eta0)",
     .quantity = "|R(f)| 3..10 GHz (linear and dB)",
     .tolerance = "0.03 absolute (val_absorber)",
     .grids = "0.5 mm cells, 4200 steps",
     .ctest = "validation.absorber.cpu, validation.absorber.gpu",
     .quick = 1,
     .gpu = 1,
     .run = run_absorber},
    {.id = "em.sheet",
     .title = "Resistive and PEC sheets at normal incidence",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.1",
     .clause = "code verification against an exact solution; |R(f)|, |T(f)| compared by FSV",
     .reference = "r = -eta0/(eta0 + 2 Rs), t = 2 Rs/(eta0 + 2 Rs); PEC r = -1, t = 0",
     .quantity = "|R|, |T| for 188.4 and 50 ohm/sq sheets and a PEC sheet",
     .tolerance = "2 %; |T| < 1e-3 for PEC (val_sheet)",
     .grids = "1 mm cells, 2000 steps",
     .ctest = "validation.sheet.cpu, validation.sheet.gpu",
     .quick = 1,
     .gpu = 1,
     .run = run_sheet},
    {.id = "em.ports",
     .title = "Lumped ports: S-parameters on a parallel-plate line",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.1",
     .clause = "code verification against an analytic network model; magnitude and phase "
               "compared by FSV",
     .reference = "two shunt resistors on an infinite TEM line, beta from the Yee dispersion",
     .quantity = "|S11|, |S21|, arg S11, arg S21 1..8 GHz; reciprocity, symmetry",
     .tolerance = "|S| 0.02, arg S21 2 degrees, reciprocity and symmetry 1e-3 (val_ports)",
     .grids = "1 mm cells, 4000 steps per port",
     .ctest = "validation.ports.cpu, validation.ports.gpu",
     .quick = 1,
     .gpu = 1,
     .run = run_ports},
    {.id = "em.thinwire",
     .title = "Thin-wire model: coaxial-like TEM line impedance",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.1",
     .clause = "code verification against an analytic impedance; GCI not applicable",
     .reference = "Z0 = 60 ln(R/r), R = Gamma(1/4)^2/(4 pi^1.5) D (conformal radius of the "
                  "square); Umashankar, Taflove, Beker, IEEE Trans. AP 35(11) 1248-1257 (1987)",
     .quantity = "Z0 for r = 0.05 and 0.25 cells; their difference; long-run stability",
     .tolerance = "2.5 %, difference 3 %; late/early peak < 3 (val_thinwire)",
     .grids = "1 mm cells, 40 mm square tube",
     .ctest = "validation.thinwire.cpu, validation.thinwire.gpu",
     .quick = 0,
     .gpu = 1,
     .run = em_run_thinwire},
    {.id = "em.conformal",
     .title = "Spherical cavity: staircase against conformal PEC",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.1",
     .clause = "code verification against analytic resonances; GCI for both meshings",
     .reference = "TM101 k a = 2.743707, TE101 k a = 4.493409 (Harrington, Time-Harmonic "
                  "Electromagnetic Fields, 1961, sec. 6-11); Dey and Mittra, IEEE MGWL 7(9) "
                  "273-275 (1997)",
     .quantity = "TM101 and TE101 frequencies, staircase and conformal",
     .tolerance = "conformal 0.2 % and better than staircase; stable at Courant 0.99 "
                  "(val_conformal)",
     .grids = "full: 2.5 mm (checks), 3.33 and 5 mm (study); Courant 0.5",
     .ctest = "validation.conformal.cpu, validation.conformal.gpu",
     .quick = 0,
     .gpu = 1,
     .run = em_run_conformal},
    {.id = "em.dft_decim",
     .title = "DFT decimation against every-step accumulation",
     .domain = "Electromagnetics",
     .standard = "IEEE 1597.1",
     .clause = "code verification: two evaluations of the same discrete solution; the RCS "
               "cut compared by FSV",
     .reference = "the same scene with the DFT accumulated every step",
     .quantity = "sphere RCS (dB), dipole plane-monitor amplitudes",
     .tolerance = "0.05 dB; relative L2 2e-3 (val_dft_decim)",
     .grids = "1 mm cells",
     .ctest = "validation.dft_decim.cpu, validation.dft_decim.gpu",
     .quick = 0,
     .gpu = 1,
     .run = em_run_dft_decim},
};

const int vv_cases_em_count = (int)(sizeof vv_cases_em / sizeof vv_cases_em[0]);
