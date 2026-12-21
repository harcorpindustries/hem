/*
 * The sketch model (sketch.h): storage, building, checks, and the choices a constraint makes
 * from the geometry when it is created. The solver is in solver.c.
 */
#include "cad/sketch.h"

#include "cad/curve2d.h"
#include "cad/nurbs.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int serr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

/* ------------------------------------------------------------------ names */

static const char *const k_kinds[HEM_SK_KIND_COUNT] = {"point",  "line",    "arc",
                                                       "circle", "ellipse", "spline"};

static const char *const k_cons[HEM_SKC_COUNT] = {
    "coincident", "point_on", "horizontal", "vertical",   "parallel",  "perpendicular",
    "collinear",  "tangent",  "curvature",  "concentric", "equal",     "symmetric",
    "midpoint",   "fix",      "distance",   "hdistance",  "vdistance", "length",
    "radius",     "diameter", "angle",      "arc_length"};

const char *hem_sketch_kind_name(HemSkKind k) {
    return (int)k >= 0 && (int)k < HEM_SK_KIND_COUNT ? k_kinds[k] : "?";
}

const char *hem_sketch_con_name(HemSkCon k) {
    return (int)k >= 0 && (int)k < HEM_SKC_COUNT ? k_cons[k] : "?";
}

int hem_sketch_kind_from_name(const char *name) {
    for (int i = 0; name && i < HEM_SK_KIND_COUNT; ++i) {
        if (strcmp(name, k_kinds[i]) == 0) {
            return i;
        }
    }
    return -1;
}

int hem_sketch_con_from_name(const char *name) {
    for (int i = 0; name && i < HEM_SKC_COUNT; ++i) {
        if (strcmp(name, k_cons[i]) == 0) {
            return i;
        }
    }
    return -1;
}

const char *hem_sketch_status_name(HemSkStatus st) {
    switch (st) {
    case HEM_SK_WELL:
        return "well";
    case HEM_SK_UNDER:
        return "under";
    case HEM_SK_OVER_REDUNDANT:
        return "over_redundant";
    case HEM_SK_OVER_CONFLICTING:
        return "over_conflicting";
    case HEM_SK_FAILED:
        return "failed";
    }
    return "failed";
}

/* ------------------------------------------------------------------ storage */

void hem_sketch_init(HemSketch *s) {
    memset(s, 0, sizeof *s);
}

static void free_entity(HemSkEntity *e) {
    free(e->ctrl);
    free(e->w);
    free(e->knots);
    e->ctrl = NULL;
    e->w = NULL;
    e->knots = NULL;
}

void hem_sketch_free(HemSketch *s) {
    for (int i = 0; i < s->n_ent; ++i) {
        free_entity(&s->ent[i]);
    }
    free(s->ent);
    free(s->con);
    memset(s, 0, sizeof *s);
}

int hem_sketch_copy(HemSketch *dst, const HemSketch *src) {
    hem_sketch_init(dst);
    for (int i = 0; i < src->n_ent; ++i) {
        if (hem_sketch_add_entity(dst, &src->ent[i]) < 0) {
            hem_sketch_free(dst);
            return -1;
        }
    }
    for (int i = 0; i < src->n_con; ++i) {
        if (hem_sketch_add_constraint(dst, &src->con[i]) < 0) {
            hem_sketch_free(dst);
            return -1;
        }
    }
    return 0;
}

int hem_sketch_find(const HemSketch *s, uint64_t id) {
    for (int i = 0; id && i < s->n_ent; ++i) {
        if (s->ent[i].id == id) {
            return i;
        }
    }
    return -1;
}

int hem_sketch_find_constraint(const HemSketch *s, uint64_t id) {
    for (int i = 0; id && i < s->n_con; ++i) {
        if (s->con[i].id == id) {
            return i;
        }
    }
    return -1;
}

