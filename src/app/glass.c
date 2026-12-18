#include "app/glass.h"

#include "app/glass_region.h"
#include "app/glass_tint.h"
#include "app/theme.h"
#include "app/ui_drawdata.h"
#include "hem/hem.h"

#include <math.h>
#include <string.h>

#include "embed/glass_wgsl.h"

/* ------------------------------------------------------------------ the UI side */

static int g_solid, g_reduce_motion;
static float g_solidness;

static int g_bend = 1;

void hem_ui_set_bend(int on) {
    g_bend = on != 0;
}

int hem_ui_bend(void) {
    return g_bend;
}

void hem_ui_set_glass_solidness(float s) {
    g_solidness = s < 0.0f ? 0.0f : (s > 1.0f ? 1.0f : s);
}

float hem_ui_glass_solidness(void) {
    return g_solidness;
}
static HemGlassLayer *g_rec;
static int *g_rec_n;

void hem_ui_set_display(int glass_solid, int reduce_motion) {
    g_solid = glass_solid != 0;
    g_reduce_motion = reduce_motion != 0;
}

int hem_ui_glass_solid(void) {
    return g_solid;
}

int hem_ui_reduce_motion(void) {
    return g_reduce_motion;
}

/* nk_convert reaches the glass request: note how many indices come before it */
static void record(void *canvas, short x, short y, unsigned short w, unsigned short h,
                   nk_handle data) {
    if (!g_rec || !g_rec_n || *g_rec_n >= HEM_GLASS_MAX) {
        return;
    }
    const struct nk_draw_list *list = (const struct nk_draw_list *)canvas;
    HemGlassLayer *l = &g_rec[(*g_rec_n)++];
    l->x = (float)x;
    l->y = (float)y;
    l->w = (float)w;
    l->h = (float)h;
    l->flags = data.id & 0xFF;
    l->radius = (float)(data.id >> 8) / 4.0f;
    l->elem = list->element_count;
}

void hem_ui_glass(struct nk_command_buffer *cv, struct nk_rect r, float radius, int flags) {
    if (!cv || r.w <= 0.0f || r.h <= 0.0f) {
        return;
    }
    /* whole px, as Nuklear keeps a rectangle's rounding, so the glass and the shapes drawn on
     * it have the same corners */
    const int q = (int)floorf(fminf(fmaxf(radius, 0.0f), hem_ui_radius_cap())) * 4;
    nk_push_custom(cv, r, record, nk_handle_id((q << 8) | (flags & 0xFF)));
}

void hem_glass_record_begin(HemGlassLayer *out, int *n) {
    g_rec = out;
    g_rec_n = n;
    *n = 0;
}

void hem_glass_record_end(void) {
    g_rec = NULL;
    g_rec_n = NULL;
}

/* ------------------------------------------------------------------ the GPU side */

/* one uniform slot (shaders/glass.wgsl, struct U) */
typedef struct GlassU {
    float a[4], b[4], c[4], d[4], e[4], f[4], g[4], h[4], i[4];
} GlassU;

#define SLOT          256u
#define SLOTS         (1 + 3 * HEM_GLASS_MAX)
#define SLOT_GLASS(i) (1u + 3u * (uint32_t)(i))
#define SLOT_H(i)     (2u + 3u * (uint32_t)(i))
#define SLOT_V(i)     (3u + 3u * (uint32_t)(i))

