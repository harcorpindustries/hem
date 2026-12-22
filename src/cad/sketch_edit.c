/*
 * Sketch editing operations (sketch_edit.h, docs/suite/cad.md C1.6).
 *
 * Every operation runs as a transaction on a working copy of the sketch (Ed): it appends new
 * entities and constraints, changes kept entities in place and marks what goes; the commit then
 * removes points nothing uses any more, drops the constraints that referenced removed entities,
 * that are no longer well formed, or that held before and no longer hold, compacts the arrays
 * and replaces the caller's sketch. Until the commit the caller's sketch is untouched.
 */
#include "cad/sketch_edit.h"

#include "cad/curve2d.h"
#include "cad/nurbs.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI     3.14159265358979323846
#define TWO_PI 6.28318530717958647692

/* ------------------------------------------------------------------ names */

static const char *const k_ops[HEM_SKOP_COUNT] = {
    "none",     "trim",      "extend",         "split",
    "offset",   "mirror",    "linear_pattern", "circular_pattern",
    "fillet",   "chamfer",   "transform",      "copy",
    "polyline", "rectangle", "slot",           "polygon"};

const char *hem_sketch_op_name(HemSkOp op) {
    return (int)op >= 0 && (int)op < HEM_SKOP_COUNT ? k_ops[op] : "?";
}

int hem_sketch_op_from_name(const char *name) {
    for (int i = 0; name && i < HEM_SKOP_COUNT; ++i) {
        if (strcmp(name, k_ops[i]) == 0) {
            return i;
        }
    }
    return -1;
}

void hem_sk_edit_ctx_init(HemSkEditCtx *c) {
    memset(c, 0, sizeof *c);
}

void hem_sk_edit_report_free(HemSkEditReport *r) {
    if (!r) {
        return;
    }
    free(r->created);
    free(r->created_con);
    free(r->removed);
    free(r->dropped);
    memset(r, 0, sizeof *r);
}

/* ------------------------------------------------------------------ small geometry */

static double dist2(const double a[2], const double b[2]) {
    return hypot(a[0] - b[0], a[1] - b[1]);
}

static double cross2(const double a[2], const double b[2]) {
    return a[0] * b[1] - a[1] * b[0];
}

static double dot2(const double a[2], const double b[2]) {
    return a[0] * b[0] + a[1] * b[1];
}

static void unit2(double v[2]) {
    const double l = hypot(v[0], v[1]);
    if (l > 0.0) {
        v[0] /= l;
        v[1] /= l;
    }
}

/* The angle of q about c in [0, 2 pi). */
static double angle_of(const double c[2], const double q[2]) {
    double a = atan2(q[1] - c[1], q[0] - c[0]);
    if (a < 0.0) {
        a += TWO_PI;
    }
    return a;
}

/* Counter-clockwise sweep from angle a to angle b, in (0, 2 pi]. */
static double ccw_sweep(double a, double b) {
    double s = fmod(b - a, TWO_PI);
    if (s <= 0.0) {
        s += TWO_PI;
    }
    return s;
}

/* ------------------------------------------------------------------ entity geometry */

static const double *ptx(const HemSketch *s, int i) {
    return s->ent[i].at;
}

static int is_curve_kind(HemSkKind k) {
    return k != HEM_SK_POINT;
}