int hem_sketch_add_entity(HemSketch *s, const HemSkEntity *e) {
    if (s->n_ent == s->cap_ent) {
        const int cap = s->cap_ent ? 2 * s->cap_ent : 16;
        HemSkEntity *ne = (HemSkEntity *)realloc(s->ent, (size_t)cap * sizeof *ne);
        if (!ne) {
            return -1;
        }
        s->ent = ne;
        s->cap_ent = cap;
    }
    HemSkEntity *d = &s->ent[s->n_ent];
    *d = *e;
    d->ctrl = NULL;
    d->w = NULL;
    d->knots = NULL;
    if (e->kind == HEM_SK_SPLINE) {
        if (e->n < 2 || e->degree < 1 || !e->ctrl) {
            return -1;
        }
        d->ctrl = (int *)malloc((size_t)e->n * sizeof(int));
        d->w = (double *)malloc((size_t)e->n * sizeof(double));
        d->knots = (double *)malloc((size_t)(e->n + e->degree + 1) * sizeof(double));
        if (!d->ctrl || !d->w || !d->knots) {
            free_entity(d);
            return -1;
        }
        memcpy(d->ctrl, e->ctrl, (size_t)e->n * sizeof(int));
        for (int i = 0; i < e->n; ++i) {
            d->w[i] = e->w ? e->w[i] : 1.0;
        }
        if (e->knots) {
            memcpy(d->knots, e->knots, (size_t)(e->n + e->degree + 1) * sizeof(double));
        } else {
            HemNurbs t = {2, e->degree, e->n, NULL, NULL, d->knots};
            hem_nurbs_uniform_knots(&t);
        }
    }
    if (!d->name[0]) {
        snprintf(d->name, sizeof d->name, "%c%d", e->kind == HEM_SK_POINT ? 'P' : 'E',
                 s->n_ent + 1);
    }
    return s->n_ent++;
}

int hem_sketch_add_constraint(HemSketch *s, const HemSkConstraint *c) {
    if (s->n_con == s->cap_con) {
        const int cap = s->cap_con ? 2 * s->cap_con : 16;
        HemSkConstraint *nc = (HemSkConstraint *)realloc(s->con, (size_t)cap * sizeof *nc);
        if (!nc) {
            return -1;
        }
        s->con = nc;
        s->cap_con = cap;
    }
    s->con[s->n_con] = *c;
    if (!s->con[s->n_con].name[0]) {
        snprintf(s->con[s->n_con].name, sizeof s->con[s->n_con].name, "K%d", s->n_con + 1);
    }
    return s->n_con++;
}

static HemSkEntity blank(HemSkKind k) {
    HemSkEntity e;
    memset(&e, 0, sizeof e);
    e.kind = k;
    e.p[0] = e.p[1] = e.p[2] = -1;
    return e;
}

int hem_sketch_point(HemSketch *s, double x, double y) {
    HemSkEntity e = blank(HEM_SK_POINT);
    e.at[0] = x;
    e.at[1] = y;
    return hem_sketch_add_entity(s, &e);
}

int hem_sketch_line(HemSketch *s, int p0, int p1) {
    HemSkEntity e = blank(HEM_SK_LINE);
    e.p[0] = p0;
    e.p[1] = p1;
    return hem_sketch_add_entity(s, &e);
}

int hem_sketch_arc(HemSketch *s, int centre, int start, int end) {
    HemSkEntity e = blank(HEM_SK_ARC);
    e.p[0] = centre;
    e.p[1] = start;
    e.p[2] = end;
    return hem_sketch_add_entity(s, &e);
}

int hem_sketch_circle(HemSketch *s, int centre, double radius) {
    HemSkEntity e = blank(HEM_SK_CIRCLE);
    e.p[0] = centre;
    e.radius = radius;
    return hem_sketch_add_entity(s, &e);
}

int hem_sketch_ellipse(HemSketch *s, int centre, int major, double minor) {
    HemSkEntity e = blank(HEM_SK_ELLIPSE);
    e.p[0] = centre;
    e.p[1] = major;
    e.radius = minor;
    return hem_sketch_add_entity(s, &e);
}

