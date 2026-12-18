#include "app/ui_render.h"

#include "app/theme.h"
#include "app/ui_drawdata.h"

#include "hem/hem.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "embed/Inter_Medium_ttf.h"
#include "embed/Inter_Regular_ttf.h"
#include "embed/JetBrainsMono_Regular_ttf.h"
#include "embed/ui_wgsl.h"

/* Latin-1, Greek (theta, phi, Omega, mu ...), general punctuation (dashes, bullet, the
 * single angle quotes of command paths), superscripts (powers of ten: × 10⁻³), the arrows of
 * key hints and the maths signs in use (minus, infinity, less / greater or equal). */
static const nk_rune k_glyph_ranges[] = {0x0020, 0x00FF, 0x0370, 0x03FF, 0x2010, 0x203A, 0x2070,
                                         0x207F, 0x2190, 0x2193, 0x2212, 0x2265, 0};

static struct nk_font *add_font(HemUiRenderer *r, const char *data, unsigned long size, float px) {
    struct nk_font_config cfg = nk_font_config(px);
    cfg.range = k_glyph_ranges;
    /* small text is oversampled for smooth edges; large text (the 200 % and 3x sizes) doesn't
     * need it, and oversampled it would outgrow the GPU's largest texture */
    cfg.oversample_h = px >= 40.0f ? 1 : 3;
    cfg.oversample_v = px >= 40.0f ? 1 : 2;
    cfg.pixel_snap = 0;
    return nk_font_atlas_add_from_memory(&r->atlas, (void *)data, (nk_size)size, px, &cfg);
}

static int create_font(HemUiRenderer *r, float px) {
    r->font_px = px;
    nk_font_atlas_init_default(&r->atlas);
    nk_font_atlas_begin(&r->atlas);
    r->font = add_font(r, hem_embed_Inter_Regular_ttf, hem_embed_Inter_Regular_ttf_size, px);
    r->font_title = add_font(r, hem_embed_Inter_Medium_ttf, hem_embed_Inter_Medium_ttf_size,
                             px * HEM_TYPE_TITLE);
    r->font_small = add_font(r, hem_embed_Inter_Regular_ttf, hem_embed_Inter_Regular_ttf_size,
                             px * HEM_TYPE_SMALL);
    r->font_mono = add_font(r, hem_embed_JetBrainsMono_Regular_ttf,
                            hem_embed_JetBrainsMono_Regular_ttf_size, px * HEM_TYPE_MONO);
    r->font_display = add_font(r, hem_embed_Inter_Medium_ttf, hem_embed_Inter_Medium_ttf_size,
                               px * HEM_TYPE_DISPLAY);
    r->font_lead = add_font(r, hem_embed_Inter_Regular_ttf, hem_embed_Inter_Regular_ttf_size,
                            px * HEM_TYPE_LEAD);
    int w = 0, h = 0;
    const void *pixels = nk_font_atlas_bake(&r->atlas, &w, &h, NK_FONT_ATLAS_RGBA32);
    if (!pixels || !r->font || !r->font_title || !r->font_small || !r->font_mono ||
        !r->font_display || !r->font_lead) {
        HEM_FAIL("ui: font atlas bake failed");
        return -1;
    }
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.label = hem_sv("ui-font-atlas");
    td.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
    td.dimension = WGPUTextureDimension_2D;
    td.size.width = (uint32_t)w;
    td.size.height = (uint32_t)h;
    td.size.depthOrArrayLayers = 1;
    td.format = WGPUTextureFormat_RGBA8Unorm;
    td.mipLevelCount = 1;
    td.sampleCount = 1;
    r->font_tex = wgpuDeviceCreateTexture(r->gpu->device, &td);
    WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    dst.texture = r->font_tex;
    WGPUTexelCopyBufferLayout lay = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
    lay.bytesPerRow = (uint32_t)w * 4u;
    lay.rowsPerImage = (uint32_t)h;
    WGPUExtent3D ext = {(uint32_t)w, (uint32_t)h, 1};
    wgpuQueueWriteTexture(r->gpu->queue, &dst, pixels, (size_t)w * (size_t)h * 4u, &lay, &ext);
    r->font_view = wgpuTextureCreateView(r->font_tex, NULL);
    nk_font_atlas_end(&r->atlas, nk_handle_id(0), &r->tex_null);
    HEM_DEBUG("ui: font atlas %dx%d at %.1f px", w, h, (double)px);
    return 0;
}

