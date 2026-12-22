/*
 * The sketch constraint solver (src/cad/sketch.c, src/cad/solver.c) on a library of reference
 * sketches. For each: the status, the degrees of freedom, the redundant or conflicting
 * constraints it must name, the residual (below the 1 nm resolution), and the geometry it must
 * reach where that is known exactly. Also: minimum movement of under-defined sketches, dragging,
 * driven dimensions, per-entity free DOF, checks of bad sketches, and a 200-entity chain.
 */
#include "hem_test.h"

#include "cad/curve2d.h"
#include "cad/sketch.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PI  3.14159265358979323846
#define RES 1e-9

static HemSolveReport solve(HemSketch *s, int expect_rc) {
    HemSolveOptions o;
    hem_solve_options_init(&o);
    HemSolveReport r;
    const int rc = hem_sketch_solve(s, &o, &r);
    CHECK(rc == expect_rc);
    if (rc == 0) {
        CHECK(r.residual <= RES);
    }
    return r;
}

static int has(const int *list, int n, int v) {
    for (int i = 0; i < n; ++i) {
        if (list[i] == v) {
            return 1;
        }
    }
    return 0;
}

static double px(const HemSketch *s, int p) {
    return s->ent[p].at[0];
}

static double py(const HemSketch *s, int p) {
    return s->ent[p].at[1];
}

static double dist(const HemSketch *s, int a, int b) {
    return hypot(px(s, a) - px(s, b), py(s, a) - py(s, b));
}

/* a closed rectangle drawn a little crooked: 4 points shared by 4 lines */
static void rectangle(HemSketch *s, int p[4], int l[4]) {
    p[0] = hem_sketch_point(s, 0.0, 0.0);
    p[1] = hem_sketch_point(s, 0.031, 0.002);
    p[2] = hem_sketch_point(s, 0.029, 0.021);
    p[3] = hem_sketch_point(s, -0.001, 0.019);
    for (int i = 0; i < 4; ++i) {
        l[i] = hem_sketch_line(s, p[i], p[(i + 1) % 4]);
    }
}

static void test_free_and_minimal_move(void) {
    HemSketch s;
    hem_sketch_init(&s);
    const int a = hem_sketch_point(&s, 0, 0);
    HemSolveReport r = solve(&s, 0);
    CHECK(r.status == HEM_SK_UNDER && r.dof == 2);
    CHECK(r.entity_dof[a] == 2);
    hem_solve_report_free(&r);
    /* a point 2 from a fixed origin constrained to distance 1 moves straight in */
    const int b = hem_sketch_point(&s, 2.0, 0.0);
    hem_sketch_constrain(&s, HEM_SKC_FIX, a, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_DISTANCE, a, b, -1, 1.0);
    r = solve(&s, 0);
    CHECK(r.status == HEM_SK_UNDER && r.dof == 1);
    CHECK_NEAR(px(&s, b), 1.0, 1e-12);
    CHECK_NEAR(py(&s, b), 0.0, 1e-12);
    CHECK(r.entity_dof[a] == 0 && r.entity_dof[b] == 1);
    hem_solve_report_free(&r);
    hem_sketch_free(&s);
}

