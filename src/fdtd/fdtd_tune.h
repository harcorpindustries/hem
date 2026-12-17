/*
 * Workgroup shape of the FDTD field updates, tuned per GPU (fdtd_tune.c, gpu/gpu_tune.h).
 */
#ifndef HEM_FDTD_TUNE_H
#define HEM_FDTD_TUNE_H

#include "gpu/gpu_context.h"

#include <stddef.h>
#include <stdint.h>

#define HEM_TUNE_MAX_CAND 24

typedef struct HemFdtdTuneShape {
    uint32_t wg[3];
    double steps_per_s; /* best timing on the tuning box; 0 when the shape failed */
} HemFdtdTuneShape;

typedef struct HemFdtdTune {
    int n;                                    /* shapes timed */
    HemFdtdTuneShape cand[HEM_TUNE_MAX_CAND]; /* cand[0] is the built-in 8 x 8 x 4 */
    uint32_t best[3];                         /* the shape kept (and cached) */
    double speedup;                           /* best over the built-in shape (1: kept it) */
    double base_steps_per_s;                  /* the built-in shape's speed */
    double seconds;                           /* how long the tuning took */
    uint64_t nodes;                           /* nodes of the tuning box */
} HemFdtdTune;

/** Time every candidate shape that fits the device on a throw-away CPML box, keep the fastest
 *  when it beats the built-in shape by 3 % or more, and cache the result for this adapter.
 *  0, or -1 with a message. */
int hem_fdtd_tune(HemGpu *gpu, HemFdtdTune *out, char *err, size_t err_size);
/** The same on a box `half_cells` cells from the centre to each side (hem_fdtd_tune: 48);
 *  tests use a small one. */
int hem_fdtd_tune_box(HemGpu *gpu, int half_cells, HemFdtdTune *out, char *err, size_t err_size);

typedef enum HemFieldShapeSource {
    HEM_SHAPE_BUILTIN = 0, /* 8 x 8 x 4 (tuning off, a software adapter, or tuning failed) */
    HEM_SHAPE_SET,         /* HemGpu.field_wg (tests, the tuner) */
    HEM_SHAPE_ENV,         /* HEM_FIELD_WG */
    HEM_SHAPE_CACHED,      /* this adapter's entry in the tuning cache */
    HEM_SHAPE_TUNED        /* timed just now (first run on this adapter, or HEM_GPU_TUNE=force) */
} HemFieldShapeSource;

/** The shape the field updates use on this device: HemGpu.field_wg, else HEM_FIELD_WG, else
 *  the cached tuned shape, else (hardware GPUs, HEM_GPU_TUNE not 0) tune now, else 8 x 8 x 4. */
HemFieldShapeSource hem_fdtd_field_shape(HemGpu *gpu, uint32_t wg[3]);
const char *hem_fdtd_shape_source_name(HemFieldShapeSource src);

typedef enum HemTuneAction {
    HEM_TUNE_SHOW = 0, /* report the cached shape */
    HEM_TUNE_RUN,      /* time the shapes again and cache the result */
    HEM_TUNE_FORGET    /* drop this adapter's entry: the next run tunes again */
} HemTuneAction;

/* What the front ends (hem-cli gpu-tune, the MCP tool gpu_tune, the app's Settings) report. */
typedef struct HemTuneStatus {
    char adapter[256];
    char backend[32];
    char key[1024];   /* the cache key (adapter, vendor, backend, driver, HEM version) */
    char path[4200];  /* the cache file */
    int mode;         /* HemTuneMode from HEM_GPU_TUNE */
    int hardware;     /* 1: a hardware GPU (software adapters are not tuned automatically) */
    int cached;       /* 1: the cache holds a shape for this adapter */
    uint32_t wg[3];   /* the shape the field updates will use */
    const char *from; /* where that shape comes from (hem_fdtd_shape_source_name) */
} HemTuneStatus;

/** Do `action` on `gpu` (or, when NULL, on a device opened as hem_gpu_options_from_env says)
 *  and fill `st`; `t` (may be NULL) gets the timings of HEM_TUNE_RUN. 0, or -1 with a
 *  message. */
int hem_fdtd_tune_command(HemGpu *gpu, HemTuneAction action, HemTuneStatus *st, HemFdtdTune *t,
                          char *err, size_t err_size);

/** The app: tune on a worker thread with a device of its own when HEM_GPU_TUNE allows, `gpu`
 *  is a hardware GPU and nothing is cached for it (force: always); returns at once. Runs that
 *  start meanwhile use the built-in shape (set HemGpu.no_auto_tune); later ones the result. */
void hem_fdtd_tune_background_start(const HemGpu *gpu);
/** Stop that worker (it gives up between two shapes) and wait for it; nothing when none. */
void hem_fdtd_tune_background_stop(void);

#endif
