#include "fdtd/fdtd_gpu.h"

#include "hem/hem.h"

#include <stdlib.h>
#include <string.h>

#include "embed/fdtd_wgsl.h"

typedef struct GpuParams {
    uint32_t nx, ny, nz, n;
    float inv_dx, inv_dy, inv_dz;
    uint32_t nsrc, nprobe, total_steps;
    uint32_t npx, npy, npz;
    uint32_t sx, sy, sz;
} GpuParams;

static WGPUBuffer make_buffer(HemGpu *gpu, const char *label, uint64_t size, WGPUBufferUsage usage,
                              const void *data) {
    if (size < 16) {
        size = 16; /* bindings must be non-empty */
    }
    size = (size + 3u) & ~(uint64_t)3u;
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv(label);
    bd.size = size;
    bd.usage = usage | WGPUBufferUsage_CopyDst;
    WGPUBuffer b = wgpuDeviceCreateBuffer(gpu->device, &bd);
    if (b && data) {
        wgpuQueueWriteBuffer(gpu->queue, b, 0, data, (size_t)size);
    }
    return b;
}

/* Upload `bytes` from `data` into a buffer padded to at least 16 bytes. */
static WGPUBuffer make_buffer_from(HemGpu *gpu, const char *label, const void *data, uint64_t bytes,
                                   WGPUBufferUsage usage) {
    uint64_t padded = bytes < 16 ? 16 : (bytes + 3u) & ~(uint64_t)3u;
    if (!data || bytes == padded) {
        return make_buffer(gpu, label, padded, usage, data);
    }
    void *tmp = calloc(1, (size_t)padded);
    if (!tmp) {
        return NULL;
    }
    memcpy(tmp, data, (size_t)bytes);
    WGPUBuffer b = make_buffer(gpu, label, padded, usage, tmp);
    free(tmp);
    return b;
}

typedef struct BindSpec {
    uint32_t binding;
    WGPUBuffer buffer;
} BindSpec;

static WGPUBindGroup make_bind_group(HemFdtdGpu *g, WGPUComputePipeline pipe, const BindSpec *spec,
                                     size_t count) {
    WGPUBindGroupEntry entries[12];
    for (size_t i = 0; i < count; ++i) {
        WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
        e.binding = spec[i].binding;
        e.buffer = spec[i].buffer;
        e.offset = 0;
        e.size = wgpuBufferGetSize(spec[i].buffer);
        entries[i] = e;
    }
    WGPUBindGroupLayout layout = wgpuComputePipelineGetBindGroupLayout(pipe, 0);
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = layout;
    d.entryCount = count;
    d.entries = entries;
    WGPUBindGroup bg = wgpuDeviceCreateBindGroup(g->gpu->device, &d);
    wgpuBindGroupLayoutRelease(layout);
    return bg;
}