static void test_rectangle(void) {
    HemSketch s;
    hem_sketch_init(&s);
    int p[4], l[4];
    rectangle(&s, p, l);
    hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, l[0], -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_VERTICAL, l[1], -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, l[2], -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_VERTICAL, l[3], -1, -1, 0);
    HemSolveReport r = solve(&s, 0);
    CHECK(r.status == HEM_SK_UNDER && r.dof == 4); /* position, width, height */
    hem_solve_report_free(&r);
    hem_sketch_constrain(&s, HEM_SKC_FIX, p[0], -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_LENGTH, l[0], -1, -1, 0.030);
    r = solve(&s, 0);
    CHECK(r.dof == 1);
    /* only the top edge's points can still move, and only up and down */
    CHECK(r.entity_dof[p[0]] == 0 && r.entity_dof[p[1]] == 0);
    CHECK(r.entity_dof[p[2]] == 1 && r.entity_dof[p[3]] == 1);
    hem_solve_report_free(&r);
    const int h = hem_sketch_constrain(&s, HEM_SKC_DISTANCE, p[0], p[3], -1, 0.020);
    r = solve(&s, 0);
    CHECK(r.status == HEM_SK_WELL && r.dof == 0);
    CHECK_NEAR(px(&s, p[2]) - px(&s, p[0]), 0.030, 1e-12); /* the fix kept where p0 had moved */
    CHECK_NEAR(py(&s, p[2]) - py(&s, p[0]), 0.020, 1e-12);
    hem_solve_report_free(&r);
    /* a fifth, consistent constraint is redundant */
    const int extra = hem_sketch_constrain(&s, HEM_SKC_LENGTH, l[2], -1, -1, 0.030);
    r = solve(&s, 0);
    CHECK(r.status == HEM_SK_OVER_REDUNDANT);
    CHECK(has(r.redundant, r.n_redundant, extra));
    hem_solve_report_free(&r);
    /* ... and an inconsistent one conflicts: removing it, or the height, would solve */
    s.con[extra].value = 0.025;
    const double before = px(&s, p[2]);
    r = solve(&s, -1);
    CHECK(r.status == HEM_SK_OVER_CONFLICTING);
    CHECK(has(r.conflicting, r.n_conflicting, extra));
    CHECK(!has(r.conflicting, r.n_conflicting, h)); /* the height does not touch the width */
    CHECK(px(&s, p[2]) == before);                  /* left as it was */
    hem_solve_report_free(&r);
    hem_sketch_free(&s);
}

static void test_triangle(void) {
    /* three distances that break the triangle inequality: no solution, each one to blame */
    HemSketch s;
    hem_sketch_init(&s);
    const int a = hem_sketch_point(&s, 0, 0), b = hem_sketch_point(&s, 1, 0),
              c = hem_sketch_point(&s, 0.5, 0.8);
    hem_sketch_constrain(&s, HEM_SKC_FIX, a, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, a, b, -1, 0);
    const int d1 = hem_sketch_constrain(&s, HEM_SKC_DISTANCE, a, b, -1, 1.0);
    const int d2 = hem_sketch_constrain(&s, HEM_SKC_DISTANCE, b, c, -1, 1.0);
    const int d3 = hem_sketch_constrain(&s, HEM_SKC_DISTANCE, a, c, -1, 1.0);
    HemSolveReport r = solve(&s, 0);
    CHECK(r.status == HEM_SK_WELL);
    CHECK_NEAR(py(&s, c), sqrt(3.0) / 2.0, 1e-12); /* stays on the side it was drawn */
    hem_solve_report_free(&r);
    s.con[d3].value = 5.0;
    r = solve(&s, -1);
    CHECK(r.status == HEM_SK_OVER_CONFLICTING);
    CHECK(has(r.conflicting, r.n_conflicting, d3) && has(r.conflicting, r.n_conflicting, d2) &&
          has(r.conflicting, r.n_conflicting, d1));
    hem_solve_report_free(&r);
    hem_sketch_free(&s);
}

