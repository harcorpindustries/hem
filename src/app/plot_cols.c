#include "app/plot_cols.h"

int hem_plot_columns(HemPlotSample sample, const void *user, uint32_t have, uint32_t total,
                     int cols, float *lo, float *hi) {
    int drawn = 0;
    float prev_last = 0.0f; /* the previous column's last sample */
    for (int x = 0; x < cols; ++x) {
        lo[x] = 1.0f; /* lo > hi: nothing in this column */
        hi[x] = -1.0f;
        if (total == 0) {
            continue;
        }
        const uint32_t n0 = (uint32_t)((double)x / cols * total);
        uint32_t n1 = (uint32_t)((double)(x + 1) / cols * total);
        if (n0 >= have) {
            continue;
        }
        n1 = n1 > have ? have : n1;
        n1 = n1 <= n0 ? n0 + 1 : n1; /* more columns than samples: the sample again */
        float a = 1e30f, b = -1e30f;
        for (uint32_t n = n0; n < n1; ++n) {
            const float v = sample(user, n);
            a = v < a ? v : a;
            b = v > b ? v : b;
        }
        if (drawn > 0) { /* down or up to where the trace left the column before */
            a = prev_last < a ? prev_last : a;
            b = prev_last > b ? prev_last : b;
        }
        lo[x] = a;
        hi[x] = b;
        prev_last = sample(user, n1 - 1);
        ++drawn;
    }
    return drawn;
}