/* The point entity at end `end` (0 start, 1 end) of a line, arc or spline; -1 otherwise. */
static int end_pt(const HemSketch *s, int e, int end) {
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

static void set_end_pt(HemSketch *s, int e, int end, int p) {
    HemSkEntity *x = &s->ent[e];
    switch (x->kind) {
    case HEM_SK_LINE:
        x->p[end] = p;
        break;
    case HEM_SK_ARC:
        x->p[1 + end] = p;
        break;
    case HEM_SK_SPLINE:
        x->ctrl[end ? x->n - 1 : 0] = p;
        break;
    default:
        break;
    }
}

static void arc_angles(const HemSketch *s, int e, double *a0, double *a1, double *r) {
    const HemSkEntity *x = &s->ent[e];
    const double *c = ptx(s, x->p[0]);
    *a0 = angle_of(c, ptx(s, x->p[1]));
    *a1 = *a0 + ccw_sweep(*a0, angle_of(c, ptx(s, x->p[2])));
    *r = dist2(c, ptx(s, x->p[1]));
}

static int spline_nurbs(const HemSketch *s, int e, HemNurbs *out) {
    const HemSkEntity *x = &s->ent[e];
    if (hem_nurbs_alloc(out, 2, x->degree, x->n) != 0) {
        return -1;
    }
    for (int i = 0; i < x->n; ++i) {
        out->ctrl[2 * i] = ptx(s, x->ctrl[i])[0];
        out->ctrl[2 * i + 1] = ptx(s, x->ctrl[i])[1];
        out->w[i] = x->w ? x->w[i] : 1.0;
    }
    memcpy(out->knots, x->knots, (size_t)(x->n + x->degree + 1) * sizeof(double));
    return 0;
}

int hem_sketch_curve(const HemSketch *s, int ent, HemCurve2 *out) {
    memset(out, 0, sizeof *out);
    if (ent < 0 || ent >= s->n_ent) {
        return -1;
    }
    const HemSkEntity *x = &s->ent[ent];
    switch (x->kind) {
    case HEM_SK_LINE:
        *out = hem_curve2_line(ptx(s, x->p[0]), ptx(s, x->p[1]));
        return 0;
    case HEM_SK_ARC: {
        double a0, a1, r;
        arc_angles(s, ent, &a0, &a1, &r);
        *out = hem_curve2_arc(ptx(s, x->p[0]), r, a0, a1);
        return 0;
    }
    case HEM_SK_CIRCLE:
        *out = hem_curve2_circle(ptx(s, x->p[0]), x->radius);
        return 0;
    case HEM_SK_ELLIPSE: {
        const double *c = ptx(s, x->p[0]), *m = ptx(s, x->p[1]);
        *out = hem_curve2_ellipse(c, dist2(c, m), x->radius, atan2(m[1] - c[1], m[0] - c[0]), 0.0,
                                  TWO_PI);
        return 0;
    }
    case HEM_SK_SPLINE: {
        HemNurbs n;
        if (spline_nurbs(s, ent, &n) != 0) {
            return -1;
        }
        *out = hem_curve2_nurbs(n);
        return 0;
    }
    default:
        return -1;
    }
}

int hem_sketch_pick(const HemSketch *s, int ent, const double q[2], double *t) {
    HemCurve2 c;
    if (hem_sketch_curve(s, ent, &c) != 0) {
        return -1;
    }
    (void)hem_curve2_closest(&c, q, t);
    hem_curve2_free(&c);
    return 0;
}

/* ------------------------------------------------------------------ the transaction */

enum { EF_GONE = 1, EF_ORPHAN = 2, EF_NEW = 4 };

typedef struct Ed {
    HemSketch w;    /* the working copy */
    HemSkEditCtx c; /* with defaults filled in */
    HemSkOp op;     /* recorded in origins */
    int n_ent0, n_con0;
    char *held;        /* per original constraint: held before the operation */
    unsigned char *ef; /* per entity: EF_* */
    int cap_ef;
    unsigned char *cf; /* per constraint: 1 new; 2 + reason when dropped */
    int cap_cf;
    uint64_t next_id;
    int next_p, next_e, next_k, next_d; /* name counters */
    HemSkEditReport *rep;
    HemSkEditReport local;
    int failed; /* out of memory on the way */
} Ed;

static int ed_fail(Ed *ed, const char *fmt, ...) {
    if (ed->rep && !ed->rep->message[0]) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(ed->rep->message, sizeof ed->rep->message, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static int grow_flags(unsigned char **f, int *cap, int need) {
    if (need <= *cap) {
        return 0;
    }
    int nc = *cap ? *cap : 64;
    while (nc < need) {
        nc *= 2;
    }
    unsigned char *nf = (unsigned char *)realloc(*f, (size_t)nc);
    if (!nf) {
        return -1;
    }
    memset(nf + *cap, 0, (size_t)(nc - *cap));
    *f = nf;
    *cap = nc;
    return 0;
}

static int name_number(const char *name, char prefix) {
    if (name[0] != prefix || !name[1]) {
        return 0;
    }
    int v = 0;
    for (const char *q = name + 1; *q; ++q) {
        if (*q < '0' || *q > '9' || v > 100000000) {
            return 0;
        }
        v = v * 10 + (*q - '0');
    }
    return v;
}

static void push_id(uint64_t **arr, int *n, uint64_t id, int *failed) {
    uint64_t *na = (uint64_t *)realloc(*arr, (size_t)(*n + 1) * sizeof(uint64_t));
    if (!na) {
        *failed = 1;
        return;
    }
    *arr = na;
    (*arr)[(*n)++] = id;
}

static int ed_begin(Ed *ed, HemSketch *s, const HemSkEditCtx *ctx, HemSkOp op,
                    HemSkEditReport *rep) {
    memset(ed, 0, sizeof *ed);
    if (ctx) {
        ed->c = *ctx;
    }
    if (!(ed->c.resolution > 0.0)) {
        ed->c.resolution = 1e-9;
    }
    if (!(ed->c.angular > 0.0)) {
        ed->c.angular = 1e-12;
    }
    ed->op = op;
    ed->rep = rep ? rep : &ed->local;
    memset(ed->rep, 0, sizeof *ed->rep);
    char why[200];
    if (hem_sketch_check(s, why, sizeof why) != 0) {
        return ed_fail(ed, "the sketch is not well formed: %s", why);
    }
    if (hem_sketch_copy(&ed->w, s) != 0) {
        return ed_fail(ed, "out of memory");
    }
    ed->n_ent0 = s->n_ent;
    ed->n_con0 = s->n_con;
    ed->held = (char *)malloc((size_t)s->n_con + 1);
    if (!ed->held || grow_flags(&ed->ef, &ed->cap_ef, s->n_ent + 1) != 0 ||
        grow_flags(&ed->cf, &ed->cap_cf, s->n_con + 1) != 0 ||
        hem_sketch_holds(s, ed->c.resolution, ed->c.angular, ed->held) != 0) {
        return ed_fail(ed, "out of memory");
    }
    for (int i = 0; i < s->n_ent; ++i) {
        ed->next_id = s->ent[i].id > ed->next_id ? s->ent[i].id : ed->next_id;
        int v = name_number(s->ent[i].name, 'P');
        ed->next_p = v > ed->next_p ? v : ed->next_p;
        v = name_number(s->ent[i].name, 'E');
        ed->next_e = v > ed->next_e ? v : ed->next_e;
    }
    for (int i = 0; i < s->n_con; ++i) {
        ed->next_id = s->con[i].id > ed->next_id ? s->con[i].id : ed->next_id;
        int v = name_number(s->con[i].name, 'K');
        ed->next_k = v > ed->next_k ? v : ed->next_k;
        v = name_number(s->con[i].name, 'D');
        ed->next_d = v > ed->next_d ? v : ed->next_d;
    }
    ++ed->next_id;
    return 0;
}

static void ed_abort(Ed *ed) {
    hem_sketch_free(&ed->w);
    free(ed->held);
    free(ed->ef);
    free(ed->cf);
    ed->held = NULL;
    ed->ef = ed->cf = NULL;
    if (ed->rep == &ed->local) {
        hem_sk_edit_report_free(&ed->local);
    } else {
        /* a refused operation reports only its message */
        char msg[sizeof ed->rep->message];
        memcpy(msg, ed->rep->message, sizeof msg);
        hem_sk_edit_report_free(ed->rep);
        memcpy(ed->rep->message, msg, sizeof msg);
    }
}

static uint64_t ed_mint(Ed *ed) {
    if (ed->c.mint) {
        return ed->c.mint(ed->c.user);
    }
    return ed->next_id++;
}

/* Add an entity made by this operation from `from` (and `from2`) entity indices (-1: none). */
static int ed_add(Ed *ed, HemSkEntity e, int from, int from2, int key) {
    e.id = ed_mint(ed);
    e.origin_op = (int)ed->op;
    e.origin_op_id = ed->c.op_id;
    e.origin_from = from >= 0 ? ed->w.ent[from].id : 0;
    e.origin_from2 = from2 >= 0 ? ed->w.ent[from2].id : 0;
    e.origin_key = key;
    if (e.kind == HEM_SK_POINT) {
        snprintf(e.name, sizeof e.name, "P%d", ++ed->next_p);
    } else {
        snprintf(e.name, sizeof e.name, "E%d", ++ed->next_e);
    }
    const int i = hem_sketch_add_entity(&ed->w, &e);
    if (i < 0 || grow_flags(&ed->ef, &ed->cap_ef, ed->w.n_ent + 1) != 0) {
        ed->failed = 1;
        return -1;
    }
    ed->ef[i] |= EF_NEW;
    return i;
}

static HemSkEntity blank(HemSkKind k) {
    HemSkEntity e;
    memset(&e, 0, sizeof e);
    e.kind = k;
    e.p[0] = e.p[1] = e.p[2] = -1;
    return e;
}

static int ed_point(Ed *ed, const double q[2], int from, int key) {
    HemSkEntity e = blank(HEM_SK_POINT);
    e.at[0] = q[0];
    e.at[1] = q[1];
    return ed_add(ed, e, from, -1, key);
}

static int ed_line(Ed *ed, int p0, int p1, int from, int from2, int key) {
    HemSkEntity e = blank(HEM_SK_LINE);
    e.p[0] = p0;
    e.p[1] = p1;
    return ed_add(ed, e, from, from2, key);
}

static int ed_arc(Ed *ed, int c, int a, int b, int from, int from2, int key) {
    HemSkEntity e = blank(HEM_SK_ARC);
    e.p[0] = c;
    e.p[1] = a;
    e.p[2] = b;
    return ed_add(ed, e, from, from2, key);
}

static int is_dimension(HemSkCon k) {
    return k >= HEM_SKC_DISTANCE;
}

/* A constraint made by this operation; sense and ends from the current geometry. */
static int ed_con(Ed *ed, HemSkCon kind, int a, int b, int c, double value) {
    const int i = hem_sketch_constrain(&ed->w, kind, a, b, c, value);
    if (i < 0 || grow_flags(&ed->cf, &ed->cap_cf, ed->w.n_con + 1) != 0) {
        ed->failed = 1;
        return -1;
    }
    HemSkConstraint *k = &ed->w.con[i];
    k->id = ed_mint(ed);
    if (is_dimension(kind)) {
        snprintf(k->name, sizeof k->name, "D%d", ++ed->next_d);
    } else {
        snprintf(k->name, sizeof k->name, "K%d", ++ed->next_k);
    }
    ed->cf[i] = 1;
    return i;
}

/* A copy of an existing constraint with new references (sense and ends re-derived). */
static int ed_con_copy(Ed *ed, const HemSkConstraint *src, int a, int b, int c, double value) {
    HemSkConstraint k = *src;
    k.a = a;
    k.b = b;
    k.c = c;
    k.value = value;
    k.id = ed_mint(ed);
    if (is_dimension(k.kind)) {
        snprintf(k.name, sizeof k.name, "D%d", ++ed->next_d);
    } else {
        snprintf(k.name, sizeof k.name, "K%d", ++ed->next_k);
    }
    const int i = hem_sketch_add_constraint(&ed->w, &k);
    if (i < 0 || grow_flags(&ed->cf, &ed->cap_cf, ed->w.n_con + 1) != 0) {
        ed->failed = 1;
        return -1;
    }
    if (k.kind != HEM_SKC_FIX) {
        hem_sketch_orient(&ed->w, i);
    }
    ed->cf[i] = 1;
    return i;
}

static void ed_remove(Ed *ed, int e) {
    ed->ef[e] |= EF_GONE;
    /* the points it used go too unless something else keeps them */
    const HemSkEntity *x = &ed->w.ent[e];
    if (x->kind == HEM_SK_SPLINE) {
        for (int k = 0; k < x->n; ++k) {
            ed->ef[x->ctrl[k]] |= EF_ORPHAN;
        }
    } else if (x->kind != HEM_SK_POINT) {
        for (int k = 0; k < 3; ++k) {
            if (x->p[k] >= 0) {
                ed->ef[x->p[k]] |= EF_ORPHAN;
            }
        }
    }
}

static int uses_point(const HemSkEntity *x, int p) {
    if (x->kind == HEM_SK_SPLINE) {
        for (int k = 0; k < x->n; ++k) {
            if (x->ctrl[k] == p) {
                return 1;
            }
        }
        return 0;
    }
    if (x->kind == HEM_SK_POINT) {
        return 0;
    }
    return x->p[0] == p || x->p[1] == p || x->p[2] == p;
}

/* How many live curves use point p (other than `except`). */
static int point_users(const Ed *ed, int p, int except) {
    int n = 0;
    for (int i = 0; i < ed->w.n_ent; ++i) {
        if (i != except && !(ed->ef[i] & EF_GONE) && uses_point(&ed->w.ent[i], p)) {
            ++n;
        }
    }
    return n;
}

static void add_dropped(Ed *ed, const HemSkConstraint *k, HemSkDropReason why) {
    HemSkEditReport *r = ed->rep;
    HemSkDropped *nd = (HemSkDropped *)realloc(r->dropped, (size_t)(r->n_dropped + 1) * sizeof *nd);
    if (!nd) {
        ed->failed = 1;
        return;
    }
    r->dropped = nd;
    HemSkDropped *d = &r->dropped[r->n_dropped++];
    memset(d, 0, sizeof *d);
    d->id = k->id;
    memcpy(d->name, k->name, sizeof d->name);
    d->kind = k->kind;
    d->reason = why;
}

/* Remove the constraints flagged for dropping from sk (indices i where drop[i]). */
static void compact_cons(HemSketch *sk, const char *drop) {
    int m = 0;
    for (int i = 0; i < sk->n_con; ++i) {
        if (!drop[i]) {
            sk->con[m++] = sk->con[i];
        }
    }
    sk->n_con = m;
}

static int ed_commit(Ed *ed, HemSketch *s) {
    if (ed->failed) {
        ed_fail(ed, "out of memory");
        ed_abort(ed);
        return -1;
    }
    HemSketch *w = &ed->w;
    /* points the operation detached go when nothing uses them */
    for (int i = 0; i < w->n_ent; ++i) {
        if ((ed->ef[i] & EF_ORPHAN) && !(ed->ef[i] & EF_GONE) && w->ent[i].kind == HEM_SK_POINT &&
            point_users(ed, i, -1) == 0) {
            ed->ef[i] |= EF_GONE;
        }
    }
    /* constraints on removed entities */
    char *drop = (char *)calloc((size_t)w->n_con + 1, 1);
    int *map = (int *)malloc((size_t)w->n_ent * sizeof(int) + sizeof(int));
    if (!drop || !map) {
        free(drop);
        free(map);
        ed_fail(ed, "out of memory");
        ed_abort(ed);
        return -1;
    }
    for (int i = 0; i < w->n_con; ++i) {
        const HemSkConstraint *k = &w->con[i];
        const int refs[3] = {k->a, k->b, k->c};
        for (int j = 0; j < 3; ++j) {
            if (refs[j] >= 0 && refs[j] < w->n_ent && (ed->ef[refs[j]] & EF_GONE)) {
                drop[i] = 1;
            }
        }
        if (i < ed->n_con0 && drop[i]) {
            add_dropped(ed, k, HEM_SK_DROP_REMOVED);
        }
    }
    /* compact the entities */
    int m = 0;
    for (int i = 0; i < w->n_ent; ++i) {
        if (ed->ef[i] & EF_GONE) {
            map[i] = -1;
            if (i < ed->n_ent0) {
                push_id(&ed->rep->removed, &ed->rep->n_removed, w->ent[i].id, &ed->failed);
            }
            free(w->ent[i].ctrl);
            free(w->ent[i].w);
            free(w->ent[i].knots);
        } else {
            map[i] = m;
            if (ed->ef[i] & EF_NEW) {
                push_id(&ed->rep->created, &ed->rep->n_created, w->ent[i].id, &ed->failed);
            }
            w->ent[m++] = w->ent[i];
        }
    }
    w->n_ent = m;
    for (int i = 0; i < w->n_ent; ++i) {
        HemSkEntity *x = &w->ent[i];
        if (x->kind == HEM_SK_SPLINE) {
            for (int k = 0; k < x->n; ++k) {
                x->ctrl[k] = map[x->ctrl[k]];
            }
        } else {
            for (int k = 0; k < 3; ++k) {
                x->p[k] = x->p[k] >= 0 ? map[x->p[k]] : -1;
            }
        }
    }
    for (int i = 0; i < w->n_con; ++i) {
        HemSkConstraint *k = &w->con[i];
        if (drop[i]) {
            continue;
        }
        k->a = k->a >= 0 ? map[k->a] : -1;
        k->b = k->b >= 0 ? map[k->b] : -1;
        k->c = k->c >= 0 ? map[k->c] : -1;
    }
    free(map);
    /* the kinds a constraint needs */
    char why[200];
    for (int i = 0; i < w->n_con; ++i) {
        if (!drop[i] && hem_sketch_check_constraint(w, i, why, sizeof why) != 0) {
            drop[i] = 1;
            if (i < ed->n_con0) {
                add_dropped(ed, &w->con[i], HEM_SK_DROP_INVALID);
            }
        }
    }
    /* keep the original order of the constraints' indices in sync with `held` and cf */
    char *held_new = (char *)calloc((size_t)w->n_con + 1, 1);
    int *orig = (int *)malloc((size_t)w->n_con * sizeof(int) + sizeof(int));
    if (!held_new || !orig) {
        free(held_new);
        free(orig);
        free(drop);
        ed_fail(ed, "out of memory");
        ed_abort(ed);
        return -1;
    }
    {
        int q = 0;
        for (int i = 0; i < w->n_con; ++i) {
            if (!drop[i]) {
                orig[q++] = i;
            }
        }
    }
    compact_cons(w, drop);
    if (hem_sketch_check(w, why, sizeof why) != 0) {
        free(held_new);
        free(orig);
        free(drop);
        ed_fail(ed, "the result would not be well formed: %s", why);
        ed_abort(ed);
        return -1;
    }
    if (hem_sketch_holds(w, ed->c.resolution, ed->c.angular, held_new) != 0) {
        free(held_new);
        free(orig);
        free(drop);
        ed_fail(ed, "out of memory");
        ed_abort(ed);
        return -1;
    }
    /* constraints that held and no longer can; copies that do not hold are not made */
    char *drop2 = (char *)calloc((size_t)w->n_con + 1, 1);
    if (!drop2) {
        free(held_new);
        free(orig);
        free(drop);
        ed_fail(ed, "out of memory");
        ed_abort(ed);
        return -1;
    }
    for (int i = 0; i < w->n_con; ++i) {
        if (held_new[i]) {
            continue;
        }
        const int o = orig[i];
        if (o < ed->n_con0) {
            if (ed->held[o]) {
                drop2[i] = 1;
                add_dropped(ed, &w->con[i], HEM_SK_DROP_BROKEN);
            }
        } else {
            drop2[i] = 1;
        }
    }
    for (int i = 0; i < w->n_con; ++i) {
        if (!drop2[i] && orig[i] >= ed->n_con0) {
            push_id(&ed->rep->created_con, &ed->rep->n_created_con, w->con[i].id, &ed->failed);
        }
    }
    compact_cons(w, drop2);
    free(drop2);
    free(held_new);
    free(orig);
    free(drop);
    if (ed->failed) {
        ed_fail(ed, "out of memory");
        ed_abort(ed);
        return -1;
    }
    hem_sketch_free(s);
    *s = *w;
    memset(w, 0, sizeof *w);
    free(ed->held);
    free(ed->ef);
    free(ed->cf);
    if (ed->rep == &ed->local) {
        hem_sk_edit_report_free(&ed->local);
    }
    return 0;
}

static int ed_refuse(Ed *ed, const char *fmt, ...) {
    if (ed->rep && !ed->rep->message[0]) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(ed->rep->message, sizeof ed->rep->message, fmt, ap);
        va_end(ap);
    }
    ed_abort(ed);
    return -1;
}

static int valid_ent(const HemSketch *s, int e) {
    return e >= 0 && e < s->n_ent;
}

/* ------------------------------------------------------------------ intersections */

typedef struct Hit {
    double t;  /* on the curve being edited */
    double tb; /* on the other curve */
    int other; /* entity */
    double q[2];
} Hit;

typedef struct Hits {
    Hit *h;
    int n, cap;
} Hits;

static void hits_push(Ed *ed, Hits *hs, Hit h) {
    if (hs->n == hs->cap) {
        const int nc = hs->cap ? 2 * hs->cap : 16;
        Hit *nh = (Hit *)realloc(hs->h, (size_t)nc * sizeof *nh);
        if (!nh) {
            ed->failed = 1;
            return;
        }
        hs->h = nh;
        hs->cap = nc;
    }
    hs->h[hs->n++] = h;
}

static int hit_cmp(const void *a, const void *b) {
    const double x = ((const Hit *)a)->t, y = ((const Hit *)b)->t;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* Where curve c (of entity `ent`, or a probe when ent < 0) meets the other live curves. */
static void collect_hits(Ed *ed, int ent, const HemCurve2 *c, Hits *hs) {
    const double tol = ed->c.resolution;
    for (int j = 0; j < ed->w.n_ent; ++j) {
        if (j == ent || (ed->ef[j] & EF_GONE) || !is_curve_kind(ed->w.ent[j].kind)) {
            continue;
        }
        HemCurve2 o;
        if (hem_sketch_curve(&ed->w, j, &o) != 0) {
            continue;
        }
        double ta[32], tb[32];
        int n = hem_curve2_intersect(c, &o, tol, ta, tb, 32);
        if (n < 0) {
            n = 2; /* an overlap: its two ends */
        }
        for (int k = 0; k < n; ++k) {
            Hit h;
            h.t = ta[k];
            h.tb = tb[k];
            h.other = j;
            hem_curve2_point(c, ta[k], h.q);
            hits_push(ed, hs, h);
        }
        hem_curve2_free(&o);
    }
    if (hs->n > 1) {
        qsort(hs->h, (size_t)hs->n, sizeof(Hit), hit_cmp);
    }
}

/* The point entity a cut end at q lands on: the cutting curve's end point when q is there,
 * otherwise a new point (origin from `ent`, key) constrained onto the cutting curve. */
static int cut_point(Ed *ed, int ent, int cutter, const double q[2], int key) {
    const double tol = ed->c.resolution;
    if (cutter >= 0) {
        for (int e = 0; e < 2; ++e) {
            const int p = end_pt(&ed->w, cutter, e);
            if (p >= 0 && dist2(ptx(&ed->w, p), q) <= tol) {
                return p;
            }
        }
        if (ed->w.ent[cutter].kind == HEM_SK_LINE) {
            for (int e = 0; e < 2; ++e) {
                const int p = ed->w.ent[cutter].p[e];
                if (dist2(ptx(&ed->w, p), q) <= tol) {
                    return p;
                }
            }
        }
    }
    const int p = ed_point(ed, q, ent, key);
    if (p >= 0 && cutter >= 0) {
        ed_con(ed, HEM_SKC_POINT_ON, p, cutter, -1, 0.0);
    }
    return p;
}

/* Move end `end` of entity e to q, landing on `cutter`: the end point itself moves when only
 * e uses it and the cut is not on the cutter's own end point; otherwise e gets that point. */
static void place_end(Ed *ed, int e, int end, const double q[2], int cutter) {
    const int old = end_pt(&ed->w, e, end);
    const double tol = ed->c.resolution;
    if (cutter >= 0) {
        for (int k = 0; k < 2; ++k) {
            const int p = end_pt(&ed->w, cutter, k);
            if (p >= 0 && dist2(ptx(&ed->w, p), q) <= tol) {
                set_end_pt(&ed->w, e, end, p);
                ed->ef[old] |= EF_ORPHAN;
                return;
            }
        }
    }
    if (point_users(ed, old, e) == 0) {
        ed->w.ent[old].at[0] = q[0];
        ed->w.ent[old].at[1] = q[1];
        if (cutter >= 0) {
            ed_con(ed, HEM_SKC_POINT_ON, old, cutter, -1, 0.0);
        }
        return;
    }
    const int p = cut_point(ed, e, cutter, q, 0);
    set_end_pt(&ed->w, e, end, p);
}

/* Replace spline e's definition by the piece n, its first and last control points being
 * entities first and last; inner control points are new points. */
static int spline_set(Ed *ed, int e, const HemNurbs *n, int first, int last, int key) {
    int *ctrl = (int *)malloc((size_t)n->n * sizeof(int));
    double *w = (double *)malloc((size_t)n->n * sizeof(double));
    double *kn = (double *)malloc((size_t)(n->n + n->degree + 1) * sizeof(double));
    if (!ctrl || !w || !kn) {
        free(ctrl);
        free(w);
        free(kn);
        ed->failed = 1;
        return -1;
    }
    const int from = e;
    HemSkEntity *x = &ed->w.ent[e];
    for (int k = 0; k < x->n; ++k) {
        ed->ef[x->ctrl[k]] |= EF_ORPHAN;
    }
    ctrl[0] = first;
    ctrl[n->n - 1] = last;
    for (int k = 1; k < n->n - 1; ++k) {
        ctrl[k] = ed_point(ed, &n->ctrl[2 * k], from, key);
    }
    x = &ed->w.ent[e]; /* the array may have moved */
    for (int k = 0; k < n->n; ++k) {
        w[k] = n->w[k];
    }
    memcpy(kn, n->knots, (size_t)(n->n + n->degree + 1) * sizeof(double));
    free(x->ctrl);
    free(x->w);
    free(x->knots);
    x->ctrl = ctrl;
    x->w = w;
    x->knots = kn;
    x->n = n->n;
    x->degree = n->degree;
    return 0;
}

/* A new spline entity from piece n with the given end point entities. */
static int spline_new(Ed *ed, const HemNurbs *n, int first, int last, int from, int key) {
    int *ctrl = (int *)malloc((size_t)n->n * sizeof(int));
    if (!ctrl) {
        ed->failed = 1;
        return -1;
    }
    ctrl[0] = first;
    ctrl[n->n - 1] = last;
    for (int k = 1; k < n->n - 1; ++k) {
        ctrl[k] = ed_point(ed, &n->ctrl[2 * k], from, key);
    }
    HemSkEntity e = blank(HEM_SK_SPLINE);
    e.degree = n->degree;
    e.n = n->n;
    e.ctrl = ctrl;
    e.w = n->w;
    e.knots = n->knots;
    const int i = ed_add(ed, e, from, -1, key);
    free(ctrl);
    return i;
}

/* ------------------------------------------------------------------ trim */

int hem_sketch_trim(HemSketch *s, const HemSkEditCtx *ctx, int ent, double t,
                    HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_TRIM, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    if (!valid_ent(&ed.w, ent) || ed.w.ent[ent].kind == HEM_SK_POINT) {
        return ed_refuse(&ed, "trim needs a curve");
    }
    const HemSkKind kind = ed.w.ent[ent].kind;
    char nm[HEM_SK_NAME_MAX];
    memcpy(nm, ed.w.ent[ent].name, sizeof nm);
    if (kind == HEM_SK_ELLIPSE) {
        return ed_refuse(&ed,
                         "%s: an ellipse cannot be trimmed (elliptic arcs are not sketch "
                         "entities yet)",
                         nm);
    }
    HemCurve2 c;
    if (hem_sketch_curve(&ed.w, ent, &c) != 0) {
        return ed_refuse(&ed, "%s: no curve", nm);
    }
    double t0, t1;
    hem_curve2_domain(&c, &t0, &t1);
    const double tol = ed.c.resolution;
    Hits hs = {NULL, 0, 0};
    collect_hits(&ed, ent, &c, &hs);
    /* cuts at the curve's own ends do not split it */
    const int closed = kind == HEM_SK_CIRCLE;
    double ps[2], pe[2];
    hem_curve2_point(&c, t0, ps);
    hem_curve2_point(&c, t1, pe);
    int m = 0;
    for (int i = 0; i < hs.n; ++i) {
        if (!closed && (dist2(hs.h[i].q, ps) <= tol || dist2(hs.h[i].q, pe) <= tol)) {
            continue;
        }
        /* the same place met by several curves counts once (the first) */
        if (m > 0 && dist2(hs.h[i].q, hs.h[m - 1].q) <= tol) {
            continue;
        }
        hs.h[m++] = hs.h[i];
    }
    hs.n = m;
    if (closed && hs.n > 1 && dist2(hs.h[0].q, hs.h[hs.n - 1].q) <= tol) {
        --hs.n; /* the seam */
    }
    int lo = -1, hi = -1;
    for (int i = 0; i < hs.n; ++i) {
        if (hs.h[i].t < t) {
            lo = i;
        } else if (hs.h[i].t > t && hi < 0) {
            hi = i;
        }
    }
    int rc = 0;
    if (closed) {
        if (hs.n < 2) {
            ed_remove(&ed, ent);
        } else {
            if (lo < 0) {
                lo = hs.n - 1;
            }
            if (hi < 0) {
                hi = 0;
            }
            /* the circle becomes the arc from the cut after t round to the cut before it */
            const Hit H = hs.h[hi], L = hs.h[lo];
            const int a = cut_point(&ed, ent, H.other, H.q, 0);
            const int b = cut_point(&ed, ent, L.other, L.q, 0);
            HemSkEntity *x = &ed.w.ent[ent];
            x->kind = HEM_SK_ARC;
            x->p[1] = a;
            x->p[2] = b;
            x->radius = 0.0;
        }
    } else if (lo < 0 && hi < 0) {
        ed_remove(&ed, ent);
    } else if (lo < 0 || hi < 0) {
        /* one end goes: the rest keeps the entity */
        const Hit H = lo < 0 ? hs.h[hi] : hs.h[lo];
        const int end = lo < 0 ? 0 : 1;
        if (kind == HEM_SK_SPLINE) {
            HemCurve2 piece;
            if (hem_curve2_trim(&c, end ? t0 : H.t, end ? H.t : t1, &piece) != 0) {
                rc = -1;
            } else {
                const int p = cut_point(&ed, ent, H.other, H.q, 0);
                const int keep = end_pt(&ed.w, ent, 1 - end);
                spline_set(&ed, ent, &piece.nurbs, end ? keep : p, end ? p : keep, 0);
                hem_curve2_free(&piece);
            }
        } else {
            place_end(&ed, ent, end, H.q, H.other);
        }
    } else {
        /* the middle goes: [t0, lo] keeps the entity, [hi, t1] is new */
        const Hit L = hs.h[lo], H = hs.h[hi];
        const int pl = cut_point(&ed, ent, L.other, L.q, 0);
        const int ph = cut_point(&ed, ent, H.other, H.q, 1);
        if (kind == HEM_SK_LINE) {
            const int p1 = ed.w.ent[ent].p[1];
            ed.w.ent[ent].p[1] = pl;
            ed_line(&ed, ph, p1, ent, -1, 1);
        } else if (kind == HEM_SK_ARC) {
            const int cc = ed.w.ent[ent].p[0], p2 = ed.w.ent[ent].p[2];
            ed.w.ent[ent].p[2] = pl;
            ed_arc(&ed, cc, ph, p2, ent, -1, 1);
        } else {
            HemCurve2 left, right;
            if (hem_curve2_trim(&c, t0, L.t, &left) != 0) {
                rc = -1;
            } else if (hem_curve2_trim(&c, H.t, t1, &right) != 0) {
                hem_curve2_free(&left);
                rc = -1;
            } else {
                const int first = end_pt(&ed.w, ent, 0), last = end_pt(&ed.w, ent, 1);
                spline_set(&ed, ent, &left.nurbs, first, pl, 0);
                spline_new(&ed, &right.nurbs, ph, last, ent, 1);
                hem_curve2_free(&left);
                hem_curve2_free(&right);
            }
        }
    }
    free(hs.h);
    hem_curve2_free(&c);
    if (rc != 0) {
        return ed_refuse(&ed, "%s: the spline could not be cut", nm);
    }
    return ed_commit(&ed, s);
}

/* ------------------------------------------------------------------ extend */

static double sketch_extent(const HemSketch *s) {
    double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
    for (int i = 0; i < s->n_ent; ++i) {
        HemCurve2 c;
        double a[2], b[2];
        if (s->ent[i].kind == HEM_SK_POINT) {
            a[0] = b[0] = s->ent[i].at[0];
            a[1] = b[1] = s->ent[i].at[1];
        } else if (hem_sketch_curve(s, i, &c) == 0) {
            hem_curve2_box(&c, a, b);
            hem_curve2_free(&c);
        } else {
            continue;
        }
        for (int k = 0; k < 2; ++k) {
            lo[k] = fmin(lo[k], a[k]);
            hi[k] = fmax(hi[k], b[k]);
        }
    }
    const double d = hypot(hi[0] - lo[0], hi[1] - lo[1]);
    return isfinite(d) ? d : 0.0;
}

int hem_sketch_extend(HemSketch *s, const HemSkEditCtx *ctx, int ent, int end,
                      HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_EXTEND, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    if (!valid_ent(&ed.w, ent) ||
        (ed.w.ent[ent].kind != HEM_SK_LINE && ed.w.ent[ent].kind != HEM_SK_ARC)) {
        return ed_refuse(&ed, "extend needs a line or an arc");
    }
    if (end != 0 && end != 1) {
        return ed_refuse(&ed, "the end to extend is 0 (start) or 1 (end)");
    }
    char nm[HEM_SK_NAME_MAX];
    memcpy(nm, ed.w.ent[ent].name, sizeof nm);
    const double tol = ed.c.resolution;
    HemCurve2 probe;
    double from[2], other[2];
    memcpy(from, ptx(&ed.w, end_pt(&ed.w, ent, end)), sizeof from);
    memcpy(other, ptx(&ed.w, end_pt(&ed.w, ent, 1 - end)), sizeof other);
    double a0 = 0.0, a1 = 0.0, r = 0.0;
    if (ed.w.ent[ent].kind == HEM_SK_LINE) {
        double dir[2] = {from[0] - other[0], from[1] - other[1]};
        unit2(dir);
        const double reach = 4.0 * sketch_extent(&ed.w) + 1.0;
        const double to[2] = {from[0] + reach * dir[0], from[1] + reach * dir[1]};
        probe = hem_curve2_line(from, to);
    } else {
        /* the rest of the circle, from the end round to the start */
        arc_angles(&ed.w, ent, &a0, &a1, &r);
        probe = hem_curve2_arc(ptx(&ed.w, ed.w.ent[ent].p[0]), r, a1, a0 + TWO_PI);
    }
    Hits hs = {NULL, 0, 0};
    collect_hits(&ed, ent, &probe, &hs);
    /* lines and an arc's end: the first curve met; an arc's start (going back): the last */
    const int want_last = ed.w.ent[ent].kind == HEM_SK_ARC && end == 0;
    int pick = -1;
    for (int i = 0; i < hs.n; ++i) {
        if (dist2(hs.h[i].q, from) <= tol || dist2(hs.h[i].q, other) <= tol) {
            continue;
        }
        pick = i;
        if (!want_last) {
            break;
        }
    }
    if (pick < 0) {
        free(hs.h);
        hem_curve2_free(&probe);
        return ed_refuse(&ed, "%s meets no other curve beyond its %s", nm, end ? "end" : "start");
    }
    const Hit H = hs.h[pick];
    free(hs.h);
    hem_curve2_free(&probe);
    place_end(&ed, ent, end, H.q, H.other);
    return ed_commit(&ed, s);
}

/* ------------------------------------------------------------------ split */

int hem_sketch_split(HemSketch *s, const HemSkEditCtx *ctx, int ent, double t,
                     HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_SPLIT, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    if (!valid_ent(&ed.w, ent) || ed.w.ent[ent].kind == HEM_SK_POINT) {
        return ed_refuse(&ed, "split needs a curve");
    }
    const HemSkKind kind = ed.w.ent[ent].kind;
    char nm[HEM_SK_NAME_MAX];
    memcpy(nm, ed.w.ent[ent].name, sizeof nm);
    if (kind == HEM_SK_CIRCLE || kind == HEM_SK_ELLIPSE) {
        return ed_refuse(&ed, "%s: a closed curve has no ends to split between; trim it", nm);
    }
    HemCurve2 c;
    if (hem_sketch_curve(&ed.w, ent, &c) != 0) {
        return ed_refuse(&ed, "%s: no curve", nm);
    }
    double t0, t1, q[2], qs[2], qe[2];
    hem_curve2_domain(&c, &t0, &t1);
    hem_curve2_point(&c, t, q);
    hem_curve2_point(&c, t0, qs);
    hem_curve2_point(&c, t1, qe);
    if (!(t > t0 && t < t1) || dist2(q, qs) <= ed.c.resolution || dist2(q, qe) <= ed.c.resolution) {
        hem_curve2_free(&c);
        return ed_refuse(&ed, "%s: the split point must lie strictly inside the curve", nm);
    }
    const int pm = ed_point(&ed, q, ent, 1);
    int nw = -1;
    if (kind == HEM_SK_LINE) {
        const int p1 = ed.w.ent[ent].p[1];
        ed.w.ent[ent].p[1] = pm;
        nw = ed_line(&ed, pm, p1, ent, -1, 1);
    } else if (kind == HEM_SK_ARC) {
        const int cc = ed.w.ent[ent].p[0], p2 = ed.w.ent[ent].p[2];
        ed.w.ent[ent].p[2] = pm;
        nw = ed_arc(&ed, cc, pm, p2, ent, -1, 1);
    } else {
        HemCurve2 left, right;
        if (hem_curve2_split(&c, t, &left, &right) != 0) {
            hem_curve2_free(&c);
            return ed_refuse(&ed, "%s: the spline could not be split", nm);
        }
        const int first = end_pt(&ed.w, ent, 0), last = end_pt(&ed.w, ent, 1);
        spline_set(&ed, ent, &left.nurbs, first, pm, 0);
        nw = spline_new(&ed, &right.nurbs, pm, last, ent, 1);
        hem_curve2_free(&left);
        hem_curve2_free(&right);
    }
    hem_curve2_free(&c);
    if (nw < 0) {
        return ed_refuse(&ed, "out of memory");
    }
    /* tangent and curvature constraints at the far end now belong to the new piece */
    for (int i = 0; i < ed.n_con0; ++i) {
        HemSkConstraint *k = &ed.w.con[i];
        if (k->kind != HEM_SKC_TANGENT && k->kind != HEM_SKC_CURVATURE) {
            continue;
        }
        if (k->a == ent && k->end_a == 1) {
            k->a = nw;
        } else if (k->b == ent && k->end_b == 1) {
            k->b = nw;
        }
    }
    if (kind == HEM_SK_LINE) {
        /* with the shared point, parallel keeps them on one line (collinear would repeat it) */
        ed_con(&ed, HEM_SKC_PARALLEL, ent, nw, -1, 0.0);
    } else if (kind == HEM_SK_SPLINE) {
        ed_con(&ed, HEM_SKC_TANGENT, ent, nw, -1, 0.0);
    }
    return ed_commit(&ed, s);
}

/* ------------------------------------------------------------------ offset */

typedef struct Piece {
    int ent, rev;      /* source entity; runs against its own direction */
    int arc;           /* arc (1) or line (0) */
    double S[2], E[2]; /* offset ends in chain order */
    double c[2], r;    /* arc: centre, offset radius */
    int ps, pe;        /* their point entities */
} Piece;

/* Unit tangent of a piece at its start (at_end 0) or end, along the chain. */
static void piece_tangent(const Piece *p, int at_end, double tan[2]) {
    if (!p->arc) {
        tan[0] = p->E[0] - p->S[0];
        tan[1] = p->E[1] - p->S[1];
        unit2(tan);
        return;
    }
    const double *q = at_end ? p->E : p->S;
    tan[0] = -(q[1] - p->c[1]);
    tan[1] = q[0] - p->c[0];
    unit2(tan);
    if (p->rev) {
        tan[0] = -tan[0];
        tan[1] = -tan[1];
    }
}

/* Intersections of the full extensions (line: infinite line, arc: circle) of two pieces;
 * the one nearest `near`. 0, or -1 when they do not meet. */
static int extended_meet(const Piece *a, const Piece *b, const double near[2], double out[2]) {
    double cand[2][2];
    int nc = 0;
    if (!a->arc && !b->arc) {
        const double da[2] = {a->E[0] - a->S[0], a->E[1] - a->S[1]};
        const double db[2] = {b->E[0] - b->S[0], b->E[1] - b->S[1]};
        const double den = cross2(da, db);
        if (fabs(den) <= 1e-300) {
            return -1;
        }
        const double w[2] = {b->S[0] - a->S[0], b->S[1] - a->S[1]};
        const double u = cross2(w, db) / den;
        cand[0][0] = a->S[0] + u * da[0];
        cand[0][1] = a->S[1] + u * da[1];
        nc = 1;
    } else if (a->arc != b->arc) {
        const Piece *l = a->arc ? b : a, *k = a->arc ? a : b;
        double d[2] = {l->E[0] - l->S[0], l->E[1] - l->S[1]};
        unit2(d);
        const double w[2] = {l->S[0] - k->c[0], l->S[1] - k->c[1]};
        const double bb = dot2(w, d), cc = dot2(w, w) - k->r * k->r;
        const double disc = bb * bb - cc;
        if (disc < 0.0) {
            return -1;
        }
        const double sq = sqrt(disc);
        for (int i = 0; i < 2; ++i) {
            const double u = -bb + (i ? sq : -sq);
            cand[nc][0] = l->S[0] + u * d[0];
            cand[nc][1] = l->S[1] + u * d[1];
            ++nc;
        }
    } else {
        const double dx = b->c[0] - a->c[0], dy = b->c[1] - a->c[1];
        const double dd = hypot(dx, dy);
        if (!(dd > 0.0) || dd > a->r + b->r || dd < fabs(a->r - b->r)) {
            return -1;
        }
        const double x = (dd * dd + a->r * a->r - b->r * b->r) / (2.0 * dd);
        const double h = sqrt(fmax(a->r * a->r - x * x, 0.0));
        for (int i = 0; i < 2; ++i) {
            const double sgn = i ? 1.0 : -1.0;
            cand[nc][0] = a->c[0] + (x * dx - sgn * h * dy) / dd;
            cand[nc][1] = a->c[1] + (x * dy + sgn * h * dx) / dd;
            ++nc;
        }
    }
    int best = 0;
    for (int i = 1; i < nc; ++i) {
        if (dist2(cand[i], near) < dist2(cand[best], near)) {
            best = i;
        }
    }
    out[0] = cand[best][0];
    out[1] = cand[best][1];
    return 0;
}

/* Does q lie on piece p strictly between its current ends? */
static int on_piece(const Piece *p, const double q[2], double tol) {
    if (!p->arc) {
        const double d[2] = {p->E[0] - p->S[0], p->E[1] - p->S[1]};
        const double l2 = dot2(d, d);
        const double w[2] = {q[0] - p->S[0], q[1] - p->S[1]};
        const double u = dot2(w, d) / l2;
        return u * sqrt(l2) > tol && (1.0 - u) * sqrt(l2) > tol;
    }
    const double as = angle_of(p->c, p->S), ae = angle_of(p->c, p->E), aq = angle_of(p->c, q);
    const double sweep = p->rev ? ccw_sweep(ae, as) : ccw_sweep(as, ae);
    const double part = p->rev ? ccw_sweep(aq, as) : ccw_sweep(as, aq);
    return part * p->r > tol && (sweep - part) * p->r > tol;
}

static int piece_alive(const Piece *p, double tol) {
    return dist2(p->S, p->E) > tol;
}

int hem_sketch_offset(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n, double d,
                      HemSkCorner corner, int constrain, HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_OFFSET, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    const double tol = ed.c.resolution;
    if (n < 1 || !ents) {
        return ed_refuse(&ed, "offset needs at least one curve");
    }
    if (!isfinite(d) || !(fabs(d) > tol)) {
        return ed_refuse(&ed, "the offset distance must be finite and larger than the resolution");
    }
    for (int i = 0; i < n; ++i) {
        if (!valid_ent(&ed.w, ents[i])) {
            return ed_refuse(&ed, "offset: entity %d does not exist", ents[i]);
        }
        for (int j = 0; j < i; ++j) {
            if (ents[j] == ents[i]) {
                return ed_refuse(&ed, "offset: %s is given twice", ed.w.ent[ents[i]].name);
            }
        }
        const HemSkKind k = ed.w.ent[ents[i]].kind;
        if (k == HEM_SK_CIRCLE && n == 1) {
            continue;
        }
        if (k != HEM_SK_LINE && k != HEM_SK_ARC) {
            return ed_refuse(&ed,
                             "offset: %s is a %s; a chain is made of lines and arcs (or one "
                             "circle)",
                             ed.w.ent[ents[i]].name, hem_sketch_kind_name(k));
        }
    }
    if (ed.w.ent[ents[0]].kind == HEM_SK_CIRCLE) {
        const HemSkEntity *x = &ed.w.ent[ents[0]];
        if (!(x->radius - d > tol)) {
            return ed_refuse(&ed, "offset: %g m inward is more than the radius of %s", d, x->name);
        }
        HemSkEntity e = blank(HEM_SK_CIRCLE);
        e.p[0] = x->p[0];
        e.radius = x->radius - d;
        ed_add(&ed, e, ents[0], -1, 0);
        return ed_commit(&ed, s);
    }
    /* order the chain */
    Piece *pc = (Piece *)calloc((size_t)n, sizeof(Piece));
    char *used = (char *)calloc((size_t)n, 1);
    if (!pc || !used) {
        ed_fail(&ed, "out of memory");
        free(pc);
        free(used);
        ed_abort(&ed);
        return -1;
    }
#define ENDQ(e, k) ptx(&ed.w, end_pt(&ed.w, (e), (k)))
#define JOINS(e1, k1, e2, k2)                                                                      \
    (end_pt(&ed.w, (e1), (k1)) == end_pt(&ed.w, (e2), (k2)) ||                                     \
     dist2(ENDQ((e1), (k1)), ENDQ((e2), (k2))) <= tol)
    int np = 1, closed = 0;
    pc[0].ent = ents[0];
    pc[0].rev = 0;
    used[0] = 1;
    /* forward from the first curve's end */
    for (;;) {
        const Piece *last = &pc[np - 1];
        const int k_end = last->rev ? 0 : 1;
        int found = -1, found_end = 0, count = 0;
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < 2; ++k) {
                if (ents[i] == last->ent) {
                    continue;
                }
                if (JOINS(last->ent, k_end, ents[i], k)) {
                    ++count;
                    if (!used[i] || i == 0) {
                        found = i;
                        found_end = k;
                    }
                }
            }
        }
        if (count > 1) {
            ed_fail(&ed, "offset: the curves branch at the end of %s; give one chain",
                    ed.w.ent[last->ent].name);
            free(pc);
            free(used);
            ed_abort(&ed);
            return -1;
        }
        if (found < 0) {
            break;
        }
        if (found == 0) {
            closed = np > 1 || n == 1;
            break;
        }
        used[found] = 1;
        pc[np].ent = ents[found];
        pc[np].rev = found_end == 1;
        ++np;
    }
    /* backward from the first curve's start */
    while (!closed) {
        const Piece *first = &pc[0];
        const int k_start = first->rev ? 1 : 0;
        int found = -1, found_end = 0, count = 0;
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < 2; ++k) {
                if (ents[i] == first->ent) {
                    continue;
                }
                if (JOINS(first->ent, k_start, ents[i], k)) {
                    ++count;
                    if (!used[i]) {
                        found = i;
                        found_end = k;
                    }
                }
            }
        }
        if (count > 1) {
            ed_fail(&ed, "offset: the curves branch at the start of %s; give one chain",
                    ed.w.ent[first->ent].name);
            free(pc);
            free(used);
            ed_abort(&ed);
            return -1;
        }
        if (found < 0) {
            break;
        }
        used[found] = 1;
        memmove(&pc[1], &pc[0], (size_t)np * sizeof(Piece));
        pc[0].ent = ents[found];
        pc[0].rev = found_end == 0;
        ++np;
    }
    free(used);
    if (np != n) {
        ed_fail(&ed, "offset: the curves do not form one connected chain");
        free(pc);
        ed_abort(&ed);
        return -1;
    }
    /* offset each piece to the left of the chain */
    for (int i = 0; i < np; ++i) {
        Piece *p = &pc[i];
        const HemSkEntity *x = &ed.w.ent[p->ent];
        const double *A = ENDQ(p->ent, p->rev ? 1 : 0), *B = ENDQ(p->ent, p->rev ? 0 : 1);
        if (x->kind == HEM_SK_LINE) {
            double nrm[2] = {-(B[1] - A[1]), B[0] - A[0]};
            unit2(nrm);
            p->S[0] = A[0] + d * nrm[0];
            p->S[1] = A[1] + d * nrm[1];
            p->E[0] = B[0] + d * nrm[0];
            p->E[1] = B[1] + d * nrm[1];
        } else {
            p->arc = 1;
            const double *cc = ptx(&ed.w, x->p[0]);
            const double r0 = dist2(cc, ptx(&ed.w, x->p[1]));
            p->c[0] = cc[0];
            p->c[1] = cc[1];
            p->r = p->rev ? r0 + d : r0 - d;
            if (!(p->r > tol)) {
                ed_fail(&ed, "offset: %g m is more than the radius of %s on its inside", fabs(d),
                        x->name);
                free(pc);
                ed_abort(&ed);
                return -1;
            }
            const double as = angle_of(cc, A), ae = angle_of(cc, B);
            p->S[0] = cc[0] + p->r * cos(as);
            p->S[1] = cc[1] + p->r * sin(as);
            p->E[0] = cc[0] + p->r * cos(ae);
            p->E[1] = cc[1] + p->r * sin(ae);
        }
    }
    /* the joints */
    const int nj = closed ? np : np - 1;
    int *joint_arc = (int *)calloc((size_t)np + 1, sizeof(int)); /* 1: a corner arc */
    if (!joint_arc) {
        ed_fail(&ed, "out of memory");
        free(pc);
        ed_abort(&ed);
        return -1;
    }
    for (int j = 0; j < nj; ++j) {
        Piece *a = &pc[j], *b = &pc[(j + 1) % np];
        const double *J = ENDQ(a->ent, a->rev ? 0 : 1);
        if (dist2(a->E, b->S) <= tol) {
            b->S[0] = a->E[0];
            b->S[1] = a->E[1];
            continue;
        }
        double ta[2], tb[2];
        piece_tangent(a, 1, ta);
        piece_tangent(b, 0, tb);
        const double turn = cross2(ta, tb);
        if (turn * d < 0.0) {
            /* the pieces part */
            if (corner == HEM_SK_CORNER_ARC) {
                joint_arc[j] = 1;
                continue;
            }
            double X[2];
            if (extended_meet(a, b, J, X) != 0) {
                ed_fail(&ed, "offset: the offsets of %s and %s do not meet when extended",
                        ed.w.ent[a->ent].name, ed.w.ent[b->ent].name);
                free(pc);
                free(joint_arc);
                ed_abort(&ed);
                return -1;
            }
            a->E[0] = b->S[0] = X[0];
            a->E[1] = b->S[1] = X[1];
        } else {
            /* they overlap: cut both back to where they cross */
            double X[2];
            if (extended_meet(a, b, J, X) != 0 || !on_piece(a, X, tol) || !on_piece(b, X, tol)) {
                ed_fail(&ed,
                        "offset: %g m is too large at the corner of %s and %s (the "
                        "offset curves no longer meet)",
                        fabs(d), ed.w.ent[a->ent].name, ed.w.ent[b->ent].name);
                free(pc);
                free(joint_arc);
                ed_abort(&ed);
                return -1;
            }
            a->E[0] = b->S[0] = X[0];
            a->E[1] = b->S[1] = X[1];
        }
    }
    for (int i = 0; i < np; ++i) {
        if (!piece_alive(&pc[i], tol)) {
            const char *nm = ed.w.ent[pc[i].ent].name;
            ed_fail(&ed, "offset: %g m leaves nothing of %s", fabs(d), nm);
            free(pc);
            free(joint_arc);
            ed_abort(&ed);
            return -1;
        }
    }
    /* points: one per joint where the pieces meet, two where a corner arc joins them */
    for (int i = 0; i < np; ++i) {
        pc[i].ps = pc[i].pe = -1;
    }
    for (int j = 0; j < nj; ++j) {
        Piece *a = &pc[j], *b = &pc[(j + 1) % np];
        if (joint_arc[j]) {
            a->pe = ed_point(&ed, a->E, a->ent, 0);
            b->ps = ed_point(&ed, b->S, b->ent, 0);
        } else {
            a->pe = b->ps = ed_point(&ed, a->E, a->ent, 0);
        }
    }
    if (!closed) {
        pc[0].ps = ed_point(&ed, pc[0].S, pc[0].ent, 0);
        pc[np - 1].pe = ed_point(&ed, pc[np - 1].E, pc[np - 1].ent, 0);
    }
    int *made = (int *)malloc((size_t)np * sizeof(int));
    if (!made || ed.failed) {
        ed_fail(&ed, "out of memory");
        free(made);
        free(pc);
        free(joint_arc);
        ed_abort(&ed);
        return -1;
    }
    for (int i = 0; i < np; ++i) {
        Piece *p = &pc[i];
        if (!p->arc) {
            made[i] = ed_line(&ed, p->ps, p->pe, p->ent, -1, 0);
            if (constrain && corner == HEM_SK_CORNER_EXTEND && made[i] >= 0) {
                ed_con(&ed, HEM_SKC_PARALLEL, made[i], p->ent, -1, 0.0);
                ed_con(&ed, HEM_SKC_DISTANCE, made[i], p->ent, -1, fabs(d));
            }
        } else {
            const int cc = ed.w.ent[p->ent].p[0];
            made[i] = p->rev ? ed_arc(&ed, cc, p->pe, p->ps, p->ent, -1, 0)
                             : ed_arc(&ed, cc, p->ps, p->pe, p->ent, -1, 0);
        }
    }
    for (int j = 0; j < nj; ++j) {
        if (!joint_arc[j]) {
            continue;
        }
        Piece *a = &pc[j], *b = &pc[(j + 1) % np];
        const int jp = end_pt(&ed.w, a->ent, a->rev ? 0 : 1);
        const double *J = ptx(&ed.w, jp);
        const double u[2] = {a->E[0] - J[0], a->E[1] - J[1]};
        const double v[2] = {b->S[0] - J[0], b->S[1] - J[1]};
        const int arc = cross2(u, v) > 0.0 ? ed_arc(&ed, jp, a->pe, b->ps, a->ent, b->ent, 1)
                                           : ed_arc(&ed, jp, b->ps, a->pe, a->ent, b->ent, 1);
        if (arc >= 0) {
            ed_con(&ed, HEM_SKC_TANGENT, made[j], arc, -1, 0.0);
            ed_con(&ed, HEM_SKC_TANGENT, arc, made[(j + 1) % np], -1, 0.0);
        }
    }
