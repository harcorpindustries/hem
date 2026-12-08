#include "fdtd/nf2ff.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define NF_PI 3.14159265358979323846

typedef struct Cplx {
    double re, im;
} Cplx;

static Cplx cmul(Cplx a, Cplx b) {
    Cplx r = {a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re};
    return r;
}

static Cplx cexpi(double x) {
    Cplx r = {cos(x), sin(x)};
    return r;
}

/* exp(i k rh_a (origin + (first + i) d - ctr)) for i < n, and the same half a cell on. */
static void phase_table(double k_rh, double origin, double d, double ctr, uint32_t first,
                        uint32_t n, Cplx *at, Cplx *half) {
    for (uint32_t i = 0; i < n; ++i) {
        const double x = origin + (double)(first + i) * d - ctr;
        at[i] = cexpi(k_rh * x);
        half[i] = cexpi(k_rh * (x + 0.5 * d));
    }
}

/* |DFT| of the plane wave source samples, scaled by dt (same convention as the monitors). */
static Cplx incident_spectrum(const HemFdtdSetup *s, double f) {
    Cplx r = {0.0, 0.0};
    const double w = 2.0 * NF_PI * f;
    for (uint32_t n = 0; n < s->steps; ++n) {
        const double t = (double)(n + 1) * s->dt;
        r.re += s->inc_wave[n] * cos(w * t);
        r.im -= s->inc_wave[n] * sin(w * t);
    }
    r.re *= s->dt;
    r.im *= s->dt;
    return r;
}

static void tangential_axes(uint32_t a, int *ua, int *va) {
    if (a == 0) {
        *ua = 1;
        *va = 2;
    } else if (a == 1) {
        *ua = 0;
        *va = 2;
    } else {
        *ua = 0;
        *va = 1;
    }
}