static WGPURenderPipeline make_pipeline_f(HemGlass *g, WGPUShaderModule mod,
                                          WGPUPipelineLayout layout, const char *vs, const char *fs,
                                          int blend_on, WGPUTextureFormat fmt) {
    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    blend.color.operation = WGPUBlendOperation_Add;
    blend.color.srcFactor = WGPUBlendFactor_SrcAlpha;
    blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    blend.alpha.operation = WGPUBlendOperation_Add;
    blend.alpha.srcFactor = WGPUBlendFactor_One;
    blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = fmt;
    target.blend = blend_on ? &blend : NULL;
    target.writeMask = WGPUColorWriteMask_All;
    WGPUFragmentState fst = WGPU_FRAGMENT_STATE_INIT;
    fst.module = mod;
    fst.entryPoint = hem_sv(fs);
    fst.targetCount = 1;
    fst.targets = &target;
    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.label = hem_sv(fs);
    pd.layout = layout;
    pd.vertex.module = mod;
    pd.vertex.entryPoint = hem_sv(vs);
    pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    pd.primitive.cullMode = WGPUCullMode_None;
    pd.multisample.count = 1;
    pd.multisample.mask = 0xFFFFFFFFu;
    pd.fragment = &fst;
    return wgpuDeviceCreateRenderPipeline(g->gpu->device, &pd);
}

static WGPURenderPipeline make_pipeline(HemGlass *g, WGPUShaderModule mod,
                                        WGPUPipelineLayout layout, const char *vs, const char *fs,
                                        int blend_on) {
    return make_pipeline_f(g, mod, layout, vs, fs, blend_on, g->format);
}