static void test_circles_and_arcs(void) {
    HemSketch s;
    hem_sketch_init(&s);
    /* a circle tangent to a horizontal line, radius 5 mm, centre on x = 0 */
    const int a = hem_sketch_point(&s, -0.02, 0.0), b = hem_sketch_point(&s, 0.02, 0.001);
    const int l = hem_sketch_line(&s, a, b);
    const int c = hem_sketch_point(&s, 0.001, 0.007);
    const int ci = hem_sketch_circle(&s, c, 0.004);
    hem_sketch_constrain(&s, HEM_SKC_FIX, a, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, l, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_LENGTH, l, -1, -1, 0.04);
    hem_sketch_constrain(&s, HEM_SKC_TANGENT, l, ci, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_RADIUS, ci, -1, -1, 0.005);
    hem_sketch_constrain(&s, HEM_SKC_HDISTANCE, a, c, -1, 0.02);
    HemSolveReport r = solve(&s, 0);
    CHECK(r.status == HEM_SK_WELL);
    CHECK_NEAR(py(&s, c), 0.005, 1e-12); /* above the line, where it was drawn */
    CHECK_NEAR(s.ent[ci].radius, 0.005, 1e-12);
    hem_solve_report_free(&r);
    /* a fillet arc between two perpendicular lines: tangent to both, radius 2 mm */
    HemSketch f;
    hem_sketch_init(&f);
    const int xa = hem_sketch_point(&f, 0.01, 0), ya = hem_sketch_point(&f, 0, 0.01);
    const int s1 = hem_sketch_point(&f, 0.0025, 0.0), e1 = hem_sketch_point(&f, 0.0, 0.0025);
    const int ac = hem_sketch_point(&f, 0.0024, 0.0021);
    const int lx = hem_sketch_line(&f, s1, xa), ly = hem_sketch_line(&f, ya, e1);
    const int arc = hem_sketch_arc(&f, ac, s1, e1);
    hem_sketch_constrain(&f, HEM_SKC_FIX, xa, -1, -1, 0);
    hem_sketch_constrain(&f, HEM_SKC_FIX, ya, -1, -1, 0);
    hem_sketch_constrain(&f, HEM_SKC_HORIZONTAL, lx, -1, -1, 0);
    hem_sketch_constrain(&f, HEM_SKC_VERTICAL, ly, -1, -1, 0);
    hem_sketch_constrain(&f, HEM_SKC_TANGENT, lx, arc, -1, 0);
    hem_sketch_constrain(&f, HEM_SKC_TANGENT, ly, arc, -1, 0);
    hem_sketch_constrain(&f, HEM_SKC_RADIUS, arc, -1, -1, 0.002);
    r = solve(&f, 0);
    CHECK(r.status == HEM_SK_WELL);
    CHECK_NEAR(px(&f, ac), 0.002, 1e-12);
    CHECK_NEAR(py(&f, ac), 0.002, 1e-12);
    CHECK_NEAR(px(&f, s1), 0.002, 1e-12);
    CHECK_NEAR(py(&f, e1), 0.002, 1e-12);
    hem_solve_report_free(&r);
    hem_sketch_free(&f);
    /* concentric and equal circles; external tangency between circles */
    const int c2 = hem_sketch_point(&s, 0.03, 0.01), c3 = hem_sketch_point(&s, 0.03, 0.01);
    const int ci2 = hem_sketch_circle(&s, c2, 0.003), ci3 = hem_sketch_circle(&s, c3, 0.006);
    hem_sketch_constrain(&s, HEM_SKC_CONCENTRIC, ci2, ci3, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_DIAMETER, ci3, -1, -1, 0.010);
    const int c4 = hem_sketch_point(&s, 0.015, 0.01);
    const int ci4 = hem_sketch_circle(&s, c4, 0.004);
    hem_sketch_constrain(&s, HEM_SKC_EQUAL, ci4, ci, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_TANGENT, ci4, ci, -1, 0);
    r = solve(&s, 0);
    CHECK(r.status == HEM_SK_UNDER);
    CHECK_NEAR(dist(&s, c2, c3), 0.0, 1e-12);
    CHECK_NEAR(s.ent[ci3].radius, 0.005, 1e-12);
    CHECK_NEAR(s.ent[ci4].radius, 0.005, 1e-12);
    CHECK_NEAR(dist(&s, c4, c), 0.010, 1e-12);
    hem_solve_report_free(&r);
    hem_sketch_free(&s);
}