#undef ENDQ
#undef JOINS
    free(made);
    free(pc);
    free(joint_arc);
    return ed_commit(&ed, s);
}

/* ------------------------------------------------------------------ transforms */

HemSkXform hem_sk_xform_translate(double dx, double dy) {
    HemSkXform x = {{{1.0, 0.0}, {0.0, 1.0}}, {dx, dy}};
    return x;
}

HemSkXform hem_sk_xform_rotate(double cx, double cy, double angle) {
    const double c = cos(angle), s = sin(angle);
    HemSkXform x = {{{c, -s}, {s, c}}, {cx - c * cx + s * cy, cy - s * cx - c * cy}};
    return x;
}

HemSkXform hem_sk_xform_scale(double cx, double cy, double k) {
    HemSkXform x = {{{k, 0.0}, {0.0, k}}, {cx - k * cx, cy - k * cy}};
    return x;
}

HemSkXform hem_sk_xform_mirror(const double a[2], const double b[2]) {
    double u[2] = {b[0] - a[0], b[1] - a[1]};
    unit2(u);
    /* I - 2 n n^T with n the normal: = 2 u u^T - I */
    HemSkXform x;
    x.m[0][0] = 2.0 * u[0] * u[0] - 1.0;
    x.m[0][1] = 2.0 * u[0] * u[1];
    x.m[1][0] = 2.0 * u[0] * u[1];
    x.m[1][1] = 2.0 * u[1] * u[1] - 1.0;
    x.t[0] = a[0] - (x.m[0][0] * a[0] + x.m[0][1] * a[1]);
    x.t[1] = a[1] - (x.m[1][0] * a[0] + x.m[1][1] * a[1]);
    return x;
}

