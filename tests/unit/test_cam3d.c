/*
 * The 3D view's camera maths (src/app/cam3d.c), without a window: the camera's axes at every
 * pitch, the six axis views from both sides and their screen axes (right-handed, Z up: ISO
 * 80000-2:2019), the view names and the flip to the other side, perspective and orthographic
 * projection against the picking rays, the navigation gizmo's layout and hit test, the ground
 * grid's 1-2-5 spacing, and the eased moves.
 */
#include "hem_test.h"

#include "app/cam3d.h"

#include <string.h>

static const double kPi = HEM_CAM3D_PI;

static double dot(const double a[3], const double b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* a camera at the origin's target, 10 m off, 35 degrees, on a 1600 x 900 viewport whose
 * safe area is a part of it (the lens shift is exercised too) */
static HemCam3d cam(double yaw, double pitch, int ortho) {
    HemCam3d c;
    memset(&c, 0, sizeof c);
    c.target[0] = 0.25;
    c.target[1] = -0.5;
    c.target[2] = 0.75;
    c.yaw = yaw;
    c.pitch = pitch;
    c.dist = 10.0;
    c.fov = 35.0 * kPi / 180.0;
    c.extent = 2.0;
    c.ortho = ortho;
    c.vp[0] = 0.0;
    c.vp[1] = 0.0;
    c.vp[2] = 1600.0;
    c.vp[3] = 900.0;
    c.safe[0] = 300.0;
    c.safe[1] = 60.0;
    c.safe[2] = 1000.0;
    c.safe[3] = 700.0;
    hem_cam3d_basis(&c);
    return c;
}

static void test_basis_orthonormal(void) {
    for (int ortho = 0; ortho < 2; ++ortho) {
        for (int i = -4; i <= 4; ++i) {
            const double pitch = 0.5 * kPi * i / 4.0; /* -90 .. 90 degrees, both poles */
            for (int j = 0; j < 8; ++j) {
                const HemCam3d c = cam(j * kPi / 4.0 - 2.0, pitch, ortho);
                CHECK_NEAR(dot(c.fwd, c.fwd), 1.0, 1e-12);
                CHECK_NEAR(dot(c.right, c.right), 1.0, 1e-12);
                CHECK_NEAR(dot(c.up, c.up), 1.0, 1e-12);
                CHECK_NEAR(dot(c.fwd, c.right), 0.0, 1e-12);
                CHECK_NEAR(dot(c.fwd, c.up), 0.0, 1e-12);
                CHECK_NEAR(dot(c.right, c.up), 0.0, 1e-12);
                CHECK_NEAR(c.right[2], 0.0, 1e-15); /* never rolled */
                CHECK(c.up[2] >= -1e-12);           /* never upside down */
                /* right-handed screen: right x up = towards the viewer (-fwd) */
                const double rx = c.right[1] * c.up[2] - c.right[2] * c.up[1];
                const double ry = c.right[2] * c.up[0] - c.right[0] * c.up[2];
                const double rz = c.right[0] * c.up[1] - c.right[1] * c.up[0];
                CHECK_NEAR(rx, -c.fwd[0], 1e-12);
                CHECK_NEAR(ry, -c.fwd[1], 1e-12);
                CHECK_NEAR(rz, -c.fwd[2], 1e-12);
            }
        }
    }
}

/* each axis view from each side: the eye on that side, looking back along the axis, and the
 * screen's axes as cam3d.h promises */
static void test_look_both_signs(void) {
    /* view: +x, -x, +y, -y, +z, -z; the world axis that points right and up on screen */
    static const double right[6][3] = {{0, 1, 0}, {0, -1, 0}, {-1, 0, 0},
                                       {1, 0, 0}, {1, 0, 0},  {1, 0, 0}};
    static const double up[6][3] = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1},
                                    {0, 0, 1}, {0, 1, 0}, {0, -1, 0}};
    static const char *const names[6] = {"Right", "Left", "Back", "Front", "Top", "Bottom"};
    for (int v = 0; v < 6; ++v) {
        double yaw, pitch;
        hem_cam3d_look_angles(v / 2, (v & 1) ? -1 : 1, &yaw, &pitch);
        for (int ortho = 0; ortho < 2; ++ortho) {
            const HemCam3d c = cam(yaw, pitch, ortho);
            double side[3] = {0, 0, 0};
            side[v / 2] = (v & 1) ? -1.0 : 1.0;
            CHECK_NEAR(dot(c.fwd, side), -1.0, 1e-12); /* looking towards -side */
            const double off[3] = {c.eye[0] - c.target[0], c.eye[1] - c.target[1],
                                   c.eye[2] - c.target[2]};
            CHECK(dot(off, side) > 0.0); /* the eye on that side */
            CHECK_NEAR(dot(c.right, right[v]), 1.0, 1e-12);
            CHECK_NEAR(dot(c.up, up[v]), 1.0, 1e-12);
        }
        CHECK(hem_cam3d_aligned(yaw, pitch, 1e-6) == v);
        CHECK(hem_cam3d_aligned(yaw + 2.0 * kPi, pitch, 1e-6) == v); /* a turn round */
        CHECK(strcmp(hem_cam3d_view_name(v), names[v]) == 0);
        CHECK(strlen(hem_cam3d_axis_words(v)) > 0 && strlen(hem_cam3d_side_word(v)) > 0);
    }
    CHECK(hem_cam3d_aligned(-0.9, 0.45, 1e-3) == -1);
    CHECK(strcmp(hem_cam3d_view_name(-1), "User view") == 0);
    /* the top view whatever the yaw: still Top */
    CHECK(hem_cam3d_aligned(1.234, 0.5 * kPi, 1e-6) == 4);
    /* the flip: from a view, its opposite is view ^ 1, on the other side of the same axis */
    for (int v = 0; v < 6; ++v) {
        CHECK((v ^ 1) / 2 == v / 2 && ((v ^ 1) & 1) != (v & 1));
    }
}

