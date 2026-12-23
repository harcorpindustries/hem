/*
 * Curves and NURBS (src/cad/nurbs.c, src/cad/curve2d.c):
 *
 *   - basis functions against The NURBS Book's Example 2.3, partition of unity;
 *   - rational arcs stay on their circle within 1e-15 relative, ellipses on their ellipse;
 *   - derivatives against central differences on a rational cubic;
 *   - knot insertion, degree elevation, knot removal, split and reversal leave the curve
 *     unchanged (points compared along it);
 *   - lengths: arcs exactly, the ellipse with semi-axes 2 and 1 against its known perimeter;
 *   - closest points against dense sampling; exact boxes;
 *   - intersections: crossing, touching, parallel and overlapping segments (decided exactly),
 *     line and circle including tangency, two circles, arc ranges, ellipse and spline cases;
 *   - offsets: exact for lines and arcs, within tolerance for ellipses and splines;
 *   - tessellation never strays more than its chord tolerance from the curve.
 */
#include "hem_test.h"

#include "cad/curve2d.h"
#include "cad/nurbs.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

static void test_basis(void) {
    /* Example 2.3: U = {0,0,0,1,2,3,4,4,5,5,5}, p = 2, u = 5/2: span 4,
     * N_{2,2} = 1/8, N_{3,2} = 6/8, N_{4,2} = 1/8 */
    HemNurbs c;
    CHECK(hem_nurbs_alloc(&c, 2, 2, 8) == 0);
    const double U[11] = {0, 0, 0, 1, 2, 3, 4, 4, 5, 5, 5};
    memcpy(c.knots, U, sizeof U);
    const int span = hem_nurbs_span(&c, 2.5);
    CHECK(span == 4);
    double N[3];
    hem_nurbs_basis(c.knots, span, 2.5, 2, N);
    CHECK_NEAR(N[0], 1.0 / 8.0, 1e-16);
    CHECK_NEAR(N[1], 6.0 / 8.0, 1e-16);
    CHECK_NEAR(N[2], 1.0 / 8.0, 1e-16);
    /* partition of unity everywhere, and the end spans */
    for (int i = 0; i <= 100; ++i) {
        const double u = 5.0 * i / 100.0;
        const int s = hem_nurbs_span(&c, u);
        hem_nurbs_basis(c.knots, s, u, 2, N);
        CHECK_NEAR(N[0] + N[1] + N[2], 1.0, 1e-15);
        CHECK(s >= 2 && s <= 7);
    }
    CHECK(hem_nurbs_span(&c, 5.0) == 7);
    char err[128];
    CHECK(hem_nurbs_check(&c, err, sizeof err) == 0);
    c.knots[5] = 0.5; /* decreasing */
    CHECK(hem_nurbs_check(&c, err, sizeof err) != 0);
    hem_nurbs_free(&c);
}

static void test_arcs_exact(void) {
    const double ctr[2] = {0.3, -1.7};
    for (int k = 1; k <= 8; ++k) {
        const double a0 = 0.1 * k, a1 = a0 + 2.0 * PI * k / 8.0;
        HemNurbs n;
        CHECK(hem_nurbs_arc(&n, 2, ctr, NULL, NULL, 2.5, a0, a1) == 0);
        double worst = 0.0;
        for (int i = 0; i <= 1000; ++i) {
            double p[2];
            hem_nurbs_eval(&n, i / 1000.0, 0, p);
            worst = fmax(worst, fabs(hypot(p[0] - ctr[0], p[1] - ctr[1]) - 2.5) / 2.5);
        }
        CHECK(worst <= 1e-15);
        double e0[2], e1[2];
        hem_nurbs_eval(&n, 0.0, 0, e0);
        hem_nurbs_eval(&n, 1.0, 0, e1);
        CHECK_NEAR(e0[0], ctr[0] + 2.5 * cos(a0), 1e-15);
        CHECK_NEAR(e1[1], ctr[1] + 2.5 * sin(a1), 1e-15);
        hem_nurbs_free(&n);
    }
    /* an ellipse through its rational form stays on the ellipse */
    HemCurve2 e = hem_curve2_ellipse(ctr, 3.0, 1.0, 0.4, 0.0, 2.0 * PI);
    HemNurbs n;
    CHECK(hem_curve2_to_nurbs(&e, &n) == 0);
    double worst = 0.0;
    for (int i = 0; i <= 1000; ++i) {
        double p[2];
        hem_nurbs_eval(&n, i / 1000.0, 0, p);
        const double dx = p[0] - ctr[0], dy = p[1] - ctr[1];
        const double x = cos(0.4) * dx + sin(0.4) * dy, y = -sin(0.4) * dx + cos(0.4) * dy;
        worst = fmax(worst, fabs(x * x / 9.0 + y * y - 1.0));
    }
    CHECK(worst <= 4e-15);
    hem_nurbs_free(&n);
}

