/*
 * Reductions and samples on the GPU for displays and statistics (shaders/reduce.wgsl): the
 * kinetic energy of the particles, the field energy of the grid and an even sample of the
 * particles, so the app reads a few kilobytes back instead of every particle and every field
 * value. Pipelines and buffers are made on first use and kept until the solver is destroyed.
 */
#include "fdtd/fdtd_gpu.h"
#include "fdtd/pic.h"

#include "embed/reduce_wgsl.h"
#include "hem/hem.h"

#include <stdlib.h>
#include <string.h>

typedef struct ReduceParams {
    uint32_t n, out, stride, nn;
    float dt, pad[3];
    float wm[16]; /* per species: weight * mass * c^2 */
} ReduceParams;

struct HemGpuReduce {
    WGPUComputePipeline kin, field, samp;
    WGPUBuffer ubo_kin, ubo_field, ubo_samp;
    WGPUBuffer partial;   /* partial sums */
    uint64_t partial_cap; /* floats */
    WGPUBuffer sample;
    uint64_t sample_cap; /* particles (two vec4 each) */
    WGPUBindGroup b_kin, b_field, b_samp;
    WGPUComputePipeline e2;  /* accumulate_e2 */
    WGPUBuffer ubo_e2, esum; /* E^2 sums and their Kahan compensations (6n floats) */
    WGPUBindGroup b_e2;
};

#define GROUP 256u

void hem_fdtd_gpu_reduce_destroy(HemFdtdGpu *g) {
    HemGpuReduce *r = g->red;
    if (!r) {
        return;
    }
    WGPUBindGroup bgs[] = {r->b_kin, r->b_field, r->b_samp, r->b_e2};
    for (size_t i = 0; i < sizeof bgs / sizeof bgs[0]; ++i) {
        if (bgs[i]) {
            wgpuBindGroupRelease(bgs[i]);
        }
    }
    WGPUComputePipeline ps[] = {r->kin, r->field, r->samp, r->e2};
    for (size_t i = 0; i < sizeof ps / sizeof ps[0]; ++i) {
        if (ps[i]) {
            wgpuComputePipelineRelease(ps[i]);
        }
    }
    WGPUBuffer bs[] = {r->ubo_kin, r->ubo_field, r->ubo_samp, r->partial,
                       r->sample,  r->ubo_e2,    r->esum};
    for (size_t i = 0; i < sizeof bs / sizeof bs[0]; ++i) {
        if (bs[i]) {
            wgpuBufferRelease(bs[i]);
        }
    }
    free(r);
    g->red = NULL;
}

static WGPUComputePipeline make_pipe(HemFdtdGpu *g, WGPUShaderModule mod, const char *entry) {
    WGPUComputePipelineDescriptor pd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    pd.label = hem_sv(entry);
    pd.compute.module = mod;
    pd.compute.entryPoint = hem_sv(entry);
    return wgpuDeviceCreateComputePipeline(g->gpu->device, &pd);
}

