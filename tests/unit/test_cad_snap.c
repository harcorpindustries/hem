/*
 * Snapping (src/cad/snap.c): each kind on a reference configuration, the default priority
 * (an end point beats the nearest point on a curve and the grid), a custom priority, kinds
 * turned off, the reach (a pointer just outside it does not snap, at several zooms), and the
 * nearest candidate winning within a kind.
 */
#include "hem_test.h"

#include "cad/snap.h"

#include <math.h>
#include <string.h>

#define PI 3.14159265358979323846

static HemSnapInput input(const HemCurve2 *c, int n, double x, double y, double tol) {
    HemSnapInput in;
    memset(&in, 0, sizeof in);
    in.curves = c;
    in.n_curves = n;
    in.at[0] = x;
    in.at[1] = y;
    in.tol = tol;
    return in;
}

static void test_kinds(void) {
    const double a[2] = {0, 0}, b[2] = {4, 0}, c0[2] = {2, -1}, c1[2] = {2, 3};
    const double o[2] = {10, 0};
    HemCurve2 cs[4] = {hem_curve2_line(a, b), hem_curve2_line(c0, c1), hem_curve2_circle(o, 1.0),
                       hem_curve2_arc(o, 3.0, 0.0, PI / 2.0)};
    /* endpoint */
    HemSnapInput in = input(cs, 4, 4.05, 0.04, 0.1);
    HemSnapResult r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_ENDPOINT && r.curve == 0 && r.at[0] == 4.0 && r.at[1] == 0.0);
    /* intersection (beats the midpoint of the first line at (2, 0)? they coincide: the
     * intersection is listed first after end points) */
    in = input(cs, 4, 2.03, 0.02, 0.1);
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_INTERSECTION && r.curve == 0 && r.curve2 == 1);
    CHECK_NEAR(r.at[0], 2.0, 1e-12);
    CHECK_NEAR(r.at[1], 0.0, 1e-12);
    /* midpoint of the second line (2, 1) */
    in = input(cs, 4, 2.05, 1.03, 0.1);
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_MIDPOINT && r.curve == 1);
    CHECK_NEAR(r.at[1], 1.0, 1e-12);
    /* centre */
    in = input(cs, 4, 10.02, -0.05, 0.1);
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_CENTRE && r.at[0] == 10.0);
    /* quadrant at the top of the circle */
    in = input(cs, 4, 10.03, 1.02, 0.1);
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_QUADRANT && r.curve == 2);
    CHECK_NEAR(r.at[1], 1.0, 1e-15);
    /* nearest point of the arc */
    in = input(cs, 4, 10.0 + 3.02 * cos(0.7), 3.02 * sin(0.7), 0.1);
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_NEAREST && r.curve == 3);
    CHECK_NEAR(r.t, 0.7, 1e-12);
    /* extension of the first line past its end */
    in = input(cs, 4, 5.5, 0.03, 0.1);
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_EXTENSION && r.curve == 0);
    CHECK_NEAR(r.at[1], 0.0, 1e-15);
    /* perpendicular from a start point to the first line */
    in = input(cs, 4, 1.02, 0.03, 0.1);
    in.has_from = 1;
    in.from[0] = 1.0;
    in.from[1] = 5.0;
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_PERPENDICULAR && r.curve == 0);
    CHECK_NEAR(r.at[0], 1.0, 1e-15);
    /* tangent from a start point to the circle: from (12, 0), tangent at 60 degrees */
    in = input(cs, 4, 10.5 + 0.02, sqrt(3.0) / 2.0, 0.1);
    in.has_from = 1;
    in.from[0] = 12.0;
    in.from[1] = 0.0;
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_TANGENT && r.curve == 2);
    CHECK_NEAR(r.at[0], 10.5, 1e-12);
    CHECK_NEAR(r.at[1], sqrt(3.0) / 2.0, 1e-12);
    /* aligned: level with the end (4, 0) far from any curve */
    in = input(cs, 4, 6.0, 0.05, 0.1);
    in.enabled = 1u << HEM_SNAP_ALIGNED;
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_ALIGNED && r.axis == 0 && r.at[1] == 0.0 && r.at[0] == 6.0);
    /* a free point */
    const double pts[2] = {-3.0, -3.0};
    in = input(cs, 4, -3.04, -2.97, 0.1);
    in.points = pts;
    in.n_points = 1;
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_ENDPOINT && r.point == 0 && r.curve == -1);
    /* grid */
    in = input(cs, 4, -7.24, 7.26, 0.1);
    in.grid = 0.5;
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_GRID);
    CHECK_NEAR(r.at[0], -7.0, 1e-15);
    CHECK_NEAR(r.at[1], 7.5, 1e-15);
    /* an ellipse's midpoint is at half its length */
    HemCurve2 el = hem_curve2_ellipse(o, 3.0, 1.0, 0.0, 0.0, 2.0);
    double tm0, tm1;
    hem_curve2_domain(&el, &tm0, &tm1);
    double pm[2];
    in = input(&el, 1, 0, 0, 1e9); /* everything in reach */
    in.enabled = 1u << HEM_SNAP_MIDPOINT;
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_MIDPOINT);
    CHECK_NEAR(hem_curve2_length_range(&el, tm0, r.t, 1e-13),
               hem_curve2_length_range(&el, r.t, tm1, 1e-13), 1e-9);
    hem_curve2_point(&el, r.t, pm);
    CHECK_NEAR(pm[0], r.at[0], 1e-15);
}