/* a point drawn by the view-projection matrix lands where hem_cam3d_project says, and the
 * picking ray through that pixel passes through the point (both projections) */
static void test_projection_and_rays(void) {
    static const double pts[4][3] = {
        {0.25, -0.5, 0.75}, {1.0, 0.3, -0.2}, {-0.7, 0.9, 1.4}, {0.0, 0.0, 0.0}};
    for (int ortho = 0; ortho < 2; ++ortho) {
        const HemCam3d c = cam(0.7, 0.4, ortho);
        float m[16];
        hem_cam3d_view_proj(&c, m);
        for (int k = 0; k < 4; ++k) {
            const double *p = pts[k];
            double clip[4];
            for (int r = 0; r < 4; ++r) {
                clip[r] =
                    m[0 * 4 + r] * p[0] + m[1 * 4 + r] * p[1] + m[2 * 4 + r] * p[2] + m[3 * 4 + r];
            }
            CHECK(clip[3] > 0.0);
            const double nx = clip[0] / clip[3], ny = clip[1] / clip[3], nz = clip[2] / clip[3];
            CHECK(nz > 0.0 && nz < 1.0); /* inside the depth range (WebGPU 0..1) */
            /* the matrix maps onto the whole viewport */
            const double mx = c.vp[0] + (nx + 1.0) * 0.5 * c.vp[2];
            const double my = c.vp[1] + (1.0 - ny) * 0.5 * c.vp[3];
            double px, py;
            CHECK(hem_cam3d_project(&c, p, &px, &py));
            CHECK_NEAR(px, mx, 2e-3); /* float matrix: a thousandth of a pixel */
            CHECK_NEAR(py, my, 2e-3);
            double o[3], d[3];
            hem_cam3d_ray(&c, px, py, o, d);
            CHECK_NEAR(dot(d, d), 1.0, 1e-12);
            const double w[3] = {p[0] - o[0], p[1] - o[1], p[2] - o[2]};
            const double t = dot(w, d);
            CHECK(t > 0.0); /* in front of the ray's start */
            const double q[3] = {w[0] - t * d[0], w[1] - t * d[1], w[2] - t * d[2]};
            CHECK_NEAR(sqrt(dot(q, q)), 0.0, 1e-9);
            if (ortho) {
                CHECK_NEAR(dot(d, c.fwd), 1.0, 1e-12); /* every ray parallel to the view */
            }
        }
        /* the target sits at the safe area's centre */
        double px, py;
        CHECK(hem_cam3d_project(&c, c.target, &px, &py));
        CHECK_NEAR(px, c.safe[0] + 0.5 * c.safe[2], 1e-9);
        CHECK_NEAR(py, c.safe[1] + 0.5 * c.safe[3], 1e-9);
    }
    /* switching projection keeps the scene's size at the target: one pixel is as long */
    const HemCam3d a = cam(0.3, 0.2, 0), b = cam(0.3, 0.2, 1);
    CHECK_NEAR(hem_cam3d_px_size(&a), hem_cam3d_px_size(&b), 1e-15);
    CHECK_NEAR(hem_cam3d_px_size(&a), 2.0 * 10.0 * tan(17.5 * kPi / 180.0) / 700.0, 1e-15);
    /* orthographic: a point one pixel size off the target lands one pixel away */
    const double p1[3] = {b.target[0] + b.right[0] * hem_cam3d_px_size(&b),
                          b.target[1] + b.right[1] * hem_cam3d_px_size(&b),
                          b.target[2] + b.right[2] * hem_cam3d_px_size(&b)};
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
    CHECK(hem_cam3d_project(&b, b.target, &x0, &y0) && hem_cam3d_project(&b, p1, &x1, &y1));
    CHECK_NEAR(x1 - x0, 1.0, 1e-9);
    /* the orthographic eye stays outside the scene however near the zoom */
    HemCam3d z = cam(0.3, 0.2, 1);
    z.dist = 0.01;
    hem_cam3d_basis(&z);
    CHECK(hem_cam3d_eye_dist(&z) >= 2.0 * z.extent);
}