/* Pipelines and uniform buffers on first use. */
static HemGpuReduce *reduce_get(HemFdtdGpu *g) {
    if (g->red) {
        return g->red;
    }
    HemGpuReduce *r = (HemGpuReduce *)calloc(1, sizeof *r);
    if (!r) {
        hem_fdtd_gpu_fail(g, "out of memory (reductions)");
        return NULL;
    }
    g->red = r;
    /* the fields' storage: 16-bit floats in the preview precision */
    /* and the material indices in the solver's layout */
    char *mat = g->mat.bits != 8u ? hem_fdtd_mat_variant(hem_embed_reduce_wgsl, g->mat) : NULL;
    const char *base = mat ? mat : hem_embed_reduce_wgsl;
    char *half = g->half ? hem_fdtd_half_variant(base) : NULL;
    WGPUShaderModule mod = (g->half && !half) || (g->mat.bits != 8u && !mat)
                               ? NULL
                               : hem_gpu_shader_module(g->gpu, "reduce", half ? half : base);
    free(half);
    free(mat);
    if (!mod) {
        hem_fdtd_gpu_fail(g, "the reduction shader did not compile");
        hem_fdtd_gpu_reduce_destroy(g);
        return NULL;
    }
    r->field = make_pipe(g, mod, "reduce_field");
    r->e2 = make_pipe(g, mod, "accumulate_e2");
    if (g->pic) {
        r->kin = make_pipe(g, mod, "reduce_kinetic");
        r->samp = make_pipe(g, mod, "sample_particles");
    }
    wgpuShaderModuleRelease(mod);
    const WGPUBufferUsage uu = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    r->ubo_field = hem_fdtd_gpu_buffer(g->gpu, "reduce-field", sizeof(ReduceParams), uu, NULL);
    r->ubo_e2 = hem_fdtd_gpu_buffer(g->gpu, "accumulate-e2", sizeof(ReduceParams), uu, NULL);
    if (g->pic) {
        r->ubo_kin = hem_fdtd_gpu_buffer(g->gpu, "reduce-kinetic", sizeof(ReduceParams), uu, NULL);
        r->ubo_samp = hem_fdtd_gpu_buffer(g->gpu, "reduce-sample", sizeof(ReduceParams), uu, NULL);
    }
    if (!r->field || !r->ubo_field || !r->e2 || !r->ubo_e2 ||
        (g->pic && (!r->kin || !r->samp || !r->ubo_kin || !r->ubo_samp))) {
        hem_fdtd_gpu_fail(g, "reduction pipelines failed");
        hem_fdtd_gpu_reduce_destroy(g);
        return NULL;
    }
    return r;
}

/* Workgroups for `items` over x * y (x within the per-dimension limit). */
static void fold(const HemFdtdGpu *g, uint64_t items, uint32_t width, uint32_t *x, uint32_t *y) {
    const uint64_t groups = (items + width - 1u) / width;
    uint64_t gx = groups, gy = 1;
    if (groups > g->max_groups) {
        gy = (groups + g->max_groups - 1u) / g->max_groups;
        gx = (groups + gy - 1u) / gy;
    }
    *x = (uint32_t)gx;
    *y = (uint32_t)gy;
}

static int ensure_partial(HemFdtdGpu *g, HemGpuReduce *r, uint64_t floats) {
    if (r->partial && r->partial_cap >= floats) {
        return 0;
    }
    uint64_t cap = r->partial_cap ? r->partial_cap : 1024u;
    while (cap < floats) {
        cap *= 2u;
    }
    if (hem_fdtd_gpu_check_size(g, "the reduction buffer", cap * 4u) != 0) {
        return -1;
    }
    if (r->partial) {
        wgpuBufferRelease(r->partial);
    }
    if (r->b_kin) {
        wgpuBindGroupRelease(r->b_kin);
        r->b_kin = NULL;
    }
    if (r->b_field) {
        wgpuBindGroupRelease(r->b_field);
        r->b_field = NULL;
    }
    r->partial = hem_fdtd_gpu_buffer(g->gpu, "reduce-partial", cap * 4u,
                                     WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc, NULL);
    r->partial_cap = r->partial ? cap : 0u;
    return r->partial ? 0 : hem_fdtd_gpu_fail(g, "GPU buffer allocation failed (reductions)");
}

static void species_wm(const HemFdtdGpu *g, ReduceParams *p) {
    const HemPicSetup *ps = g->s->pic;
    for (int s = 0; ps && s < ps->nspecies && s < 16; ++s) {
        p->wm[s] = (float)(ps->w[s] * ps->m[s] * HEM_C0 * HEM_C0);
    }
}