static void make_bind_group(HemUiRenderer *r);

int hem_ui_renderer_init(HemUiRenderer *r, HemGpu *gpu, WGPUTextureFormat format, float px) {
    memset(r, 0, sizeof *r);
    r->gpu = gpu;
    /* no vertex or index buffer larger than the device takes (256 MiB if it says nothing) */
    r->max_bytes = gpu->limits.maxBufferSize ? gpu->limits.maxBufferSize : (uint64_t)256 << 20;
    if (create_font(r, px) != 0) {
        return -1;
    }

    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sd.magFilter = WGPUFilterMode_Linear;
    sd.minFilter = WGPUFilterMode_Linear;
    r->sampler = wgpuDeviceCreateSampler(gpu->device, &sd);

    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("ui-uniforms");
    bd.size = 64;
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    r->uniforms = wgpuDeviceCreateBuffer(gpu->device, &bd);

    WGPUShaderModule mod = hem_gpu_shader_module(gpu, "ui", hem_embed_ui_wgsl);
    if (!mod) {
        return -1;
    }
    WGPUVertexAttribute attrs[6];
    memset(attrs, 0, sizeof attrs);
    attrs[0].format = WGPUVertexFormat_Float32x2;
    attrs[0].offset = offsetof(UiVertex, pos);
    attrs[0].shaderLocation = 0;
    attrs[1].format = WGPUVertexFormat_Float32x2;
    attrs[1].offset = offsetof(UiVertex, uv);
    attrs[1].shaderLocation = 1;
    attrs[2].format = WGPUVertexFormat_Unorm8x4;
    attrs[2].offset = offsetof(UiVertex, col);
    attrs[2].shaderLocation = 2;
    attrs[3].format = WGPUVertexFormat_Float32;
    attrs[3].offset = offsetof(UiVertex, kind);
    attrs[3].shaderLocation = 3;
    attrs[4].format = WGPUVertexFormat_Float32x4;
    attrs[4].offset = offsetof(UiVertex, a);
    attrs[4].shaderLocation = 4;
    attrs[5].format = WGPUVertexFormat_Float32x4;
    attrs[5].offset = offsetof(UiVertex, b);
    attrs[5].shaderLocation = 5;
    WGPUVertexBufferLayout vbl = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    vbl.arrayStride = sizeof(UiVertex);
    vbl.stepMode = WGPUVertexStepMode_Vertex;
    vbl.attributeCount = 6;
    vbl.attributes = attrs;

    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    blend.color.operation = WGPUBlendOperation_Add;
    blend.color.srcFactor = WGPUBlendFactor_SrcAlpha;
    blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    blend.alpha.operation = WGPUBlendOperation_Add;
    blend.alpha.srcFactor = WGPUBlendFactor_One;
    blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = format;
    target.blend = &blend;
    target.writeMask = WGPUColorWriteMask_All;
    WGPUFragmentState fs = WGPU_FRAGMENT_STATE_INIT;
    fs.module = mod;
    fs.entryPoint = hem_sv("fs_main");
    fs.targetCount = 1;
    fs.targets = &target;
    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.label = hem_sv("ui-pipeline");
    pd.vertex.module = mod;
    pd.vertex.entryPoint = hem_sv("vs_main");
    pd.vertex.bufferCount = 1;
    pd.vertex.buffers = &vbl;
    pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    pd.primitive.cullMode = WGPUCullMode_None;
    pd.multisample.count = 1;
    pd.multisample.mask = 0xFFFFFFFFu;
    pd.fragment = &fs;
    r->pipeline = wgpuDeviceCreateRenderPipeline(gpu->device, &pd);
    wgpuShaderModuleRelease(mod);
    if (!r->pipeline) {
        HEM_FAIL("ui: pipeline creation failed");
        return -1;
    }
    r->layout = wgpuRenderPipelineGetBindGroupLayout(r->pipeline, 0);
    make_bind_group(r);
    return 0;
}

