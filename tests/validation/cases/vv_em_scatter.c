/*
 * V&V report cases, electromagnetics (continued): the dielectric and PEC spheres against the
 * Mie series (IEEE Std 1597.2-2010 canonical scattering problems, curves compared by FSV per
 * IEEE Std 1597.1-2022), the thin-wire line, conformal PEC on a spherical cavity and DFT
 * decimation. Scenes and tolerances are those of val_rcs, val_thinwire, val_conformal and
 * val_dft_decim.
 */
#include "vv_em.h"

#include "hem/hem.h"

#include "fdtd/nf2ff.h"
#include "mie.h"
#include "scene_util.h"
#include "spectrum.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ spheres */

#define SP_RADIUS 0.012
#define SP_EPS    4.0
#define SP_NTH    19 /* theta 0..180 deg in 10 deg steps */

typedef struct SphereCuts {
    double fd[3][2][SP_NTH]; /* [frequency][E-, H-plane][theta], m^2 */
    double freq[3];
    double a_eff; /* volume-equivalent radius of the voxelised dielectric sphere */
} SphereCuts;

/* Bistatic RCS of a PEC sphere (Mie series with a_n = psi_n'/xi_n', b_n = psi_n/xi_n); the
 * recurrences are those of mie.h, plane 0 = E-plane, 1 = H-plane. */
static double mie_pec_rcs(double a, double f, double theta, int plane) {
    const double k = 2.0 * EM_PI * f / HEM_C0, x = k * a, mu = cos(theta);
    const int nstop = (int)(x + 4.0 * pow(x, 1.0 / 3.0) + 2.0);
    double psi0 = cos(x), psi1 = sin(x), chi0 = -sin(x), chi1 = cos(x);
    MieC xi1 = mie_c(psi1, -chi1);
    double pi0 = 0.0, pi1 = 1.0;
    MieC s1 = mie_c(0.0, 0.0), s2 = mie_c(0.0, 0.0);
    for (int n = 1; n <= nstop; ++n) {
        const double fn = (2.0 * n + 1.0) / (n * (n + 1.0));
        const double psi = (2.0 * n - 1.0) * psi1 / x - psi0;
        const double chi = (2.0 * n - 1.0) * chi1 / x - chi0;
        const MieC xi = mie_c(psi, -chi);
        /* psi_n' = psi_{n-1} - (n/x) psi_n, likewise xi_n' */
        const double na = n / x;
        const MieC an = mie_div(mie_c(na * psi - psi1, 0.0), mie_sub(mie_scale(xi, na), xi1));
        const MieC bn = mie_div(mie_c(psi, 0.0), xi);
        const double pin = pi1;
        const double taun = n * mu * pin - (n + 1.0) * pi0;
        s1 = mie_add(s1, mie_scale(mie_add(mie_scale(an, pin), mie_scale(bn, taun)), fn));
        s2 = mie_add(s2, mie_scale(mie_add(mie_scale(an, taun), mie_scale(bn, pin)), fn));
        pi1 = ((2.0 * n + 1.0) * mu * pin - (n + 1.0) * pi0) / n;
        pi0 = pin;
        psi0 = psi1;
        psi1 = psi;
        chi0 = chi1;
        chi1 = chi;
        xi1 = mie_c(psi1, -chi1);
    }
    const MieC s = plane == 0 ? s2 : s1;
    return 4.0 * EM_PI * (s.re * s.re + s.im * s.im) / (k * k);
}

static double sphere_ref(int pec, double a, double f, double theta, int plane) {
    return pec ? mie_pec_rcs(a, f, theta, plane) : mie_rcs(a, SP_EPS, f, theta, plane);
}

/* val_rcs's scene on a given cell: a 12 mm sphere (eps_r = 4, or PEC with conformal cells at
 * Courant 0.5), closed TF/SF box at 18 mm, NF2FF box at 23 mm, CPML 10 cells, 4/6/8 GHz. The
 * steps keep val_rcs's physical time (2200 steps at 1 mm, Courant 0.99). */
