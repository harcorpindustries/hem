/*
 * Lamb's problem: the vertical displacement of the free surface of an elastic half-space under
 * a vertical point force on the surface (Lamb 1904), the reference of the structures tests.
 *
 * For a load P exp(i w t) pressing down on the surface, the downward displacement of the surface
 * at distance r is (e.g. Graff, Wave Motion in Elastic Solids, 1975, 6.3; Kausel, Fundamental
 * Solutions in Elastodynamics, 2006):
 *
 *   w(r, w) = -P / (2 pi mu) * int_0^inf  ks^2 nu_p k J0(k r) / F(k) dk
 *   F(k) = (2 k^2 - ks^2)^2 - 4 k^2 nu_p nu_s,  nu_{p,s} = sqrt(k^2 - k_{p,s}^2), Re >= 0
 *
 * with k_p = w / c_p, k_s = w / c_s. As k grows the integrand tends to the constant
 * -(1 - nu) J0(k r), whose integral is -(1 - nu) / r: it is subtracted and added back exactly,
 * which leaves a remainder decaying as 1 / k^2 (and gives Boussinesq's static displacement
 * (1 - nu) P / (2 pi mu r) as w -> 0, which the tests check). The poles of the Rayleigh wave
 * and the branch points sit on the real k axis; they are moved off it by evaluating at complex
 * frequency w - i eps (the exponential window method), and the time series is multiplied back
 * by exp(eps t). Lossy media take complex moduli M(w) (a constant-Q solid's), which the same
 * integral handles unchanged.
 *
 * The time series: w(t) = sum over frequencies of S(w - i eps) w(r, w - i eps) exp(i w t),
 * where S is the transform of the source history P(t) sampled at dt (a discrete Fourier
 * transform of P(t) exp(-eps t)).
 */
#ifndef HEM_TESTS_STRUCT_LAMB_H
#define HEM_TESTS_STRUCT_LAMB_H

#include <math.h>
#include <stdlib.h>

/* The Bessel function J0, to 5e-9 absolutely (the rational and asymptotic approximations of
 * Press et al., Numerical Recipes, 6.5): portable, unlike the XSI j0. */
static double LAMB_J0(double x) {
    const double ax = fabs(x);
    if (ax < 8.0) {
        const double y = x * x;
        const double a1 =
            57568490574.0 +
            y * (-13362590354.0 +
                 y * (651619640.7 + y * (-11214424.18 + y * (77392.33017 + y * (-184.9052456)))));
        const double a2 =
            57568490411.0 +
            y * (1029532985.0 + y * (9494680.718 + y * (59272.64853 + y * (267.8532712 + y))));
        return a1 / a2;
    }
    const double z = 8.0 / ax, y = z * z, xx = ax - 0.785398164;
    const double a1 =
        1.0 + y * (-0.1098628627e-2 +
                   y * (0.2734510407e-4 + y * (-0.2073370639e-5 + y * 0.2093887211e-6)));
    const double a2 =
        -0.1562499995e-1 +
        y * (0.1430488765e-3 + y * (-0.6911147651e-5 + y * (0.7621095161e-6 - y * 0.934935152e-7)));
    return sqrt(0.636619772 / ax) * (cos(xx) * a1 - z * sin(xx) * a2);
}

typedef struct LambC {
    double re, im;
} LambC;

