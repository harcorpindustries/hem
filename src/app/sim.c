#include "app/sim.h"

#include "hem/hem.h"

#include "fdtd/nf2ff.h"
#include "io/run_state.h"
#include "scene/scene_json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void hem_sim_init(HemSim *sim, HemGpu *gpu) {
    memset(sim, 0, sizeof *sim);
    sim->gpu = gpu;
    sim->auto_speed = 1;
    sim->ff_budget = 0.010;
    sim->steps_per_frame = 4;
    hem_readback_init(&sim->probe_rb);
}

static void log_conformal(const HemFdtdSetup *s) {
    if (s->nwire) {
        HEM_INFO("thin wires: Courant factor %.3f in use", s->courant);
    }
    if (s->nconf) {
        HEM_INFO("sub-cell: %u face corrections (%u reopened edges, %u stabilised, %u wires)",
                 s->nconf, s->conf_edges, s->conf_clamped, s->nwire);
    }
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

static void clear_far_field(HemSim *sim) {
    free(sim->ff_dbsm);
    sim->ff_dbsm = NULL;
    free(sim->ff_dft);
    sim->ff_dft = NULL;
    sim->ff_busy = 0;
    sim->ff_done = sim->ff_total = 0;
    sim->ff_ready = 0;
    sim->ff_nfreq = 0;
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
    clear_far_field(sim);
    hem_sp_free(&sim->sp);
    hem_readback_destroy(&sim->probe_rb);
}

int hem_sim_reset(HemSim *sim) {
    release_run(sim);
    if (!sim->has_setup) {
        sim->state = HEM_SIM_EMPTY;
        return -1;
    }
    if (hem_fdtd_gpu_init(&sim->solver, sim->gpu, &sim->setup) != 0) {
        snprintf(sim->error, sizeof sim->error, "GPU solver: %s",
                 sim->solver.error[0] ? sim->solver.error : "initialisation failed");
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
    clear_far_field(sim);
    hem_sp_free(&sim->sp);
    sim->sp_ready = 0;
    sim->sweep_active = 0;
    sim->scene = *scene;
    sim->has_scene = 1;
    sim->setup = setup;
    sim->has_setup = 1;
    snprintf(sim->source, sizeof sim->source, "%s", label);
    sim->error[0] = '\0';
    HEM_INFO("scene '%s': grid %ux%ux%u (%.2f M nodes), %u steps, dt %.3g s", sim->scene.name,
             setup.nx, setup.ny, setup.nz, (double)setup.n * 1e-6, setup.steps, setup.dt);
    log_conformal(&setup);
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
    clear_far_field(sim);
    sim->setup = setup;
    sim->has_setup = 1;
    sim->error[0] = '\0';
    HEM_INFO("scene '%s' updated: grid %ux%ux%u (%.2f M nodes), %u steps, dt %.3g s",
             sim->scene.name, setup.nx, setup.ny, setup.nz, (double)setup.n * 1e-6, setup.steps,
             setup.dt);
    log_conformal(&setup);
    return hem_sim_reset(sim);
}

int hem_sim_load_file(HemSim *sim, const char *path, HemMeshGate *gate) {
    char err[512];
    HemScene scene;
    if (hem_scene_load_json_gated(path, &scene, gate, err, sizeof err) != 0) {
        HEM_FAIL("scene: %s", err);
        snprintf(sim->error, sizeof sim->error, "%s", err);
        return -1;
    }
    return adopt_scene(sim, &scene, path);
}

int hem_sim_load_text_in(HemSim *sim, const char *json, const char *file, HemMeshGate *gate) {
    char err[512];
    HemScene scene;
    if (hem_scene_parse_json_in_gated(json, file, &scene, gate, err, sizeof err) != 0) {
        HEM_FAIL("scene: %s", err);
        snprintf(sim->error, sizeof sim->error, "%s", err);
        return -1;
    }
    return adopt_scene(sim, &scene, file);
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

void hem_sim_settle(HemSim *sim) {
    if (!sim->inflight) {
        return;
    }
    const uint32_t n = sim->inflight;
    sim->inflight = 0;
    hem_gpu_wait_idle(sim->gpu);
    /* from submission to done: the GPU's time when it was still busy here, else at most the
     * time the app took to build the frame (then the GPU has room for more steps) */
    const double dt = hem_clock_seconds() - sim->t_submit;
    if (dt > 0.0) {
        const double rate = (double)sim->setup.n * n / dt * 1e-6;
        sim->rate_mcells = sim->rate_mcells > 0.0 ? 0.8 * sim->rate_mcells + 0.2 * rate : rate;
        if (sim->auto_speed && !sim->throttle && !sim->hold_speed) {
            /* aim for ~12 ms of solver time per frame */
            sim->steps_per_frame =
                hem_sim_speed_next(&sim->speed, sim->steps_per_frame, n, sim->speed_dt);
            sim->speed_dt = 0.0;
        }
    }
}

static void run_steps(HemSim *sim, uint32_t n) {
    if (!sim->has_solver || n == 0) {
        return;
    }
    hem_sim_settle(sim); /* anything still in flight from an earlier call */
    /* auto speed times the steps alone now and then (src/app/sim_speed.h): nothing queued
     * ahead of them (the frame drawn last can take longer than the steps), waited for at once */
    const int timed =
        sim->auto_speed && !sim->throttle && sim->speed_turns++ % HEM_SIM_SPEED_EVERY == 0;
    if (timed) {
        hem_gpu_wait_idle(sim->gpu);
    }
    sim->t_submit = hem_clock_seconds();
    const uint32_t first = sim->solver.step;
    if (hem_fdtd_gpu_run(&sim->solver, n) != 0) {
        HEM_FAIL("solver: %s", sim->solver.error);
        snprintf(sim->error, sizeof sim->error, "%s", sim->solver.error);
        sim->state = HEM_SIM_ERROR;
        return;
    }
    if (timed) {
        hem_gpu_wait_idle(sim->gpu);
        sim->speed_dt = hem_clock_seconds() - sim->t_submit;
    }
    /* not waited for here: the app builds the frame while the GPU works */
    sim->inflight = sim->solver.step - first;
    sim->steps_total += (long)sim->inflight;
    if (sim->solver.step >= sim->setup.steps && sim->state == HEM_SIM_RUNNING) {
        sim->state = HEM_SIM_DONE;
        HEM_INFO("solver: run complete (%u steps, %.3g s simulated)", sim->setup.steps,
                 hem_sim_time(sim));
        sim->completed_pending = 1;
    }
}

/* RCS cuts (phi = 0 and 90 deg) at every far-field frequency from the finished run. */
static void compute_far_field(HemSim *sim) {
    const HemFdtdSetup *g = &sim->setup;
    clear_far_field(sim);
    if (!g->nf2ff || !g->dft_count) {
        return;
    }
    const HemFdtdMonitor *m = &g->mon[g->ff_mon[0]];
    const int nf = (int)m->nfreq;
    sim->ff_dft = (float *)malloc((size_t)g->dft_count * sizeof(float));
    sim->ff_dbsm = (float *)malloc((size_t)nf * HEM_FF_CUTS * HEM_FF_POINTS * sizeof(float));
    if (!sim->ff_dft || !sim->ff_dbsm || hem_fdtd_gpu_read_dft(&sim->solver, sim->ff_dft) != 0) {
        HEM_FAIL("far field: readback failed");
        clear_far_field(sim);
        return;
    }
    for (int f = 0; f < nf; ++f) {
        sim->ff_freq[f] = m->freq[f];
    }
    sim->ff_nfreq = nf;
    sim->ff_total = nf * HEM_FF_CUTS * HEM_FF_POINTS;
    sim->ff_done = 0;
    sim->ff_busy = 1;
    sim->ff_per_dir = 0.0; /* the first batch a whole cut, then at its pace */
    sim->ff_t0 = hem_clock_seconds();
}

/* Advance the far-field transform for at most `budget` seconds (it runs across frames so the
 * UI stays responsive). The directions of a cut go in batches (hem_nf2ff_rcs_many): as many
 * as the budget left takes at the last batch's pace, at least 4 (the first a whole cut). */
static void far_field_step(HemSim *sim, double budget) {
    if (!sim->ff_busy) {
        return;
    }
    const HemFdtdSetup *g = &sim->setup;
    const double pi = 3.14159265358979323846;
    const double t_end = hem_clock_seconds() + budget;
    while (sim->ff_done < sim->ff_total) {
        const int k = sim->ff_done;
        const int t0 = k % HEM_FF_POINTS;
        const int cut = (k / HEM_FF_POINTS) % HEM_FF_CUTS;
        const int f = k / (HEM_FF_POINTS * HEM_FF_CUTS);
        int n = HEM_FF_POINTS - t0; /* the rest of the cut */
        if (sim->ff_per_dir > 0.0) {
            const double left = t_end - hem_clock_seconds();
            const double fit = left / sim->ff_per_dir;
            n = fit < 4.0 ? 4 : (fit < (double)n ? (int)fit : n);
            n = n > HEM_FF_POINTS - t0 ? HEM_FF_POINTS - t0 : n;
        }
        double th[HEM_FF_POINTS], ph[HEM_FF_POINTS], out[HEM_FF_POINTS][3];
        for (int i = 0; i < n; ++i) {
            th[i] = pi * (double)(t0 + i) / (double)(HEM_FF_POINTS - 1);
            ph[i] = cut * pi * 0.5;
        }
        const double ts = hem_clock_seconds();
        if (hem_nf2ff_rcs_many(g, sim->ff_dft, (uint32_t)f, (size_t)n, th, ph, out) == -1) {
            memset(out, 0, sizeof out); /* as one direction at a time left them */
        }
        const double te = hem_clock_seconds();
        sim->ff_per_dir = (te - ts) / (double)n;
        for (int i = 0; i < n; ++i) {
            sim->ff_dbsm[k + i] = (float)(10.0 * log10(out[i][0] + 1e-30));
        }
        sim->ff_done += n;
        if (te > t_end) {
            return;
        }
    }
    free(sim->ff_dft);
    sim->ff_dft = NULL;
    sim->ff_busy = 0;
    sim->ff_ready = 1;
    HEM_INFO("far field: %d frequencies, %d cuts in %.2f s", sim->ff_nfreq, HEM_FF_CUTS,
             hem_clock_seconds() - sim->ff_t0);
}

static void set_excite(HemSim *sim, int j) {
    for (int p = 0; p < sim->scene.n_ports; ++p) {
        sim->scene.ports[p].excite = p == j;
    }
}

static void restore_excite(HemSim *sim) {
    for (int p = 0; p < sim->scene.n_ports && p < HEM_MAX_PORTS; ++p) {
        sim->scene.ports[p].excite = sim->sweep_saved_excite[p];
    }
}

int hem_sim_sweep_start(HemSim *sim) {
    char err[256];
    if (!sim->has_scene) {
        return -1;
    }
    hem_sp_free(&sim->sp);
    sim->sp_ready = 0;
    if (hem_sp_alloc(&sim->scene, &sim->sp, err, sizeof err) != 0) {
        HEM_WARN("%s", err);
        snprintf(sim->error, sizeof sim->error, "%s", err);
        return -1;
    }
    for (int p = 0; p < sim->scene.n_ports && p < HEM_MAX_PORTS; ++p) {
        sim->sweep_saved_excite[p] = sim->scene.ports[p].excite;
    }
    sim->sweep_active = 1;
    sim->sweep_port = 0;
    set_excite(sim, 0);
    if (hem_sim_apply(sim) != 0) {
        sim->sweep_active = 0;
        restore_excite(sim);
        hem_sp_free(&sim->sp);
        return -1;
    }
    HEM_INFO("sparams: sweep started, %d ports x %d frequencies", sim->sp.nports, sim->sp.nfreq);
    sim->state = HEM_SIM_RUNNING;
    return 0;
}

void hem_sim_sweep_cancel(HemSim *sim) {
    if (!sim->sweep_active) {
        return;
    }
    sim->sweep_active = 0;
    restore_excite(sim);
    hem_sp_free(&sim->sp);
    hem_sim_apply(sim);
    HEM_WARN("sparams: sweep cancelled");
}

static void sweep_collect(HemSim *sim) {
    const HemFdtdSetup *g = &sim->setup;
    const int j = sim->sweep_port;
    const int np = sim->sp.nports;
    float *v = (float *)calloc((size_t)g->steps * (size_t)np, sizeof(float));
    if (!v || (int)g->nport != np || hem_fdtd_gpu_read_ports(&sim->solver, v) != 0 ||
        hem_sp_add_column(&sim->sp, j, &sim->scene.ports[j].wave, g, v) != 0) {
        free(v);
        HEM_FAIL("sparams: could not read the port voltages for port %d", j + 1);
        hem_sim_sweep_cancel(sim);
        return;
    }
    free(v);
    HEM_INFO("sparams: port %d/%d done", j + 1, np);
    if (j + 1 < np) {
        sim->sweep_port = j + 1;
        set_excite(sim, j + 1);
        if (hem_sim_apply(sim) != 0) {
            hem_sim_sweep_cancel(sim);
            return;
        }
        sim->state = HEM_SIM_RUNNING;
        return;
    }
    sim->sweep_active = 0;
    restore_excite(sim);
    sim->sp_ready = 1;
    HEM_INFO("sparams: sweep complete");
    hem_sim_apply(sim);
}

static void handle_completion(HemSim *sim) {
    if (!sim->completed_pending) {
        return;
    }
    sim->completed_pending = 0;
    if (sim->sweep_active) {
        sweep_collect(sim);
    } else {
        compute_far_field(sim);
    }
}

void hem_sim_frame(HemSim *sim) {
    far_field_step(sim, sim->ff_budget);
    if (!sim->has_solver) {
        return;
    }
    if (sim->state == HEM_SIM_RUNNING) {
        uint32_t n = (uint32_t)sim->steps_per_frame;
        if (sim->throttle && sim->rate_mcells > 0.0 && sim->setup.n > 0) {
            /* a drag: the steps that fit the drag budget at the measured rate, at least one */
            const double fit = sim->rate_mcells * 1e6 * HEM_SIM_DRAG_BUDGET / (double)sim->setup.n;
            const uint32_t cap = fit < 1.0 ? 1u : (fit > 2000.0 ? 2000u : (uint32_t)fit);
            n = n < cap ? n : cap;
        }
        run_steps(sim, n);
    }
    hem_gpu_pump(sim->gpu);
    pump_probes(sim);
    handle_completion(sim);
}

void hem_sim_step(HemSim *sim, uint32_t n) {
    if (sim->state == HEM_SIM_READY || sim->state == HEM_SIM_PAUSED) {
        run_steps(sim, n);
        if (sim->solver.step >= sim->setup.steps && sim->state != HEM_SIM_DONE) {
            sim->completed_pending = 1;
        }
        sim->state = sim->solver.step >= sim->setup.steps ? HEM_SIM_DONE : HEM_SIM_PAUSED;
        handle_completion(sim);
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

/* ------------------------------------------------------------------ run state (projects) */

int hem_sim_state_get(HemSim *sim, HemState *st, char *err, size_t n) {
    if (!sim->has_solver) {
        snprintf(err, n, "there is no run");
        return -1;
    }
    if (sim->sweep_active) {
        snprintf(err, n, "an S-parameter sweep is running");
        return -1;
    }
    if (sim->state == HEM_SIM_UNSTABLE || sim->state == HEM_SIM_ERROR) {
        snprintf(err, n, "the run failed");
        return -1;
    }
    hem_sim_settle(sim);
    if (hem_fdtd_gpu_state_get(&sim->solver, st, "") != 0) {
        snprintf(err, n, "%s", sim->solver.error[0] ? sim->solver.error : "GPU readback failed");
        return -1;
    }
    return 0;
}

int hem_sim_state_set(HemSim *sim, const HemState *st, char *err, size_t n) {
    if (hem_sim_reset(sim) != 0) {
        snprintf(err, n, "%s", sim->error);
        return -1;
    }
    if (hem_fdtd_gpu_state_set(&sim->solver, st, "", err, n) != 0) {
        (void)hem_sim_reset(sim); /* nothing of the saved run stays half loaded */
        return -1;
    }
    hem_gpu_wait_idle(sim->gpu);
    /* the probes' history up to the saved step, read at once */
    const HemFdtdSetup *s = &sim->setup;
    if (s->nprobe && sim->probe_hist &&
        hem_fdtd_gpu_read_probes(&sim->solver, sim->probe_hist) == 0) {
        sim->probe_upto = sim->solver.step;
    }
    if (sim->solver.step >= s->steps) {
        sim->state = HEM_SIM_DONE;
        sim->completed_pending = 1; /* far field and the rest, as after a run */
    } else {
        sim->state = sim->solver.step > 0 ? HEM_SIM_PAUSED : HEM_SIM_READY;
    }
    return 0;
}
