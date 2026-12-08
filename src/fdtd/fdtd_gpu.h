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
    HEM_K_SYNC_H,
    HEM_K_SYNC_E,
    HEM_K_TFSF_H,
    HEM_K_TFSF_E,
    HEM_K_INC_H,
    HEM_K_INC_E,
    HEM_K_DFT,
    HEM_K_DISP_PRE,
    HEM_K_DISP_POST,
    HEM_K_PORTS,
    HEM_K_CONFORMAL,
    HEM_K_COUNT
};

typedef struct HemFdtdGpu {
    HemGpu *gpu;
    const HemFdtdSetup *s;
    WGPUBuffer params, E, H, mat_e, mat_h, coef, src_idx, src_wave, probe_idx, probe_out, counter;
    WGPUBuffer prof, psi_e, psi_h;
    WGPUBuffer inc_e, inc_h, inc_wave, dft;
    WGPUBuffer disp_idx, disp_mat, pole_tab, disp_p, disp_dp;
    WGPUBuffer port_edge, port_tab, port_v;
    WGPUBuffer conf;
    WGPUBuffer *mon_ubo; /* one uniform buffer per monitor */
    WGPUBindGroup *mon_bind;
    WGPUComputePipeline pipe[HEM_K_COUNT];
    WGPUBindGroup bind[HEM_K_COUNT];
    uint32_t step;
    uint32_t batch;         /* steps encoded per command buffer */
    uint32_t max_groups;    /* workgroups per dispatch dimension */
    unsigned long err_mark; /* device error count when this solver last checked */
    char error[256];        /* why init, run or a readback failed */
} HemFdtdGpu;

/** -1 on failure with the reason in g->error (kept after the cleanup). */
int hem_fdtd_gpu_init(HemFdtdGpu *g, HemGpu *gpu, const HemFdtdSetup *s);
/** Encode and submit up to `nsteps` steps (clamped to the total). Does not wait. -1 when the
 *  device reported an error or was lost (reason in g->error): the results are not valid. */
int hem_fdtd_gpu_run(HemFdtdGpu *g, uint32_t nsteps);
/** Wait for the GPU, then copy probe samples [steps * nprobe] into `out`. */
int hem_fdtd_gpu_read_probes(HemFdtdGpu *g, float *out);
/** Wait for the GPU, then copy E and H (3n floats each) into host arrays. */
int hem_fdtd_gpu_read_fields(HemFdtdGpu *g, float *E, float *H);
/** Wait for the GPU, then copy one plane of field component `comp` (0..5), normal to `axis`
 *  at node `index`, into out[u + w * v] (u, v: the other two axes in x, y, z order). */
int hem_fdtd_gpu_read_slice(HemFdtdGpu *g, int comp, int axis, uint32_t index, float *out);
/** Wait for the GPU, then copy port voltages [steps * nport]. */
int hem_fdtd_gpu_read_ports(HemFdtdGpu *g, float *out);
/** Wait for the GPU, then copy the DFT monitor buffer (setup->dft_count floats). */
int hem_fdtd_gpu_read_dft(HemFdtdGpu *g, float *out);
void hem_fdtd_gpu_destroy(HemFdtdGpu *g);

#endif
