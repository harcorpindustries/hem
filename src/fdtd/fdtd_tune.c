/*
 * Workgroup shape of the FDTD field updates, tuned per GPU (gpu/gpu_tune.h).
 *
 * The tuner builds a throw-away solver on a fixed CPML box for each candidate shape and times
 * a few batches of steps; the user's run is never touched. A shape only regroups the threads
 * of update_h and update_e, where each thread updates its own node from neighbouring values,
 * so every shape computes bit-identical fields. A shape is kept only when it is clearly faster
 * than the built-in 8 x 8 x 4; otherwise the built-in shape is cached, so the GPU is not timed
 * again.
 */
#include "fdtd/fdtd_tune.h"

#include "fdtd/fdtd_gpu.h"
#include "gpu/gpu_tune.h"
#include "hem/hem.h"
#include "io/parse_num.h"
#include "platform/thread.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The candidates: x is the unit-stride axis, so most are wide in x. The first is the built-in
 * shape; shapes over the device's limits are skipped. */
static const uint32_t k_cand[][3] = {{8, 8, 4},  {16, 8, 2}, {32, 4, 2}, {32, 8, 1}, {16, 4, 4},
                                     {32, 2, 4}, {64, 4, 1}, {64, 2, 2}, {32, 4, 1}, {16, 8, 4},
                                     {32, 4, 4}, {32, 8, 2}, {64, 4, 2}, {16, 16, 2}};
#define N_CAND ((int)(sizeof k_cand / sizeof k_cand[0]))

/* A shape must beat the built-in one by this much to be kept (run-to-run noise is about 2 %). */
#define KEEP_GAIN 1.03

/* The timed box: 96 mm of 1 mm cells with a 10-cell CPML and a dipole, about 1.6 M nodes. Large
 * enough that the field updates dominate a step, small enough to time in well under a second
 * per shape. */
#define K_SCENE                                                                                    \
    "{\"schema_version\":1,\"domain\":{\"min\":-%g,\"max\":%g,\"cell\":0.001},"                    \
    "\"time\":{\"steps\":4096},\"boundaries\":\"cpml\",\"pml\":{\"cells\":10},"                    \
    "\"sources\":[{\"name\":\"d\",\"type\":\"current\",\"component\":\"Ez\","                      \
    "\"position\":[0,0,0.0005],\"waveform\":{\"type\":\"ricker\",\"f0\":6e9,"                      \
    "\"amplitude\":0.001}}]}"
#define TUNE_HALF_CELLS 48 /* 96 cells across (117 with the CPML): about 1.6 M nodes */

#define WARM_STEPS  8u
#define TIMED_STEPS 16u

/* Set to stop a tuning run early (hem_fdtd_tune_background_stop). */
static HemOnce g_cancel_once = HEM_ONCE_INIT;
static HemMutex g_cancel_lock;
static int g_cancel;

static void init_cancel(void) {
    hem_mutex_init(&g_cancel_lock);
}

static int cancelled(void) {
    hem_once(&g_cancel_once, init_cancel);
    hem_mutex_lock(&g_cancel_lock);
    const int c = g_cancel;
    hem_mutex_unlock(&g_cancel_lock);
    return c;
}

static void set_cancel(int v) {
    hem_once(&g_cancel_once, init_cancel);
    hem_mutex_lock(&g_cancel_lock);
    g_cancel = v;
    hem_mutex_unlock(&g_cancel_lock);
}