static void make_bind_group(HemUiRenderer *r) {
    WGPUBindGroupEntry e[3];
    for (int i = 0; i < 3; ++i) {
        WGPUBindGroupEntry z = WGPU_BIND_GROUP_ENTRY_INIT;
        e[i] = z;
        e[i].binding = (uint32_t)i;
    }
    e[0].buffer = r->uniforms;
    e[0].size = 64;
    e[1].textureView = r->font_view;
    e[2].sampler = r->sampler;
    WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bgd.layout = r->layout;
    bgd.entryCount = 3;
    bgd.entries = e;
    r->bind_group = wgpuDeviceCreateBindGroup(r->gpu->device, &bgd);
}

int hem_ui_renderer_set_font_size(HemUiRenderer *r, float px) {
    if (!r->gpu || px == r->font_px) {
        return 0;
    }
    if (r->bind_group) {
        wgpuBindGroupRelease(r->bind_group);
        r->bind_group = NULL;
    }
    if (r->font_view) {
        wgpuTextureViewRelease(r->font_view);
        r->font_view = NULL;
    }
    if (r->font_tex) {
        wgpuTextureRelease(r->font_tex);
        r->font_tex = NULL;
    }
    nk_font_atlas_clear(&r->atlas);
    if (create_font(r, px) != 0) {
        return -1;
    }
    make_bind_group(r);
    return 0;
}

static void ensure_buffer(HemGpu *gpu, WGPUBuffer *buf, uint64_t *cap, uint64_t need,
                          uint64_t max_bytes, WGPUBufferUsage usage, const char *label) {
    if (*buf && *cap >= need) {
        return;
    }
    if (*buf) {
        wgpuBufferRelease(*buf);
    }
    uint64_t c = *cap ? *cap : 64 * 1024;
    while (c < need) {
        c *= 2;
    }
    if (c > max_bytes) {
        c = (need > max_bytes ? need : max_bytes) & ~(uint64_t)3u; /* need is within the cap */
    }
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv(label);
    bd.size = c;
    bd.usage = usage | WGPUBufferUsage_CopyDst;
    *buf = wgpuDeviceCreateBuffer(gpu->device, &bd);
    *cap = c;
}

void hem_ui_renderer_prepare(HemUiRenderer *r, struct nk_context *ctx, uint32_t fb_w,
                             uint32_t fb_h) {
    hem_glass_record_begin(r->glass, &r->n_glass); /* where the glass containers fall */
    const HemUiDrawData d =
        hem_ui_convert(ctx, &r->mesh, r->tex_null.uv, r->max_bytes & ~(uint64_t)3u);
    hem_glass_record_end();
    if (r->compare) { /* (outside the recording: its glass requests do nothing) */
        hem_ui_nk_convert_counts(ctx, r->tex_null, &r->nk_vertices, &r->nk_commands);
        r->nk_commands += (size_t)r->n_glass;
        r->compare = 0;
    }
    r->last_primitives = d.primitives;
    r->drawable = d.drawable;
    r->last_vertices = d.vertices;
    r->last_commands = d.commands + (size_t)r->n_glass; /* each glass layer splits a call */
    if (d.vertices > r->peak_vertices) {
        r->peak_vertices = d.vertices;
        r->peak_indices = d.indices;
    }
    if (r->last_commands > r->peak_commands) {
        r->peak_commands = r->last_commands;
    }
    if (d.overflow) {
        r->overflow_frames++;
        if (!r->overflow_warned) {
            r->overflow_warned = 1;
            HEM_WARN("ui: a frame's draw data did not fit (%s, %zu vertices, %zu indices, cap "
                     "%llu bytes): the part that did not fit is not drawn",
                     r->mesh.oom ? "out of memory" : "over the cap", d.vertices, d.indices,
                     (unsigned long long)r->max_bytes);
        }
    }

    const uint64_t vbytes = (uint64_t)d.vertices_up * sizeof(UiVertex);
    const uint64_t ibytes = (uint64_t)d.drawable * sizeof(nk_draw_index);
    ensure_buffer(r->gpu, &r->vbuf, &r->vcap, vbytes ? vbytes : 4, r->max_bytes,
                  WGPUBufferUsage_Vertex, "ui-vertices");
    ensure_buffer(r->gpu, &r->ibuf, &r->icap, ibytes ? ibytes : 4, r->max_bytes,
                  WGPUBufferUsage_Index, "ui-indices");
    if (vbytes) {
        wgpuQueueWriteBuffer(r->gpu->queue, r->vbuf, 0, r->mesh.v, (size_t)vbytes);
    }
    if (ibytes) {
        wgpuQueueWriteBuffer(r->gpu->queue, r->ibuf, 0, r->mesh.i, (size_t)ibytes);
    }
    const float L = 0.0f, R = (float)fb_w, T = 0.0f, B = (float)fb_h;
    const float proj[16] = {
        2.0f / (R - L), 0.0f, 0.0f, 0.0f, 0.0f, 2.0f / (T - B),    0.0f,
        0.0f,           0.0f, 0.0f, 1.0f, 0.0f, (R + L) / (L - R), (T + B) / (B - T),
        0.0f,           1.0f};
    wgpuQueueWriteBuffer(r->gpu->queue, r->uniforms, 0, proj, sizeof proj);
}