static int sphere_run(double cell, int pec, int use_gpu, VvResult *r, SphereCuts *out) {
    HemScene s;
    hem_scene_init(&s);
    tu_set_domain(&s, -0.028, -0.028, -0.028, 0.028, 0.028, 0.028, cell);
    const double courant = pec ? 0.5 : 0.99;
    s.steps = (long)ceil(2200.0 * 1e-3 / cell * 0.99 / courant);
    s.courant = courant;
    s.conformal = pec;
    for (int f = 0; f < 6; ++f) {
        s.boundary[f] = HEM_BC_CPML;
    }
    s.pml.cells = 10;
    int mat = HEM_MATERIAL_PEC;
    if (!pec) {
        HemMaterial m;
        memset(&m, 0, sizeof m);
        snprintf(m.name, sizeof m.name, "sphere");
        m.eps_r = SP_EPS;
        m.mu_r = 1.0;
        mat = hem_scene_add_material(&s, &m);
    }
    HemShape sp;
    memset(&sp, 0, sizeof sp);
    sp.type = HEM_SHAPE_SPHERE;
    sp.material = mat;
    sp.radius = SP_RADIUS;
    hem_scene_add_shape(&s, &sp);
    HemPlaneWave *pw = &s.plane_wave;
    pw->enabled = 1;
    pw->axis = 2;
    pw->direction = 1;
    pw->polarization = 0;
    pw->has_box = 1;
    for (int a = 0; a < 3; ++a) {
        pw->box_min[a] = -0.018;
        pw->box_max[a] = 0.018;
        s.far_field.box_min[a] = -0.023;
        s.far_field.box_max[a] = 0.023;
    }
    pw->wave.type = HEM_WAVE_MOD_GAUSSIAN;
    pw->wave.f0 = 6.0e9;
    pw->wave.bandwidth = 8.0e9;
    pw->wave.amplitude = 1.0;
    s.far_field.enabled = 1;
    s.far_field.nfreq = 3;
    s.far_field.freq[0] = 4.0e9;
    s.far_field.freq[1] = 6.0e9;
    s.far_field.freq[2] = 8.0e9;
    HemFdtdSetup g;
    if (em_build(&s, &g, r) != 0) {
        return -1;
    }
    out->a_eff = SP_RADIUS;
    if (!pec) { /* volume-equivalent radius from the three E-component material maps */
        uint64_t inside = 0;
        for (uint64_t c = 0; c < g.n; ++c) {
            for (int comp = 0; comp < 3; ++comp) {
                inside += ((g.mat_e[c] >> (8 * comp)) & 0xFFu) == (uint32_t)mat;
            }
        }
        const double vol = (double)inside / 3.0 * g.dx * g.dy * g.dz;
        out->a_eff = cbrt(3.0 * vol / (4.0 * EM_PI));
    }
    float *dft = NULL;
    if (em_run(&g, use_gpu, NULL, &dft, r) != 0) {
        hem_fdtd_setup_free(&g);
        return -1;
    }
    for (uint32_t fi = 0; fi < 3; ++fi) {
        out->freq[fi] = g.mon[g.ff_mon[0]].freq[fi];
        for (int plane = 0; plane < 2; ++plane) {
            for (int i = 0; i < SP_NTH; ++i) {
                const double th = i * 10.0 * EM_PI / 180.0;
                double o[3] = {NAN, NAN, NAN};
                hem_nf2ff_rcs(&g, dft, fi, th, plane ? EM_PI / 2 : 0.0, o);
                out->fd[fi][plane][i] = o[0];
            }
        }
    }
    free(dft);
    hem_fdtd_setup_free(&g);
    return 0;
}

/* The checks and FSV series of one sphere run against the reference at radius a. */
static void sphere_report(VvResult *r, const SphereCuts *sc, int pec, double a, const char *tol) {
    for (int fi = 0; fi < 3; ++fi) {
        for (int plane = 0; plane < 2; ++plane) {
            double th[SP_NTH] = {0}, fd[SP_NTH] = {0}, ref[SP_NTH] = {0}, peak = 0.0;
            for (int i = 0; i < SP_NTH; ++i) {
                const double t = i * 10.0 * EM_PI / 180.0;
                th[i] = i * 10.0;
                ref[i] = sphere_ref(pec, a, sc->freq[fi], t, plane);
                peak = fmax(peak, ref[i]);
            }
            double worst = 0.0;
            for (int i = 0; i < SP_NTH; ++i) {
                const double v = sc->fd[fi][plane][i];
                if (ref[i] > peak * 0.01) {
                    const double e = v > 0.0 ? fabs(10.0 * log10(v / ref[i])) : INFINITY;
                    worst = fmax(worst, isfinite(e) ? e : INFINITY);
                }
                fd[i] = em_db10(v);
                ref[i] = em_db10(ref[i]);
            }
            char q[112];
            snprintf(q, sizeof q, "largest |RCS error| within 20 dB of the peak, %.0f GHz %s-plane",
                     sc->freq[fi] * 1e-9, plane ? "H" : "E");
            vv_check(r, q, "dB", worst, 0.0, VV_ERR_ABS, 1.0, tol);
            snprintf(q, sizeof q, "bistatic RCS, %.0f GHz %s-plane", sc->freq[fi] * 1e-9,
                     plane ? "H" : "E");
            vv_series(r, q, "theta (deg)", "RCS (dBsm)", th, fd, ref, SP_NTH, 1);
        }
    }
}

