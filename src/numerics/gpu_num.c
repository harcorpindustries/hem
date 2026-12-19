#include "numerics/gpu_num.h"

#include "embed/linalg_wgsl.h"
#include "hem/hem.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* struct Params in shaders/numerics/linalg.wgsl (gpu_num.h) */
typedef HemGpuNumParams Params;

enum {
    K_LAP,
    K_RESID,
    K_RBGS,
    K_JACOBI,
    K_RESTRICT,
    K_PROLONG,
    K_ZERO,
    K_COPY,
    K_SUM,
    K_SUMSQ,
    K_DOT,
    K_FINAL,
    K_AXPY,
    K_XPBY,
    K_SCOPY,
    K_SCAN_BLOCK,
    K_SCAN_ADD,
    K_SCAN_TOTAL,
    K_SCATTER,
    K_RNG,
    K_FLAG01,
    K_TRI,
    K_CONS,
    K_ST_APPLY,
    K_ST_PRECOND,
    K_VSUB,
    K_MG_APPLY,
    K_MG_JACOBI,
    K_MG_RESTRICT,
    K_MG_PROLONG,
    K_MG_DEMEAN,
    K_VMUL,
    K_COUNT
};

static const char *const k_entry[K_COUNT] = {
    "lap_apply",     "residual", "rbgs",     "jacobi",       "restrict_fw",   "prolong_add",
    "vzero",         "vcopy",    "vsum",     "vsumsq",       "vdot",          "finalize",
    "axpy",          "xpby",     "scopy",    "scan_block",   "scan_add",      "scan_total",
    "scatter_index", "rng_fill", "flag01",   "transfer_tri", "transfer_cons", "st7_apply",
    "st7_precond",   "vsub",     "mg_apply", "mg_jacobi",    "mg_restrict",   "mg_prolong",
    "mg_demean",     "vmul"};

#define GROUP        256u
#define SLOTS        2048u /* parameter slots per submit */
#define S_SCALARS    16u   /* S[0..16): scalars; partial sums after */
#define S_PARTIALS   (1u << 20)
#define BIND_CACHE   96
#define DEFAULT_UCAP (1u << 22)
#define MAX_MODULES  8 /* shader modules of added kernels */

typedef struct BindEntry {
    WGPUBuffer a, b, c;
    WGPUBindGroup bg;
} BindEntry;

struct HemGpuNum {
    HemGpu *gpu;
    WGPUShaderModule mod;
    WGPUBindGroupLayout bgl;
    WGPUPipelineLayout layout;
    WGPUComputePipeline pipe[K_COUNT + HEM_GPU_NUM_MAX_EXTRA];
    int nextra;
    WGPUShaderModule extra_mod[MAX_MODULES];
    int nextra_mod;
    WGPUBuffer params;
    uint32_t slot_size;
    unsigned char *host_params;
    uint32_t slots_used;
    WGPUBuffer S, U;
    uint32_t u_cap;
    WGPUBuffer dummy[3];
    WGPUBuffer staging;
    uint64_t staging_cap;
    BindEntry cache[BIND_CACHE];
    int ncache;
    WGPUCommandEncoder enc;
    WGPUComputePassEncoder pass;
    uint32_t max_groups;
    unsigned long err_mark;
    uint64_t last_submit; /* index of the latest submit (wgpuQueueSubmitForIndex) */
    int failed;
    char error[256];
};

static int fail(HemGpuNum *num, const char *fmt, ...) HEM_PRINTF_LIKE(2, 3);
static int fail(HemGpuNum *num, const char *fmt, ...) {
    if (!num->failed) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(num->error, sizeof num->error, fmt, ap);
        va_end(ap);
        num->failed = 1;
        HEM_FAIL("numerics: %s", num->error);
    }
    return -1;
}

static int check_device(HemGpuNum *num) {
    const char *e = hem_gpu_error_since(num->gpu, num->err_mark);
    if (e) {
        return fail(num, "GPU error: %s", e);
    }
    return num->failed ? -1 : 0;
}

const char *hem_gpu_num_error(const HemGpuNum *num) {
    return num && num->failed ? num->error : NULL;
}

HemGpu *hem_gpu_num_gpu(const HemGpuNum *num) {
    return num->gpu;
}

static WGPUBuffer make_buffer(HemGpu *gpu, const char *label, uint64_t bytes, WGPUBufferUsage use) {
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv(label);
    bd.size = (bytes + 3u) & ~(uint64_t)3u;
    bd.usage = use;
    return wgpuDeviceCreateBuffer(gpu->device, &bd);
}

WGPUBuffer hem_gpu_num_buffer(HemGpuNum *num, const char *label, uint64_t bytes) {
    /* on unified memory also mappable: downloads read it in place */
    return make_buffer(num->gpu, label, bytes < 4 ? 4 : bytes,
                       WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst |
                           hem_gpu_readable_usage(num->gpu));
}

static WGPUBindGroup bind(HemGpuNum *num, WGPUBuffer a, WGPUBuffer b, WGPUBuffer c) {
    a = a ? a : num->dummy[0];
    b = b ? b : num->dummy[1];
    c = c ? c : num->dummy[2];
    for (int i = 0; i < num->ncache; ++i) {
        if (num->cache[i].a == a && num->cache[i].b == b && num->cache[i].c == c) {
            return num->cache[i].bg;
        }
    }
    WGPUBindGroupEntry e[6];
    WGPUBuffer bufs[6] = {num->params, a, b, c, num->S, num->U};
    for (int i = 0; i < 6; ++i) {
        WGPUBindGroupEntry x = WGPU_BIND_GROUP_ENTRY_INIT;
        x.binding = (uint32_t)i;
        x.buffer = bufs[i];
        x.offset = 0;
        x.size = i == 0 ? sizeof(Params) : wgpuBufferGetSize(bufs[i]);
        e[i] = x;
    }
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = num->bgl;
    d.entryCount = 6;
    d.entries = e;
    WGPUBindGroup bg = wgpuDeviceCreateBindGroup(num->gpu->device, &d);
    if (!bg) {
        fail(num, "bind group creation failed");
        return NULL;
    }
    if (num->ncache == BIND_CACHE) { /* full: drop the oldest */
        wgpuBindGroupRelease(num->cache[0].bg);
        memmove(num->cache, num->cache + 1, (BIND_CACHE - 1) * sizeof(BindEntry));
        --num->ncache;
    }
    BindEntry be = {a, b, c, bg};
    num->cache[num->ncache++] = be;
    return bg;
}

void hem_gpu_num_forget(HemGpuNum *num, WGPUBuffer buf) {
    if (!num || !buf) {
        return;
    }
    hem_gpu_num_flush(num); /* recorded work may still use the bind group */
    int w = 0;
    for (int i = 0; i < num->ncache; ++i) {
        if (num->cache[i].a == buf || num->cache[i].b == buf || num->cache[i].c == buf) {
            wgpuBindGroupRelease(num->cache[i].bg);
        } else {
            num->cache[w++] = num->cache[i];
        }
    }
    num->ncache = w;
}

/* ------------------------------------------------------------------ recording */

static int begin(HemGpuNum *num) {
    if (num->failed) {
        return -1;
    }
    if (!num->enc) {
        WGPUCommandEncoderDescriptor ed = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
        num->enc = wgpuDeviceCreateCommandEncoder(num->gpu->device, &ed);
        if (!num->enc) {
            return fail(num, "command encoder creation failed");
        }
    }
    return 0;
}

static void end_pass(HemGpuNum *num) {
    if (num->pass) {
        wgpuComputePassEncoderEnd(num->pass);
        wgpuComputePassEncoderRelease(num->pass);
        num->pass = NULL;
    }
}

int hem_gpu_num_flush(HemGpuNum *num) {
    if (num->failed) {
        return -1;
    }
    if (!num->enc) {
        return 0;
    }
    end_pass(num);
    if (num->slots_used) {
        wgpuQueueWriteBuffer(num->gpu->queue, num->params, 0, num->host_params,
                             (size_t)num->slots_used * num->slot_size);
    }
    WGPUCommandBufferDescriptor cd = WGPU_COMMAND_BUFFER_DESCRIPTOR_INIT;
    WGPUCommandBuffer cb = wgpuCommandEncoderFinish(num->enc, &cd);
    wgpuCommandEncoderRelease(num->enc);
    num->enc = NULL;
    num->slots_used = 0;
    if (!cb) {
        return fail(num, "command buffer finish failed");
    }
    num->last_submit = wgpuQueueSubmitForIndex(num->gpu->queue, 1, &cb);
    wgpuCommandBufferRelease(cb);
    return check_device(num);
}

int hem_gpu_num_submit(HemGpuNum *num, uint64_t *index) {
    const int rc = hem_gpu_num_flush(num);
    *index = num->last_submit;
    return rc;
}

int hem_gpu_num_wait(HemGpuNum *num, uint64_t index) {
    if (num->failed) {
        return -1;
    }
    const WGPUSubmissionIndex at = index;
    wgpuDevicePoll(num->gpu->device, 1u, &at);
    return check_device(num);
}