int hem_sketch_spline(HemSketch *s, int degree, int n, const int *ctrl, const double *w,
                      const double *knots) {
    HemSkEntity e = blank(HEM_SK_SPLINE);
    e.degree = degree;
    e.n = n;
    e.ctrl = (int *)ctrl;
    e.w = (double *)w;
    e.knots = (double *)knots;
    return hem_sketch_add_entity(s, &e);
}

int hem_sketch_constrain(HemSketch *s, HemSkCon kind, int a, int b, int c, double value) {
    HemSkConstraint k;
    memset(&k, 0, sizeof k);
    k.kind = kind;
    k.a = a;
    k.b = b;
    k.c = c;
    k.value = value;
    k.driving = 1;
    k.sense = 1;
    k.end_a = k.end_b = -1;
    if (kind == HEM_SKC_FIX && a >= 0 && a < s->n_ent) {
        k.value = s->ent[a].at[0];
        k.value2 = s->ent[a].at[1];
    }
    const int i = hem_sketch_add_constraint(s, &k);
    if (i >= 0) {
        hem_sketch_orient(s, i);
    }
    return i;
}

/* ------------------------------------------------------------------ geometry helpers */

static const double *pt(const HemSketch *s, int i) {
    return s->ent[i].at;
}

static int is_point(const HemSketch *s, int i) {
    return i >= 0 && i < s->n_ent && s->ent[i].kind == HEM_SK_POINT;
}

static int is_kind(const HemSketch *s, int i, HemSkKind k) {
    return i >= 0 && i < s->n_ent && s->ent[i].kind == k;
}

static int is_round(const HemSketch *s, int i) {
    return is_kind(s, i, HEM_SK_CIRCLE) || is_kind(s, i, HEM_SK_ARC);
}

static int has_ends(const HemSketch *s, int i) {
    return is_kind(s, i, HEM_SK_LINE) || is_kind(s, i, HEM_SK_ARC) || is_kind(s, i, HEM_SK_SPLINE);
}

/* The point entity at end `end` (0 start, 1 end) of a curve with ends. */
static int end_point(const HemSketch *s, int e, int end) {
    const HemSkEntity *x = &s->ent[e];
    switch (x->kind) {
    case HEM_SK_LINE:
        return x->p[end];
    case HEM_SK_ARC:
        return x->p[1 + end];
    case HEM_SK_SPLINE:
        return end ? x->ctrl[x->n - 1] : x->ctrl[0];
    default:
        return -1;
    }
}

static double radius_of(const HemSketch *s, int e) {
    const HemSkEntity *x = &s->ent[e];
    if (x->kind == HEM_SK_ARC) {
        const double *c = pt(s, x->p[0]), *a = pt(s, x->p[1]);
        return hypot(a[0] - c[0], a[1] - c[1]);
    }
    return x->radius;
}