static double now_s(void) {
    struct timespec ts;
    if (timespec_get(&ts, TIME_UTC) == 0) {
        return 0.0;
    }
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

/* Steps per second of `wg` (best of `reps` timings); 0 when the shape failed. */
static double time_shape(HemGpu *gpu, const HemFdtdSetup *s, const uint32_t wg[3], int reps) {
    memcpy(gpu->field_wg, wg, sizeof gpu->field_wg);
    HemFdtdGpu g;
    const int ok = hem_fdtd_gpu_init(&g, gpu, s) == 0;
    memset(gpu->field_wg, 0, sizeof gpu->field_wg);
    if (!ok) {
        return 0.0;
    }
    double best = 0.0;
    if (hem_fdtd_gpu_run(&g, WARM_STEPS) == 0) {
        hem_gpu_wait_idle(gpu);
        for (int r = 0; r < reps; ++r) {
            const double t0 = now_s();
            if (hem_fdtd_gpu_run(&g, TIMED_STEPS) != 0) {
                best = 0.0;
                break;
            }
            hem_gpu_wait_idle(gpu);
            const double dt = now_s() - t0;
            const double rate = dt > 0.0 ? TIMED_STEPS / dt : 0.0;
            best = rate > best ? rate : best;
        }
    }
    hem_fdtd_gpu_destroy(&g);
    return best;
}

int hem_fdtd_tune(HemGpu *gpu, HemFdtdTune *out, char *err, size_t err_size) {
    return hem_fdtd_tune_box(gpu, TUNE_HALF_CELLS, out, err, err_size);
}

int hem_fdtd_tune_box(HemGpu *gpu, int half_cells, HemFdtdTune *out, char *err, size_t err_size) {
    memset(out, 0, sizeof *out);
    out->best[0] = HEM_FIELD_WG_X;
    out->best[1] = HEM_FIELD_WG_Y;
    out->best[2] = HEM_FIELD_WG_Z;
    out->speedup = 1.0;
    char txt[sizeof K_SCENE + 64];
    const double half = 0.001 * (double)(half_cells < 8 ? 8 : half_cells);
    snprintf(txt, sizeof txt, K_SCENE, half, half);
    HemScene scene;
    if (hem_scene_parse_json(txt, &scene, err, err_size) != 0) {
        return -1;
    }
    HemFdtdSetup s;
    if (hem_fdtd_setup_build(&scene, &s, err, err_size) != 0) {
        hem_scene_free(&scene);
        return -1;
    }
    out->nodes = (uint64_t)s.nx * s.ny * s.nz;
    const double t0 = now_s();
    const int tiling = gpu->tiling;
    gpu->tiling = 0; /* the tiled kernels have a fixed shape */
    gpu->tuning = 1;
    /* round 1: every shape once; round 2: the built-in shape and the three fastest, three
     * more times each (the best timing of each counts) */
    for (int c = 0; c < N_CAND && out->n < HEM_TUNE_MAX_CAND && !cancelled(); ++c) {
        if (!hem_gpu_tune_fits(gpu, k_cand[c])) {
            continue;
        }
        HemFdtdTuneShape *e = &out->cand[out->n++];
        memcpy(e->wg, k_cand[c], sizeof e->wg);
        e->steps_per_s = time_shape(gpu, &s, e->wg, 2);
    }
    /* the built-in shape and the three fastest others */
    int top[4] = {0, -1, -1, -1};
    for (int t = 1; t < 4; ++t) {
        for (int i = 1; i < out->n; ++i) {
            const int taken = i == top[1] || i == top[2];
            if (!taken &&
                (top[t] < 0 || out->cand[i].steps_per_s > out->cand[top[t]].steps_per_s)) {
                top[t] = i;
            }
        }
    }
    for (int t = 0; t < 4 && !cancelled(); ++t) {
        if (top[t] >= 0) {
            HemFdtdTuneShape *e = &out->cand[top[t]];
            const double r = time_shape(gpu, &s, e->wg, 3);
            e->steps_per_s = r > e->steps_per_s ? r : e->steps_per_s;
        }
    }
    gpu->tuning = 0;
    gpu->tiling = tiling;
    out->seconds = now_s() - t0;
    hem_fdtd_setup_free(&s);
    hem_scene_free(&scene);

    if (cancelled()) {
        snprintf(err, err_size, "cancelled");
        return -1;
    }
    const double base = out->n ? out->cand[0].steps_per_s : 0.0;
    if (base <= 0.0) {
        snprintf(err, err_size, "the built-in field update shape did not run");
        return -1;
    }
    int win = 0;
    for (int i = 1; i < out->n; ++i) {
        if (out->cand[i].steps_per_s > out->cand[win].steps_per_s) {
            win = i;
        }
    }
    if (out->cand[win].steps_per_s >= KEEP_GAIN * base) {
        memcpy(out->best, out->cand[win].wg, sizeof out->best);
        out->speedup = out->cand[win].steps_per_s / base;
    }
    out->base_steps_per_s = base;
    if (hem_gpu_tune_put(gpu, HEM_TUNE_FDTD_FIELD, out->best, out->speedup) != 0) {
        HEM_WARN("fdtd: could not write the GPU tuning cache");
    }
    HEM_INFO("fdtd: tuned the field updates on %s in %.1f s: %ux%ux%u (%.2fx the built-in "
             "8x8x4)",
             gpu->adapter_name, out->seconds, out->best[0], out->best[1], out->best[2],
             out->speedup);
    return 0;
}

/* The keys tuned again in this process under HEM_GPU_TUNE=force (once each). */
static HemOnce g_once = HEM_ONCE_INIT;
static HemMutex g_lock;
static char g_forced[8][1024];
static int g_nforced;

static void init_lock(void) {
    hem_mutex_init(&g_lock);
}

/* 1 the first time this adapter is seen under force (and remembers it). */
static int force_first(const HemGpu *gpu) {
    char key[1024];
    hem_gpu_tune_key(gpu, key, sizeof key);
    hem_once(&g_once, init_lock);
    hem_mutex_lock(&g_lock);
    int first = 1;
    for (int i = 0; i < g_nforced; ++i) {
        first &= strcmp(g_forced[i], key) != 0;
    }
    if (first && g_nforced < 8) {
        snprintf(g_forced[g_nforced++], sizeof g_forced[0], "%s", key);
    }
    hem_mutex_unlock(&g_lock);
    return first;
}

/* 1 when this adapter is a GPU worth timing: software adapters (lavapipe, WARP, SwiftShader)
 * are slow to time and gain nothing. */
static int hardware(const HemGpu *gpu) {
    return gpu->adapter_type == WGPUAdapterType_DiscreteGPU ||
           gpu->adapter_type == WGPUAdapterType_IntegratedGPU;
}

HemFieldShapeSource hem_fdtd_field_shape(HemGpu *gpu, uint32_t wg[3]) {
    wg[0] = HEM_FIELD_WG_X;
    wg[1] = HEM_FIELD_WG_Y;
    wg[2] = HEM_FIELD_WG_Z;
    if (gpu->field_wg[0]) {
        memcpy(wg, gpu->field_wg, 3 * sizeof wg[0]);
        return HEM_SHAPE_SET;
    }
    const char *env = getenv("HEM_FIELD_WG");
    int v[3];
    if (env && env[0]) {
        if (hem_parse_ints(env, ',', 1, 1024, v, 3) == 0) {
            const uint32_t e[3] = {(uint32_t)v[0], (uint32_t)v[1], (uint32_t)v[2]};
            if (hem_gpu_tune_fits(gpu, e)) {
                memcpy(wg, e, sizeof e);
                return HEM_SHAPE_ENV;
            }
        }
        HEM_WARN("fdtd: HEM_FIELD_WG='%s' is not x,y,z within this GPU's workgroup limits; "
                 "ignored",
                 env);
    }
    const HemTuneMode mode = hem_gpu_tune_mode();
    if (mode == HEM_TUNE_OFF || gpu->tuning) {
        return HEM_SHAPE_BUILTIN;
    }
    const int force = mode == HEM_TUNE_FORCE && !gpu->no_auto_tune && force_first(gpu);
    if (!force && hem_gpu_tune_get(gpu, HEM_TUNE_FDTD_FIELD, wg) == 0) {
        return HEM_SHAPE_CACHED;
    }
    if (gpu->no_auto_tune) { /* the app tunes on a worker; until then, the built-in shape */
        wg[0] = HEM_FIELD_WG_X;
        wg[1] = HEM_FIELD_WG_Y;
        wg[2] = HEM_FIELD_WG_Z;
        return HEM_SHAPE_BUILTIN;
    }
    if (!hardware(gpu) && !force) {
        return HEM_SHAPE_BUILTIN;
    }
    HemFdtdTune t;
    char err[256] = "";
    if (hem_fdtd_tune(gpu, &t, err, sizeof err) != 0) {
        HEM_WARN("fdtd: GPU tuning failed (%s); using the built-in shape", err);
        wg[0] = HEM_FIELD_WG_X;
        wg[1] = HEM_FIELD_WG_Y;
        wg[2] = HEM_FIELD_WG_Z;
        return HEM_SHAPE_BUILTIN;
    }
    memcpy(wg, t.best, 3 * sizeof wg[0]);
    return HEM_SHAPE_TUNED;
}

const char *hem_fdtd_shape_source_name(HemFieldShapeSource src) {
    switch (src) {
    case HEM_SHAPE_SET:
        return "set";
    case HEM_SHAPE_ENV:
        return "HEM_FIELD_WG";
    case HEM_SHAPE_CACHED:
        return "tuned (cached)";
    case HEM_SHAPE_TUNED:
        return "tuned";
    default:
        return "built-in";
    }
}

int hem_fdtd_tune_command(HemGpu *gpu, HemTuneAction action, HemTuneStatus *st, HemFdtdTune *t,
                          char *err, size_t err_size) {
    memset(st, 0, sizeof *st);
    HemGpu own;
    int opened = 0;
    if (!gpu) {
        HemGpuOptions opt;
        hem_gpu_options_from_env(&opt);
        if (hem_gpu_create_instance(&own, &opt) != 0 ||
            hem_gpu_create_device(&own, &opt, NULL) != 0) {
            hem_gpu_destroy(&own);
            snprintf(err, err_size, "no GPU adapter");
            return -1;
        }
        gpu = &own;
        opened = 1;
    }
    int rc = 0;
    if (action == HEM_TUNE_FORGET) {
        rc = hem_gpu_tune_forget(gpu);
        if (rc != 0) {
            snprintf(err, err_size, "could not write the tuning cache");
        }
    } else if (action == HEM_TUNE_RUN) {
        HemFdtdTune local;
        rc = hem_fdtd_tune(gpu, t ? t : &local, err, err_size);
    }
    snprintf(st->adapter, sizeof st->adapter, "%s", gpu->adapter_name);
    snprintf(st->backend, sizeof st->backend, "%s", hem_gpu_backend_name(gpu->backend_type));
    hem_gpu_tune_key(gpu, st->key, sizeof st->key);
    if (hem_gpu_tune_path(st->path, sizeof st->path) != 0) {
        st->path[0] = '\0';
    }
    st->mode = (int)hem_gpu_tune_mode();
    st->hardware = hardware(gpu);
    st->cached = hem_gpu_tune_get(gpu, HEM_TUNE_FDTD_FIELD, st->wg) == 0;
    /* the shape a run would use, without tuning now */
    const int tuning = gpu->tuning;
    gpu->tuning = 1;
    HemFieldShapeSource src = hem_fdtd_field_shape(gpu, st->wg);
    gpu->tuning = tuning;
    if (src == HEM_SHAPE_BUILTIN && st->cached && st->mode != HEM_TUNE_OFF) {
        (void)hem_gpu_tune_get(gpu, HEM_TUNE_FDTD_FIELD, st->wg);
        src = HEM_SHAPE_CACHED;
    }
    st->from = hem_fdtd_shape_source_name(src);
    if (opened) {
        hem_gpu_destroy(&own);
    }
    return rc;
}

/* ------------------------------------------------------------------ on a worker (the app) */

static HemThread g_worker;
static int g_worker_on;

void hem_fdtd_tune_background_stop(void);

static void tune_worker(void *arg) {
    (void)arg;
    HemTuneStatus st;
    HemFdtdTune *t = (HemFdtdTune *)calloc(1, sizeof *t);
    char err[256] = "";
    if (t && hem_fdtd_tune_command(NULL, HEM_TUNE_RUN, &st, t, err, sizeof err) != 0 &&
        strcmp(err, "cancelled") != 0) {
        HEM_WARN("fdtd: GPU tuning failed (%s); runs use the built-in shape", err);
    }
    free(t);
}

void hem_fdtd_tune_background_start(const HemGpu *gpu) {
    const HemTuneMode mode = hem_gpu_tune_mode();
    uint32_t wg[3];
    hem_fdtd_tune_background_stop(); /* a finished worker is joined; a running one restarts */
    if (mode == HEM_TUNE_OFF || !hardware(gpu) ||
        (mode == HEM_TUNE_AUTO && hem_gpu_tune_get(gpu, HEM_TUNE_FDTD_FIELD, wg) == 0)) {
        return;
    }
    set_cancel(0);
    if (hem_thread_start(&g_worker, tune_worker, NULL) == 0) {
        g_worker_on = 1;
        HEM_INFO("fdtd: timing the field update workgroup shapes on %s (once per GPU)",
                 gpu->adapter_name);
    }
}

void hem_fdtd_tune_background_stop(void) {
    if (!g_worker_on) {
        return;
    }
    set_cancel(1);
    hem_thread_join(g_worker);
    g_worker_on = 0;
    set_cancel(0);
}