/* a rational cubic with uneven knots and weights */
static void make_spline(HemNurbs *c) {
    (void)hem_nurbs_alloc(c, 2, 3, 7);
    const double P[7][2] = {{0, 0}, {1, 2}, {3, 3}, {4, 0}, {6, -1}, {7, 2}, {9, 1}};
    const double W[7] = {1, 0.5, 2, 1, 1.5, 0.8, 1};
    const double U[11] = {0, 0, 0, 0, 0.2, 0.5, 0.55, 1, 1, 1, 1};
    memcpy(c->ctrl, P, sizeof P);
    memcpy(c->w, W, sizeof W);
    memcpy(c->knots, U, sizeof U);
}

static double max_gap(const HemNurbs *a, const HemNurbs *b) {
    double g = 0.0;
    for (int i = 0; i <= 400; ++i) {
        const double u = i / 400.0;
        double p[2], q[2];
        hem_nurbs_eval(a, u, 0, p);
        hem_nurbs_eval(b, u, 0, q);
        g = fmax(g, hypot(p[0] - q[0], p[1] - q[1]));
    }
    return g;
}

static void test_derivatives(void) {
    HemNurbs c;
    make_spline(&c);
    const double h = 1e-5;
    for (int i = 1; i < 50; ++i) {
        const double u = i / 50.0 + 0.003;
        double e[6], a[6], b[6];
        hem_nurbs_eval(&c, u, 2, e);
        hem_nurbs_eval(&c, u - h, 2, a);
        hem_nurbs_eval(&c, u + h, 2, b);
        for (int d = 0; d < 2; ++d) {
            CHECK_NEAR(e[2 + d], (b[d] - a[d]) / (2 * h), 1e-5 * (1 + fabs(e[2 + d])));
            CHECK_NEAR(e[4 + d], (b[2 + d] - a[2 + d]) / (2 * h), 1e-4 * (1 + fabs(e[4 + d])));
        }
    }
    hem_nurbs_free(&c);
}