void hem_sketch_orient(HemSketch *s, int i) {
    HemSkConstraint *k = &s->con[i];
    k->sense = 1;
    k->end_a = k->end_b = -1;
    /* the ends where two curves meet: the closest pair of end points */
    if (has_ends(s, k->a) && has_ends(s, k->b)) {
        double best = INFINITY;
        for (int ea = 0; ea < 2; ++ea) {
            for (int eb = 0; eb < 2; ++eb) {
                const int pa = end_point(s, k->a, ea), pb = end_point(s, k->b, eb);
                if (pa < 0 || pb < 0) {
                    continue;
                }
                const double d =
                    pa == pb ? -1.0
                             : hypot(pt(s, pa)[0] - pt(s, pb)[0], pt(s, pa)[1] - pt(s, pb)[1]);
                if (d < best) {
                    best = d;
                    k->end_a = ea;
                    k->end_b = eb;
                }
            }
        }
    }
    /* the side of a line a point or a centre is on */
    int line = -1, other = -1;
    if (k->kind == HEM_SKC_DISTANCE && is_kind(s, k->b, HEM_SK_LINE)) {
        line = k->b;
        other = is_point(s, k->a) ? k->a : (is_kind(s, k->a, HEM_SK_LINE) ? s->ent[k->a].p[0] : -1);
    } else if (k->kind == HEM_SKC_TANGENT) {
        if (is_kind(s, k->a, HEM_SK_LINE) && !is_kind(s, k->b, HEM_SK_LINE)) {
            line = k->a;
            other = s->ent[k->b].p[0];
        } else if (is_kind(s, k->b, HEM_SK_LINE) && !is_kind(s, k->a, HEM_SK_LINE)) {
            line = k->b;
            other = s->ent[k->a].p[0];
        }
    }
    if (line >= 0 && is_point(s, other)) {
        const double *p0 = pt(s, s->ent[line].p[0]), *p1 = pt(s, s->ent[line].p[1]);
        const double *q = pt(s, other);
        const double cr = (p1[0] - p0[0]) * (q[1] - p0[1]) - (p1[1] - p0[1]) * (q[0] - p0[0]);
        k->sense = cr < 0.0 ? -1 : 1;
        return;
    }
    if (k->kind == HEM_SKC_TANGENT && is_round(s, k->a) && is_round(s, k->b)) {
        const double *c1 = pt(s, s->ent[k->a].p[0]), *c2 = pt(s, s->ent[k->b].p[0]);
        const double r1 = radius_of(s, k->a), r2 = radius_of(s, k->b);
        const double d = hypot(c1[0] - c2[0], c1[1] - c2[1]);
        /* external when the centres are nearer the sum than the difference of the radii */
        if (fabs(d - (r1 + r2)) <= fabs(d - fabs(r1 - r2))) {
            k->sense = 1;
        } else {
            k->sense = r1 >= r2 ? -1 : -2;
        }
        return;
    }
    if (k->kind == HEM_SKC_HDISTANCE || k->kind == HEM_SKC_VDISTANCE) {
        k->sense = 1;
    }
}

int hem_sketch_equations(const HemSketch *s, int i) {
    const HemSkConstraint *k = &s->con[i];
    switch (k->kind) {
    case HEM_SKC_COINCIDENT:
    case HEM_SKC_COLLINEAR:
    case HEM_SKC_CURVATURE:
    case HEM_SKC_CONCENTRIC:
    case HEM_SKC_SYMMETRIC:
    case HEM_SKC_MIDPOINT:
    case HEM_SKC_FIX:
        return 2;
    case HEM_SKC_POINT_ON:
        return is_kind(s, k->b, HEM_SK_SPLINE) ? 2 : 1;
    case HEM_SKC_DISTANCE:
    case HEM_SKC_HDISTANCE:
    case HEM_SKC_VDISTANCE:
    case HEM_SKC_LENGTH:
    case HEM_SKC_RADIUS:
    case HEM_SKC_DIAMETER:
    case HEM_SKC_ANGLE:
    case HEM_SKC_ARC_LENGTH:
        return k->driving ? 1 : 0;
    default:
        return 1;
    }
}

/* ------------------------------------------------------------------ checks */

static int finite_pt(const double *p) {
    return isfinite(p[0]) && isfinite(p[1]);
}

