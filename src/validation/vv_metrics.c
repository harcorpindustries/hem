/*
 * Comparison metrics of the V&V report:
 *   - Feature Selective Validation (FSV), following the method of IEEE Std 1597.1-2022 as
 *     published in the open literature: Duffy et al., IEEE Trans. EMC 48(3) 449-459 (2006);
 *     Orlandi et al., ibid. 460-467; the formulas as written out in Bongiorno and Mariscotti,
 *     Electronics 11(16) 2532 (2022), Eqs. 1-12; GRADE and SPREAD as in Archambeault's FSV
 *     tutorial (IBIS quality committee, 2010);
 *   - the grid convergence index: Celik, Ghia, Roache and Freitas, J. Fluids Eng. 130(7)
 *     078001 (2008), with Roache's factor of safety 1.25 for three grids;
 *   - simple error norms.
 */
#include "validation/vv.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;

/* ------------------------------------------------------------------ FSV */

/* The DC part is the first five bins of the transform (bins 0..4); the low/high break point
 * is where the running sum of |X| above the DC bins reaches 40 % of its total. */
#define FSV_DC_BINS 5
#define FSV_BREAK   0.4

int vv_fsv_category(double v) {
    static const double bounds[VV_FSV_CATS - 1] = {0.1, 0.2, 0.4, 0.8, 1.6};
    if (!isfinite(v)) {
        return VV_FSV_CATS - 1;
    }
    for (int i = 0; i < VV_FSV_CATS - 1; ++i) {
        if (v <= bounds[i]) {
            return i;
        }
    }
    return VV_FSV_CATS - 1;
}

const char *vv_fsv_category_name(int cat) {
    static const char *const names[VV_FSV_CATS] = {"Excellent", "Very good", "Good",
                                                   "Fair",      "Poor",      "Very poor"};
    return cat >= 0 && cat < VV_FSV_CATS ? names[cat] : "?";
}

const char *vv_fsv_spread_name(int spread) {
    switch (spread) {
    case 1:
        return "very consistent";
    case 2:
        return "consistent";
    case 3:
        return "moderately consistent";
    case 4:
        return "inconsistent";
    default:
        return "very inconsistent";
    }
}

/* Splits x (n points) into its DC, low and high parts by masking the bins of its DFT (the
 * mirrored bins with them, so each part is real) and transforming back. */
static void fsv_split(const double *x, int n, int brk, double *dc, double *lo, double *hi,
                      double *re, double *im) {
    for (int k = 0; k < n; ++k) {
        double sr = 0.0, si = 0.0;
        for (int i = 0; i < n; ++i) {
            const double a = -2.0 * k_pi * (double)((long long)k * i % n) / n;
            sr += x[i] * cos(a);
            si += x[i] * sin(a);
        }
        re[k] = sr;
        im[k] = si;
    }
    for (int i = 0; i < n; ++i) {
        double d = 0.0, l = 0.0, h = 0.0;
        for (int k = 0; k < n; ++k) {
            const int f = k <= n / 2 ? k : n - k; /* the bin's frequency index */
            const double a = 2.0 * k_pi * (double)((long long)k * i % n) / n;
            const double v = (re[k] * cos(a) - im[k] * sin(a)) / n;
            if (f < FSV_DC_BINS) {
                d += v;
            } else if (f <= brk) {
                l += v;
            } else {
                h += v;
            }
        }
        dc[i] = d;
        lo[i] = l;
        hi[i] = h;
    }
}

/* One-sided magnitude spectrum's break point: excluding the DC bins (Duffy et al. 2006 remove
 * the DC part before locating it), the first bin at which the running sum of |X| over bins
 * FSV_DC_BINS..n/2 reaches 40 % of that sum; at least FSV_DC_BINS. */
static int fsv_breakpoint(const double *ra, const double *ia, const double *rb, const double *ib,
                          int n) {
    double total = 0.0;
    for (int k = FSV_DC_BINS; k <= n / 2; ++k) {
        total += hypot(ra[k], ia[k]) + hypot(rb[k], ib[k]);
    }
    double run = 0.0;
    int brk = n / 2;
    for (int k = FSV_DC_BINS; k <= n / 2; ++k) {
        run += hypot(ra[k], ia[k]) + hypot(rb[k], ib[k]);
        if (run >= FSV_BREAK * total) {
            brk = k;
            break;
        }
    }
    return brk < FSV_DC_BINS ? FSV_DC_BINS : brk;
}

