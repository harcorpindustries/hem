/*
 * Simulation controller for the interactive app: owns the scene, the
 * discretised setup and the GPU solver; steps it every frame and streams
 * probe samples back asynchronously.
 */
#ifndef HEM_APP_SIM_H
#define HEM_APP_SIM_H

#include "hem/scene.h"

#include "app/sim_speed.h"
#include "scene/mesh_gate.h"
#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
#include "fdtd/sparams.h"
#include "gpu/readback.h"

typedef enum HemSimState {
    HEM_SIM_EMPTY = 0,
    HEM_SIM_READY,
    HEM_SIM_RUNNING,
    HEM_SIM_PAUSED,
    HEM_SIM_DONE,
    HEM_SIM_UNSTABLE,
    HEM_SIM_ERROR
} HemSimState;

typedef struct HemSim {
    HemGpu *gpu;
    HemScene scene;
    HemFdtdSetup setup;
    HemFdtdGpu solver;
    int has_scene, has_setup, has_solver;
    unsigned generation; /* increments whenever GPU buffers are re-created */
    HemSimState state;
    char source[512]; /* file path or "built-in demo" */
    char error[512];

    float *probe_hist;   /* [steps * nprobe] host copy */
    uint32_t probe_upto; /* steps available on the host */
    HemReadback probe_rb;

    int auto_speed;
    int steps_per_frame;
    /* a control is being dragged: steps this frame are held to HEM_SIM_DRAG_BUDGET of solver
     * time, so the frame stays near 16 ms; the run's results are the same, only its pace */
    int throttle;
    /* a paced run's drawn frame (DESIGN.md "Frame pacing during a run"): its time is mostly
     * drawing, so auto speed learns only from the frames that just step */
    int hold_speed;
    double rate_mcells; /* measured Mcell-updates/s */
    /* steps submitted but not yet waited for: the GPU solves while the app builds the frame,
     * and hem_sim_settle() waits for them before the frame is drawn */
    uint32_t inflight;
    double t_submit;      /* clock time they were submitted */
    HemSimSpeed speed;    /* auto speed (src/app/sim_speed.h) */
    unsigned speed_turns; /* steps submitted at auto speed; every HEM_SIM_SPEED_EVERY-th is timed */
    double speed_dt;      /* that timing: the solver time of the steps alone (0: none this turn) */
    long steps_total;     /* steps run since start (speed report) */

    /* Far-field RCS cuts, computed when a run with a far-field box completes.
     * ff_dbsm[(f * HEM_FF_CUTS + c) * HEM_FF_POINTS + t]: phi = c * 90 deg,
     * theta = t * 180 / (HEM_FF_POINTS - 1) deg. Cuts 0 + 2 and 1 + 3 form the two full planes. */
    int ff_ready;
    int ff_nfreq;
    double ff_freq[HEM_MAX_DFT_FREQS];
    float *ff_dbsm;
    int ff_busy, ff_done, ff_total; /* transform in progress, spread across frames */
    float *ff_dft;
    double ff_t0;
    double ff_budget;  /* seconds of far-field work per frame (default 10 ms) */
    double ff_per_dir; /* seconds a direction took in the last batch (0: none yet) */

    /* S-parameter sweep: one interactive run per port */
    int sweep_active, sweep_port;
    int sweep_saved_excite[HEM_MAX_PORTS];
    HemSParams sp;
    int sp_ready;
    int completed_pending; /* a run just finished; post-processing due */
} HemSim;

#define HEM_FF_POINTS       91
#define HEM_SIM_DRAG_BUDGET 0.004 /* s of solver time per frame while a control is dragged */
#define HEM_FF_CUTS         4

void hem_sim_init(HemSim *sim, HemGpu *gpu);
void hem_sim_destroy(HemSim *sim);

/** Load a scene file. Its mesh files must be in its folder unless `gate` allows more
 *  (scene/mesh_gate.h; NULL: refused). */
int hem_sim_load_file(HemSim *sim, const char *path, HemMeshGate *gate);
int hem_sim_load_text(HemSim *sim, const char *json, const char *label);
/** Load scene text that came from `file` (a project): relative mesh paths resolve against its
 *  folder, mesh files outside it follow `gate`, and the file is the source shown. */
int hem_sim_load_text_in(HemSim *sim, const char *json, const char *file, HemMeshGate *gate);
/** Re-discretise the (edited) in-memory scene and restart. On failure the previous grid
 *  is kept and the message is left in sim->error. */
int hem_sim_apply(HemSim *sim);
/** Rebuild the solver from the current scene (fields cleared). */
int hem_sim_reset(HemSim *sim);

void hem_sim_toggle_run(HemSim *sim);

/** Start an S-parameter sweep (drives each port in turn). 0 on success. */
int hem_sim_sweep_start(HemSim *sim);
/** Abort a running sweep and restore the scene's port excitation. */
void hem_sim_sweep_cancel(HemSim *sim);
/** Advance the solver according to the state; call once per frame. The steps are submitted
 *  and run on the GPU while the frame is built; hem_sim_settle() waits for them. */
void hem_sim_frame(HemSim *sim);
/** Wait for the steps hem_sim_frame() submitted and update the measured speed (and the
 *  automatic steps per frame). Call before drawing the frame. */
void hem_sim_settle(HemSim *sim);
/** Single step while paused. */
void hem_sim_step(HemSim *sim, uint32_t n);

struct HemState;
/** The run's state for a project (waits for the GPU): refused during a sweep and after the
 *  run failed. 0, or -1 with the reason. */
int hem_sim_state_get(HemSim *sim, struct HemState *st, char *err, size_t err_size);
/** Start the run again from a saved state (paused at its step, or done). 0, or -1 with the
 *  reason (the run is then reset). */
int hem_sim_state_set(HemSim *sim, const struct HemState *st, char *err, size_t err_size);

uint32_t hem_sim_step_index(const HemSim *sim);
double hem_sim_time(const HemSim *sim);
const char *hem_sim_state_name(HemSimState s);

#endif