void hem_ui_renderer_draw(HemUiRenderer *r, struct nk_context *ctx, WGPURenderPassEncoder pass,
                          uint32_t fb_w, uint32_t fb_h) {
    hem_ui_renderer_draw_range(r, ctx, pass, fb_w, fb_h, 0, UINT32_MAX);
}

void hem_ui_renderer_draw_range(HemUiRenderer *r, struct nk_context *ctx,
                                WGPURenderPassEncoder pass, uint32_t fb_w, uint32_t fb_h,
                                uint32_t first, uint32_t last) {
    if (r->drawable == 0 || last <= first) {
        return;
    }
    wgpuRenderPassEncoderSetPipeline(pass, r->pipeline);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, r->bind_group, 0, NULL);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, r->vbuf, 0, r->vcap);
    wgpuRenderPassEncoderSetIndexBuffer(pass, r->ibuf, WGPUIndexFormat_Uint32, 0, r->icap);
    (void)ctx;
    uint32_t offset = 0;
    int bound = 0; /* texture id of the bind group in use: 0 the font atlas */
    for (size_t ci = 0; ci < r->mesh.nc; ++ci) {
        const HemUiCmd *cmd = &r->mesh.c[ci];
        if (!cmd->elem_count) {
            continue;
        }
        if (cmd->elem_count > r->drawable - offset) {
            break; /* the rest of the frame did not fit (hem_ui_convert) */
        }
        const int tex = cmd->texture > 0 && cmd->texture <= r->n_img ? cmd->texture : 0;
        if (tex != bound) {
            wgpuRenderPassEncoderSetBindGroup(pass, 0, tex ? r->img_bind[tex - 1] : r->bind_group,
                                              0, NULL);
            bound = tex;
        }
        float x0 = cmd->clip.x, y0 = cmd->clip.y;
        float x1 = x0 + cmd->clip.w, y1 = y0 + cmd->clip.h;
        if (x0 < 0.0f) {
            x0 = 0.0f;
        }
        if (y0 < 0.0f) {
            y0 = 0.0f;
        }
        if (x1 > (float)fb_w) {
            x1 = (float)fb_w;
        }
        if (y1 > (float)fb_h) {
            y1 = (float)fb_h;
        }
        /* the part of this command inside [first, last) */
        const uint32_t a = offset > first ? offset : first;
        const uint32_t b = offset + cmd->elem_count < last ? offset + cmd->elem_count : last;
        if (x1 > x0 && y1 > y0 && b > a) {
            wgpuRenderPassEncoderSetScissorRect(pass, (uint32_t)x0, (uint32_t)y0,
                                                (uint32_t)(x1 - x0), (uint32_t)(y1 - y0));
            wgpuRenderPassEncoderDrawIndexed(pass, b - a, 1, a, 0, 0);
        }
        offset += cmd->elem_count;
        if (offset >= last) {
            break;
        }
    }
    wgpuRenderPassEncoderSetScissorRect(pass, 0, 0, fb_w, fb_h);
}

