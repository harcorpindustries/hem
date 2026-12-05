/*
 * Simulation controller for the interactive app: owns the scene, the
 * discretised setup and the GPU solver; steps it every frame and streams
 * probe samples back asynchronously.
 */
#ifndef HEM_APP_SIM_H
#define HEM_APP_SIM_H

#include "hem/scene.h"

#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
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
    double rate_mcells; /* measured Mcell-updates/s */
} HemSim;

void hem_sim_init(HemSim *sim, HemGpu *gpu);
void hem_sim_destroy(HemSim *sim);

int hem_sim_load_file(HemSim *sim, const char *path);
int hem_sim_load_text(HemSim *sim, const char *json, const char *label);
/** Re-discretise the (edited) in-memory scene and restart. On failure the previous grid
 *  is kept and the message is left in sim->error. */
int hem_sim_apply(HemSim *sim);
/** Rebuild the solver from the current scene (fields cleared). */
int hem_sim_reset(HemSim *sim);

void hem_sim_toggle_run(HemSim *sim);
/** Advance the solver according to the state; call once per frame. */
void hem_sim_frame(HemSim *sim);
/** Single step while paused. */
void hem_sim_step(HemSim *sim, uint32_t n);

uint32_t hem_sim_step_index(const HemSim *sim);
double hem_sim_time(const HemSim *sim);
const char *hem_sim_state_name(HemSimState s);

#endif
