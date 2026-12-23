/*
 * Planar curves (curve2d.h). Closed forms for lines, arcs and ellipses where they exist; the
 * rest goes through the exact rational form (nurbs.c):
 *
 *   - intersections: segment against segment with the exact predicates; line or arc against
 *     arc in closed form; anything else by subdividing Bezier pieces of the rational forms
 *     (their control hulls bound them) and refining each candidate with damped Newton steps on
 *     the curves themselves;
 *   - offsets of ellipses and NURBS: offset points interpolated by a cubic B-spline (global
 *     interpolation, chord-length parameters, averaged knots; The NURBS Book 9.2.1), refined
 *     until the offset distance holds within the tolerance at every midpoint;
 *   - tessellation: adaptive subdivision until the chord and turning-angle limits hold.
 */
#include "cad/curve2d.h"

#include "cad/predicates.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI     3.14159265358979323846
#define TWO_PI (2.0 * PI)

static int cerr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static double dot2(const double *a, const double *b) {
    return a[0] * b[0] + a[1] * b[1];
}

static double cross2(const double *a, const double *b) {
    return a[0] * b[1] - a[1] * b[0];
}

static double dist2(const double *a, const double *b) {
    return hypot(a[0] - b[0], a[1] - b[1]);
}

/* ------------------------------------------------------------------ construction */

HemCurve2 hem_curve2_line(const double p0[2], const double p1[2]) {
    HemCurve2 c;
    memset(&c, 0, sizeof c);
    c.kind = HEM_CURVE_LINE;
    memcpy(c.p0, p0, sizeof c.p0);
    memcpy(c.p1, p1, sizeof c.p1);
    return c;
}

HemCurve2 hem_curve2_arc(const double ctr[2], double r, double a0, double a1) {
    HemCurve2 c;
    memset(&c, 0, sizeof c);
    c.kind = HEM_CURVE_ARC;
    memcpy(c.c, ctr, sizeof c.c);
    c.r = r;
    c.a0 = a0;
    c.a1 = a1;
    return c;
}

HemCurve2 hem_curve2_circle(const double ctr[2], double r) {
    return hem_curve2_arc(ctr, r, 0.0, TWO_PI);
}

HemCurve2 hem_curve2_ellipse(const double ctr[2], double r, double r2, double rot, double a0,
                             double a1) {
    HemCurve2 c;
    memset(&c, 0, sizeof c);
    c.kind = HEM_CURVE_ELLIPSE;
    memcpy(c.c, ctr, sizeof c.c);
    c.r = r;
    c.r2 = r2;
    c.rot = rot;
    c.a0 = a0;
    c.a1 = a1;
    return c;
}

HemCurve2 hem_curve2_nurbs(HemNurbs n) {
    HemCurve2 c;
    memset(&c, 0, sizeof c);
    c.kind = HEM_CURVE_NURBS;
    c.nurbs = n;
    return c;
}

void hem_curve2_free(HemCurve2 *c) {
    if (c->kind == HEM_CURVE_NURBS) {
        hem_nurbs_free(&c->nurbs);
    }
    memset(c, 0, sizeof *c);
}

int hem_curve2_copy(HemCurve2 *dst, const HemCurve2 *src) {
    *dst = *src;
    if (src->kind == HEM_CURVE_NURBS) {
        memset(&dst->nurbs, 0, sizeof dst->nurbs);
        return hem_nurbs_copy(&dst->nurbs, &src->nurbs);
    }
    return 0;
}

static int finite2(const double *v) {
    return isfinite(v[0]) && isfinite(v[1]);
}

int hem_curve2_check(const HemCurve2 *c, char *err, size_t n) {
    switch (c->kind) {
    case HEM_CURVE_LINE:
        if (!finite2(c->p0) || !finite2(c->p1)) {
            return cerr(err, n, "a line's end points must be finite");
        }
        if (c->p0[0] == c->p1[0] && c->p0[1] == c->p1[1]) {
            return cerr(err, n, "a line needs two different end points");
        }
        return 0;
    case HEM_CURVE_ARC:
    case HEM_CURVE_ELLIPSE:
        if (!finite2(c->c) || !isfinite(c->a0) || !isfinite(c->a1) || !isfinite(c->rot)) {
            return cerr(err, n, "centre, angles and rotation must be finite");
        }
        if (!(c->r > 0.0) || !isfinite(c->r) ||
            (c->kind == HEM_CURVE_ELLIPSE && (!(c->r2 > 0.0) || !isfinite(c->r2)))) {
            return cerr(err, n, "radii must be positive");
        }
        if (!(c->a1 > c->a0) || c->a1 - c->a0 > TWO_PI * (1.0 + 1e-15)) {
            return cerr(err, n, "the end angle must be after the start, by at most 2 pi");
        }
        return 0;
    case HEM_CURVE_NURBS:
        if (c->nurbs.dim != 2) {
            return cerr(err, n, "a sketch spline is 2D");
        }
        return hem_nurbs_check(&c->nurbs, err, n);
    }
    return cerr(err, n, "unknown curve kind");
}

void hem_curve2_domain(const HemCurve2 *c, double *t0, double *t1) {
    switch (c->kind) {
    case HEM_CURVE_LINE:
        *t0 = 0.0;
        *t1 = 1.0;
        return;
    case HEM_CURVE_ARC:
    case HEM_CURVE_ELLIPSE:
        *t0 = c->a0;
        *t1 = c->a1;
        return;
    case HEM_CURVE_NURBS:
        hem_nurbs_domain(&c->nurbs, t0, t1);
        return;
    }
    *t0 = *t1 = 0.0;
}

static int full_turn(const HemCurve2 *c) {
    return (c->kind == HEM_CURVE_ARC || c->kind == HEM_CURVE_ELLIPSE) &&
           c->a1 - c->a0 >= TWO_PI * (1.0 - 1e-15);
}

int hem_curve2_closed(const HemCurve2 *c) {
    if (full_turn(c)) {
        return 1;
    }
    if (c->kind == HEM_CURVE_NURBS) {
        const int n = c->nurbs.n;
        return c->nurbs.ctrl[0] == c->nurbs.ctrl[2 * (n - 1)] &&
               c->nurbs.ctrl[1] == c->nurbs.ctrl[2 * (n - 1) + 1];
    }
    return 0;
}

/* ------------------------------------------------------------------ evaluation */

