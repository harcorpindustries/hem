/* Auto speed (src/app/sim_speed.h): the steps per frame reach what fits the solver-time
 * target from any start, and a stray timing does not move it. */
#include "hem_test.h"

#include "app/sim_speed.h"

#include <math.h>

/* frames of a run whose steps take `step_s` each: the steps per frame it settles at */
static int settle(int start, double step_s, int frames) {
    HemSimSpeed s = {0};
    int spf = start;
    for (int f = 0; f < frames; ++f) {
        spf = hem_sim_speed_next(&s, spf, (uint32_t)spf, spf * step_s);
    }
    return spf;
}

static void test_settles(void) {
    /* 2 ms a step: 6 steps fit 12 ms, from 1 step a frame (the old truncation kept it at 1)
     * and from far above */
    CHECK(settle(1, 0.002, 60) == 6);
    CHECK(settle(4, 0.002, 60) == 6);
    CHECK(settle(500, 0.002, 60) == 6);
    /* 0.5 ms a step: 24; 20 ms a step: at least 1 */
    CHECK(settle(1, 0.0005, 60) == 24);
    CHECK(settle(10, 0.020, 60) == 1);
    /* a tiny solver: the cap */
    CHECK(settle(1, 1e-7, 200) == HEM_SIM_SPEED_MAX);
}

static void test_by_hand(void) {
    /* a value set by hand is where the smoothing starts: 0.5 * 40 + 0.5 * 6 */
    HemSimSpeed s = {.avg = 6.0};
    CHECK(hem_sim_speed_next(&s, 40, 40, 40 * 0.002) == 23);
    /* no time measured: the speed stays */
    HemSimSpeed t = {.avg = 7.2};
    CHECK(hem_sim_speed_next(&t, 7, 7, 0.0) == 7);
    CHECK(fabs(t.avg - 7.2) < 1e-12);
}

/* a timing far too short now and then does not throw the speed off: 2 ms a step, every
 * fourth timing at 1 % of that */
static void test_outliers(void) {
    HemSimSpeed s = {0};
    int spf = 1, top = 0;
    for (int f = 0; f < 200; ++f) {
        const double dt = spf * 0.002 * (f % 4 == 3 ? 0.01 : 1.0);
        spf = hem_sim_speed_next(&s, spf, (uint32_t)spf, dt);
        top = f > 60 && spf > top ? spf : top;
    }
    CHECK(spf == 6);
    CHECK(top <= 7);
}

int main(void) {
    RUN_TEST(test_settles);
    RUN_TEST(test_by_hand);
    RUN_TEST(test_outliers);
    return TEST_EXIT();
}