int hem_fdtd_gpu_reduce_submit(HemFdtdGpu *g, int kinetic, int field, uint32_t *n_kin,
                               uint32_t *n_field) {
    *n_kin = *n_field = 0;
    HemGpuReduce *r = reduce_get(g);
    if (!r) {
        return -1;
    }
    kinetic = kinetic && g->pic && g->pic->hw > 0;
    uint32_t kx = 0, ky = 0, fx = 0, fy = 0;
    if (kinetic) {
        fold(g, g->pic->hw, GROUP, &kx, &ky);
    }
    if (field) {
        fold(g, g->s->n, GROUP, &fx, &fy);
    }
    const uint64_t nk = (uint64_t)kx * ky, nf = (uint64_t)fx * fy;
    if (nk + nf == 0) {
        return 0;
    }
    if (ensure_partial(g, r, nk + nf) != 0) {
        return -1;
    }
    if (kinetic && !r->b_kin) {
        const HemGpuBindSpec b[] = {
            {0, r->ubo_kin}, {1, g->pic->px}, {2, g->pic->pu}, {3, r->partial}};
        r->b_kin = hem_fdtd_gpu_bind(g, r->kin, 0, b, 4);
    }
    if (field && !r->b_field) {
        const HemGpuBindSpec b[] = {{0, r->ubo_field}, {3, r->partial}, {5, g->E},   {6, g->H},
                                    {7, g->mat_e},     {8, g->mat_h},   {9, g->coef}};
        r->b_field = hem_fdtd_gpu_bind(g, r->field, 0, b, 7);
    }
    if ((kinetic && !r->b_kin) || (field && !r->b_field)) {
        return hem_fdtd_gpu_fail(g, "reduction bind group failed");
    }
    if (kinetic) {
        ReduceParams p;
        memset(&p, 0, sizeof p);
        p.n = (uint32_t)g->pic->hw;
        species_wm(g, &p);
        wgpuQueueWriteBuffer(g->gpu->queue, r->ubo_kin, 0, &p, sizeof p);
    }
    if (field) {
        ReduceParams p;
        memset(&p, 0, sizeof p);
        p.n = (uint32_t)g->s->n;
        p.nn = (uint32_t)g->s->n;
        p.out = (uint32_t)nk;
        p.dt = (float)g->s->dt;
        wgpuQueueWriteBuffer(g->gpu->queue, r->ubo_field, 0, &p, sizeof p);
    }
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->gpu->device, NULL);
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
    if (kinetic) {
        wgpuComputePassEncoderSetPipeline(pass, r->kin);
        wgpuComputePassEncoderSetBindGroup(pass, 0, r->b_kin, 0, NULL);
        wgpuComputePassEncoderDispatchWorkgroups(pass, kx, ky, 1);
    }
    if (field) {
        wgpuComputePassEncoderSetPipeline(pass, r->field);
        wgpuComputePassEncoderSetBindGroup(pass, 0, r->b_field, 0, NULL);
        wgpuComputePassEncoderDispatchWorkgroups(pass, fx, fy, 1);
    }
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(g->gpu->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    *n_kin = (uint32_t)nk;
    *n_field = (uint32_t)nf;
    return 0;
}

WGPUBuffer hem_fdtd_gpu_reduce_buffer(const HemFdtdGpu *g) {
    return g->red ? g->red->partial : NULL;
}

double hem_fdtd_gpu_reduce_kinetic(const HemFdtdGpu *g, const float *partials, uint32_t n_kin) {
    double sum = 0.0;
    for (uint32_t i = 0; i < n_kin; ++i) {
        sum += (double)partials[i];
    }
    /* particles made on the host that have not gone up yet */
    if (g->pic && g->pic->host) {
        sum += hem_pic_kinetic_energy(g->pic->host);
    }
    return sum;
}

double hem_fdtd_gpu_reduce_field(const HemFdtdGpu *g, const float *partials, uint32_t n_field) {
    double sum = 0.0;
    for (uint32_t i = 0; i < n_field; ++i) {
        sum += (double)partials[i];
    }
    return 0.5 * sum * g->s->dx * g->s->dy * g->s->dz;
}

