/*
 * Auto speed (Simulation > Auto speed): how many solver steps a frame runs, so the steps take
 * about HEM_SIM_SPEED_TARGET of GPU time a frame (DESIGN.md, "Auto speed").
 *
 * The steps are timed alone every HEM_SIM_SPEED_EVERY-th turn (src/app/sim.c): the GPU is let
 * finish what is queued ahead of them (the frame drawn last) and the steps are waited for at
 * once. Timed from their submission in an ordinary turn they would include the frame drawn
 * before them, which can take longer than the steps.
 *
 * Pure arithmetic, no GPU: unit.sim_speed checks it.
 */
#ifndef HEM_APP_SIM_SPEED_H
#define HEM_APP_SIM_SPEED_H

#include <stdint.h>

#define HEM_SIM_SPEED_TARGET  0.012 /* s of solver time a frame */
#define HEM_SIM_SPEED_MAX     2000  /* steps a frame at most */
#define HEM_SIM_SPEED_EVERY   16    /* one turn in this many is timed */
#define HEM_SIM_SPEED_SAMPLES 5     /* the last timings, whose median is used */

typedef struct HemSimSpeed {
    double avg;                           /* the smoothed steps per frame */
    double step_s[HEM_SIM_SPEED_SAMPLES]; /* the last timings' solver time a step */
    int count, next;                      /* timings held; where the next one goes */
} HemSimSpeed;

/** The next steps per frame after `n` steps took `dt` seconds of solver time (dt 0: not timed
 *  this turn, the speed stays). `current` is the steps per frame in use now (when it was set
 *  by hand the smoothing starts from it). The time a step is the median of the last timings,
 *  so one timed wrong (the app held up by the system) does not throw the speed off. Returns a
 *  value in 1 .. HEM_SIM_SPEED_MAX. */
int hem_sim_speed_next(HemSimSpeed *s, int current, uint32_t n, double dt);

#endif