static void test_lines(void) {
    HemSketch s;
    hem_sketch_init(&s);
    const int a = hem_sketch_point(&s, 0, 0), b = hem_sketch_point(&s, 1, 0.1);
    const int c = hem_sketch_point(&s, 0.2, 0.5), d = hem_sketch_point(&s, 0.9, 1.3);
    const int l1 = hem_sketch_line(&s, a, b), l2 = hem_sketch_line(&s, c, d);
    hem_sketch_constrain(&s, HEM_SKC_FIX, a, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, l1, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_ANGLE, l1, l2, -1, PI / 3.0);
    hem_sketch_constrain(&s, HEM_SKC_EQUAL, l1, l2, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_COINCIDENT, b, c, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_LENGTH, l1, -1, -1, 1.0);
    HemSolveReport r = solve(&s, 0);
    CHECK(r.status == HEM_SK_WELL);
    CHECK_NEAR(px(&s, d), 1.5, 1e-12);
    CHECK_NEAR(py(&s, d), sqrt(3.0) / 2.0, 1e-12);
    hem_solve_report_free(&r);
    /* symmetric points about a vertical line, a midpoint, perpendicular, parallel, collinear */
    HemSketch t;
    hem_sketch_init(&t);
    const int m0 = hem_sketch_point(&t, 0, -1), m1 = hem_sketch_point(&t, 0.1, 1);
    const int axis = hem_sketch_line(&t, m0, m1);
    const int q0 = hem_sketch_point(&t, -0.7, 0.3), q1 = hem_sketch_point(&t, 0.5, 0.2);
    hem_sketch_constrain(&t, HEM_SKC_FIX, m0, -1, -1, 0);
    hem_sketch_constrain(&t, HEM_SKC_VERTICAL, axis, -1, -1, 0);
    hem_sketch_constrain(&t, HEM_SKC_SYMMETRIC, q0, q1, axis, 0);
    r = solve(&t, 0);
    CHECK_NEAR(px(&t, q0), -px(&t, q1), 1e-12);
    CHECK_NEAR(py(&t, q0), py(&t, q1), 1e-12);
    hem_solve_report_free(&r);
    const int mp = hem_sketch_point(&t, 0.3, 0.3);
    hem_sketch_constrain(&t, HEM_SKC_MIDPOINT, mp, axis, -1, 0);
    const int n0 = hem_sketch_point(&t, 1, 1), n1 = hem_sketch_point(&t, 2, 1.4);
    const int n2 = hem_sketch_point(&t, 1, 2), n3 = hem_sketch_point(&t, 2, 2.1);
    const int ln = hem_sketch_line(&t, n0, n1), lp = hem_sketch_line(&t, n2, n3);
    const int n4 = hem_sketch_point(&t, 3, 1.2), n5 = hem_sketch_point(&t, 4, 1.9);
    const int lc = hem_sketch_line(&t, n4, n5);
    hem_sketch_constrain(&t, HEM_SKC_PERPENDICULAR, ln, axis, -1, 0);
    hem_sketch_constrain(&t, HEM_SKC_PARALLEL, lp, ln, -1, 0);
    hem_sketch_constrain(&t, HEM_SKC_COLLINEAR, lc, ln, -1, 0);
    r = solve(&t, 0);
    CHECK(r.status == HEM_SK_UNDER);
    CHECK_NEAR(px(&t, mp), 0.0, 1e-12);
    CHECK_NEAR(py(&t, n0), py(&t, n1), 1e-12);
    CHECK_NEAR(py(&t, n2), py(&t, n3), 1e-12);
    CHECK_NEAR(py(&t, n4), py(&t, n0), 1e-12);
    CHECK_NEAR(py(&t, n5), py(&t, n0), 1e-12);
    /* a driven dimension measures and does not constrain */
    const int dof = r.dof;
    const int dm = hem_sketch_constrain(&t, HEM_SKC_DISTANCE, m0, mp, -1, 0);
    t.con[dm].driving = 0;
    hem_solve_report_free(&r);
    r = solve(&t, 0);
    CHECK(r.dof == dof);
    CHECK_NEAR(t.con[dm].value, dist(&t, m0, mp), 1e-12);
    hem_solve_report_free(&r);
    hem_sketch_free(&t);
    hem_sketch_free(&s);
}

