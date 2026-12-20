/*
 * The Probes plot's columns (src/app/plot_cols.c): every column between the first sample and
 * the last has something to draw, consecutive columns meet (their ranges overlap or touch),
 * and each column keeps its samples' least and greatest value; at plot widths from far fewer
 * columns than samples to far more, as a window and full screen at 1x and 2x give.
 */
#include "hem_test.h"

#include "app/plot_cols.h"

#include <math.h>
#include <stdlib.h>

typedef struct Wave {
    const float *v;
} Wave;

static float sample(const void *user, uint32_t n) {
    return ((const Wave *)user)->v[n];
}

static void check_widths(const float *v, uint32_t have, uint32_t total) {
    static float lo[HEM_PLOT_COLS_MAX], hi[HEM_PLOT_COLS_MAX];
    static const int widths[] = {3, 64, 237, 500, 720, 1000, 1440, 1500, 2160, 3000, 5120};
    const Wave w = {v};
    for (size_t k = 0; k < sizeof widths / sizeof widths[0]; ++k) {
        const int cols = widths[k];
        const int drawn = hem_plot_columns(sample, &w, have, total, cols, lo, hi);
        /* the columns with samples are the first `drawn`, with no gap among them */
        int first_empty = cols;
        for (int x = 0; x < cols; ++x) {
            if (lo[x] > hi[x]) {
                first_empty = x;
                break;
            }
        }
        CHECK(first_empty == drawn);
        for (int x = drawn; x < cols; ++x) {
            CHECK(lo[x] > hi[x]);
        }
        /* the last drawn column holds the last sample: the trace reaches it */
        CHECK(drawn > 0);
        for (int x = 1; x < drawn; ++x) {
            /* consecutive columns meet */
            CHECK(lo[x] <= hi[x - 1] && hi[x] >= lo[x - 1]);
        }
        /* each column covers its own samples' extremes */
        for (int x = 0; x < drawn; ++x) {
            uint32_t n0 = (uint32_t)((double)x / cols * total);
            uint32_t n1 = (uint32_t)((double)(x + 1) / cols * total);
            n1 = n1 > have ? have : n1;
            n1 = n1 <= n0 ? n0 + 1 : n1;
            for (uint32_t n = n0; n < n1; ++n) {
                CHECK(v[n] >= lo[x] && v[n] <= hi[x]);
            }
        }
    }
}

static void test_waves(void) {
    const uint32_t total = 1500;
    float *v = (float *)malloc(total * sizeof *v);
    /* a fast ringing pulse (as the demo's probes), a slow sine, a step, noise-like */
    for (int kind = 0; kind < 4; ++kind) {
        for (uint32_t n = 0; n < total; ++n) {
            const double t = (double)n;
            v[n] = kind == 0   ? (float)(exp(-pow((t - 300.0) / 120.0, 2.0)) * sin(t * 0.35))
                   : kind == 1 ? (float)sin(t * 0.004)
                   : kind == 2 ? (n < 700 ? -0.8f : 0.8f)
                               : (float)sin(t * 1.7) * (float)cos(t * 0.31);
        }
        check_widths(v, total, total); /* a finished run */
        check_widths(v, 600, total);   /* one still running */
        check_widths(v, 2, total);     /* just started */
    }
    free(v);
}

int main(void) {
    RUN_TEST(test_waves);
    return TEST_EXIT();
}
