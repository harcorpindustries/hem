#include "app/sim.h"

#include "hem/hem.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void hem_sim_init(HemSim *sim, HemGpu *gpu) {
    memset(sim, 0, sizeof *sim);
    sim->gpu = gpu;
    sim->auto_speed = 1;
    sim->steps_per_frame = 4;
    hem_readback_init(&sim->probe_rb);
}

static void release_run(HemSim *sim) {
    if (sim->has_solver) {
        hem_gpu_wait_idle(sim->gpu);
        hem_readback_destroy(&sim->probe_rb);
        hem_readback_init(&sim->probe_rb);
        hem_fdtd_gpu_destroy(&sim->solver);
        sim->has_solver = 0;
    }
    free(sim->probe_hist);
    sim->probe_hist = NULL;
    sim->probe_upto = 0;
}

static void release_all(HemSim *sim) {
    release_run(sim);
    if (sim->has_setup) {
        hem_fdtd_setup_free(&sim->setup);
        sim->has_setup = 0;
    }
    if (sim->has_scene) {
        hem_scene_free(&sim->scene);
        sim->has_scene = 0;
    }
}

void hem_sim_destroy(HemSim *sim) {
    release_all(sim);
    hem_readback_destroy(&sim->probe_rb);
}

int hem_sim_reset(HemSim *sim) {
    release_run(sim);
    if (!sim->has_setup) {
        sim->state = HEM_SIM_EMPTY;
        return -1;
    }
    if (hem_fdtd_gpu_init(&sim->solver, sim->gpu, &sim->setup) != 0) {
        snprintf(sim->error, sizeof sim->error, "GPU solver initialisation failed");
        sim->state = HEM_SIM_ERROR;
        return -1;
    }
    sim->has_solver = 1;
    sim->generation++;
    const size_t np = (size_t)sim->setup.steps * sim->setup.nprobe;
    sim->probe_hist = (float *)calloc(np ? np : 1, sizeof(float));
    sim->probe_upto = 0;
    sim->state = HEM_SIM_READY;
    return 0;
}

static int adopt_scene(HemSim *sim, HemScene *scene, const char *label) {
    char err[512];
    HemFdtdSetup setup;
    if (hem_fdtd_setup_build(scene, &setup, err, sizeof err) != 0) {
        HEM_FAIL("setup: %s", err);
        snprintf(sim->error, sizeof sim->error, "%s", err);
        hem_scene_free(scene);
        return -1;
    }
    release_all(sim);
    sim->scene = *scene;
    sim->has_scene = 1;
    sim->setup = setup;
    sim->has_setup = 1;
    snprintf(sim->source, sizeof sim->source, "%s", label);
    sim->error[0] = '\0';
    HEM_INFO("scene '%s': grid %ux%ux%u (%.2f M nodes), %u steps, dt %.3g s", sim->scene.name,
             setup.nx, setup.ny, setup.nz, (double)setup.n * 1e-6, setup.steps, setup.dt);
    return hem_sim_reset(sim);
}

int hem_sim_apply(HemSim *sim) {
    char err[512];
    if (!sim->has_scene) {
        return -1;
    }
    HemFdtdSetup setup;
    if (hem_fdtd_setup_build(&sim->scene, &setup, err, sizeof err) != 0) {
        HEM_FAIL("apply: %s", err);
        snprintf(sim->error, sizeof sim->error, "%s", err);
        return -1;
    }
    release_run(sim);
    if (sim->has_setup) {
        hem_fdtd_setup_free(&sim->setup);
    }
    sim->setup = setup;
    sim->has_setup = 1;
    sim->error[0] = '\0';
    HEM_INFO("scene '%s' updated: grid %ux%ux%u (%.2f M nodes), %u steps, dt %.3g s",
             sim->scene.name, setup.nx, setup.ny, setup.nz, (double)setup.n * 1e-6, setup.steps,
             setup.dt);
    return hem_sim_reset(sim);
}

int hem_sim_load_file(HemSim *sim, const char *path) {
    char err[512];
    HemScene scene;
    if (hem_scene_load_json(path, &scene, err, sizeof err) != 0) {
        HEM_FAIL("scene: %s", err);
        snprintf(sim->error, sizeof sim->error, "%s", err);
        return -1;
    }
    return adopt_scene(sim, &scene, path);
}

int hem_sim_load_text(HemSim *sim, const char *json, const char *label) {
    char err[512];
    HemScene scene;
    if (hem_scene_parse_json(json, &scene, err, sizeof err) != 0) {
        HEM_FAIL("scene: %s", err);
        snprintf(sim->error, sizeof sim->error, "%s", err);
        return -1;
    }
    return adopt_scene(sim, &scene, label);
}

