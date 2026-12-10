/*
 * IAPWS-IF97: the Industrial Formulation 1997 for the Thermodynamic Properties of Water and
 * Steam (IAPWS, revised release 2007). Regions 1 (liquid), 2 (vapour) and 4 (saturation);
 * the coefficients are those of the release, Tables 2, 10, 11 and 34. Also the IAPWS 2011
 * sublimation pressure of ice Ih.
 */
#include "thermo/thermo.h"

#include <math.h>
#include <string.h>

#define R_WATER 461.526 /* J/(kg K), specific gas constant of IF97 */

/* ------------------------------------------------------------------ region 4 (saturation) */

static const double k_n4[11] = {0.0,
                                0.11670521452767e4,
                                -0.72421316703206e6,
                                -0.17073846940092e2,
                                0.12020824702470e5,
                                -0.32325550322333e7,
                                0.14915108613530e2,
                                -0.48232657361591e4,
                                0.40511340542057e6,
                                -0.23855557567849,
                                0.65017534844798e3};

double hem_water_psat(double T) {
    if (!(T >= 273.15 && T <= 647.096)) {
        return NAN;
    }
    const double *n = k_n4;
    const double th = T + n[9] / (T - n[10]);
    const double A = th * th + n[1] * th + n[2];
    const double B = n[3] * th * th + n[4] * th + n[5];
    const double C = n[6] * th * th + n[7] * th + n[8];
    const double x = 2.0 * C / (-B + sqrt(B * B - 4.0 * A * C));
    return x * x * x * x * 1e6;
}

double hem_water_tsat(double p) {
    if (!(p >= 611.213 && p <= 22.064e6)) {
        return NAN;
    }
    const double *n = k_n4;
    const double beta = pow(p / 1e6, 0.25);
    const double E = beta * beta + n[3] * beta + n[6];
    const double F = n[1] * beta * beta + n[4] * beta + n[7];
    const double G = n[2] * beta * beta + n[5] * beta + n[8];
    const double D = 2.0 * G / (-F - sqrt(F * F - 4.0 * E * G));
    return 0.5 * (n[10] + D - sqrt((n[10] + D) * (n[10] + D) - 4.0 * (n[9] + n[10] * D)));
}

/* ------------------------------------------------------------------ region 1 (liquid) */

static const int k_i1[34] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1,  1,  1,  2,  2,  2,
                             2, 2, 3, 3, 3, 4, 4, 4, 5, 8, 8, 21, 23, 29, 30, 31, 32};
static const int k_j1[34] = {-2, -1, 0,   1,  2,   3,   4,   5,   -9,  -7, -1, 0,
                             1,  3,  -3,  0,  1,   3,   17,  -4,  0,   6,  -5, -2,
                             10, -8, -11, -6, -29, -31, -38, -39, -40, -41};
static const double k_n1[34] = {
    0.14632971213167,      -0.84548187169114,    -0.37563603672040e1,   0.33855169168385e1,
    -0.95791963387872,     0.15772038513228,     -0.16616417199501e-1,  0.81214629983568e-3,
    0.28319080123804e-3,   -0.60706301565874e-3, -0.18990068218419e-1,  -0.32529748770505e-1,
    -0.21841717175414e-1,  -0.52838357969930e-4, -0.47184321073267e-3,  -0.30001780793026e-3,
    0.47661393906987e-4,   -0.44141845330846e-5, -0.72694996297594e-15, -0.31679644845054e-4,
    -0.28270797985312e-5,  -0.85205128120103e-9, -0.22425281908000e-5,  -0.65171222895601e-6,
    -0.14341729937924e-12, -0.40516996860117e-6, -0.12734301741641e-8,  -0.17424871230634e-9,
    -0.68762131295531e-18, 0.14478307828521e-19, 0.26335781662795e-22,  -0.11947622640071e-22,
    0.18228094581404e-23,  -0.93537087292458e-25};

/* x^k for integer k (negative allowed) */
static double ipow(double x, int k) {
    double r = 1.0, b = k < 0 ? 1.0 / x : x;
    for (int m = k < 0 ? -k : k; m > 0; m >>= 1) {
        if (m & 1) {
            r *= b;
        }
        b *= b;
    }
    return r;
}