static void test_ellipse_and_splines(void) {
    HemSketch s;
    hem_sketch_init(&s);
    const int c = hem_sketch_point(&s, 0, 0), m = hem_sketch_point(&s, 2, 0.1);
    const int el = hem_sketch_ellipse(&s, c, m, 1.0);
    const int q = hem_sketch_point(&s, 0.3, 1.4);
    hem_sketch_constrain(&s, HEM_SKC_FIX, c, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_FIX, m, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_POINT_ON, q, el, -1, 0);
    HemSolveReport r = solve(&s, 0);
    CHECK(r.status == HEM_SK_UNDER);
    {
        const double a = hypot(2, 0.1), ux = 2 / a, uy = 0.1 / a;
        const double x = px(&s, q) * ux + py(&s, q) * uy, y = -px(&s, q) * uy + py(&s, q) * ux;
        CHECK_NEAR(x * x / (a * a) + y * y / (s.ent[el].radius * s.ent[el].radius), 1.0, 1e-9);
    }
    hem_solve_report_free(&r);
    /* a line tangent to the ellipse */
    const int t0 = hem_sketch_point(&s, -3, 1.3), t1 = hem_sketch_point(&s, 3, 1.2);
    const int lt = hem_sketch_line(&s, t0, t1);
    hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, lt, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_TANGENT, lt, el, -1, 0);
    r = solve(&s, 0);
    CHECK(r.status == HEM_SK_UNDER);
    hem_solve_report_free(&r);
    /* two cubic splines meeting with curvature continuity, and a point on one of them */
    int cp1[4], cp2[4];
    const double xs[7] = {0, 1, 2, 3, 4, 5, 6}, ys[7] = {0, 1, 1.2, 0.5, -0.3, 0.2, 1};
    for (int i = 0; i < 4; ++i) {
        cp1[i] = hem_sketch_point(&s, 10 + xs[i], ys[i]);
    }
    cp2[0] = cp1[3];
    for (int i = 1; i < 4; ++i) {
        cp2[i] = hem_sketch_point(&s, 10 + xs[i + 3], ys[i + 3]);
    }
    const int sp1 = hem_sketch_spline(&s, 3, 4, cp1, NULL, NULL);
    const int sp2 = hem_sketch_spline(&s, 3, 4, cp2, NULL, NULL);
    for (int i = 0; i < 4; ++i) {
        hem_sketch_constrain(&s, HEM_SKC_FIX, cp1[i], -1, -1, 0);
    }
    hem_sketch_constrain(&s, HEM_SKC_FIX, cp2[3], -1, -1, 0);
    const int g2 = hem_sketch_constrain(&s, HEM_SKC_CURVATURE, sp1, sp2, -1, 0);
    CHECK(s.con[g2].end_a == 1 && s.con[g2].end_b == 0);
    const int on = hem_sketch_point(&s, 13.5, 0.0);
    hem_sketch_constrain(&s, HEM_SKC_POINT_ON, on, sp2, -1, 0);
    r = solve(&s, 0);
    for (int i = 0; i < r.n_redundant; ++i)
        printf(" redundant %s %s\n", s.con[r.redundant[i]].name,
               hem_sketch_con_name(s.con[r.redundant[i]].kind));
    CHECK(r.status == HEM_SK_UNDER);
    hem_solve_report_free(&r);
    /* G1: the shared control polygon legs are collinear; G2: equal curvature at the joint */
    {
        const double ax = px(&s, cp1[3]) - px(&s, cp1[2]), ay = py(&s, cp1[3]) - py(&s, cp1[2]);
        const double bx = px(&s, cp2[1]) - px(&s, cp2[0]), by = py(&s, cp2[1]) - py(&s, cp2[0]);
        CHECK(fabs(ax * by - ay * bx) / (hypot(ax, ay) * hypot(bx, by)) <= 1e-12);
        double k[2];
        for (int j = 0; j < 2; ++j) {
            const int *cp = j == 0 ? cp1 : cp2;
            HemNurbs nb;
            CHECK(hem_nurbs_alloc(&nb, 2, 3, 4) == 0);
            for (int i = 0; i < 4; ++i) {
                nb.ctrl[2 * i] = px(&s, cp[i]);
                nb.ctrl[2 * i + 1] = py(&s, cp[i]);
            }
            hem_nurbs_uniform_knots(&nb);
            HemCurve2 cv = hem_curve2_nurbs(nb);
            k[j] = hem_curve2_curvature(&cv, j == 0 ? 1.0 : 0.0);
            hem_curve2_free(&cv);
        }
        CHECK(fabs(k[0] - k[1]) <= 1e-9 * (1.0 + fabs(k[0])));
        double t;
        HemNurbs nb;
        CHECK(hem_nurbs_alloc(&nb, 2, 3, 4) == 0);
        for (int i = 0; i < 4; ++i) {
            nb.ctrl[2 * i] = px(&s, cp2[i]);
            nb.ctrl[2 * i + 1] = py(&s, cp2[i]);
        }
        hem_nurbs_uniform_knots(&nb);
        HemCurve2 cv = hem_curve2_nurbs(nb);
        const double qon[2] = {px(&s, on), py(&s, on)};
        CHECK(hem_curve2_closest(&cv, qon, &t) <= RES);
        hem_curve2_free(&cv);
    }
    hem_sketch_free(&s);
}

