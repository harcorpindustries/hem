/*
 * GPU FDTD solver: WGSL compute kernels driven through wgpu-native.
 */
#ifndef HEM_FDTD_GPU_H
#define HEM_FDTD_GPU_H

#include "fdtd/fdtd.h"
#include "gpu/gpu_context.h"

enum {
    HEM_K_UPDATE_H = 0,
    HEM_K_UPDATE_E,
    HEM_K_SOURCES,
    HEM_K_PROBES,
    HEM_K_ADVANCE,
    HEM_K_COUNT
};

typedef struct HemFdtdGpu {
    HemGpu *gpu;
    const HemFdtdSetup *s;
    WGPUBuffer params, E, H, mat_e, mat_h, coef, src_idx, src_wave, probe_idx, probe_out, counter;
    WGPUBuffer prof, psi_e, psi_h;
    WGPUComputePipeline pipe[HEM_K_COUNT];
    WGPUBindGroup bind[HEM_K_COUNT];
    uint32_t step;
    uint32_t batch; /* steps encoded per command buffer */
} HemFdtdGpu;

int hem_fdtd_gpu_init(HemFdtdGpu *g, HemGpu *gpu, const HemFdtdSetup *s);
/** Encode and submit up to `nsteps` steps (clamped to the total). Does not wait. */
int hem_fdtd_gpu_run(HemFdtdGpu *g, uint32_t nsteps);
/** Wait for the GPU, then copy probe samples [steps * nprobe] into `out`. */
int hem_fdtd_gpu_read_probes(HemFdtdGpu *g, float *out);
/** Wait for the GPU, then copy E and H (3n floats each) into host arrays. */
int hem_fdtd_gpu_read_fields(HemFdtdGpu *g, float *E, float *H);
void hem_fdtd_gpu_destroy(HemFdtdGpu *g);

#endif