int hem_fdtd_gpu_pic_sample_submit(HemFdtdGpu *g, uint32_t max, uint32_t *count) {
    *count = 0;
    if (!g->pic || max == 0) {
        return g->pic ? 0 : -1;
    }
    const uint64_t hw = g->pic->hw;
    if (hw == 0) {
        return 0;
    }
    HemGpuReduce *r = reduce_get(g);
    if (!r) {
        return -1;
    }
    const uint64_t stride = (hw + max - 1u) / max;
    const uint64_t n = (hw + stride - 1u) / stride;
    if (!r->sample || r->sample_cap < n) {
        if (hem_fdtd_gpu_check_size(g, "the particle sample", (uint64_t)max * 32u) != 0) {
            return -1;
        }
        if (r->sample) {
            wgpuBufferRelease(r->sample);
        }
        if (r->b_samp) {
            wgpuBindGroupRelease(r->b_samp);
            r->b_samp = NULL;
        }
        r->sample = hem_fdtd_gpu_buffer(g->gpu, "reduce-sample", (uint64_t)max * 32u,
                                        WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc, NULL);
        r->sample_cap = r->sample ? max : 0u;
        if (!r->sample) {
            return hem_fdtd_gpu_fail(g, "GPU buffer allocation failed (particle sample)");
        }
    }
    if (!r->b_samp) {
        const HemGpuBindSpec b[] = {
            {0, r->ubo_samp}, {1, g->pic->px}, {2, g->pic->pu}, {4, r->sample}};
        r->b_samp = hem_fdtd_gpu_bind(g, r->samp, 0, b, 4);
        if (!r->b_samp) {
            return hem_fdtd_gpu_fail(g, "particle sample bind group failed");
        }
    }
    ReduceParams p;
    memset(&p, 0, sizeof p);
    p.n = (uint32_t)n;
    p.stride = (uint32_t)stride;
    wgpuQueueWriteBuffer(g->gpu->queue, r->ubo_samp, 0, &p, sizeof p);
    uint32_t x, y;
    fold(g, n, 64u, &x, &y);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->gpu->device, NULL);
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
    wgpuComputePassEncoderSetPipeline(pass, r->samp);
    wgpuComputePassEncoderSetBindGroup(pass, 0, r->b_samp, 0, NULL);
    wgpuComputePassEncoderDispatchWorkgroups(pass, x, y, 1);
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(g->gpu->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    *count = (uint32_t)n;
    return 0;
}

WGPUBuffer hem_fdtd_gpu_pic_sample_buffer(const HemFdtdGpu *g) {
    return g->red ? g->red->sample : NULL;
}

long hem_fdtd_gpu_pic_sample_decode(const HemFdtdGpu *g, const float *raw, uint32_t count,
                                    float *pos, float *mom, int *species, long max) {
    if (!g->pic || !raw) {
        return -1;
    }
    const HemPicSetup *ps = g->s->pic;
    long k = 0;
    for (uint32_t i = 0; i < count && k < max; ++i) {
        const float *x = &raw[8u * i], *u = &raw[8u * i + 4u];
        if (!(x[3] >= 0.0f) || !(x[3] < (float)ps->nspecies)) {
            continue; /* a free slot */
        }
        for (int a = 0; a < 3; ++a) {
            if (pos) {
                pos[3 * k + a] = (float)(ps->origin[a] + (double)x[a] * ps->d[a]);
            }
            if (mom) {
                mom[3 * k + a] = u[a];
            }
        }
        if (species) {
            species[k] = (int)x[3];
        }
        ++k;
    }
    return k;
}

int hem_fdtd_gpu_field_energy(HemFdtdGpu *g, double *out) {
    uint32_t nk = 0, nf = 0;
    if (hem_fdtd_gpu_reduce_submit(g, 0, 1, &nk, &nf) != 0) {
        return -1;
    }
    float *p = (float *)malloc((size_t)(nf > 0 ? nf : 1) * sizeof(float));
    if (!p) {
        return hem_fdtd_gpu_fail(g, "out of memory (field energy)");
    }
    const int rc = nf ? hem_fdtd_gpu_read(g, g->red->partial, 0, (uint64_t)nf * 4u, p) : 0;
    if (rc == 0) {
        *out = hem_fdtd_gpu_reduce_field(g, p, nf);
    }
    free(p);
    return rc;
}

