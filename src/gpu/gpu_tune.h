/*
 * GPU tuning cache: the workgroup shapes measured fastest on one GPU, kept per adapter and
 * driver in the per-user settings folder (gpu-tuning.json), so each GPU is timed once.
 *
 * A shape never changes what a kernel computes, only how its threads are grouped: kernels
 * that are tuned this way compute each output from its own inputs alone (no workgroup sums),
 * so every shape gives bit-identical results (tested in gpu.vs_cpu and gpu.tune).
 *
 * HEM_GPU_TUNE: "0" never tunes and uses the built-in shapes (and ignores the cache),
 * "auto" (default) tunes once per adapter on hardware GPUs, "force" tunes again on each start.
 */
#ifndef HEM_GPU_TUNE_H
#define HEM_GPU_TUNE_H

#include "gpu/gpu_context.h"

#include <stddef.h>
#include <stdint.h>

/* Kernel families that are tuned (the cache's keys). */
#define HEM_TUNE_FDTD_FIELD "fdtd.field" /* update_h, update_e, update_e_pic */

typedef enum HemTuneMode {
    HEM_TUNE_OFF = 0, /* the built-in shapes */
    HEM_TUNE_AUTO,    /* the cached shape; tune once when there is none (hardware GPUs) */
    HEM_TUNE_FORCE    /* tune again, then cache */
} HemTuneMode;

/** The mode from HEM_GPU_TUNE (auto when unset or not recognised). */
HemTuneMode hem_gpu_tune_mode(void);

/** The cache file's path (in the settings folder); -1 when there is no settings folder. */
int hem_gpu_tune_path(char *out, size_t size);

/** The key naming this adapter, backend, driver and HEM version in the cache: a new driver or
 *  a new HEM (whose kernels may differ) is timed again. */
void hem_gpu_tune_key(const HemGpu *gpu, char *out, size_t size);

/** The cached shape of `kernel` on this adapter: 0 and `wg` filled, or -1 when none. */
int hem_gpu_tune_get(const HemGpu *gpu, const char *kernel, uint32_t wg[3]);
/** Cache a shape with its measured speed-up over the built-in shape (1.0 = the same).
 *  0, or -1 when the file cannot be written. */
int hem_gpu_tune_put(const HemGpu *gpu, const char *kernel, const uint32_t wg[3], double speedup);
/** Forget this adapter's entries (gpu != NULL) or the whole cache (gpu == NULL). */
int hem_gpu_tune_forget(const HemGpu *gpu);

/** 1 when `wg` fits the device: each size within its axis limit, the product within the
 *  invocation limit, z at most 64 (the WebGPU minimum). */
int hem_gpu_tune_fits(const HemGpu *gpu, const uint32_t wg[3]);

#endif
