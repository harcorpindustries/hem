/*
 * CAD kernel benchmark (label "bench"): the exact geometric predicates (src/cad/predicates.c)
 * on general inputs, which the floating-point filter decides, and on degenerate inputs, which
 * need the exact stage.
 *
 * usage: bench_cad
 * Prints "BENCH <case> <rate> <unit>".
 */
#include "cad/predicates.h"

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
    printf("BENCH %s %.3f Mcalls/s\n", name, (double)calls / seconds * 1e-6);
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
        double (*p)[3] = pass == 0 ? g_pts : g_deg;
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
    return 0;
}