/* Record one dispatch of kernel k over `items` threads (rounded up to whole groups). */
static int dispatch(HemGpuNum *num, int k, WGPUBuffer a, WGPUBuffer b, WGPUBuffer c,
                    const Params *p, uint64_t items) {
    if (num->slots_used == SLOTS && hem_gpu_num_flush(num) != 0) {
        return -1;
    }
    if (begin(num) != 0) {
        return -1;
    }
    WGPUBindGroup bg = bind(num, a, b, c);
    if (!bg) {
        return -1;
    }
    const uint32_t slot = num->slots_used++;
    memcpy(num->host_params + (size_t)slot * num->slot_size, p, sizeof *p);
    if (!num->pass) {
        WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
        num->pass = wgpuCommandEncoderBeginComputePass(num->enc, &pd);
    }
    const uint64_t groups = items == 0 ? 0 : (items + GROUP - 1) / GROUP;
    uint32_t gx = 1, gy = 1;
    if (k == K_FINAL || k == K_SCOPY || k == K_SCAN_TOTAL) {
        gx = gy = 1;
    } else {
        if (groups == 0) {
            --num->slots_used;
            return 0;
        }
        gx = groups > num->max_groups ? num->max_groups : (uint32_t)groups;
        const uint64_t y = (groups + gx - 1) / gx;
        if (y > num->max_groups) {
            return fail(num, "dispatch of %llu items is too large", (unsigned long long)items);
        }
        gy = (uint32_t)y;
    }
    const uint32_t off = slot * num->slot_size;
    wgpuComputePassEncoderSetPipeline(num->pass, num->pipe[k]);
    wgpuComputePassEncoderSetBindGroup(num->pass, 0, bg, 1, &off);
    wgpuComputePassEncoderDispatchWorkgroups(num->pass, gx, gy, 1);
    return 0;
}

static int copy_buf(HemGpuNum *num, WGPUBuffer src, uint64_t soff, WGPUBuffer dst, uint64_t doff,
                    uint64_t bytes) {
    if (bytes == 0) {
        return 0;
    }
    if (begin(num) != 0) {
        return -1;
    }
    end_pass(num);
    wgpuCommandEncoderCopyBufferToBuffer(num->enc, src, soff, dst, doff, bytes);
    return 0;
}

int hem_gpu_num_upload(HemGpuNum *num, WGPUBuffer buf, uint64_t offset, const void *src,
                       uint64_t bytes) {
    /* queue writes run before the next submit: send what was recorded first */
    if (hem_gpu_num_flush(num) != 0) {
        return -1;
    }
    if (bytes) {
        wgpuQueueWriteBuffer(num->gpu->queue, buf, offset, src, (size_t)bytes);
    }
    return check_device(num);
}

int hem_gpu_num_download(HemGpuNum *num, WGPUBuffer buf, uint64_t offset, void *dst,
                         uint64_t bytes) {
    if (bytes == 0) {
        return hem_gpu_num_flush(num);
    }
    if (hem_gpu_can_read_direct(num->gpu, buf, offset, bytes)) {
        /* unified memory: map the buffer itself once the recorded work is done */
        if (hem_gpu_num_flush(num) != 0) {
            return -1;
        }
        if (hem_gpu_map_read(num->gpu, buf, (size_t)offset, (size_t)bytes, dst) != 0) {
            return fail(num, "readback failed");
        }
        return check_device(num);
    }
    if (num->staging_cap < bytes) {
        if (hem_gpu_num_flush(num) != 0) {
            return -1;
        }
        if (num->staging) {
            wgpuBufferRelease(num->staging);
        }
        num->staging_cap = (bytes + 255u) & ~(uint64_t)255u;
        num->staging = make_buffer(num->gpu, "num-staging", num->staging_cap,
                                   WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst);
        if (!num->staging) {
            num->staging_cap = 0;
            return fail(num, "staging buffer allocation failed");
        }
    }
    if (copy_buf(num, buf, offset, num->staging, 0, bytes) != 0 || hem_gpu_num_flush(num) != 0) {
        return -1;
    }
    if (hem_gpu_map_read(num->gpu, num->staging, 0, (size_t)bytes, dst) != 0) {
        return fail(num, "readback failed");
    }
    return check_device(num);
}

/* ------------------------------------------------------------------ setup */

