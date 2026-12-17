/*
 * A run's recording made while it runs (Phase 11b): frames of a field plane, compressed on a
 * worker thread as they come, so the run is not held up and memory holds compressed frames
 * only; written into a project by hem_recorder_write. Used by hem-cli and the MCP server's
 * runs (the app records on the GPU: src/app/timeline.c).
 */
#ifndef HEM_PROJECT_RECORDER_H
#define HEM_PROJECT_RECORDER_H

#include "hem/solver.h"
#include "io/hemfile.h"
#include "project/project.h"

#include <stdint.h>

typedef struct HemRecorder HemRecorder;

/** Memory a plan of `frames` frames of a w x h plane takes before compression, and about what
 *  it takes on disk exactly (lossless) and within an error bound (bytes). */
typedef struct HemRecordingBudget {
    uint64_t raw;      /* 6 components, binary32 */
    uint64_t lossless; /* about, shuffled and compressed */
    uint64_t bounded;  /* about, within an error bound */
} HemRecordingBudget;
void hem_recording_budget(uint32_t w, uint32_t h, int frames, HemRecordingBudget *out);

/** A recorder of plane (axis, index), w x h nodes, a frame every `interval` steps (time step
 *  dt), at most `max_frames` frames and `max_bytes` compressed bytes; bounds 0: exact. NULL
 *  when out of memory or the worker cannot start. */
HemRecorder *hem_recorder_create(int axis, int index, uint32_t w, uint32_t h, uint32_t interval,
                                 double dt, double bound_e, double bound_h, int max_frames,
                                 uint64_t max_bytes);
void hem_recorder_free(HemRecorder *r);
/** Hand over a frame of step `step` (Ex Ey Ez, Hx Hy Hz planes; copied). 0 taken, 1 the
 *  recording is full (frames or bytes), -1 failed. */
int hem_recorder_push(HemRecorder *r, uint32_t step, const float *e, const float *h);
/** Read the plane from a solver and hand it over when `step` is due (every interval). */
int hem_recorder_capture(HemRecorder *r, HemSolver *sv);
/** Frames taken, compressed bytes so far, and the plane's node index from a position. */
int hem_recorder_count(const HemRecorder *r);
/** Steps between frames. */
uint32_t hem_recorder_interval(const HemRecorder *r);
uint64_t hem_recorder_bytes(HemRecorder *r);
/** Wait for the worker to compress every frame so far, then write every frame, the materials (may
 * be NULL) and the probes (may be NULL) into `w`. 0, or -1 with the reason. */
int hem_recorder_write(HemRecorder *r, HemFileWriter *w, const uint32_t *mat, const float *probes,
                       uint32_t nprobe, uint32_t probe_steps, char *err, size_t err_size);
/** The recorder of a solver's plane normal to `axis` through `position` (m), `frames` frames
 *  over the run. NULL with the reason. */
HemRecorder *hem_recorder_for_solver(HemSolver *sv, int axis, double position, int frames,
                                     double bound_e, double bound_h, char *err, size_t err_size);
/** Write a solver's recording (with the plane's materials and the probes) into `w`. */
int hem_recorder_write_solver(HemRecorder *r, HemSolver *sv, HemFileWriter *w, char *err,
                              size_t err_size);

#endif
