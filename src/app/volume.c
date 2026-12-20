#include "app/volume.h"

#include "hem/hem.h"

#include <math.h>
#include <string.h>

#include "embed/volume_wgsl.h"

#define VOL_COLOR WGPUTextureFormat_RGBA8Unorm

typedef struct BuildParams {
    uint32_t nx, ny, nz, n;
    uint32_t lo[4];
    uint32_t dim[4];
    uint32_t stride, comp, nsrc, excl;
    float inv_range, log_db;
    uint32_t pad0, pad1;
    uint32_t src[4][4];
} BuildParams;

typedef struct DrawParams {
    float inv_vp[16];
    float eye[4];
    float box_min[4];
    float box_max[4];
    float dim[4];
    float tf[4];
    float iso[4];
    float misc[4];
    float screen[4];
} DrawParams;

void hem_volume_budget(int quality, int interacting, float *max_steps, float *step_texels) {
    static const float steps[3] = {160.0f, 320.0f, 640.0f};
    static const float texels[3] = {1.0f, 0.6f, 0.35f};
    const int q = quality < 0 ? 0 : (quality > 2 ? 2 : quality);
    *max_steps = steps[q];
    *step_texels = texels[q];
    if (interacting) {
        /* half the work while the camera moves or the solver runs */
        *max_steps *= 0.5f;
        *step_texels *= 2.0f;
    }
}

int hem_volume_init(HemVolume *v, HemGpu *gpu) {
    memset(v, 0, sizeof *v);
    v->gpu = gpu;
    v->display_range = 1.0f;
    hem_readback_init(&v->stats_rb);
    WGPUShaderModule mod = hem_gpu_shader_module(gpu, "volume", hem_embed_volume_wgsl);
    if (!mod) {
        return -1;
    }
    WGPUComputePipelineDescriptor cpd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    cpd.label = hem_sv("volume-build");
    cpd.compute.module = mod;
    cpd.compute.entryPoint = hem_sv("build");
    v->build = wgpuDeviceCreateComputePipeline(gpu->device, &cpd);

    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    blend.color.operation = WGPUBlendOperation_Add;
    blend.color.srcFactor = WGPUBlendFactor_One;
    blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    blend.alpha.operation = WGPUBlendOperation_Add;
    blend.alpha.srcFactor = WGPUBlendFactor_One;
    blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = VOL_COLOR;
    target.blend = &blend;
    target.writeMask = WGPUColorWriteMask_All;
    WGPUFragmentState fs = WGPU_FRAGMENT_STATE_INIT;
    fs.module = mod;
    fs.entryPoint = hem_sv("fs_volume");
    fs.targetCount = 1;
    fs.targets = &target;
    WGPURenderPipelineDescriptor rpd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    rpd.label = hem_sv("volume-draw");
    rpd.vertex.module = mod;
    rpd.vertex.entryPoint = hem_sv("vs_full");
    rpd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    rpd.primitive.cullMode = WGPUCullMode_None;
    rpd.multisample.count = 1;
    rpd.multisample.mask = 0xFFFFFFFFu;
    rpd.fragment = &fs;
    v->draw = wgpuDeviceCreateRenderPipeline(gpu->device, &rpd);
    wgpuShaderModuleRelease(mod);
    if (!v->build || !v->draw) {
        HEM_FAIL("volume: pipeline creation failed");
        return -1;
    }

    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("volume-build-params");
    bd.size = sizeof(BuildParams);
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    v->build_ubo = wgpuDeviceCreateBuffer(gpu->device, &bd);
    bd.label = hem_sv("volume-draw-params");
    bd.size = sizeof(DrawParams);
    v->draw_ubo = wgpuDeviceCreateBuffer(gpu->device, &bd);
    bd.label = hem_sv("volume-stats");
    bd.size = 16;
    bd.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
    v->stats = wgpuDeviceCreateBuffer(gpu->device, &bd);

    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sd.magFilter = WGPUFilterMode_Linear;
    sd.minFilter = WGPUFilterMode_Linear;
    sd.addressModeU = WGPUAddressMode_ClampToEdge;
    sd.addressModeV = WGPUAddressMode_ClampToEdge;
    sd.addressModeW = WGPUAddressMode_ClampToEdge;
    v->sampler = wgpuDeviceCreateSampler(gpu->device, &sd);
    return v->build_ubo && v->draw_ubo && v->stats && v->sampler ? 0 : -1;
}