HemGpuNum *hem_gpu_num_create(HemGpu *gpu, uint32_t u32_capacity, char *err, size_t err_size) {
    HemGpuNum *num = (HemGpuNum *)calloc(1, sizeof *num);
    if (!num) {
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    num->gpu = gpu;
    num->err_mark = hem_gpu_error_mark(gpu);
    num->u_cap = u32_capacity ? u32_capacity : DEFAULT_UCAP;
    const uint32_t align = gpu->limits.minUniformBufferOffsetAlignment
                               ? gpu->limits.minUniformBufferOffsetAlignment
                               : 256u;
    num->slot_size = (uint32_t)((sizeof(Params) + align - 1) / align * align);
    num->max_groups = gpu->limits.maxComputeWorkgroupsPerDimension
                          ? gpu->limits.maxComputeWorkgroupsPerDimension
                          : 65535u;
    num->host_params = (unsigned char *)calloc(SLOTS, num->slot_size);
    num->mod = hem_gpu_shader_module(gpu, "numerics", hem_embed_linalg_wgsl);

    WGPUBindGroupLayoutEntry le[6];
    for (int i = 0; i < 6; ++i) {
        WGPUBindGroupLayoutEntry x = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        x.binding = (uint32_t)i;
        x.visibility = WGPUShaderStage_Compute;
        x.buffer.type = i == 0 ? WGPUBufferBindingType_Uniform : WGPUBufferBindingType_Storage;
        x.buffer.hasDynamicOffset = i == 0;
        x.buffer.minBindingSize = i == 0 ? sizeof(Params) : 4;
        le[i] = x;
    }
    WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    ld.label = hem_sv("numerics");
    ld.entryCount = 6;
    ld.entries = le;
    num->bgl = num->mod ? wgpuDeviceCreateBindGroupLayout(gpu->device, &ld) : NULL;
    if (num->bgl) {
        WGPUPipelineLayoutDescriptor pl = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
        pl.label = hem_sv("numerics");
        pl.bindGroupLayoutCount = 1;
        pl.bindGroupLayouts = &num->bgl;
        num->layout = wgpuDeviceCreatePipelineLayout(gpu->device, &pl);
    }
    int ok = num->host_params && num->mod && num->bgl && num->layout;
    for (int k = 0; ok && k < K_COUNT; ++k) {
        WGPUComputePipelineDescriptor pd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        pd.label = hem_sv(k_entry[k]);
        pd.layout = num->layout;
        pd.compute.module = num->mod;
        pd.compute.entryPoint = hem_sv(k_entry[k]);
        num->pipe[k] = wgpuDeviceCreateComputePipeline(gpu->device, &pd);
        ok = num->pipe[k] != NULL;
    }
    if (ok) {
        num->params = make_buffer(gpu, "num-params", (uint64_t)SLOTS * num->slot_size,
                                  WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
        num->S = hem_gpu_num_buffer(num, "num-scalars", (uint64_t)(S_SCALARS + S_PARTIALS) * 4u);
        num->U = hem_gpu_num_buffer(num, "num-scratch", (uint64_t)num->u_cap * 4u);
        for (int i = 0; i < 3; ++i) {
            num->dummy[i] = hem_gpu_num_buffer(num, "num-dummy", 16);
        }
        ok = num->params && num->S && num->U && num->dummy[0] && num->dummy[1] && num->dummy[2];
    }
    const char *e = hem_gpu_error_since(gpu, num->err_mark);
    if (!ok || e) {
        snprintf(err, err_size, "numerics setup failed: %s", e ? e : "resource creation");
        hem_gpu_num_destroy(num);
        return NULL;
    }
    return num;
}

void hem_gpu_num_destroy(HemGpuNum *num) {
    if (!num) {
        return;
    }
    end_pass(num);
    if (num->enc) {
        wgpuCommandEncoderRelease(num->enc);
    }
    for (int i = 0; i < num->ncache; ++i) {
        wgpuBindGroupRelease(num->cache[i].bg);
    }
    for (int k = 0; k < K_COUNT + num->nextra; ++k) {
        if (num->pipe[k]) {
            wgpuComputePipelineRelease(num->pipe[k]);
        }
    }
    for (int m = 0; m < num->nextra_mod; ++m) {
        wgpuShaderModuleRelease(num->extra_mod[m]);
    }
    WGPUBuffer bs[] = {num->params,   num->S,        num->U,      num->dummy[0],
                       num->dummy[1], num->dummy[2], num->staging};
    for (size_t i = 0; i < sizeof bs / sizeof bs[0]; ++i) {
        if (bs[i]) {
            wgpuBufferRelease(bs[i]);
        }
    }
    if (num->layout) {
        wgpuPipelineLayoutRelease(num->layout);
    }
    if (num->bgl) {
        wgpuBindGroupLayoutRelease(num->bgl);
    }
    if (num->mod) {
        wgpuShaderModuleRelease(num->mod);
    }
    free(num->host_params);
    free(num);
}

/* ------------------------------------------------------------------ reductions */

static Params params_n(uint32_t n) {
    Params p;
    memset(&p, 0, sizeof p);
    p.n = n;
    return p;
}

static uint32_t groups_of(uint64_t n) {
    return (uint32_t)((n + GROUP - 1) / GROUP);
}

int hem_gpu_num_read_scalars(HemGpuNum *num, uint32_t first, float *out, uint32_t count) {
    if ((uint64_t)first + count > S_SCALARS + (uint64_t)S_PARTIALS) {
        return fail(num, "scalars %u .. %u are outside the buffer", first, first + count);
    }
    return count
               ? hem_gpu_num_download(num, num->S, (uint64_t)first * 4u, out, (uint64_t)count * 4u)
               : 0;
}

/* Partial sums of kernel k into S[S_SCALARS..], read back and added in double. */
static int reduce(HemGpuNum *num, int k, WGPUBuffer a, WGPUBuffer b, uint32_t n, double *out) {
    *out = 0.0;
    if (n == 0) {
        return num->failed ? -1 : 0;
    }
    const uint32_t g = groups_of(n);
    if (g > S_PARTIALS) {
        return fail(num, "reduction of %u items is too large", n);
    }
    Params p = params_n(n);
    p.u1 = S_SCALARS;
    float *part = (float *)malloc((size_t)g * sizeof(float));
    if (!part) {
        return fail(num, "out of memory");
    }
    int rc = dispatch(num, k, a, b, NULL, &p, n);
    if (rc == 0) {
        rc = hem_gpu_num_download(num, num->S, (uint64_t)S_SCALARS * 4u, part, (uint64_t)g * 4u);
    }
    if (rc == 0) {
        double s = 0.0;
        for (uint32_t i = 0; i < g; ++i) {
            s += part[i];
        }
        *out = s;
    }
    free(part);
    return rc;
}

int hem_gpu_num_sum(HemGpuNum *num, WGPUBuffer a, uint32_t n, double *out) {
    return reduce(num, K_SUM, a, NULL, n, out);
}

int hem_gpu_num_sumsq(HemGpuNum *num, WGPUBuffer a, uint32_t n, double *out) {
    return reduce(num, K_SUMSQ, a, NULL, n, out);
}

int hem_gpu_num_dot(HemGpuNum *num, WGPUBuffer a, WGPUBuffer b, uint32_t n, double *out) {
    if (a == b) {
        return reduce(num, K_SUMSQ, a, NULL, n, out); /* one buffer cannot be bound twice */
    }
    return reduce(num, K_DOT, a, b, n, out);
}

/* GPU-resident dot / sum of squares into the scalar slot S[slot] (no readback). */
static int dot_to_slot(HemGpuNum *num, WGPUBuffer a, WGPUBuffer b, uint32_t n, uint32_t slot) {
    const uint32_t g = groups_of(n);
    if (g > S_PARTIALS) {
        return fail(num, "reduction of %u items is too large", n);
    }
    Params p = params_n(n);
    p.u1 = S_SCALARS;
    if (dispatch(num, b ? K_DOT : K_SUMSQ, a, b, NULL, &p, n) != 0) {
        return -1;
    }
    Params f = params_n(0);
    f.u0 = slot;
    f.u1 = S_SCALARS;
    f.u2 = g;
    return dispatch(num, K_FINAL, NULL, NULL, NULL, &f, 1);
}

/* ------------------------------------------------------------------ scans */

/* Exclusive scan of U[off .. off + n) in place, block sums from `sums` on. Returns the words
 * used after `sums`, or -1. */
static long scan_in_place(HemGpuNum *num, uint32_t off, uint32_t n, uint32_t sums) {
    if (n == 0) {
        return 0;
    }
    const uint32_t g = groups_of(n);
    if ((uint64_t)sums + g > num->u_cap) {
        return fail(num, "scan needs more scratch than the %u words reserved", num->u_cap);
    }
    Params p = params_n(n);
    p.u0 = off;
    p.u1 = sums;
    if (dispatch(num, K_SCAN_BLOCK, NULL, NULL, NULL, &p, n) != 0) {
        return -1;
    }
    if (g == 1) {
        return 1;
    }
    const long used = scan_in_place(num, sums, g, sums + g);
    if (used < 0) {
        return -1;
    }
    if (dispatch(num, K_SCAN_ADD, NULL, NULL, NULL, &p, n) != 0) {
        return -1;
    }
    return (long)g + used;
}

/* Layout in U: original [0, n), scanned [n, 2n), block sums from 2n, then `extra` words. With
 * `flags`, both copies become 0 / 1 first (compaction counts items, not their values). */
static int scan_setup(HemGpuNum *num, WGPUBuffer in, uint32_t n, int flags, uint32_t *after) {
    if ((uint64_t)2 * n + 8 > num->u_cap) {
        return fail(num, "scan of %u items needs more than the %u scratch words", n, num->u_cap);
    }
    if (copy_buf(num, in, 0, num->U, 0, (uint64_t)n * 4u) != 0 ||
        copy_buf(num, in, 0, num->U, (uint64_t)n * 4u, (uint64_t)n * 4u) != 0) {
        return -1;
    }
    if (flags) {
        Params f = params_n(2 * n);
        f.u0 = 0;
        if (dispatch(num, K_FLAG01, NULL, NULL, NULL, &f, 2 * (uint64_t)n) != 0) {
            return -1;
        }
    }
    const long used = scan_in_place(num, n, n, 2 * n);
    if (used < 0) {
        return -1;
    }
    *after = 2 * n + (uint32_t)used;
    return 0;
}

static int read_total(HemGpuNum *num, uint32_t n, uint32_t slot, uint32_t *total) {
    Params t = params_n(n);
    t.u0 = n;
    t.u2 = slot;
    t.u3 = 0;
    if (dispatch(num, K_SCAN_TOTAL, NULL, NULL, NULL, &t, 1) != 0) {
        return -1;
    }
    return hem_gpu_num_download(num, num->U, (uint64_t)slot * 4u, total, 4);
}

int hem_gpu_num_scan_u32(HemGpuNum *num, WGPUBuffer in, WGPUBuffer out, uint32_t n,
                         uint32_t *total) {
    if (num->failed) {
        return -1;
    }
    if (n == 0) {
        if (total) {
            *total = 0;
        }
        return 0;
    }
    uint32_t after = 0;
    if (scan_setup(num, in, n, 0, &after) != 0) {
        return -1;
    }
    if ((uint64_t)after + 1 > num->u_cap) {
        return fail(num, "scan scratch exhausted");
    }
    if (copy_buf(num, num->U, (uint64_t)n * 4u, out, 0, (uint64_t)n * 4u) != 0) {
        return -1;
    }
    if (total) {
        return read_total(num, n, after, total);
    }
    return hem_gpu_num_flush(num);
}

WGPUBuffer hem_gpu_num_scratch(HemGpuNum *num) {
    return num->U;
}

uint32_t hem_gpu_num_scratch_words(const HemGpuNum *num) {
    return num->u_cap;
}

int hem_gpu_num_scan_scratch(HemGpuNum *num, uint32_t at, uint32_t n, uint32_t tmp) {
    if (num->failed) {
        return -1;
    }
    if ((uint64_t)at + n > num->u_cap || (tmp < at + n && tmp + 1u > at)) {
        return fail(num, "scan of U[%u, %u) with scratch at %u does not fit", at, at + n, tmp);
    }
    return scan_in_place(num, at, n, tmp) < 0 ? -1 : 0;
}

int hem_gpu_num_compact(HemGpuNum *num, WGPUBuffer flags, WGPUBuffer out, uint32_t n,
                        uint32_t *count) {
    if (num->failed) {
        return -1;
    }
    *count = 0;
    if (n == 0) {
        return 0;
    }
    uint32_t after = 0;
    if (scan_setup(num, flags, n, 1, &after) != 0) {
        return -1;
    }
    const uint32_t list = after, slot = after + n;
    if ((uint64_t)slot + 1 > num->u_cap) {
        return fail(num, "compaction of %u items needs more scratch", n);
    }
    Params p = params_n(n);
    p.u0 = n;    /* scanned */
    p.u1 = list; /* output list */
    p.u3 = 0;    /* flags */
    if (dispatch(num, K_SCATTER, NULL, NULL, NULL, &p, n) != 0 ||
        read_total(num, n, slot, count) != 0) {
        return -1;
    }
    if (*count > n) {
        return fail(num, "compaction count %u out of range", *count);
    }
    if (copy_buf(num, num->U, (uint64_t)list * 4u, out, 0, (uint64_t)*count * 4u) != 0) {
        return -1;
    }
    return hem_gpu_num_flush(num);
}

int hem_gpu_num_rng_fill(HemGpuNum *num, WGPUBuffer out, uint32_t n, uint64_t seed, uint32_t c0,
                         uint32_t c1) {
    if (num->failed) {
        return -1;
    }
    if (n == 0) {
        return 0;
    }
    if (n > num->u_cap) {
        return fail(num, "random fill of %u words needs more scratch", n);
    }
    Params p = params_n(n);
    p.u0 = 0;
    p.u1 = c0;
    p.u2 = c1;
    p.u3 = (uint32_t)seed;
    p.color = (uint32_t)(seed >> 32);
    if (dispatch(num, K_RNG, NULL, NULL, NULL, &p, ((uint64_t)n + 3) / 4) != 0 ||
        copy_buf(num, num->U, 0, out, 0, (uint64_t)n * 4u) != 0) {
        return -1;
    }
    return hem_gpu_num_flush(num);
}

/* ------------------------------------------------------------------ a module's own kernels */

int hem_gpu_num_add_kernels(HemGpuNum *num, const char *label, const char *wgsl,
                            const char *const *entries, int count) {
    if (num->failed) {
        return -1;
    }
    if (count < 1 || num->nextra + count > HEM_GPU_NUM_MAX_EXTRA ||
        num->nextra_mod == MAX_MODULES) {
        return fail(num, "too many kernels added (at most %d in %d shaders)", HEM_GPU_NUM_MAX_EXTRA,
                    MAX_MODULES);
    }
    WGPUShaderModule mod = hem_gpu_shader_module(num->gpu, label, wgsl);
    if (!mod) {
        return fail(num, "shader '%s' did not compile", label);
    }
    num->extra_mod[num->nextra_mod++] = mod;
    const int first = K_COUNT + num->nextra;
    for (int i = 0; i < count; ++i) {
        WGPUComputePipelineDescriptor pd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        pd.label = hem_sv(entries[i]);
        pd.layout = num->layout;
        pd.compute.module = mod;
        pd.compute.entryPoint = hem_sv(entries[i]);
        WGPUComputePipeline pipe = wgpuDeviceCreateComputePipeline(num->gpu->device, &pd);
        if (!pipe) {
            return fail(num, "kernel '%s' of '%s' could not be built", entries[i], label);
        }
        num->pipe[K_COUNT + num->nextra++] = pipe;
    }
    if (check_device(num) != 0) {
        return -1;
    }
    return first;
}

int hem_gpu_num_run(HemGpuNum *num, int kernel, WGPUBuffer a, WGPUBuffer b, WGPUBuffer c,
                    const HemGpuNumParams *p, uint64_t items) {
    if (kernel < K_COUNT || kernel >= K_COUNT + num->nextra) {
        return fail(num, "no kernel %d", kernel);
    }
    return dispatch(num, kernel, a, b, c, p, items);
}

int hem_gpu_num_zero(HemGpuNum *num, WGPUBuffer buf, uint32_t n) {
    Params p = params_n(n);
    return dispatch(num, K_ZERO, buf, NULL, NULL, &p, n);
}

int hem_gpu_num_copy(HemGpuNum *num, WGPUBuffer src, WGPUBuffer dst, uint32_t n) {
    Params p = params_n(n);
    return dispatch(num, K_COPY, src, dst, NULL, &p, n);
}

/* ------------------------------------------------------------------ grid transfer */

int hem_gpu_num_transfer(HemGpuNum *num, WGPUBuffer src, const uint32_t scount[3], WGPUBuffer dst,
                         const uint32_t dcount[3], const double first[3], const double step[3],
                         int conservative, double fill) {
    if (num->failed) {
        return -1;
    }
    if (src == dst) {
        return fail(num, "transfer needs two buffers");
    }
    Params p;
    memset(&p, 0, sizeof p);
    p.nx = scount[0];
    p.ny = scount[1];
    p.nz = scount[2];
    p.cx = dcount[0];
    p.cy = dcount[1];
    p.cz = dcount[2];
    const uint64_t n = (uint64_t)dcount[0] * dcount[1] * dcount[2];
    if (n > 0xFFFFFFFFull || p.nx == 0 || p.ny == 0 || p.nz == 0) {
        return fail(num, "transfer size out of range");
    }
    p.n = (uint32_t)n;
    for (int a = 0; a < 3; ++a) {
        p.ga[a] = (float)first[a];
        p.gb[a] = (float)step[a];
    }
    p.ga[3] = (float)fill;
    return dispatch(num, conservative ? K_CONS : K_TRI, src, dst, NULL, &p, n);
}

/* ------------------------------------------------------------------ Poisson */

typedef struct GLevel {
    HemGrid3 g;
    uint32_t n;
    WGPUBuffer u, f, r;
} GLevel;

struct HemGpuPoisson {
    HemGpuNum *num;
    int levels;
    GLevel L[HEM_MG_MAX_LEVELS];
    WGPUBuffer p, q; /* conjugate gradients */
    double fnorm;
};

enum { SL_RZ = 0, SL_PQ = 1, SL_RZN = 2, SL_MEAN = 3 };

static Params params_grid(const HemGrid3 *g) {
    Params p;
    memset(&p, 0, sizeof p);
    p.nx = g->nx;
    p.ny = g->ny;
    p.nz = g->nz;
    p.n = (uint32_t)hem_grid3_count(g);
    p.ihx2 = (float)(1.0 / (g->hx * g->hx));
    p.ihy2 = (float)(1.0 / (g->hy * g->hy));
    p.ihz2 = (float)(1.0 / (g->hz * g->hz));
    return p;
}

HemGpuPoisson *hem_gpu_poisson_create(HemGpuNum *num, const HemGrid3 *g, char *err,
                                      size_t err_size) {
    if (!g || g->nx == 0 || g->ny == 0 || g->nz == 0 || !(g->hx > 0.0) || !(g->hy > 0.0) ||
        !(g->hz > 0.0)) {
        snprintf(err, err_size, "poisson: bad grid");
        return NULL;
    }
    if (hem_grid3_count(g) > (size_t)S_PARTIALS * GROUP) {
        snprintf(err, err_size, "poisson: grid of %zu nodes is too large", hem_grid3_count(g));
        return NULL;
    }
    HemGpuPoisson *p = (HemGpuPoisson *)calloc(1, sizeof *p);
    if (!p) {
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    p->num = num;
    p->levels = hem_mg_levels(g);
    int ok = 1;
    for (int l = 0; l < p->levels && ok; ++l) {
        GLevel *L = &p->L[l];
        L->g = l == 0 ? *g : hem_grid3_coarse(&p->L[l - 1].g);
        L->n = (uint32_t)hem_grid3_count(&L->g);
        const uint64_t bytes = (uint64_t)L->n * 4u;
        L->u = hem_gpu_num_buffer(num, "poisson-u", bytes);
        L->f = hem_gpu_num_buffer(num, "poisson-f", bytes);
        L->r = hem_gpu_num_buffer(num, "poisson-r", bytes);
        ok = L->u && L->f && L->r;
    }
    if (ok) {
        p->p = hem_gpu_num_buffer(num, "poisson-p", (uint64_t)p->L[0].n * 4u);
        p->q = hem_gpu_num_buffer(num, "poisson-q", (uint64_t)p->L[0].n * 4u);
        ok = p->p && p->q;
    }
    if (!ok) {
        snprintf(err, err_size, "poisson: buffer allocation failed");
        hem_gpu_poisson_destroy(p);
        return NULL;
    }
    return p;
}

void hem_gpu_poisson_destroy(HemGpuPoisson *p) {
    if (!p) {
        return;
    }
    WGPUBuffer extra[2] = {p->p, p->q};
    for (int i = 0; i < 2; ++i) {
        if (extra[i]) {
            hem_gpu_num_forget(p->num, extra[i]);
            wgpuBufferRelease(extra[i]);
        }
    }
    for (int l = 0; l < p->levels; ++l) {
        WGPUBuffer bs[3] = {p->L[l].u, p->L[l].f, p->L[l].r};
        for (int i = 0; i < 3; ++i) {
            if (bs[i]) {
                hem_gpu_num_forget(p->num, bs[i]);
                wgpuBufferRelease(bs[i]);
            }
        }
    }
    free(p);
}

WGPUBuffer hem_gpu_poisson_u(const HemGpuPoisson *p) {
    return p->L[0].u;
}

WGPUBuffer hem_gpu_poisson_f(const HemGpuPoisson *p) {
    return p->L[0].f;
}

int hem_gpu_poisson_set(HemGpuPoisson *p, const float *f, const float *u0) {
    HemGpuNum *num = p->num;
    const uint32_t n = p->L[0].n;
    double s = 0.0;
    for (uint32_t i = 0; i < n; ++i) {
        s += (double)f[i] * f[i];
    }
    p->fnorm = sqrt(s);
    if (hem_gpu_num_upload(num, p->L[0].f, 0, f, (uint64_t)n * 4u) != 0) {
        return -1;
    }
    if (u0) {
        return hem_gpu_num_upload(num, p->L[0].u, 0, u0, (uint64_t)n * 4u);
    }
    Params z = params_grid(&p->L[0].g);
    return dispatch(num, K_ZERO, p->L[0].u, NULL, NULL, &z, n);
}

int hem_gpu_poisson_get(HemGpuPoisson *p, float *u) {
    return hem_gpu_num_download(p->num, p->L[0].u, 0, u, (uint64_t)p->L[0].n * 4u);
}

int hem_gpu_poisson_apply(HemGpuPoisson *p, const float *u, float *out) {
    HemGpuNum *num = p->num;
    const uint64_t bytes = (uint64_t)p->L[0].n * 4u;
    Params a = params_grid(&p->L[0].g);
    if (hem_gpu_num_upload(num, p->p, 0, u, bytes) != 0 ||
        dispatch(num, K_LAP, p->p, p->q, NULL, &a, a.n) != 0) {
        return -1;
    }
    return hem_gpu_num_download(num, p->q, 0, out, bytes);
}

static int smooth(HemGpuPoisson *p, int l, int sweeps) {
    Params a = params_grid(&p->L[l].g);
    for (int s = 0; s < sweeps; ++s) {
        for (uint32_t c = 0; c < 2; ++c) {
            a.color = c;
            if (dispatch(p->num, K_RBGS, p->L[l].u, p->L[l].f, NULL, &a, a.n) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

static int residual(HemGpuPoisson *p, int l) {
    Params a = params_grid(&p->L[l].g);
    return dispatch(p->num, K_RESID, p->L[l].u, p->L[l].f, p->L[l].r, &a, a.n);
}

static int vcycle(HemGpuPoisson *p) {
    const int top = p->levels - 1;
    for (int l = 0; l < top; ++l) {
        if (smooth(p, l, 2) != 0 || residual(p, l) != 0) {
            return -1;
        }
        Params r = params_grid(&p->L[l].g);
        r.cx = p->L[l + 1].g.nx;
        r.cy = p->L[l + 1].g.ny;
        r.cz = p->L[l + 1].g.nz;
        r.n = p->L[l + 1].n;
        Params z = params_grid(&p->L[l + 1].g);
        if (dispatch(p->num, K_RESTRICT, p->L[l].r, p->L[l + 1].f, NULL, &r, r.n) != 0 ||
            dispatch(p->num, K_ZERO, p->L[l + 1].u, NULL, NULL, &z, z.n) != 0) {
            return -1;
        }
    }
    if (smooth(p, top, top > 0 ? hem_mg_coarse_sweeps(&p->L[top].g) : 2) != 0) {
        return -1;
    }
    for (int l = top - 1; l >= 0; --l) {
        Params pr = params_grid(&p->L[l].g);
        pr.cx = p->L[l + 1].g.nx;
        pr.cy = p->L[l + 1].g.ny;
        pr.cz = p->L[l + 1].g.nz;
        if (dispatch(p->num, K_PROLONG, p->L[l + 1].u, p->L[l].u, NULL, &pr, pr.n) != 0 ||
            smooth(p, l, 2) != 0) {
            return -1;
        }
    }
    return 0;
}

static int rel_residual(HemGpuPoisson *p, double *rel) {
    double s = 0.0;
    if (residual(p, 0) != 0 || hem_gpu_num_sumsq(p->num, p->L[0].r, p->L[0].n, &s) != 0) {
        return -1;
    }
    *rel = sqrt(s) / p->fnorm;
    return 0;
}

static int solve_cg(HemGpuPoisson *p, double rel_tol, int max_iter, HemSolveStats *st) {
    HemGpuNum *num = p->num;
    GLevel *L = &p->L[0];
    Params a = params_grid(&L->g);
    const uint32_t n = L->n;
    /* r = f - A x; p = r; rz = r.r */
    if (residual(p, 0) != 0 || dispatch(num, K_COPY, L->r, p->p, NULL, &a, n) != 0 ||
        dot_to_slot(num, L->r, NULL, n, SL_RZ) != 0) {
        return -1;
    }
    const int check = 10;
    for (int it = 0; it < max_iter; ++it) {
        Params ax = a, xp = a, cp = params_n(0);
        ax.u0 = SL_RZ;
        ax.u1 = SL_PQ;
        xp.u0 = SL_RZN;
        xp.u1 = SL_RZ;
        cp.u0 = SL_RZ;
        cp.u1 = SL_RZN;
        if (dispatch(num, K_LAP, p->p, p->q, NULL, &a, n) != 0 ||
            dot_to_slot(num, p->p, p->q, n, SL_PQ) != 0) {
            return -1;
        }
        ax.omega = 1.0f;
        if (dispatch(num, K_AXPY, L->u, p->p, NULL, &ax, n) != 0) {
            return -1;
        }
        ax.omega = -1.0f;
        if (dispatch(num, K_AXPY, L->r, p->q, NULL, &ax, n) != 0 ||
            dot_to_slot(num, L->r, NULL, n, SL_RZN) != 0 ||
            dispatch(num, K_XPBY, p->p, L->r, NULL, &xp, n) != 0 ||
            dispatch(num, K_SCOPY, NULL, NULL, NULL, &cp, 1) != 0) {
            return -1;
        }
        st->iterations = it + 1;
        if ((it + 1) % check == 0 || it + 1 == max_iter) {
            float rz = 0.0f;
            if (hem_gpu_num_download(num, num->S, SL_RZ * 4u, &rz, 4) != 0) {
                return -1;
            }
            /* the recurrence residual drifts from the true one in f32: confirm with it */
            if (sqrt((double)rz) / p->fnorm <= rel_tol) {
                double rel = 0.0;
                if (rel_residual(p, &rel) != 0) {
                    return -1;
                }
                st->rel_residual = rel;
                if (rel <= rel_tol) {
                    return 0;
                }
            }
        }
    }
    return rel_residual(p, &st->rel_residual) == 0 ? (st->rel_residual <= rel_tol ? 0 : 1) : -1;
}

static int solve_jacobi(HemGpuPoisson *p, double rel_tol, int max_iter, HemSolveStats *st) {
    GLevel *L = &p->L[0];
    Params a = params_grid(&L->g);
    a.omega = 6.0f / 7.0f;
    for (int it = 0; it < max_iter; ++it) {
        if (dispatch(p->num, K_JACOBI, L->u, L->f, L->r, &a, a.n) != 0 ||
            dispatch(p->num, K_COPY, L->r, L->u, NULL, &a, a.n) != 0) {
            return -1;
        }
        st->iterations = it + 1;
        if ((it + 1) % 50 == 0 || it + 1 == max_iter) {
            if (rel_residual(p, &st->rel_residual) != 0) {
                return -1;
            }
            if (st->rel_residual <= rel_tol) {
                return 0;
            }
        }
    }
    return 1;
}

static int solve_mg(HemGpuPoisson *p, double rel_tol, int max_iter, HemSolveStats *st) {
    for (int it = 0; it < max_iter; ++it) {
        if (vcycle(p) != 0 || rel_residual(p, &st->rel_residual) != 0) {
            return -1;
        }
        st->iterations = it + 1;
        if (st->rel_residual <= rel_tol) {
            return 0;
        }
    }
    return 1;
}

int hem_gpu_poisson_solve(HemGpuPoisson *p, HemSolveMethod method, double rel_tol, int max_iter,
                          HemSolveStats *stats) {
    HemSolveStats st = {0, 0.0, 0};
    int rc;
    if (p->num->failed || max_iter < 0) {
        rc = -1;
    } else if (p->fnorm == 0.0) {
        Params z = params_grid(&p->L[0].g);
        rc = dispatch(p->num, K_ZERO, p->L[0].u, NULL, NULL, &z, z.n) != 0 ? -1 : 0;
    } else if (method == HEM_SOLVE_MG) {
        rc = solve_mg(p, rel_tol, max_iter, &st);
    } else if (method == HEM_SOLVE_CG) {
        rc = solve_cg(p, rel_tol, max_iter, &st);
    } else {
        rc = solve_jacobi(p, rel_tol, max_iter, &st);
    }
    if (rc >= 0 && hem_gpu_num_flush(p->num) != 0) {
        rc = -1;
    }
    st.converged = rc == 0;
    if (stats) {
        *stats = st;
    }
    return rc;
}

/* ------------------------------------------------------------------ variable-coefficient stencil
 */

struct HemGpuStencil {
    HemGpuNum *num;
    uint32_t dims[3];
    uint32_t n;
    unsigned periodic;
    WGPUBuffer coef; /* the caller's */
    WGPUBuffer x, b, r, z, p, q;
    /* multigrid levels (hem_gpu_stencil_multigrid) */
    int mg_nlev, mg_singular;
    WGPUBuffer mg_coef;
    WGPUBuffer mg_x[HEM_MG_MAX_LEVELS], mg_bt[HEM_MG_MAX_LEVELS];
    uint32_t mg_off[HEM_MG_MAX_LEVELS], mg_count[HEM_MG_MAX_LEVELS];
    uint32_t mg_dims[HEM_MG_MAX_LEVELS][3], mg_active[HEM_MG_MAX_LEVELS];
};

static void mg_release(HemGpuStencil *st);

static Params st_params(const HemGpuStencil *st, double offdiag) {
    Params p;
    memset(&p, 0, sizeof p);
    p.nx = st->dims[0];
    p.ny = st->dims[1];
    p.nz = st->dims[2];
    p.n = st->n;
    p.u2 = st->periodic;
    p.u3 = 0;
    p.omega = (float)offdiag;
    return p;
}

HemGpuStencil *hem_gpu_stencil_create(HemGpuNum *num, const uint32_t n[3], unsigned periodic,
                                      WGPUBuffer coef, char *err, size_t err_size) {
    const uint64_t total = (uint64_t)n[0] * n[1] * n[2];
    if (n[0] == 0 || n[1] == 0 || n[2] == 0 || !coef) {
        snprintf(err, err_size, "stencil: bad grid or no coefficients");
        return NULL;
    }
    if (total > (uint64_t)S_PARTIALS * GROUP) {
        snprintf(err, err_size, "stencil: grid of %llu cells is too large",
                 (unsigned long long)total);
        return NULL;
    }
    HemGpuStencil *st = (HemGpuStencil *)calloc(1, sizeof *st);
    if (!st) {
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    st->num = num;
    memcpy(st->dims, n, sizeof st->dims);
    st->n = (uint32_t)total;
    st->periodic = periodic & 7u;
    st->coef = coef;
    const uint64_t bytes = (uint64_t)st->n * 4u;
    st->x = hem_gpu_num_buffer(num, "stencil-x", bytes);
    st->b = hem_gpu_num_buffer(num, "stencil-b", bytes);
    st->r = hem_gpu_num_buffer(num, "stencil-r", bytes);
    st->z = hem_gpu_num_buffer(num, "stencil-z", bytes);
    st->p = hem_gpu_num_buffer(num, "stencil-p", bytes);
    st->q = hem_gpu_num_buffer(num, "stencil-q", bytes);
    if (!st->x || !st->b || !st->r || !st->z || !st->p || !st->q) {
        snprintf(err, err_size, "stencil: buffer allocation failed");
        hem_gpu_stencil_destroy(st);
        return NULL;
    }
    return st;
}

void hem_gpu_stencil_destroy(HemGpuStencil *st) {
    if (!st) {
        return;
    }
    mg_release(st);
    WGPUBuffer bs[6] = {st->x, st->b, st->r, st->z, st->p, st->q};
    for (int i = 0; i < 6; ++i) {
        if (bs[i]) {
            hem_gpu_num_forget(st->num, bs[i]);
            wgpuBufferRelease(bs[i]);
        }
    }
    free(st);
}

WGPUBuffer hem_gpu_stencil_x(const HemGpuStencil *st) {
    return st->x;
}

WGPUBuffer hem_gpu_stencil_b(const HemGpuStencil *st) {
    return st->b;
}

int hem_gpu_stencil_apply(HemGpuStencil *st, double offdiag, WGPUBuffer x, WGPUBuffer out) {
    Params a = st_params(st, offdiag);
    return dispatch(st->num, K_ST_APPLY, x, out, st->coef, &a, st->n);
}

/* dst = b - A x: the true residual */
static int st_residual(HemGpuStencil *st, double offdiag, WGPUBuffer dst) {
    Params v = params_n(st->n);
    if (hem_gpu_stencil_apply(st, offdiag, st->x, st->q) != 0) {
        return -1;
    }
    return dispatch(st->num, K_VSUB, dst, st->b, st->q, &v, st->n);
}

/* z = M^-1 r, p = z, S[RZ] = r . z */
static int st_restart(HemGpuStencil *st, double offdiag) {
    Params a = st_params(st, offdiag);
    if (dispatch(st->num, K_ST_PRECOND, st->r, st->z, st->coef, &a, st->n) != 0 ||
        hem_gpu_num_copy(st->num, st->z, st->p, st->n) != 0) {
        return -1;
    }
    return dot_to_slot(st->num, st->r, st->z, st->n, SL_RZ);
}

/* One conjugate-gradient iteration, recorded. */
static int st_iteration(HemGpuStencil *st, double offdiag) {
    HemGpuNum *num = st->num;
    const uint32_t n = st->n;
    Params a = st_params(st, offdiag), v = params_n(n), cp = params_n(0);
    Params ax = v, xp = v;
    ax.u0 = SL_RZ;
    ax.u1 = SL_PQ;
    xp.u0 = SL_RZN;
    xp.u1 = SL_RZ;
    cp.u0 = SL_RZ;
    cp.u1 = SL_RZN;
    if (dispatch(num, K_ST_APPLY, st->p, st->q, st->coef, &a, n) != 0 ||
        dot_to_slot(num, st->p, st->q, n, SL_PQ) != 0) {
        return -1;
    }
    ax.omega = 1.0f;
    if (dispatch(num, K_AXPY, st->x, st->p, NULL, &ax, n) != 0) {
        return -1;
    }
    ax.omega = -1.0f;
    if (dispatch(num, K_AXPY, st->r, st->q, NULL, &ax, n) != 0 ||
        dispatch(num, K_ST_PRECOND, st->r, st->z, st->coef, &a, n) != 0 ||
        dot_to_slot(num, st->r, st->z, n, SL_RZN) != 0 ||
        dispatch(num, K_XPBY, st->p, st->z, NULL, &xp, n) != 0 ||
        dispatch(num, K_SCOPY, NULL, NULL, NULL, &cp, 1) != 0) {
        return -1;
    }
    return 0;
}

int hem_gpu_stencil_solve(HemGpuStencil *st, double offdiag, int zero_x, double rel_tol,
                          int max_iter, HemSolveStats *stats) {
    HemGpuNum *num = st->num;
    HemSolveStats sv = {0, 0.0, 0};
    const uint32_t n = st->n;
    int rc = num->failed || max_iter < 0 ? -1 : 1;
    double bb = 0.0;
    if (rc == 1 && zero_x && hem_gpu_num_zero(num, st->x, n) != 0) {
        rc = -1;
    }
    if (rc == 1 && hem_gpu_num_sumsq(num, st->b, n, &bb) != 0) {
        rc = -1;
    }
    const double bnorm = sqrt(bb);
    if (rc == 1 && bnorm == 0.0) {
        /* A is positive definite: b = 0 has x = 0 */
        rc = hem_gpu_num_zero(num, st->x, n) != 0 ? -1 : 0;
    }
    if (rc == 1 && (st_residual(st, offdiag, st->r) != 0 || st_restart(st, offdiag) != 0)) {
        rc = -1;
    }
    const int check = 10;
    for (int it = 0; rc == 1 && it < max_iter; ++it) {
        if (st_iteration(st, offdiag) != 0) {
            rc = -1;
            break;
        }
        sv.iterations = it + 1;
        if ((it + 1) % check != 0 && it + 1 != max_iter) {
            continue;
        }
        double rr = 0.0;
        if (hem_gpu_num_sumsq(num, st->r, n, &rr) != 0) {
            rc = -1;
            break;
        }
        if (sqrt(rr) > rel_tol * bnorm) {
            continue;
        }
        /* the recurrence drifts from the true residual in f32: confirm with the true one, and
         * restart from it when they disagree */
        double tt = 0.0;
        if (st_residual(st, offdiag, st->r) != 0 || hem_gpu_num_sumsq(num, st->r, n, &tt) != 0) {
            rc = -1;
            break;
        }
        sv.rel_residual = sqrt(tt) / bnorm;
        if (sv.rel_residual <= rel_tol) {
            rc = 0;
            break;
        }
        if (st_restart(st, offdiag) != 0) {
            rc = -1;
            break;
        }
    }
    if (rc == 1) {
        double tt = 0.0;
        if (st_residual(st, offdiag, st->r) != 0 || hem_gpu_num_sumsq(num, st->r, n, &tt) != 0) {
            rc = -1;
        } else {
            sv.rel_residual = sqrt(tt) / bnorm;
            rc = sv.rel_residual <= rel_tol ? 0 : 1;
        }
    }
    if (rc >= 0 && hem_gpu_num_flush(num) != 0) {
        rc = -1;
    }
    sv.converged = rc == 0;
    if (stats) {
        *stats = sv;
    }
    return rc;
}

/* ------------------------------------------------------------------ multigrid preconditioning
 * The levels of a HemStencilMg (numerics/stencil.h) on the GPU: their coefficients in one buffer,
 * x and bt (b, then the scratch t) per level; one V-cycle with damped Jacobi, the same as the CPU
 * reference's, preconditions the conjugate gradients. Everything stays on the GPU: a singular
 * operator's means are summed into scalar slots and removed by a kernel. */

#define MG_PRE         2
#define MG_POST        2
#define MG_OMEGA       0.8f
#define MG_COARSE_IT   60
#define MG_OVERCORRECT 1.6f /* as stencil_mg.c */

static void mg_release(HemGpuStencil *st) {
    for (int l = 0; l < st->mg_nlev; ++l) {
        WGPUBuffer bs[2] = {st->mg_x[l], st->mg_bt[l]};
        for (int i = 0; i < 2; ++i) {
            if (bs[i]) {
                hem_gpu_num_forget(st->num, bs[i]);
                wgpuBufferRelease(bs[i]);
            }
        }
        st->mg_x[l] = st->mg_bt[l] = NULL;
    }
    if (st->mg_coef) {
        hem_gpu_num_forget(st->num, st->mg_coef);
        wgpuBufferRelease(st->mg_coef);
        st->mg_coef = NULL;
    }
    st->mg_nlev = 0;
}

int hem_gpu_stencil_multigrid(HemGpuStencil *st, const HemStencilMg *mg, char *err,
                              size_t err_size) {
    mg_release(st);
    const int nlev = hem_stencil7_mg_levels(mg);
    uint64_t words = 0;
    uint32_t n0[3];
    size_t act = 0;
    hem_stencil7_mg_coef(mg, 0, n0, &act);
    if (n0[0] != st->dims[0] || n0[1] != st->dims[1] || n0[2] != st->dims[2]) {
        snprintf(err, err_size, "multigrid: its grid is not the stencil's");
        return -1;
    }
    for (int l = 0; l < nlev; ++l) {
        uint32_t n[3];
        hem_stencil7_mg_coef(mg, l, n, &act);
        st->mg_off[l] = (uint32_t)words;
        st->mg_count[l] = n[0] * n[1] * n[2];
        memcpy(st->mg_dims[l], n, sizeof n);
        st->mg_active[l] = (uint32_t)act;
        words += 4u * (uint64_t)st->mg_count[l];
    }
    float *host = (float *)malloc((size_t)words * sizeof(float));
    st->mg_coef = hem_gpu_num_buffer(st->num, "mg-coef", words * 4u);
    int rc = host && st->mg_coef ? 0 : -1;
    for (int l = 0; rc == 0 && l < nlev; ++l) {
        uint32_t n[3];
        const double *c = hem_stencil7_mg_coef(mg, l, n, NULL);
        for (uint64_t i = 0; i < 4u * (uint64_t)st->mg_count[l]; ++i) {
            host[st->mg_off[l] + i] = (float)c[i];
        }
        st->mg_x[l] = hem_gpu_num_buffer(st->num, "mg-x", (uint64_t)st->mg_count[l] * 4u);
        st->mg_bt[l] = hem_gpu_num_buffer(st->num, "mg-bt", (uint64_t)st->mg_count[l] * 8u);
        st->mg_nlev = l + 1;
        rc = st->mg_x[l] && st->mg_bt[l] ? 0 : -1;
    }
    if (rc == 0) {
        rc = hem_gpu_num_upload(st->num, st->mg_coef, 0, host, words * 4u);
    }
    free(host);
    if (rc != 0) {
        mg_release(st);
        snprintf(err, err_size, "multigrid: GPU buffers failed");
        return -1;
    }
    st->mg_singular = hem_stencil7_mg_singular(mg);
    return 0;
}

static Params mg_params(const HemGpuStencil *st, int l) {
    Params p;
    memset(&p, 0, sizeof p);
    p.nx = st->mg_dims[l][0];
    p.ny = st->mg_dims[l][1];
    p.nz = st->mg_dims[l][2];
    p.n = st->mg_count[l];
    p.u2 = st->periodic;
    p.u3 = st->mg_off[l];
    p.omega = 1.0f;
    return p;
}

/* v -= its mean over the level's active cells (singular operators only); recorded */
static int mg_demean(HemGpuStencil *st, int l, WGPUBuffer v) {
    if (!st->mg_singular || st->mg_active[l] == 0) {
        return 0;
    }
    HemGpuNum *num = st->num;
    const uint32_t n = st->mg_count[l];
    const uint32_t g = groups_of(n);
    Params p = params_n(n);
    p.u1 = S_SCALARS;
    Params f = params_n(0);
    f.u0 = SL_MEAN;
    f.u1 = S_SCALARS;
    f.u2 = g;
    Params d = mg_params(st, l);
    d.u0 = SL_MEAN;
    d.omega = (float)(1.0 / (double)st->mg_active[l]);
    if (dispatch(num, K_SUM, v, NULL, NULL, &p, n) != 0 ||
        dispatch(num, K_FINAL, NULL, NULL, NULL, &f, 1) != 0) {
        return -1;
    }
    return dispatch(num, K_MG_DEMEAN, v, NULL, st->mg_coef, &d, n);
}

static int mg_smooth(HemGpuStencil *st, int l, int sweeps) {
    Params p = mg_params(st, l);
    for (int s = 0; s < sweeps; ++s) {
        if (dispatch(st->num, K_MG_APPLY, st->mg_x[l], st->mg_bt[l], st->mg_coef, &p,
                     st->mg_count[l]) != 0) {
            return -1;
        }
        Params j = p;
        j.omega = MG_OMEGA;
        if (dispatch(st->num, K_MG_JACOBI, st->mg_x[l], st->mg_bt[l], st->mg_coef, &j,
                     st->mg_count[l]) != 0) {
            return -1;
        }
    }
    return 0;
}

static int mg_vcycle(HemGpuStencil *st, int l) {
    if (l == st->mg_nlev - 1) {
        return mg_smooth(st, l, MG_COARSE_IT);
    }
    HemGpuNum *num = st->num;
    if (mg_smooth(st, l, MG_PRE) != 0) {
        return -1;
    }
    Params a = mg_params(st, l);
    if (dispatch(num, K_MG_APPLY, st->mg_x[l], st->mg_bt[l], st->mg_coef, &a, st->mg_count[l]) !=
        0) {
        return -1;
    }
    Params r = mg_params(st, l);
    r.cx = st->mg_dims[l + 1][0];
    r.cy = st->mg_dims[l + 1][1];
    r.cz = st->mg_dims[l + 1][2];
    r.u0 = st->mg_count[l];
    r.n = st->mg_count[l + 1];
    if (dispatch(num, K_MG_RESTRICT, st->mg_bt[l], st->mg_bt[l + 1], st->mg_coef, &r,
                 st->mg_count[l + 1]) != 0 ||
        hem_gpu_num_zero(num, st->mg_x[l + 1], st->mg_count[l + 1]) != 0 ||
        mg_demean(st, l + 1, st->mg_bt[l + 1]) != 0 || mg_vcycle(st, l + 1) != 0) {
        return -1;
    }
    Params pr = mg_params(st, l);
    pr.cx = r.cx;
    pr.cy = r.cy;
    pr.cz = r.cz;
    pr.omega = MG_OVERCORRECT;
    if (dispatch(num, K_MG_PROLONG, st->mg_x[l], st->mg_x[l + 1], st->mg_coef, &pr,
                 st->mg_count[l]) != 0) {
        return -1;
    }
    return mg_smooth(st, l, MG_POST);
}

/* z = M r: one V-cycle from zero; recorded */
static int mg_precondition(HemGpuStencil *st) {
    HemGpuNum *num = st->num;
    if (hem_gpu_num_copy(num, st->r, st->mg_bt[0], st->n) != 0 ||
        hem_gpu_num_zero(num, st->mg_x[0], st->n) != 0 || mg_vcycle(st, 0) != 0 ||
        hem_gpu_num_copy(num, st->mg_x[0], st->z, st->n) != 0) {
        return -1;
    }
    return mg_demean(st, 0, st->z);
}

/* q = A v with the multigrid's fine coefficients */
static int mg_fine_apply(HemGpuStencil *st, WGPUBuffer v, WGPUBuffer out) {
    Params a = mg_params(st, 0);
    return dispatch(st->num, K_ST_APPLY, v, out, st->mg_coef, &a, st->n);
}

static int mg_residual(HemGpuStencil *st) {
    Params v = params_n(st->n);
    if (mg_fine_apply(st, st->x, st->q) != 0 ||
        dispatch(st->num, K_VSUB, st->r, st->b, st->q, &v, st->n) != 0) {
        return -1;
    }
    return mg_demean(st, 0, st->r);
}

static int mg_restart(HemGpuStencil *st) {
    if (mg_precondition(st) != 0 || hem_gpu_num_copy(st->num, st->z, st->p, st->n) != 0) {
        return -1;
    }
    return dot_to_slot(st->num, st->r, st->z, st->n, SL_RZ);
}

static int mg_iteration(HemGpuStencil *st) {
    HemGpuNum *num = st->num;
    const uint32_t n = st->n;
    Params v = params_n(n), cp = params_n(0);
    Params ax = v, xp = v;
    ax.u0 = SL_RZ;
    ax.u1 = SL_PQ;
    xp.u0 = SL_RZN;
    xp.u1 = SL_RZ;
    cp.u0 = SL_RZ;
    cp.u1 = SL_RZN;
    if (mg_fine_apply(st, st->p, st->q) != 0 || dot_to_slot(num, st->p, st->q, n, SL_PQ) != 0) {
        return -1;
    }
    ax.omega = 1.0f;
    if (dispatch(num, K_AXPY, st->x, st->p, NULL, &ax, n) != 0) {
        return -1;
    }
    ax.omega = -1.0f;
    if (dispatch(num, K_AXPY, st->r, st->q, NULL, &ax, n) != 0 || mg_demean(st, 0, st->r) != 0 ||
        mg_precondition(st) != 0 || dot_to_slot(num, st->r, st->z, n, SL_RZN) != 0 ||
        dispatch(num, K_XPBY, st->p, st->z, NULL, &xp, n) != 0 ||
        dispatch(num, K_SCOPY, NULL, NULL, NULL, &cp, 1) != 0) {
        return -1;
    }
    return 0;
}

int hem_gpu_stencil_mgpcg(HemGpuStencil *st, int zero_x, double rel_tol, int max_iter,
                          HemSolveStats *stats) {
    HemGpuNum *num = st->num;
    HemSolveStats sv = {0, 0.0, 0};
    const uint32_t n = st->n;
    int rc = num->failed || max_iter < 0 || st->mg_nlev == 0 ? -1 : 1;
    double bb = 0.0;
    if (rc == 1 && zero_x && hem_gpu_num_zero(num, st->x, n) != 0) {
        rc = -1;
    }
    if (rc == 1 && mg_demean(st, 0, st->b) != 0) {
        rc = -1;
    }
    if (rc == 1 && hem_gpu_num_sumsq(num, st->b, n, &bb) != 0) {
        rc = -1;
    }
    const double bnorm = sqrt(bb);
    if (rc == 1 && bnorm == 0.0) {
        rc = hem_gpu_num_zero(num, st->x, n) != 0 ? -1 : 0;
    }
    if (rc == 1 && (mg_residual(st) != 0 || mg_restart(st) != 0)) {
        rc = -1;
    }
    const int check = 4;
    for (int it = 0; rc == 1 && it < max_iter; ++it) {
        if (mg_iteration(st) != 0) {
            rc = -1;
            break;
        }
        sv.iterations = it + 1;
        if ((it + 1) % check != 0 && it + 1 != max_iter) {
            continue;
        }
        double rr = 0.0;
        if (hem_gpu_num_sumsq(num, st->r, n, &rr) != 0) {
            rc = -1;
            break;
        }
        sv.rel_residual = sqrt(rr) / bnorm;
        if (sv.rel_residual <= rel_tol) {
            /* the recurrence's residual: in single precision the true one, b - A x, cannot be
             * measured below about 1e-7 diag |x| / |b| (docs/numerics.md), while the
             * recurrence's keeps falling as the solution improves */
            rc = 0;
            break;
        }
    }
    if (rc >= 0 && mg_demean(st, 0, st->x) != 0) {
        rc = -1;
    }
    if (rc >= 0 && hem_gpu_num_flush(num) != 0) {
        rc = -1;
    }
    sv.converged = rc == 0;
    if (stats) {
        *stats = sv;
    }
    return rc;
}

/* ------------------------------------------------------------------ matrix-free PCG */

struct HemGpuPcg {
    HemGpuNum *num;
    uint32_t n;
    WGPUBuffer x, b, r, z, p, q;
};

HemGpuPcg *hem_gpu_pcg_create(HemGpuNum *num, uint32_t n, char *err, size_t err_size) {
    if (n == 0 || (uint64_t)n > (uint64_t)S_PARTIALS * GROUP) {
        snprintf(err, err_size, "pcg: %u unknowns is out of range", n);
        return NULL;
    }
    HemGpuPcg *s = (HemGpuPcg *)calloc(1, sizeof *s);
    if (!s) {
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    s->num = num;
    s->n = n;
    const uint64_t bytes = (uint64_t)n * 4u;
    s->x = hem_gpu_num_buffer(num, "pcg-x", bytes);
    s->b = hem_gpu_num_buffer(num, "pcg-b", bytes);
    s->r = hem_gpu_num_buffer(num, "pcg-r", bytes);
    s->z = hem_gpu_num_buffer(num, "pcg-z", bytes);
    s->p = hem_gpu_num_buffer(num, "pcg-p", bytes);
    s->q = hem_gpu_num_buffer(num, "pcg-q", bytes);
    if (!s->x || !s->b || !s->r || !s->z || !s->p || !s->q) {
        snprintf(err, err_size, "pcg: buffer allocation failed");
        hem_gpu_pcg_destroy(s);
        return NULL;
    }
    return s;
}

void hem_gpu_pcg_destroy(HemGpuPcg *s) {
    if (!s) {
        return;
    }
    WGPUBuffer bs[6] = {s->x, s->b, s->r, s->z, s->p, s->q};
    for (int i = 0; i < 6; ++i) {
        if (bs[i]) {
            hem_gpu_num_forget(s->num, bs[i]);
            wgpuBufferRelease(bs[i]);
        }
    }
    free(s);
}

WGPUBuffer hem_gpu_pcg_x(const HemGpuPcg *s) {
    return s->x;
}

WGPUBuffer hem_gpu_pcg_b(const HemGpuPcg *s) {
    return s->b;
}

int hem_gpu_num_vmul(HemGpuNum *num, WGPUBuffer a, WGPUBuffer diag, WGPUBuffer out, uint32_t n) {
    Params v = params_n(n);
    return dispatch(num, K_VMUL, a, out, diag, &v, n);
}

/* z = M^-1 r (the identity without a preconditioner) */
static int pcg_precond(HemGpuPcg *s, const HemGpuOp *op) {
    if (op->precond) {
        return op->precond(op->ctx, s->r, s->z);
    }
    if (op->inv_diag) {
        return hem_gpu_num_vmul(s->num, s->r, op->inv_diag, s->z, s->n);
    }
    return hem_gpu_num_copy(s->num, s->r, s->z, s->n);
}

/* r = b - A x */
static int pcg_residual(HemGpuPcg *s, const HemGpuOp *op) {
    Params v = params_n(s->n);
    if (op->apply(op->ctx, s->x, s->q) != 0) {
        return -1;
    }
    return dispatch(s->num, K_VSUB, s->r, s->b, s->q, &v, s->n);
}

static int pcg_restart(HemGpuPcg *s, const HemGpuOp *op) {
    if (pcg_precond(s, op) != 0 || hem_gpu_num_copy(s->num, s->z, s->p, s->n) != 0) {
        return -1;
    }
    return dot_to_slot(s->num, s->r, s->z, s->n, SL_RZ);
}

static int pcg_iteration(HemGpuPcg *s, const HemGpuOp *op) {
    HemGpuNum *num = s->num;
    const uint32_t n = s->n;
    Params v = params_n(n), cp = params_n(0);
    Params ax = v, xp = v;
    ax.u0 = SL_RZ;
    ax.u1 = SL_PQ;
    xp.u0 = SL_RZN;
    xp.u1 = SL_RZ;
    cp.u0 = SL_RZ;
    cp.u1 = SL_RZN;
    if (op->apply(op->ctx, s->p, s->q) != 0 || dot_to_slot(num, s->p, s->q, n, SL_PQ) != 0) {
        return -1;
    }
    ax.omega = 1.0f;
    if (dispatch(num, K_AXPY, s->x, s->p, NULL, &ax, n) != 0) {
        return -1;
    }
    ax.omega = -1.0f;
    if (dispatch(num, K_AXPY, s->r, s->q, NULL, &ax, n) != 0 || pcg_precond(s, op) != 0 ||
        dot_to_slot(num, s->r, s->z, n, SL_RZN) != 0 ||
        dispatch(num, K_XPBY, s->p, s->z, NULL, &xp, n) != 0 ||
        dispatch(num, K_SCOPY, NULL, NULL, NULL, &cp, 1) != 0) {
        return -1;
    }
    return 0;
}

int hem_gpu_pcg_solve(HemGpuPcg *s, const HemGpuOp *op, int zero_x, double rel_tol, int max_iter,
                      HemSolveStats *stats) {
    HemGpuNum *num = s->num;
    HemSolveStats sv = {0, 0.0, 0};
    const uint32_t n = s->n;
    int rc = num->failed || max_iter < 0 || !op || !op->apply ? -1 : 1;
    double bb = 0.0;
    if (rc == 1 && zero_x && hem_gpu_num_zero(num, s->x, n) != 0) {
        rc = -1;
    }
    if (rc == 1 && hem_gpu_num_sumsq(num, s->b, n, &bb) != 0) {
        rc = -1;
    }
    const double bnorm = sqrt(bb);
    if (rc == 1 && bnorm == 0.0) {
        rc = hem_gpu_num_zero(num, s->x, n) != 0 ? -1 : 0;
    }
    if (rc == 1 && (pcg_residual(s, op) != 0 || pcg_restart(s, op) != 0)) {
        rc = -1;
    }
    const int check = 10;
    for (int it = 0; rc == 1 && it < max_iter; ++it) {
        if (pcg_iteration(s, op) != 0) {
            rc = -1;
            break;
        }
        sv.iterations = it + 1;
        if ((it + 1) % check != 0 && it + 1 != max_iter) {
            continue;
        }
        double rr = 0.0;
        if (hem_gpu_num_sumsq(num, s->r, n, &rr) != 0) {
            rc = -1;
            break;
        }
        if (sqrt(rr) > rel_tol * bnorm) {
            continue;
        }
        /* confirm with the true residual; restart from it when the recurrence has drifted */
        double tt = 0.0;
        if (pcg_residual(s, op) != 0 || hem_gpu_num_sumsq(num, s->r, n, &tt) != 0) {
            rc = -1;
            break;
        }
        sv.rel_residual = sqrt(tt) / bnorm;
        if (sv.rel_residual <= rel_tol) {
            rc = 0;
            break;
        }
        if (pcg_restart(s, op) != 0) {
            rc = -1;
            break;
        }
    }
    if (rc == 1) {
        double tt = 0.0;
        if (pcg_residual(s, op) != 0 || hem_gpu_num_sumsq(num, s->r, n, &tt) != 0) {
            rc = -1;
        } else {
            sv.rel_residual = sqrt(tt) / bnorm;
            rc = sv.rel_residual <= rel_tol ? 0 : 1;
        }
    }
    if (rc >= 0 && hem_gpu_num_flush(num) != 0) {
        rc = -1;
    }
    sv.converged = rc == 0;
    if (stats) {
        *stats = sv;
    }
    return rc;
}