/* Central differences (one-sided at the ends), per point. */
static void fsv_diff(const double *x, int n, double *d) {
    for (int i = 0; i < n; ++i) {
        if (i == 0) {
            d[i] = x[1] - x[0];
        } else if (i == n - 1) {
            d[i] = x[n - 1] - x[n - 2];
        } else {
            d[i] = 0.5 * (x[i + 1] - x[i - 1]);
        }
    }
}

/* Pointwise ||a_i| - |b_i|| / (scale / n * sum (|a_j| + |b_j|)), into out. */
static void fsv_term(const double *a, const double *b, int n, double scale, double *out) {
    double s = 0.0;
    for (int i = 0; i < n; ++i) {
        s += fabs(a[i]) + fabs(b[i]);
    }
    const double den = scale * s / n;
    for (int i = 0; i < n; ++i) {
        const double num = fabs(fabs(a[i]) - fabs(b[i]));
        out[i] = den > 0.0 ? num / den : 0.0;
    }
}

static void fsv_grade_spread(const double *frac, int *grade, int *spread) {
    double cum = 0.0;
    *grade = VV_FSV_CATS;
    for (int i = 0; i < VV_FSV_CATS; ++i) {
        cum += frac[i];
        if (cum > 0.85) {
            *grade = i + 1;
            break;
        }
    }
    /* the fewest adjacent categories that hold more than 85 % of the points */
    *spread = VV_FSV_CATS;
    for (int w = 1; w <= VV_FSV_CATS; ++w) {
        for (int s = 0; s + w <= VV_FSV_CATS; ++s) {
            double sum = 0.0;
            for (int i = s; i < s + w; ++i) {
                sum += frac[i];
            }
            if (sum > 0.85) {
                *spread = w;
                return;
            }
        }
    }
}

int vv_fsv(const double *a, const double *b, int n, VvFsv *out) {
    memset(out, 0, sizeof *out);
    if (!a || !b || n < 2 * FSV_DC_BINS + 2) {
        return -1;
    }
    for (int i = 0; i < n; ++i) {
        if (!isfinite(a[i]) || !isfinite(b[i])) {
            return -1;
        }
    }
    const size_t nn = (size_t)n;
    double *buf = (double *)calloc(nn * 24, sizeof(double));
    if (!buf) {
        return -1;
    }
    double *ra = buf, *ia = buf + nn, *rb = buf + 2 * nn, *ib = buf + 3 * nn;
    double *adc = buf + 4 * nn, *alo = buf + 5 * nn, *ahi = buf + 6 * nn;
    double *bdc = buf + 7 * nn, *blo = buf + 8 * nn, *bhi = buf + 9 * nn;
    double *d1 = buf + 10 * nn, *d2 = buf + 11 * nn;
    double *adm = buf + 14 * nn, *fdm = buf + 15 * nn, *odm = buf + 16 * nn;
    double *f1 = buf + 17 * nn, *f2 = buf + 18 * nn, *f3 = buf + 19 * nn;
    double *s1 = buf + 20 * nn, *s2 = buf + 21 * nn, *u1 = buf + 22 * nn, *u2 = buf + 23 * nn;

    /* the transforms first (for the break point), then the split */
    fsv_split(a, n, n, adc, alo, ahi, ra, ia);
    fsv_split(b, n, n, bdc, blo, bhi, rb, ib);
    const int brk = fsv_breakpoint(ra, ia, rb, ib, n);
    fsv_split(a, n, brk, adc, alo, ahi, ra, ia);
    fsv_split(b, n, brk, bdc, blo, bhi, rb, ib);
    out->breakpoint = brk;

    /* ADM = |lo| term + ODM exp(ODM) */
    fsv_term(adc, bdc, n, 1.0, odm);
    fsv_term(alo, blo, n, 1.0, adm);
    for (int i = 0; i < n; ++i) {
        adm[i] += odm[i] * exp(odm[i]);
    }
    /* FDM = 2 |FDM1 + FDM2 + FDM3| */
    fsv_diff(alo, n, d1);
    fsv_diff(blo, n, d2);
    fsv_term(d1, d2, n, 2.0, f1);
    fsv_diff(ahi, n, s1);
    fsv_diff(bhi, n, s2);
    fsv_term(s1, s2, n, 6.0, f2);
    fsv_diff(s1, n, u1);
    fsv_diff(s2, n, u2);
    fsv_term(u1, u2, n, 7.2, f3);
    for (int i = 0; i < n; ++i) {
        fdm[i] = 2.0 * fabs(f1[i] + f2[i] + f3[i]);
    }
    for (int i = 0; i < n; ++i) {
        const double g = sqrt(adm[i] * adm[i] + fdm[i] * fdm[i]);
        out->adm += adm[i] / n;
        out->fdm += fdm[i] / n;
        out->gdm += g / n;
        out->hist[0][vv_fsv_category(adm[i])] += 1.0 / n;
        out->hist[1][vv_fsv_category(fdm[i])] += 1.0 / n;
        out->hist[2][vv_fsv_category(g)] += 1.0 / n;
    }
    for (int m = 0; m < 3; ++m) {
        fsv_grade_spread(out->hist[m], &out->grade[m], &out->spread[m]);
    }
    out->ok = 1;
    free(buf);
    return 0;
}