int hem_if97_region1(double T, double p, HemThermoState *o) {
    if (!(T >= 273.15 && T <= 623.15 && p > 0.0 && p <= 100e6)) {
        return -1;
    }
    const double pi = p / 16.53e6, tau = 1386.0 / T;
    const double a = 7.1 - pi, b = tau - 1.222;
    double g = 0, gp = 0, gpp = 0, gt = 0, gtt = 0, gpt = 0;
    for (int i = 0; i < 34; ++i) {
        const int I = k_i1[i], J = k_j1[i];
        const double n = k_n1[i];
        const double aI = ipow(a, I), bJ = ipow(b, J);
        g += n * aI * bJ;
        gp += -n * I * ipow(a, I - 1) * bJ;
        gpp += n * I * (I - 1) * ipow(a, I - 2) * bJ;
        gt += n * aI * J * ipow(b, J - 1);
        gtt += n * aI * J * (J - 1) * ipow(b, J - 2);
        gpt += -n * I * ipow(a, I - 1) * J * ipow(b, J - 1);
    }
    memset(o, 0, sizeof *o);
    o->T = T;
    o->p = p;
    o->v = pi * gp * R_WATER * T / p;
    o->rho = 1.0 / o->v;
    o->u = R_WATER * T * (tau * gt - pi * gp);
    o->s = R_WATER * (tau * gt - g);
    o->h = R_WATER * T * tau * gt;
    o->cp = -R_WATER * tau * tau * gtt;
    o->cv = R_WATER * (-tau * tau * gtt + (gp - tau * gpt) * (gp - tau * gpt) / gpp);
    o->w = sqrt(R_WATER * T * gp * gp /
                ((gp - tau * gpt) * (gp - tau * gpt) / (tau * tau * gtt) - gpp));
    o->z = p * o->v / (R_WATER * T);
    o->phase = HEM_PHASE_LIQUID;
    return 0;
}

/* ------------------------------------------------------------------ region 2 (vapour) */

static const int k_j0[9] = {0, 1, -5, -4, -3, -2, -1, 2, 3};
static const double k_n0[9] = {-0.96927686500217e1, 0.10086655968018e2, -0.56087911283020e-2,
                               0.71452738081455e-1, -0.40710498223928,  0.14240819171444e1,
                               -0.43839511319450e1, -0.28408632460772,  0.21268463753307e-1};
static const int k_i2[43] = {1,  1,  1,  1,  1,  2,  2,  2,  2,  2,  3,  3,  3, 3,  3,
                             4,  4,  4,  5,  6,  6,  6,  7,  7,  7,  8,  8,  9, 10, 10,
                             10, 16, 16, 18, 20, 20, 20, 21, 22, 23, 24, 24, 24};
static const int k_j2[43] = {0,  1,  2,  3,  6,  1,  2,  4,  7,  36, 0,  1,  3,  6, 35,
                             1,  2,  3,  7,  3,  16, 35, 0,  11, 25, 8,  36, 13, 4, 10,
                             14, 29, 50, 57, 20, 35, 48, 21, 53, 39, 26, 40, 58};
static const double k_n2[43] = {
    -0.17731742473213e-2, -0.17834862292358e-1,  -0.45996013696365e-1,  -0.57581259083432e-1,
    -0.50325278727930e-1, -0.33032641670203e-4,  -0.18948987516315e-3,  -0.39392777243355e-2,
    -0.43797295650573e-1, -0.26674547914087e-4,  0.20481737692309e-7,   0.43870667284435e-6,
    -0.32277677238570e-4, -0.15033924542148e-2,  -0.40668253562649e-1,  -0.78847309559367e-9,
    0.12790717852285e-7,  0.48225372718507e-6,   0.22922076337661e-5,   -0.16714766451061e-10,
    -0.21171472321355e-2, -0.23895741934104e2,   -0.59059564324270e-17, -0.12621808899101e-5,
    -0.38946842435739e-1, 0.11256211360459e-10,  -0.82311340897998e1,   0.19809712802088e-7,
    0.10406965210174e-18, -0.10234747095929e-12, -0.10018179379511e-8,  -0.80882908646985e-10,
    0.10693031879409,     -0.33662250574171,     0.89185845355421e-24,  0.30629316876232e-12,
    -0.42002467698208e-5, -0.59056029685639e-25, 0.37826947613457e-5,   -0.12768608934681e-14,
    0.73087610595061e-28, 0.55414715350778e-16,  -0.94369707241210e-6};