static void test_knot_ops(void) {
    HemNurbs c, k;
    make_spline(&c);
    CHECK(hem_nurbs_copy(&k, &c) == 0);
    CHECK(hem_nurbs_insert_knot(&k, 0.37, 2) == 0);
    CHECK(k.n == c.n + 2);
    CHECK(max_gap(&c, &k) <= 1e-14);
    CHECK(hem_nurbs_insert_knot(&k, 0.37, 2) != 0); /* would exceed the degree */
    CHECK(hem_nurbs_remove_knot(&k, 0.37, 2, 1e-12) == 2);
    CHECK(k.n == c.n);
    CHECK(max_gap(&c, &k) <= 1e-13);
    hem_nurbs_free(&k);
    /* elevation */
    CHECK(hem_nurbs_copy(&k, &c) == 0);
    CHECK(hem_nurbs_elevate(&k, 2) == 0);
    CHECK(k.degree == 5);
    CHECK(max_gap(&c, &k) <= 1e-13);
    /* each interior knot of multiplicity 1 keeps multiplicity 1 + 2 */
    CHECK(k.n == c.n + 2 * (c.n - c.degree)); /* (spans) * t extra points */
    char err[128];
    CHECK(hem_nurbs_check(&k, err, sizeof err) == 0);
    hem_nurbs_free(&k);
    /* split and reverse */
    HemNurbs l, r;
    CHECK(hem_nurbs_split(&c, 0.42, &l, &r) == 0);
    double g = 0.0;
    for (int i = 0; i <= 200; ++i) {
        const double u = 0.42 * i / 200.0, v = 0.42 + 0.58 * i / 200.0;
        double p[2], q[2];
        hem_nurbs_eval(&c, u, 0, p);
        hem_nurbs_eval(&l, u, 0, q);
        g = fmax(g, hypot(p[0] - q[0], p[1] - q[1]));
        hem_nurbs_eval(&c, v, 0, p);
        hem_nurbs_eval(&r, v, 0, q);
        g = fmax(g, hypot(p[0] - q[0], p[1] - q[1]));
    }
    CHECK(g <= 1e-14);
    CHECK(hem_nurbs_check(&l, err, sizeof err) == 0);
    CHECK(hem_nurbs_check(&r, err, sizeof err) == 0);
    hem_nurbs_free(&l);
    hem_nurbs_free(&r);
    CHECK(hem_nurbs_copy(&k, &c) == 0);
    hem_nurbs_reverse(&k);
    g = 0.0;
    for (int i = 0; i <= 200; ++i) {
        double p[2], q[2];
        hem_nurbs_eval(&c, i / 200.0, 0, p);
        hem_nurbs_eval(&k, 1.0 - i / 200.0, 0, q);
        g = fmax(g, hypot(p[0] - q[0], p[1] - q[1]));
    }
    CHECK(g <= 1e-14);
    hem_nurbs_free(&k);
    hem_nurbs_free(&c);
}

static void test_length_box_closest(void) {
    const double o[2] = {1, 2};
    HemCurve2 arc = hem_curve2_arc(o, 2.0, 0.5, 2.0);
    CHECK_NEAR(hem_curve2_length(&arc), 3.0, 1e-15);
    HemCurve2 e = hem_curve2_ellipse(o, 2.0, 1.0, 0.3, 0.0, 2.0 * PI);
    /* perimeter of the ellipse with semi-axes 2 and 1 (complete elliptic integral) */
    CHECK_NEAR(hem_curve2_length(&e), 9.688448220547675, 1e-12);
    /* the NURBS form of the ellipse has the same length */
    HemNurbs n;
    CHECK(hem_curve2_to_nurbs(&e, &n) == 0);
    HemCurve2 en = hem_curve2_nurbs(n);
    CHECK_NEAR(hem_curve2_length(&en), 9.688448220547675, 1e-11);
    /* boxes: exact for the ellipse, from 100000 samples */
    double lo[2], hi[2], slo[2] = {INFINITY, INFINITY}, shi[2] = {-INFINITY, -INFINITY};
    hem_curve2_box(&e, lo, hi);
    for (int i = 0; i < 100000; ++i) {
        double p[2];
        hem_curve2_point(&e, 2.0 * PI * i / 100000.0, p);
        slo[0] = fmin(slo[0], p[0]);
        slo[1] = fmin(slo[1], p[1]);
        shi[0] = fmax(shi[0], p[0]);
        shi[1] = fmax(shi[1], p[1]);
    }
    CHECK(lo[0] <= slo[0] && lo[0] > slo[0] - 1e-8);
    CHECK(hi[1] >= shi[1] && hi[1] < shi[1] + 1e-8);
    HemCurve2 quarter = hem_curve2_arc(o, 1.0, 0.0, PI / 2.0);
    hem_curve2_box(&quarter, lo, hi);
    CHECK_NEAR(lo[0], 1.0, 1e-15);
    CHECK_NEAR(hi[0], 2.0, 1e-15);
    CHECK_NEAR(hi[1], 3.0, 1e-15);
    /* closest points against dense sampling */
    HemNurbs s;
    make_spline(&s);
    HemCurve2 sp = hem_curve2_nurbs(s);
    const HemCurve2 *curves[3] = {&e, &en, &sp};
    for (int ci = 0; ci < 3; ++ci) {
        double t0, t1;
        hem_curve2_domain(curves[ci], &t0, &t1);
        for (int k = 0; k < 20; ++k) {
            const double q[2] = {-2.0 + 0.6 * k, 3.0 - 0.3 * k};
            double t;
            const double d = hem_curve2_closest(curves[ci], q, &t);
            double best = INFINITY;
            for (int i = 0; i <= 20000; ++i) {
                double p[2];
                hem_curve2_point(curves[ci], t0 + (t1 - t0) * i / 20000.0, p);
                best = fmin(best, hypot(p[0] - q[0], p[1] - q[1]));
            }
            CHECK(d <= best + 1e-12);
            CHECK(d >= best - 1e-3); /* the sampling's own resolution */
        }
    }
    hem_curve2_free(&en);
    hem_curve2_free(&sp);
}

