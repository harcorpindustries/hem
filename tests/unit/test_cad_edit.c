/*
 * Sketch editing operations (src/cad/sketch_edit.c) on reference sketches. For each operation:
 * the exact geometry it must produce, which entities keep their ids and which are new (with
 * their origin), which constraints survive and which are removed (and why), the degrees of
 * freedom of the result when solved, and the refusals that must leave the sketch unchanged.
 */
#include "hem_test.h"

#include "cad/curve2d.h"
#include "cad/sketch.h"
#include "cad/sketch_edit.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PI  3.14159265358979323846
#define EPS 1e-12 /* geometry made by the operations is exact to rounding */

/* ------------------------------------------------------------------ helpers */

static uint64_t g_next = 1000;

static uint64_t mint(void *user) {
    (void)user;
    return g_next++;
}

static HemSkEditCtx ctx(void) {
    HemSkEditCtx c;
    hem_sk_edit_ctx_init(&c);
    c.mint = mint;
    c.op_id = 77;
    return c;
}

/* ids 1, 2, ... for everything drawn by hand */
static void name_ids(HemSketch *s) {
    uint64_t id = 1;
    for (int i = 0; i < s->n_ent; ++i) {
        if (!s->ent[i].id) {
            s->ent[i].id = id;
        }
        ++id;
    }
    id = 500;
    for (int i = 0; i < s->n_con; ++i) {
        if (!s->con[i].id) {
            s->con[i].id = id;
        }
        ++id;
    }
}

static int pt(HemSketch *s, double x, double y) {
    return hem_sketch_point(s, x, y);
}

static int line(HemSketch *s, double x0, double y0, double x1, double y1) {
    const int a = pt(s, x0, y0), b = pt(s, x1, y1);
    return hem_sketch_line(s, a, b);
}

static const double *P(const HemSketch *s, int e, int k) {
    return s->ent[s->ent[e].p[k]].at;
}

static int at(const double *p, double x, double y) {
    return fabs(p[0] - x) <= EPS && fabs(p[1] - y) <= EPS;
}

static int find(const HemSketch *s, uint64_t id) {
    return hem_sketch_find(s, id);
}

static int dropped(const HemSkEditReport *r, uint64_t id, HemSkDropReason why) {
    for (int i = 0; i < r->n_dropped; ++i) {
        if (r->dropped[i].id == id) {
            return r->dropped[i].reason == why;
        }
    }
    return 0;
}

static int con_count(const HemSketch *s, HemSkCon kind) {
    int n = 0;
    for (int i = 0; i < s->n_con; ++i) {
        n += s->con[i].kind == kind;
    }
    return n;
}

static int has_con(const HemSketch *s, HemSkCon kind, int a, int b) {
    for (int i = 0; i < s->n_con; ++i) {
        const HemSkConstraint *k = &s->con[i];
        if (k->kind == kind && ((k->a == a && k->b == b) || (k->a == b && k->b == a))) {
            return 1;
        }
    }
    return 0;
}

static HemSolveReport solve(HemSketch *s) {
    HemSolveOptions o;
    hem_solve_options_init(&o);
    HemSolveReport r;
    const int rc = hem_sketch_solve(s, &o, &r);
    CHECK(rc == 0);
    CHECK(r.residual <= 1e-9);
    return r;
}

static void check_dof(HemSketch *s, int dof, HemSkStatus st) {
    HemSolveReport r = solve(s);
    CHECK(r.dof == dof);
    CHECK(r.status == st);
    if (r.dof != dof || r.status != st) {
        fprintf(stderr, "  dof %d (want %d), status %s (want %s)\n", r.dof, dof,
                hem_sketch_status_name(r.status), hem_sketch_status_name(st));
    }
    hem_solve_report_free(&r);
}

static int origin_is(const HemSketch *s, int e, HemSkOp op, uint64_t from, int key) {
    const HemSkEntity *x = &s->ent[e];
    return x->origin_op == (int)op && x->origin_from == from && x->origin_key == key &&
           x->origin_op_id == 77;
}