void hem_curve2_eval(const HemCurve2 *c, double t, int nd, double *out) {
    if (nd > 2) {
        nd = 2;
    }
    switch (c->kind) {
    case HEM_CURVE_LINE: {
        const double d[2] = {c->p1[0] - c->p0[0], c->p1[1] - c->p0[1]};
        out[0] = c->p0[0] + t * d[0];
        out[1] = c->p0[1] + t * d[1];
        if (nd >= 1) {
            out[2] = d[0];
            out[3] = d[1];
        }
        if (nd >= 2) {
            out[4] = out[5] = 0.0;
        }
        return;
    }
    case HEM_CURVE_ARC:
    case HEM_CURVE_ELLIPSE: {
        const double rx = c->r, ry = c->kind == HEM_CURVE_ARC ? c->r : c->r2;
        const double cr = c->kind == HEM_CURVE_ARC ? 1.0 : cos(c->rot);
        const double sr = c->kind == HEM_CURVE_ARC ? 0.0 : sin(c->rot);
        const double ct = cos(t), st = sin(t);
        const double loc[3][2] = {{rx * ct, ry * st}, {-rx * st, ry * ct}, {-rx * ct, -ry * st}};
        for (int k = 0; k <= nd; ++k) {
            const double x = cr * loc[k][0] - sr * loc[k][1];
            const double y = sr * loc[k][0] + cr * loc[k][1];
            out[2 * k] = (k == 0 ? c->c[0] : 0.0) + x;
            out[2 * k + 1] = (k == 0 ? c->c[1] : 0.0) + y;
        }
        return;
    }
    case HEM_CURVE_NURBS:
        hem_nurbs_eval(&c->nurbs, t, nd, out);
        return;
    }
}

void hem_curve2_point(const HemCurve2 *c, double t, double p[2]) {
    hem_curve2_eval(c, t, 0, p);
}

double hem_curve2_curvature(const HemCurve2 *c, double t) {
    double e[6] = {0};
    hem_curve2_eval(c, t, 2, e);
    const double s = hypot(e[2], e[3]);
    return s > 0.0 ? cross2(&e[2], &e[4]) / (s * s * s) : 0.0;
}

void hem_curve2_tangent(const HemCurve2 *c, double t, double tan[2]) {
    double e[4] = {0};
    hem_curve2_eval(c, t, 1, e);
    double s = hypot(e[2], e[3]);
    if (s == 0.0) { /* a stationary point of a spline: look a little further */
        double t0, t1;
        hem_curve2_domain(c, &t0, &t1);
        const double h = 1e-7 * (t1 - t0);
        double a[2], b[2];
        hem_curve2_point(c, fmax(t0, t - h), a);
        hem_curve2_point(c, fmin(t1, t + h), b);
        e[2] = b[0] - a[0];
        e[3] = b[1] - a[1];
        s = hypot(e[2], e[3]);
    }
    tan[0] = s > 0.0 ? e[2] / s : 1.0;
    tan[1] = s > 0.0 ? e[3] / s : 0.0;
}

/* ------------------------------------------------------------------ length */

static double speed(const HemCurve2 *c, double t) {
    double e[4] = {0};
    hem_curve2_eval(c, t, 1, e);
    return hypot(e[2], e[3]);
}

/* 7-point Gauss-Legendre on [a, b] */
static double gl7(const HemCurve2 *c, double a, double b) {
    static const double x[7] = {0.0,
                                0.4058451513773971669066064,
                                -0.4058451513773971669066064,
                                0.7415311855993944398638648,
                                -0.7415311855993944398638648,
                                0.9491079123427585245261897,
                                -0.9491079123427585245261897};
    static const double w[7] = {0.4179591836734693877551020, 0.3818300505051189449503698,
                                0.3818300505051189449503698, 0.2797053914892766679014678,
                                0.2797053914892766679014678, 0.1294849661688696932706114,
                                0.1294849661688696932706114};
    const double h = 0.5 * (b - a), m = 0.5 * (a + b);
    double s = 0.0;
    for (int i = 0; i < 7; ++i) {
        s += w[i] * speed(c, m + h * x[i]);
    }
    return s * h;
}

static double adapt_len(const HemCurve2 *c, double a, double b, double whole, double rel,
                        int depth) {
    const double m = 0.5 * (a + b);
    const double l = gl7(c, a, m), r = gl7(c, m, b);
    if (depth >= 40 || fabs(l + r - whole) <= rel * fabs(l + r)) {
        return l + r;
    }
    return adapt_len(c, a, m, l, rel, depth + 1) + adapt_len(c, m, b, r, rel, depth + 1);
}

double hem_curve2_length_range(const HemCurve2 *c, double t0, double t1, double rel) {
    if (t1 < t0) {
        const double t = t0;
        t0 = t1;
        t1 = t;
    }
    if (c->kind == HEM_CURVE_LINE) {
        return dist2(c->p0, c->p1) * (t1 - t0);
    }
    if (c->kind == HEM_CURVE_ARC) {
        return c->r * (t1 - t0);
    }
    if (!(rel > 0.0)) {
        rel = 1e-12;
    }
    /* integrate span by span (a NURBS is only piecewise smooth); ellipses in quarters */
    double total = 0.0;
    double a = t0;
    while (a < t1) {
        double b = t1;
        if (c->kind == HEM_CURVE_NURBS) {
            const int span = hem_nurbs_span(&c->nurbs, a);
            const double ub = c->nurbs.knots[span + 1];
            b = fmin(t1, ub > a ? ub : t1);
        } else {
            b = fmin(t1, a + fmax(PI / 2.0, (t1 - t0) / 4096.0)); /* at most 4096 pieces */
        }
        if (!(b > a)) {
            b = t1; /* a parameter so large that a + pi / 2 == a: one piece, no endless loop */
        }
        total += adapt_len(c, a, b, gl7(c, a, b), rel, 0);
        a = b;
    }
    return total;
}

double hem_curve2_length(const HemCurve2 *c) {
    double t0, t1;
    hem_curve2_domain(c, &t0, &t1);
    return hem_curve2_length_range(c, t0, t1, 1e-13);
}

/* ------------------------------------------------------------------ angles, boxes */

/* Is angle t inside [a0, a1] (counter-clockwise, modulo 2 pi), with slack eps (rad)? The angle
 * moved into [a0, a0 + 2 pi) goes to *out. */
static int in_sweep(double t, double a0, double a1, double eps, double *out) {
    double u = fmod(t - a0, TWO_PI);
    if (u < 0.0) {
        u += TWO_PI;
    }
    if (u > TWO_PI - eps) { /* just before a0: count it as a0 */
        u -= TWO_PI;
    }
    if (out) {
        *out = a0 + u;
    }
    return u >= -eps && a0 + u <= a1 + eps;
}

static void box_add(double lo[2], double hi[2], const double p[2]) {
    lo[0] = fmin(lo[0], p[0]);
    lo[1] = fmin(lo[1], p[1]);
    hi[0] = fmax(hi[0], p[0]);
    hi[1] = fmax(hi[1], p[1]);
}

