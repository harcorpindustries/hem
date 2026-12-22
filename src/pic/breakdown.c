/*
 * Breakdown from a time series (hem_breakdown_analyse, include/hem/solver.h): a least-squares fit
 * of ln(y) against t over the later half of the series, the first generations of an avalanche
 * being transients. A Townsend discharge breaks down when each generation of electrons makes
 * more than one successor (gamma (exp(alpha d) - 1) > 1): the counts then grow exponentially.
 */
#include "hem/solver.h"

#include <math.h>
#include <string.h>

/* Least-squares slope of ln(y) over samples [lo, hi) with y > 0; r2 when asked. */
static int fit(const double *t, const double *y, int lo, int hi, double *slope, double *r2) {
    double st = 0.0, sy = 0.0, stt = 0.0, sty = 0.0, syy = 0.0;
    int m = 0;
    for (int i = lo; i < hi; ++i) {
        if (!(y[i] > 0.0) || !isfinite(t[i]) || !isfinite(y[i])) {
            continue;
        }
        const double ly = log(y[i]);
        st += t[i];
        sy += ly;
        stt += t[i] * t[i];
        sty += t[i] * ly;
        syy += ly * ly;
        ++m;
    }
    if (m < 2) {
        return m;
    }
    const double vt = stt - st * st / m, vy = syy - sy * sy / m, c = sty - st * sy / m;
    *slope = vt > 0.0 ? c / vt : 0.0;
    if (r2) {
        *r2 = vt > 0.0 && vy > 0.0 ? c * c / (vt * vy) : 1.0;
    }
    return m;
}

int hem_breakdown_analyse(const double *t, const double *y, int n, HemBreakdown *out) {
    if (!out) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    if (!t || !y || n < 0) {
        return -1;
    }
    if (n < 2) {
        return 0;
    }
    const double tm = 0.5 * (t[0] + t[n - 1]);
    int lo = 0;
    while (lo < n && t[lo] < tm) {
        ++lo;
    }
    out->t0 = lo < n ? t[lo] : t[n - 1];
    out->t1 = t[n - 1];
    double rate = 0.0, r2 = 0.0, late = 0.0;
    out->samples = fit(t, y, lo, n, &rate, &r2);
    if (out->samples < 8 || !(out->t1 > out->t0)) {
        return 0; /* unknown */
    }
    const double th = 0.5 * (out->t0 + out->t1);
    int mid = lo;
    while (mid < n && t[mid] < th) {
        ++mid;
    }
    if (fit(t, y, mid, n, &late, NULL) < 2) {
        late = rate;
    }
    out->growth_rate = rate;
    out->r2 = r2;
    out->late_rate = late;
    const double ln2 = log(2.0), span = out->t1 - out->t0;
    if (rate * span >= ln2 && r2 >= 0.8 && late > 0.0) {
        out->verdict = HEM_BREAKDOWN_GROWING;
        out->doubling_time = ln2 / rate;
    } else if (rate * span <= -ln2) {
        out->verdict = HEM_BREAKDOWN_DECAYING;
    } else {
        out->verdict = HEM_BREAKDOWN_STEADY;
    }
    return 0;
}