/* A byte-level comparison of the parts of two sketches an operation may change. */
static int same(const HemSketch *a, const HemSketch *b) {
    if (a->n_ent != b->n_ent || a->n_con != b->n_con) {
        return 0;
    }
    for (int i = 0; i < a->n_ent; ++i) {
        const HemSkEntity *x = &a->ent[i], *y = &b->ent[i];
        if (x->kind != y->kind || x->id != y->id || memcmp(x->at, y->at, sizeof x->at) != 0 ||
            memcmp(x->p, y->p, sizeof x->p) != 0 || x->radius != y->radius) {
            return 0;
        }
    }
    for (int i = 0; i < a->n_con; ++i) {
        if (memcmp(&a->con[i], &b->con[i], sizeof a->con[i]) != 0) {
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ trim */

/* A horizontal line crossed by two vertical ones: trimming the middle keeps the left piece as
 * the line, makes the right piece new, lands both cuts on the cutters, keeps the horizontal
 * constraint and the fix, and drops the length that no longer holds. */
static void test_trim_middle(void) {
    HemSketch s;
    hem_sketch_init(&s);
    const int L = line(&s, 0, 0, 4, 0);
    const int V1 = line(&s, 1, -1, 1, 1);
    const int V2 = line(&s, 3, -1, 3, 1);
    const int kh = hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, L, -1, -1, 0);
    const int kl = hem_sketch_constrain(&s, HEM_SKC_LENGTH, L, -1, -1, 4.0);
    const int kf = hem_sketch_constrain(&s, HEM_SKC_FIX, s.ent[L].p[0], -1, -1, 0);
    name_ids(&s);
    const uint64_t idL = s.ent[L].id, idV1 = s.ent[V1].id, idV2 = s.ent[V2].id;
    const uint64_t idh = s.con[kh].id, idl = s.con[kl].id, idf = s.con[kf].id;
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    g_next = 1000;
    CHECK(hem_sketch_trim(&s, &c, L, 0.5, &r) == 0);
    const int l = find(&s, idL);
    CHECK(l >= 0 && at(P(&s, l, 0), 0, 0) && at(P(&s, l, 1), 1, 0));
    /* created: the two cut points and the right piece */
    CHECK(r.n_created == 3);
    CHECK(r.n_removed == 0);
    const int nl = r.n_created == 3 ? find(&s, r.created[2]) : -1;
    CHECK(nl >= 0 && s.ent[nl].kind == HEM_SK_LINE);
    if (nl >= 0) {
        CHECK(at(P(&s, nl, 0), 3, 0) && at(P(&s, nl, 1), 4, 0));
        CHECK(origin_is(&s, nl, HEM_SKOP_TRIM, idL, 1));
        CHECK(has_con(&s, HEM_SKC_POINT_ON, s.ent[nl].p[0], find(&s, idV2)));
    }
    CHECK(has_con(&s, HEM_SKC_POINT_ON, s.ent[l].p[1], find(&s, idV1)));
    CHECK(hem_sketch_find_constraint(&s, idh) >= 0);
    CHECK(hem_sketch_find_constraint(&s, idf) >= 0);
    CHECK(hem_sketch_find_constraint(&s, idl) < 0);
    CHECK(r.n_dropped == 1 && dropped(&r, idl, HEM_SK_DROP_BROKEN));
    CHECK(r.n_created_con == 2);
    CHECK(r.message[0] == 0);
    /* points 0,0 fixed; (1,0) and (3,0) on their cutters; (4,0) and the cutters free:
     * 16 unknowns - fix 2 - horizontal 1 - point-on 2 */
    check_dof(&s, 11, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

/* Trimming an end: the line keeps its id and its own end point, which moves to the cut; the
 * fix on that point no longer holds and goes. A cut on a cutter's end point shares it. */
static void test_trim_end(void) {
    HemSketch s;
    hem_sketch_init(&s);
    const int L = line(&s, 0, 0, 4, 0);
    const int V = line(&s, 1, -1, 1, 1);
    const int T = line(&s, 3, 0, 3, 2); /* a T: its start lies on L */
    const int kf = hem_sketch_constrain(&s, HEM_SKC_FIX, s.ent[L].p[0], -1, -1, 0);
    name_ids(&s);
    const uint64_t idL = s.ent[L].id, idp0 = s.ent[s.ent[L].p[0]].id, idf = s.con[kf].id;
    const uint64_t idp1 = s.ent[s.ent[L].p[1]].id, idT0 = s.ent[s.ent[T].p[0]].id;
    (void)V;
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    CHECK(hem_sketch_trim(&s, &c, L, 0.1, &r) == 0);
    int l = find(&s, idL);
    CHECK(at(P(&s, l, 0), 1, 0) && at(P(&s, l, 1), 4, 0));
    CHECK(s.ent[s.ent[l].p[0]].id == idp0); /* the same point, moved */
    CHECK(r.n_created == 0);
    CHECK(dropped(&r, idf, HEM_SK_DROP_BROKEN));
    CHECK(con_count(&s, HEM_SKC_POINT_ON) == 1);
    hem_sk_edit_report_free(&r);
    /* now trim the end beyond T: the cut is at T's start point, which L takes over */
    CHECK(hem_sketch_trim(&s, &c, l, 0.9, &r) == 0);
    l = find(&s, idL);
    CHECK(s.ent[s.ent[l].p[1]].id == idT0);
    CHECK(at(P(&s, l, 1), 3, 0));
    CHECK(r.n_removed == 1 && r.removed[0] == idp1); /* L's old end point is no longer used */
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

/* With nothing crossing it the whole curve goes, with its points and constraints. */
static void test_trim_alone(void) {
    HemSketch s;
    hem_sketch_init(&s);
    const int L = line(&s, 0, 0, 1, 0);
    const int M = line(&s, 0, 2, 1, 2);
    const int kh = hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, L, -1, -1, 0);
    const int kp = hem_sketch_constrain(&s, HEM_SKC_PARALLEL, L, M, -1, 0);
    name_ids(&s);
    const uint64_t idh = s.con[kh].id, idp = s.con[kp].id, idL = s.ent[L].id;
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    CHECK(hem_sketch_trim(&s, &c, L, 0.5, &r) == 0);
    CHECK(find(&s, idL) < 0);
    CHECK(s.n_ent == 3 && s.n_con == 0);
    CHECK(r.n_removed == 3);
    CHECK(r.n_dropped == 2 && dropped(&r, idh, HEM_SK_DROP_REMOVED) &&
          dropped(&r, idp, HEM_SK_DROP_REMOVED));
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

/* A circle cut by a diameter: trimming the top half leaves the bottom half as an arc that keeps
 * the circle's id and its radius dimension. */
static void test_trim_circle(void) {
    HemSketch s;
    hem_sketch_init(&s);
    const int cp = pt(&s, 0, 0);
    const int C = hem_sketch_circle(&s, cp, 1.0);
    const int L = line(&s, -2, 0, 2, 0);
    const int kr = hem_sketch_constrain(&s, HEM_SKC_RADIUS, C, -1, -1, 1.0);
    name_ids(&s);
    const uint64_t idC = s.ent[C].id, idr = s.con[kr].id;
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    CHECK(hem_sketch_trim(&s, &c, C, 0.5 * PI, &r) == 0);
    const int a = find(&s, idC);
    CHECK(s.ent[a].kind == HEM_SK_ARC);
    CHECK(at(P(&s, a, 0), 0, 0) && at(P(&s, a, 1), -1, 0) && at(P(&s, a, 2), 1, 0));
    CHECK(hem_sketch_find_constraint(&s, idr) >= 0);
    CHECK(r.n_created == 2 && r.n_dropped == 0);
    CHECK(has_con(&s, HEM_SKC_POINT_ON, s.ent[a].p[1], find(&s, s.ent[L].id)));
    /* centre 2 + start 2 + end 2 + line 4 = 10; arc 1, radius 1, point-on 2 */
    check_dof(&s, 6, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    /* an ellipse is refused and nothing changes */
    HemSketch e, before;
    hem_sketch_init(&e);
    const int ec = pt(&e, 0, 0), em = pt(&e, 2, 0);
    const int E = hem_sketch_ellipse(&e, ec, em, 1.0);
    line(&e, -3, 0, 3, 0);
    name_ids(&e);
    hem_sketch_copy(&before, &e);
    CHECK(hem_sketch_trim(&e, &c, E, 1.0, &r) == -1);
    CHECK(strstr(r.message, "ellipse") != NULL);
    CHECK(same(&e, &before));
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&before);
    hem_sketch_free(&e);
    hem_sketch_free(&s);
}

/* A spline crossed by two lines: the middle goes; both remaining pieces lie on the original
 * curve. */
static void test_trim_spline(void) {
    HemSketch s;
    hem_sketch_init(&s);
    int cp[5];
    const double xy[5][2] = {{0, 0}, {1, 1}, {2, -1}, {3, 1}, {4, 0}};
    for (int i = 0; i < 5; ++i) {
        cp[i] = pt(&s, xy[i][0], xy[i][1]);
    }
    const int S = hem_sketch_spline(&s, 3, 5, cp, NULL, NULL);
    line(&s, 1.5, -2, 1.5, 2);
    line(&s, 2.5, -2, 2.5, 2);
    name_ids(&s);
    const uint64_t idS = s.ent[S].id;
    HemCurve2 orig;
    CHECK(hem_sketch_curve(&s, S, &orig) == 0);
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    double t;
    const double q[2] = {2.0, 0.0};
    CHECK(hem_sketch_pick(&s, S, q, &t) == 0);
    CHECK(hem_sketch_trim(&s, &c, S, t, &r) == 0);
    const int k = find(&s, idS);
    int nw = -1;
    for (int i = 0; i < r.n_created; ++i) {
        const int e = find(&s, r.created[i]);
        if (s.ent[e].kind == HEM_SK_SPLINE) {
            nw = e;
        }
    }
    CHECK(k >= 0 && nw >= 0);
    if (k >= 0 && nw >= 0) {
        CHECK(origin_is(&s, nw, HEM_SKOP_TRIM, idS, 1));
        HemCurve2 a, b;
        hem_sketch_curve(&s, k, &a);
        hem_sketch_curve(&s, nw, &b);
        double a0, a1, b0, b1, pa[2], pb[2];
        hem_curve2_domain(&a, &a0, &a1);
        hem_curve2_domain(&b, &b0, &b1);
        hem_curve2_point(&a, a1, pa);
        hem_curve2_point(&b, b0, pb);
        CHECK_NEAR(pa[0], 1.5, 1e-9);
        CHECK_NEAR(pb[0], 2.5, 1e-9);
        for (int i = 0; i <= 8; ++i) {
            double p[2], tt;
            hem_curve2_point(&a, a0 + (a1 - a0) * i / 8.0, p);
            CHECK(hem_curve2_closest(&orig, p, &tt) <= 1e-12);
            hem_curve2_point(&b, b0 + (b1 - b0) * i / 8.0, p);
            CHECK(hem_curve2_closest(&orig, p, &tt) <= 1e-12);
        }
        hem_curve2_free(&a);
        hem_curve2_free(&b);
    }
    hem_curve2_free(&orig);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

/* ------------------------------------------------------------------ extend */

static void test_extend(void) {
    HemSketch s;
    hem_sketch_init(&s);
    const int L = line(&s, 0, 0, 1, 0);
    line(&s, 3, -1, 3, 1);
    const int kl = hem_sketch_constrain(&s, HEM_SKC_LENGTH, L, -1, -1, 1.0);
    const int kh = hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, L, -1, -1, 0);
    name_ids(&s);
    const uint64_t idL = s.ent[L].id, idp1 = s.ent[s.ent[L].p[1]].id;
    const uint64_t idl = s.con[kl].id, idh = s.con[kh].id;
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    CHECK(hem_sketch_extend(&s, &c, L, 1, &r) == 0);
    const int l = find(&s, idL);
    CHECK(at(P(&s, l, 1), 3, 0));
    CHECK(s.ent[s.ent[l].p[1]].id == idp1);
    CHECK(dropped(&r, idl, HEM_SK_DROP_BROKEN) && hem_sketch_find_constraint(&s, idh) >= 0);
    CHECK(con_count(&s, HEM_SKC_POINT_ON) == 1);
    hem_sk_edit_report_free(&r);
    /* nothing beyond the start: refused, unchanged */
    HemSketch before;
    hem_sketch_copy(&before, &s);
    CHECK(hem_sketch_extend(&s, &c, l, 0, &r) == -1);
    CHECK(strstr(r.message, "meets no other curve") != NULL);
    CHECK(same(&s, &before));
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&before);
    hem_sketch_free(&s);

    /* an arc of the unit circle from 0 to 90 degrees, a vertical line at x = -0.5: the end goes
     * round to 120 degrees, the start back to -120 degrees */
    hem_sketch_init(&s);
    const int cc = pt(&s, 0, 0), a0 = pt(&s, 1, 0), a1 = pt(&s, 0, 1);
    const int A = hem_sketch_arc(&s, cc, a0, a1);
    line(&s, -0.5, -2, -0.5, 2);
    name_ids(&s);
    const uint64_t idA = s.ent[A].id;
    CHECK(hem_sketch_extend(&s, &c, A, 1, &r) == 0);
    int a = find(&s, idA);
    CHECK(at(P(&s, a, 2), -0.5, sqrt(0.75)));
    hem_sk_edit_report_free(&r);
    CHECK(hem_sketch_extend(&s, &c, a, 0, &r) == 0);
    a = find(&s, idA);
    CHECK(at(P(&s, a, 1), -0.5, -sqrt(0.75)));
    CHECK(at(P(&s, a, 2), -0.5, sqrt(0.75)));
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

/* ------------------------------------------------------------------ split */

static void test_split(void) {
    HemSketch s;
    hem_sketch_init(&s);
    const int L = line(&s, 0, 0, 4, 0);
    const int c = pt(&s, 4, 1), e = pt(&s, 5, 1);
    const int A = hem_sketch_arc(&s, c, s.ent[L].p[1], e); /* tangent to L at (4, 0) */
    const int kt = hem_sketch_constrain(&s, HEM_SKC_TANGENT, L, A, -1, 0);
    const int kh = hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, L, -1, -1, 0);
    const int kl = hem_sketch_constrain(&s, HEM_SKC_LENGTH, L, -1, -1, 4.0);
    name_ids(&s);
    const uint64_t idL = s.ent[L].id, idA = s.ent[A].id;
    const uint64_t idt = s.con[kt].id, idh = s.con[kh].id, idl = s.con[kl].id;
    HemSkEditCtx x = ctx();
    HemSkEditReport r;
    CHECK(hem_sketch_split(&s, &x, L, 0.25, &r) == 0);
    const int l = find(&s, idL);
    CHECK(at(P(&s, l, 0), 0, 0) && at(P(&s, l, 1), 1, 0));
    CHECK(r.n_created == 2);
    const int pm = find(&s, r.created[0]), nl = find(&s, r.created[1]);
    CHECK(s.ent[pm].kind == HEM_SK_POINT && at(s.ent[pm].at, 1, 0));
    CHECK(s.ent[nl].p[0] == pm && at(P(&s, nl, 1), 4, 0));
    CHECK(origin_is(&s, nl, HEM_SKOP_SPLIT, idL, 1));
    CHECK(origin_is(&s, pm, HEM_SKOP_SPLIT, idL, 1));
    CHECK(has_con(&s, HEM_SKC_PARALLEL, l, nl));
    /* the tangency at (4, 0) moved to the piece that has that end */
    const int t = hem_sketch_find_constraint(&s, idt);
    CHECK(t >= 0 && has_con(&s, HEM_SKC_TANGENT, nl, find(&s, idA)));
    CHECK(hem_sketch_find_constraint(&s, idh) >= 0);
    CHECK(r.n_dropped == 1 && dropped(&r, idl, HEM_SK_DROP_BROKEN));
    /* 5 points = 10 unknowns; arc 1, tangent 1, horizontal 1, parallel 1: the length's
     * freedom comes back and the split point slides along the line */
    check_dof(&s, 6, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);

    /* an arc split at 45 degrees: two arcs on the same centre */
    const int a = find(&s, idA);
    double tq;
    const double q[2] = {4.0 + sqrt(0.5), 1.0 - sqrt(0.5)};
    CHECK(hem_sketch_pick(&s, a, q, &tq) == 0);
    CHECK(hem_sketch_split(&s, &x, a, tq, &r) == 0);
    const int a2 = find(&s, r.created[1]);
    CHECK(s.ent[a2].kind == HEM_SK_ARC && s.ent[a2].p[0] == s.ent[find(&s, idA)].p[0]);
    CHECK(at(P(&s, a2, 1), q[0], q[1]) && at(P(&s, a2, 2), 5, 1));
    CHECK(at(P(&s, find(&s, idA), 2), q[0], q[1]));
    /* one more point (2 unknowns) and one more arc equation */
    check_dof(&s, 7, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    /* the ends cannot be split, nor a circle */
    CHECK(hem_sketch_split(&s, &x, find(&s, idL), 0.0, &r) == -1 && r.message[0]);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);

    /* a spline split at its middle: both pieces on the original, tangent at the join */
    hem_sketch_init(&s);
    int cp[4];
    const double xy[4][2] = {{0, 0}, {1, 2}, {3, 2}, {4, 0}};
    for (int i = 0; i < 4; ++i) {
        cp[i] = pt(&s, xy[i][0], xy[i][1]);
    }
    const int S = hem_sketch_spline(&s, 3, 4, cp, NULL, NULL);
    name_ids(&s);
    const uint64_t idS = s.ent[S].id;
    HemCurve2 orig;
    hem_sketch_curve(&s, S, &orig);
    CHECK(hem_sketch_split(&s, &x, S, 0.5, &r) == 0);
    const int ns = find(&s, r.created[r.n_created - 1]);
    CHECK(s.ent[ns].kind == HEM_SK_SPLINE);
    CHECK(has_con(&s, HEM_SKC_TANGENT, find(&s, idS), ns));
    CHECK(r.n_removed == 2); /* the inner control points of the original */
    HemCurve2 b;
    hem_sketch_curve(&s, ns, &b);
    for (int i = 0; i <= 8; ++i) {
        double p[2], tt, b0, b1;
        hem_curve2_domain(&b, &b0, &b1);
        hem_curve2_point(&b, b0 + (b1 - b0) * i / 8.0, p);
        CHECK(hem_curve2_closest(&orig, p, &tt) <= 1e-12);
    }
    hem_curve2_free(&b);
    hem_curve2_free(&orig);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

/* ------------------------------------------------------------------ offset */

/* A fixed unit square drawn counter-clockwise. */
static void square(HemSketch *s, int l[4]) {
    const double q[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    int p[4];
    for (int i = 0; i < 4; ++i) {
        p[i] = pt(s, q[i][0], q[i][1]);
    }
    for (int i = 0; i < 4; ++i) {
        l[i] = hem_sketch_line(s, p[i], p[(i + 1) % 4]);
    }
    for (int i = 0; i < 4; ++i) {
        hem_sketch_constrain(s, HEM_SKC_FIX, p[i], -1, -1, 0);
    }
    name_ids(s);
}

static void test_offset(void) {
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    /* outward (right of a counter-clockwise loop) with arcs at the corners */
    HemSketch s;
    hem_sketch_init(&s);
    int l[4];
    square(&s, l);
    const int order[4] = {l[2], l[0], l[3], l[1]}; /* any order */
    CHECK(hem_sketch_offset(&s, &c, order, 4, -0.1, HEM_SK_CORNER_ARC, 0, &r) == 0);
    int nlines = 0, narcs = 0;
    for (int i = 0; i < r.n_created; ++i) {
        const int e = find(&s, r.created[i]);
        if (s.ent[e].kind == HEM_SK_LINE) {
            ++nlines;
            CHECK(s.ent[e].origin_op == HEM_SKOP_OFFSET && s.ent[e].origin_key == 0);
            /* each offset line lies 0.1 outside its source */
            const double *a = P(&s, e, 0), *b = P(&s, e, 1);
            const int src = find(&s, s.ent[e].origin_from);
            const double *sa = P(&s, src, 0), *sb = P(&s, src, 1);
            CHECK_NEAR(fabs(a[0] - sa[0]) + fabs(a[1] - sa[1]), 0.1, EPS);
            CHECK_NEAR(fabs(b[0] - sb[0]) + fabs(b[1] - sb[1]), 0.1, EPS);
        } else if (s.ent[e].kind == HEM_SK_ARC) {
            ++narcs;
            CHECK(s.ent[e].origin_key == 1 && s.ent[e].origin_from2 != 0);
            /* centred on a source corner, radius 0.1, a quarter turn */
            double a0, a1;
            HemCurve2 cv;
            hem_sketch_curve(&s, e, &cv);
            hem_curve2_domain(&cv, &a0, &a1);
            CHECK_NEAR(cv.r, 0.1, EPS);
            CHECK_NEAR(a1 - a0, 0.5 * PI, 1e-12);
            CHECK(s.ent[s.ent[e].p[0]].origin_op == 0);
            hem_curve2_free(&cv);
        }
    }
    CHECK(nlines == 4 && narcs == 4 && r.n_created == 16);
    CHECK(con_count(&s, HEM_SKC_TANGENT) == 8);
    /* the offset: 8 points (16 unknowns); 4 arcs and 8 tangencies; the source is fixed */
    check_dof(&s, 4, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);

    /* inward: the corners overlap and are cut back: a square from 0.1 to 0.9 */
    hem_sketch_init(&s);
    square(&s, l);
    CHECK(hem_sketch_offset(&s, &c, l, 4, 0.1, HEM_SK_CORNER_ARC, 0, &r) == 0);
    CHECK(r.n_created == 8);
    for (int i = 0; i < r.n_created; ++i) {
        const int e = find(&s, r.created[i]);
        if (s.ent[e].kind == HEM_SK_POINT) {
            const double *q = s.ent[e].at;
            CHECK((fabs(q[0] - 0.1) <= EPS || fabs(q[0] - 0.9) <= EPS) &&
                  (fabs(q[1] - 0.1) <= EPS || fabs(q[1] - 0.9) <= EPS));
        }
    }
    check_dof(&s, 8, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    /* too far inward: refused, unchanged */
    HemSketch before;
    hem_sketch_copy(&before, &s);
    CHECK(hem_sketch_offset(&s, &c, l, 4, 0.6, HEM_SK_CORNER_ARC, 0, &r) == -1);
    CHECK(strstr(r.message, "too large") != NULL || strstr(r.message, "nothing") != NULL);
    CHECK(same(&s, &before));
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&before);
    hem_sketch_free(&s);

    /* outward with extended corners and the offset constrained: fully defined */
    hem_sketch_init(&s);
    square(&s, l);
    CHECK(hem_sketch_offset(&s, &c, l, 4, -0.1, HEM_SK_CORNER_EXTEND, 1, &r) == 0);
    CHECK(r.n_created == 8);
    for (int i = 0; i < r.n_created; ++i) {
        const int e = find(&s, r.created[i]);
        if (s.ent[e].kind == HEM_SK_POINT) {
            const double *q = s.ent[e].at;
            CHECK((fabs(q[0] + 0.1) <= EPS || fabs(q[0] - 1.1) <= EPS) &&
                  (fabs(q[1] + 0.1) <= EPS || fabs(q[1] - 1.1) <= EPS));
        }
    }
    CHECK(con_count(&s, HEM_SKC_PARALLEL) == 4 && con_count(&s, HEM_SKC_DISTANCE) == 4);
    check_dof(&s, 0, HEM_SK_WELL);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);

    /* an open line-arc chain joined tangentially: the offsets meet with no corner; the arc's
     * offset shares its centre; too large an offset for the arc is refused */
    hem_sketch_init(&s);
    const int p0 = pt(&s, 0, 0), p1 = pt(&s, 1, 0), cc = pt(&s, 1, 1), p2 = pt(&s, 2, 1);
    const int L = hem_sketch_line(&s, p0, p1);
    const int A = hem_sketch_arc(&s, cc, p1, p2);
    name_ids(&s);
    const int ch[2] = {A, L};
    CHECK(hem_sketch_offset(&s, &c, ch, 2, 0.1, HEM_SK_CORNER_ARC, 0, &r) == 0);
    CHECK(r.n_created == 5); /* 3 points, a line, an arc */
    int nl = -1, na = -1;
    for (int i = 0; i < r.n_created; ++i) {
        const int e = find(&s, r.created[i]);
        nl = s.ent[e].kind == HEM_SK_LINE ? e : nl;
        na = s.ent[e].kind == HEM_SK_ARC ? e : na;
    }
    CHECK(nl >= 0 && na >= 0);
    if (nl >= 0 && na >= 0) {
        CHECK(at(P(&s, nl, 0), 0, 0.1) && at(P(&s, nl, 1), 1, 0.1));
        CHECK(s.ent[na].p[0] == cc && s.ent[na].p[1] == s.ent[nl].p[1]);
        CHECK(at(P(&s, na, 2), 1.9, 1));
    }
    hem_sk_edit_report_free(&r);
    CHECK(hem_sketch_offset(&s, &c, ch, 2, 1.5, HEM_SK_CORNER_ARC, 0, &r) == -1);
    CHECK(strstr(r.message, "radius") != NULL);
    hem_sk_edit_report_free(&r);
    /* a chain with a gap is refused */
    const int G = line(&s, 5, 5, 6, 5);
    const int gap[2] = {L, G};
    CHECK(hem_sketch_offset(&s, &c, gap, 2, 0.1, HEM_SK_CORNER_ARC, 0, &r) == -1);
    CHECK(strstr(r.message, "chain") != NULL);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);

    /* a circle: concentric, radius r - d */
    hem_sketch_init(&s);
    const int ccp = pt(&s, 1, 1);
    const int C = hem_sketch_circle(&s, ccp, 0.5);
    name_ids(&s);
    CHECK(hem_sketch_offset(&s, &c, &C, 1, -0.25, HEM_SK_CORNER_ARC, 0, &r) == 0);
    const int nc = find(&s, r.created[0]);
    CHECK(s.ent[nc].kind == HEM_SK_CIRCLE && s.ent[nc].p[0] == ccp);
    CHECK_NEAR(s.ent[nc].radius, 0.75, EPS);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

/* ------------------------------------------------------------------ mirror and patterns */

static void test_mirror(void) {
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    HemSketch s;
    hem_sketch_init(&s);
    /* half a profile from the axis and back: (0,0) (1,0) (1,1) (0,1.5) */
    const int ax = line(&s, 0, -1, 0, 2);
    const int a = pt(&s, 0, 0), b = pt(&s, 1, 0), cq = pt(&s, 1, 1), d = pt(&s, 0, 1.5);
    const int l1 = hem_sketch_line(&s, a, b), l2 = hem_sketch_line(&s, b, cq),
              l3 = hem_sketch_line(&s, cq, d);
    hem_sketch_constrain(&s, HEM_SKC_FIX, s.ent[ax].p[0], -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_FIX, s.ent[ax].p[1], -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_POINT_ON, a, ax, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_POINT_ON, d, ax, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, l1, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_VERTICAL, l2, -1, -1, 0);
    name_ids(&s);
    HemSketch s2;
    hem_sketch_copy(&s2, &s);
    HemSolveReport r0 = solve(&s2);
    const int dof0 = r0.dof;
    hem_solve_report_free(&r0);
    const int sel[3] = {l1, l2, l3};
    CHECK(hem_sketch_mirror(&s, &c, sel, 3, ax, 1, &r) == 0);
    /* the axis points are shared: 2 new points, 3 new lines */
    CHECK(r.n_created == 5);
    CHECK(con_count(&s, HEM_SKC_SYMMETRIC) == 2);
    for (int i = 0; i < r.n_created; ++i) {
        const int e = find(&s, r.created[i]);
        CHECK(s.ent[e].origin_op == HEM_SKOP_MIRROR);
        if (s.ent[e].kind == HEM_SK_POINT) {
            const double *q = s.ent[e].at;
            CHECK(at(q, -1, 0) || at(q, -1, 1));
        }
    }
    const int m1 = find(&s, r.created[2]);
    CHECK(s.ent[m1].p[0] == a && at(P(&s, m1, 1), -1, 0));
    /* the mirror follows the original: no new freedom */
    check_dof(&s, dof0, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);

    /* without symmetric constraints: the constraints among the copies are copied; an angle
     * changes sign; an arc keeps running counter-clockwise */
    const int ax2 = line(&s2, 0, -1, 0, 2);
    const int k = hem_sketch_constrain(&s2, HEM_SKC_ANGLE, l1, l3, -1, 0.0);
    {
        /* measure the angle as drawn */
        HemSolveOptions o;
        hem_solve_options_init(&o);
        s2.con[k].driving = 0;
        HemSolveReport rr;
        hem_sketch_solve(&s2, &o, &rr);
        hem_solve_report_free(&rr);
        s2.con[k].driving = 1;
    }
    const int ac = pt(&s2, 2, 0), as = pt(&s2, 3, 0), ae = pt(&s2, 2, 1);
    const int arc = hem_sketch_arc(&s2, ac, as, ae);
    name_ids(&s2);
    const double ang = s2.con[k].value;
    const int sel2[4] = {l1, l2, l3, arc};
    CHECK(hem_sketch_mirror(&s2, &c, sel2, 4, ax2, 0, &r) == 0);
    int na = 0;
    for (int i = 0; i < s2.n_con; ++i) {
        if (s2.con[i].kind == HEM_SKC_ANGLE && s2.con[i].id >= 1000) {
            CHECK_NEAR(s2.con[i].value, -ang, 1e-15);
            ++na;
        }
    }
    CHECK(na == 1);
    CHECK(con_count(&s2, HEM_SKC_HORIZONTAL) == 2 && con_count(&s2, HEM_SKC_VERTICAL) == 2);
    for (int i = 0; i < r.n_created; ++i) {
        const int e = find(&s2, r.created[i]);
        if (s2.ent[e].kind == HEM_SK_ARC) {
            /* the image of the quarter arc from (3,0) to (2,1) about (2,0) runs from (-2,1) to
             * (-3,0) about (-2,0) */
            CHECK(at(P(&s2, e, 0), -2, 0) && at(P(&s2, e, 1), -2, 1) && at(P(&s2, e, 2), -3, 0));
        }
    }
    hem_sk_edit_report_free(&r);
    CHECK(hem_sketch_mirror(&s2, &c, sel2, 4, ac, 0, &r) == -1 && r.message[0]);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s2);
}

static void test_patterns(void) {
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    HemSketch s;
    hem_sketch_init(&s);
    const int cp = pt(&s, 0, 0);
    const int C = hem_sketch_circle(&s, cp, 0.5);
    hem_sketch_constrain(&s, HEM_SKC_RADIUS, C, -1, -1, 0.5);
    hem_sketch_constrain(&s, HEM_SKC_FIX, cp, -1, -1, 0);
    name_ids(&s);
    const uint64_t idC = s.ent[C].id;
    CHECK(hem_sketch_linear_pattern(&s, &c, &C, 1, 2.0, 0.0, 3, &r) == 0);
    CHECK(r.n_created == 4 && r.n_created_con == 2); /* radius copied, fix not */
    for (int k = 1; k <= 2; ++k) {
        const int e = find(&s, r.created[2 * k - 1]);
        CHECK(s.ent[e].kind == HEM_SK_CIRCLE && origin_is(&s, e, HEM_SKOP_LINEAR_PATTERN, idC, k));
        CHECK(at(s.ent[s.ent[e].p[0]].at, 2.0 * k, 0));
    }
    check_dof(&s, 4, HEM_SK_UNDER); /* each copy's centre */
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);

    /* a horizontal line of length 1 turned about the origin in quarter turns: lengths copy
     * everywhere, the horizontal constraint only to the half-turn copy */
    hem_sketch_init(&s);
    const int L = line(&s, 1, 0, 2, 0);
    hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, L, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_LENGTH, L, -1, -1, 1.0);
    name_ids(&s);
    CHECK(hem_sketch_circular_pattern(&s, &c, &L, 1, 0, 0, 0.5 * PI, 4, &r) == 0);
    CHECK(r.n_created == 9);
    CHECK(con_count(&s, HEM_SKC_LENGTH) == 4 && con_count(&s, HEM_SKC_HORIZONTAL) == 2);
    const int l2 = find(&s, r.created[5]); /* key 2: the half turn */
    CHECK(s.ent[l2].origin_key == 2 && at(P(&s, l2, 0), -1, 0) && at(P(&s, l2, 1), -2, 0));
    hem_sk_edit_report_free(&r);
    CHECK(hem_sketch_circular_pattern(&s, &c, &L, 1, 0, 0, 0.5 * PI, 1, &r) == -1);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

/* ------------------------------------------------------------------ fillet and chamfer */

/* Two lines meeting at (2, 0) at a right angle, the corner fixed. */
static void ell(HemSketch *s, int *A, int *B, int *kfix, int *klen) {
    const int a = pt(s, 0, 0), p = pt(s, 2, 0), b = pt(s, 2, 2);
    *A = hem_sketch_line(s, a, p);
    *B = hem_sketch_line(s, p, b);
    hem_sketch_constrain(s, HEM_SKC_HORIZONTAL, *A, -1, -1, 0);
    hem_sketch_constrain(s, HEM_SKC_VERTICAL, *B, -1, -1, 0);
    *klen = hem_sketch_constrain(s, HEM_SKC_LENGTH, *A, -1, -1, 2.0);
    *kfix = hem_sketch_constrain(s, HEM_SKC_FIX, p, -1, -1, 0);
    name_ids(s);
}

static void test_fillet(void) {
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    HemSketch s;
    hem_sketch_init(&s);
    int A, B, kf, kl;
    ell(&s, &A, &B, &kf, &kl);
    const uint64_t idA = s.ent[A].id, idB = s.ent[B].id, idP = s.ent[s.ent[A].p[1]].id;
    const uint64_t idf = s.con[kf].id, idl = s.con[kl].id;
    /* too large: refused, unchanged */
    HemSketch before;
    hem_sketch_copy(&before, &s);
    CHECK(hem_sketch_fillet(&s, &c, A, B, 3.0, &r) == -1);
    CHECK(strstr(r.message, "too large") != NULL);
    CHECK(same(&s, &before));
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&before);
    CHECK(hem_sketch_fillet(&s, &c, A, B, 0.5, &r) == 0);
    const int a = find(&s, idA), b = find(&s, idB);
    CHECK(at(P(&s, a, 0), 0, 0) && at(P(&s, a, 1), 1.5, 0));
    CHECK(at(P(&s, b, 0), 2, 0.5) && at(P(&s, b, 1), 2, 2));
    CHECK(find(&s, idP) < 0); /* the corner went */
    int arc = -1;
    for (int i = 0; i < r.n_created; ++i) {
        const int e = find(&s, r.created[i]);
        arc = s.ent[e].kind == HEM_SK_ARC ? e : arc;
    }
    CHECK(arc >= 0);
    if (arc >= 0) {
        CHECK(at(P(&s, arc, 0), 1.5, 0.5) && s.ent[arc].p[1] == s.ent[a].p[1] &&
              s.ent[arc].p[2] == s.ent[b].p[0]);
        CHECK(s.ent[arc].origin_op == HEM_SKOP_FILLET && s.ent[arc].origin_from == idA &&
              s.ent[arc].origin_from2 == idB);
        CHECK(has_con(&s, HEM_SKC_TANGENT, a, arc) && has_con(&s, HEM_SKC_TANGENT, b, arc));
    }
    CHECK(dropped(&r, idf, HEM_SK_DROP_REMOVED) && dropped(&r, idl, HEM_SK_DROP_BROKEN));
    CHECK(r.n_dropped == 2 && r.n_removed == 1 && r.removed[0] == idP);
    /* 5 points = 10 unknowns; horizontal, vertical, arc, 2 tangent: one more freedom than the
     * corner had (the radius) */
    check_dof(&s, 5, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);

    /* a line and an arc meeting at a right angle */
    hem_sketch_init(&s);
    const int p0 = pt(&s, 0, 0), p = pt(&s, 2, 0), ac = pt(&s, 3, 0), as = pt(&s, 3, 1);
    const int L = hem_sketch_line(&s, p0, p);
    const int Ar = hem_sketch_arc(&s, ac, as, p); /* from 90 to 180 degrees about (3, 0) */
    name_ids(&s);
    const uint64_t idL = s.ent[L].id, idAr = s.ent[Ar].id;
    CHECK(hem_sketch_fillet(&s, &c, L, Ar, 0.25, &r) == 0);
    const int Ln = find(&s, idL), An = find(&s, idAr);
    arc = -1;
    for (int i = 0; i < r.n_created; ++i) {
        const int e = find(&s, r.created[i]);
        arc = s.ent[e].kind == HEM_SK_ARC ? e : arc;
    }
    CHECK(arc >= 0);
    if (arc >= 0) {
        const double cx = 3.0 - sqrt(1.5);
        const double *C = P(&s, arc, 0);
        CHECK(fabs(C[0] - cx) <= EPS && fabs(C[1] - 0.25) <= EPS);
        /* tangent to the line at (cx, 0), to the arc's circle on the line of centres */
        CHECK(at(P(&s, Ln, 1), cx, 0));
        const double *T = P(&s, An, 2);
        CHECK_NEAR(hypot(T[0] - 3.0, T[1]), 1.0, EPS);
        CHECK_NEAR(hypot(T[0] - C[0], T[1] - C[1]), 0.25, EPS);
        CHECK_NEAR((T[0] - 3.0) * (C[1] - 0.0) - T[1] * (C[0] - 3.0), 0.0, EPS);
    }
    hem_sk_edit_report_free(&r);
    /* lines that do not meet are refused */
    const int M = line(&s, 10, 10, 11, 10);
    CHECK(hem_sketch_fillet(&s, &c, Ln, M, 0.1, &r) == -1 && strstr(r.message, "meet") != NULL);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

static void test_chamfer(void) {
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    HemSketch s;
    hem_sketch_init(&s);
    int A, B, kf, kl;
    ell(&s, &A, &B, &kf, &kl);
    const uint64_t idA = s.ent[A].id, idB = s.ent[B].id;
    CHECK(hem_sketch_chamfer(&s, &c, A, B, 0.5, 2.5, &r) == -1);
    CHECK(strstr(r.message, "does not fit") != NULL);
    hem_sk_edit_report_free(&r);
    CHECK(hem_sketch_chamfer(&s, &c, A, B, 0.5, 0.3, &r) == 0);
    const int a = find(&s, idA), b = find(&s, idB);
    CHECK(at(P(&s, a, 1), 1.5, 0) && at(P(&s, b, 0), 2, 0.3));
    const int ch = find(&s, r.created[r.n_created - 1]);
    CHECK(s.ent[ch].kind == HEM_SK_LINE && s.ent[ch].p[0] == s.ent[a].p[1] &&
          s.ent[ch].p[1] == s.ent[b].p[0]);
    CHECK(s.ent[ch].origin_op == HEM_SKOP_CHAMFER && s.ent[ch].origin_from2 == idB);
    /* 4 points = 8 unknowns; horizontal, vertical */
    check_dof(&s, 6, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

/* ------------------------------------------------------------------ move, rotate, scale, copy */

static void rect(HemSketch *s, int l[4], int k[4], int *kfix, int *klen) {
    const double q[4][2] = {{0, 0}, {2, 0}, {2, 1}, {0, 1}};
    int p[4];
    for (int i = 0; i < 4; ++i) {
        p[i] = pt(s, q[i][0], q[i][1]);
    }
    for (int i = 0; i < 4; ++i) {
        l[i] = hem_sketch_line(s, p[i], p[(i + 1) % 4]);
    }
    k[0] = hem_sketch_constrain(s, HEM_SKC_HORIZONTAL, l[0], -1, -1, 0);
    k[1] = hem_sketch_constrain(s, HEM_SKC_VERTICAL, l[1], -1, -1, 0);
    k[2] = hem_sketch_constrain(s, HEM_SKC_HORIZONTAL, l[2], -1, -1, 0);
    k[3] = hem_sketch_constrain(s, HEM_SKC_VERTICAL, l[3], -1, -1, 0);
    *klen = hem_sketch_constrain(s, HEM_SKC_LENGTH, l[0], -1, -1, 2.0);
    *kfix = hem_sketch_constrain(s, HEM_SKC_FIX, p[0], -1, -1, 0);
    name_ids(s);
}

static void test_transform(void) {
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    HemSketch s;
    int l[4], k[4], kf, kl;
    /* move: everything holds except the fix */
    hem_sketch_init(&s);
    rect(&s, l, k, &kf, &kl);
    uint64_t idf = s.con[kf].id;
    HemSkXform x = hem_sk_xform_translate(1, 2);
    CHECK(hem_sketch_transform(&s, &c, l, 4, &x, &r) == 0);
    CHECK(at(P(&s, l[0], 0), 1, 2) && at(P(&s, l[1], 1), 3, 3));
    CHECK(r.n_dropped == 1 && dropped(&r, idf, HEM_SK_DROP_BROKEN) && r.n_created == 0);
    CHECK(s.n_con == 5);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
    /* a quarter turn: horizontal and vertical no longer hold; the length does */
    hem_sketch_init(&s);
    rect(&s, l, k, &kf, &kl);
    const uint64_t idl = s.con[kl].id;
    x = hem_sk_xform_rotate(0, 0, 0.5 * PI);
    CHECK(hem_sketch_transform(&s, &c, l, 4, &x, &r) == 0);
    CHECK(at(P(&s, l[0], 1), 0, 2) && at(P(&s, l[1], 1), -1, 2));
    CHECK(r.n_dropped == 4); /* h, v, h, v (the fix is at the centre of the turn) */
    CHECK(hem_sketch_find_constraint(&s, idl) >= 0);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
    /* a half turn: all hold */
    hem_sketch_init(&s);
    rect(&s, l, k, &kf, &kl);
    x = hem_sk_xform_rotate(0, 0, PI);
    CHECK(hem_sketch_transform(&s, &c, l, 4, &x, &r) == 0);
    CHECK(r.n_dropped == 0 && s.n_con == 6);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
    /* scale by 2 about the fixed corner: the length scales with it */
    hem_sketch_init(&s);
    rect(&s, l, k, &kf, &kl);
    x = hem_sk_xform_scale(0, 0, 2.0);
    CHECK(hem_sketch_transform(&s, &c, l, 4, &x, &r) == 0);
    CHECK(r.n_dropped == 0 && at(P(&s, l[1], 1), 4, 2));
    CHECK_NEAR(s.con[kl].value, 4.0, 0.0);
    check_dof(&s, 1, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    /* move one side up: the sides stretch, their verticals still hold */
    x = hem_sk_xform_translate(0, 0.5);
    CHECK(hem_sketch_transform(&s, &c, &l[2], 1, &x, &r) == 0);
    CHECK(r.n_dropped == 0 && at(P(&s, l[1], 1), 4, 2.5));
    hem_sk_edit_report_free(&r);
    /* a non-uniform transform is refused */
    x.m[0][0] = 2.0;
    CHECK(hem_sketch_transform(&s, &c, l, 4, &x, &r) == -1 && r.message[0]);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
    /* copy: 8 new entities, the constraints among them but not the fix */
    hem_sketch_init(&s);
    rect(&s, l, k, &kf, &kl);
    const uint64_t idl0 = s.ent[l[0]].id;
    x = hem_sk_xform_translate(5, 0);
    CHECK(hem_sketch_copy_xform(&s, &c, l, 4, &x, HEM_SKOP_COPY, 0, &r) == 0);
    CHECK(r.n_created == 8 && r.n_created_con == 5 && s.n_con == 11);
    const int c0 = find(&s, r.created[4]);
    CHECK(origin_is(&s, c0, HEM_SKOP_COPY, idl0, 0) && at(P(&s, c0, 0), 5, 0));
    check_dof(&s, 4, HEM_SK_UNDER); /* the original 1 (height) + the copy 3 */
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

/* ------------------------------------------------------------------ composite builders */

static int count_op(const HemSketch *s, HemSkOp op) {
    int n = 0;
    for (int i = 0; i < s->n_ent; ++i) {
        n += s->ent[i].origin_op == (int)op;
    }
    return n;
}

static void test_builders(void) {
    HemSkEditCtx c = ctx();
    HemSkEditReport r;
    HemSketch s;
    /* polyline */
    hem_sketch_init(&s);
    const double tri[6] = {0, 0, 1, 0, 0, 1};
    CHECK(hem_sketch_polyline(&s, &c, tri, 3, 1, &r) == 0);
    CHECK(r.n_created == 6 && s.n_con == 0 && count_op(&s, HEM_SKOP_POLYLINE) == 6);
    check_dof(&s, 6, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    const double dup[4] = {0, 0, 0, 0};
    CHECK(hem_sketch_polyline(&s, &c, dup, 2, 0, &r) == -1 && r.message[0]);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
    /* rectangles */
    const double a[2] = {1, 1}, b[2] = {3, 2}, d[2] = {0, 5};
    hem_sketch_init(&s);
    CHECK(hem_sketch_rectangle(&s, &c, HEM_SK_RECT_CORNERS, b, a, NULL, &r) == 0);
    CHECK(at(s.ent[0].at, 1, 1) && at(s.ent[2].at, 3, 2));
    CHECK(con_count(&s, HEM_SKC_HORIZONTAL) == 2 && con_count(&s, HEM_SKC_VERTICAL) == 2);
    check_dof(&s, 4, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    CHECK(hem_sketch_rectangle(&s, &c, HEM_SK_RECT_CENTRE, a, b, NULL, &r) == 0);
    CHECK(r.n_created == 10 && con_count(&s, HEM_SKC_MIDPOINT) == 1);
    const int ctr = find(&s, r.created[9]);
    CHECK(at(s.ent[ctr].at, 1, 1) && s.ent[ctr].construction);
    CHECK(at(s.ent[find(&s, r.created[0])].at, -1, 0));
    check_dof(&s, 8, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    CHECK(hem_sketch_rectangle(&s, &c, HEM_SK_RECT_THREE, a, b, d, &r) == 0);
    CHECK(con_count(&s, HEM_SKC_PARALLEL) == 2 && con_count(&s, HEM_SKC_PERPENDICULAR) == 1);
    check_dof(&s, 13, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    CHECK(hem_sketch_rectangle(&s, &c, HEM_SK_RECT_CORNERS, a, a, NULL, &r) == -1);
    CHECK(strstr(r.message, "no area") != NULL);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
    /* slots */
    hem_sketch_init(&s);
    const double c0[2] = {0, 0}, c1[2] = {3, 1};
    CHECK(hem_sketch_slot(&s, &c, c0, c1, 0.5, &r) == 0);
    CHECK(count_op(&s, HEM_SKOP_SLOT) == 11 && con_count(&s, HEM_SKC_TANGENT) == 4);
    check_dof(&s, 5, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
    hem_sketch_init(&s);
    CHECK(hem_sketch_arc_slot(&s, &c, c0, 2.0, 0.25, 1.0, 0.3, &r) == 0);
    CHECK(count_op(&s, HEM_SKOP_SLOT) == 11 && con_count(&s, HEM_SKC_TANGENT) == 4);
    check_dof(&s, 6, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    CHECK(hem_sketch_arc_slot(&s, &c, c0, 0.2, 0.0, 1.0, 0.3, &r) == -1 && r.message[0]);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
    /* a regular hexagon */
    hem_sketch_init(&s);
    const double v[2] = {1, 0};
    CHECK(hem_sketch_polygon(&s, &c, c0, v, 6, &r) == 0);
    CHECK(r.n_created == 14);
    for (int i = 0; i < r.n_created; ++i) {
        const int e = find(&s, r.created[i]);
        if (s.ent[e].kind == HEM_SK_POINT && s.ent[e].origin_key > 0) {
            const double ang = 2.0 * PI * (s.ent[e].origin_key - 1) / 6.0;
            CHECK(at(s.ent[e].at, cos(ang), sin(ang)) || s.ent[e].origin_key == 1);
        }
    }
    check_dof(&s, 4, HEM_SK_UNDER);
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

/* ------------------------------------------------------------------ ids and names */

static void test_ids(void) {
    /* without a minting callback ids continue from the largest in the sketch */
    HemSketch s;
    hem_sketch_init(&s);
    const int L = line(&s, 0, 0, 2, 0);
    line(&s, 1, -1, 1, 1);
    name_ids(&s);
    s.ent[3].id = 40;
    HemSkEditCtx c;
    hem_sk_edit_ctx_init(&c);
    HemSkEditReport r;
    CHECK(hem_sketch_split(&s, &c, L, 0.25, &r) == 0);
    CHECK(r.n_created == 2 && r.created[0] == 41 && r.created[1] == 42);
    CHECK(r.n_created_con == 1 && r.created_con[0] == 43);
    /* names are unique: P7, E8 after P1..P6? the next free numbers per prefix */
    for (int i = 0; i < s.n_ent; ++i) {
        for (int j = 0; j < i; ++j) {
            CHECK(strcmp(s.ent[i].name, s.ent[j].name) != 0);
        }
    }
    hem_sk_edit_report_free(&r);
    /* op names round trip */
    for (int k = 0; k < HEM_SKOP_COUNT; ++k) {
        CHECK(hem_sketch_op_from_name(hem_sketch_op_name((HemSkOp)k)) == k);
    }
    CHECK(hem_sketch_op_from_name("nope") == -1);
    /* a sketch that is not well formed is refused */
    s.ent[L].p[1] = s.ent[L].p[0];
    CHECK(hem_sketch_split(&s, &c, L, 0.5, &r) == -1 && strstr(r.message, "well formed"));
    hem_sk_edit_report_free(&r);
    hem_sketch_free(&s);
}

int main(void) {
    RUN_TEST(test_trim_middle);
    RUN_TEST(test_trim_end);
    RUN_TEST(test_trim_alone);
    RUN_TEST(test_trim_circle);
    RUN_TEST(test_trim_spline);
    RUN_TEST(test_extend);
    RUN_TEST(test_split);
    RUN_TEST(test_offset);
    RUN_TEST(test_mirror);
    RUN_TEST(test_patterns);
    RUN_TEST(test_fillet);
    RUN_TEST(test_chamfer);
    RUN_TEST(test_transform);
    RUN_TEST(test_builders);
    RUN_TEST(test_ids);
    return TEST_EXIT();
}