void hem_curve2_box(const HemCurve2 *c, double lo[2], double hi[2]) {
    lo[0] = lo[1] = INFINITY;
    hi[0] = hi[1] = -INFINITY;
    if (c->kind == HEM_CURVE_NURBS) {
        hem_nurbs_hull_box(&c->nurbs, lo, hi);
        return;
    }
    double t0, t1, p[2];
    hem_curve2_domain(c, &t0, &t1);
    hem_curve2_point(c, t0, p);
    box_add(lo, hi, p);
    hem_curve2_point(c, t1, p);
    box_add(lo, hi, p);
    if (c->kind == HEM_CURVE_LINE) {
        return;
    }
    double ext[2];
    if (c->kind == HEM_CURVE_ARC) {
        ext[0] = 0.0;
        ext[1] = PI / 2.0;
    } else {
        ext[0] = atan2(-c->r2 * sin(c->rot), c->r * cos(c->rot));
        ext[1] = atan2(c->r2 * cos(c->rot), c->r * sin(c->rot));
    }
    for (int k = 0; k < 2; ++k) {
        for (int j = 0; j < 2; ++j) {
            double t;
            if (in_sweep(ext[k] + PI * j, t0, t1, 0.0, &t)) {
                hem_curve2_point(c, t, p);
                box_add(lo, hi, p);
            }
        }
    }
}

/* ------------------------------------------------------------------ closest point */

static double clampd(double v, double a, double b) {
    return v < a ? a : (v > b ? b : v);
}

/* Newton on f(t) = C'(t) . (C(t) - q) from t, kept in [t0, t1]. */
static double newton_closest(const HemCurve2 *c, const double q[2], double t, double t0,
                             double t1) {
    for (int it = 0; it < 40; ++it) {
        double e[6] = {0};
        hem_curve2_eval(c, t, 2, e);
        const double d[2] = {e[0] - q[0], e[1] - q[1]};
        const double f = dot2(&e[2], d);
        const double fp = dot2(&e[4], d) + dot2(&e[2], &e[2]);
        if (!(fp > 0.0)) {
            break;
        }
        const double tn = clampd(t - f / fp, t0, t1);
        if (fabs(tn - t) <= 1e-15 * (fabs(t) + (t1 - t0))) {
            t = tn;
            break;
        }
        t = tn;
    }
    return t;
}

double hem_curve2_closest(const HemCurve2 *c, const double q[2], double *tout) {
    double t0, t1, p[2];
    hem_curve2_domain(c, &t0, &t1);
    double best_t = t0, best = INFINITY;
#define TRY(tt)                                                                                    \
    do {                                                                                           \
        const double _t = (tt);                                                                    \
        hem_curve2_point(c, _t, p);                                                                \
        const double _d = dist2(p, q);                                                             \
        if (_d < best) {                                                                           \
            best = _d;                                                                             \
            best_t = _t;                                                                           \
        }                                                                                          \
    } while (0)
    TRY(t0);
    TRY(t1);
    if (c->kind == HEM_CURVE_LINE) {
        const double d[2] = {c->p1[0] - c->p0[0], c->p1[1] - c->p0[1]};
        const double w[2] = {q[0] - c->p0[0], q[1] - c->p0[1]};
        TRY(clampd(dot2(w, d) / dot2(d, d), 0.0, 1.0));
    } else if (c->kind == HEM_CURVE_ARC) {
        double t;
        if (in_sweep(atan2(q[1] - c->c[1], q[0] - c->c[0]), t0, t1, 0.0, &t)) {
            TRY(t);
        }
    } else {
        /* samples, then Newton from the three best */
        const int ns = c->kind == HEM_CURVE_NURBS ? 16 * (c->nurbs.n + 1) : 64;
        double cand[3] = {t0, t0, t0}, cd[3] = {INFINITY, INFINITY, INFINITY};
        for (int i = 0; i <= ns; ++i) {
            const double t = t0 + (t1 - t0) * (double)i / (double)ns;
            hem_curve2_point(c, t, p);
            const double d = dist2(p, q);
            for (int k = 0; k < 3; ++k) {
                if (d < cd[k]) {
                    for (int j = 2; j > k; --j) {
                        cd[j] = cd[j - 1];
                        cand[j] = cand[j - 1];
                    }
                    cd[k] = d;
                    cand[k] = t;
                    break;
                }
            }
        }
        for (int k = 0; k < 3; ++k) {
            if (isfinite(cd[k])) {
                TRY(newton_closest(c, q, cand[k], t0, t1));
            }
        }
    }
#undef TRY
    if (tout) {
        *tout = best_t;
    }
    return best;
}

/* ------------------------------------------------------------------ rational form */

int hem_curve2_to_nurbs(const HemCurve2 *c, HemNurbs *out) {
    switch (c->kind) {
    case HEM_CURVE_LINE:
        if (hem_nurbs_alloc(out, 2, 1, 2) != 0) {
            return -1;
        }
        memcpy(out->ctrl, c->p0, 2 * sizeof(double));
        memcpy(out->ctrl + 2, c->p1, 2 * sizeof(double));
        out->knots[0] = out->knots[1] = 0.0;
        out->knots[2] = out->knots[3] = 1.0;
        return 0;
    case HEM_CURVE_ARC:
        return hem_nurbs_arc(out, 2, c->c, NULL, NULL, c->r, c->a0, c->a1);
    case HEM_CURVE_ELLIPSE: {
        const double o[2] = {0.0, 0.0};
        if (hem_nurbs_arc(out, 2, o, NULL, NULL, 1.0, c->a0, c->a1) != 0) {
            return -1;
        }
        const double cr = cos(c->rot), sr = sin(c->rot);
        for (int i = 0; i < out->n; ++i) {
            const double x = c->r * out->ctrl[2 * i], y = c->r2 * out->ctrl[2 * i + 1];
            out->ctrl[2 * i] = c->c[0] + cr * x - sr * y;
            out->ctrl[2 * i + 1] = c->c[1] + sr * x + cr * y;
        }
        return 0;
    }
    case HEM_CURVE_NURBS:
        return hem_nurbs_copy(out, &c->nurbs);
    }
    return -1;
}

/* ------------------------------------------------------------------ split, trim, reverse */

