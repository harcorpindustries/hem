/*
 * Nuklear renderer on WebGPU: font atlas texture, dynamic vertex/index
 * buffers, one pipeline with per-command scissor rectangles.
 * The UI is laid out directly in framebuffer pixels.
 */
#ifndef HEM_APP_UI_RENDER_H
#define HEM_APP_UI_RENDER_H

#include "app/nk.h"
#include "gpu/gpu_context.h"

typedef struct HemUiRenderer {
    HemGpu *gpu;
    WGPURenderPipeline pipeline;
    WGPUBindGroupLayout layout;
    WGPUBindGroup bind_group;
    WGPUBuffer uniforms;
    WGPUBuffer vbuf, ibuf;
    uint64_t vcap, icap;
    WGPUTexture font_tex;
    WGPUTextureView font_view;
    WGPUSampler sampler;
    struct nk_font_atlas atlas;
    struct nk_font *font;
    struct nk_font *font_small;
    struct nk_draw_null_texture tex_null;
    struct nk_buffer cmds, verts, idx;
} HemUiRenderer;

/** Bakes the embedded monospace font at `px` pixels (and a smaller variant). */
int hem_ui_renderer_init(HemUiRenderer *r, HemGpu *gpu, WGPUTextureFormat format, float px);
/** Convert the frame's Nuklear commands and upload them. Call before the render pass. */
void hem_ui_renderer_prepare(HemUiRenderer *r, struct nk_context *ctx, uint32_t fb_w,
                             uint32_t fb_h);
/** Record draw calls into an open render pass. */
void hem_ui_renderer_draw(HemUiRenderer *r, struct nk_context *ctx, WGPURenderPassEncoder pass,
                          uint32_t fb_w, uint32_t fb_h);
void hem_ui_renderer_destroy(HemUiRenderer *r);

#endif