static void xf_apply(const HemSkXform *x, const double p[2], double out[2]) {
    const double X = x->m[0][0] * p[0] + x->m[0][1] * p[1] + x->t[0];
    const double Y = x->m[1][0] * p[0] + x->m[1][1] * p[1] + x->t[1];
    out[0] = X;
    out[1] = Y;
}

/* The scale factor of a similarity (and its handedness), or 0 when it is not one. */
static double xf_scale(const HemSkXform *x, int *reflect) {
    const double a = x->m[0][0], b = x->m[0][1], c = x->m[1][0], dd = x->m[1][1];
    const double det = a * dd - b * c;
    const double k = sqrt(fabs(det));
    *reflect = det < 0.0;
    if (!(k > 0.0) || !isfinite(k)) {
        return 0.0;
    }
    /* columns orthogonal and of equal length */
    const double tolr = 1e-12 * (fabs(a) + fabs(b) + fabs(c) + fabs(dd));
    if (fabs(a * b + c * dd) > tolr || fabs(hypot(a, c) - hypot(b, dd)) > tolr ||
        !isfinite(x->t[0]) || !isfinite(x->t[1])) {
        return 0.0;
    }
    return k;
}

static int is_length_dim(HemSkCon k) {
    return k == HEM_SKC_DISTANCE || k == HEM_SKC_HDISTANCE || k == HEM_SKC_VDISTANCE ||
           k == HEM_SKC_LENGTH || k == HEM_SKC_RADIUS || k == HEM_SKC_DIAMETER ||
           k == HEM_SKC_ARC_LENGTH;
}