int hem_curve2_trim(const HemCurve2 *c, double a, double b, HemCurve2 *out) {
    memset(out, 0, sizeof *out);
    double t0, t1;
    hem_curve2_domain(c, &t0, &t1);
    if (!(b > a) || a < t0 || (!full_turn(c) && b > t1) || (full_turn(c) && b - a > TWO_PI)) {
        return -1;
    }
    switch (c->kind) {
    case HEM_CURVE_LINE: {
        double p[2], q[2];
        hem_curve2_point(c, a, p);
        hem_curve2_point(c, b, q);
        if (a == 0.0) {
            memcpy(p, c->p0, sizeof p);
        }
        if (b == 1.0) {
            memcpy(q, c->p1, sizeof q);
        }
        *out = hem_curve2_line(p, q);
        return 0;
    }
    case HEM_CURVE_ARC:
    case HEM_CURVE_ELLIPSE:
        *out = *c;
        out->a0 = a;
        out->a1 = b;
        return 0;
    case HEM_CURVE_NURBS: {
        HemNurbs cur, l, r;
        if (hem_nurbs_copy(&cur, &c->nurbs) != 0) {
            return -1;
        }
        if (a > t0) {
            if (hem_nurbs_split(&cur, a, &l, &r) != 0) {
                hem_nurbs_free(&cur);
                return -1;
            }
            hem_nurbs_free(&l);
            hem_nurbs_free(&cur);
            cur = r;
        }
        if (b < t1) {
            if (hem_nurbs_split(&cur, b, &l, &r) != 0) {
                hem_nurbs_free(&cur);
                return -1;
            }
            hem_nurbs_free(&r);
            hem_nurbs_free(&cur);
            cur = l;
        }
        *out = hem_curve2_nurbs(cur);
        return 0;
    }
    }
    return -1;
}

int hem_curve2_split(const HemCurve2 *c, double t, HemCurve2 *left, HemCurve2 *right) {
    memset(left, 0, sizeof *left);
    memset(right, 0, sizeof *right);
    double t0, t1;
    hem_curve2_domain(c, &t0, &t1);
    if (full_turn(c) || !(t > t0 && t < t1)) {
        return -1;
    }
    if (hem_curve2_trim(c, t0, t, left) != 0) {
        return -1;
    }
    if (hem_curve2_trim(c, t, t1, right) != 0) {
        hem_curve2_free(left);
        return -1;
    }
    return 0;
}