/* The cut-wise worst error against the reference at radius a (for the notes). */
static double sphere_worst(const SphereCuts *sc, int pec, double a) {
    double worst = 0.0;
    for (int fi = 0; fi < 3; ++fi) {
        for (int plane = 0; plane < 2; ++plane) {
            double ref[SP_NTH] = {0}, peak = 0.0;
            for (int i = 0; i < SP_NTH; ++i) {
                ref[i] = sphere_ref(pec, a, sc->freq[fi], i * 10.0 * EM_PI / 180.0, plane);
                peak = fmax(peak, ref[i]);
            }
            for (int i = 0; i < SP_NTH; ++i) {
                const double v = sc->fd[fi][plane][i];
                if (ref[i] > peak * 0.01) {
                    worst = fmax(worst, v > 0.0 ? fabs(10.0 * log10(v / ref[i])) : INFINITY);
                }
            }
        }
    }
    return worst;
}

static int sphere_case(const VvContext *ctx, VvResult *r, int pec, int use_gpu) {
    const double cells[3] = {0.0005, 0.00075, 0.001};
    double bs[3] = {0}, aeff[3] = {0};
    SphereCuts *sc = (SphereCuts *)calloc(3, sizeof(SphereCuts));
    if (!sc) {
        return vv_error(r, "out of memory");
    }
    const int quick = ctx->level == VV_QUICK;
    for (int gi = 2; gi >= (quick ? 2 : 0); --gi) {
        vv_progress(ctx, "%s sphere, %.2f mm cells", pec ? "PEC" : "dielectric", cells[gi] * 1e3);
        if (sphere_run(cells[gi], pec, use_gpu, r, &sc[gi]) != 0) {
            free(sc);
            return -1;
        }
        bs[gi] = sc[gi].fd[1][0][SP_NTH - 1]; /* 6 GHz backscatter */
        aeff[gi] = sc[gi].a_eff;
    }
    /* the checks on val_rcs's grid (1 mm) */
    if (pec) {
        sphere_report(r, &sc[2], 1, SP_RADIUS,
                      "the val_rcs criterion: 1 dB within 20 dB of the peak (no PEC ctest)");
    } else {
        sphere_report(
            r, &sc[2], 0, sc[2].a_eff,
            "val_rcs: 1 dB within 20 dB of the peak, Mie at the volume-equivalent radius");
    }
    const double bs_exact = sphere_ref(pec, SP_RADIUS, 6e9, EM_PI, 0);
    if (!quick) {
        VvStudy *st =
            vv_study(r, "backscatter RCS at 6 GHz", "m^2", cells, bs, 3, bs_exact, 2.0, 0.0, "");
        em_study_mm(st);
        if (st) {
            vv_validation(r, "backscatter RCS at 6 GHz", "m^2", bs[0], bs_exact, em_u_num(st), 0.0,
                          0.0, "GCI fine / 1.25 (Celik 2008)");
        }
    }
    if (pec) {
        vv_note(r,
                "PEC sphere, a = 12 mm (ka = 1.0, 1.5, 2.0), conformal (Dey-Mittra) cells at "
                "Courant 0.5; reference: the PEC Mie series at the nominal radius. Worst cut "
                "error on the 1 mm grid %.2f dB. The study's exact value is the PEC Mie "
                "backscatter %.4e m^2.",
                sphere_worst(&sc[2], 1, SP_RADIUS), bs_exact);
    } else {
        vv_note(r,
                "Staircased sphere, eps_r = 4, a = 12 mm (ka = 1.0, 1.5, 2.0 at 4, 6, 8 GHz). As "
                "in val_rcs, Mie is evaluated at the volume-equivalent radius of the voxelised "
                "sphere: %.3f mm on the 1 mm grid (against the nominal radius the worst error is "
                "%.2f dB). The study compares the backscatter with Mie at the nominal radius; "
                "the voxelised radius changes with the grid (%.3f, %.3f mm on 0.75, 0.5 mm), so "
                "staircasing makes the convergence irregular and the observed order is not a "
                "property of the scheme.",
                aeff[2] * 1e3, sphere_worst(&sc[2], 0, SP_RADIUS), aeff[1] * 1e3, aeff[0] * 1e3);
    }
    free(sc);
    return 0;
}

int em_run_mie_rcs(const VvContext *ctx, VvResult *r) {
    return sphere_case(ctx, r, 0, ctx->use_gpu);
}

int em_run_pec_sphere(const VvContext *ctx, VvResult *r) {
    return sphere_case(ctx, r, 1, 0); /* no GPU ctest: CPU reference solver */
}

/* ------------------------------------------------------------------ thin wire */

#define TW_CELL 1.0e-3
#define TW_SIDE 0.040
#define TW_LEN  0.400
#define TW_GAP  0.200
#define TW_M    0.250
#define TW_FMAX 4.0e9
#define TW_NV   20