static void test_gizmo(void) {
    /* the top view: +Z points at the viewer (drawn last, in the middle), +X to the right,
     * +Y up the screen */
    double yaw, pitch;
    hem_cam3d_look_angles(2, 1, &yaw, &pitch);
    HemCam3d c = cam(yaw, pitch, 0);
    HemGizmoEnd e[6];
    hem_gizmo_layout(&c, 100.0f, 200.0f, 40.0f, e);
    for (int i = 1; i < 6; ++i) {
        CHECK(e[i - 1].depth <= e[i].depth); /* back to front */
    }
    CHECK(e[5].view == 4);
    CHECK_NEAR(e[5].x, 100.0, 1e-4);
    CHECK_NEAR(e[5].y, 200.0, 1e-4);
    CHECK(e[0].view == 5); /* -Z the furthest */
    for (int i = 0; i < 6; ++i) {
        if (e[i].view == 0) {
            CHECK_NEAR(e[i].x, 140.0, 1e-4); /* +X right */
            CHECK_NEAR(e[i].y, 200.0, 1e-4);
        } else if (e[i].view == 2) {
            CHECK_NEAR(e[i].x, 100.0, 1e-4); /* +Y up */
            CHECK_NEAR(e[i].y, 160.0, 1e-4);
        }
    }
    /* the hit test: the front-most end under the point; +Z covers -Z in the middle */
    const int h = hem_gizmo_hit(e, 15.0f, 12.0f, 101.0f, 199.0f);
    CHECK(h == 5 && e[h].view == 4);
    const int hx = hem_gizmo_hit(e, 15.0f, 12.0f, 140.0f + 14.0f, 200.0f);
    CHECK(hx >= 0 && e[hx].view == 0);
    CHECK(hem_gizmo_hit(e, 15.0f, 12.0f, 140.0f + 16.0f, 200.0f) == -1); /* just outside */
    const int hn = hem_gizmo_hit(e, 15.0f, 12.0f, 60.0f, 200.0f);        /* -X on the left */
    CHECK(hn >= 0 && e[hn].view == 1);
    CHECK(hem_gizmo_hit(e, 15.0f, 12.0f, 60.0f + 13.0f, 200.0f) == -1); /* -X is smaller */
    CHECK(hem_gizmo_hit(e, 15.0f, 12.0f, 0.0f, 0.0f) == -1);
    /* a user view: every end within the reach of the centre, the pairs opposite */
    c = cam(-0.9, 0.45, 1);
    hem_gizmo_layout(&c, 0.0f, 0.0f, 40.0f, e);
    float px[6] = {0}, py[6] = {0}, pd[6] = {0};
    for (int i = 0; i < 6; ++i) {
        px[e[i].view] = e[i].x;
        py[e[i].view] = e[i].y;
        pd[e[i].view] = e[i].depth;
        CHECK(e[i].x * e[i].x + e[i].y * e[i].y <= 40.0f * 40.0f + 1e-3f);
    }
    for (int a = 0; a < 3; ++a) {
        CHECK_NEAR(px[2 * a], -px[2 * a + 1], 1e-4);
        CHECK_NEAR(py[2 * a], -py[2 * a + 1], 1e-4);
        CHECK_NEAR(pd[2 * a], -pd[2 * a + 1], 1e-6);
    }
}

