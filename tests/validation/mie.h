/*
 * Mie series for a homogeneous lossless dielectric sphere (Bohren & Huffman, BHMIE).
 * Bistatic RCS for an incident plane wave along +z polarised along x:
 *   E-plane (phi = 0):   sigma = lambda^2 / pi |S2(theta)|^2
 *   H-plane (phi = 90):  sigma = lambda^2 / pi |S1(theta)|^2
 * theta measured from the propagation direction (theta = 180 deg is backscatter).
 */
#ifndef HEM_TEST_MIE_H
#define HEM_TEST_MIE_H

#include <math.h>
#include <stdlib.h>

typedef struct MieC {
    double re, im;
} MieC;

static inline MieC mie_c(double re, double im) {
    MieC c;
    c.re = re;
    c.im = im;
    return c;
}
static inline MieC mie_add(MieC a, MieC b) {
    return mie_c(a.re + b.re, a.im + b.im);
}
static inline MieC mie_sub(MieC a, MieC b) {
    return mie_c(a.re - b.re, a.im - b.im);
}
static inline MieC mie_scale(MieC a, double s) {
    return mie_c(a.re * s, a.im * s);
}
static inline MieC mie_div(MieC a, MieC b) {
    double d = b.re * b.re + b.im * b.im;
    return mie_c((a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d);
}

/* Scattering amplitudes S1, S2 at cos(theta) = mu; x = k a, m = sqrt(eps_r) (real). */
static inline void mie_s12(double x, double m, double mu, MieC *s1, MieC *s2) {
    const int nstop = (int)(x + 4.0 * pow(x, 1.0 / 3.0) + 2.0);
    const double y = m * x;
    const int nmx = (int)(fmax((double)nstop, fabs(y)) + 15.0);
    double *d = (double *)calloc((size_t)nmx + 1, sizeof(double));
    for (int n = nmx; n > 1; --n) {
        d[n - 1] = n / y - 1.0 / (d[n] + n / y);
    }
    double psi0 = cos(x), psi1 = sin(x), chi0 = -sin(x), chi1 = cos(x);
    MieC xi1 = mie_c(psi1, -chi1);
    double pi0 = 0.0, pi1 = 1.0;
    *s1 = mie_c(0.0, 0.0);
    *s2 = mie_c(0.0, 0.0);
    for (int n = 1; n <= nstop; ++n) {
        const double fn = (2.0 * n + 1.0) / (n * (n + 1.0));
        const double psi = (2.0 * n - 1.0) * psi1 / x - psi0;
        const double chi = (2.0 * n - 1.0) * chi1 / x - chi0;
        const MieC xi = mie_c(psi, -chi);
        const double ta = d[n] / m + n / x, tb = m * d[n] + n / x;
        const MieC an = mie_div(mie_c(ta * psi - psi1, 0.0), mie_sub(mie_scale(xi, ta), xi1));
        const MieC bn = mie_div(mie_c(tb * psi - psi1, 0.0), mie_sub(mie_scale(xi, tb), xi1));
        const double pin = pi1;
        const double taun = n * mu * pin - (n + 1.0) * pi0;
        *s1 = mie_add(*s1, mie_scale(mie_add(mie_scale(an, pin), mie_scale(bn, taun)), fn));
        *s2 = mie_add(*s2, mie_scale(mie_add(mie_scale(an, taun), mie_scale(bn, pin)), fn));
        pi1 = ((2.0 * n + 1.0) * mu * pin - (n + 1.0) * pi0) / n;
        pi0 = pin;
        psi0 = psi1;
        psi1 = psi;
        chi0 = chi1;
        chi1 = chi;
        xi1 = mie_c(psi1, -chi1);
    }
    free(d);
}

/* Bistatic RCS (m^2) of a sphere of radius a at frequency f; plane 0 = E-plane, 1 = H-plane. */
static inline double mie_rcs(double a, double eps_r, double f, double theta, int plane) {
    const double c0 = 299792458.0;
    const double k = 2.0 * 3.14159265358979323846 * f / c0;
    MieC s1, s2;
    mie_s12(k * a, sqrt(eps_r), cos(theta), &s1, &s2);
    const MieC s = plane == 0 ? s2 : s1;
    return 4.0 * 3.14159265358979323846 * (s.re * s.re + s.im * s.im) / (k * k);
}

#endif