static void tw_line(HemScene *s, double radius, long steps) {
    hem_scene_init(s);
    tu_set_domain(s, 0, 0, 0, TW_SIDE, TW_SIDE, TW_LEN, TW_CELL);
    s->steps = steps;
    s->courant = 0.99; /* the setup lowers it as the wire radius requires */
    HemShape w;
    memset(&w, 0, sizeof w);
    w.type = HEM_SHAPE_WIRE;
    w.material = HEM_MATERIAL_PEC;
    w.min[0] = w.max[0] = 0.5 * TW_SIDE;
    w.min[1] = w.max[1] = 0.5 * TW_SIDE;
    w.min[2] = 0.0;
    w.max[2] = TW_LEN;
    w.radius = radius;
    hem_scene_add_shape(s, &w);
    HemPort p;
    memset(&p, 0, sizeof p);
    snprintf(p.name, sizeof p.name, "gap");
    p.axis = 2;
    p.min[0] = p.max[0] = 0.5 * TW_SIDE;
    p.min[1] = p.max[1] = 0.5 * TW_SIDE;
    p.min[2] = TW_GAP;
    p.max[2] = TW_GAP + TW_CELL;
    p.impedance = 50.0;
    p.excite = 1;
    p.wave.type = HEM_WAVE_GAUSSIAN;
    p.wave.f_max = TW_FMAX;
    p.wave.amplitude = 1.0;
    hem_scene_add_port(s, &p);
    const double c0 = 0.5 * TW_SIDE;
    for (int k = 0; k < 2; ++k) {
        for (int i = 0; i < TW_NV; ++i) {
            tu_add_probe(s, HEM_EX, c0 + (i + 0.5) * TW_CELL, c0, TW_M + k * TW_CELL);
        }
    }
    const double zh = TW_M + 0.5 * TW_CELL;
    tu_add_probe(s, HEM_HY, c0 + 0.5 * TW_CELL, c0, zh);
    tu_add_probe(s, HEM_HY, c0 - 0.5 * TW_CELL, c0, zh);
    tu_add_probe(s, HEM_HX, c0, c0 + 0.5 * TW_CELL, zh);
    tu_add_probe(s, HEM_HX, c0, c0 - 0.5 * TW_CELL, zh);
}

static double tw_theory(double radius) {
    return 60.0 * log(0.59017 * TW_SIDE / radius);
}

/* Z0 = V / I by least squares before the end-cap reflection returns (val_thinwire). */
static int tw_measure(double radius, int use_gpu, VvResult *r, double *z0) {
    HemScene s;
    tw_line(&s, radius, 720);
    HemFdtdSetup g;
    if (em_build(&s, &g, r) != 0) {
        return -1;
    }
    float *pr = NULL;
    if (em_run(&g, use_gpu, &pr, NULL, r) != 0) {
        hem_fdtd_setup_free(&g);
        return -1;
    }
    const size_t np = g.nprobe;
    const double tau = sqrt(log(10.0)) / (EM_PI * TW_FMAX);
    const double t_end = 1.5 * tau + (2.0 * (TW_LEN - TW_GAP) - (TW_M - TW_GAP)) / HEM_C0;
    double *V = (double *)calloc(g.steps, sizeof(double));
    double *I = (double *)calloc(g.steps, sizeof(double));
    if (!V || !I) {
        free(V);
        free(I);
        free(pr);
        hem_fdtd_setup_free(&g);
        return vv_error(r, "out of memory");
    }
    for (uint32_t k = 0; k < g.steps; ++k) {
        double v = 0.0;
        for (int pl = 0; pl < 2; ++pl) {
            const float *ex = &pr[(size_t)k * np + (size_t)pl * TW_NV];
            double vk = 0.0;
            for (int i = 0; i < TW_NV; ++i) {
                vk += ex[i] * TW_CELL;
            }
            v += 0.5 * vk;
        }
        const float *h = &pr[(size_t)k * np + 2 * TW_NV];
        V[k] = v;
        I[k] = (h[0] - h[1]) * TW_CELL - (h[2] - h[3]) * TW_CELL;
    }
    double imax = 0.0, svi = 0.0, sii = 0.0;
    for (uint32_t k = 0; k + 1 < g.steps; ++k) {
        imax = fmax(imax, fabs(0.5 * (I[k] + I[k + 1])));
    }
    for (uint32_t k = 0; k + 1 < g.steps; ++k) {
        const double t = (k + 1.0) * g.dt;
        const double i = 0.5 * (I[k] + I[k + 1]); /* H is half a step behind E */
        if (t < t_end && fabs(i) > 0.05 * imax) {
            svi += V[k] * i;
            sii += i * i;
        }
    }
    *z0 = sii > 0.0 ? svi / sii : NAN;
    free(V);
    free(I);
    free(pr);
    hem_fdtd_setup_free(&g);
    return 0;
}