static void test_grid_spacing(void) {
    /* 1, 2, 5 times a power of ten, the smallest at least min_px apart */
    CHECK_NEAR(hem_grid_spacing(1e-4, 24.0), 5e-3, 1e-15); /* 2.4 mm: 5 mm */
    CHECK_NEAR(hem_grid_spacing(1e-4, 10.0), 1e-3, 1e-15); /* exactly 1 mm */
    CHECK_NEAR(hem_grid_spacing(4.1e-4, 24.0), 1e-2, 1e-15);
    CHECK_NEAR(hem_grid_spacing(7e-5, 24.0), 2e-3, 1e-15);
    CHECK_NEAR(hem_grid_spacing(2e-9, 24.0), 5e-8, 1e-22);
    for (double ps = 1e-9; ps < 1e3; ps *= 1.37) {
        const double s = hem_grid_spacing(ps, 24.0);
        CHECK(s >= ps * 24.0 * (1.0 - 1e-9) && s < ps * 24.0 * 2.5 + 1e-30);
        const double m = s / pow(10.0, floor(log10(s) + 1e-9));
        CHECK(fabs(m - 1.0) < 1e-6 || fabs(m - 2.0) < 1e-6 || fabs(m - 5.0) < 1e-6);
    }
    CHECK_NEAR(hem_grid_spacing(0.0, 24.0), 1.0, 0.0); /* no size yet: 1 m */
}

static void test_moves(void) {
    CHECK_NEAR(hem_cam3d_ease(0.0), 0.0, 0.0);
    CHECK_NEAR(hem_cam3d_ease(1.0), 1.0, 0.0);
    CHECK_NEAR(hem_cam3d_ease(0.5), 0.5, 1e-15);
    CHECK_NEAR(hem_cam3d_ease(-1.0), 0.0, 0.0);
    CHECK_NEAR(hem_cam3d_ease(2.0), 1.0, 0.0);
    for (int i = 1; i < 100; ++i) {
        CHECK(hem_cam3d_ease(i / 100.0) > hem_cam3d_ease((i - 1) / 100.0)); /* monotone */
    }
    /* the short way round: from 170 degrees to -170 is +20, not -340 */
    const double to = hem_cam3d_near_angle(170.0 * kPi / 180.0, -170.0 * kPi / 180.0);
    CHECK_NEAR(to, 190.0 * kPi / 180.0, 1e-12);
    CHECK_NEAR(hem_cam3d_near_angle(0.1, 0.1 + 6.0 * kPi), 0.1, 1e-12);
}

int main(void) {
    RUN_TEST(test_basis_orthonormal);
    RUN_TEST(test_look_both_signs);
    RUN_TEST(test_projection_and_rays);
    RUN_TEST(test_gizmo);
    RUN_TEST(test_grid_spacing);
    RUN_TEST(test_moves);
    return TEST_EXIT();
}
