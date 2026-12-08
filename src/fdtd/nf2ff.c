#include "fdtd/nf2ff.h"

#include <math.h>
#include <string.h>

#define NF_PI 3.14159265358979323846

typedef struct Cplx {
    double re, im;
} Cplx;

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
        const size_t cells = (size_t)m->w * m->h;
        const float *base = dft + m->offset + (size_t)fi * m->ncomp * 2u * cells;
        for (uint32_t iv = 0; iv < m->h; ++iv) {
            for (uint32_t iu = 0; iu < m->w; ++iu) {
                const size_t cell = iu + (size_t)m->w * iv;
                double node[3];
                node[a] = s->origin[a] + (double)m->index * d[a] - ctr[a];
                node[ua] = s->origin[ua] + (double)(m->u0 + iu) * d[ua] - ctr[ua];
                node[va] = s->origin[va] + (double)(m->v0 + iv) * d[va] - ctr[va];
                for (int t = 0; t < 2; ++t) { /* tangential component along ua (t=0) or va */
                    const int ct = t == 0 ? ua : va, other = t == 0 ? va : ua;
                    const uint32_t i_ct = t == 0 ? iu : iv, i_o = t == 0 ? iv : iu;
                    const uint32_t n_ct = t == 0 ? m->w : m->h, n_o = t == 0 ? m->h : m->w;
                    /* direction of n x e_ct */
                    double cr[3] = {0, 0, 0};
                    cr[0] = (a == 1 ? 1 : 0) * (ct == 2) - (a == 2 ? 1 : 0) * (ct == 1);
                    cr[1] = (a == 2 ? 1 : 0) * (ct == 0) - (a == 0 ? 1 : 0) * (ct == 2);
                    cr[2] = (a == 0 ? 1 : 0) * (ct == 1) - (a == 1 ? 1 : 0) * (ct == 0);
                    /* E_ct: staggered along ct, unstaggered along `other` */
                    if (i_ct + 1 < n_ct) {
                        const double wgt =
                            d[ua] * d[va] * ((i_o == 0 || i_o + 1 == n_o) ? 0.5 : 1.0);
                        double r[3] = {node[0], node[1], node[2]};
                        r[ct] += 0.5 * d[ct];
                        const double re = base[(size_t)(2 * t) * cells + cell];
                        const double im = base[(size_t)(2 * t + 1) * cells + cell];
                        const double kr = k * (rh[0] * r[0] + rh[1] * r[1] + rh[2] * r[2]);
                        const double c = cos(kr), sn = sin(kr);
                        /* M = -n x E */
                        for (int q = 0; q < 3; ++q) {
                            const double g = -sgn * cr[q] * wgt;
                            L[q].re += g * (re * c - im * sn);
                            L[q].im += g * (re * sn + im * c);
                        }
                    }
                    /* H_ct: staggered along `other` (and the normal), unstaggered along ct */
                    if (i_o + 1 < n_o) {
                        const double wgt =
                            d[ua] * d[va] * ((i_ct == 0 || i_ct + 1 == n_ct) ? 0.5 : 1.0);
                        double r[3] = {node[0], node[1], node[2]};
                        r[other] += 0.5 * d[other];
                        const size_t s0 = (size_t)(2 + t), s1 = (size_t)(4 + t);
                        const double re =
                            0.5 * (base[(2 * s0) * cells + cell] + base[(2 * s1) * cells + cell]);
                        const double im = 0.5 * (base[(2 * s0 + 1) * cells + cell] +
                                                 base[(2 * s1 + 1) * cells + cell]);
                        const double kr = k * (rh[0] * r[0] + rh[1] * r[1] + rh[2] * r[2]);
                        const double c = cos(kr), sn = sin(kr);
                        /* J = n x H */
                        for (int q = 0; q < 3; ++q) {
                            const double g = sgn * cr[q] * wgt;
                            N[q].re += g * (re * c - im * sn);
                            N[q].im += g * (re * sn + im * c);
                        }
                    }
                }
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