static LambC lc(double re, double im) {
    LambC z = {re, im};
    return z;
}
static LambC lc_add(LambC a, LambC b) {
    return lc(a.re + b.re, a.im + b.im);
}
static LambC lc_sub(LambC a, LambC b) {
    return lc(a.re - b.re, a.im - b.im);
}
static LambC lc_mul(LambC a, LambC b) {
    return lc(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}
static LambC lc_div(LambC a, LambC b) {
    const double d = b.re * b.re + b.im * b.im;
    return lc((a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d);
}
static LambC lc_scale(LambC a, double s) {
    return lc(a.re * s, a.im * s);
}
/* principal square root (Re >= 0) */
static LambC lc_sqrt(LambC a) {
    const double m = sqrt(a.re * a.re + a.im * a.im);
    double re = sqrt(0.5 * (m + a.re));
    double im = sqrt(fmax(0.5 * (m - a.re), 0.0));
    if (a.im < 0.0) {
        im = -im;
    }
    return lc(re, im);
}

/* The integrand ks^2 nu_p k / F(k) less its limit -(1 - nu) (with nu from the relaxed
 * moduli: the limit is -(cp^2 / (2 (cp^2 - cs^2)))), at real k; kp2, ks2 are k_p^2, k_s^2. */
static LambC lamb_kernel(double k, LambC kp2, LambC ks2, LambC lim) {
    const LambC k2 = lc(k * k, 0.0);
    const LambC np = lc_sqrt(lc_sub(k2, kp2));
    const LambC ns = lc_sqrt(lc_sub(k2, ks2));
    const LambC a = lc_sub(lc_scale(k2, 2.0), ks2);
    const LambC F = lc_sub(lc_mul(a, a), lc_scale(lc_mul(np, ns), 4.0 * k * k));
    const LambC num = lc_scale(lc_mul(ks2, np), k);
    return lc_sub(lc_div(num, F), lim);
}

/* int_0^inf (kernel) J0(k r) dk + lim / r: the bracket of w(r, w) at complex w. Composite
 * Simpson with steps fine near the poles and branch points (k < 2 |k_s|) and coarser beyond. */
static LambC lamb_integral(double r, LambC kp2, LambC ks2, LambC lim, double eps_k) {
    const double ksr = sqrt(sqrt(ks2.re * ks2.re + ks2.im * ks2.im));
    const double k1 = 2.0 * ksr, k2 = 60.0 * ksr + 60.0 / r;
    LambC sum = lc(0.0, 0.0);
    for (int seg = 0; seg < 2; ++seg) {
        const double a = seg ? k1 : 0.0, b = seg ? k2 : k1;
        double h = seg ? fmin(0.25 / r, 0.05 * ksr) : fmin(0.25 / r, 0.1 * eps_k);
        long m = (long)ceil((b - a) / h);
        m += m & 1;
        h = (b - a) / (double)m;
        LambC acc = lc(0.0, 0.0);
        for (long i = 0; i <= m; ++i) {
            const double k = a + h * (double)i;
            const double wgt = (i == 0 || i == m) ? 1.0 : ((i & 1) ? 4.0 : 2.0);
            acc = lc_add(acc, lc_scale(lamb_kernel(k, kp2, ks2, lim), wgt * LAMB_J0(k * r)));
        }
        sum = lc_add(sum, lc_scale(acc, h / 3.0));
    }
    return lc_add(sum, lc_scale(lim, 1.0 / r));
}

/* The downward surface displacement w(r, t_i) for i < nt at t_i = (i + 1) dt (the times a
 * probe records), for a downward point force history P(t) given at the same times (P[i] at
 * (i + 1/2) dt: the force of step i), in a half-space of density rho with relaxed P and S
 * speeds cp, cs; mp(w), ms(w): the complex modulus factors M(w) / M_R (NULL: elastic). The
 * transform uses a period of `pad` times the series and an exponential window. */
typedef void (*LambModulus)(double w, double *re, double *im, const void *ctx);

static void lamb_surface(double rho, double cp, double cs, LambModulus mp, LambModulus ms,
                         const void *ctx, double r, const double *P, int nt, double dt, int pad,
                         double *out) {
    const double pi = 3.14159265358979323846;
    const int N = nt * pad;
    const double T = N * dt;
    const double eps = 5.0 / T;
    const double mu_r = rho * cs * cs, Mp_r = rho * cp * cp;
    const double lim_v = -cp * cp / (2.0 * (cp * cp - cs * cs));
    /* source spectrum at w_m - i eps, m = 0..N/2 */
    const int nf = N / 2 + 1;
    LambC *spec = (LambC *)calloc((size_t)nf, sizeof(LambC));
    double smax = 0.0; /* a bound of |S|: the integral of |P| */
    for (int i = 0; i < nt; ++i) {
        smax += fabs(P[i]) * dt;
    }
    for (int m = 0; m < nf; ++m) {
        const double w = 2.0 * pi * m / T;
        LambC s = lc(0.0, 0.0);
        for (int i = 0; i < nt; ++i) {
            const double t = (i + 0.5) * dt;
            const double damp = exp(-eps * t) * dt;
            s = lc_add(s, lc(P[i] * damp * cos(w * t), -P[i] * damp * sin(w * t)));
        }
        spec[m] = lc(0.0, 0.0);
        if (sqrt(s.re * s.re + s.im * s.im) < 1e-9 * smax) {
            continue; /* the source has (numerically) nothing at this frequency */
        }
        /* response at w - i eps */
        LambC wc = lc(w, -eps);
        LambC Mp = lc(Mp_r, 0.0), mu = lc(mu_r, 0.0);
        if (mp && ms) {
            double re, im;
            mp(w, &re, &im, ctx);
            Mp = lc(Mp_r * re, Mp_r * im);
            ms(w, &re, &im, ctx);
            mu = lc(mu_r * re, mu_r * im);
        }
        const LambC w2 = lc_mul(wc, wc);
        const LambC kp2 = lc_div(lc_scale(w2, rho), Mp);
        const LambC ks2 = lc_div(lc_scale(w2, rho), mu);
        const LambC lim = lc(lim_v, 0.0);
        const LambC I = lamb_integral(r, kp2, ks2, lim, eps / cs);
        /* w = -P / (2 pi mu) I */
        const LambC resp = lc_scale(lc_div(I, mu), -1.0 / (2.0 * pi));
        spec[m] = lc_mul(s, resp);
    }
    /* inverse transform (real series), times exp(eps t) */
    for (int i = 0; i < nt; ++i) {
        const double t = (i + 1) * dt;
        double v = 0.0;
        for (int m = 0; m < nf; ++m) {
            const double w = 2.0 * pi * m / T;
            const double f = (m == 0 || (N % 2 == 0 && m == nf - 1)) ? 1.0 : 2.0;
            v += f * (spec[m].re * cos(w * t) - spec[m].im * sin(w * t));
        }
        out[i] = v / T * exp(eps * t);
    }
    free(spec);
}

#endif