/* ------------------------------------------------------------------ GCI */

int vv_gci(const double *h, const double *phi, int n, double exact, VvGci *out) {
    memset(out, 0, sizeof *out);
    out->p = out->phi_ext = out->gci21 = out->gci32 = out->asymptotic = NAN;
    out->ea21 = out->ea32 = out->eext21 = NAN;
    out->p_exact = NAN;
    if (n < 3 || !(h[0] > 0.0) || !(h[1] > h[0]) || !(h[2] > h[1])) {
        return -1;
    }
    for (int i = 0; i < 3; ++i) {
        if (!isfinite(phi[i])) {
            return -1;
        }
    }
    const double r21 = h[1] / h[0], r32 = h[2] / h[1];
    const double e21 = phi[1] - phi[0], e32 = phi[2] - phi[1];
    out->r21 = r21;
    out->r32 = r32;
    out->ea21 = phi[0] != 0.0 ? fabs(e21 / phi[0]) : NAN;
    out->ea32 = phi[1] != 0.0 ? fabs(e32 / phi[1]) : NAN;
    if (isfinite(exact)) {
        const double ea = fabs(phi[0] - exact), eb = fabs(phi[1] - exact);
        out->p_exact = ea > 0.0 && eb > 0.0 ? log(eb / ea) / log(r21) : NAN;
    }
    if (e21 == 0.0 || e32 == 0.0) {
        out->convergence = 0; /* converged to round-off on one pair, or not resolved */
        return 0;
    }
    const double ratio = e32 / e21;
    const double s = ratio > 0.0 ? 1.0 : -1.0;
    out->convergence = s > 0.0 ? (fabs(ratio) > 1.0 ? 1 : 0) : -1;
    /* fixed-point iteration for p (Celik et al. 2008, Eqs. 3-5) */
    double p = fabs(log(fabs(ratio))) / log(r21);
    for (int it = 0; it < 200; ++it) {
        const double num = pow(r21, p) - s, den = pow(r32, p) - s;
        const double q = num > 0.0 && den > 0.0 ? log(num / den) : 0.0;
        const double next = fabs(log(fabs(ratio)) + q) / log(r21);
        if (!isfinite(next)) {
            break;
        }
        if (fabs(next - p) < 1e-12) {
            p = next;
            break;
        }
        p = next;
    }
    out->p = p;
    const double rp = pow(r21, p);
    if (!(rp > 1.0 + 1e-12)) {
        return 0;
    }
    out->phi_ext = (rp * phi[0] - phi[1]) / (rp - 1.0);
    out->eext21 = out->phi_ext != 0.0 ? fabs((out->phi_ext - phi[0]) / out->phi_ext) : NAN;
    out->gci21 = 1.25 * out->ea21 / (rp - 1.0);
    const double rp32 = pow(r32, p);
    out->gci32 = rp32 > 1.0 ? 1.25 * out->ea32 / (rp32 - 1.0) : NAN;
    out->asymptotic = out->gci21 > 0.0 ? out->gci32 / (rp * out->gci21) : NAN;
    out->ok = 1;
    return 0;
}

/* ------------------------------------------------------------------ norms */

double vv_l2_rel(const double *a, const double *b, int n) {
    double num = 0.0, den = 0.0;
    for (int i = 0; i < n; ++i) {
        num += (a[i] - b[i]) * (a[i] - b[i]);
        den += b[i] * b[i];
    }
    return den > 0.0 ? sqrt(num / den) : (num > 0.0 ? INFINITY : 0.0);
}

double vv_max_abs(const double *a, const double *b, int n) {
    double m = 0.0;
    for (int i = 0; i < n; ++i) {
        m = fmax(m, fabs(a[i] - b[i]));
    }
    return m;
}