int hem_glass_init(HemGlass *g, HemGpu *gpu, WGPUTextureFormat format) {
    memset(g, 0, sizeof *g);
    g->gpu = gpu;
    g->format = format;
    WGPUShaderModule mod = hem_gpu_shader_module(gpu, "glass", hem_embed_glass_wgsl);
    if (!mod) {
        return -1;
    }
    WGPUBindGroupLayoutEntry le[3];
    for (int i = 0; i < 3; ++i) {
        WGPUBindGroupLayoutEntry x = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        x.binding = (uint32_t)i;
        x.visibility = WGPUShaderStage_Fragment | (i == 0 ? WGPUShaderStage_Vertex : 0);
        le[i] = x;
    }
    le[0].buffer.type = WGPUBufferBindingType_Uniform;
    le[0].buffer.hasDynamicOffset = 1;
    le[0].buffer.minBindingSize = sizeof(GlassU);
    le[1].texture.sampleType = WGPUTextureSampleType_Float;
    le[1].texture.viewDimension = WGPUTextureViewDimension_2D;
    le[2].sampler.type = WGPUSamplerBindingType_Filtering;
    WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    ld.label = hem_sv("glass");
    ld.entryCount = 3;
    ld.entries = le;
    g->layout = wgpuDeviceCreateBindGroupLayout(gpu->device, &ld);
    WGPUPipelineLayoutDescriptor pl = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pl.label = hem_sv("glass");
    pl.bindGroupLayoutCount = 1;
    pl.bindGroupLayouts = &g->layout;
    WGPUPipelineLayout layout = g->layout ? wgpuDeviceCreatePipelineLayout(gpu->device, &pl) : NULL;
    /* group 1: the containers' tints, read by the measure and glass passes */
    WGPUBindGroupLayoutEntry te = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    te.binding = 0;
    te.visibility = WGPUShaderStage_Fragment;
    te.texture.sampleType = WGPUTextureSampleType_Float;
    te.texture.viewDimension = WGPUTextureViewDimension_2D;
    WGPUBindGroupLayoutDescriptor tld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    tld.label = hem_sv("glass-tints");
    tld.entryCount = 1;
    tld.entries = &te;
    g->tint_layout = wgpuDeviceCreateBindGroupLayout(gpu->device, &tld);
    WGPUBindGroupLayout both[2] = {g->layout, g->tint_layout};
    WGPUPipelineLayoutDescriptor pl2 = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pl2.label = hem_sv("glass-tinted");
    pl2.bindGroupLayoutCount = 2;
    pl2.bindGroupLayouts = both;
    WGPUPipelineLayout layout2 =
        g->layout && g->tint_layout ? wgpuDeviceCreatePipelineLayout(gpu->device, &pl2) : NULL;
    if (layout && layout2) {
        g->down = make_pipeline(g, mod, layout, "vs_full", "fs_down", 0);
        g->blur_pass = make_pipeline(g, mod, layout, "vs_full", "fs_blur", 0);
        g->blit = make_pipeline(g, mod, layout, "vs_full", "fs_blit", 0);
        g->glass = make_pipeline(g, mod, layout2, "vs_glass", "fs_glass", 1);
        g->measure = make_pipeline_f(g, mod, layout2, "vs_full", "fs_measure", 0,
                                     WGPUTextureFormat_RGBA8Unorm);
    }
    if (layout) {
        wgpuPipelineLayoutRelease(layout);
    }
    if (layout2) {
        wgpuPipelineLayoutRelease(layout2);
    }
    for (int k = 0; k < 2 && g->tint_layout; ++k) {
        WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
        td.label = hem_sv("glass-tints");
        td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
        td.dimension = WGPUTextureDimension_2D;
        td.size.width = HEM_GLASS_MAX;
        td.size.height = 1;
        td.size.depthOrArrayLayers = 1;
        td.format = WGPUTextureFormat_RGBA8Unorm;
        td.mipLevelCount = 1;
        td.sampleCount = 1;
        g->tint_tex[k] = wgpuDeviceCreateTexture(gpu->device, &td);
        g->tint_view[k] = g->tint_tex[k] ? wgpuTextureCreateView(g->tint_tex[k], NULL) : NULL;
        WGPUBindGroupEntry be = WGPU_BIND_GROUP_ENTRY_INIT;
        be.binding = 0;
        be.textureView = g->tint_view[k];
        WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        bgd.layout = g->tint_layout;
        bgd.entryCount = 1;
        bgd.entries = &be;
        g->tint_bind[k] = g->tint_view[k] ? wgpuDeviceCreateBindGroup(gpu->device, &bgd) : NULL;
    }
    wgpuShaderModuleRelease(mod);

    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sd.magFilter = WGPUFilterMode_Linear;
    sd.minFilter = WGPUFilterMode_Linear;
    sd.addressModeU = WGPUAddressMode_ClampToEdge;
    sd.addressModeV = WGPUAddressMode_ClampToEdge;
    g->sampler = wgpuDeviceCreateSampler(gpu->device, &sd);

    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("glass-uniforms");
    bd.size = (uint64_t)SLOTS * SLOT;
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    g->uniforms = wgpuDeviceCreateBuffer(gpu->device, &bd);
    if (!g->layout || !g->down || !g->blur_pass || !g->blit || !g->glass || !g->sampler ||
        !g->uniforms || !g->measure || !g->tint_bind[0] || !g->tint_bind[1]) {
        HEM_FAIL("glass: pipeline creation failed");
        return -1;
    }
    return 0;
}

static void release_textures(HemGlass *g) {
    if (g->frame_bind) {
        wgpuBindGroupRelease(g->frame_bind);
    }
    if (g->frame_view) {
        wgpuTextureViewRelease(g->frame_view);
    }
    if (g->frame) {
        wgpuTextureRelease(g->frame);
    }
    for (int k = 0; k < HEM_GLASS_LEVELS; ++k) {
        if (g->level_bind[k]) {
            wgpuBindGroupRelease(g->level_bind[k]);
        }
        if (g->temp_bind[k]) {
            wgpuBindGroupRelease(g->temp_bind[k]);
        }
        if (g->level_view[k]) {
            wgpuTextureViewRelease(g->level_view[k]);
        }
        if (g->temp_view[k]) {
            wgpuTextureViewRelease(g->temp_view[k]);
        }
        if (g->level[k]) {
            wgpuTextureRelease(g->level[k]);
        }
        if (g->temp[k]) {
            wgpuTextureRelease(g->temp[k]);
        }
    }
    g->frame_bind = NULL;
    g->frame_view = NULL;
    g->frame = NULL;
    memset(g->level, 0, sizeof g->level);
    memset(g->temp, 0, sizeof g->temp);
    memset(g->level_view, 0, sizeof g->level_view);
    memset(g->temp_view, 0, sizeof g->temp_view);
    memset(g->level_bind, 0, sizeof g->level_bind);
    memset(g->temp_bind, 0, sizeof g->temp_bind);
    g->w = g->h = 0;
}