static void test_intersections(void) {
    double ta[8], tb[8];
    const double tol = 1e-9;
    /* crossing segments */
    const double a0[2] = {0, 0}, a1[2] = {2, 2}, b0[2] = {0, 2}, b1[2] = {2, 0};
    HemCurve2 A = hem_curve2_line(a0, a1), B = hem_curve2_line(b0, b1);
    CHECK(hem_curve2_intersect(&A, &B, tol, ta, tb, 8) == 1);
    CHECK_NEAR(ta[0], 0.5, 1e-15);
    CHECK_NEAR(tb[0], 0.5, 1e-15);
    /* touching at an end exactly, and missing by one ulp */
    const double c0[2] = {1, 1}, c1[2] = {3, -5};
    HemCurve2 C = hem_curve2_line(c0, c1);
    CHECK(hem_curve2_intersect(&A, &C, tol, ta, tb, 8) == 1);
    CHECK(ta[0] == 0.5 && tb[0] == 0.0);
    const double d0[2] = {nextafter(1.0, 2.0), 1.0}, d1[2] = {3, -5};
    HemCurve2 D = hem_curve2_line(d0, d1);
    CHECK(hem_curve2_intersect(&A, &D, tol, ta, tb, 8) == 0);
    /* parallel and collinear overlapping */
    const double e0[2] = {0, 1}, e1[2] = {2, 3};
    HemCurve2 E = hem_curve2_line(e0, e1);
    CHECK(hem_curve2_intersect(&A, &E, tol, ta, tb, 8) == 0);
    const double f0[2] = {1, 1}, f1[2] = {5, 5};
    HemCurve2 F = hem_curve2_line(f0, f1);
    CHECK(hem_curve2_intersect(&A, &F, tol, ta, tb, 8) == -1);
    CHECK_NEAR(ta[0], 0.5, 1e-15);
    CHECK_NEAR(ta[1], 1.0, 1e-15);
    CHECK_NEAR(tb[1], 0.25, 1e-15);
    /* line and circle: two points, tangency, miss */
    const double o[2] = {0, 0};
    HemCurve2 circ = hem_curve2_circle(o, 1.0);
    const double l0[2] = {-2, 0.6}, l1[2] = {2, 0.6};
    HemCurve2 L = hem_curve2_line(l0, l1);
    CHECK(hem_curve2_intersect(&L, &circ, tol, ta, tb, 8) == 2);
    for (int i = 0; i < 2; ++i) {
        double p[2], q[2];
        hem_curve2_point(&L, ta[i], p);
        hem_curve2_point(&circ, tb[i], q);
        CHECK(hypot(p[0] - q[0], p[1] - q[1]) <= 1e-15);
        CHECK_NEAR(fabs(p[0]), 0.8, 1e-15);
    }
    const double t0[2] = {-2, 1}, t1[2] = {2, 1};
    HemCurve2 T = hem_curve2_line(t0, t1);
    CHECK(hem_curve2_intersect(&T, &circ, tol, ta, tb, 8) == 1);
    CHECK_NEAR(tb[0], PI / 2.0, 1e-12);
    CHECK(hem_curve2_intersect(&circ, &T, tol, ta, tb, 8) == 1); /* either order */
    CHECK_NEAR(ta[0], PI / 2.0, 1e-12);
    CHECK_NEAR(tb[0], 0.5, 1e-12);
    /* an arc only where its range is */
    HemCurve2 upper = hem_curve2_arc(o, 1.0, 0.0, PI / 2.0);
    CHECK(hem_curve2_intersect(&L, &upper, tol, ta, tb, 8) == 1);
    /* two circles; externally tangent circles */
    const double o2[2] = {1.2, 0};
    HemCurve2 c2 = hem_curve2_circle(o2, 1.0);
    CHECK(hem_curve2_intersect(&circ, &c2, tol, ta, tb, 8) == 2);
    const double o3[2] = {2.0, 0};
    HemCurve2 c3 = hem_curve2_circle(o3, 1.0);
    CHECK(hem_curve2_intersect(&circ, &c3, tol, ta, tb, 8) == 1);
    CHECK_NEAR(ta[0], 0.0, 1e-12);
    CHECK_NEAR(tb[0], PI, 1e-12);
    /* the same circle: overlap */
    HemCurve2 half = hem_curve2_arc(o, 1.0, 1.0, 4.0);
    CHECK(hem_curve2_intersect(&upper, &half, tol, ta, tb, 8) == -1);
    CHECK_NEAR(ta[0], 1.0, 1e-12);
    CHECK_NEAR(ta[1], PI / 2.0, 1e-12);
    /* ellipse and line: x^2/4 + y^2 = 1 with y = 0.5 at x = +-sqrt(3) */
    HemCurve2 el = hem_curve2_ellipse(o, 2.0, 1.0, 0.0, 0.0, 2.0 * PI);
    const double m0[2] = {-3, 0.5}, m1[2] = {3, 0.5};
    HemCurve2 M = hem_curve2_line(m0, m1);
    CHECK(hem_curve2_intersect(&M, &el, tol, ta, tb, 8) == 2);
    for (int i = 0; i < 2; ++i) {
        double p[2];
        hem_curve2_point(&M, ta[i], p);
        CHECK_NEAR(fabs(p[0]), sqrt(3.0), 1e-12);
        hem_curve2_point(&el, tb[i], p);
        CHECK_NEAR(p[1], 0.5, 1e-12);
    }
    /* tangent line on the ellipse's top */
    const double n0[2] = {-3, 1}, n1[2] = {3, 1};
    HemCurve2 N = hem_curve2_line(n0, n1);
    const int nt = hem_curve2_intersect(&N, &el, 1e-9, ta, tb, 8);
    CHECK(nt == 1);
    if (nt == 1) {
        double p[2];
        hem_curve2_point(&N, ta[0], p);
        CHECK(fabs(p[0]) <= 1e-4); /* the contact, within sqrt(2 R tol) of x = 0 */
    }
    /* ellipse and circle: four points */
    HemCurve2 c15 = hem_curve2_circle(o, 1.5);
    CHECK(hem_curve2_intersect(&el, &c15, tol, ta, tb, 8) == 4);
    /* spline against a horizontal line, counted by sign changes of y - 1 */
    HemNurbs s;
    make_spline(&s);
    HemCurve2 sp = hem_curve2_nurbs(s);
    const double h0[2] = {-1, 1.3}, h1[2] = {10, 1.3};
    HemCurve2 H = hem_curve2_line(h0, h1);
    int changes = 0;
    double prev = 0.0;
    for (int i = 0; i <= 100000; ++i) {
        double p[2];
        hem_curve2_point(&sp, i / 100000.0, p);
        if (i > 0 && (p[1] - 1.3) * prev < 0.0) {
            ++changes;
        }
        prev = p[1] - 1.3;
    }
    const int ns = hem_curve2_intersect(&sp, &H, tol, ta, tb, 8);
    CHECK(ns == changes);
    for (int i = 0; i < ns && i < 8; ++i) {
        double p[2];
        hem_curve2_point(&sp, ta[i], p);
        CHECK_NEAR(p[1], 1.3, 1e-9);
    }
    hem_curve2_free(&sp);
}