static int check_entity(const HemSketch *s, int i, char *err, size_t n) {
    const HemSkEntity *e = &s->ent[i];
    const char *nm = e->name;
    switch (e->kind) {
    case HEM_SK_POINT:
        return finite_pt(e->at) ? 0 : serr(err, n, "%s: a point's position must be finite", nm);
    case HEM_SK_LINE:
        if (!is_point(s, e->p[0]) || !is_point(s, e->p[1]) || e->p[0] == e->p[1]) {
            return serr(err, n, "%s: a line needs two different points", nm);
        }
        return 0;
    case HEM_SK_ARC:
        if (!is_point(s, e->p[0]) || !is_point(s, e->p[1]) || !is_point(s, e->p[2]) ||
            e->p[0] == e->p[1] || e->p[0] == e->p[2] || e->p[1] == e->p[2]) {
            return serr(err, n,
                        "%s: an arc needs a centre, a start and an end point, all different", nm);
        }
        return 0;
    case HEM_SK_CIRCLE:
        if (!is_point(s, e->p[0])) {
            return serr(err, n, "%s: a circle needs a centre point", nm);
        }
        return e->radius > 0.0 && isfinite(e->radius)
                   ? 0
                   : serr(err, n, "%s: a circle's radius must be positive", nm);
    case HEM_SK_ELLIPSE:
        if (!is_point(s, e->p[0]) || !is_point(s, e->p[1]) || e->p[0] == e->p[1]) {
            return serr(err, n, "%s: an ellipse needs a centre and a major-axis point", nm);
        }
        return e->radius > 0.0 && isfinite(e->radius)
                   ? 0
                   : serr(err, n, "%s: an ellipse's minor radius must be positive", nm);
    case HEM_SK_SPLINE: {
        if (e->n < e->degree + 1 || !e->ctrl) {
            return serr(err, n, "%s: a spline of degree %d needs at least %d control points", nm,
                        e->degree, e->degree + 1);
        }
        for (int k = 0; k < e->n; ++k) {
            if (!is_point(s, e->ctrl[k])) {
                return serr(err, n, "%s: control point %d is not a point", nm, k);
            }
        }
        HemNurbs t = {2, e->degree, e->n, NULL, e->w, e->knots};
        double *xy = (double *)malloc((size_t)e->n * 2 * sizeof(double));
        if (!xy) {
            return serr(err, n, "out of memory");
        }
        for (int k = 0; k < e->n; ++k) {
            xy[2 * k] = pt(s, e->ctrl[k])[0];
            xy[2 * k + 1] = pt(s, e->ctrl[k])[1];
        }
        t.ctrl = xy;
        char why[160];
        const int rc = hem_nurbs_check(&t, why, sizeof why);
        free(xy);
        return rc == 0 ? 0 : serr(err, n, "%s: %s", nm, why);
    }
    }
    return serr(err, n, "%s: unknown kind", nm);
}