void hem_glass_destroy(HemGlass *g) {
    if (!g->gpu) {
        return;
    }
    release_textures(g);
    if (g->uniforms) {
        wgpuBufferRelease(g->uniforms);
    }
    if (g->sampler) {
        wgpuSamplerRelease(g->sampler);
    }
    WGPURenderPipeline p[5] = {g->down, g->blur_pass, g->blit, g->glass, g->measure};
    for (int i = 0; i < 5; ++i) {
        if (p[i]) {
            wgpuRenderPipelineRelease(p[i]);
        }
    }
    for (int k = 0; k < 2; ++k) {
        if (g->tint_bind[k]) {
            wgpuBindGroupRelease(g->tint_bind[k]);
        }
        if (g->tint_view[k]) {
            wgpuTextureViewRelease(g->tint_view[k]);
        }
        if (g->tint_tex[k]) {
            wgpuTextureRelease(g->tint_tex[k]);
        }
    }
    if (g->tint_layout) {
        wgpuBindGroupLayoutRelease(g->tint_layout);
    }
    if (g->layout) {
        wgpuBindGroupLayoutRelease(g->layout);
    }
    memset(g, 0, sizeof *g);
}

static WGPUTexture make_texture(HemGlass *g, uint32_t w, uint32_t h, const char *label,
                                WGPUTextureView *view, WGPUBindGroup *bind) {
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.label = hem_sv(label);
    td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
    td.dimension = WGPUTextureDimension_2D;
    td.size.width = w;
    td.size.height = h;
    td.size.depthOrArrayLayers = 1;
    td.format = g->format;
    td.mipLevelCount = 1;
    td.sampleCount = 1;
    WGPUTexture t = wgpuDeviceCreateTexture(g->gpu->device, &td);
    *view = t ? wgpuTextureCreateView(t, NULL) : NULL;
    WGPUBindGroupEntry e[3];
    for (int i = 0; i < 3; ++i) {
        WGPUBindGroupEntry z = WGPU_BIND_GROUP_ENTRY_INIT;
        e[i] = z;
        e[i].binding = (uint32_t)i;
    }
    e[0].buffer = g->uniforms;
    e[0].size = sizeof(GlassU);
    e[1].textureView = *view;
    e[2].sampler = g->sampler;
    WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bgd.layout = g->layout;
    bgd.entryCount = 3;
    bgd.entries = e;
    *bind = *view ? wgpuDeviceCreateBindGroup(g->gpu->device, &bgd) : NULL;
    return t;
}

static void ensure_textures(HemGlass *g, uint32_t w, uint32_t h) {
    if (g->frame && g->w == w && g->h == h) {
        return;
    }
    release_textures(g);
    g->frame = make_texture(g, w, h, "glass-frame", &g->frame_view, &g->frame_bind);
    for (int k = 0; k < HEM_GLASS_LEVELS; ++k) {
        const uint32_t lw = w >> (k + 1), lh = h >> (k + 1);
        g->lw[k] = lw ? lw : 1;
        g->lh[k] = lh ? lh : 1;
        g->level[k] = make_texture(g, g->lw[k], g->lh[k], "glass-level", &g->level_view[k],
                                   &g->level_bind[k]);
        g->temp[k] =
            make_texture(g, g->lw[k], g->lh[k], "glass-temp", &g->temp_view[k], &g->temp_bind[k]);
    }
    g->w = w;
    g->h = h;
}