int hem_fdtd_gpu_kinetic_energy(HemFdtdGpu *g, double *out) {
    uint32_t nk = 0, nf = 0;
    if (!g->pic) {
        return -1;
    }
    if (hem_fdtd_gpu_reduce_submit(g, 1, 0, &nk, &nf) != 0) {
        return -1;
    }
    float *p = (float *)malloc((size_t)(nk > 0 ? nk : 1) * sizeof(float));
    if (!p) {
        return hem_fdtd_gpu_fail(g, "out of memory (kinetic energy)");
    }
    const int rc = nk ? hem_fdtd_gpu_read(g, g->red->partial, 0, (uint64_t)nk * 4u, p) : 0;
    if (rc == 0) {
        *out = hem_fdtd_gpu_reduce_kinetic(g, p, nk);
    }
    free(p);
    return rc;
}

/* ------------------------------------------------------------------ E^2 time sums */

int hem_fdtd_gpu_e2_start(HemFdtdGpu *g) {
    HemGpuReduce *r = reduce_get(g);
    if (!r) {
        return -1;
    }
    const uint64_t bytes = 6u * (uint64_t)g->s->n * 4u;
    if (!r->esum) {
        if (hem_fdtd_gpu_check_size(g, "the E^2 sums", bytes) != 0) {
            return -1;
        }
        r->esum = hem_fdtd_gpu_buffer(
            g->gpu, "e2-sums", bytes,
            WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst, NULL);
        if (!r->esum) {
            return hem_fdtd_gpu_fail(g, "GPU buffer allocation failed (E^2 sums)");
        }
        const HemGpuBindSpec b[] = {{0, r->ubo_e2}, {5, g->E}, {10, r->esum}};
        r->b_e2 = hem_fdtd_gpu_bind(g, r->e2, 0, b, 3);
        if (!r->b_e2) {
            return hem_fdtd_gpu_fail(g, "E^2 bind group failed");
        }
        ReduceParams p;
        memset(&p, 0, sizeof p);
        p.n = (uint32_t)g->s->n;
        p.nn = (uint32_t)g->s->n;
        wgpuQueueWriteBuffer(g->gpu->queue, r->ubo_e2, 0, &p, sizeof p);
    }
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->gpu->device, NULL);
    wgpuCommandEncoderClearBuffer(enc, r->esum, 0, bytes);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(g->gpu->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    g->e2 = 1;
    g->e2_steps = 0;
    return 0;
}

void hem_fdtd_gpu_e2_encode(HemFdtdGpu *g, WGPUComputePassEncoder pass) {
    HemGpuReduce *r = g->red;
    if (!r || !r->b_e2) {
        return;
    }
    uint32_t x = 0, y = 0;
    fold(g, g->s->n, GROUP, &x, &y);
    wgpuComputePassEncoderSetPipeline(pass, r->e2);
    wgpuComputePassEncoderSetBindGroup(pass, 0, r->b_e2, 0, NULL);
    wgpuComputePassEncoderDispatchWorkgroups(pass, x, y, 1);
}

int hem_fdtd_gpu_e2_read(HemFdtdGpu *g, double *out) {
    HemGpuReduce *r = g->red;
    const size_t n3 = 3u * (size_t)g->s->n;
    if (!r || !r->esum) {
        memset(out, 0, n3 * sizeof(double));
        return 0;
    }
    float *raw = (float *)malloc(2u * n3 * sizeof(float));
    if (!raw) {
        return hem_fdtd_gpu_fail(g, "out of memory (E^2 sums)");
    }
    const int rc = hem_fdtd_gpu_read(g, r->esum, 0, 2u * n3 * 4u, raw);
    for (size_t i = 0; rc == 0 && i < n3; ++i) {
        /* Kahan: the running sum overstates the exact one by the compensation */
        out[i] = (double)raw[2 * i] - (double)raw[2 * i + 1];
    }
    free(raw);
    return rc;
}