static void test_drag(void) {
    HemSketch s;
    hem_sketch_init(&s);
    const int a = hem_sketch_point(&s, 0, 0), b = hem_sketch_point(&s, 1, 0);
    const int l = hem_sketch_line(&s, a, b);
    hem_sketch_constrain(&s, HEM_SKC_FIX, a, -1, -1, 0);
    hem_sketch_constrain(&s, HEM_SKC_LENGTH, l, -1, -1, 1.0);
    HemSolveOptions o;
    hem_solve_options_init(&o);
    o.drag = b;
    o.drag_to[0] = 0.0;
    o.drag_to[1] = 3.0; /* can only get to (0, 1) */
    HemSolveReport r;
    CHECK(hem_sketch_solve(&s, &o, &r) == 0);
    CHECK_NEAR(px(&s, b), 0.0, 1e-9);
    CHECK_NEAR(py(&s, b), 1.0, 1e-9);
    hem_solve_report_free(&r);
    o.drag_to[0] = 0.5;
    o.drag_to[1] = 0.5; /* free direction: the point follows the circle */
    CHECK(hem_sketch_solve(&s, &o, &r) == 0);
    CHECK_NEAR(hypot(px(&s, b), py(&s, b)), 1.0, 1e-9);
    CHECK(px(&s, b) > 0.6 && py(&s, b) > 0.6);
    hem_solve_report_free(&r);
    hem_sketch_free(&s);
}

static void test_checks(void) {
    HemSketch s;
    hem_sketch_init(&s);
    const int a = hem_sketch_point(&s, 0, 0), b = hem_sketch_point(&s, 1, 0);
    const int l = hem_sketch_line(&s, a, b);
    char err[256];
    CHECK(hem_sketch_check(&s, err, sizeof err) == 0);
    hem_sketch_constrain(&s, HEM_SKC_PARALLEL, l, l, -1, 0);
    CHECK(hem_sketch_check(&s, err, sizeof err) != 0);
    CHECK(strstr(err, "parallel") != NULL);
    s.n_con = 0;
    hem_sketch_constrain(&s, HEM_SKC_LENGTH, l, -1, -1, -2.0);
    CHECK(hem_sketch_check(&s, err, sizeof err) != 0);
    HemSolveReport r;
    CHECK(hem_sketch_solve(&s, NULL, &r) == -1);
    hem_solve_report_free(&r);
    s.n_con = 0;
    s.ent[a].at[0] = NAN;
    CHECK(hem_sketch_check(&s, err, sizeof err) != 0);
    CHECK(hem_sketch_con_from_name("tangent") == HEM_SKC_TANGENT);
    CHECK(hem_sketch_kind_from_name("ellipse") == HEM_SK_ELLIPSE);
    CHECK(hem_sketch_con_from_name("nonsense") == -1);
    hem_sketch_free(&s);
}