/* The selection with the points its curves use: sel[e] = 1. */
static char *selection(Ed *ed, const int *ents, int n) {
    char *sel = (char *)calloc((size_t)ed->w.n_ent + 1, 1);
    if (!sel) {
        return NULL;
    }
    for (int i = 0; i < n; ++i) {
        const HemSkEntity *x = &ed->w.ent[ents[i]];
        sel[ents[i]] = 1;
        if (x->kind == HEM_SK_SPLINE) {
            for (int k = 0; k < x->n; ++k) {
                sel[x->ctrl[k]] = 1;
            }
        } else if (x->kind != HEM_SK_POINT) {
            for (int k = 0; k < 3; ++k) {
                if (x->p[k] >= 0) {
                    sel[x->p[k]] = 1;
                }
            }
        }
    }
    return sel;
}

static int check_sel(Ed *ed, const int *ents, int n) {
    if (n < 1 || !ents) {
        return ed_fail(ed, "nothing selected");
    }
    for (int i = 0; i < n; ++i) {
        if (!valid_ent(&ed->w, ents[i])) {
            return ed_fail(ed, "entity %d does not exist", ents[i]);
        }
    }
    return 0;
}

int hem_sketch_transform(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n,
                         const HemSkXform *x, HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_TRANSFORM, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    int reflect = 0;
    const double k = x ? xf_scale(x, &reflect) : 0.0;
    if (!(k > 0.0)) {
        return ed_refuse(&ed, "the transform must be a rotation, reflection, uniform scale or "
                              "translation");
    }
    if (check_sel(&ed, ents, n) != 0) {
        ed_abort(&ed);
        return -1;
    }
    char *sel = selection(&ed, ents, n);
    if (!sel) {
        return ed_refuse(&ed, "out of memory");
    }
    for (int i = 0; i < ed.w.n_ent; ++i) {
        if (!sel[i]) {
            continue;
        }
        HemSkEntity *e = &ed.w.ent[i];
        if (e->kind == HEM_SK_POINT) {
            xf_apply(x, e->at, e->at);
        } else if (e->kind == HEM_SK_CIRCLE || e->kind == HEM_SK_ELLIPSE) {
            e->radius *= k;
        } else if (e->kind == HEM_SK_ARC && reflect) {
            const int t = e->p[1];
            e->p[1] = e->p[2];
            e->p[2] = t;
        }
    }
    /* dimensions among the moved entities scale with them; sides and ends are re-read */
    for (int i = 0; i < ed.w.n_con; ++i) {
        HemSkConstraint *c = &ed.w.con[i];
        const int refs[3] = {c->a, c->b, c->c};
        int inside = 1, touch = 0;
        for (int j = 0; j < 3; ++j) {
            if (refs[j] >= 0) {
                inside &= sel[refs[j]];
                touch |= sel[refs[j]];
            }
        }
        if (inside && is_length_dim(c->kind) && c->driving) {
            c->value *= k;
        }
        if (inside && c->kind == HEM_SKC_ANGLE && reflect) {
            c->value = -c->value;
        }
        if (touch && reflect && c->kind != HEM_SKC_FIX) {
            hem_sketch_orient(&ed.w, i);
        }
    }
    free(sel);
    return ed_commit(&ed, s);
}