int hem_fdtd_gpu_init(HemFdtdGpu *g, HemGpu *gpu, const HemFdtdSetup *s) {
    memset(g, 0, sizeof *g);
    g->gpu = gpu;
    g->s = s;
    g->batch = 64;

    const uint64_t field_bytes = 3ull * s->n * sizeof(float);
    if (field_bytes > gpu->limits.maxStorageBufferBindingSize ||
        field_bytes > gpu->limits.maxBufferSize) {
        HEM_FAIL("fdtd: grid needs %llu MiB per field buffer, device limit is %llu MiB",
                 (unsigned long long)(field_bytes >> 20),
                 (unsigned long long)(gpu->limits.maxStorageBufferBindingSize >> 20));
        return -1;
    }

    const WGPUBufferUsage st = WGPUBufferUsage_Storage;
    GpuParams p;
    memset(&p, 0, sizeof p);
    p.nx = s->nx;
    p.ny = s->ny;
    p.nz = s->nz;
    p.n = (uint32_t)s->n;
    p.inv_dx = (float)(1.0 / s->dx);
    p.inv_dy = (float)(1.0 / s->dy);
    p.inv_dz = (float)(1.0 / s->dz);
    p.nsrc = s->nsrc;
    p.nprobe = s->nprobe;
    p.total_steps = s->steps;
    p.npx = s->np[0];
    p.npy = s->np[1];
    p.npz = s->np[2];
    p.sx = (uint32_t)s->slab[0];
    p.sy = (uint32_t)s->slab[1];
    p.sz = (uint32_t)s->slab[2];
    if (s->psi_count * sizeof(float) > gpu->limits.maxStorageBufferBindingSize ||
        s->psi_count >= 0xFFFFFFFFull) {
        HEM_FAIL("fdtd: CPML auxiliary fields exceed the device buffer limit");
        return -1;
    }

    g->params = make_buffer_from(gpu, "fdtd-params", &p, sizeof p, WGPUBufferUsage_Uniform);
    g->E = make_buffer(gpu, "fdtd-E", field_bytes, st | WGPUBufferUsage_CopySrc, NULL);
    g->H = make_buffer(gpu, "fdtd-H", field_bytes, st | WGPUBufferUsage_CopySrc, NULL);
    g->mat_e = make_buffer_from(gpu, "fdtd-mat-e", s->mat_e, s->n * sizeof(uint32_t), st);
    g->mat_h = make_buffer_from(gpu, "fdtd-mat-h", s->mat_h, s->n * sizeof(uint32_t), st);
    g->coef = make_buffer_from(gpu, "fdtd-coef", s->coef, (uint64_t)s->n_coef * 16u, st);
    g->src_idx = make_buffer_from(gpu, "fdtd-src-idx", s->src_idx, (uint64_t)s->nsrc * 4u, st);
    g->src_wave =
        make_buffer_from(gpu, "fdtd-src-wave", s->src_wave, (uint64_t)s->steps * s->nsrc * 4u, st);
    g->probe_idx =
        make_buffer_from(gpu, "fdtd-probe-idx", s->probe_idx, (uint64_t)s->nprobe * 4u, st);
    g->probe_out = make_buffer(gpu, "fdtd-probe-out", (uint64_t)s->steps * s->nprobe * 4u,
                               st | WGPUBufferUsage_CopySrc, NULL);
    g->prof = make_buffer_from(gpu, "fdtd-pml-prof", s->pml_prof,
                               2ull * (s->nx + s->ny + s->nz) * 16u, st);
    g->psi_e = make_buffer(gpu, "fdtd-psi-e", s->psi_count * 4u, st, NULL);
    g->psi_h = make_buffer(gpu, "fdtd-psi-h", s->psi_count * 4u, st, NULL);
    uint32_t zero[4] = {0, 0, 0, 0};
    g->counter = make_buffer_from(gpu, "fdtd-counter", zero, sizeof zero, st);
    if (!g->params || !g->E || !g->H || !g->mat_e || !g->mat_h || !g->coef || !g->src_idx ||
        !g->src_wave || !g->probe_idx || !g->probe_out || !g->counter || !g->prof ||
        !g->psi_e || !g->psi_h) {
        HEM_FAIL("fdtd: GPU buffer allocation failed");
        hem_fdtd_gpu_destroy(g);
        return -1;
    }

    WGPUShaderModule mod = hem_gpu_shader_module(gpu, "fdtd", hem_embed_fdtd_wgsl);
    if (!mod) {
        hem_fdtd_gpu_destroy(g);
        return -1;
    }
    static const char *const entry[HEM_K_COUNT] = {"update_h", "update_e", "apply_sources",
                                                   "record_probes", "advance_step"};
    for (int k = 0; k < HEM_K_COUNT; ++k) {
        WGPUComputePipelineDescriptor pd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        pd.label = hem_sv(entry[k]);
        pd.compute.module = mod;
        pd.compute.entryPoint = hem_sv(entry[k]);
        g->pipe[k] = wgpuDeviceCreateComputePipeline(gpu->device, &pd);
        if (!g->pipe[k]) {
            HEM_FAIL("fdtd: pipeline '%s' failed", entry[k]);
            wgpuShaderModuleRelease(mod);
            hem_fdtd_gpu_destroy(g);
            return -1;
        }
    }
    wgpuShaderModuleRelease(mod);

    const BindSpec bh[] = {{0, g->params}, {1, g->E},     {2, g->H},     {4, g->mat_h},
                           {5, g->coef},   {11, g->prof}, {13, g->psi_h}};
    const BindSpec be[] = {{0, g->params}, {1, g->E},     {2, g->H},     {3, g->mat_e},
                           {5, g->coef},   {11, g->prof}, {12, g->psi_e}};
    const BindSpec bs[] = {
        {0, g->params}, {1, g->E}, {6, g->src_idx}, {7, g->src_wave}, {10, g->counter}};
    const BindSpec bp[] = {{0, g->params},    {1, g->E},         {2, g->H},
                           {8, g->probe_idx}, {9, g->probe_out}, {10, g->counter}};
    const BindSpec ba[] = {{10, g->counter}};
    g->bind[HEM_K_UPDATE_H] = make_bind_group(g, g->pipe[HEM_K_UPDATE_H], bh, 7);
    g->bind[HEM_K_UPDATE_E] = make_bind_group(g, g->pipe[HEM_K_UPDATE_E], be, 7);
    g->bind[HEM_K_SOURCES] = make_bind_group(g, g->pipe[HEM_K_SOURCES], bs, 5);
    g->bind[HEM_K_PROBES] = make_bind_group(g, g->pipe[HEM_K_PROBES], bp, 6);
    g->bind[HEM_K_ADVANCE] = make_bind_group(g, g->pipe[HEM_K_ADVANCE], ba, 1);
    for (int k = 0; k < HEM_K_COUNT; ++k) {
        if (!g->bind[k]) {
            HEM_FAIL("fdtd: bind group %d failed", k);
            hem_fdtd_gpu_destroy(g);
            return -1;
        }
    }
    return 0;
}

