/*
 * Nuklear renderer on WebGPU: font atlas texture, dynamic vertex/index
 * buffers, one pipeline with per-command scissor rectangles.
 * The UI is laid out directly in framebuffer pixels.
 */
#ifndef HEM_APP_UI_RENDER_H
#define HEM_APP_UI_RENDER_H

#include "app/glass.h"
#include "app/nk.h"
#include "app/ui_drawdata.h"
#include "gpu/gpu_context.h"

#define HEM_UI_MAX_IMAGES 12

typedef struct HemUiRenderer {
    HemGpu *gpu;
    WGPURenderPipeline pipeline;
    WGPUBindGroupLayout layout;
    WGPUBindGroup bind_group;
    WGPUBuffer uniforms;
    WGPUBuffer vbuf, ibuf;
    uint64_t vcap, icap;
    uint64_t max_bytes; /* the device's largest buffer: the cap on vbuf and ibuf */
    size_t drawable;    /* this frame's indices safe to draw (hem_ui_convert) */
    /* draw data seen so far, for the log and `hem --draw-check` */
    size_t last_vertices, peak_vertices, peak_indices;
    size_t last_commands, peak_commands; /* draw calls (glass splits add to them) */
    size_t last_primitives;
    int compare; /* the next frame: also count what nk_convert would have made of it */
    size_t nk_vertices, nk_commands;
    long overflow_frames; /* frames whose draw data was not drawn whole */
    int overflow_warned;
    WGPUTexture font_tex;
    WGPUTextureView font_view;
    WGPUSampler sampler;
    struct nk_font_atlas atlas;
    struct nk_font *font;         /* Inter Regular: UI text */
    struct nk_font *font_title;   /* Inter Medium: section titles */
    struct nk_font *font_small;   /* Inter Regular, smaller: captions */
    struct nk_font *font_mono;    /* JetBrains Mono: numbers, log */
    struct nk_font *font_display; /* Inter Medium, large: tour captions */
    struct nk_font *font_lead;    /* Inter Regular, large: tour caption subtitles */
    struct nk_draw_null_texture tex_null;
    float font_px;  /* size the atlas was baked at */
    HemUiMesh mesh; /* the frame's quads (app/ui_drawdata.h) */
    /* images drawn with nk_draw_image (nk_image_id(i + 1)); the font atlas is id 0 */
    WGPUTexture img_tex[HEM_UI_MAX_IMAGES];
    WGPUTextureView img_view[HEM_UI_MAX_IMAGES];
    WGPUBindGroup img_bind[HEM_UI_MAX_IMAGES];
    int img_w[HEM_UI_MAX_IMAGES], img_h[HEM_UI_MAX_IMAGES];
    int n_img;
    /* the glass containers of the last converted frame, in drawing order (app/glass.h) */
    HemGlassLayer glass[HEM_GLASS_MAX];
    int n_glass;
} HemUiRenderer;

/** Bakes the embedded fonts (Inter UI, Inter title/caption, JetBrains Mono) at `px` pixels. */
int hem_ui_renderer_init(HemUiRenderer *r, HemGpu *gpu, WGPUTextureFormat format, float px);
/** Re-bake the fonts at `px` (display scale changed). The nk_user_font pointers change:
 *  set them on the context again. 0 on success. */
int hem_ui_renderer_set_font_size(HemUiRenderer *r, float px);
/** Convert the frame's Nuklear commands and upload them. Call before the render pass. */
void hem_ui_renderer_prepare(HemUiRenderer *r, struct nk_context *ctx, uint32_t fb_w,
                             uint32_t fb_h);
/** Record draw calls into an open render pass. */
void hem_ui_renderer_draw(HemUiRenderer *r, struct nk_context *ctx, WGPURenderPassEncoder pass,
                          uint32_t fb_w, uint32_t fb_h);
/** 1: something of the indices [first, last) of the frame is drawn inside `rect` (x, y, w, h
 *  framebuffer px): whether a glass container's blur would see it (DESIGN.md, "How HEM draws
 *  glass"). */
int hem_ui_renderer_range_hits(const HemUiRenderer *r, uint32_t first, uint32_t last,
                               const float rect[4]);
/** Only the indices [first, last) of the frame: the part between two glass containers. */
void hem_ui_renderer_draw_range(HemUiRenderer *r, struct nk_context *ctx,
                                WGPURenderPassEncoder pass, uint32_t fb_w, uint32_t fb_h,
                                uint32_t first, uint32_t last);
void hem_ui_renderer_destroy(HemUiRenderer *r);
/** Upload an RGBA8 image (straight alpha) for nk_draw_image. Returns its nk_image (handle id
 *  > 0), or an image with id 0 (draw nothing) on failure. */
struct nk_image hem_ui_renderer_add_image(HemUiRenderer *r, const unsigned char *rgba, int w,
                                          int h);
/** Replace image `id` (from add_image or set_image; 0 or out of range adds a new one) with
 *  rgba, for pictures that change every frame (the Flow view's plane). */
struct nk_image hem_ui_renderer_set_image(HemUiRenderer *r, int id, const unsigned char *rgba,
                                          int w, int h);

#endif
