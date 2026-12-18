#include "fdtd/nf2ff.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(HEM_HAVE_ACCELERATE)
#define ACCELERATE_NEW_LAPACK
#include <Accelerate/Accelerate.h>
#endif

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

/* C (m x n) = A (m x k) B (k x n), complex, row-major, interleaved (re, im). */
static void zgemm(size_t m, size_t n, size_t k, const double *A, const double *B, double *C) {
#if defined(HEM_HAVE_ACCELERATE)
    /* interleaved (re, im) doubles are the layout of C99 complex double */
    const __LAPACK_double_complex one = 1.0, zero = 0.0;
    cblas_zgemm(CblasRowMajor, CblasNoTrans, CblasNoTrans, (__LAPACK_int)m, (__LAPACK_int)n,
                (__LAPACK_int)k, &one, (const __LAPACK_double_complex *)(const void *)A,
                (__LAPACK_int)k, (const __LAPACK_double_complex *)(const void *)B, (__LAPACK_int)n,
                &zero, (__LAPACK_double_complex *)(void *)C, (__LAPACK_int)n);
#else
    memset(C, 0, 2u * m * n * sizeof(double));
    for (size_t i = 0; i < m; ++i) {
        double *c = C + 2u * i * n;
        for (size_t q = 0; q < k; ++q) {
            const double ar = A[2u * (i * k + q)], ai = A[2u * (i * k + q) + 1u];
            if (ar == 0.0 && ai == 0.0) {
                continue;
            }
            const double *b = B + 2u * q * n;
            for (size_t j = 0; j < n; ++j) {
                c[2u * j] += ar * b[2u * j] - ai * b[2u * j + 1u];
                c[2u * j + 1u] += ar * b[2u * j + 1u] + ai * b[2u * j];
            }
        }
    }
#endif
}

/* Directions per batch: the phase and product matrices stay small (a few MB). */
#define NF_BATCH 256u

