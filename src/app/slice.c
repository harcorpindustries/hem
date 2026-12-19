#include "app/slice.h"

#include "app/timeline.h"

#include "hem/hem.h"

#include <math.h>
#include <string.h>

#include "embed/slice_quad_wgsl.h"
#include "embed/slice_wgsl.h"

typedef struct SliceParams {
    uint32_t nx, ny, nz, n;
    uint32_t axis, index, comp, cmap;
    uint32_t w, h, cursor_u, cursor_v;
    float range;
    uint32_t flags, pml_x, pml_y;
    uint32_t pml_z;
    float log_db;
    uint32_t nsrc, excl;
    uint32_t mat_fmt, pad[3]; /* the solver's material layout: bits | log2 << 8 */
    uint32_t src[8];
} SliceParams;

typedef struct QuadUniforms {
    float rect[4];
    float effects, smooth, outlines, pad;
} QuadUniforms;

int hem_slice_init(HemSlice *s, HemGpu *gpu, WGPUTextureFormat target_format) {
    memset(s, 0, sizeof *s);
    s->gpu = gpu;
    hem_readback_init(&s->stats_rb);
    s->display_range = 1.0f;

    WGPUShaderModule cm = hem_gpu_shader_module(gpu, "slice", hem_embed_slice_wgsl);
    WGPUShaderModule qm = hem_gpu_shader_module(gpu, "slice-quad", hem_embed_slice_quad_wgsl);
    if (!cm || !qm) {
        return -1;
    }
    WGPUComputePipelineDescriptor cpd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    cpd.label = hem_sv("slice-extract");
    cpd.compute.module = cm;
    cpd.compute.entryPoint = hem_sv("extract");
    s->pipe = wgpuDeviceCreateComputePipeline(gpu->device, &cpd);

    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = target_format;
    target.writeMask = WGPUColorWriteMask_All;
    WGPUFragmentState fs = WGPU_FRAGMENT_STATE_INIT;
    fs.module = qm;
    fs.entryPoint = hem_sv("fs_main");
    fs.targetCount = 1;
    fs.targets = &target;
    WGPURenderPipelineDescriptor rpd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    rpd.label = hem_sv("slice-quad");
    rpd.vertex.module = qm;
    rpd.vertex.entryPoint = hem_sv("vs_main");
    rpd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    rpd.primitive.cullMode = WGPUCullMode_None;
    rpd.multisample.count = 1;
    rpd.multisample.mask = 0xFFFFFFFFu;
    rpd.fragment = &fs;
    s->quad = wgpuDeviceCreateRenderPipeline(gpu->device, &rpd);
    wgpuShaderModuleRelease(cm);
    wgpuShaderModuleRelease(qm);
    if (!s->pipe || !s->quad) {
        HEM_FAIL("slice: pipeline creation failed");
        return -1;
    }

    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("slice-params");
    bd.size = sizeof(SliceParams);
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    s->params = wgpuDeviceCreateBuffer(gpu->device, &bd);
    bd.label = hem_sv("slice-stats");
    bd.size = 16;
    bd.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
    s->stats = wgpuDeviceCreateBuffer(gpu->device, &bd);
    bd.label = hem_sv("slice-quad-uniforms");
    bd.size = sizeof(QuadUniforms);
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    s->quad_ubo = wgpuDeviceCreateBuffer(gpu->device, &bd);

    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sd.magFilter = WGPUFilterMode_Nearest;
    sd.minFilter = WGPUFilterMode_Linear;
    s->sampler = wgpuDeviceCreateSampler(gpu->device, &sd);
    return 0;
}

static void release_targets(HemSlice *s) {
    if (s->bind) {
        wgpuBindGroupRelease(s->bind);
        s->bind = NULL;
    }
    if (s->quad_bind) {
        wgpuBindGroupRelease(s->quad_bind);
        s->quad_bind = NULL;
    }
    if (s->view) {
        wgpuTextureViewRelease(s->view);
        s->view = NULL;
    }
    if (s->tex) {
        wgpuTextureRelease(s->tex);
        s->tex = NULL;
    }
    s->w = s->h = 0;
    s->valid = 0;
}