static void test_offsets(void) {
    const double a[2] = {0, 0}, b[2] = {3, 4};
    HemCurve2 L = hem_curve2_line(a, b), out;
    CHECK(hem_curve2_offset(&L, 0.5, 1e-9, &out) == 0);
    CHECK_NEAR(out.p0[0], -0.4, 1e-15);
    CHECK_NEAR(out.p0[1], 0.3, 1e-15);
    const double o[2] = {0, 0};
    HemCurve2 arc = hem_curve2_arc(o, 2.0, 0.0, 1.0);
    CHECK(hem_curve2_offset(&arc, 0.5, 1e-9, &out) == 0);
    CHECK_NEAR(out.r, 1.5, 1e-15); /* left of a counter-clockwise arc is inside */
    CHECK(hem_curve2_offset(&arc, 2.0, 1e-9, &out) != 0);
    /* ellipse arc and spline: within tolerance */
    HemCurve2 el = hem_curve2_ellipse(o, 3.0, 2.0, 0.2, 0.3, 2.5);
    HemNurbs s;
    make_spline(&s);
    HemCurve2 sp = hem_curve2_nurbs(s);
    const HemCurve2 *cs[2] = {&el, &sp};
    const double ds[2] = {-0.4, 0.05};
    for (int k = 0; k < 2; ++k) {
        const double tol = 1e-6;
        CHECK(hem_curve2_offset(cs[k], ds[k], tol, &out) == 0);
        double worst = 0.0;
        double t0, t1;
        hem_curve2_domain(&out, &t0, &t1);
        for (int i = 0; i <= 2000; ++i) {
            double p[2], t;
            hem_curve2_point(&out, t0 + (t1 - t0) * i / 2000.0, p);
            worst = fmax(worst, fabs(hem_curve2_closest(cs[k], p, &t) - fabs(ds[k])));
        }
        CHECK(worst <= 2 * tol);
        hem_curve2_free(&out);
    }
    hem_curve2_free(&sp);
}