static void release_texture(HemVolume *v) {
    WGPUBindGroup *bgs[2] = {&v->bind_build, &v->bind_draw};
    for (int i = 0; i < 2; ++i) {
        if (*bgs[i]) {
            wgpuBindGroupRelease(*bgs[i]);
            *bgs[i] = NULL;
        }
    }
    if (v->view) {
        wgpuTextureViewRelease(v->view);
        v->view = NULL;
    }
    if (v->tex) {
        wgpuTextureRelease(v->tex);
        v->tex = NULL;
    }
    memset(v->tex_dim, 0, sizeof v->tex_dim);
    v->draw_depth = NULL;
    v->valid = 0;
}

void hem_volume_forget_targets(HemVolume *v) {
    if (!v) {
        return;
    }
    if (v->bind_draw) {
        wgpuBindGroupRelease(v->bind_draw);
        v->bind_draw = NULL;
    }
    v->draw_depth = NULL;
}

void hem_volume_destroy(HemVolume *v) {
    if (!v->gpu) {
        return;
    }
    release_texture(v);
    hem_readback_destroy(&v->stats_rb);
    if (v->build) {
        wgpuComputePipelineRelease(v->build);
    }
    if (v->draw) {
        wgpuRenderPipelineRelease(v->draw);
    }
    WGPUBuffer bs[3] = {v->build_ubo, v->draw_ubo, v->stats};
    for (int i = 0; i < 3; ++i) {
        if (bs[i]) {
            wgpuBufferRelease(bs[i]);
        }
    }
    if (v->sampler) {
        wgpuSamplerRelease(v->sampler);
    }
    memset(v, 0, sizeof *v);
}

static int ensure_texture(HemVolume *v, HemSim *sim) {
    const uint32_t *d = v->map.dim;
    if (!v->tex || v->tex_dim[0] != d[0] || v->tex_dim[1] != d[1] || v->tex_dim[2] != d[2]) {
        release_texture(v);
        WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
        td.label = hem_sv("volume-texture");
        td.usage = WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding;
        td.dimension = WGPUTextureDimension_3D;
        td.size.width = d[0];
        td.size.height = d[1];
        td.size.depthOrArrayLayers = d[2];
        td.format = WGPUTextureFormat_RGBA8Unorm;
        td.mipLevelCount = 1;
        td.sampleCount = 1;
        v->tex = wgpuDeviceCreateTexture(v->gpu->device, &td);
        if (!v->tex) {
            return -1;
        }
        WGPUTextureViewDescriptor vd = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        vd.dimension = WGPUTextureViewDimension_3D;
        vd.format = WGPUTextureFormat_RGBA8Unorm;
        vd.mipLevelCount = 1;
        vd.arrayLayerCount = 1;
        v->view = wgpuTextureCreateView(v->tex, &vd);
        if (!v->view) {
            return -1;
        }
        memcpy(v->tex_dim, d, sizeof v->tex_dim);
    }
    if (v->bind_build && v->build_generation == sim->generation) {
        return 0;
    }
    if (v->bind_build) {
        wgpuBindGroupRelease(v->bind_build);
        v->bind_build = NULL;
    }
    WGPUBindGroupLayout layout = wgpuComputePipelineGetBindGroupLayout(v->build, 0);
    WGPUBindGroupEntry e[5];
    for (int i = 0; i < 5; ++i) {
        WGPUBindGroupEntry z = WGPU_BIND_GROUP_ENTRY_INIT;
        e[i] = z;
        e[i].binding = (uint32_t)i;
    }
    e[0].buffer = v->build_ubo;
    e[0].size = sizeof(BuildParams);
    e[1].buffer = sim->solver.E;
    e[1].size = wgpuBufferGetSize(sim->solver.E);
    e[2].buffer = sim->solver.H;
    e[2].size = wgpuBufferGetSize(sim->solver.H);
    e[3].textureView = v->view;
    e[4].buffer = v->stats;
    e[4].size = 16;
    WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bgd.layout = layout;
    bgd.entryCount = 5;
    bgd.entries = e;
    v->bind_build = wgpuDeviceCreateBindGroup(v->gpu->device, &bgd);
    wgpuBindGroupLayoutRelease(layout);
    v->build_generation = sim->generation;
    return v->bind_build ? 0 : -1;
}

static uint64_t mix_key(uint64_t h, uint64_t x) {
    h ^= x + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h;
}