static void test_priority_and_reach(void) {
    const double a[2] = {0, 0}, b[2] = {1, 0};
    HemCurve2 l = hem_curve2_line(a, b);
    /* near the end: end point wins over nearest and grid */
    HemSnapInput in = input(&l, 1, 0.98, 0.01, 0.05);
    in.grid = 0.25;
    HemSnapResult r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_ENDPOINT);
    /* a custom order: grid first */
    const HemSnapKind order[2] = {HEM_SNAP_GRID, HEM_SNAP_ENDPOINT};
    in.priority = order;
    in.n_priority = 2;
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_GRID && r.at[0] == 1.0);
    /* end points off: the nearest point instead */
    in.priority = NULL;
    in.grid = 0.0;
    in.enabled = ~(1u << HEM_SNAP_ENDPOINT);
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_NEAREST);
    CHECK_NEAR(r.at[0], 0.98, 1e-15);
    /* reach: 6 px at three zooms; just outside does not snap */
    const double mpp[3] = {1e-6, 1e-3, 1.0};
    for (int z = 0; z < 3; ++z) {
        const double tol = 6.0 * mpp[z];
        HemCurve2 lz = hem_curve2_line(a, (const double[2]){1000.0 * mpp[z], 0.0});
        in = input(&lz, 1, -0.99 * tol, 0.0, tol);
        CHECK(hem_snap(&in).kind == HEM_SNAP_ENDPOINT);
        in = input(&lz, 1, -1.01 * tol, 0.0, tol);
        in.enabled = 1u << HEM_SNAP_ENDPOINT;
        CHECK(hem_snap(&in).kind == HEM_SNAP_NONE);
    }
    /* within a kind the nearest wins */
    const double c[2] = {0.03, 0}, d[2] = {0.03, 1};
    HemCurve2 two[2] = {hem_curve2_line(a, b), hem_curve2_line(c, d)};
    in = input(two, 2, 0.025, 0.001, 0.05);
    in.enabled = 1u << HEM_SNAP_ENDPOINT;
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_ENDPOINT && r.curve == 1);
    CHECK(strcmp(hem_snap_kind_name(HEM_SNAP_TANGENT), "tangent") == 0);
    /* no reach, no snap */
    in.tol = 0.0;
    r = hem_snap(&in);
    CHECK(r.kind == HEM_SNAP_NONE && r.at[0] == 0.025);
}

int main(void) {
    RUN_TEST(test_kinds);
    RUN_TEST(test_priority_and_reach);
    return TEST_EXIT();
}