void hem_slice_destroy(HemSlice *s) {
    if (!s->gpu) {
        return;
    }
    release_targets(s);
    hem_readback_destroy(&s->stats_rb);
    if (s->pipe) {
        wgpuComputePipelineRelease(s->pipe);
    }
    if (s->quad) {
        wgpuRenderPipelineRelease(s->quad);
    }
    if (s->params) {
        wgpuBufferRelease(s->params);
    }
    if (s->stats) {
        wgpuBufferRelease(s->stats);
    }
    if (s->quad_ubo) {
        wgpuBufferRelease(s->quad_ubo);
    }
    if (s->sampler) {
        wgpuSamplerRelease(s->sampler);
    }
    memset(s, 0, sizeof *s);
}

void hem_slice_dims(const HemFdtdSetup *setup, int axis, uint32_t *w, uint32_t *h) {
    if (axis == 0) {
        *w = setup->ny;
        *h = setup->nz;
    } else if (axis == 1) {
        *w = setup->nx;
        *h = setup->nz;
    } else {
        *w = setup->nx;
        *h = setup->ny;
    }
}

static int ensure_targets(HemSlice *s, HemSim *sim, uint32_t w, uint32_t h) {
    if (s->tex && s->w == w && s->h == h && s->bind && s->bind_generation == sim->generation) {
        return 0;
    }
    if (!s->tex || s->w != w || s->h != h) {
        release_targets(s);
        WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
        td.label = hem_sv("slice-texture");
        td.usage = WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding;
        td.dimension = WGPUTextureDimension_2D;
        td.size.width = w;
        td.size.height = h;
        td.size.depthOrArrayLayers = 1;
        td.format = WGPUTextureFormat_RGBA8Unorm;
        td.mipLevelCount = 1;
        td.sampleCount = 1;
        s->tex = wgpuDeviceCreateTexture(s->gpu->device, &td);
        if (!s->tex) {
            return -1;
        }
        s->view = wgpuTextureCreateView(s->tex, NULL);
        s->w = w;
        s->h = h;

        WGPUBindGroupLayout ql = wgpuRenderPipelineGetBindGroupLayout(s->quad, 0);
        WGPUBindGroupEntry qe[3];
        for (int i = 0; i < 3; ++i) {
            WGPUBindGroupEntry z = WGPU_BIND_GROUP_ENTRY_INIT;
            qe[i] = z;
            qe[i].binding = (uint32_t)i;
        }
        qe[0].buffer = s->quad_ubo;
        qe[0].size = sizeof(QuadUniforms);
        qe[1].textureView = s->view;
        qe[2].sampler = s->sampler;
        WGPUBindGroupDescriptor qd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        qd.layout = ql;
        qd.entryCount = 3;
        qd.entries = qe;
        s->quad_bind = wgpuDeviceCreateBindGroup(s->gpu->device, &qd);
        wgpuBindGroupLayoutRelease(ql);
    }
    if (s->bind) {
        wgpuBindGroupRelease(s->bind);
        s->bind = NULL;
    }
    WGPUBindGroupLayout cl = wgpuComputePipelineGetBindGroupLayout(s->pipe, 0);
    WGPUBindGroupEntry e[6];
    for (int i = 0; i < 6; ++i) {
        WGPUBindGroupEntry z = WGPU_BIND_GROUP_ENTRY_INIT;
        e[i] = z;
        e[i].binding = (uint32_t)i;
    }
    e[0].buffer = s->params;
    e[0].size = sizeof(SliceParams);
    e[1].buffer = sim->solver.E;
    e[1].size = wgpuBufferGetSize(sim->solver.E);
    e[2].buffer = sim->solver.H;
    e[2].size = wgpuBufferGetSize(sim->solver.H);
    e[3].buffer = sim->solver.mat_e;
    e[3].size = wgpuBufferGetSize(sim->solver.mat_e);
    e[4].textureView = s->view;
    e[5].buffer = s->stats;
    e[5].size = 16;
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = cl;
    d.entryCount = 6;
    d.entries = e;
    s->bind = wgpuDeviceCreateBindGroup(s->gpu->device, &d);
    wgpuBindGroupLayoutRelease(cl);
    s->bind_generation = sim->generation;
    s->valid = 0;
    return s->bind ? 0 : -1;
}