void hem_volume_update(HemVolume *v, HemSim *sim, const HemSliceSettings *st,
                       const HemVolumeSettings *vs) {
    uint32_t stats[4];
    if (hem_readback_poll(&v->stats_rb, stats) == 16) {
        float mx;
        memcpy(&mx, &stats[0], sizeof mx);
        v->vol_max = mx;
    }
    if (!sim->has_solver || !vs || vs->mode == HEM_VOLUME_OFF) {
        v->valid = 0;
        return;
    }
    const HemFdtdSetup *g = &sim->setup;
    const uint32_t n[3] = {g->nx, g->ny, g->nz};
    HemVolumeMap map;
    if (hem_volume_map(n, g->pml_lo, g->pml_hi, st->show_pml, HEM_VOLUME_MAX_AXIS,
                       HEM_VOLUME_MAX_TOTAL, &map) != 0) {
        v->valid = 0;
        return;
    }
    v->map = map;
    if (ensure_texture(v, sim) != 0) {
        v->valid = 0;
        return;
    }
    const double d[3] = {g->dx, g->dy, g->dz};
    for (int a = 0; a < 3; ++a) {
        v->box_min[a] = g->origin[a] + (double)hem_volume_node(&map, a, 0) * d[a];
        v->box_max[a] = g->origin[a] + (double)hem_volume_node(&map, a, map.dim[a] - 1u) * d[a];
        if (map.dim[a] < 2u) {
            /* a single layer of texels (a 2-D scene): one cell thick */
            v->box_min[a] -= 0.5 * d[a];
            v->box_max[a] += 0.5 * d[a];
        }
    }

    /* range: as the slice's, but measured over the volume */
    float range;
    if (st->auto_range) {
        const float m = isfinite(v->vol_max) && v->vol_max > 0.0f ? v->vol_max : v->display_range;
        range = m > v->display_range ? m : 0.97f * v->display_range + 0.03f * m;
        if (range < 1e-30f) {
            range = 1e-30f;
        }
    } else {
        range = st->range > 0.0f ? st->range : 1.0f;
    }
    v->is_signed = st->component < HEM_SLICE_ABS_E;
    int cmap = st->colormap;
    if (cmap == HEM_CMAP_AUTO) {
        cmap = v->is_signed ? HEM_CMAP_DIVERGING : HEM_CMAP_VIRIDIS;
    }
    v->cmap = cmap == HEM_CMAP_NIGHT       ? 0
              : cmap == HEM_CMAP_DIVERGING ? 1
              : cmap == HEM_CMAP_CIVIDIS   ? 3
                                           : 2;
    v->log_db = st->log_scale ? st->log_db : 0.0f;

    /* rebuild only when the field or the mapping changed (the range to about 1 %) */
    uint64_t key = 1469598103934665603ull;
    key = mix_key(key, sim->generation);
    key = mix_key(key, hem_sim_step_index(sim));
    key = mix_key(key, (uint64_t)st->component);
    key = mix_key(key, (uint64_t)st->show_pml);
    key = mix_key(key, (uint64_t)(int64_t)lroundf(v->log_db * 10.0f));
    key = mix_key(key, (uint64_t)(int64_t)lround(log((double)range) * 100.0));
    key = mix_key(key, ((uint64_t)map.dim[0] << 40) ^ ((uint64_t)map.dim[1] << 20) ^ map.dim[2]);
    if (v->valid && key == v->built_key) {
        return;
    }
    v->display_range = range;

    BuildParams p;
    memset(&p, 0, sizeof p);
    p.nx = g->nx;
    p.ny = g->ny;
    p.nz = g->nz;
    p.n = (uint32_t)g->n;
    for (int a = 0; a < 3; ++a) {
        p.lo[a] = map.lo[a];
        p.dim[a] = map.dim[a];
    }
    p.stride = map.stride[0];
    p.comp = (uint32_t)st->component;
    p.inv_range = 1.0f / range;
    p.log_db = v->log_db;
    /* a source's own cell dominates the maximum: keep it out of the auto range */
    p.excl = 4;
    for (int i = 0; i < sim->scene.n_sources && p.nsrc < 4; ++i) {
        uint32_t ijk[3];
        hem_fdtd_node_for(g, sim->scene.sources[i].component, sim->scene.sources[i].position, ijk);
        memcpy(p.src[p.nsrc], ijk, sizeof ijk);
        p.nsrc++;
    }
    wgpuQueueWriteBuffer(v->gpu->queue, v->build_ubo, 0, &p, sizeof p);
    const uint32_t zero[4] = {0u, 0u, 0u, 0u};
    wgpuQueueWriteBuffer(v->gpu->queue, v->stats, 0, zero, sizeof zero);

    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(v->gpu->device, NULL);
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
    wgpuComputePassEncoderSetPipeline(pass, v->build);
    wgpuComputePassEncoderSetBindGroup(pass, 0, v->bind_build, 0, NULL);
    wgpuComputePassEncoderDispatchWorkgroups(pass, (map.dim[0] + 3u) / 4u, (map.dim[1] + 3u) / 4u,
                                             (map.dim[2] + 3u) / 4u);
    wgpuComputePassEncoderEnd(pass);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(v->gpu->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuComputePassEncoderRelease(pass);
    wgpuCommandEncoderRelease(enc);
    hem_readback_request(&v->stats_rb, v->gpu, v->stats, 0, 16, 0);
    v->built_key = key;
    v->valid = 1;
}

void hem_volume_encode(HemVolume *v, WGPUCommandEncoder enc, WGPUTextureView color,
                       WGPUTextureView depth_ms, uint32_t w, uint32_t h, const float inv_vp[16],
                       const double eye[3], int ortho, const HemVolumeSettings *vs,
                       int interacting) {
    if (!v->valid || !vs || vs->mode == HEM_VOLUME_OFF || !color || !depth_ms || w < 2 || h < 2) {
        return;
    }
    if (!v->bind_draw || v->draw_depth != depth_ms) {
        if (v->bind_draw) {
            wgpuBindGroupRelease(v->bind_draw);
            v->bind_draw = NULL;
        }
        WGPUBindGroupLayout layout = wgpuRenderPipelineGetBindGroupLayout(v->draw, 0);
        WGPUBindGroupEntry e[4];
        for (int i = 0; i < 4; ++i) {
            WGPUBindGroupEntry z = WGPU_BIND_GROUP_ENTRY_INIT;
            e[i] = z;
            e[i].binding = (uint32_t)(5 + i);
        }
        e[0].buffer = v->draw_ubo;
        e[0].size = sizeof(DrawParams);
        e[1].textureView = v->view;
        e[2].sampler = v->sampler;
        e[3].textureView = depth_ms;
        WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        bgd.layout = layout;
        bgd.entryCount = 4;
        bgd.entries = e;
        v->bind_draw = wgpuDeviceCreateBindGroup(v->gpu->device, &bgd);
        wgpuBindGroupLayoutRelease(layout);
        v->draw_depth = depth_ms;
        if (!v->bind_draw) {
            return;
        }
    }

    DrawParams P;
    memset(&P, 0, sizeof P);
    memcpy(P.inv_vp, inv_vp, sizeof P.inv_vp);
    for (int a = 0; a < 3; ++a) {
        P.eye[a] = (float)eye[a];
        P.eye[3] = ortho ? 1.0f : 0.0f; /* shaders/volume.wgsl: parallel rays */
        P.box_min[a] = (float)v->box_min[a];
        P.box_max[a] = (float)v->box_max[a];
        P.dim[a] = (float)v->map.dim[a];
    }
    float max_steps, step_texels;
    hem_volume_budget(vs->quality, interacting, &max_steps, &step_texels);
    P.dim[3] = step_texels;
    P.tf[0] = vs->threshold;
    P.tf[1] = vs->opacity;
    P.tf[2] = max_steps;
    P.tf[3] = (float)vs->mode;
    P.iso[0] = hem_volume_iso_level(vs->iso_db, v->log_db);
    P.iso[1] = vs->two_levels ? hem_volume_iso_level(vs->iso2_db, v->log_db) : 0.0f;
    P.iso[2] = vs->mode == HEM_VOLUME_BOTH ? 0.55f : 0.85f;
    P.iso[3] = 0.35f;
    P.misc[0] = (float)v->cmap;
    P.misc[1] = v->is_signed ? 1.0f : 0.0f;
    P.misc[2] = (float)(v->frame++ & 0xFFFFu);
    P.misc[3] = 1.0f;
    P.screen[0] = (float)w;
    P.screen[1] = (float)h;
    wgpuQueueWriteBuffer(v->gpu->queue, v->draw_ubo, 0, &P, sizeof P);

    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = color;
    ca.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    ca.loadOp = WGPULoadOp_Load;
    ca.storeOp = WGPUStoreOp_Store;
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.label = hem_sv("volume");
    rp.colorAttachmentCount = 1;
    rp.colorAttachments = &ca;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    wgpuRenderPassEncoderSetPipeline(pass, v->draw);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, v->bind_draw, 0, NULL);
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}