static void dispatch(WGPUComputePassEncoder pass, HemFdtdGpu *g, int k, uint32_t x, uint32_t y,
                     uint32_t z) {
    wgpuComputePassEncoderSetPipeline(pass, g->pipe[k]);
    wgpuComputePassEncoderSetBindGroup(pass, 0, g->bind[k], 0, NULL);
    wgpuComputePassEncoderDispatchWorkgroups(pass, x, y, z);
}

int hem_fdtd_gpu_run(HemFdtdGpu *g, uint32_t nsteps) {
    const HemFdtdSetup *s = g->s;
    if (g->step + nsteps > s->steps) {
        nsteps = s->steps - g->step;
    }
    const uint32_t gx = (s->nx + 7u) / 8u, gy = (s->ny + 7u) / 8u, gz = (s->nz + 3u) / 4u;
    const uint32_t gs = (s->nsrc + 63u) / 64u, gp = (s->nprobe + 63u) / 64u;
    while (nsteps > 0) {
        uint32_t chunk = nsteps < g->batch ? nsteps : g->batch;
        WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->gpu->device, NULL);
        WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
        for (uint32_t i = 0; i < chunk; ++i) {
            dispatch(pass, g, HEM_K_UPDATE_H, gx, gy, gz);
            dispatch(pass, g, HEM_K_UPDATE_E, gx, gy, gz);
            if (gs) {
                dispatch(pass, g, HEM_K_SOURCES, gs, 1, 1);
            }
            if (gp) {
                dispatch(pass, g, HEM_K_PROBES, gp, 1, 1);
            }
            dispatch(pass, g, HEM_K_ADVANCE, 1, 1, 1);
        }
        wgpuComputePassEncoderEnd(pass);
        WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
        wgpuQueueSubmit(g->gpu->queue, 1, &cmd);
        wgpuCommandBufferRelease(cmd);
        wgpuComputePassEncoderRelease(pass);
        wgpuCommandEncoderRelease(enc);
        wgpuDevicePoll(g->gpu->device, 0u, NULL);
        g->step += chunk;
        nsteps -= chunk;
    }
    return 0;
}

static int read_buffer(HemFdtdGpu *g, WGPUBuffer src, uint64_t bytes, void *dst) {
    if (bytes == 0) {
        return 0;
    }
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("fdtd-readback");
    bd.size = (bytes + 3u) & ~(uint64_t)3u;
    bd.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    WGPUBuffer staging = wgpuDeviceCreateBuffer(g->gpu->device, &bd);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->gpu->device, NULL);
    wgpuCommandEncoderCopyBufferToBuffer(enc, src, 0, staging, 0, bd.size);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(g->gpu->queue, 1, &cmd);
    int rc = hem_gpu_map_read(g->gpu, staging, 0, (size_t)bytes, dst);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    wgpuBufferRelease(staging);
    return rc;
}

int hem_fdtd_gpu_read_probes(HemFdtdGpu *g, float *out) {
    return read_buffer(g, g->probe_out, (uint64_t)g->s->steps * g->s->nprobe * sizeof(float), out);
}

int hem_fdtd_gpu_read_fields(HemFdtdGpu *g, float *E, float *H) {
    const uint64_t bytes = 3ull * g->s->n * sizeof(float);
    if (E && read_buffer(g, g->E, bytes, E) != 0) {
        return -1;
    }
    if (H && read_buffer(g, g->H, bytes, H) != 0) {
        return -1;
    }
    return 0;
}

void hem_fdtd_gpu_destroy(HemFdtdGpu *g) {
    for (int k = 0; k < HEM_K_COUNT; ++k) {
        if (g->bind[k]) {
            wgpuBindGroupRelease(g->bind[k]);
        }
        if (g->pipe[k]) {
            wgpuComputePipelineRelease(g->pipe[k]);
        }
    }
    WGPUBuffer *bufs[] = {&g->params,    &g->E,         &g->H,       &g->mat_e,
                          &g->mat_h,     &g->coef,      &g->src_idx, &g->src_wave,
                          &g->probe_idx, &g->probe_out, &g->counter,   &g->prof,
                          &g->psi_e,     &g->psi_h};
    for (size_t i = 0; i < sizeof bufs / sizeof bufs[0]; ++i) {
        if (*bufs[i]) {
            wgpuBufferRelease(*bufs[i]);
        }
    }
    memset(g, 0, sizeof *g);
}