int hem_ui_renderer_range_hits(const HemUiRenderer *r, uint32_t first, uint32_t last,
                               const float rect[4]) {
    if (r->drawable == 0 || last <= first || rect[2] <= 0.0f || rect[3] <= 0.0f) {
        return 0;
    }
    const float rx0 = rect[0], ry0 = rect[1], rx1 = rect[0] + rect[2], ry1 = rect[1] + rect[3];
    uint32_t offset = 0;
    for (size_t ci = 0; ci < r->mesh.nc && offset < last; ++ci) {
        const HemUiCmd *cmd = &r->mesh.c[ci];
        if (!cmd->elem_count) {
            continue;
        }
        if (cmd->elem_count > r->drawable - offset) {
            break; /* not drawn (hem_ui_renderer_draw_range) */
        }
        const uint32_t a = offset > first ? offset : first;
        const uint32_t b = offset + cmd->elem_count < last ? offset + cmd->elem_count : last;
        offset += cmd->elem_count;
        /* the scissor: the command's clip, a px wider for rounding */
        const float cx0 = cmd->clip.x - 1.0f, cy0 = cmd->clip.y - 1.0f;
        const float cx1 = cmd->clip.x + cmd->clip.w + 1.0f, cy1 = cmd->clip.y + cmd->clip.h + 1.0f;
        if (b <= a || cx1 <= rx0 || cx0 >= rx1 || cy1 <= ry0 || cy0 >= ry1) {
            continue;
        }
        /* its triangles' bounds, a px wider for the rasterizer */
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for (uint32_t k = a; k < b; ++k) {
            const nk_draw_index vi = r->mesh.i[k];
            if ((size_t)vi >= r->mesh.nv) {
                return 1; /* cannot tell: count it as drawn there */
            }
            const float *p = r->mesh.v[vi].pos;
            x0 = p[0] < x0 ? p[0] : x0;
            y0 = p[1] < y0 ? p[1] : y0;
            x1 = p[0] > x1 ? p[0] : x1;
            y1 = p[1] > y1 ? p[1] : y1;
        }
        x0 = fmaxf(x0 - 1.0f, fmaxf(cx0, rx0));
        y0 = fmaxf(y0 - 1.0f, fmaxf(cy0, ry0));
        x1 = fminf(x1 + 1.0f, fminf(cx1, rx1));
        y1 = fminf(y1 + 1.0f, fminf(cy1, ry1));
        if (x1 > x0 && y1 > y0) {
            return 1;
        }
    }
    return 0;
}

void hem_ui_renderer_destroy(HemUiRenderer *r) {
    if (!r->gpu) {
        return;
    }
    nk_font_atlas_clear(&r->atlas);
    hem_ui_mesh_free(&r->mesh);
    if (r->bind_group) {
        wgpuBindGroupRelease(r->bind_group);
    }
    if (r->layout) {
        wgpuBindGroupLayoutRelease(r->layout);
    }
    if (r->pipeline) {
        wgpuRenderPipelineRelease(r->pipeline);
    }
    if (r->uniforms) {
        wgpuBufferRelease(r->uniforms);
    }
    if (r->vbuf) {
        wgpuBufferRelease(r->vbuf);
    }
    if (r->ibuf) {
        wgpuBufferRelease(r->ibuf);
    }
    if (r->sampler) {
        wgpuSamplerRelease(r->sampler);
    }
    if (r->font_view) {
        wgpuTextureViewRelease(r->font_view);
    }
    if (r->font_tex) {
        wgpuTextureRelease(r->font_tex);
    }
    for (int i = 0; i < r->n_img; ++i) {
        if (r->img_bind[i]) {
            wgpuBindGroupRelease(r->img_bind[i]);
        }
        if (r->img_view[i]) {
            wgpuTextureViewRelease(r->img_view[i]);
        }
        if (r->img_tex[i]) {
            wgpuTextureRelease(r->img_tex[i]);
        }
    }
    memset(r, 0, sizeof *r);
}

static struct nk_image image_of(int k, int w, int h) {
    struct nk_image img = nk_image_id(k + 1);
    img.w = (nk_ushort)w;
    img.h = (nk_ushort)h;
    img.region[0] = img.region[1] = 0;
    img.region[2] = (nk_ushort)w;
    img.region[3] = (nk_ushort)h;
    return img;
}