static int check_con(const HemSketch *s, int i, char *err, size_t n) {
    const HemSkConstraint *k = &s->con[i];
    const char *nm = k->name;
    const int a = k->a, b = k->b, c = k->c;
#define NEED(cond, msg)                                                                            \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            return serr(err, n, "%s (%s): %s", nm, hem_sketch_con_name(k->kind), msg);             \
        }                                                                                          \
    } while (0)
    const int la = is_kind(s, a, HEM_SK_LINE), lb = is_kind(s, b, HEM_SK_LINE);
    switch (k->kind) {
    case HEM_SKC_COINCIDENT:
        NEED(is_point(s, a) && is_point(s, b) && a != b, "needs two different points");
        break;
    case HEM_SKC_POINT_ON:
        NEED(is_point(s, a) && b >= 0 && b < s->n_ent && !is_point(s, b),
             "needs a point and a curve");
        if (is_kind(s, b, HEM_SK_SPLINE)) {
            for (int j = 0; j < s->ent[b].n; ++j) {
                NEED(s->ent[b].ctrl[j] != a, "a spline's own control point cannot lie on it");
            }
        }
        break;
    case HEM_SKC_HORIZONTAL:
    case HEM_SKC_VERTICAL:
        NEED((la && b < 0) || (is_point(s, a) && is_point(s, b) && a != b),
             "needs a line, or two points");
        break;
    case HEM_SKC_PARALLEL:
    case HEM_SKC_PERPENDICULAR:
    case HEM_SKC_COLLINEAR:
        NEED(la && lb && a != b, "needs two different lines");
        break;
    case HEM_SKC_TANGENT: {
        NEED(a >= 0 && b >= 0 && a < s->n_ent && b < s->n_ent && a != b && !is_point(s, a) &&
                 !is_point(s, b),
             "needs two different curves");
        NEED(!(la && lb), "two lines cannot be tangent (use collinear)");
        const int sa = is_kind(s, a, HEM_SK_SPLINE) || is_kind(s, b, HEM_SK_SPLINE);
        const int ea = is_kind(s, a, HEM_SK_ELLIPSE) || is_kind(s, b, HEM_SK_ELLIPSE);
        if (sa) {
            NEED(k->end_a >= 0 && k->end_b >= 0, "a spline is tangent to a curve at a shared end");
        }
        if (ea) {
            NEED((is_kind(s, a, HEM_SK_ELLIPSE) && lb) || (is_kind(s, b, HEM_SK_ELLIPSE) && la),
                 "an ellipse can be made tangent to a line");
        }
        break;
    }
    case HEM_SKC_CURVATURE:
        NEED(has_ends(s, a) && has_ends(s, b) && a != b &&
                 (is_kind(s, a, HEM_SK_SPLINE) || is_kind(s, b, HEM_SK_SPLINE)),
             "needs a spline and another curve with ends");
        NEED(k->end_a >= 0 && k->end_b >= 0, "the curves must meet at an end");
        break;
    case HEM_SKC_CONCENTRIC:
        NEED((is_round(s, a) || is_kind(s, a, HEM_SK_ELLIPSE)) &&
                 (is_round(s, b) || is_kind(s, b, HEM_SK_ELLIPSE)) && a != b,
             "needs two circles, arcs or ellipses");
        break;
    case HEM_SKC_EQUAL:
        NEED((la && lb && a != b) || (is_round(s, a) && is_round(s, b) && a != b),
             "needs two lines or two circles and arcs");
        break;
    case HEM_SKC_SYMMETRIC:
        NEED(is_point(s, a) && is_point(s, b) && a != b && is_kind(s, c, HEM_SK_LINE),
             "needs two points and a line");
        break;
    case HEM_SKC_MIDPOINT:
        NEED(is_point(s, a) && lb, "needs a point and a line");
        break;
    case HEM_SKC_FIX:
        NEED(is_point(s, a) && isfinite(k->value) && isfinite(k->value2),
             "needs a point and a finite position");
        break;
    case HEM_SKC_DISTANCE:
        NEED((is_point(s, a) && is_point(s, b) && a != b) || (is_point(s, a) && lb) ||
                 (la && lb && a != b),
             "needs two points, a point and a line, or two lines");
        NEED(isfinite(k->value) && k->value >= 0.0, "the distance must be zero or more");
        break;
    case HEM_SKC_HDISTANCE:
    case HEM_SKC_VDISTANCE:
        NEED(is_point(s, a) && is_point(s, b) && a != b, "needs two points");
        NEED(isfinite(k->value), "the value must be finite");
        break;
    case HEM_SKC_LENGTH:
        NEED(la, "needs a line");
        NEED(isfinite(k->value) && k->value > 0.0, "the length must be positive");
        break;
    case HEM_SKC_RADIUS:
    case HEM_SKC_DIAMETER:
        NEED(is_round(s, a), "needs a circle or an arc");
        NEED(isfinite(k->value) && k->value > 0.0, "the value must be positive");
        break;
    case HEM_SKC_ANGLE:
        NEED(la && lb && a != b, "needs two lines");
        NEED(isfinite(k->value), "the angle must be finite");
        break;
    case HEM_SKC_ARC_LENGTH:
        NEED(is_kind(s, a, HEM_SK_ARC), "needs an arc");
        NEED(isfinite(k->value) && k->value > 0.0, "the length must be positive");
        break;
    default:
        return serr(err, n, "%s: unknown constraint kind", nm);
    }
#undef NEED
    return 0;
}

int hem_sketch_check_constraint(const HemSketch *s, int i, char *err, size_t n) {
    if (i < 0 || i >= s->n_con) {
        return serr(err, n, "no constraint %d", i);
    }
    return check_con(s, i, err, n);
}

int hem_sketch_check(const HemSketch *s, char *err, size_t n) {
    for (int i = 0; i < s->n_ent; ++i) {
        if (check_entity(s, i, err, n) != 0) {
            return -1;
        }
    }
    for (int i = 0; i < s->n_con; ++i) {
        if (check_con(s, i, err, n) != 0) {
            return -1;
        }
    }
    return 0;
}