int hem_nf2ff_rcs_many(const HemFdtdSetup *s, const float *dft, uint32_t fi, size_t count,
                       const double *theta, const double *phi, double (*out)[3]) {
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
            for (size_t q = 0; q < count; ++q) {
                out[q][0] = out[q][1] = out[q][2] = 0.0;
            }
            return -2;
        }
    }
    if (count == 0) {
        return 0;
    }
    const double k = 2.0 * NF_PI * f / HEM_C0;
    const double eta = HEM_MU0 * HEM_C0;
    const double d[3] = {s->dx, s->dy, s->dz};
    double ctr[3];
    for (int a = 0; a < 3; ++a) {
        ctr[a] = s->origin[a] + 0.5 * (double)(s->ff_lo[a] + s->ff_hi[a]) * d[a];
    }
    uint32_t wmax = 1, hmax = 1;
    for (int face = 0; face < 6; ++face) {
        const HemFdtdMonitor *m = &s->mon[s->ff_mon[face]];
        wmax = m->w > wmax ? m->w : wmax;
        hmax = m->h > hmax ? m->h : hmax;
    }
    const size_t nb = count < NF_BATCH ? count : NF_BATCH;
    /* per face: the weighted fields as two (2h x w) complex matrices, E over H, for the
     * tangential component along u (P) and along v (Q); the phases along u for every direction
     * of a batch (w x nb, half-cell and node points) and the products (2h x nb) */
    const size_t mat = 2u * 2u * (size_t)hmax * wmax, ph = 2u * (size_t)wmax * nb,
                 prod = 2u * 2u * (size_t)hmax * nb, tab = 2u * 2u * (size_t)hmax;
    double *buf = (double *)malloc((2u * mat + 2u * ph + 2u * prod + tab) * sizeof(double));
    /* N and L of every direction of the batch */
    Cplx(*NL)[6] = (Cplx(*)[6])malloc(nb * sizeof *NL);
    if (!buf || !NL) {
        free(buf);
        free(NL);
        return -1;
    }
    double *P = buf, *Q = P + mat, *Uh = Q + mat, *U0 = Uh + ph, *CP = U0 + ph, *CQ = CP + prod;
    Cplx *vt = (Cplx *)(CQ + prod); /* v0 then vh, hmax each */
    for (size_t first = 0; first < count; first += nb) {
        const size_t nd = count - first < nb ? count - first : nb;
        memset(NL, 0, nd * sizeof *NL);
        for (int face = 0; face < 6; ++face) {
            const HemFdtdMonitor *m = &s->mon[s->ff_mon[face]];
            const uint32_t a = m->axis;
            const double sgn = (face & 1) ? 1.0 : -1.0;
            int ua, va;
            tangential_axes(a, &ua, &va);
            const uint32_t w = m->w, h = m->h;
            const size_t cells = (size_t)w * h;
            const float *base = dft + m->offset + (size_t)fi * m->ncomp * 2u * cells;
            const double dd = d[ua] * d[va];
            /* E_ct is staggered along ct, H_ct along the other in-plane axis (the mean of the
             * two planes around the face); the trapezoid weights of the face's edges are in */
            for (uint32_t iv = 0; iv < h; ++iv) {
                const double wv = (iv == 0 || iv + 1 == h) ? 0.5 : 1.0;
                for (uint32_t iu = 0; iu < w; ++iu) {
                    const size_t cell = iu + (size_t)w * iv;
                    const double wu = (iu == 0 || iu + 1 == w) ? 0.5 : 1.0;
                    double *pe = P + 2u * ((size_t)iv * w + iu);
                    double *pH = P + 2u * (((size_t)h + iv) * w + iu);
                    double *qe = Q + 2u * ((size_t)iv * w + iu);
                    double *qH = Q + 2u * (((size_t)h + iv) * w + iu);
                    if (iu + 1 < w) {
                        const double c = dd * wv;
                        pe[0] = c * base[0 * cells + cell];
                        pe[1] = c * base[1 * cells + cell];
                        pH[0] = c * 0.5 *
                                ((double)base[6 * cells + cell] + (double)base[10 * cells + cell]);
                        pH[1] = c * 0.5 *
                                ((double)base[7 * cells + cell] + (double)base[11 * cells + cell]);
                    } else {
                        pe[0] = pe[1] = pH[0] = pH[1] = 0.0;
                    }
                    if (iv + 1 < h) {
                        const double c = dd * wu;
                        qe[0] = c * base[2 * cells + cell];
                        qe[1] = c * base[3 * cells + cell];
                        qH[0] = c * 0.5 *
                                ((double)base[4 * cells + cell] + (double)base[8 * cells + cell]);
                        qH[1] = c * 0.5 *
                                ((double)base[5 * cells + cell] + (double)base[9 * cells + cell]);
                    } else {
                        qe[0] = qe[1] = qH[0] = qH[1] = 0.0;
                    }
                }
            }
            /* the phase exp(i k rh . r) separates over the three axes: along u it is a matrix
             * over (point, direction), along v and the face a factor per direction below */
            for (size_t q = 0; q < nd; ++q) {
                const double t = theta[first + q], p = phi[first + q];
                const double rh[3] = {sin(t) * cos(p), sin(t) * sin(p), cos(t)};
                const double kr = k * rh[ua];
                for (uint32_t iu = 0; iu < w; ++iu) {
                    const double x = s->origin[ua] + (double)(m->u0 + iu) * d[ua] - ctr[ua];
                    Uh[2u * (iu * nd + q)] = cos(kr * (x + 0.5 * d[ua]));
                    Uh[2u * (iu * nd + q) + 1u] = sin(kr * (x + 0.5 * d[ua]));
                    U0[2u * (iu * nd + q)] = cos(kr * x);
                    U0[2u * (iu * nd + q) + 1u] = sin(kr * x);
                }
            }
            zgemm(2u * h, nd, w, P, Uh, CP);
            zgemm(2u * h, nd, w, Q, U0, CQ);
            for (size_t q = 0; q < nd; ++q) {
                const double t = theta[first + q], p = phi[first + q];
                const double rh[3] = {sin(t) * cos(p), sin(t) * sin(p), cos(t)};
                Cplx *v0 = vt, *vh = vt + hmax;
                phase_table(k * rh[va], s->origin[va], d[va], ctr[va], m->v0, h, v0, vh);
                const Cplx fa =
                    cexpi(k * rh[a] * (s->origin[a] + (double)m->index * d[a] - ctr[a]));
                Cplx se[2] = {{0, 0}, {0, 0}}, sh[2] = {{0, 0}, {0, 0}};
                for (uint32_t iv = 0; iv < h; ++iv) {
                    const Cplx a0 = cmul(fa, v0[iv]), ah = cmul(fa, vh[iv]);
                    const Cplx e0 = {CP[2u * (iv * nd + q)], CP[2u * (iv * nd + q) + 1u]};
                    const Cplx h1 = {CP[2u * ((h + iv) * nd + q)],
                                     CP[2u * ((h + iv) * nd + q) + 1u]};
                    const Cplx e1 = {CQ[2u * (iv * nd + q)], CQ[2u * (iv * nd + q) + 1u]};
                    const Cplx h0 = {CQ[2u * ((h + iv) * nd + q)],
                                     CQ[2u * ((h + iv) * nd + q) + 1u]};
                    const Cplx x0 = cmul(a0, e0), x1 = cmul(a0, h1), x2 = cmul(ah, e1),
                               x3 = cmul(ah, h0);
                    se[0].re += x0.re;
                    se[0].im += x0.im;
                    sh[1].re += x1.re;
                    sh[1].im += x1.im;
                    se[1].re += x2.re;
                    se[1].im += x2.im;
                    sh[0].re += x3.re;
                    sh[0].im += x3.im;
                }
                Cplx *N = NL[q], *L = NL[q] + 3;
                for (int tt = 0; tt < 2; ++tt) {
                    const int ct = tt == 0 ? ua : va;
                    /* direction of n x e_ct */
                    double cr[3] = {0, 0, 0};
                    cr[0] = (a == 1 ? 1 : 0) * (ct == 2) - (a == 2 ? 1 : 0) * (ct == 1);
                    cr[1] = (a == 2 ? 1 : 0) * (ct == 0) - (a == 0 ? 1 : 0) * (ct == 2);
                    cr[2] = (a == 0 ? 1 : 0) * (ct == 1) - (a == 1 ? 1 : 0) * (ct == 0);
                    for (int c = 0; c < 3; ++c) {
                        /* M = -n x E, J = n x H */
                        L[c].re += -sgn * cr[c] * se[tt].re;
                        L[c].im += -sgn * cr[c] * se[tt].im;
                        N[c].re += sgn * cr[c] * sh[tt].re;
                        N[c].im += sgn * cr[c] * sh[tt].im;
                    }
                }
            }
        }
        for (size_t q = 0; q < nd; ++q) {
            const double t = theta[first + q], p = phi[first + q];
            const double th[3] = {cos(t) * cos(p), cos(t) * sin(p), -sin(t)};
            const double phv[3] = {-sin(p), cos(p), 0.0};
            const Cplx *N = NL[q], *L = NL[q] + 3;
            /* project; DFT sums are scaled by dt like the incident spectrum */
            Cplx Nt = {0, 0}, Np = {0, 0}, Lt = {0, 0}, Lp = {0, 0};
            for (int c = 0; c < 3; ++c) {
                Nt.re += N[c].re * th[c] * s->dt;
                Nt.im += N[c].im * th[c] * s->dt;
                Np.re += N[c].re * phv[c] * s->dt;
                Np.im += N[c].im * phv[c] * s->dt;
                Lt.re += L[c].re * th[c] * s->dt;
                Lt.im += L[c].im * th[c] * s->dt;
                Lp.re += L[c].re * phv[c] * s->dt;
                Lp.im += L[c].im * phv[c] * s->dt;
            }
            const double a_t_re = Lp.re + eta * Nt.re, a_t_im = Lp.im + eta * Nt.im;
            const double a_p_re = Lt.re - eta * Np.re, a_p_im = Lt.im - eta * Np.im;
            const double kk = k * k / (4.0 * NF_PI);
            double *o = out[first + q];
            o[1] = kk * (a_t_re * a_t_re + a_t_im * a_t_im) / inc2;
            o[2] = kk * (a_p_re * a_p_re + a_p_im * a_p_im) / inc2;
            o[0] = o[1] + o[2];
        }
    }
    free(buf);
    free(NL);
    return 0;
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