/* The texture, view and bind group of image slot k, from rgba. 0 on success. */
static int image_build(HemUiRenderer *r, int k, const unsigned char *rgba, int w, int h) {
    /* the UI shader blends straight alpha like the font atlas: upload as it is */
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.label = hem_sv("ui-image");
    td.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
    td.dimension = WGPUTextureDimension_2D;
    td.size.width = (uint32_t)w;
    td.size.height = (uint32_t)h;
    td.size.depthOrArrayLayers = 1;
    td.format = WGPUTextureFormat_RGBA8Unorm;
    td.mipLevelCount = 1;
    td.sampleCount = 1;
    WGPUTexture tex = wgpuDeviceCreateTexture(r->gpu->device, &td);
    if (!tex) {
        return -1;
    }
    WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    dst.texture = tex;
    WGPUTexelCopyBufferLayout lay = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
    lay.bytesPerRow = (uint32_t)w * 4u;
    lay.rowsPerImage = (uint32_t)h;
    WGPUExtent3D ext = {(uint32_t)w, (uint32_t)h, 1};
    wgpuQueueWriteTexture(r->gpu->queue, &dst, rgba, (size_t)w * (size_t)h * 4u, &lay, &ext);
    WGPUTextureView view = wgpuTextureCreateView(tex, NULL);
    WGPUBindGroupEntry e[3];
    for (int i = 0; i < 3; ++i) {
        WGPUBindGroupEntry z = WGPU_BIND_GROUP_ENTRY_INIT;
        e[i] = z;
        e[i].binding = (uint32_t)i;
    }
    e[0].buffer = r->uniforms;
    e[0].size = 64;
    e[1].textureView = view;
    e[2].sampler = r->sampler;
    WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bgd.layout = r->layout;
    bgd.entryCount = 3;
    bgd.entries = e;
    r->img_tex[k] = tex;
    r->img_view[k] = view;
    r->img_bind[k] = wgpuDeviceCreateBindGroup(r->gpu->device, &bgd);
    r->img_w[k] = w;
    r->img_h[k] = h;
    return 0;
}

struct nk_image hem_ui_renderer_add_image(HemUiRenderer *r, const unsigned char *rgba, int w,
                                          int h) {
    struct nk_image none = nk_image_id(0);
    if (!r->gpu || !rgba || w <= 0 || h <= 0 || w > 4096 || h > 4096 ||
        r->n_img >= HEM_UI_MAX_IMAGES) {
        return none;
    }
    const int k = r->n_img;
    if (image_build(r, k, rgba, w, h) != 0) {
        return none;
    }
    r->n_img++;
    return image_of(k, w, h);
}

struct nk_image hem_ui_renderer_set_image(HemUiRenderer *r, int id, const unsigned char *rgba,
                                          int w, int h) {
    if (id <= 0 || id > r->n_img) {
        return hem_ui_renderer_add_image(r, rgba, w, h);
    }
    const int k = id - 1;
    if (!rgba || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        return nk_image_id(0);
    }
    if (r->img_w[k] == w && r->img_h[k] == h && r->img_tex[k]) {
        WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        dst.texture = r->img_tex[k];
        WGPUTexelCopyBufferLayout lay = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
        lay.bytesPerRow = (uint32_t)w * 4u;
        lay.rowsPerImage = (uint32_t)h;
        WGPUExtent3D ext = {(uint32_t)w, (uint32_t)h, 1};
        wgpuQueueWriteTexture(r->gpu->queue, &dst, rgba, (size_t)w * (size_t)h * 4u, &lay, &ext);
        return image_of(k, w, h);
    }
    /* another size: the slot gets a new texture */
    if (r->img_bind[k]) {
        wgpuBindGroupRelease(r->img_bind[k]);
    }
    if (r->img_view[k]) {
        wgpuTextureViewRelease(r->img_view[k]);
    }
    if (r->img_tex[k]) {
        wgpuTextureRelease(r->img_tex[k]);
    }
    r->img_bind[k] = NULL;
    r->img_view[k] = NULL;
    r->img_tex[k] = NULL;
    r->img_w[k] = r->img_h[k] = 0;
    return image_build(r, k, rgba, w, h) == 0 ? image_of(k, w, h) : nk_image_id(0);
}
