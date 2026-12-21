/*
 * Implicit geometry, stage 1 (src/cad/sdf.c): exact distances of the primitives at sample
 * points against their closed forms; an extruded square equals the box field and a revolved
 * rectangle the cylinder field (both exact); a profile with an arc and a hole has the right
 * sign and distance; sharp and smooth booleans keep their bounds; voxelised volumes against the
 * analytic volumes (sphere, extruded D shape with a hole).
 */
#include "hem_test.h"

#include "cad/sdf.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

static double rnd(unsigned *s) {
    *s = *s * 1664525u + 1013904223u;
    return (double)(*s >> 8) / 16777216.0;
}

static void test_primitives(void) {
    HemSdf sp = {HEM_SDF_SPHERE, {1, 2, 3}, 0.5, 0, {0, 0, 0}, 0, NULL, NULL, 0};
    HemSdf box = {HEM_SDF_BOX, {0, 0, 0}, 0, 0, {1, 2, 3}, 0, NULL, NULL, 0};
    HemSdf cyl = {HEM_SDF_CYLINDER, {0, 0, 0}, 1.0, 2.0, {0, 0, 0}, 0, NULL, NULL, 0};
    HemSdf tor = {HEM_SDF_TORUS, {0, 0, 0}, 2.0, 0.5, {0, 0, 0}, 0, NULL, NULL, 0};
    const double p1[3] = {1, 2, 4};
    CHECK_NEAR(hem_sdf_eval(&sp, p1), 0.5, 1e-15);
    const double p2[3] = {2, 0, 0}, p3[3] = {2, 3, 4}, p4[3] = {0.5, 0, 0};
    CHECK_NEAR(hem_sdf_eval(&box, p2), 1.0, 1e-15);
    CHECK_NEAR(hem_sdf_eval(&box, p3), sqrt(3.0), 1e-15); /* corner region */
    CHECK_NEAR(hem_sdf_eval(&box, p4), -0.5, 1e-15);      /* nearest face x = 1 */
    const double p5[3] = {2, 0, 3}, p6[3] = {0, 0, 0};
    CHECK_NEAR(hem_sdf_eval(&cyl, p5), sqrt(2.0), 1e-15); /* rim */
    CHECK_NEAR(hem_sdf_eval(&cyl, p6), -1.0, 1e-15);
    const double p7[3] = {2, 0, 1};
    CHECK_NEAR(hem_sdf_eval(&tor, p7), 0.5, 1e-15);
}