static int overlaps(const HemGlassLayer *l, const float live[4]) {
    return live && live[2] > 0.0f && live[3] > 0.0f && l->x < live[0] + live[2] &&
           l->x + l->w > live[0] && l->y < live[1] + live[3] && l->y + l->h > live[1];
}

static void set4(float v[4], float a, float b, float c, float d) {
    v[0] = a;
    v[1] = b;
    v[2] = c;
    v[3] = d;
}

int hem_glass_prepare(HemGlass *g, const HemGlassLayer *layers, int n, uint32_t fb_w, uint32_t fb_h,
                      const float live[4], float scale, int solid, int reduce_motion, float dt,
                      float solidness) {
    g->n = 0;
    g->any_blur = 0;
    g->tint_cleared = 0;
    if (!g->gpu || !g->uniforms || n <= 0 || fb_w == 0 || fb_h == 0) {
        return 0;
    }
    ensure_textures(g, fb_w, fb_h);
    if (!g->frame_bind || !g->level_bind[HEM_GLASS_LEVELS - 1] ||
        !g->temp_bind[HEM_GLASS_LEVELS - 1]) {
        return 0;
    }
    g->n = n > HEM_GLASS_MAX ? HEM_GLASS_MAX : n;
    g->tint_cur ^= 1; /* last frame's tints are read, this frame's written */
    /* toward a lighter tint over about 150 ms (95 % in 3 time constants of 50 ms); a darker
     * one is taken at once; under Reduce Motion every change is at once */
    const float ease = reduce_motion ? 1.0f : 1.0f - expf(-(dt > 0.0f ? dt : 0.016f) / 0.05f);
    const float grey = (float)hem_glass_grey_max();
    const int srgb = g->format == WGPUTextureFormat_BGRA8UnormSrgb ||
                     g->format == WGPUTextureFormat_RGBA8UnormSrgb;
    static const float sh1[5] = HEM_UI_SHADOW_1, sh2[5] = HEM_UI_SHADOW_2;
    const float solid_rgb[3] = {(float)hem_theme_channel(HEM_COL_RAISED, 16),
                                (float)hem_theme_channel(HEM_COL_RAISED, 8),
                                (float)hem_theme_channel(HEM_COL_RAISED, 0)};
    for (int i = 0; i < g->n; ++i) {
        const HemGlassLayer *l = &layers[i];
        const int moving = overlaps(l, live);
        /* rule (e): the stronger blur and no bend over the live view; rule (c): no bend
         * under Reduce Motion */
        const float blur_px = (moving ? HEM_UI_GLASS_BLUR_LIVE : HEM_UI_GLASS_BLUR_STATIC) * scale;
        const float bend = moving || reduce_motion || !g_bend ? 0.0f : HEM_UI_GLASS_BEND_PX * scale;
        g->blur[i] = !solid;
        g->any_blur |= g->blur[i];
        /* the blur level: halve until sigma is at most 6 texels */
        int level = 0;
        while (level < HEM_GLASS_LEVELS - 1 && blur_px / (float)(2 << level) > 6.0f) {
            ++level;
        }
        g->level_of[i] = level;
        const float sigma = blur_px / (float)(2 << level);
        const float taps = ceilf(3.0f * sigma);
        g->taps[i] = (int)taps;
        g->sigma[i] = sigma;
        set4(g->rect[i], l->x, l->y, l->w, l->h);
        hem_glass_regions(g->rect[i], g->w, g->h, g->lw, g->lh, level, g->taps[i], &g->reg[i]);

        GlassU u;
        memset(&u, 0, sizeof u);
        set4(u.a, l->x, l->y, l->w, l->h);
        set4(u.b, (float)fb_w, (float)fb_h, l->radius, solid ? 1.0f : 0.0f);
        set4(u.c, HEM_UI_GLASS_TINT, HEM_UI_GLASS_FILL, HEM_UI_GLASS_BEND_W * scale, bend);
        set4(u.d, solid_rgb[0], solid_rgb[1], solid_rgb[2], srgb ? 1.0f : 0.0f);
        const int shadow = (l->flags & HEM_GLASS_SHADOW) != 0;
        set4(u.e, sh1[1] * scale, sh1[2] * scale, sh1[3] * scale, sh1[4]);
        set4(u.f, sh2[1] * scale, sh2[2] * scale, sh2[3] * scale, sh2[4]);
        /* the shadow's reach: its offset and 1.5 blur radii (token-lint: ok: a factor) */
        const float margin = shadow ? (sh1[1] + 1.5f * sh1[2]) * scale : 1.0f;
        g->margin[i] = margin;
        set4(u.g, shadow ? 1.0f : 0.0f, margin, ease, solidness);
        set4(u.h, (float)g->lw[level], (float)g->lh[level], (float)(2 << level), (float)i);
        set4(u.i, grey, HEM_UI_GLASS_TINT_MIN, HEM_UI_GLASS_TINT, 0.0f);
        wgpuQueueWriteBuffer(g->gpu->queue, g->uniforms, (uint64_t)SLOT_GLASS(i) * SLOT, &u,
                             sizeof u);

        GlassU h;
        memset(&h, 0, sizeof h);
        set4(h.a, 1.0f / (float)g->lw[level], 0.0f, sigma, taps);
        wgpuQueueWriteBuffer(g->gpu->queue, g->uniforms, (uint64_t)SLOT_H(i) * SLOT, &h, sizeof h);
        set4(h.a, 0.0f, 1.0f / (float)g->lh[level], sigma, taps);
        wgpuQueueWriteBuffer(g->gpu->queue, g->uniforms, (uint64_t)SLOT_V(i) * SLOT, &h, sizeof h);
    }
    return g->any_blur;
}