/* Bind group that reads recorded frame `i` as the E and H fields of a w x h grid. */
static WGPUBindGroup recorded_bind(HemSlice *s, const HemTimeline *tl, int i) {
    WGPUBindGroupLayout cl = wgpuComputePipelineGetBindGroupLayout(s->pipe, 0);
    WGPUBindGroupEntry e[6];
    for (int k = 0; k < 6; ++k) {
        WGPUBindGroupEntry z = WGPU_BIND_GROUP_ENTRY_INIT;
        e[k] = z;
        e[k].binding = (uint32_t)k;
    }
    e[0].buffer = s->params;
    e[0].size = sizeof(SliceParams);
    e[1].buffer = tl->frames;
    e[1].offset = (uint64_t)i * tl->stride;
    e[1].size = tl->e_bytes;
    e[2].buffer = tl->frames;
    e[2].offset = (uint64_t)i * tl->stride + tl->e_bytes;
    e[2].size = tl->e_bytes;
    e[3].buffer = tl->mat;
    e[3].size = tl->mat_size;
    e[4].textureView = s->view;
    e[5].buffer = s->stats;
    e[5].size = 16;
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = cl;
    d.entryCount = 6;
    d.entries = e;
    WGPUBindGroup b = wgpuDeviceCreateBindGroup(s->gpu->device, &d);
    wgpuBindGroupLayoutRelease(cl);
    return b;
}

