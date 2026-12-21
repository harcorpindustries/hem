/*
 * CAD kernel benchmark (label "bench"): the exact geometric predicates (src/cad/predicates.c)
 * on general inputs, which the floating-point filter decides, and on degenerate inputs, which
 * need the exact stage; curve intersections and tessellation (src/cad/curve2d.c).
 *
 * usage: bench_cad
 * Prints "BENCH <case> <rate> <unit>".
 */
#include "cad/curve2d.h"
#include "cad/predicates.h"
#include "cad/sdf.h"

#include <math.h>
#include <stdlib.h>

#include <stdint.h>
#include <stdio.h>
#include <time.h>

static double now(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

static uint64_t g_rng = 12345u;

static double uniform(void) {
    uint64_t z = (g_rng += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return (double)((z ^ (z >> 31)) >> 11) * (1.0 / 9007199254740992.0);
}

#define N 4096

static double g_pts[N][3];
static double g_deg[N][3]; /* every fourth point on a common line / plane / circle */

static void report(const char *name, long calls, double seconds, long sum) {
    printf("BENCH %s %.4g calls/s\n", name, (double)calls / seconds);
    printf("SUM %s %ld\n", name, sum);
}

int main(void) {
    for (int i = 0; i < N; ++i) {
        for (int k = 0; k < 3; ++k) {
            g_pts[i][k] = uniform() - 0.5;
        }
        /* integer points on x + y + z = 0 and on x^2 + y^2 = 25: exactly degenerate */
        static const double circle[8][2] = {{5, 0},  {3, 4},   {0, 5},  {-3, 4},
                                            {-5, 0}, {-4, -3}, {0, -5}, {4, -3}};
        const double t = (double)(i % 17) - 8.0, u = (double)(i % 13) - 6.0;
        g_deg[i][0] = i % 2 ? circle[i % 8][0] : t;
        g_deg[i][1] = i % 2 ? circle[i % 8][1] : u;
        g_deg[i][2] = -t - u;
    }
    const int reps = 200;
    for (int pass = 0; pass < 2; ++pass) {
        double(*p)[3] = pass == 0 ? g_pts : g_deg;
        const char *tag = pass == 0 ? "general" : "degenerate";
        const int r = pass == 0 ? reps : reps / 20;
        char name[64];
        long sum = 0, calls = 0;
        double t0 = now();
        for (int k = 0; k < r; ++k) {
            for (int i = 0; i + 2 < N; ++i) {
                sum += hem_orient2d(p[i], p[(i + 2) % N], p[(i + 4) % N]);
                ++calls;
            }
        }
        snprintf(name, sizeof name, "orient2d_%s", tag);
        report(name, calls, now() - t0, sum);
        sum = calls = 0;
        t0 = now();
        for (int k = 0; k < r; ++k) {
            for (int i = 0; i + 6 < N; ++i) {
                sum += hem_orient3d(p[i], p[i + 2], p[i + 4], p[i + 6]);
                ++calls;
            }
        }
        snprintf(name, sizeof name, "orient3d_%s", tag);
        report(name, calls, now() - t0, sum);
        sum = calls = 0;
        t0 = now();
        for (int k = 0; k < r; ++k) {
            for (int i = 1; i + 6 < N; ++i) {
                sum += hem_incircle(p[i], p[i + 2], p[i + 4], p[i + 6]);
                ++calls;
            }
        }
        snprintf(name, sizeof name, "incircle_%s", tag);
        report(name, calls, now() - t0, sum);
        sum = calls = 0;
        t0 = now();
        for (int k = 0; k < r; ++k) {
            for (int i = 0; i + 8 < N; ++i) {
                sum += hem_insphere(p[i], p[i + 2], p[i + 4], p[i + 6], p[i + 8]);
                ++calls;
            }
        }
        snprintf(name, sizeof name, "insphere_%s", tag);
        report(name, calls, now() - t0, sum);
    }
    /* curves: line-circle (closed form), ellipse-circle (subdivision and Newton), and the
     * tessellation of an ellipse to 1 um */
    const double o[2] = {0, 0};
    HemCurve2 circ = hem_curve2_circle(o, 1.5);
    HemCurve2 el = hem_curve2_ellipse(o, 2.0, 1.0, 0.3, 0.0, 6.283185307179586);
    double ta[8], tb[8];
    long sum = 0, calls = 0;
    double t0 = now();
    for (int i = 0; i < 200000; ++i) {
        const double y = -1.4 + 2.8 * (double)(i % 1000) / 1000.0;
        const double a[2] = {-3, y}, b[2] = {3, y + 0.1};
        HemCurve2 l = hem_curve2_line(a, b);
        sum += hem_curve2_intersect(&l, &circ, 1e-9, ta, tb, 8);
        ++calls;
    }
    report("intersect_line_circle", calls, now() - t0, sum);
    sum = calls = 0;
    t0 = now();
    for (int i = 0; i < 500; ++i) {
        HemCurve2 c = hem_curve2_circle(o, 1.2 + 0.001 * (double)i);
        sum += hem_curve2_intersect(&el, &c, 1e-9, ta, tb, 8);
        ++calls;
    }
    report("intersect_ellipse_circle", calls, now() - t0, sum);
    sum = calls = 0;
    t0 = now();
    for (int i = 0; i < 200; ++i) {
        double *p, *t;
        sum += hem_curve2_tessellate(&el, 1e-6, 0.5, &p, &t);
        free(p);
        free(t);
        ++calls;
    }
    report("tessellate_ellipse_1um", calls, now() - t0, sum);
    /* a sphere's field sampled into 64^3 cells, 4^3 samples in the cells it crosses */
    {
        HemSdf sp = {HEM_SDF_SPHERE, {0, 0, 0}, 1.0, 0, {0, 0, 0}, 0, NULL, NULL, 0};
        const double org[3] = {-1.25, -1.25, -1.25};
        float *v = (float *)malloc((size_t)64 * 64 * 64 * sizeof(float));
        t0 = now();
        sum = 0;
        for (int i = 0; v && i < 4; ++i) {
            sum += hem_sdf_fill(&sp, org, 2.5 / 64, 64, 64, 64, 4, v) == 0;
        }
        printf("BENCH sdf_fill_sphere_64 %.4g cells/s\n", 4.0 * 64 * 64 * 64 / (now() - t0));
        printf("SUM sdf_fill_sphere_64 %ld\n", sum);
        free(v);
    }
    return 0;
}