static void test_profiles(void) {
    /* a square 2 x 4 as four lines: extruded by half height 3 it is the box above */
    const double a[2] = {-1, -2}, b[2] = {1, -2}, c[2] = {1, 2}, d[2] = {-1, 2};
    HemCurve2 sq[4] = {hem_curve2_line(a, b), hem_curve2_line(b, c), hem_curve2_line(c, d),
                       hem_curve2_line(d, a)};
    const int starts[1] = {0};
    HemProfile pr;
    memset(&pr, 0, sizeof pr);
    pr.curves = sq;
    pr.n_curves = 4;
    pr.loop_start = starts;
    pr.n_loops = 1;
    CHECK(hem_profile_prepare(&pr) == 0);
    HemSdf ex = {HEM_SDF_EXTRUDE, {0, 0, 0}, 0, 3.0, {0, 0, 0}, 0, &pr, NULL, 0};
    HemSdf box = {HEM_SDF_BOX, {0, 0, 0}, 0, 0, {1, 2, 3}, 0, NULL, NULL, 0};
    unsigned seed = 7;
    double worst = 0.0;
    for (int i = 0; i < 2000; ++i) {
        const double p[3] = {6 * rnd(&seed) - 3, 8 * rnd(&seed) - 4, 10 * rnd(&seed) - 5};
        worst = fmax(worst, fabs(hem_sdf_eval(&ex, p) - hem_sdf_eval(&box, p)));
    }
    CHECK(worst <= 1e-12);
    /* the rectangle r in [0, 1], z in [-2, 2] revolved is the cylinder */
    const double r0[2] = {0, -2}, r1[2] = {1, -2}, r2[2] = {1, 2}, r3[2] = {0, 2};
    HemCurve2 rc[4] = {hem_curve2_line(r0, r1), hem_curve2_line(r1, r2), hem_curve2_line(r2, r3),
                       hem_curve2_line(r3, r0)};
    HemProfile prr;
    memset(&prr, 0, sizeof prr);
    prr.curves = rc;
    prr.n_curves = 4;
    prr.loop_start = starts;
    prr.n_loops = 1;
    CHECK(hem_profile_prepare(&prr) == 0);
    HemSdf rev = {HEM_SDF_REVOLVE, {0, 0, 0}, 0, 0, {0, 0, 0}, 0, &prr, NULL, 0};
    HemSdf cyl = {HEM_SDF_CYLINDER, {0, 0, 0}, 1.0, 2.0, {0, 0, 0}, 0, NULL, NULL, 0};
    worst = 0.0;
    for (int i = 0; i < 2000; ++i) {
        const double p[3] = {4 * rnd(&seed) - 2, 4 * rnd(&seed) - 2, 6 * rnd(&seed) - 3};
        /* outside the axis, where the revolved profile's own left edge (r = 0) is not the
         * nearest boundary */
        if (hypot(p[0], p[1]) > 1e-3) {
            const double e = hem_sdf_eval(&rev, p), f = hem_sdf_eval(&cyl, p);
            if (e > 0.0 || hypot(p[0], p[1]) > 0.5) {
                worst = fmax(worst, fabs(e - f));
            }
        }
    }
    CHECK(worst <= 1e-12);
    hem_profile_release(&prr);
    hem_profile_release(&pr);
}

/* a D shape (a half disc of radius 1 on the y axis) with a square hole */
static void d_shape(HemCurve2 *cv, HemProfile *pr, int *starts) {
    const double o[2] = {0, 0}, top[2] = {0, 1}, bot[2] = {0, -1};
    cv[0] = hem_curve2_arc(o, 1.0, -PI / 2.0, PI / 2.0);
    cv[1] = hem_curve2_line(top, bot);
    const double h0[2] = {0.2, -0.1}, h1[2] = {0.4, -0.1}, h2[2] = {0.4, 0.1}, h3[2] = {0.2, 0.1};
    cv[2] = hem_curve2_line(h0, h1);
    cv[3] = hem_curve2_line(h1, h2);
    cv[4] = hem_curve2_line(h2, h3);
    cv[5] = hem_curve2_line(h3, h0);
    starts[0] = 0;
    starts[1] = 2;
    memset(pr, 0, sizeof *pr);
    pr->curves = cv;
    pr->n_curves = 6;
    pr->loop_start = starts;
    pr->n_loops = 2;
    pr->tol = 1e-7;
}