void hem_slice_update(HemSlice *s, HemSim *sim, const HemSliceSettings *st, int cursor_u,
                      int cursor_v, const HemTimeline *tl) {
    /* collect stats from an earlier frame */
    uint32_t stats[4];
    if (hem_readback_poll(&s->stats_rb, stats) == 16) {
        float mx, cv;
        memcpy(&mx, &stats[0], sizeof mx);
        memcpy(&cv, &stats[1], sizeof cv);
        s->slice_max = mx;
        s->cursor_value = cv;
        s->cursor_valid = stats[2] != 0u;
    }
    if (!sim->has_solver) {
        s->valid = 0;
        return;
    }
    const HemFdtdSetup *g = &sim->setup;
    uint32_t w, h;
    hem_slice_dims(g, st->axis, &w, &h);
    if (ensure_targets(s, sim, w, h) != 0) {
        return;
    }
    if (st->auto_range) {
        float m = isfinite(s->slice_max) ? s->slice_max : s->display_range;
        if (m > s->display_range) {
            s->display_range = m;
        } else {
            s->display_range = 0.97f * s->display_range + 0.03f * m;
        }
        if (s->display_range < 1e-12f) {
            s->display_range = 1e-12f;
        }
    } else {
        s->display_range = st->range > 0.0f ? st->range : 1.0f;
    }

    const uint32_t nmax[3] = {g->nx, g->ny, g->nz};
    SliceParams p;
    memset(&p, 0, sizeof p);
    p.nx = g->nx;
    p.ny = g->ny;
    p.nz = g->nz;
    p.n = (uint32_t)g->n;
    p.axis = (uint32_t)st->axis;
    int idx = st->index;
    if (idx < 0) {
        idx = 0;
    }
    if ((uint32_t)idx >= nmax[st->axis]) {
        idx = (int)nmax[st->axis] - 1;
    }
    p.index = (uint32_t)idx;
    p.comp = (uint32_t)st->component;
    int cmap = st->colormap;
    if (cmap == HEM_CMAP_AUTO) {
        cmap = st->component >= HEM_SLICE_ABS_E ? HEM_CMAP_VIRIDIS : HEM_CMAP_DIVERGING;
    }
    p.cmap = cmap == HEM_CMAP_NIGHT       ? 0u
             : cmap == HEM_CMAP_DIVERGING ? 1u
             : cmap == HEM_CMAP_CIVIDIS   ? 3u
                                          : 2u;
    p.w = w;
    p.h = h;
    const int has_cursor =
        cursor_u >= 0 && cursor_v >= 0 && (uint32_t)cursor_u < w && (uint32_t)cursor_v < h;
    p.cursor_u = has_cursor ? (uint32_t)cursor_u : 0xFFFFFFFFu;
    p.cursor_v = has_cursor ? (uint32_t)cursor_v : 0xFFFFFFFFu;
    p.range = s->display_range;
    /* bit 2: smooth display, the quad draws the material outlines from the alpha channel */
    p.flags = (st->show_materials ? 1u : 0u) | (st->show_pml ? 2u : 0u) | (st->smooth ? 4u : 0u);
    p.pml_x = g->pml_lo[0] | (g->pml_hi[0] << 16);
    p.pml_y = g->pml_lo[1] | (g->pml_hi[1] << 16);
    p.pml_z = g->pml_lo[2] | (g->pml_hi[2] << 16);
    p.log_db = st->log_scale ? st->log_db : 0.0f;
    /* sources near the plane are excluded from auto range: their own cell dominates */
    p.excl = 6;
    p.mat_fmt = sim->solver.mat.bits | sim->solver.mat.log2 << 8;
    {
        int ua = st->axis == 0 ? 1 : 0, va = st->axis == 2 ? 1 : 2;
        for (int i = 0; i < sim->scene.n_sources && p.nsrc < 4; ++i) {
            uint32_t ijk[3];
            hem_fdtd_node_for(g, sim->scene.sources[i].component, sim->scene.sources[i].position,
                              ijk);
            int dn = (int)ijk[st->axis] - idx;
            if (dn < 0) {
                dn = -dn;
            }
            if ((uint32_t)dn <= p.excl) {
                p.src[2 * p.nsrc] = ijk[ua];
                p.src[2 * p.nsrc + 1] = ijk[va];
                p.nsrc++;
            }
        }
    }
    WGPUBindGroup bind = s->bind, rec = NULL;
    if (tl && tl->reviewing && tl->count > 0 && tl->axis == st->axis && tl->index == idx &&
        tl->generation == sim->generation) {
        rec = recorded_bind(s, tl, tl->cursor);
        if (rec) {
            /* the recorded plane is a w x h grid of its own, with the plane's (u, v) axes as
             * x and y */
            const int ua = st->axis == 0 ? 1 : 0, va = st->axis == 2 ? 1 : 2;
            p.nx = w;
            p.ny = h;
            p.nz = 1;
            p.n = w * h;
            p.axis = 2;
            p.index = 0;
            p.pml_x = g->pml_lo[ua] | (g->pml_hi[ua] << 16);
            p.pml_y = g->pml_lo[va] | (g->pml_hi[va] << 16);
            p.pml_z = 0;
            p.mat_fmt = 8u; /* the recording holds the plane's unpacked indices */
            bind = rec;
        }
    }
    wgpuQueueWriteBuffer(s->gpu->queue, s->params, 0, &p, sizeof p);
    const uint32_t zero[4] = {0u, 0u, has_cursor ? 1u : 0u, 0u};
    wgpuQueueWriteBuffer(s->gpu->queue, s->stats, 0, zero, sizeof zero);

    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(s->gpu->device, NULL);
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
    wgpuComputePassEncoderSetPipeline(pass, s->pipe);
    wgpuComputePassEncoderSetBindGroup(pass, 0, bind, 0, NULL);
    wgpuComputePassEncoderDispatchWorkgroups(pass, (w + 15u) / 16u, (h + 15u) / 16u, 1);
    wgpuComputePassEncoderEnd(pass);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(s->gpu->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuComputePassEncoderRelease(pass);
    wgpuCommandEncoderRelease(enc);
    if (rec) {
        wgpuBindGroupRelease(rec);
    }
    hem_readback_request(&s->stats_rb, s->gpu, s->stats, 0, 16, 0);
    s->valid = 1;
}

void hem_slice_prepare_draw(HemSlice *s, const float rect_ndc[4], int effects, int smooth,
                            int outlines) {
    QuadUniforms q;
    memcpy(q.rect, rect_ndc, sizeof q.rect);
    q.effects = effects ? 1.0f : 0.0f;
    q.smooth = smooth ? 1.0f : 0.0f;
    q.outlines = outlines ? 1.0f : 0.0f;
    q.pad = 0.0f;
    wgpuQueueWriteBuffer(s->gpu->queue, s->quad_ubo, 0, &q, sizeof q);
}

void hem_slice_draw(HemSlice *s, WGPURenderPassEncoder pass) {
    if (!s->valid || !s->quad_bind) {
        return;
    }
    wgpuRenderPassEncoderSetPipeline(pass, s->quad);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, s->quad_bind, 0, NULL);
    wgpuRenderPassEncoderDraw(pass, 6, 1, 0, 0);
}
