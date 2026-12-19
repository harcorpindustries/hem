/*
 * Snapping (snap.h). Every enabled kind proposes candidates within reach of the pointer; the
 * kind earliest in the priority order wins, and within it the candidate nearest the pointer.
 */
#include "cad/snap.h"

#include <math.h>
#include <string.h>

#define PI       3.14159265358979323846
#define MAX_CAND 512

typedef struct Cand {
    HemSnapResult r;
    double dist;
} Cand;

typedef struct Ctx {
    const HemSnapInput *in;
    Cand c[MAX_CAND];
    int n;
} Ctx;

static int on(const HemSnapInput *in, HemSnapKind k) {
    return in->enabled == 0 || (in->enabled & (1u << (unsigned)k)) != 0;
}

static double dist(const double *a, const double *b) {
    return hypot(a[0] - b[0], a[1] - b[1]);
}

static HemSnapResult blank(void) {
    HemSnapResult r;
    memset(&r, 0, sizeof r);
    r.curve = r.curve2 = r.point = -1;
    return r;
}

static void add(Ctx *x, HemSnapKind k, const double p[2], int curve, double t) {
    const double d = dist(p, x->in->at);
    /* the grid is a mode, not a target: it applies wherever the pointer is */
    if ((k != HEM_SNAP_GRID && !(d <= x->in->tol)) || x->n == MAX_CAND || !on(x->in, k)) {
        return;
    }
    Cand *c = &x->c[x->n++];
    c->r = blank();
    c->r.kind = k;
    c->r.at[0] = p[0];
    c->r.at[1] = p[1];
    c->r.curve = curve;
    c->r.t = t;
    c->dist = d;
}

/* The parameter at half the length of [t0, t1]. */
static double mid_param(const HemCurve2 *c, double t0, double t1) {
    if (c->kind != HEM_CURVE_ELLIPSE && c->kind != HEM_CURVE_NURBS) {
        return 0.5 * (t0 + t1);
    }
    const double half = 0.5 * hem_curve2_length_range(c, t0, t1, 1e-12);
    double lo = t0, hi = t1;
    for (int it = 0; it < 60; ++it) {
        const double m = 0.5 * (lo + hi);
        if (hem_curve2_length_range(c, t0, m, 1e-12) < half) {
            lo = m;
        } else {
            hi = m;
        }
    }
    return 0.5 * (lo + hi);
}

static int in_range(double t, double a0, double a1, double *out) {
    double u = fmod(t - a0, 2.0 * PI);
    if (u < 0.0) {
        u += 2.0 * PI;
    }
    *out = a0 + u;
    return a0 + u <= a1 + 1e-15;
}

/* Points every curve end, centre and free point offers (for endpoints and alignment). */
static int key_points(const HemSnapInput *in, int i, double pts[3][2]) {
    const HemCurve2 *c = &in->curves[i];
    double t0, t1;
    hem_curve2_domain(c, &t0, &t1);
    int n = 0;
    if (!hem_curve2_closed(c)) {
        hem_curve2_point(c, t0, pts[n++]);
        hem_curve2_point(c, t1, pts[n++]);
    }
    if (c->kind == HEM_CURVE_ARC || c->kind == HEM_CURVE_ELLIPSE) {
        pts[n][0] = c->c[0];
        pts[n++][1] = c->c[1];
    }
    return n;
}