static void test_chain(void) {
    /* 100 lines in a zig-zag chain with lengths and angles: 200 entities, fully defined */
    HemSketch s;
    hem_sketch_init(&s);
    int prev = hem_sketch_point(&s, 0, 0);
    hem_sketch_constrain(&s, HEM_SKC_FIX, prev, -1, -1, 0);
    int prev_line = -1;
    for (int i = 0; i < 100; ++i) {
        const int p = hem_sketch_point(&s, 0.01 * (i + 1) + 0.001 * (i % 3), 0.004 * (i % 2));
        const int l = hem_sketch_line(&s, prev, p);
        hem_sketch_constrain(&s, HEM_SKC_LENGTH, l, -1, -1, 0.0105);
        if (prev_line < 0) {
            hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, l, -1, -1, 0);
        } else {
            hem_sketch_constrain(&s, HEM_SKC_ANGLE, prev_line, l, -1, i % 2 ? 0.3 : -0.3);
        }
        prev = p;
        prev_line = l;
    }
    HemSolveReport r = solve(&s, 0);
    CHECK(r.status == HEM_SK_WELL && r.dof == 0);
    CHECK(s.n_ent == 201);
    hem_solve_report_free(&r);
    hem_sketch_free(&s);
}

/* Angles wrap in closed form (a loop of 2 pi steps never ended for inf or |a| > 1e16), and a
 * sketch whose lines lie far out still solves or fails in bounded time. */
static void test_wrap_and_far_geometry(void) {
    CHECK(isinf(hem_solver_wrap(INFINITY)) && hem_solver_wrap(INFINITY) > 0.0);
    CHECK(isinf(hem_solver_wrap(-INFINITY)));
    CHECK(isnan(hem_solver_wrap(NAN)));
    const double big[4] = {1e300, -1e17, 1e16 + 3.0, -1e300};
    for (int i = 0; i < 4; ++i) {
        const double w = hem_solver_wrap(big[i]);
        CHECK(w > -PI && w <= PI);
    }
    CHECK_NEAR(hem_solver_wrap(0.5), 0.5, 1e-15);
    CHECK_NEAR(hem_solver_wrap(PI), PI, 1e-15);
    CHECK_NEAR(hem_solver_wrap(-PI), PI, 1e-15);
    CHECK_NEAR(hem_solver_wrap(3.0 * PI), PI, 1e-12);
    CHECK_NEAR(hem_solver_wrap(-2.5 * PI), -0.5 * PI, 1e-12);
    CHECK_NEAR(hem_solver_wrap(7.0), 7.0 - 2.0 * PI, 1e-12);
    CHECK_NEAR(hem_solver_wrap(-7.0), -7.0 + 2.0 * PI, 1e-12);
    /* an angle between two lines with coordinates near 1e300 and 1e17: returns */
    const double far[2] = {1e300, 1e17};
    for (int k = 0; k < 2; ++k) {
        const double f = far[k];
        HemSketch s;
        hem_sketch_init(&s);
        const int a = hem_sketch_point(&s, f, -f), b = hem_sketch_point(&s, -f, f * 0.5);
        const int c = hem_sketch_point(&s, 0.3 * f, f), d = hem_sketch_point(&s, -f, -0.7 * f);
        const int l1 = hem_sketch_line(&s, a, b), l2 = hem_sketch_line(&s, c, d);
        hem_sketch_constrain(&s, HEM_SKC_ANGLE, l1, l2, -1, 1e17);
        hem_sketch_constrain(&s, HEM_SKC_ANGLE, l1, l2, -1, PI / 3.0);
        HemSolveOptions o;
        hem_solve_options_init(&o);
        HemSolveReport r;
        (void)hem_sketch_solve(&s, &o, &r); /* any outcome, as long as it returns */
        CHECK(1);
        hem_solve_report_free(&r);
        hem_sketch_free(&s);
    }
}

int main(void) {
    RUN_TEST(test_wrap_and_far_geometry);
    RUN_TEST(test_free_and_minimal_move);
    RUN_TEST(test_rectangle);
    RUN_TEST(test_triangle);
    RUN_TEST(test_circles_and_arcs);
    RUN_TEST(test_lines);
    RUN_TEST(test_ellipse_and_splines);
    RUN_TEST(test_drag);
    RUN_TEST(test_checks);
    RUN_TEST(test_chain);
    return TEST_EXIT();
}