/* late / early peak of a wire in a small closed box over many steps (val_thinwire) */
static int tw_stable(double radius, int use_gpu, VvResult *r, double *ratio) {
    HemScene s;
    hem_scene_init(&s);
    tu_set_domain(&s, 0, 0, 0, 0.012, 0.012, 0.030, TW_CELL);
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
    w.radius = radius;
    hem_scene_add_shape(&s, &w);
    HemWaveform wf;
    memset(&wf, 0, sizeof wf);
    wf.type = HEM_WAVE_GAUSSIAN;
    wf.f_max = 20e9;
    wf.amplitude = 1.0;
    tu_add_source(&s, HEM_EZ, 0.009, 0.007, 0.013, &wf);
    tu_add_probe(&s, HEM_EX, 0.0075, 0.006, 0.012);
    tu_add_probe(&s, HEM_HY, 0.0065, 0.006, 0.0145);
    HemFdtdSetup g;
    if (em_build(&s, &g, r) != 0) {
        return -1;
    }
    float *pr = NULL;
    if (em_run(&g, use_gpu, &pr, NULL, r) != 0) {
        hem_fdtd_setup_free(&g);
        return -1;
    }
    double early = 0.0, late = 0.0;
    int finite = 1;
    const size_t q = g.steps / 4;
    for (size_t k = 0; k < g.steps; ++k) {
        for (uint32_t p = 0; p < g.nprobe; ++p) {
            const double v = pr[k * g.nprobe + p];
            finite = finite && isfinite(v);
            if (k >= q && k < 2 * q) {
                early = fmax(early, fabs(v));
            } else if (k >= 3 * q) {
                late = fmax(late, fabs(v));
            }
        }
    }
    *ratio = finite && early > 0.0 ? late / early : INFINITY;
    free(pr);
    hem_fdtd_setup_free(&g);
    return 0;
}

int em_run_thinwire(const VvContext *ctx, VvResult *r) {
    const double rad[2] = {0.05 * TW_CELL, 0.25 * TW_CELL};
    double z[2] = {0};
    for (int i = 0; i < 2; ++i) {
        vv_progress(ctx, "thin wire, r = %.2f cells", rad[i] / TW_CELL);
        if (tw_measure(rad[i], ctx->use_gpu, r, &z[i]) != 0) {
            return -1;
        }
        char q[112];
        snprintf(q, sizeof q, "Z0, wire radius %.2f cells", rad[i] / TW_CELL);
        vv_check(r, q, "ohm", z[i], tw_theory(rad[i]), VV_ERR_REL, 0.025, "val_thinwire: 2.5 %");
    }
    vv_check(r, "Z0 difference between the radii", "ohm", z[0] - z[1], 60.0 * log(rad[1] / rad[0]),
             VV_ERR_REL, 0.03, "val_thinwire: 3 % of 60 ln(r2/r1)");
    const double stab_r[2] = {0.49 * TW_CELL, 0.01 * TW_CELL};
    for (int i = 0; i < 2; ++i) {
        double ratio = INFINITY;
        vv_progress(ctx, "thin wire stability, r = %.2f cells", stab_r[i] / TW_CELL);
        if (tw_stable(stab_r[i], ctx->use_gpu, r, &ratio) != 0) {
            return -1;
        }
        char q[112];
        snprintf(q, sizeof q, "late / early peak field, wire r = %.2f cells (stability)",
                 stab_r[i] / TW_CELL);
        vv_check(r, q, "1", ratio, 0.0, VV_ERR_UPPER, 3.0,
                 "val_thinwire: late peak below 3x the early peak");
    }
    vv_note(r, "Thin PEC wire on the axis of a 40 mm square PEC tube (1 mm cells), 50 ohm gap "
               "port; V from the Ex line integral to the wall, I from the H loop round the wire. "
               "A grid convergence study does not apply: the sub-cell wire model fixes r in "
               "cells, and refining the grid changes the model rather than converging it.");
    return 0;
}

/* ------------------------------------------------------------------ conformal */

#define CF_RADIUS 0.05

static const double k_cf_ka[2] = {2.743707, 4.493409};

typedef struct CfResult {
    double f[2], err[2];
    double ratio; /* late / early peak (stability); infinite when not finite */
    uint32_t nconf;
} CfResult;