static void curve_snaps(Ctx *x, int i) {
    const HemSnapInput *in = x->in;
    const HemCurve2 *c = &in->curves[i];
    double t0, t1, p[2];
    hem_curve2_domain(c, &t0, &t1);
    const int closed = hem_curve2_closed(c);
    /* ends */
    if (!closed) {
        hem_curve2_point(c, t0, p);
        add(x, HEM_SNAP_ENDPOINT, p, i, t0);
        hem_curve2_point(c, t1, p);
        add(x, HEM_SNAP_ENDPOINT, p, i, t1);
    }
    /* middle (open curves) */
    if (!closed && on(in, HEM_SNAP_MIDPOINT)) {
        const double tm = mid_param(c, t0, t1);
        hem_curve2_point(c, tm, p);
        add(x, HEM_SNAP_MIDPOINT, p, i, tm);
    }
    /* centre and quadrants */
    if (c->kind == HEM_CURVE_ARC || c->kind == HEM_CURVE_ELLIPSE) {
        add(x, HEM_SNAP_CENTRE, c->c, i, t0);
        for (int k = 0; k < 4; ++k) {
            double t;
            if (in_range(PI / 2.0 * k, t0, t1, &t)) {
                hem_curve2_point(c, t, p);
                add(x, HEM_SNAP_QUADRANT, p, i, t);
            }
        }
    }
    /* nearest, and the continuation of a line */
    double t;
    const double d = hem_curve2_closest(c, in->at, &t);
    if (d <= in->tol) {
        hem_curve2_point(c, t, p);
        add(x, HEM_SNAP_NEAREST, p, i, t);
    }
    if (c->kind == HEM_CURVE_LINE) {
        const double dx = c->p1[0] - c->p0[0], dy = c->p1[1] - c->p0[1];
        const double s =
            ((in->at[0] - c->p0[0]) * dx + (in->at[1] - c->p0[1]) * dy) / (dx * dx + dy * dy);
        if (s < 0.0 || s > 1.0) {
            const double q[2] = {c->p0[0] + s * dx, c->p0[1] + s * dy};
            add(x, HEM_SNAP_EXTENSION, q, i, s);
        }
    }
    if (!in->has_from) {
        return;
    }
    /* perpendicular from the tool's start point */
    if (c->kind == HEM_CURVE_LINE) {
        const double dx = c->p1[0] - c->p0[0], dy = c->p1[1] - c->p0[1];
        const double s =
            ((in->from[0] - c->p0[0]) * dx + (in->from[1] - c->p0[1]) * dy) / (dx * dx + dy * dy);
        if (s >= 0.0 && s <= 1.0) {
            const double q[2] = {c->p0[0] + s * dx, c->p0[1] + s * dy};
            add(x, HEM_SNAP_PERPENDICULAR, q, i, s);
        }
    } else if (c->kind == HEM_CURVE_ARC) {
        const double dx = in->from[0] - c->c[0], dy = in->from[1] - c->c[1];
        const double base = atan2(dy, dx);
        for (int k = 0; k < 2 && hypot(dx, dy) > 0.0; ++k) {
            double tt;
            if (in_range(base + PI * k, t0, t1, &tt)) {
                hem_curve2_point(c, tt, p);
                add(x, HEM_SNAP_PERPENDICULAR, p, i, tt);
            }
        }
    }
    /* tangent from the tool's start point to a circle or arc */
    if (c->kind == HEM_CURVE_ARC) {
        const double dx = in->from[0] - c->c[0], dy = in->from[1] - c->c[1];
        const double dd = hypot(dx, dy);
        if (dd > c->r) {
            const double base = atan2(dy, dx), a = acos(c->r / dd);
            for (int k = -1; k <= 1; k += 2) {
                double tt;
                if (in_range(base + k * a, t0, t1, &tt)) {
                    hem_curve2_point(c, tt, p);
                    add(x, HEM_SNAP_TANGENT, p, i, tt);
                }
            }
        }
    }
}