/* Copy the selection with transform x inside the transaction; map[e] gets each selected
 * entity's copy (or e itself for a point the transform leaves in place). Constraints among
 * the selection are copied (with_cons) and kept where they hold. */
static int copy_into(Ed *ed, const int *ents, int n, const HemSkXform *x, int key, int with_cons,
                     int **map_out) {
    int reflect = 0;
    const double k = xf_scale(x, &reflect);
    const int n0 = ed->w.n_ent;
    char *sel = selection(ed, ents, n);
    int *map = (int *)malloc((size_t)n0 * sizeof(int) + sizeof(int));
    if (!sel || !map) {
        free(sel);
        free(map);
        ed->failed = 1;
        return -1;
    }
    for (int i = 0; i < n0; ++i) {
        map[i] = -1;
    }
    /* points first */
    for (int i = 0; i < n0; ++i) {
        if (!sel[i] || ed->w.ent[i].kind != HEM_SK_POINT) {
            continue;
        }
        double q[2];
        xf_apply(x, ed->w.ent[i].at, q);
        if (dist2(q, ed->w.ent[i].at) <= ed->c.resolution) {
            map[i] = i;
        } else {
            HemSkEntity e = ed->w.ent[i];
            e.at[0] = q[0];
            e.at[1] = q[1];
            map[i] = ed_add(ed, e, i, -1, key);
        }
    }
    for (int i = 0; i < n0; ++i) {
        if (!sel[i] || ed->w.ent[i].kind == HEM_SK_POINT) {
            continue;
        }
        HemSkEntity e = ed->w.ent[i];
        if (e.kind == HEM_SK_SPLINE) {
            int *ctrl = (int *)malloc((size_t)e.n * sizeof(int));
            if (!ctrl) {
                ed->failed = 1;
                break;
            }
            for (int j = 0; j < e.n; ++j) {
                ctrl[j] = map[e.ctrl[j]];
            }
            e.ctrl = ctrl;
            map[i] = ed_add(ed, e, i, -1, key);
            free(ctrl);
            continue;
        }
        for (int j = 0; j < 3; ++j) {
            e.p[j] = e.p[j] >= 0 ? map[e.p[j]] : -1;
        }
        if (e.kind == HEM_SK_ARC && reflect) {
            const int t = e.p[1];
            e.p[1] = e.p[2];
            e.p[2] = t;
        }
        if (e.kind == HEM_SK_CIRCLE || e.kind == HEM_SK_ELLIPSE) {
            e.radius *= k;
        }
        map[i] = ed_add(ed, e, i, -1, key);
    }
    if (with_cons) {
        const int nc = ed->w.n_con;
        for (int i = 0; i < nc; ++i) {
            const HemSkConstraint c = ed->w.con[i];
            if (i >= ed->n_con0 || c.kind == HEM_SKC_FIX) {
                continue;
            }
            const int refs[3] = {c.a, c.b, c.c};
            int nr[3], any_new = 0, all_in = 1;
            for (int j = 0; j < 3; ++j) {
                nr[j] = refs[j];
                if (refs[j] >= 0 && refs[j] < n0 && map[refs[j]] >= 0) {
                    nr[j] = map[refs[j]];
                    any_new |= nr[j] != refs[j];
                } else if (refs[j] >= 0) {
                    all_in = 0;
                }
            }
            if (!any_new) {
                continue;
            }
            double v = c.value;
            if (all_in && is_length_dim(c.kind)) {
                v *= k;
            }
            if (c.kind == HEM_SKC_ANGLE && reflect) {
                v = -v;
            }
            const int ci = ed_con_copy(ed, &c, nr[0], nr[1], nr[2], v);
            /* horizontal and vertical distances keep their size when the copy is turned
             * end for end */
            if (ci >= 0 && (c.kind == HEM_SKC_HDISTANCE || c.kind == HEM_SKC_VDISTANCE)) {
                const int ax = c.kind == HEM_SKC_HDISTANCE ? 0 : 1;
                const double meas = ptx(&ed->w, nr[1])[ax] - ptx(&ed->w, nr[0])[ax];
                if (fabs(fabs(meas) - fabs(v)) <= ed->c.resolution) {
                    ed->w.con[ci].value = meas;
                }
            }
        }
    }
    free(sel);
    *map_out = map;
    return 0;
}

int hem_sketch_copy_xform(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n,
                          const HemSkXform *x, HemSkOp op, int key, HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, op, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    int reflect = 0;
    if (!x || !(xf_scale(x, &reflect) > 0.0)) {
        return ed_refuse(&ed, "the transform must be a rotation, reflection, uniform scale or "
                              "translation");
    }
    if (check_sel(&ed, ents, n) != 0) {
        ed_abort(&ed);
        return -1;
    }
    int *map = NULL;
    if (copy_into(&ed, ents, n, x, key, 1, &map) != 0) {
        return ed_refuse(&ed, "out of memory");
    }
    free(map);
    return ed_commit(&ed, s);
}

int hem_sketch_mirror(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n, int axis,
                      int symmetric, HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_MIRROR, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    if (!valid_ent(&ed.w, axis) || ed.w.ent[axis].kind != HEM_SK_LINE) {
        return ed_refuse(&ed, "mirror needs a line as its axis");
    }
    if (check_sel(&ed, ents, n) != 0) {
        ed_abort(&ed);
        return -1;
    }
    for (int i = 0; i < n; ++i) {
        if (ents[i] == axis) {
            return ed_refuse(&ed, "the mirror axis %s cannot be mirrored", ed.w.ent[axis].name);
        }
    }
    const HemSkXform x =
        hem_sk_xform_mirror(ptx(&ed.w, ed.w.ent[axis].p[0]), ptx(&ed.w, ed.w.ent[axis].p[1]));
    const int n0 = ed.w.n_ent;
    int *map = NULL;
    /* with symmetric constraints the copy follows the original, so no constraints are copied */
    if (copy_into(&ed, ents, n, &x, 0, !symmetric, &map) != 0) {
        return ed_refuse(&ed, "out of memory");
    }
    if (symmetric) {
        for (int i = 0; i < n0; ++i) {
            if (map[i] < 0 || map[i] == i) {
                continue;
            }
            const HemSkKind kd = ed.w.ent[i].kind;
            if (kd == HEM_SK_POINT) {
                ed_con(&ed, HEM_SKC_SYMMETRIC, i, map[i], axis, 0.0);
            } else if (kd == HEM_SK_CIRCLE) {
                ed_con(&ed, HEM_SKC_EQUAL, i, map[i], -1, 0.0);
            }
        }
    }
    free(map);
    return ed_commit(&ed, s);
}

int hem_sketch_linear_pattern(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n,
                              double dx, double dy, int count, HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_LINEAR_PATTERN, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    if (count < 2 || count > 10000) {
        return ed_refuse(&ed, "a pattern has 2 to 10000 instances");
    }
    if (!isfinite(dx) || !isfinite(dy) || !(hypot(dx, dy) > ed.c.resolution)) {
        return ed_refuse(&ed, "the pattern step must be finite and longer than the resolution");
    }
    if (check_sel(&ed, ents, n) != 0) {
        ed_abort(&ed);
        return -1;
    }
    for (int k = 1; k < count && !ed.failed; ++k) {
        const HemSkXform x = hem_sk_xform_translate(k * dx, k * dy);
        int *map = NULL;
        if (copy_into(&ed, ents, n, &x, k, 1, &map) == 0) {
            free(map);
        }
    }
    return ed_commit(&ed, s);
}

int hem_sketch_circular_pattern(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n,
                                double cx, double cy, double step, int count,
                                HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_CIRCULAR_PATTERN, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    if (count < 2 || count > 10000) {
        return ed_refuse(&ed, "a pattern has 2 to 10000 instances");
    }
    if (!isfinite(step) || !(fabs(step) > ed.c.angular) || !isfinite(cx) || !isfinite(cy)) {
        return ed_refuse(&ed, "the pattern angle must be finite and not zero");
    }
    if (check_sel(&ed, ents, n) != 0) {
        ed_abort(&ed);
        return -1;
    }
    for (int k = 1; k < count && !ed.failed; ++k) {
        const HemSkXform x = hem_sk_xform_rotate(cx, cy, k * step);
        int *map = NULL;
        if (copy_into(&ed, ents, n, &x, k, 1, &map) == 0) {
            free(map);
        }
    }
    return ed_commit(&ed, s);
}