static int cf_run(double cell, int conformal, double courant, long steps, int use_gpu, VvResult *r,
                  CfResult *out) {
    memset(out, 0, sizeof *out);
    HemScene s;
    hem_scene_init(&s);
    const double hw = CF_RADIUS + 2 * cell;
    tu_set_domain(&s, -hw, -hw, -hw, hw, hw, hw, cell);
    s.steps = steps;
    s.courant = courant;
    s.conformal = conformal;
    HemShape metal;
    memset(&metal, 0, sizeof metal);
    metal.type = HEM_SHAPE_BOX;
    metal.material = HEM_MATERIAL_PEC;
    for (int a = 0; a < 3; ++a) {
        metal.min[a] = -2.0 * hw;
        metal.max[a] = 2.0 * hw;
    }
    hem_scene_add_shape(&s, &metal);
    HemShape cav;
    memset(&cav, 0, sizeof cav);
    cav.type = HEM_SHAPE_SPHERE;
    cav.material = HEM_MATERIAL_VACUUM;
    cav.radius = CF_RADIUS;
    hem_scene_add_shape(&s, &cav);
    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_RICKER;
    w.f0 = 3.4e9;
    w.amplitude = 1.0;
    tu_add_source(&s, HEM_EX, 0.0131, -0.0093, 0.0171, &w);
    tu_add_source(&s, HEM_EY, 0.0131, -0.0093, 0.0171, &w);
    tu_add_source(&s, HEM_EZ, 0.0131, -0.0093, 0.0171, &w);
    tu_add_probe(&s, HEM_EX, -0.0213, 0.0187, -0.0119);
    tu_add_probe(&s, HEM_EY, -0.0213, 0.0187, -0.0119);
    tu_add_probe(&s, HEM_EZ, -0.0213, 0.0187, -0.0119);
    tu_add_probe(&s, HEM_HX, 0.0273, 0.0107, -0.0211);
    tu_add_probe(&s, HEM_HY, 0.0273, 0.0107, -0.0211);
    tu_add_probe(&s, HEM_HZ, 0.0273, 0.0107, -0.0211);
    HemFdtdSetup g;
    if (em_build(&s, &g, r) != 0) {
        return -1;
    }
    out->nconf = g.nconf;
    float *pr = NULL;
    if (em_run(&g, use_gpu, &pr, NULL, r) != 0) {
        hem_fdtd_setup_free(&g);
        return -1;
    }
    int finite = 1;
    double early = 0.0, late = 0.0;
    const size_t q = g.steps / 4;
    for (size_t k = 0; k < g.steps; ++k) {
        for (uint32_t p = 0; p < g.nprobe; ++p) {
            const double v = pr[k * g.nprobe + p];
            finite = finite && isfinite(v);
            if (k >= q && k < 2 * q) {
                early = fmax(early, fabs(v));
            } else if (k >= 3 * q) {
                late = fmax(late, fabs(v));
            }
        }
    }
    out->ratio = finite && early > 0.0 ? late / early : INFINITY;
    for (int m = 0; m < 2; ++m) {
        const double fa = k_cf_ka[m] * HEM_C0 / (2.0 * EM_PI * CF_RADIUS);
        out->f[m] = spectrum_peak(pr, g.nprobe, g.steps, g.dt, 0.95 * fa, 1.05 * fa);
        out->err[m] = (out->f[m] - fa) / fa;
    }
    free(pr);
    hem_fdtd_setup_free(&g);
    return 0;
}

int em_run_conformal(const VvContext *ctx, VvResult *r) {
    static const char *const mode[2] = {"TM101", "TE101"};
    const int gpu = ctx->use_gpu;
    /* software GPUs in CI are slow: val_conformal runs 12000 steps there, 20000 on the CPU */
    const long base = gpu ? 12000 : 20000;
    const double cells[3] = {0.0025, 0.05 / 15.0, 0.005};
    CfResult st[3], cf[3];
    memset(st, 0, sizeof st);
    memset(cf, 0, sizeof cf);
    const int quick = ctx->level == VV_QUICK;
    for (int gi = 0; gi < (quick ? 1 : 3); ++gi) {
        const long steps = (long)floor((double)base * 0.0025 / cells[gi] + 0.5);
        vv_progress(ctx, "spherical cavity, %.2f mm cells: staircase and conformal",
                    cells[gi] * 1e3);
        /* the staircase reference is solver-independent: CPU, as in val_conformal */
        if (cf_run(cells[gi], 0, 0.5, steps, 0, r, &st[gi]) != 0 ||
            cf_run(cells[gi], 1, 0.5, steps, gpu, r, &cf[gi]) != 0) {
            return -1;
        }
    }
    vv_check(r, "conformal cut faces generated, 2.5 mm", "1", (double)cf[0].nconf, 0.0,
             VV_ERR_LOWER, 1.0, "val_conformal: the conformal mesh has cut faces");
    vv_check(r, "conformal run late / early peak (lossless cavity), 2.5 mm", "1", cf[0].ratio, 0.0,
             VV_ERR_UPPER, 3.0, "val_conformal: late peak below 3x the early peak");
    for (int m = 0; m < 2; ++m) {
        const double fa = k_cf_ka[m] * HEM_C0 / (2.0 * EM_PI * CF_RADIUS);
        char q[112];
        snprintf(q, sizeof q, "%s conformal against analytic, 2.5 mm", mode[m]);
        vv_check(r, q, "Hz", cf[0].f[m], fa, VV_ERR_REL, 2e-3,
                 "val_conformal: 0.2 % (Yee dispersion alone about -0.08 %)");
        snprintf(q, sizeof q, "%s |conformal error| / |staircase error|, 2.5 mm", mode[m]);
        const double ratio =
            fabs(st[0].err[m]) > 0.0 ? fabs(cf[0].err[m]) / fabs(st[0].err[m]) : INFINITY;
        vv_check(r, q, "1", ratio, 0.0, VV_ERR_UPPER, 1.0,
                 "val_conformal: conformal more accurate than staircase");
    }
    if (!gpu) {
        CfResult hi;
        vv_progress(ctx, "spherical cavity, conformal at Courant 0.99");
        if (cf_run(cells[0], 1, 0.99, base, 0, r, &hi) != 0) {
            return -1;
        }
        vv_check(r, "conformal at Courant 0.99: late / early peak", "1", hi.ratio, 0.0,
                 VV_ERR_UPPER, 3.0, "val_conformal: stable at Courant 0.99");
    }
    if (!quick) {
        const double fa = k_cf_ka[0] * HEM_C0 / (2.0 * EM_PI * CF_RADIUS);
        const double fc[3] = {cf[0].f[0], cf[1].f[0], cf[2].f[0]};
        const double fs[3] = {st[0].f[0], st[1].f[0], st[2].f[0]};
        VvStudy *sc = vv_study(r, "TM101, conformal", "Hz", cells, fc, 3, fa, 2.0, 0.0, "");
        em_study_mm(sc);
        VvStudy *ss = vv_study(r, "TM101, staircase", "Hz", cells, fs, 3, fa, 1.0, 0.0, "");
        em_study_mm(ss);
        if (sc) {
            vv_validation(r, "TM101, conformal", "Hz", fc[0], fa, em_u_num(sc), 0.0, 0.0,
                          "GCI fine / 1.25 (Celik 2008)");
        }
    }
    vv_note(r,
            "Vacuum sphere of radius 50 mm in solid PEC, Courant 0.5, a broadband current "
            "element. 2.5 mm: TM101 staircase %+.3f %%, conformal %+.3f %%; TE101 staircase "
            "%+.3f %%, conformal %+.3f %%. Staircasing is first order at best and irregular. The "
            "conformal error is a few hundredths of a percent, where the geometric error and the "
            "Yee dispersion (about -0.08 %%) partly cancel, so its observed order is not a "
            "reliable measure of the scheme's order.",
            st[0].err[0] * 100.0, cf[0].err[0] * 100.0, st[0].err[1] * 100.0, cf[0].err[1] * 100.0);
    return 0;
}

