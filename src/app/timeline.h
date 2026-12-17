/*
 * Timeline: a recording of the field slice while the solver runs, so a finished (or paused)
 * run can be scrubbed and played back like a video. The solver itself only moves forward;
 * what is replayed are frames of the plane that was on screen, all six field components,
 * kept on the GPU (one small compute copy per recorded frame, no CPU traffic).
 *
 * Recording follows the plane being viewed: changing the plane or rebuilding the grid
 * starts a new recording.
 */
#ifndef HEM_APP_TIMELINE_H
#define HEM_APP_TIMELINE_H

#include "app/sim.h"
#include "app/timeline_marks.h"

#define HEM_TIMELINE_MAX_FRAMES 600

typedef struct HemTimeline {
    HemGpu *gpu;
    WGPUComputePipeline pipe;
    WGPUBuffer params;
    WGPUBuffer frames; /* cap frames of `stride` bytes */
    WGPUBuffer mat;    /* material plane (u32 per node) */
    uint64_t frames_size, mat_size;
    uint32_t w, h;       /* plane size */
    uint32_t h_off;      /* first H float within a frame */
    uint64_t e_bytes;    /* bytes bound as the E part (aligned) */
    uint64_t stride;     /* bytes per frame (aligned) */
    int axis, index;     /* plane being recorded */
    unsigned generation; /* solver generation recorded */
    int cap;             /* frames that fit */
    uint32_t interval;   /* record every this many steps */
    int count;           /* frames recorded */
    uint32_t step[HEM_TIMELINE_MAX_FRAMES];
    uint32_t next_step; /* next step to record at */
    uint64_t budget;    /* bytes allowed for frames */

    int reviewing; /* the view shows recorded frame `cursor`, not the live fields */
    int cursor;
    int playing; /* playing recorded frames forward */
    double play_acc;
    int speed;        /* HEM_TL_SPEED_*: how fast playback goes */
    HemTlMarks marks; /* the loop and the markers, in solver steps of recorded frames */

    /* a recording opened from a project (Phase 11b): kept while the run is not running, and
     * the error bounds it was saved with (0: exact) */
    int from_file;
    double bound_e, bound_h; /* V/m, A/m */
} HemTimeline;

/* playback speeds (the timeline's Speed menu, MCP timeline_seek speed): multiples of the
 * 30 recorded frames a second of 1x, or a fixed rate */
enum { HEM_TL_SPEEDS = 6, HEM_TL_SPEED_1X = 1 };
extern const char *const hem_timeline_speed_names[HEM_TL_SPEEDS];
/** Frames a second at speed `speed`. */
double hem_timeline_fps(int speed);
/** The recorded frame for solver step `step`: the last one at or before it (0 if none). */
int hem_timeline_frame_at_step(const HemTimeline *t, uint32_t step);

int hem_timeline_init(HemTimeline *t, HemGpu *gpu);
void hem_timeline_destroy(HemTimeline *t);
/** Drop the recording (a new run, plane or grid). */
void hem_timeline_clear(HemTimeline *t);
/** Record the plane (axis, index) if the solver has reached the next recording step.
 *  Call once per frame after the solver has stepped. */
void hem_timeline_capture(HemTimeline *t, HemSim *sim, int axis, int index);
/** Advance playback by dt seconds (frames per second `fps`). */
void hem_timeline_update(HemTimeline *t, double dt, double fps);
/** Show recorded frame i (clamped) and stop following the live fields. */
void hem_timeline_seek(HemTimeline *t, int i);
/** Back to the live fields. */
void hem_timeline_live(HemTimeline *t);
/** Start playback: from the loop's first frame when outside the loop or at its end, from the
 *  first frame when live or at the end without a loop. */
void hem_timeline_play(HemTimeline *t);
/** The frame on screen: the replayed one, or the latest when live (-1 with no recording). */
int hem_timeline_at(const HemTimeline *t);
/** Loop and markers at the frame on screen (the bar's Loop and markers menu, the I, O and M
 *  keys, MCP timeline_seek): each returns 0, or -1 when there is no recording. */
int hem_timeline_set_in_here(HemTimeline *t);
int hem_timeline_set_out_here(HemTimeline *t);
int hem_timeline_marker_here(HemTimeline *t, int add);
/** Show the next (dir > 0) or previous marker: 1 moved, 0 none that way. */
int hem_timeline_go_marker(HemTimeline *t, int dir);
/** The solver step of the recorded frame at or before `step` (what a loop point or a marker
 *  at `step` snaps to); `step` itself with no recording. */
uint32_t hem_timeline_snap(const HemTimeline *t, uint32_t step);

/* Projects (src/project): a recording saved and opened again. A frame is six planes of w * h
 * floats: Ex, Ey, Ez in `e`, Hx, Hy, Hz in `h`. */
/** Read recorded frame i (waits for the GPU). 0, or -1. */
int hem_timeline_read_frame(HemTimeline *t, int i, float *e, float *h);
/** Read the recorded plane's materials (w * h material indices). 0, or -1. */
int hem_timeline_read_materials(HemTimeline *t, uint32_t *mat);
/** Start a recording from a file: plane (axis, index) of the run's grid, every `interval`
 *  steps. 0, or -1 when it does not fit (the plane is not on this grid, or too large). */
int hem_timeline_load_begin(HemTimeline *t, const HemSim *sim, int axis, int index,
                            uint32_t interval);
/** Append frame of step `step` (after the last one); 0, or -1 when full or out of order. */
int hem_timeline_load_frame(HemTimeline *t, uint32_t step, const float *e, const float *h);
void hem_timeline_load_materials(HemTimeline *t, const uint32_t *mat);

#endif