int hem_nf2ff_rcs(const HemFdtdSetup *s, const float *dft, uint32_t fi, double theta, double phi,
                  double out[3]) {
    if (!s->nf2ff || !s->tfsf) {
        return -1;
    }
    const HemFdtdMonitor *m0 = &s->mon[s->ff_mon[0]];
    if (fi >= m0->nfreq) {
        return -1;
    }
    const double f = m0->freq[fi];
    /* RCS divides by the incident power: refuse frequencies the source barely excites
     * (below -60 dB of the bound sum |e| dt on its spectrum) */
    const Cplx ei = incident_spectrum(s, f);
    const double inc2 = ei.re * ei.re + ei.im * ei.im;
    {
        double bound = 0.0;
        for (uint32_t n = 0; n < s->steps; ++n) {
            bound += fabs((double)s->inc_wave[n]);
        }
        bound *= s->dt;
        if (!(inc2 > 1e-6 * bound * bound)) {
            out[0] = out[1] = out[2] = 0.0;
            return -2;
        }
    }
    const double k = 2.0 * NF_PI * f / HEM_C0;
    const double eta = HEM_MU0 * HEM_C0;
    const double rh[3] = {sin(theta) * cos(phi), sin(theta) * sin(phi), cos(theta)};
    const double th[3] = {cos(theta) * cos(phi), cos(theta) * sin(phi), -sin(theta)};
    const double ph[3] = {-sin(phi), cos(phi), 0.0};
    const double d[3] = {s->dx, s->dy, s->dz};
    double ctr[3];
    for (int a = 0; a < 3; ++a) {
        ctr[a] = s->origin[a] + 0.5 * (double)(s->ff_lo[a] + s->ff_hi[a]) * d[a];
    }

    Cplx N[3] = {{0, 0}, {0, 0}, {0, 0}}, L[3] = {{0, 0}, {0, 0}, {0, 0}};
    for (int face = 0; face < 6; ++face) {
        const HemFdtdMonitor *m = &s->mon[s->ff_mon[face]];
        const uint32_t a = m->axis;
        const double sgn = (face & 1) ? 1.0 : -1.0;
        int ua, va;
        tangential_axes(a, &ua, &va);
        const uint32_t w = m->w, h = m->h;
        const size_t cells = (size_t)w * h;
        const float *base = dft + m->offset + (size_t)fi * m->ncomp * 2u * cells;
        /* the phase exp(i k rh . r) separates over the three axes: one table per in-plane axis
         * (nodes and half-cell points) and one factor for the face, instead of a cos and a sin
         * per sample */
        Cplx *tab = (Cplx *)malloc(2u * ((size_t)w + h) * sizeof(Cplx));
        if (!tab) {
            return -1;
        }
        Cplx *u0 = tab, *uh = tab + w, *v0 = tab + 2u * w, *vh = tab + 2u * w + h;
        phase_table(k * rh[ua], s->origin[ua], d[ua], ctr[ua], m->u0, w, u0, uh);
        phase_table(k * rh[va], s->origin[va], d[va], ctr[va], m->v0, h, v0, vh);
        const Cplx fa = cexpi(k * rh[a] * (s->origin[a] + (double)m->index * d[a] - ctr[a]));
        const double dd = d[ua] * d[va];
        /* weighted sums of field x phase: E and H for the tangential component along ua (t=0)
         * and va (t=1). E_ct is staggered along ct; H_ct along the other in-plane axis (the
         * mean of the two planes around the face). */
        Cplx se[2] = {{0, 0}, {0, 0}}, sh[2] = {{0, 0}, {0, 0}};
        for (uint32_t iv = 0; iv < h; ++iv) {
            const Cplx a0 = cmul(fa, v0[iv]), ah = cmul(fa, vh[iv]);
            const double wv = (iv == 0 || iv + 1 == h) ? 0.5 : 1.0;
            for (uint32_t iu = 0; iu < w; ++iu) {
                const size_t cell = iu + (size_t)w * iv;
                const double wu = (iu == 0 || iu + 1 == w) ? 0.5 : 1.0;
                const Cplx p1 = cmul(a0, uh[iu]); /* half a cell on along ua */
                const Cplx p2 = cmul(ah, u0[iu]); /* half a cell on along va */
                if (iu + 1 < w) {
                    const Cplx e = {base[0 * cells + cell], base[1 * cells + cell]};
                    const Cplx hh = {
                        0.5 * ((double)base[6 * cells + cell] + (double)base[10 * cells + cell]),
                        0.5 * ((double)base[7 * cells + cell] + (double)base[11 * cells + cell])};
                    const Cplx pe = cmul(e, p1), ph1 = cmul(hh, p1);
                    se[0].re += dd * wv * pe.re;
                    se[0].im += dd * wv * pe.im;
                    sh[1].re += dd * wv * ph1.re;
                    sh[1].im += dd * wv * ph1.im;
                }
                if (iv + 1 < h) {
                    const Cplx e = {base[2 * cells + cell], base[3 * cells + cell]};
                    const Cplx hh = {
                        0.5 * ((double)base[4 * cells + cell] + (double)base[8 * cells + cell]),
                        0.5 * ((double)base[5 * cells + cell] + (double)base[9 * cells + cell])};
                    const Cplx pe = cmul(e, p2), ph0 = cmul(hh, p2);
                    se[1].re += dd * wu * pe.re;
                    se[1].im += dd * wu * pe.im;
                    sh[0].re += dd * wu * ph0.re;
                    sh[0].im += dd * wu * ph0.im;
                }
            }
        }
        free(tab);
        for (int t = 0; t < 2; ++t) {
            const int ct = t == 0 ? ua : va;
            /* direction of n x e_ct */
            double cr[3] = {0, 0, 0};
            cr[0] = (a == 1 ? 1 : 0) * (ct == 2) - (a == 2 ? 1 : 0) * (ct == 1);
            cr[1] = (a == 2 ? 1 : 0) * (ct == 0) - (a == 0 ? 1 : 0) * (ct == 2);
            cr[2] = (a == 0 ? 1 : 0) * (ct == 1) - (a == 1 ? 1 : 0) * (ct == 0);
            for (int q = 0; q < 3; ++q) {
                /* M = -n x E, J = n x H */
                L[q].re += -sgn * cr[q] * se[t].re;
                L[q].im += -sgn * cr[q] * se[t].im;
                N[q].re += sgn * cr[q] * sh[t].re;
                N[q].im += sgn * cr[q] * sh[t].im;
            }
        }
    }
    /* project; DFT sums are scaled by dt like the incident spectrum */
    Cplx Nt = {0, 0}, Np = {0, 0}, Lt = {0, 0}, Lp = {0, 0};
    for (int q = 0; q < 3; ++q) {
        Nt.re += N[q].re * th[q] * s->dt;
        Nt.im += N[q].im * th[q] * s->dt;
        Np.re += N[q].re * ph[q] * s->dt;
        Np.im += N[q].im * ph[q] * s->dt;
        Lt.re += L[q].re * th[q] * s->dt;
        Lt.im += L[q].im * th[q] * s->dt;
        Lp.re += L[q].re * ph[q] * s->dt;
        Lp.im += L[q].im * ph[q] * s->dt;
    }
    const double a_t_re = Lp.re + eta * Nt.re, a_t_im = Lp.im + eta * Nt.im;
    const double a_p_re = Lt.re - eta * Np.re, a_p_im = Lt.im - eta * Np.im;
    const double kk = k * k / (4.0 * NF_PI);
    out[1] = kk * (a_t_re * a_t_re + a_t_im * a_t_im) / inc2;
    out[2] = kk * (a_p_re * a_p_re + a_p_im * a_p_im) / inc2;
    out[0] = out[1] + out[2];
    return 0;
}