/* ------------------------------------------------------------------ DFT decimation */

static void dd_sphere(HemScene *s, int decimation) {
    hem_scene_init(s);
    tu_set_domain(s, -0.024, -0.024, -0.024, 0.024, 0.024, 0.024, 1.0e-3);
    s->steps = 1600;
    s->dft_decimation = decimation;
    for (int f = 0; f < 6; ++f) {
        s->boundary[f] = HEM_BC_CPML;
    }
    s->pml.cells = 8;
    HemMaterial m;
    memset(&m, 0, sizeof m);
    snprintf(m.name, sizeof m.name, "sphere");
    m.eps_r = 4.0;
    m.mu_r = 1.0;
    HemShape sp;
    memset(&sp, 0, sizeof sp);
    sp.type = HEM_SHAPE_SPHERE;
    sp.material = hem_scene_add_material(s, &m);
    sp.radius = 0.009;
    hem_scene_add_shape(s, &sp);
    HemPlaneWave *pw = &s->plane_wave;
    pw->enabled = 1;
    pw->axis = 2;
    pw->direction = 1;
    pw->polarization = 0;
    pw->has_box = 1;
    for (int a = 0; a < 3; ++a) {
        pw->box_min[a] = -0.014;
        pw->box_max[a] = 0.014;
        s->far_field.box_min[a] = -0.018;
        s->far_field.box_max[a] = 0.018;
    }
    pw->wave.type = HEM_WAVE_MOD_GAUSSIAN;
    pw->wave.f0 = 6.0e9;
    pw->wave.bandwidth = 8.0e9;
    pw->wave.amplitude = 1.0;
    s->far_field.enabled = 1;
    s->far_field.nfreq = 3;
    s->far_field.freq[0] = 4.0e9;
    s->far_field.freq[1] = 6.0e9;
    s->far_field.freq[2] = 8.0e9;
}

static void dd_dipole(HemScene *s, int decimation) {
    hem_scene_init(s);
    tu_set_domain(s, -0.02, -0.02, -0.02, 0.02, 0.02, 0.02, 1.0e-3);
    s->steps = 1200;
    s->dft_decimation = decimation;
    for (int f = 0; f < 6; ++f) {
        s->boundary[f] = HEM_BC_CPML;
    }
    s->pml.cells = 8;
    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_GAUSSIAN;
    w.f_max = 12.0e9;
    w.amplitude = 1e-3;
    tu_add_source(s, HEM_EZ, 0.0, 0.0, 0.0005, &w);
    HemMonitor mo;
    memset(&mo, 0, sizeof mo);
    snprintf(mo.name, sizeof mo.name, "plane");
    mo.axis = 0;
    mo.position = 0.006;
    mo.nfreq = 3;
    mo.freq[0] = 3.0e9;
    mo.freq[1] = 7.0e9;
    mo.freq[2] = 11.0e9;
    hem_scene_add_monitor(s, &mo);
}

