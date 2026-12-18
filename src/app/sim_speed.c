#include "app/sim_speed.h"

#include <math.h>
#include <string.h>

static double median(const double *v, int n) {
    double s[HEM_SIM_SPEED_SAMPLES];
    memcpy(s, v, sizeof(double) * (size_t)n);
    for (int i = 1; i < n; ++i) { /* insertion sort: a few values */
        const double x = s[i];
        int j = i - 1;
        while (j >= 0 && s[j] > x) {
            s[j + 1] = s[j];
            --j;
        }
        s[j + 1] = x;
    }
    return n % 2 ? s[n / 2] : 0.5 * (s[n / 2 - 1] + s[n / 2]);
}

int hem_sim_speed_next(HemSimSpeed *s, int current, uint32_t n, double dt) {
    double a = s->avg;
    if (!(a >= 1.0) || lround(a) != (long)current) {
        a = (double)current; /* set by hand (menu, MCP, the tour), or the first frame */
    }
    if (n > 0 && dt > 0.0 && isfinite(dt)) {
        s->step_s[s->next] = dt / (double)n;
        s->next = (s->next + 1) % HEM_SIM_SPEED_SAMPLES;
        s->count += s->count < HEM_SIM_SPEED_SAMPLES;
        const double step = median(s->step_s, s->count);
        /* aim for ~12 ms of solver time a frame, smoothed over a few timings; the smoothing
         * keeps its fraction (truncating it each frame held a low speed where it was: from 1
         * step a frame the speed rose only when 4.3 steps would fit) */
        double target = HEM_SIM_SPEED_TARGET / step;
        if (target > 4.0 * a + 4.0) {
            target = 4.0 * a + 4.0; /* at most about twice as many steps a frame at once */
        }
        a = 0.5 * a + 0.5 * target;
    }
    if (a < 1.0) {
        a = 1.0;
    }
    if (a > (double)HEM_SIM_SPEED_MAX) {
        a = (double)HEM_SIM_SPEED_MAX;
    }
    s->avg = a;
    return (int)lround(a);
}