HemSnapResult hem_snap(const HemSnapInput *in) {
    HemSnapResult none = blank();
    if (!in) {
        return none;
    }
    none.at[0] = in->at[0];
    none.at[1] = in->at[1];
    if (!(in->tol > 0.0)) {
        return none;
    }
    Ctx x;
    x.in = in;
    x.n = 0;
    for (int i = 0; i < in->n_curves; ++i) {
        curve_snaps(&x, i);
    }
    for (int i = 0; i < in->n_points; ++i) {
        const int before = x.n;
        add(&x, HEM_SNAP_ENDPOINT, &in->points[2 * i], -1, 0.0);
        if (x.n > before) {
            x.c[x.n - 1].r.point = i;
        }
    }
    /* intersections of curves near the pointer */
    if (on(in, HEM_SNAP_INTERSECTION)) {
        for (int i = 0; i < in->n_curves; ++i) {
            double t;
            if (hem_curve2_closest(&in->curves[i], in->at, &t) > in->tol) {
                continue;
            }
            for (int j = i + 1; j < in->n_curves; ++j) {
                if (hem_curve2_closest(&in->curves[j], in->at, &t) > in->tol) {
                    continue;
                }
                double ta[8], tb[8];
                const int n =
                    hem_curve2_intersect(&in->curves[i], &in->curves[j], in->tol * 1e-6, ta, tb, 8);
                for (int k = 0; k < (n < 0 ? 2 : n); ++k) {
                    double p[2];
                    hem_curve2_point(&in->curves[i], ta[k], p);
                    const int before = x.n;
                    add(&x, HEM_SNAP_INTERSECTION, p, i, ta[k]);
                    if (x.n > before) {
                        x.c[x.n - 1].r.curve2 = j;
                        x.c[x.n - 1].r.t2 = tb[k];
                    }
                }
            }
        }
    }
    /* alignment with key points: level with one, or above or below one */
    if (on(in, HEM_SNAP_ALIGNED)) {
        for (int i = 0; i < in->n_curves; ++i) {
            double pts[3][2];
            const int np = key_points(in, i, pts);
            for (int k = 0; k < np; ++k) {
                for (int axis = 0; axis < 2; ++axis) {
                    const double q[2] = {axis == 0 ? in->at[0] : pts[k][0],
                                         axis == 0 ? pts[k][1] : in->at[1]};
                    if (dist(q, pts[k]) > in->tol) { /* not the point itself */
                        const int before = x.n;
                        add(&x, HEM_SNAP_ALIGNED, q, -1, 0.0);
                        if (x.n > before) {
                            x.c[x.n - 1].r.axis = axis;
                        }
                    }
                }
            }
        }
        for (int i = 0; i < in->n_points; ++i) {
            const double *pt = &in->points[2 * i];
            for (int axis = 0; axis < 2; ++axis) {
                const double q[2] = {axis == 0 ? in->at[0] : pt[0], axis == 0 ? pt[1] : in->at[1]};
                if (dist(q, pt) > in->tol) {
                    const int before = x.n;
                    add(&x, HEM_SNAP_ALIGNED, q, -1, 0.0);
                    if (x.n > before) {
                        x.c[x.n - 1].r.axis = axis;
                    }
                }
            }
        }
    }
    /* the grid */
    if (in->grid > 0.0) {
        const double g[2] = {
            in->grid_origin[0] +
                in->grid * floor((in->at[0] - in->grid_origin[0]) / in->grid + 0.5),
            in->grid_origin[1] +
                in->grid * floor((in->at[1] - in->grid_origin[1]) / in->grid + 0.5)};
        add(&x, HEM_SNAP_GRID, g, -1, 0.0);
    }
    /* the winner: the first kind in priority order with a candidate, its nearest */
    static const HemSnapKind k_default[] = {
        HEM_SNAP_ENDPOINT, HEM_SNAP_INTERSECTION, HEM_SNAP_MIDPOINT,      HEM_SNAP_CENTRE,
        HEM_SNAP_QUADRANT, HEM_SNAP_TANGENT,      HEM_SNAP_PERPENDICULAR, HEM_SNAP_EXTENSION,
        HEM_SNAP_NEAREST,  HEM_SNAP_ALIGNED,      HEM_SNAP_GRID};
    const HemSnapKind *order = in->priority ? in->priority : k_default;
    const int n_order =
        in->priority ? in->n_priority : (int)(sizeof k_default / sizeof k_default[0]);
    for (int o = 0; o < n_order; ++o) {
        int best = -1;
        for (int i = 0; i < x.n; ++i) {
            if (x.c[i].r.kind == order[o] && (best < 0 || x.c[i].dist < x.c[best].dist)) {
                best = i;
            }
        }
        if (best >= 0) {
            return x.c[best].r;
        }
    }
    return none;
}

const char *hem_snap_kind_name(HemSnapKind k) {
    static const char *const names[HEM_SNAP_KIND_COUNT] = {
        "none",    "endpoint",      "intersection", "midpoint",  "centre",  "quadrant",
        "tangent", "perpendicular", "aligned",      "extension", "nearest", "grid"};
    return (int)k >= 0 && (int)k < HEM_SNAP_KIND_COUNT ? names[k] : "none";
}