/* Both runs of one scene (every step, then automatic decimation). */
static int dd_pair(void (*make)(HemScene *, int), int use_gpu, VvResult *r, HemFdtdSetup *a,
                   HemFdtdSetup *b, float **da, float **db) {
    HemScene s;
    make(&s, 1);
    if (em_build(&s, a, r) != 0) {
        return -1;
    }
    make(&s, 0);
    if (em_build(&s, b, r) != 0) {
        hem_fdtd_setup_free(a);
        return -1;
    }
    *da = *db = NULL;
    if (em_run(a, use_gpu, NULL, da, r) != 0 || em_run(b, use_gpu, NULL, db, r) != 0) {
        free(*da);
        *da = NULL;
        hem_fdtd_setup_free(a);
        hem_fdtd_setup_free(b);
        return -1;
    }
    return 0;
}

int em_run_dft_decim(const VvContext *ctx, VvResult *r) {
    HemFdtdSetup a, b;
    float *da = NULL, *db = NULL;
    vv_progress(ctx, "DFT decimation: sphere RCS, every step and automatic");
    if (dd_pair(dd_sphere, ctx->use_gpu, r, &a, &b, &da, &db) != 0) {
        return -1;
    }
    double worst = 0.0;
    enum { NT = 37 };
    double th[NT] = {0}, ra_db[NT] = {0}, rb_db[NT] = {0};
    for (uint32_t fi = 0; fi < 3; ++fi) {
        for (int plane = 0; plane < 2; ++plane) {
            double ra[NT] = {0}, rb[NT] = {0}, peak = 0.0;
            for (int i = 0; i < NT; ++i) {
                const double t = i * 5.0 * EM_PI / 180.0, ph = plane ? EM_PI / 2 : 0.0;
                double o[3] = {NAN, NAN, NAN};
                hem_nf2ff_rcs(&a, da, fi, t, ph, o);
                ra[i] = o[0];
                o[0] = NAN;
                hem_nf2ff_rcs(&b, db, fi, t, ph, o);
                rb[i] = o[0];
                peak = fmax(peak, ra[i]);
            }
            for (int i = 0; i < NT; ++i) {
                if (ra[i] > peak * 0.01) {
                    worst =
                        fmax(worst, ra[i] > 0.0 && rb[i] > 0.0 ? fabs(10.0 * log10(rb[i] / ra[i]))
                                                               : INFINITY);
                }
                if (fi == 1 && plane == 0) {
                    th[i] = i * 5.0;
                    ra_db[i] = em_db10(ra[i]);
                    rb_db[i] = em_db10(rb[i]);
                }
            }
        }
    }
    const uint32_t every = b.dft_every;
    vv_check(r, "automatic decimation factor N", "1", (double)every, 0.0, VV_ERR_LOWER, 2.0,
             "val_dft_decim: decimation is active (N > 1)");
    vv_check(r, "sphere RCS, largest |decimated - every step| within 20 dB of the peak", "dB",
             worst, 0.0, VV_ERR_ABS, 0.05, "val_dft_decim: 0.05 dB (val_rcs allows 1 dB)");
    vv_series(r, "sphere RCS at 6 GHz, E-plane: decimated against every step", "theta (deg)",
              "RCS (dBsm)", th, rb_db, ra_db, NT, 1);
    free(da);
    free(db);
    hem_fdtd_setup_free(&a);
    hem_fdtd_setup_free(&b);

    vv_progress(ctx, "DFT decimation: dipole plane monitor");
    if (dd_pair(dd_dipole, ctx->use_gpu, r, &a, &b, &da, &db) != 0) {
        return -1;
    }
    const HemFdtdMonitor *m = &a.mon[0];
    const size_t per_f = (size_t)m->ncomp * 2u * m->w * m->h;
    double worst_l2 = 0.0;
    for (uint32_t f = 0; f < m->nfreq; ++f) {
        double num = 0.0, den = 0.0;
        for (size_t i = 0; i < per_f; ++i) {
            const double x = da[m->offset + f * per_f + i], y = db[m->offset + f * per_f + i];
            num += (y - x) * (y - x);
            den += x * x;
        }
        worst_l2 = fmax(worst_l2, den > 0.0 && isfinite(num) ? sqrt(num / den) : INFINITY);
    }
    vv_check(r, "dipole plane monitor, worst relative L2 difference over 3 frequencies", "1",
             worst_l2, 0.0, VV_ERR_ABS, 2e-3, "val_dft_decim: 2e-3");
    vv_check(r, "automatic decimation factor N (dipole)", "1", (double)b.dft_every, 0.0,
             VV_ERR_LOWER, 2.0, "val_dft_decim: decimation is active (N > 1)");
    vv_note(r,
            "Decimation factor %u for the sphere. The two runs are the same discrete solution "
            "evaluated two ways, so a grid study does not apply.",
            every);
    free(da);
    free(db);
    hem_fdtd_setup_free(&a);
    hem_fdtd_setup_free(&b);
    return 0;
}