static double tess_error(const HemCurve2 *c, const double *p, const double *t, int n) {
    double worst = 0.0;
    for (int i = 0; i + 1 < n; ++i) {
        for (int k = 1; k < 16; ++k) {
            double q[2];
            hem_curve2_point(c, t[i] + (t[i + 1] - t[i]) * k / 16.0, q);
            const double *a = &p[2 * i], *b = &p[2 * i + 2];
            const double d[2] = {b[0] - a[0], b[1] - a[1]};
            double s = ((q[0] - a[0]) * d[0] + (q[1] - a[1]) * d[1]) / (d[0] * d[0] + d[1] * d[1]);
            s = s < 0 ? 0 : (s > 1 ? 1 : s);
            worst = fmax(worst, hypot(q[0] - a[0] - s * d[0], q[1] - a[1] - s * d[1]));
        }
    }
    return worst;
}

static void test_tessellation(void) {
    const double o[2] = {0, 0};
    HemCurve2 circ = hem_curve2_circle(o, 1.0);
    HemCurve2 el = hem_curve2_ellipse(o, 3.0, 1.0, 0.7, 0.0, 2.0 * PI);
    HemNurbs s;
    make_spline(&s);
    HemCurve2 sp = hem_curve2_nurbs(s);
    const HemCurve2 *cs[3] = {&circ, &el, &sp};
    const double tols[3] = {1e-3, 1e-5, 1e-7};
    for (int k = 0; k < 3; ++k) {
        for (int j = 0; j < 3; ++j) {
            double *p, *t;
            const int n = hem_curve2_tessellate(cs[k], tols[j], 0.5, &p, &t);
            CHECK(n >= 2);
            CHECK(tess_error(cs[k], p, t, n) <= tols[j]);
            free(p);
            free(t);
        }
    }
    /* the circle with 1 mm chord error needs ceil(2 pi / (2 acos(0.999))) segments */
    double *p, *t;
    const int n = hem_curve2_tessellate(&circ, 1e-3, 1.0, &p, &t);
    CHECK(n - 1 == (int)ceil(2 * PI / (2 * acos(1 - 1e-3))));
    free(p);
    free(t);
    hem_curve2_free(&sp);
}