/* ------------------------------------------------------------------ fillet and chamfer */

typedef struct Corner {
    int end_a, end_b; /* which end of a and b is at the corner */
    double P[2];
} Corner;

static int find_corner(Ed *ed, int a, int b, Corner *k) {
    const double tol = ed->c.resolution;
    for (int ea = 0; ea < 2; ++ea) {
        for (int eb = 0; eb < 2; ++eb) {
            const int pa = end_pt(&ed->w, a, ea), pb = end_pt(&ed->w, b, eb);
            if (pa == pb || dist2(ptx(&ed->w, pa), ptx(&ed->w, pb)) <= tol) {
                k->end_a = ea;
                k->end_b = eb;
                k->P[0] = ptx(&ed->w, pa)[0];
                k->P[1] = ptx(&ed->w, pa)[1];
                return 0;
            }
        }
    }
    return -1;
}

/* Unit tangent at the corner end of a line or arc, pointing into the curve. */
static void into_curve(const HemSketch *s, int e, int end, double u[2]) {
    const HemSkEntity *x = &s->ent[e];
    if (x->kind == HEM_SK_LINE) {
        const double *p = ptx(s, x->p[end]), *q = ptx(s, x->p[1 - end]);
        u[0] = q[0] - p[0];
        u[1] = q[1] - p[1];
    } else {
        const double *c = ptx(s, x->p[0]), *p = ptx(s, x->p[1 + end]);
        const double sg = end == 0 ? 1.0 : -1.0; /* counter-clockwise from the start */
        u[0] = -sg * (p[1] - c[1]);
        u[1] = sg * (p[0] - c[0]);
    }
    unit2(u);
}

/* Does q (on the curve's circle or line) lie on curve e strictly away from its corner end? */
static int on_curve_part(const HemSketch *s, int e, const double q[2], double tol) {
    const HemSkEntity *x = &s->ent[e];
    if (x->kind == HEM_SK_LINE) {
        const double *p0 = ptx(s, x->p[0]), *p1 = ptx(s, x->p[1]);
        const double d[2] = {p1[0] - p0[0], p1[1] - p0[1]}, w[2] = {q[0] - p0[0], q[1] - p0[1]};
        const double l = hypot(d[0], d[1]);
        const double u = dot2(w, d) / l;
        return u > tol && u < l - tol;
    }
    double a0, a1, r;
    arc_angles(s, e, &a0, &a1, &r);
    const double part = ccw_sweep(a0, angle_of(ptx(s, x->p[0]), q));
    return part * r > tol && (a1 - a0 - part) * r > tol;
}

int hem_sketch_fillet(HemSketch *s, const HemSkEditCtx *ctx, int a, int b, double radius,
                      HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_FILLET, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    const double tol = ed.c.resolution;
    if (!valid_ent(&ed.w, a) || !valid_ent(&ed.w, b) || a == b ||
        (ed.w.ent[a].kind != HEM_SK_LINE && ed.w.ent[a].kind != HEM_SK_ARC) ||
        (ed.w.ent[b].kind != HEM_SK_LINE && ed.w.ent[b].kind != HEM_SK_ARC)) {
        return ed_refuse(&ed, "a fillet joins two different lines or arcs");
    }
    if (!isfinite(radius) || !(radius > tol)) {
        return ed_refuse(&ed, "the fillet radius must be positive");
    }
    const char *na = ed.w.ent[a].name, *nb = ed.w.ent[b].name;
    Corner k;
    if (find_corner(&ed, a, b, &k) != 0) {
        return ed_refuse(&ed, "%s and %s do not meet at an end", na, nb);
    }
    double ua[2], ub[2];
    into_curve(&ed.w, a, k.end_a, ua);
    into_curve(&ed.w, b, k.end_b, ub);
    const double turn = cross2(ua, ub);
    if (fabs(turn) <= 1e-12) {
        return ed_refuse(&ed,
                         "%s and %s are tangent (or fold back) at their corner: nothing to "
                         "round",
                         na, nb);
    }
    /* each curve's normal towards the other: the side the fillet centre lies on */
    const double sg = turn > 0.0 ? 1.0 : -1.0;
    const double nA[2] = {-sg * ua[1], sg * ua[0]}, nB[2] = {sg * ub[1], -sg * ub[0]};
    Piece oa, ob;
    memset(&oa, 0, sizeof oa);
    memset(&ob, 0, sizeof ob);
    const int curves[2] = {a, b};
    const double *nrm[2] = {nA, nB}, *dir[2] = {ua, ub};
    Piece *op[2] = {&oa, &ob};
    for (int i = 0; i < 2; ++i) {
        const HemSkEntity *x = &ed.w.ent[curves[i]];
        Piece *p = op[i];
        if (x->kind == HEM_SK_LINE) {
            p->S[0] = k.P[0] + radius * nrm[i][0];
            p->S[1] = k.P[1] + radius * nrm[i][1];
            p->E[0] = p->S[0] + dir[i][0];
            p->E[1] = p->S[1] + dir[i][1];
        } else {
            p->arc = 1;
            const double *c = ptx(&ed.w, x->p[0]);
            p->c[0] = c[0];
            p->c[1] = c[1];
            const double q[2] = {k.P[0] + radius * nrm[i][0], k.P[1] + radius * nrm[i][1]};
            p->r = dist2(c, q);
        }
    }
    double C[2];
    /* the centre: where the two offsets meet, nearest the corner moved into the fillet side */
    const double near[2] = {k.P[0] + radius * (nA[0] + nB[0]), k.P[1] + radius * (nA[1] + nB[1])};
    if (extended_meet(&oa, &ob, near, C) != 0) {
        return ed_refuse(&ed, "a fillet of radius %g m does not fit between %s and %s", radius, na,
                         nb);
    }
    /* the tangent points: the feet of the centre on the curves */
    double T[2][2];
    for (int i = 0; i < 2; ++i) {
        const HemSkEntity *x = &ed.w.ent[curves[i]];
        if (x->kind == HEM_SK_LINE) {
            const double w[2] = {C[0] - k.P[0], C[1] - k.P[1]};
            const double u = dot2(w, dir[i]);
            T[i][0] = k.P[0] + u * dir[i][0];
            T[i][1] = k.P[1] + u * dir[i][1];
        } else {
            const double *c = ptx(&ed.w, x->p[0]);
            const double r = dist2(c, ptx(&ed.w, x->p[1]));
            double v[2] = {C[0] - c[0], C[1] - c[1]};
            unit2(v);
            T[i][0] = c[0] + r * v[0];
            T[i][1] = c[1] + r * v[1];
        }
        if (!on_curve_part(&ed.w, curves[i], T[i], tol)) {
            return ed_refuse(&ed, "a fillet of radius %g m is too large for %s", radius,
                             ed.w.ent[curves[i]].name);
        }
    }
    /* cut both back to the tangent points */
    int te[2];
    const int ends[2] = {k.end_a, k.end_b};
    int own[2];
    for (int i = 0; i < 2; ++i) {
        own[i] = point_users(&ed, end_pt(&ed.w, curves[i], ends[i]), curves[i]) == 0;
    }
    for (int i = 0; i < 2; ++i) {
        const int old = end_pt(&ed.w, curves[i], ends[i]);
        if (own[i]) {
            ed.w.ent[old].at[0] = T[i][0];
            ed.w.ent[old].at[1] = T[i][1];
            te[i] = old;
        } else {
            te[i] = ed_point(&ed, T[i], curves[i], 0);
            set_end_pt(&ed.w, curves[i], ends[i], te[i]);
            ed.ef[old] |= EF_ORPHAN;
        }
    }
    /* the arc ends on the cut ends themselves: a shared point gives the solver the
     * perpendicular-radius form of each tangency (a coincident constraint would leave it the
     * distance form, whose root is double there) */
    const int pc = ed_point(&ed, C, a, 1);
    const double u[2] = {T[0][0] - C[0], T[0][1] - C[1]}, v[2] = {T[1][0] - C[0], T[1][1] - C[1]};
    const int arc = cross2(u, v) > 0.0 ? ed_arc(&ed, pc, te[0], te[1], a, b, 0)
                                       : ed_arc(&ed, pc, te[1], te[0], a, b, 0);
    if (arc >= 0) {
        ed_con(&ed, HEM_SKC_TANGENT, a, arc, -1, 0.0);
        ed_con(&ed, HEM_SKC_TANGENT, b, arc, -1, 0.0);
    }
    return ed_commit(&ed, s);
}

int hem_sketch_chamfer(HemSketch *s, const HemSkEditCtx *ctx, int a, int b, double d1, double d2,
                       HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_CHAMFER, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    const double tol = ed.c.resolution;
    if (!valid_ent(&ed.w, a) || !valid_ent(&ed.w, b) || a == b || ed.w.ent[a].kind != HEM_SK_LINE ||
        ed.w.ent[b].kind != HEM_SK_LINE) {
        return ed_refuse(&ed, "a chamfer joins two different lines");
    }
    if (!isfinite(d1) || !isfinite(d2) || !(d1 > tol) || !(d2 > tol)) {
        return ed_refuse(&ed, "the chamfer distances must be positive");
    }
    Corner k;
    if (find_corner(&ed, a, b, &k) != 0) {
        return ed_refuse(&ed, "%s and %s do not meet at an end", ed.w.ent[a].name,
                         ed.w.ent[b].name);
    }
    double ua[2], ub[2];
    into_curve(&ed.w, a, k.end_a, ua);
    into_curve(&ed.w, b, k.end_b, ub);
    if (fabs(cross2(ua, ub)) <= 1e-12) {
        return ed_refuse(&ed, "%s and %s are collinear at their corner: nothing to cut",
                         ed.w.ent[a].name, ed.w.ent[b].name);
    }
    const int curves[2] = {a, b}, ends[2] = {k.end_a, k.end_b};
    const double dd[2] = {d1, d2}, *dir[2] = {ua, ub};
    double T[2][2];
    for (int i = 0; i < 2; ++i) {
        T[i][0] = k.P[0] + dd[i] * dir[i][0];
        T[i][1] = k.P[1] + dd[i] * dir[i][1];
        if (!on_curve_part(&ed.w, curves[i], T[i], tol)) {
            return ed_refuse(&ed, "a chamfer of %g m does not fit on %s", dd[i],
                             ed.w.ent[curves[i]].name);
        }
    }
    int te[2], own[2];
    for (int i = 0; i < 2; ++i) {
        own[i] = point_users(&ed, end_pt(&ed.w, curves[i], ends[i]), curves[i]) == 0;
    }
    for (int i = 0; i < 2; ++i) {
        const int old = end_pt(&ed.w, curves[i], ends[i]);
        if (own[i]) {
            ed.w.ent[old].at[0] = T[i][0];
            ed.w.ent[old].at[1] = T[i][1];
            te[i] = old;
        } else {
            te[i] = ed_point(&ed, T[i], curves[i], 0);
            set_end_pt(&ed.w, curves[i], ends[i], te[i]);
            ed.ef[old] |= EF_ORPHAN;
        }
    }
    ed_line(&ed, te[0], te[1], a, b, 0);
    return ed_commit(&ed, s);
}

/* ------------------------------------------------------------------ composite builders */

static int finite_xy(const double *p) {
    return p && isfinite(p[0]) && isfinite(p[1]);
}