void hem_sim_toggle_run(HemSim *sim) {
    switch (sim->state) {
    case HEM_SIM_READY:
    case HEM_SIM_PAUSED:
        sim->state = HEM_SIM_RUNNING;
        break;
    case HEM_SIM_RUNNING:
        sim->state = HEM_SIM_PAUSED;
        break;
    case HEM_SIM_DONE:
    case HEM_SIM_UNSTABLE:
        if (hem_sim_reset(sim) == 0) {
            sim->state = HEM_SIM_RUNNING;
        }
        break;
    default:
        break;
    }
}

static void pump_probes(HemSim *sim) {
    const HemFdtdSetup *s = &sim->setup;
    if (!s->nprobe) {
        return;
    }
    HemReadback *rb = &sim->probe_rb;
    if (rb->state == HEM_READBACK_READY) {
        const uint32_t first = (uint32_t)rb->tag;
        const uint64_t n = hem_readback_poll(rb, sim->probe_hist + (size_t)first * s->nprobe);
        if (n) {
            const uint32_t got = (uint32_t)(n / (sizeof(float) * s->nprobe));
            for (size_t i = (size_t)first * s->nprobe; i < (size_t)(first + got) * s->nprobe; ++i) {
                if (!isfinite(sim->probe_hist[i])) {
                    if (sim->state != HEM_SIM_UNSTABLE) {
                        HEM_FAIL("solver: non-finite field at step %zu - simulation unstable",
                                 i / s->nprobe);
                    }
                    sim->state = HEM_SIM_UNSTABLE;
                    break;
                }
            }
            sim->probe_upto = first + got;
        }
    }
    const uint32_t avail = sim->solver.step;
    if (rb->state == HEM_READBACK_IDLE && avail > sim->probe_upto) {
        uint32_t count = avail - sim->probe_upto;
        if (count > 65536u) {
            count = 65536u;
        }
        hem_readback_request(rb, sim->gpu, sim->solver.probe_out,
                             (uint64_t)sim->probe_upto * s->nprobe * sizeof(float),
                             (uint64_t)count * s->nprobe * sizeof(float), sim->probe_upto);
    }
}

static void run_steps(HemSim *sim, uint32_t n) {
    if (!sim->has_solver || n == 0) {
        return;
    }
    const double t0 = hem_clock_seconds();
    hem_fdtd_gpu_run(&sim->solver, n);
    hem_gpu_wait_idle(sim->gpu);
    const double dt = hem_clock_seconds() - t0;
    if (dt > 0.0) {
        const double rate = (double)sim->setup.n * n / dt * 1e-6;
        sim->rate_mcells = sim->rate_mcells > 0.0 ? 0.8 * sim->rate_mcells + 0.2 * rate : rate;
        if (sim->auto_speed) {
            /* aim for ~12 ms of solver time per frame */
            double target = (double)n * 0.012 / dt;
            int next = (int)(0.7 * sim->steps_per_frame + 0.3 * target);
            if (next < 1) {
                next = 1;
            }
            if (next > 2000) {
                next = 2000;
            }
            sim->steps_per_frame = next;
        }
    }
    if (sim->solver.step >= sim->setup.steps && sim->state == HEM_SIM_RUNNING) {
        sim->state = HEM_SIM_DONE;
        HEM_INFO("solver: run complete (%u steps, %.3g s simulated)", sim->setup.steps,
                 hem_sim_time(sim));
    }
}

void hem_sim_frame(HemSim *sim) {
    if (!sim->has_solver) {
        return;
    }
    if (sim->state == HEM_SIM_RUNNING) {
        run_steps(sim, (uint32_t)sim->steps_per_frame);
    }
    hem_gpu_pump(sim->gpu);
    pump_probes(sim);
}

void hem_sim_step(HemSim *sim, uint32_t n) {
    if (sim->state == HEM_SIM_READY || sim->state == HEM_SIM_PAUSED) {
        run_steps(sim, n);
        sim->state = sim->solver.step >= sim->setup.steps ? HEM_SIM_DONE : HEM_SIM_PAUSED;
    }
}

uint32_t hem_sim_step_index(const HemSim *sim) {
    return sim->has_solver ? sim->solver.step : 0u;
}

double hem_sim_time(const HemSim *sim) {
    return sim->has_setup ? (double)hem_sim_step_index(sim) * sim->setup.dt : 0.0;
}

const char *hem_sim_state_name(HemSimState s) {
    switch (s) {
    case HEM_SIM_EMPTY:
        return "NO SCENE";
    case HEM_SIM_READY:
        return "READY";
    case HEM_SIM_RUNNING:
        return "RUNNING";
    case HEM_SIM_PAUSED:
        return "PAUSED";
    case HEM_SIM_DONE:
        return "COMPLETE";
    case HEM_SIM_UNSTABLE:
        return "UNSTABLE";
    case HEM_SIM_ERROR:
        return "ERROR";
    }
    return "?";
}