WGPUTextureView hem_glass_frame_view(const HemGlass *g) {
    return g->frame_view;
}

/* one pass over `target`: the whole of it (cleared first), or only the texels of `r` (the
 * rest is left as it is, and nothing reads it) */
static void full_pass(HemGlass *g, WGPUCommandEncoder enc, WGPUTextureView target,
                      WGPURenderPipeline pipe, WGPUBindGroup bind, uint32_t slot,
                      const HemGlassRect *r) {
    (void)g; /* every pass of one glass, for the reader */
    if (r && (r->w == 0 || r->h == 0)) {
        return;
    }
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = target;
    ca.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    ca.loadOp = r ? WGPULoadOp_Load : WGPULoadOp_Clear;
    ca.storeOp = WGPUStoreOp_Store;
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.colorAttachmentCount = 1;
    rp.colorAttachments = &ca;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    const uint32_t off = slot * SLOT;
    if (r) {
        wgpuRenderPassEncoderSetScissorRect(pass, r->x, r->y, r->w, r->h);
    }
    wgpuRenderPassEncoderSetPipeline(pass, pipe);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, bind, 1, &off);
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}

void hem_glass_blur(HemGlass *g, WGPUCommandEncoder enc, int i) {
    if (i < 0 || i >= g->n || !g->blur[i]) {
        return;
    }
    const int level = g->level_of[i];
    /* only the texels the layer reaches, at every pass: on a software rasterizer a pass costs
     * its texels, and the whole frame at every level for every layer was most of a frame */
    const HemGlassRegions reg = g->reg[i];
    if (reg.final.w == 0) {
        return; /* off the frame */
    }
    /* the frame halved, and halved again, down to the layer's level */
    const int part = !g->whole;
    full_pass(g, enc, g->level_view[0], g->down, g->frame_bind, 0, part ? &reg.down[0] : NULL);
    for (int k = 1; k <= level; ++k) {
        full_pass(g, enc, g->level_view[k], g->down, g->level_bind[k - 1], 0,
                  part ? &reg.down[k] : NULL);
    }
    /* the Gaussian, across then down */
    full_pass(g, enc, g->temp_view[level], g->blur_pass, g->level_bind[level], SLOT_H(i),
              part ? &reg.across : NULL);
    full_pass(g, enc, g->level_view[level], g->blur_pass, g->temp_bind[level], SLOT_V(i),
              part ? &reg.final : NULL);
    /* the brightest backdrop under the container, and its tint, into its texel */
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = g->tint_view[g->tint_cur];
    ca.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    ca.loadOp = g->tint_cleared ? WGPULoadOp_Load : WGPULoadOp_Clear;
    ca.storeOp = WGPUStoreOp_Store;
    g->tint_cleared = 1;
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.colorAttachmentCount = 1;
    rp.colorAttachments = &ca;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    const uint32_t off = SLOT_GLASS(i) * SLOT;
    wgpuRenderPassEncoderSetViewport(pass, (float)i, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f);
    wgpuRenderPassEncoderSetPipeline(pass, g->measure);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, g->level_bind[level], 1, &off);
    wgpuRenderPassEncoderSetBindGroup(pass, 1, g->tint_bind[g->tint_cur ^ 1], 0, NULL);
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}