int hem_sketch_polyline(HemSketch *s, const HemSkEditCtx *ctx, const double *xy, int n, int closed,
                        HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_POLYLINE, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    if (n < 2 || n > 100000 || (closed && n < 3)) {
        return ed_refuse(&ed, "a polyline needs at least 2 points (3 when closed)");
    }
    for (int i = 0; i < n; ++i) {
        if (!finite_xy(&xy[2 * i])) {
            return ed_refuse(&ed, "polyline point %d is not finite", i);
        }
        const int j = (i + 1) % n;
        if ((i + 1 < n || closed) && dist2(&xy[2 * i], &xy[2 * j]) <= ed.c.resolution) {
            return ed_refuse(&ed, "polyline points %d and %d are the same", i, j);
        }
    }
    int *p = (int *)malloc((size_t)n * sizeof(int));
    if (!p) {
        return ed_refuse(&ed, "out of memory");
    }
    for (int i = 0; i < n; ++i) {
        p[i] = ed_point(&ed, &xy[2 * i], -1, i);
    }
    for (int i = 0; i + 1 < n; ++i) {
        ed_line(&ed, p[i], p[i + 1], -1, -1, i);
    }
    if (closed) {
        ed_line(&ed, p[n - 1], p[0], -1, -1, n - 1);
    }
    free(p);
    return ed_commit(&ed, s);
}

int hem_sketch_rectangle(HemSketch *s, const HemSkEditCtx *ctx, HemSkRectMode mode,
                         const double p0[2], const double p1[2], const double p2[2],
                         HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_RECTANGLE, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    const double tol = ed.c.resolution;
    if (!finite_xy(p0) || !finite_xy(p1) || (mode == HEM_SK_RECT_THREE && !finite_xy(p2))) {
        return ed_refuse(&ed, "the rectangle's points must be finite");
    }
    double q[4][2];
    if (mode == HEM_SK_RECT_THREE) {
        double u[2] = {p1[0] - p0[0], p1[1] - p0[1]};
        const double len = hypot(u[0], u[1]);
        unit2(u);
        const double nrm[2] = {-u[1], u[0]};
        const double h = (p2[0] - p0[0]) * nrm[0] + (p2[1] - p0[1]) * nrm[1];
        if (!(len > tol) || !(fabs(h) > tol)) {
            return ed_refuse(&ed, "the rectangle has no area");
        }
        /* counter-clockwise from p0 */
        const double sg = h > 0.0 ? 1.0 : -1.0;
        const double *A = sg > 0.0 ? p0 : p1;
        const double ux = sg * u[0] * len, uy = sg * u[1] * len;
        const double hx = nrm[0] * h, hy = nrm[1] * h;
        q[0][0] = A[0];
        q[0][1] = A[1];
        q[1][0] = A[0] + ux;
        q[1][1] = A[1] + uy;
        q[2][0] = A[0] + ux + hx;
        q[2][1] = A[1] + uy + hy;
        q[3][0] = A[0] + hx;
        q[3][1] = A[1] + hy;
    } else {
        double lo[2], hi[2];
        for (int k = 0; k < 2; ++k) {
            const double a = p0[k], b = p1[k];
            const double o = mode == HEM_SK_RECT_CENTRE ? 2.0 * p0[k] - p1[k] : a;
            lo[k] = fmin(o, b);
            hi[k] = fmax(o, b);
        }
        if (!(hi[0] - lo[0] > tol) || !(hi[1] - lo[1] > tol)) {
            return ed_refuse(&ed, "the rectangle has no area");
        }
        q[0][0] = lo[0];
        q[0][1] = lo[1];
        q[1][0] = hi[0];
        q[1][1] = lo[1];
        q[2][0] = hi[0];
        q[2][1] = hi[1];
        q[3][0] = lo[0];
        q[3][1] = hi[1];
    }
    int p[4], l[4];
    for (int i = 0; i < 4; ++i) {
        p[i] = ed_point(&ed, q[i], -1, i);
    }
    for (int i = 0; i < 4; ++i) {
        l[i] = ed_line(&ed, p[i], p[(i + 1) % 4], -1, -1, i);
    }
    if (ed.failed) {
        return ed_refuse(&ed, "out of memory");
    }
    if (mode == HEM_SK_RECT_THREE) {
        ed_con(&ed, HEM_SKC_PARALLEL, l[0], l[2], -1, 0.0);
        ed_con(&ed, HEM_SKC_PARALLEL, l[1], l[3], -1, 0.0);
        ed_con(&ed, HEM_SKC_PERPENDICULAR, l[0], l[1], -1, 0.0);
    } else {
        ed_con(&ed, HEM_SKC_HORIZONTAL, l[0], -1, -1, 0.0);
        ed_con(&ed, HEM_SKC_VERTICAL, l[1], -1, -1, 0.0);
        ed_con(&ed, HEM_SKC_HORIZONTAL, l[2], -1, -1, 0.0);
        ed_con(&ed, HEM_SKC_VERTICAL, l[3], -1, -1, 0.0);
        if (mode == HEM_SK_RECT_CENTRE) {
            HemSkEntity diag = blank(HEM_SK_LINE);
            diag.p[0] = p[0];
            diag.p[1] = p[2];
            diag.construction = 1;
            const int dl = ed_add(&ed, diag, -1, -1, 4);
            const int pc = ed_point(&ed, p0, -1, 5);
            if (dl >= 0 && pc >= 0) {
                ed.w.ent[pc].construction = 1;
                ed_con(&ed, HEM_SKC_MIDPOINT, pc, dl, -1, 0.0);
            }
        }
    }
    return ed_commit(&ed, s);
}

int hem_sketch_slot(HemSketch *s, const HemSkEditCtx *ctx, const double c0[2], const double c1[2],
                    double r, HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_SLOT, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    const double tol = ed.c.resolution;
    if (!finite_xy(c0) || !finite_xy(c1) || !isfinite(r) || !(r > tol) || !(dist2(c0, c1) > tol)) {
        return ed_refuse(&ed, "a slot needs two different centres and a positive radius");
    }
    double u[2] = {c1[0] - c0[0], c1[1] - c0[1]};
    unit2(u);
    const double nrm[2] = {-u[1], u[0]};
    /* a: c0 right side, b: c1 right side, c: c1 left side, d: c0 left side */
    const double qa[2] = {c0[0] - r * nrm[0], c0[1] - r * nrm[1]};
    const double qb[2] = {c1[0] - r * nrm[0], c1[1] - r * nrm[1]};
    const double qc[2] = {c1[0] + r * nrm[0], c1[1] + r * nrm[1]};
    const double qd[2] = {c0[0] + r * nrm[0], c0[1] + r * nrm[1]};
    const int pc0 = ed_point(&ed, c0, -1, 0), pc1 = ed_point(&ed, c1, -1, 1);
    const int pa = ed_point(&ed, qa, -1, 2), pb = ed_point(&ed, qb, -1, 3);
    const int pcc = ed_point(&ed, qc, -1, 4), pd = ed_point(&ed, qd, -1, 5);
    const int l0 = ed_line(&ed, pa, pb, -1, -1, 0);
    const int a1 = ed_arc(&ed, pc1, pb, pcc, -1, -1, 1); /* counter-clockwise round c1 */
    const int l1 = ed_line(&ed, pcc, pd, -1, -1, 2);
    const int a0 = ed_arc(&ed, pc0, pd, pa, -1, -1, 3);
    HemSkEntity axis = blank(HEM_SK_LINE);
    axis.p[0] = pc0;
    axis.p[1] = pc1;
    axis.construction = 1;
    ed_add(&ed, axis, -1, -1, 4);
    if (ed.failed) {
        return ed_refuse(&ed, "out of memory");
    }
    ed_con(&ed, HEM_SKC_TANGENT, l0, a1, -1, 0.0);
    ed_con(&ed, HEM_SKC_TANGENT, a1, l1, -1, 0.0);
    ed_con(&ed, HEM_SKC_TANGENT, l1, a0, -1, 0.0);
    ed_con(&ed, HEM_SKC_TANGENT, a0, l0, -1, 0.0);
    ed_con(&ed, HEM_SKC_EQUAL, a0, a1, -1, 0.0);
    return ed_commit(&ed, s);
}

int hem_sketch_arc_slot(HemSketch *s, const HemSkEditCtx *ctx, const double c[2], double R,
                        double a0, double sweep, double r, HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_SLOT, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    const double tol = ed.c.resolution;
    if (!finite_xy(c) || !isfinite(R) || !isfinite(a0) || !isfinite(sweep) || !isfinite(r) ||
        !(r > tol) || !(R - r > tol) || !(sweep > 0.0) || !(sweep < TWO_PI)) {
        return ed_refuse(&ed, "an arc slot needs a radius larger than its half width, a positive "
                              "half width and a sweep in (0, 2 pi)");
    }
    const double a1 = a0 + sweep;
    const double e0[2] = {c[0] + R * cos(a0), c[1] + R * sin(a0)};
    const double e1[2] = {c[0] + R * cos(a1), c[1] + R * sin(a1)};
    const double i0[2] = {c[0] + (R - r) * cos(a0), c[1] + (R - r) * sin(a0)};
    const double i1[2] = {c[0] + (R - r) * cos(a1), c[1] + (R - r) * sin(a1)};
    const double o0[2] = {c[0] + (R + r) * cos(a0), c[1] + (R + r) * sin(a0)};
    const double o1[2] = {c[0] + (R + r) * cos(a1), c[1] + (R + r) * sin(a1)};
    const int pcn = ed_point(&ed, c, -1, 0);
    const int pe0 = ed_point(&ed, e0, -1, 1), pe1 = ed_point(&ed, e1, -1, 2);
    const int pi0 = ed_point(&ed, i0, -1, 3), pi1 = ed_point(&ed, i1, -1, 4);
    const int po0 = ed_point(&ed, o0, -1, 5), po1 = ed_point(&ed, o1, -1, 6);
    const int outer = ed_arc(&ed, pcn, po0, po1, -1, -1, 0);
    const int cap1 = ed_arc(&ed, pe1, po1, pi1, -1, -1, 1);
    const int inner = ed_arc(&ed, pcn, pi0, pi1, -1, -1, 2);
    const int cap0 = ed_arc(&ed, pe0, pi0, po0, -1, -1, 3);
    if (ed.failed) {
        return ed_refuse(&ed, "out of memory");
    }
    ed_con(&ed, HEM_SKC_TANGENT, outer, cap1, -1, 0.0);
    ed_con(&ed, HEM_SKC_TANGENT, cap1, inner, -1, 0.0);
    ed_con(&ed, HEM_SKC_TANGENT, inner, cap0, -1, 0.0);
    ed_con(&ed, HEM_SKC_TANGENT, cap0, outer, -1, 0.0);
    return ed_commit(&ed, s);
}

int hem_sketch_polygon(HemSketch *s, const HemSkEditCtx *ctx, const double c[2], const double v[2],
                       int n, HemSkEditReport *rep) {
    Ed ed;
    if (ed_begin(&ed, s, ctx, HEM_SKOP_POLYGON, rep) != 0) {
        ed_abort(&ed);
        return -1;
    }
    if (n < 3 || n > 1024) {
        return ed_refuse(&ed, "a regular polygon has 3 to 1024 sides");
    }
    if (!finite_xy(c) || !finite_xy(v) || !(dist2(c, v) > ed.c.resolution)) {
        return ed_refuse(&ed, "a polygon needs a centre and a different first vertex");
    }
    const double R = dist2(c, v), a0 = atan2(v[1] - c[1], v[0] - c[0]);
    const int pc = ed_point(&ed, c, -1, 0);
    HemSkEntity circ = blank(HEM_SK_CIRCLE);
    circ.p[0] = pc;
    circ.radius = R;
    circ.construction = 1;
    const int cc = ed_add(&ed, circ, -1, -1, 0);
    int *p = (int *)malloc((size_t)n * sizeof(int));
    int *l = (int *)malloc((size_t)n * sizeof(int));
    if (!p || !l) {
        free(p);
        free(l);
        return ed_refuse(&ed, "out of memory");
    }
    for (int i = 0; i < n; ++i) {
        const double ang = a0 + TWO_PI * (double)i / (double)n;
        const double q[2] = {i == 0 ? v[0] : c[0] + R * cos(ang),
                             i == 0 ? v[1] : c[1] + R * sin(ang)};
        p[i] = ed_point(&ed, q, -1, i + 1);
    }
    for (int i = 0; i < n; ++i) {
        l[i] = ed_line(&ed, p[i], p[(i + 1) % n], -1, -1, i + 1);
    }
    if (!ed.failed) {
        for (int i = 0; i < n; ++i) {
            ed_con(&ed, HEM_SKC_POINT_ON, p[i], cc, -1, 0.0);
        }
        for (int i = 1; i < n; ++i) {
            ed_con(&ed, HEM_SKC_EQUAL, l[0], l[i], -1, 0.0);
        }
    }
    free(p);
    free(l);
    return ed_commit(&ed, s);
}