static void test_signs_and_booleans(void) {
    HemCurve2 cv[6];
    HemProfile pr;
    int starts[2];
    d_shape(cv, &pr, starts);
    CHECK(hem_profile_prepare(&pr) == 0);
    const double in[2] = {0.7, 0.0}, hole[2] = {0.3, 0.0}, out[2] = {-0.5, 0.0}, far[2] = {2, 0};
    CHECK_NEAR(hem_profile_distance(&pr, in), -0.3, 1e-15);  /* the hole's edge x = 0.4 */
    CHECK_NEAR(hem_profile_distance(&pr, hole), 0.1, 1e-15); /* in the hole: outside */
    CHECK_NEAR(hem_profile_distance(&pr, out), 0.5, 1e-15);
    CHECK_NEAR(hem_profile_distance(&pr, far), 1.0, 1e-15);
    hem_profile_release(&pr);
    /* booleans: sharp union is the min; smooth union never above it and within k / 4 of it */
    HemSdf s1 = {HEM_SDF_SPHERE, {-0.5, 0, 0}, 0.7, 0, {0, 0, 0}, 0, NULL, NULL, 0};
    HemSdf s2 = {HEM_SDF_SPHERE, {0.5, 0, 0}, 0.7, 0, {0, 0, 0}, 0, NULL, NULL, 0};
    const HemSdf *kids[2] = {&s1, &s2};
    HemSdf u = {HEM_SDF_UNION, {0, 0, 0}, 0, 0, {0, 0, 0}, 0, NULL, kids, 2};
    HemSdf us = u, it = u, sub = u;
    us.k = 0.2;
    it.kind = HEM_SDF_INTERSECT;
    sub.kind = HEM_SDF_SUBTRACT;
    unsigned seed = 3;
    int bad = 0;
    for (int i = 0; i < 5000; ++i) {
        const double p[3] = {3 * rnd(&seed) - 1.5, 2 * rnd(&seed) - 1, 2 * rnd(&seed) - 1};
        const double a = hem_sdf_eval(&s1, p), b = hem_sdf_eval(&s2, p);
        bad += hem_sdf_eval(&u, p) != fmin(a, b);
        const double sm = hem_sdf_eval(&us, p);
        bad += sm > fmin(a, b) || sm < fmin(a, b) - 0.2 / 4.0 - 1e-15;
        bad += hem_sdf_eval(&it, p) != fmax(a, b);
        bad += hem_sdf_eval(&sub, p) != fmax(a, -b);
    }
    CHECK(bad == 0);
}

static double volume3(const HemSdf *f, const double origin[3], double h, int nx, int ny, int nz,
                      int s) {
    float *v = (float *)malloc((size_t)nx * ny * nz * sizeof(float));
    double sum = 0.0;
    if (v && hem_sdf_fill(f, origin, h, nx, ny, nz, s, v) == 0) {
        for (int i = 0; i < nx * ny * nz; ++i) {
            sum += v[i];
        }
    }
    free(v);
    return sum * h * h * h;
}

static double volume(const HemSdf *f, const double origin[3], double h, int n, int s) {
    return volume3(f, origin, h, n, n, n, s);
}

static void test_volumes(void) {
    HemSdf sp = {HEM_SDF_SPHERE, {0, 0, 0}, 1.0, 0, {0, 0, 0}, 0, NULL, NULL, 0};
    const double o[3] = {-1.25, -1.25, -1.25};
    const double v = volume(&sp, o, 2.5 / 48, 48, 4);
    CHECK(fabs(v - 4.0 / 3.0 * PI) / (4.0 / 3.0 * PI) <= 1e-4);
    printf("  sphere: %.6f against %.6f\n", v, 4.0 / 3.0 * PI);
    /* the D shape with its hole, 1 m thick: (pi / 2 - 0.04) m^3 */
    HemCurve2 cv[6];
    HemProfile pr;
    int starts[2];
    d_shape(cv, &pr, starts);
    CHECK(hem_profile_prepare(&pr) == 0);
    HemSdf ex = {HEM_SDF_EXTRUDE, {0, 0, 0}, 0, 0.5, {0, 0, 0}, 0, &pr, NULL, 0};
    const double o2[3] = {-0.125, -1.125, -0.625};
    const double want = PI / 2.0 - 0.04;
    const double got = volume3(&ex, o2, 1.0 / 32, 40, 72, 40, 4);
    printf("  extruded D: %.6f against %.6f\n", got, want);
    CHECK(fabs(got - want) / want <= 5e-4);
    hem_profile_release(&pr);
    float one;
    CHECK(hem_sdf_fill(&sp, o, 0.0, 1, 1, 1, 2, &one) != 0);
}

int main(void) {
    RUN_TEST(test_primitives);
    RUN_TEST(test_profiles);
    RUN_TEST(test_signs_and_booleans);
    RUN_TEST(test_volumes);
    return TEST_EXIT();
}