/* The boundary between regions 2 and 3 (Pa), T from 623.15 to 863.15 K. */
static double b23_pressure(double T) {
    return (0.34805185628969e3 - 0.11671859879975e1 * T + 0.10192970039326e-2 * T * T) * 1e6;
}

int hem_if97_region2(double T, double p, HemThermoState *o) {
    if (!(T >= 273.15 && T <= 1073.15 && p > 0.0 && p <= 100e6)) {
        return -1;
    }
    if (T <= 623.15 ? p > hem_water_psat(T) * (1.0 + 1e-9) : T <= 863.15 && p > b23_pressure(T)) {
        return -1;
    }
    const double pi = p / 1e6, tau = 540.0 / T;
    double g0 = log(pi), g0t = 0, g0tt = 0;
    for (int i = 0; i < 9; ++i) {
        const int J = k_j0[i];
        g0 += k_n0[i] * ipow(tau, J);
        g0t += k_n0[i] * J * ipow(tau, J - 1);
        g0tt += k_n0[i] * J * (J - 1) * ipow(tau, J - 2);
    }
    const double g0p = 1.0 / pi;
    double gr = 0, grp = 0, grpp = 0, grt = 0, grtt = 0, grpt = 0;
    const double b = tau - 0.5;
    for (int i = 0; i < 43; ++i) {
        const int I = k_i2[i], J = k_j2[i];
        const double n = k_n2[i];
        const double pI = ipow(pi, I), bJ = ipow(b, J);
        gr += n * pI * bJ;
        grp += n * I * ipow(pi, I - 1) * bJ;
        grpp += n * I * (I - 1) * ipow(pi, I - 2) * bJ;
        grt += n * pI * J * ipow(b, J - 1);
        grtt += n * pI * J * (J - 1) * ipow(b, J - 2);
        grpt += n * I * ipow(pi, I - 1) * J * ipow(b, J - 1);
    }
    memset(o, 0, sizeof *o);
    o->T = T;
    o->p = p;
    o->v = pi * (g0p + grp) * R_WATER * T / p;
    o->rho = 1.0 / o->v;
    o->u = R_WATER * T * (tau * (g0t + grt) - pi * (g0p + grp));
    o->s = R_WATER * (tau * (g0t + grt) - (g0 + gr));
    o->h = R_WATER * T * tau * (g0t + grt);
    o->cp = -R_WATER * tau * tau * (g0tt + grtt);
    const double c = 1.0 + pi * grp - tau * pi * grpt;
    o->cv = R_WATER * (-tau * tau * (g0tt + grtt) - c * c / (1.0 - pi * pi * grpp));
    o->w = sqrt(R_WATER * T * (1.0 + 2.0 * pi * grp + pi * pi * grp * grp) /
                ((1.0 - pi * pi * grpp) + c * c / (tau * tau * (g0tt + grtt))));
    o->z = p * o->v / (R_WATER * T);
    o->phase = T > 647.096 ? HEM_PHASE_SUPERCRITICAL : HEM_PHASE_GAS;
    return 0;
}

/* ------------------------------------------------------------------ ice */

double hem_ice_psat(double T) {
    if (!(T >= 50.0 && T <= 273.16)) {
        return NAN;
    }
    static const double a[3] = {-0.212144006e2, 0.273203819e2, -0.610598130e1};
    static const double b[3] = {0.333333333e-2, 0.120666667e1, 0.170333333e1};
    const double th = T / 273.16;
    double s = 0.0;
    for (int i = 0; i < 3; ++i) {
        s += a[i] * pow(th, b[i]);
    }
    return 611.657 * exp(s / th);
}