int hem_curve2_reverse(HemCurve2 *c) {
    if (c->kind == HEM_CURVE_LINE) {
        double t[2];
        memcpy(t, c->p0, sizeof t);
        memcpy(c->p0, c->p1, sizeof t);
        memcpy(c->p1, t, sizeof t);
        return 1;
    }
    if (c->kind == HEM_CURVE_NURBS) {
        hem_nurbs_reverse(&c->nurbs);
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ intersections */

typedef struct Hits {
    double *ta, *tb;
    int n, max;
    double tol;
    const HemCurve2 *a, *b;
} Hits;

/* Add a hit unless it is the same contact as a known one: the same point, or (near a
 * tangency, where the curves stay within tol of each other over a stretch) two points between
 * which the curves do not separate by more than tol. Merged hits keep the middle. */
static void hit_add(Hits *h, double ta, double tb) {
    double p[2], q[2];
    hem_curve2_point(h->a, ta, p);
    for (int i = 0; i < h->n && i < h->max; ++i) {
        hem_curve2_point(h->a, h->ta[i], q);
        int same = dist2(p, q) <= h->tol;
        if (!same && dist2(p, q) <= 1e4 * h->tol + 1e-3 * sqrt(h->tol)) {
            same = 1;
            for (int k = 1; k <= 3 && same; ++k) {
                double m[2], tt;
                hem_curve2_point(h->a, h->ta[i] + (ta - h->ta[i]) * 0.25 * (double)k, m);
                same = hem_curve2_closest(h->b, m, &tt) <= h->tol;
            }
        }
        if (same) {
            if (dist2(p, q) > h->tol) {
                h->ta[i] = 0.5 * (h->ta[i] + ta);
                h->tb[i] = 0.5 * (h->tb[i] + tb);
            }
            return;
        }
    }
    if (h->n < h->max) {
        h->ta[h->n] = ta;
        h->tb[h->n] = tb;
    }
    ++h->n;
}

static int seg_seg(Hits *h) {
    const double *p0 = h->a->p0, *p1 = h->a->p1, *q0 = h->b->p0, *q1 = h->b->p1;
    const int o1 = hem_orient2d(p0, p1, q0), o2 = hem_orient2d(p0, p1, q1);
    const int o3 = hem_orient2d(q0, q1, p0), o4 = hem_orient2d(q0, q1, p1);
    if (o1 * o2 > 0 || o3 * o4 > 0) {
        return 0;
    }
    const double d[2] = {p1[0] - p0[0], p1[1] - p0[1]};
    const double e[2] = {q1[0] - q0[0], q1[1] - q0[1]};
    if (o1 == 0 && o2 == 0) {
        /* collinear: the overlap of the two segments along d */
        const double dd = dot2(d, d);
        double s0 = (dot2((double[2]){q0[0] - p0[0], q0[1] - p0[1]}, d)) / dd;
        double s1 = (dot2((double[2]){q1[0] - p0[0], q1[1] - p0[1]}, d)) / dd;
        if (s0 > s1) {
            const double t = s0;
            s0 = s1;
            s1 = t;
        }
        const double lo = fmax(0.0, s0), hi = fmin(1.0, s1);
        if (lo > hi) {
            return 0;
        }
        const double ee = dot2(e, e);
        double plo[2], phi[2];
        hem_curve2_point(h->a, lo, plo);
        hem_curve2_point(h->a, hi, phi);
        const double tlo = dot2((double[2]){plo[0] - q0[0], plo[1] - q0[1]}, e) / ee;
        const double thi = dot2((double[2]){phi[0] - q0[0], phi[1] - q0[1]}, e) / ee;
        if (hi - lo <= h->tol / sqrt(dd)) { /* touching end to end */
            hit_add(h, lo, clampd(tlo, 0.0, 1.0));
            return h->n;
        }
        if (h->max >= 2) {
            h->ta[0] = lo;
            h->tb[0] = clampd(tlo, 0.0, 1.0);
            h->ta[1] = hi;
            h->tb[1] = clampd(thi, 0.0, 1.0);
        }
        h->n = 2;
        return -1;
    }
    /* a single point; an end that lies on the other segment is taken exactly */
    double sa, sb;
    if (o3 == 0) {
        sa = 0.0;
    } else if (o4 == 0) {
        sa = 1.0;
    } else {
        const double w[2] = {q0[0] - p0[0], q0[1] - p0[1]};
        sa = clampd(cross2(w, e) / cross2(d, e), 0.0, 1.0);
    }
    if (o1 == 0) {
        sb = 0.0;
    } else if (o2 == 0) {
        sb = 1.0;
    } else {
        const double w[2] = {p0[0] - q0[0], p0[1] - q0[1]};
        sb = clampd(cross2(w, d) / cross2(e, d), 0.0, 1.0);
    }
    hit_add(h, sa, sb);
    return h->n;
}

/* The parameter of point p on an arc or line (p is known to be on it within tol). */
static int param_on(const HemCurve2 *c, const double p[2], double tol, double *t) {
    double t0, t1;
    hem_curve2_domain(c, &t0, &t1);
    if (c->kind == HEM_CURVE_LINE) {
        const double d[2] = {c->p1[0] - c->p0[0], c->p1[1] - c->p0[1]};
        const double s = dot2((double[2]){p[0] - c->p0[0], p[1] - c->p0[1]}, d) / dot2(d, d);
        const double slack = tol / sqrt(dot2(d, d));
        *t = clampd(s, 0.0, 1.0);
        return s >= -slack && s <= 1.0 + slack;
    }
    if (c->kind == HEM_CURVE_ARC) {
        const double a = atan2(p[1] - c->c[1], p[0] - c->c[0]);
        if (!in_sweep(a, t0, t1, tol / c->r, t)) {
            return 0;
        }
        *t = clampd(*t, t0, t1);
        return 1;
    }
    const double d = hem_curve2_closest(c, p, t);
    return d <= tol;
}

/* Line or arc a against arc b, in closed form. */
static int conic_arc(Hits *h, const HemCurve2 *a, const HemCurve2 *b, int swap) {
    double pts[2][2];
    int np = 0;
    if (a->kind == HEM_CURVE_LINE) {
        const double d[2] = {a->p1[0] - a->p0[0], a->p1[1] - a->p0[1]};
        const double len = sqrt(dot2(d, d));
        const double u[2] = {d[0] / len, d[1] / len};
        const double w[2] = {b->c[0] - a->p0[0], b->c[1] - a->p0[1]};
        const double along = dot2(w, u), hdist = cross2(u, w);
        const double foot[2] = {a->p0[0] + along * u[0], a->p0[1] + along * u[1]};
        const double ah = fabs(hdist);
        if (ah > b->r + h->tol) {
            return 0;
        }
        if (fabs(ah - b->r) <= h->tol) {
            memcpy(pts[np++], foot, sizeof foot);
        } else {
            const double k = sqrt(b->r * b->r - hdist * hdist);
            pts[np][0] = foot[0] - k * u[0];
            pts[np++][1] = foot[1] - k * u[1];
            pts[np][0] = foot[0] + k * u[0];
            pts[np++][1] = foot[1] + k * u[1];
        }
    } else {
        const double dx = b->c[0] - a->c[0], dy = b->c[1] - a->c[1];
        const double D = hypot(dx, dy);
        if (D <= h->tol && fabs(a->r - b->r) <= h->tol) {
            return -2; /* the same circle */
        }
        if (D > a->r + b->r + h->tol || D < fabs(a->r - b->r) - h->tol || D == 0.0) {
            return 0;
        }
        const double ux = dx / D, uy = dy / D;
        if (fabs(D - (a->r + b->r)) <= h->tol || fabs(D - fabs(a->r - b->r)) <= h->tol) {
            /* tangent: the contact lies on the line of centres, outside both circles
             * (external) or on the side of the larger one (internal) */
            const int external = fabs(D - (a->r + b->r)) <= h->tol;
            const double s = (external || a->r >= b->r) ? a->r : -a->r;
            pts[np][0] = a->c[0] + s * ux;
            pts[np++][1] = a->c[1] + s * uy;
        } else {
            const double x = (a->r * a->r - b->r * b->r + D * D) / (2.0 * D);
            const double y = sqrt(fmax(0.0, a->r * a->r - x * x));
            pts[np][0] = a->c[0] + x * ux - y * uy;
            pts[np++][1] = a->c[1] + x * uy + y * ux;
            pts[np][0] = a->c[0] + x * ux + y * uy;
            pts[np++][1] = a->c[1] + x * uy - y * ux;
        }
    }
    for (int i = 0; i < np; ++i) {
        double ta, tb;
        if (param_on(a, pts[i], h->tol, &ta) && param_on(b, pts[i], h->tol, &tb)) {
            if (swap) {
                hit_add(h, tb, ta);
            } else {
                hit_add(h, ta, tb);
            }
        }
    }
    return h->n;
}

/* Bezier pieces of a rational curve: homogeneous control points (x w, y w, w). */
typedef struct Bez {
    int p;
    double P[HEM_NURBS_MAX_DEGREE + 1][3];
    double u0, u1;
} Bez;

static int bezier_pieces(const HemNurbs *src, Bez **out) {
    HemNurbs b;
    if (hem_nurbs_copy(&b, src) != 0) {
        return -1;
    }
    const int p = b.degree;
    for (int i = p + 1; i < b.n;) {
        int s = 1;
        while (i + s < b.n && b.knots[i + s] == b.knots[i]) {
            ++s;
        }
        const double u = b.knots[i];
        if (s < p) {
            if (hem_nurbs_insert_knot(&b, u, p - s) != 0) {
                hem_nurbs_free(&b);
                return -1;
            }
        }
        i += p; /* now of multiplicity p */
        while (i < b.n && b.knots[i] == u) {
            ++i;
        }
    }
    const int segs = (b.n - 1) / p;
    Bez *bz = (Bez *)calloc((size_t)segs, sizeof(Bez));
    if (!bz) {
        hem_nurbs_free(&b);
        return -1;
    }
    for (int s = 0; s < segs; ++s) {
        bz[s].p = p;
        for (int j = 0; j <= p; ++j) {
            const int k = s * p + j;
            bz[s].P[j][0] = b.ctrl[2 * k] * b.w[k];
            bz[s].P[j][1] = b.ctrl[2 * k + 1] * b.w[k];
            bz[s].P[j][2] = b.w[k];
        }
        bz[s].u0 = b.knots[p + s * p];
        bz[s].u1 = b.knots[p + (s + 1) * p];
    }
    hem_nurbs_free(&b);
    *out = bz;
    return segs;
}

static void bez_box(const Bez *b, double lo[2], double hi[2]) {
    lo[0] = lo[1] = INFINITY;
    hi[0] = hi[1] = -INFINITY;
    for (int j = 0; j <= b->p; ++j) {
        const double q[2] = {b->P[j][0] / b->P[j][2], b->P[j][1] / b->P[j][2]};
        box_add(lo, hi, q);
    }
}

static void bez_halves(const Bez *b, Bez *l, Bez *r) {
    double T[HEM_NURBS_MAX_DEGREE + 1][3];
    memcpy(T, b->P, sizeof T);
    *l = *b;
    *r = *b;
    const int p = b->p;
    for (int k = 0; k <= p; ++k) {
        memcpy(l->P[k], T[0], sizeof T[0]);
        memcpy(r->P[p - k], T[p - k], sizeof T[0]);
        for (int j = 0; j < p - k; ++j) {
            for (int d = 0; d < 3; ++d) {
                T[j][d] = 0.5 * (T[j][d] + T[j + 1][d]);
            }
        }
    }
    const double m = 0.5 * (b->u0 + b->u1);
    l->u1 = m;
    r->u0 = m;
}

/* Damped Newton (Levenberg-Marquardt) on A(ta) = B(tb); 1 when it meets within tol. */
static int refine(const HemCurve2 *A, const HemCurve2 *B, double *ta, double *tb, double tol) {
    double a0, a1, b0, b1;
    hem_curve2_domain(A, &a0, &a1);
    hem_curve2_domain(B, &b0, &b1);
    double lambda = 1e-12;
    double ea[4], eb[4];
    hem_curve2_eval(A, *ta, 1, ea);
    hem_curve2_eval(B, *tb, 1, eb);
    double F[2] = {ea[0] - eb[0], ea[1] - eb[1]};
    double f2 = dot2(F, F);
    for (int it = 0; it < 60 && f2 > 0.0; ++it) {
        /* J = [A', -B'] */
        const double j00 = ea[2], j01 = -eb[2], j10 = ea[3], j11 = -eb[3];
        const double g0 = j00 * F[0] + j10 * F[1], g1 = j01 * F[0] + j11 * F[1];
        const double h00 = j00 * j00 + j10 * j10, h11 = j01 * j01 + j11 * j11;
        const double h01 = j00 * j01 + j10 * j11;
        int accepted = 0;
        for (int tries = 0; tries < 20 && !accepted; ++tries) {
            const double d00 = h00 * (1.0 + lambda) + 1e-300, d11 = h11 * (1.0 + lambda) + 1e-300;
            const double det = d00 * d11 - h01 * h01;
            if (det == 0.0) {
                break;
            }
            const double s0 = -(d11 * g0 - h01 * g1) / det, s1 = -(d00 * g1 - h01 * g0) / det;
            const double na = clampd(*ta + s0, a0, a1), nb = clampd(*tb + s1, b0, b1);
            double fa[4], fb[4];
            hem_curve2_eval(A, na, 1, fa);
            hem_curve2_eval(B, nb, 1, fb);
            const double nF[2] = {fa[0] - fb[0], fa[1] - fb[1]};
            const double nf2 = dot2(nF, nF);
            if (nf2 < f2) {
                *ta = na;
                *tb = nb;
                memcpy(ea, fa, sizeof ea);
                memcpy(eb, fb, sizeof eb);
                memcpy(F, nF, sizeof F);
                const double gain = f2 - nf2;
                f2 = nf2;
                lambda = fmax(lambda * 0.1, 1e-15);
                accepted = 1;
                if (gain <= 1e-30 * (1.0 + f2)) {
                    it = 1000;
                }
            } else {
                lambda *= 10.0;
            }
        }
        if (!accepted) {
            break;
        }
    }
    return sqrt(f2) <= tol;
}

typedef struct Gen {
    Hits *h;
    const HemCurve2 *na, *nb; /* the rational forms */
    double leaf;              /* box size at which to try Newton */
    int calls;
} Gen;

static int boxes_meet(const double *la, const double *ha, const double *lb, const double *hb,
                      double tol) {
    return la[0] <= hb[0] + tol && lb[0] <= ha[0] + tol && la[1] <= hb[1] + tol &&
           lb[1] <= ha[1] + tol;
}

static void gen_rec(Gen *g, const Bez *x, const Bez *y, int depth) {
    if (++g->calls > 200000 || g->h->n > g->h->max + 64) {
        return;
    }
    double lx[2], hx[2], ly[2], hy[2];
    bez_box(x, lx, hx);
    bez_box(y, ly, hy);
    if (!boxes_meet(lx, hx, ly, hy, g->h->tol)) {
        return;
    }
    const double sx = fmax(hx[0] - lx[0], hx[1] - lx[1]);
    const double sy = fmax(hy[0] - ly[0], hy[1] - ly[1]);
    if ((sx <= g->leaf && sy <= g->leaf) || depth > 60) {
        double ua = 0.5 * (x->u0 + x->u1), ub = 0.5 * (y->u0 + y->u1);
        if (refine(g->na, g->nb, &ua, &ub, g->h->tol)) {
            /* back to the parameters of the original curves */
            double p[2], ta, tb;
            hem_curve2_point(g->na, ua, p);
            if (param_on(g->h->a, p, g->h->tol, &ta) && param_on(g->h->b, p, g->h->tol, &tb)) {
                (void)refine(g->h->a, g->h->b, &ta, &tb, g->h->tol);
                hit_add(g->h, ta, tb);
            }
            return;
        }
        if (sx <= g->h->tol && sy <= g->h->tol) {
            return;
        }
    }
    Bez l, r;
    if (sx >= sy) {
        bez_halves(x, &l, &r);
        gen_rec(g, &l, y, depth + 1);
        gen_rec(g, &r, y, depth + 1);
    } else {
        bez_halves(y, &l, &r);
        gen_rec(g, x, &l, depth + 1);
        gen_rec(g, x, &r, depth + 1);
    }
}

static int generic(Hits *h) {
    HemNurbs A, B;
    if (hem_curve2_to_nurbs(h->a, &A) != 0) {
        return -1;
    }
    if (hem_curve2_to_nurbs(h->b, &B) != 0) {
        hem_nurbs_free(&A);
        return -1;
    }
    Bez *ba = NULL, *bb = NULL;
    const int na = bezier_pieces(&A, &ba), nb = bezier_pieces(&B, &bb);
    HemCurve2 ca = hem_curve2_nurbs(A), cb = hem_curve2_nurbs(B);
    int rc = 0;
    if (na < 0 || nb < 0) {
        rc = -1;
    } else {
        double la[2], ha[2], lb[2], hb[2];
        hem_curve2_box(&ca, la, ha);
        hem_curve2_box(&cb, lb, hb);
        const double size =
            fmax(fmax(ha[0] - la[0], ha[1] - la[1]), fmax(hb[0] - lb[0], hb[1] - lb[1]));
        Gen g = {h, &ca, &cb, fmax(1e-3 * size, 100.0 * h->tol), 0};
        for (int i = 0; i < na; ++i) {
            for (int j = 0; j < nb; ++j) {
                gen_rec(&g, &ba[i], &bb[j], 0);
            }
        }
    }
    free(ba);
    free(bb);
    hem_curve2_free(&ca);
    hem_curve2_free(&cb);
    if (rc == 0 && h->n > 64) {
        /* a stretch in common: report its ends */
        double lo = INFINITY, hi = -INFINITY, tlo = 0.0, thi = 0.0;
        for (int i = 0; i < h->n && i < h->max; ++i) {
            if (h->ta[i] < lo) {
                lo = h->ta[i];
                tlo = h->tb[i];
            }
            if (h->ta[i] > hi) {
                hi = h->ta[i];
                thi = h->tb[i];
            }
        }
        if (h->max >= 2) {
            h->ta[0] = lo;
            h->tb[0] = tlo;
            h->ta[1] = hi;
            h->tb[1] = thi;
        }
        return -1;
    }
    return rc;
}

int hem_curve2_intersect(const HemCurve2 *a, const HemCurve2 *b, double tol, double *ta, double *tb,
                         int max) {
    Hits h = {ta, tb, 0, max, tol > 0.0 ? tol : 1e-9, a, b};
    int rc;
    if (a->kind == HEM_CURVE_LINE && b->kind == HEM_CURVE_LINE) {
        rc = seg_seg(&h);
        return rc < 0 ? -1 : (h.n < max ? h.n : max);
    }
    if ((a->kind == HEM_CURVE_LINE || a->kind == HEM_CURVE_ARC) && b->kind == HEM_CURVE_ARC) {
        rc = conic_arc(&h, a, b, 0);
    } else if (a->kind == HEM_CURVE_ARC && b->kind == HEM_CURVE_LINE) {
        Hits hs = {tb, ta, 0, max, h.tol, b, a};
        rc = conic_arc(&hs, b, a, 0);
        h.n = hs.n;
    } else {
        rc = generic(&h);
        if (rc == -1 && h.n >= 2) {
            return -1;
        }
    }
    if (rc == -2) { /* the same circle: the common stretch of the two arcs */
        double s0, s1;
        hem_curve2_domain(b, &s0, &s1);
        double lo = a->a0, hi = a->a1, t;
        if (in_sweep(b->a0, a->a0, a->a1, 0.0, &t)) {
            lo = fmax(lo, t);
        }
        if (in_sweep(b->a1, a->a0, a->a1, 0.0, &t)) {
            hi = fmin(hi, t);
        }
        double p[2];
        hem_curve2_point(a, lo, p);
        double tl = 0.0, th = 0.0;
        if (!param_on(b, p, h.tol, &tl)) {
            return 0;
        }
        hem_curve2_point(a, hi, p);
        (void)param_on(b, p, h.tol, &th);
        if (max >= 2) {
            ta[0] = lo;
            tb[0] = tl;
            ta[1] = hi;
            tb[1] = th;
        }
        return -1;
    }
    return h.n < max ? h.n : max;
}

/* ------------------------------------------------------------------ offsets */

/* Solve the banded system A x = b (n rows, half bandwidth p, no pivoting: the interpolation
 * matrix is totally positive). A is n x (2p + 1), A[i][p + j - i] holding column j. b is n x 2,
 * overwritten by x. 0 or -1. */
static int band_solve(int n, int p, double *A, double *b) {
    const int w = 2 * p + 1;
    for (int k = 0; k < n; ++k) {
        const double piv = A[k * w + p];
        if (piv == 0.0 || !isfinite(piv)) {
            return -1;
        }
        for (int i = k + 1; i <= k + p && i < n; ++i) {
            const double f = A[i * w + p + k - i] / piv;
            if (f == 0.0) {
                continue;
            }
            for (int j = k; j <= k + p && j < n; ++j) {
                A[i * w + p + j - i] -= f * A[k * w + p + j - k];
            }
            b[2 * i] -= f * b[2 * k];
            b[2 * i + 1] -= f * b[2 * k + 1];
        }
    }
    for (int k = n - 1; k >= 0; --k) {
        double s0 = b[2 * k], s1 = b[2 * k + 1];
        for (int j = k + 1; j <= k + p && j < n; ++j) {
            s0 -= A[k * w + p + j - k] * b[2 * j];
            s1 -= A[k * w + p + j - k] * b[2 * j + 1];
        }
        b[2 * k] = s0 / A[k * w + p];
        b[2 * k + 1] = s1 / A[k * w + p];
    }
    return 0;
}

/* Cubic B-spline through the m points Q (global interpolation, chord-length parameters,
 * averaged knots). */
static int interpolate(const double *Q, int m, HemNurbs *out) {
    const int p = m > 3 ? 3 : m - 1;
    if (m < 2 || hem_nurbs_alloc(out, 2, p, m) != 0) {
        return -1;
    }
    double *ub = (double *)malloc((size_t)m * sizeof(double));
    double *A = (double *)calloc((size_t)m * (size_t)(2 * p + 1), sizeof(double));
    if (!ub || !A) {
        free(ub);
        free(A);
        hem_nurbs_free(out);
        return -1;
    }
    double total = 0.0;
    for (int i = 1; i < m; ++i) {
        total += dist2(&Q[2 * i], &Q[2 * (i - 1)]);
    }
    ub[0] = 0.0;
    for (int i = 1; i < m; ++i) {
        ub[i] = total > 0.0 ? ub[i - 1] + dist2(&Q[2 * i], &Q[2 * (i - 1)]) / total
                            : (double)i / (double)(m - 1);
    }
    ub[m - 1] = 1.0;
    for (int i = 0; i <= p; ++i) {
        out->knots[i] = 0.0;
        out->knots[m + i] = 1.0;
    }
    for (int j = 1; j < m - p; ++j) {
        double s = 0.0;
        for (int i = j; i < j + p; ++i) {
            s += ub[i];
        }
        out->knots[j + p] = s / (double)p;
    }
    const int w = 2 * p + 1;
    double N[HEM_NURBS_MAX_DEGREE + 1];
    for (int i = 0; i < m; ++i) {
        const int span = hem_nurbs_span(out, ub[i]);
        hem_nurbs_basis(out->knots, span, ub[i], p, N);
        for (int j = 0; j <= p; ++j) {
            const int col = span - p + j;
            if (col - i >= -p && col - i <= p) {
                A[i * w + p + col - i] = N[j];
            }
        }
    }
    memcpy(out->ctrl, Q, (size_t)m * 2 * sizeof(double));
    const int rc = band_solve(m, p, A, out->ctrl);
    free(ub);
    free(A);
    if (rc != 0) {
        hem_nurbs_free(out);
    }
    return rc;
}

static void offset_point(const HemCurve2 *c, double t, double d, double q[2]) {
    double p[2], tan[2];
    hem_curve2_point(c, t, p);
    hem_curve2_tangent(c, t, tan);
    q[0] = p[0] - d * tan[1];
    q[1] = p[1] + d * tan[0];
}

int hem_curve2_offset(const HemCurve2 *c, double d, double tol, HemCurve2 *out) {
    memset(out, 0, sizeof *out);
    if (!isfinite(d)) {
        return -1;
    }
    if (c->kind == HEM_CURVE_LINE) {
        const double dx = c->p1[0] - c->p0[0], dy = c->p1[1] - c->p0[1];
        const double l = hypot(dx, dy);
        const double nx = -dy / l * d, ny = dx / l * d;
        const double a[2] = {c->p0[0] + nx, c->p0[1] + ny}, b[2] = {c->p1[0] + nx, c->p1[1] + ny};
        *out = hem_curve2_line(a, b);
        return 0;
    }
    if (c->kind == HEM_CURVE_ARC) {
        if (!(c->r - d > 0.0)) {
            return -1;
        }
        *out = *c;
        out->r = c->r - d;
        return 0;
    }
    if (!(tol > 0.0)) {
        return -1;
    }
    double t0, t1;
    hem_curve2_domain(c, &t0, &t1);
    for (int m = 17; m <= 8193; m = 2 * m - 1) {
        double *Q = (double *)malloc((size_t)m * 2 * sizeof(double));
        if (!Q) {
            return -1;
        }
        for (int i = 0; i < m; ++i) {
            offset_point(c, t0 + (t1 - t0) * (double)i / (double)(m - 1), d, &Q[2 * i]);
        }
        HemNurbs fit;
        const int rc = interpolate(Q, m, &fit);
        free(Q);
        if (rc != 0) {
            return -1;
        }
        HemCurve2 f = hem_curve2_nurbs(fit);
        /* the fit must stay within tol of the true offset, between and at the samples */
        double worst = 0.0;
        for (int i = 0; i < 4 * (m - 1) && worst <= tol; ++i) {
            double q[2], tt;
            offset_point(c, t0 + (t1 - t0) * ((double)i + 0.5) / (double)(4 * (m - 1)), d, q);
            worst = fmax(worst, hem_curve2_closest(&f, q, &tt));
        }
        if (worst <= tol) {
            *out = f;
            return 0;
        }
        hem_curve2_free(&f);
    }
    return -1;
}

/* ------------------------------------------------------------------ tessellation */

typedef struct Poly {
    double *p, *t;
    int n, cap;
    int failed;
} Poly;

static void poly_add(Poly *pl, const double p[2], double t) {
    if (pl->failed) {
        return;
    }
    if (pl->n == pl->cap) {
        const int cap = pl->cap ? 2 * pl->cap : 64;
        double *np = (double *)realloc(pl->p, (size_t)cap * 2 * sizeof(double));
        if (!np) {
            pl->failed = 1;
            return;
        }
        pl->p = np;
        double *nt = (double *)realloc(pl->t, (size_t)cap * sizeof(double));
        if (!nt) {
            pl->failed = 1;
            return;
        }
        pl->t = nt;
        pl->cap = cap;
    }
    pl->p[2 * pl->n] = p[0];
    pl->p[2 * pl->n + 1] = p[1];
    pl->t[pl->n++] = t;
}

/* distance from q to the segment a-b */
static double seg_dist(const double *q, const double *a, const double *b) {
    const double d[2] = {b[0] - a[0], b[1] - a[1]};
    const double dd = dot2(d, d);
    double s = dd > 0.0 ? dot2((double[2]){q[0] - a[0], q[1] - a[1]}, d) / dd : 0.0;
    s = clampd(s, 0.0, 1.0);
    const double f[2] = {a[0] + s * d[0], a[1] + s * d[1]};
    return dist2(q, f);
}

static void tess_rec(const HemCurve2 *c, double t0, double t1, const double p0[2],
                     const double p1[2], double ct, double at, int depth, Poly *pl) {
    int ok = depth >= 40 || pl->n >= HEM_CURVE2_TESS_MAX;
    if (!ok) {
        ok = 1;
        for (int k = 1; k <= 3 && ok; ++k) {
            double q[2];
            hem_curve2_point(c, t0 + (t1 - t0) * 0.25 * (double)k, q);
            ok = seg_dist(q, p0, p1) <= ct;
        }
        if (ok) {
            double a[2], b[2];
            hem_curve2_tangent(c, t0, a);
            hem_curve2_tangent(c, t1, b);
            ok = acos(clampd(dot2(a, b), -1.0, 1.0)) <= at;
        }
    }
    if (ok) {
        poly_add(pl, p1, t1);
        return;
    }
    const double tm = 0.5 * (t0 + t1);
    double pm[2];
    hem_curve2_point(c, tm, pm);
    tess_rec(c, t0, tm, p0, pm, ct, at, depth + 1, pl);
    tess_rec(c, tm, t1, pm, p1, ct, at, depth + 1, pl);
}

int hem_curve2_tessellate(const HemCurve2 *c, double chord_tol, double angle_tol, double **pts,
                          double **ts) {
    *pts = NULL;
    *ts = NULL;
    if (!(chord_tol > 0.0)) {
        return -1;
    }
    if (!(angle_tol > 0.0) || angle_tol > PI / 2.0) {
        angle_tol = PI / 2.0;
    }
    Poly pl = {NULL, NULL, 0, 0, 0};
    double t0, t1, p[2];
    hem_curve2_domain(c, &t0, &t1);
    hem_curve2_point(c, t0, p);
    poly_add(&pl, p, t0);
    if (c->kind == HEM_CURVE_LINE) {
        hem_curve2_point(c, t1, p);
        poly_add(&pl, p, t1);
    } else if (c->kind == HEM_CURVE_ARC) {
        const double step_chord = chord_tol >= c->r ? PI / 2.0 : 2.0 * acos(1.0 - chord_tol / c->r);
        const double step = fmin(step_chord, angle_tol);
        /* a tolerance far below the radius gives a step of 0: at most HEM_CURVE2_TESS_MAX */
        const double nd = ceil((t1 - t0) / step - 1e-12);
        const int n = nd >= 1.0 && nd <= (double)HEM_CURVE2_TESS_MAX ? (int)nd
                      : nd >= 1.0                                    ? HEM_CURVE2_TESS_MAX
                                                                     : 1;
        for (int i = 1; i <= (n > 0 ? n : 1); ++i) {
            const double t = i == n ? t1 : t0 + (t1 - t0) * (double)i / (double)n;
            hem_curve2_point(c, t, p);
            poly_add(&pl, p, t);
        }
    } else {
        /* start from the knot spans (NURBS) or quarter turns (ellipses) */
        double a = t0, pa[2];
        memcpy(pa, p, sizeof pa);
        while (a < t1 && !pl.failed) {
            double b;
            if (c->kind == HEM_CURVE_NURBS) {
                const int span = hem_nurbs_span(&c->nurbs, a);
                b = fmin(t1, c->nurbs.knots[span + 1] > a ? c->nurbs.knots[span + 1] : t1);
            } else {
                b = fmin(t1, a + fmax(PI / 4.0, (t1 - t0) / 4096.0)); /* at most 4096 */
            }
            if (!(b > a)) {
                b = t1; /* a + pi / 4 == a: one piece, no endless loop */
            }
            double pb[2];
            hem_curve2_point(c, b, pb);
            tess_rec(c, a, b, pa, pb, chord_tol, angle_tol, 0, &pl);
            a = b;
            memcpy(pa, pb, sizeof pa);
        }
    }
    if (pl.failed) {
        free(pl.p);
        free(pl.t);
        return -1;
    }
    *pts = pl.p;
    *ts = pl.t;
    return pl.n;
}