/* A tolerance far below the curve's size, or a huge parameter range, stays bounded: at most
 * about HEM_CURVE2_TESS_MAX points (the Sketch view hung zoomed far in on a big circle). */
static void test_tessellation_bounded(void) {
    const double o[2] = {1e6, -1e6};
    HemCurve2 big = hem_curve2_circle(o, 1e6);
    HemCurve2 el = hem_curve2_ellipse(o, 1e6, 1e-9, 0.3, 0.0, 2.0 * PI);
    HemCurve2 wide = hem_curve2_ellipse(o, 2.0, 1.0, 0.0, 0.0, 1e300);
    const HemCurve2 *cs[3] = {&big, &el, &wide};
    for (int k = 0; k < 3; ++k) {
        double *p = NULL, *t = NULL;
        const int n = hem_curve2_tessellate(cs[k], 1e-15, 0.2, &p, &t);
        CHECK(n >= 2 && n <= 2 * HEM_CURVE2_TESS_MAX + 4096);
        free(p);
        free(t);
        if (k < 2) {
            CHECK(isfinite(hem_curve2_length_range(cs[k], 0.0, 1.0, 1e-13)));
        }
    }
}

static void test_trim_split_check(void) {
    const double o[2] = {0, 0};
    HemCurve2 circ = hem_curve2_circle(o, 1.0), out, l, r;
    CHECK(hem_curve2_split(&circ, 1.0, &l, &r) != 0);        /* no ends */
    CHECK(hem_curve2_trim(&circ, 5.0, 5.0 + PI, &out) == 0); /* wraps */
    CHECK_NEAR(hem_curve2_length(&out), PI, 1e-14);
    HemNurbs s;
    make_spline(&s);
    HemCurve2 sp = hem_curve2_nurbs(s);
    CHECK(hem_curve2_split(&sp, 0.3, &l, &r) == 0);
    CHECK_NEAR(hem_curve2_length(&l) + hem_curve2_length(&r), hem_curve2_length(&sp), 1e-12);
    hem_curve2_free(&l);
    hem_curve2_free(&r);
    CHECK(hem_curve2_trim(&sp, 0.2, 0.7, &out) == 0);
    CHECK_NEAR(hem_curve2_length(&out), hem_curve2_length_range(&sp, 0.2, 0.7, 1e-13), 1e-12);
    hem_curve2_free(&out);
    char err[128];
    HemCurve2 bad = hem_curve2_arc(o, -1.0, 0, 1);
    CHECK(hem_curve2_check(&bad, err, sizeof err) != 0);
    const double p0[2] = {1, 1};
    HemCurve2 dot = hem_curve2_line(p0, p0);
    CHECK(hem_curve2_check(&dot, err, sizeof err) != 0);
    CHECK(hem_curve2_check(&sp, err, sizeof err) == 0);
    CHECK_NEAR(hem_curve2_curvature(&circ, 0.3), 1.0, 1e-15);
    HemCurve2 cw = circ;
    CHECK(hem_curve2_reverse(&cw) == 0);
    hem_curve2_free(&sp);
}

int main(void) {
    RUN_TEST(test_basis);
    RUN_TEST(test_arcs_exact);
    RUN_TEST(test_derivatives);
    RUN_TEST(test_knot_ops);
    RUN_TEST(test_length_box_closest);
    RUN_TEST(test_intersections);
    RUN_TEST(test_offsets);
    RUN_TEST(test_tessellation);
    RUN_TEST(test_tessellation_bounded);
    RUN_TEST(test_trim_split_check);
    return TEST_EXIT();
}