/* a pass over `target` drawn once for each of the layers in `idx` that `pick` takes, each over
 * its own texels: what full_pass() draws for each, in one pass (the same texels, as the passes
 * do not read what they write) */
typedef struct GroupDraw {
    WGPUBindGroup bind;
    uint32_t slot;
    HemGlassRect r;
} GroupDraw;

static void group_pass(HemGlass *g, WGPUCommandEncoder enc, WGPUTextureView target,
                       WGPURenderPipeline pipe, const GroupDraw *d, int n) {
    int any = 0;
    for (int k = 0; k < n; ++k) {
        any |= d[k].r.w > 0 && d[k].r.h > 0;
    }
    if (!any) {
        return;
    }
    (void)g;
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = target;
    ca.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    ca.loadOp = WGPULoadOp_Load;
    ca.storeOp = WGPUStoreOp_Store;
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.colorAttachmentCount = 1;
    rp.colorAttachments = &ca;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    wgpuRenderPassEncoderSetPipeline(pass, pipe);
    for (int k = 0; k < n; ++k) {
        if (d[k].r.w == 0 || d[k].r.h == 0) {
            continue;
        }
        const uint32_t off = d[k].slot * SLOT;
        wgpuRenderPassEncoderSetScissorRect(pass, d[k].r.x, d[k].r.y, d[k].r.w, d[k].r.h);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, d[k].bind, 1, &off);
        wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    }
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}

