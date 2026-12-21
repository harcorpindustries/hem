/*
 * CAD kernel benchmark (label "bench"): the exact geometric predicates (src/cad/predicates.c)
 * on general inputs, which the floating-point filter decides, and on degenerate inputs, which
 * need the exact stage; curve intersections and tessellation (src/cad/curve2d.c); the sketch
 * solver; the sketch editing operations (src/cad/sketch_edit.c) on a 200-curve sketch.
 *
 * usage: bench_cad
 * Prints "BENCH <case> <rate> <unit>".
 */
#include "cad/curve2d.h"
#include "cad/predicates.h"
#include "cad/sdf.h"
#include "cad/sketch.h"
#include "cad/sketch_edit.h"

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
    /* the solver: a chain of 100 lines with lengths and angles (201 entities, 200 equations),
     * fully defined, solved from a rough drawing; and a 30 x 30 grid of rectangles, each its own
     * component */
    sum = calls = 0;
    double worst = 0.0;
    t0 = now();
    for (int rep = 0; rep < 20; ++rep) {
        HemSketch s;
        hem_sketch_init(&s);
        int prev = hem_sketch_point(&s, 0, 0), prev_line = -1;
        hem_sketch_constrain(&s, HEM_SKC_FIX, prev, -1, -1, 0);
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
        const double a = now();
        HemSolveReport r;
        sum += hem_sketch_solve(&s, NULL, &r) == 0 && r.status == HEM_SK_WELL;
        const double dt = now() - a;
        worst = dt > worst ? dt : worst;
        if (rep == 0) {
            printf("INFO solve_chain iterations %d unknowns %d equations %d\n", r.iterations,
                   r.unknowns, r.equations);
        }
        hem_solve_report_free(&r);
        hem_sketch_free(&s);
        ++calls;
    }
    report("solve_chain_201_entities", calls, now() - t0, sum);
    printf("BENCH solve_chain_201_entities_worst %.3f ms\n", worst * 1e3);
    sum = calls = 0;
    t0 = now();
    for (int rep = 0; rep < 5; ++rep) {
        HemSketch s;
        hem_sketch_init(&s);
        for (int gy = 0; gy < 30; ++gy) {
            for (int gx = 0; gx < 30; ++gx) {
                const double x = 0.05 * gx, y = 0.05 * gy;
                int p[4], l[4];
                p[0] = hem_sketch_point(&s, x, y);
                p[1] = hem_sketch_point(&s, x + 0.031, y + 0.002);
                p[2] = hem_sketch_point(&s, x + 0.029, y + 0.021);
                p[3] = hem_sketch_point(&s, x - 0.001, y + 0.019);
                for (int i = 0; i < 4; ++i) {
                    l[i] = hem_sketch_line(&s, p[i], p[(i + 1) % 4]);
                }
                hem_sketch_constrain(&s, HEM_SKC_FIX, p[0], -1, -1, 0);
                hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, l[0], -1, -1, 0);
                hem_sketch_constrain(&s, HEM_SKC_VERTICAL, l[1], -1, -1, 0);
                hem_sketch_constrain(&s, HEM_SKC_HORIZONTAL, l[2], -1, -1, 0);
                hem_sketch_constrain(&s, HEM_SKC_VERTICAL, l[3], -1, -1, 0);
                hem_sketch_constrain(&s, HEM_SKC_LENGTH, l[0], -1, -1, 0.03);
                hem_sketch_constrain(&s, HEM_SKC_LENGTH, l[1], -1, -1, 0.02);
            }
        }
        HemSolveReport r;
        sum += hem_sketch_solve(&s, NULL, &r) == 0 && r.status == HEM_SK_WELL;
        hem_solve_report_free(&r);
        hem_sketch_free(&s);
        ++calls;
    }
    report("solve_900_rectangles_7200_entities", calls, now() - t0, sum);
    /* editing: a 101 x 101 grid of lines (202 curves, every operation checks every curve);
     * trim the middle of a line, offset a closed 200-piece zigzag, a 10-copy pattern */
    {
        HemSketch g;
        hem_sketch_init(&g);
        for (int i = 0; i <= 100; ++i) {
            const int a = hem_sketch_point(&g, 0.01 * i, -0.01),
                      b = hem_sketch_point(&g, 0.01 * i, 1.01);
            hem_sketch_line(&g, a, b);
            const int c = hem_sketch_point(&g, -0.01, 0.01 * i),
                      d = hem_sketch_point(&g, 1.01, 0.01 * i);
            hem_sketch_line(&g, c, d);
        }
        HemSkEditCtx ctx;
        hem_sk_edit_ctx_init(&ctx);
        const int reps_e = 20;
        long esum = 0;
        double et0 = now();
        for (int r = 0; r < reps_e; ++r) {
            HemSketch w;
            hem_sketch_copy(&w, &g);
            esum += hem_sketch_trim(&w, &ctx, 2, 0.505, NULL) == 0;
            hem_sketch_free(&w);
        }
        report("edit_trim_202_curves", reps_e, now() - et0, esum);
        hem_sketch_free(&g);

        /* a closed zigzag of 200 lines */
        hem_sketch_init(&g);
        int pts[200], lines[200];
        for (int i = 0; i < 200; ++i) {
            const double ang = 2.0 * 3.14159265358979323846 * i / 200.0;
            const double rr = i % 2 ? 1.0 : 0.9;
            pts[i] = hem_sketch_point(&g, rr * cos(ang), rr * sin(ang));
        }
        for (int i = 0; i < 200; ++i) {
            lines[i] = hem_sketch_line(&g, pts[i], pts[(i + 1) % 200]);
        }
        esum = 0;
        et0 = now();
        for (int r = 0; r < reps_e; ++r) {
            HemSketch w;
            hem_sketch_copy(&w, &g);
            esum +=
                hem_sketch_offset(&w, &ctx, lines, 200, -0.001, HEM_SK_CORNER_ARC, 0, NULL) == 0;
            hem_sketch_free(&w);
        }
        report("edit_offset_200_lines", reps_e, now() - et0, esum);
        esum = 0;
        et0 = now();
        for (int r = 0; r < reps_e; ++r) {
            HemSketch w;
            hem_sketch_copy(&w, &g);
            esum += hem_sketch_linear_pattern(&w, &ctx, lines, 200, 3.0, 0.0, 10, NULL) == 0;
            hem_sketch_free(&w);
        }
        report("edit_pattern_200x10", reps_e, now() - et0, esum);
        hem_sketch_free(&g);
    }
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