void hem_glass_blur_group(HemGlass *g, WGPUCommandEncoder enc, int first, int count) {
    int idx[HEM_GLASS_MAX], n = 0, top = -1;
    for (int i = first; i < first + count && i < g->n; ++i) {
        if (i >= 0 && g->blur[i] && g->reg[i].final.w > 0) {
            idx[n++] = i;
            top = g->level_of[i] > top ? g->level_of[i] : top;
        }
    }
    if (n == 0) {
        return;
    }
    if (g->whole || n == 1) {
        for (int k = 0; k < n; ++k) { /* --glass-whole and --glass-check: one at a time */
            hem_glass_blur(g, enc, idx[k]);
        }
        return;
    }
    GroupDraw d[HEM_GLASS_MAX];
    /* the halvings, level by level: every layer that goes down to the level, over its texels
     * (where two layers' texels meet they are the same numbers, from the same frame) */
    for (int lv = 0; lv <= top; ++lv) {
        int m = 0;
        for (int k = 0; k < n; ++k) {
            if (g->level_of[idx[k]] >= lv) {
                d[m].bind = lv ? g->level_bind[lv - 1] : g->frame_bind;
                d[m].slot = 0;
                d[m].r = g->reg[idx[k]].down[lv];
                ++m;
            }
        }
        group_pass(g, enc, g->level_view[lv], g->down, d, m);
    }
    /* the Gaussian across at each level, then down: every halving is read before a second
     * pass writes its level */
    for (int pass_v = 0; pass_v < 2; ++pass_v) {
        for (int lv = 0; lv <= top; ++lv) {
            int m = 0;
            for (int k = 0; k < n; ++k) {
                const int i = idx[k];
                if (g->level_of[i] == lv) {
                    d[m].bind = pass_v ? g->temp_bind[lv] : g->level_bind[lv];
                    d[m].slot = pass_v ? SLOT_V(i) : SLOT_H(i);
                    d[m].r = pass_v ? g->reg[i].final : g->reg[i].across;
                    ++m;
                }
            }
            group_pass(g, enc, pass_v ? g->level_view[lv] : g->temp_view[lv], g->blur_pass, d, m);
        }
    }
    /* each layer's brightest backdrop and tint, into its texel */
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = g->tint_view[g->tint_cur];
    ca.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    ca.loadOp = g->tint_cleared ? WGPULoadOp_Load : WGPULoadOp_Clear;
    ca.storeOp = WGPUStoreOp_Store;
    g->tint_cleared = 1;
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.colorAttachmentCount = 1;
    rp.colorAttachments = &ca;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    wgpuRenderPassEncoderSetPipeline(pass, g->measure);
    wgpuRenderPassEncoderSetBindGroup(pass, 1, g->tint_bind[g->tint_cur ^ 1], 0, NULL);
    for (int k = 0; k < n; ++k) {
        const int i = idx[k];
        const uint32_t off = SLOT_GLASS(i) * SLOT;
        wgpuRenderPassEncoderSetViewport(pass, (float)i, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, g->level_bind[g->level_of[i]], 1, &off);
        wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    }
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}

void hem_glass_reads(const HemGlass *g, int i, float out[4]) {
    const HemGlassRect r =
        i >= 0 && i < g->n && g->blur[i] ? g->reg[i].frame : (HemGlassRect){0, 0, 0, 0};
    set4(out, (float)r.x, (float)r.y, (float)r.w, (float)r.h);
}

void hem_glass_covers(const HemGlass *g, int i, float out[4]) {
    if (i < 0 || i >= g->n) {
        set4(out, 0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    /* the quad vs_glass draws, and a px for the rasterizer's rounding */
    const float m = g->margin[i] + 1.0f;
    set4(out, g->rect[i][0] - m, g->rect[i][1] - m, g->rect[i][2] + 2.0f * m,
         g->rect[i][3] + 2.0f * m);
}

int hem_glass_can_share(const HemGlass *g, int i, int j) {
    if (i < 0 || j < 0 || i >= g->n || j >= g->n || !g->blur[i] || !g->blur[j]) {
        return 0;
    }
    return g->level_of[i] != g->level_of[j] ||
           (g->taps[i] == g->taps[j] && g->sigma[i] == g->sigma[j]);
}

void hem_glass_draw(HemGlass *g, WGPURenderPassEncoder pass, int i) {
    if (i < 0 || i >= g->n) {
        return;
    }
    const uint32_t off = SLOT_GLASS(i) * SLOT;
    wgpuRenderPassEncoderSetScissorRect(pass, 0, 0, g->w, g->h);
    wgpuRenderPassEncoderSetPipeline(pass, g->glass);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, g->level_bind[g->level_of[i]], 1, &off);
    wgpuRenderPassEncoderSetBindGroup(pass, 1, g->tint_bind[g->tint_cur], 0, NULL);
    wgpuRenderPassEncoderDraw(pass, 6, 1, 0, 0);
}

void hem_glass_blit(HemGlass *g, WGPUCommandEncoder enc, WGPUTextureView target) {
    full_pass(g, enc, target, g->blit, g->frame_bind, 0, NULL);
}
