/*
 * Glass for containers (DESIGN.md, "Glass"; docs/design/harc-tokens.json): menus, sheets,
 * dialogs, popovers and the panels over the viewport. A container asks for glass with
 * hem_ui_glass() where it would have filled its background; the UI renderer records where in
 * the frame's draw list that falls, and the frame is drawn in segments: everything before a
 * glass container, then the backdrop blurred (Gaussian, on a downsampled copy), tinted black
 * at HEM_UI_GLASS_TINT and lifted by the white HEM_UI_GLASS_FILL inside the container's
 * rounded rectangle, then the container's contents on top.
 *
 * The five rules:
 *   (a) over the live field or 3D view the blur is HEM_UI_GLASS_BLUR_LIVE (Harc's page
 *       setting); the tint is the page tint everywhere, so label and label-2 keep 4.5:1 over
 *       any backdrop (unit.contrast checks the white one);
 *   (b) data is never drawn on glass: plots and colour bars stay on solid wells;
 *   (c) Reduce Transparency or Increase Contrast (the system's or HEM's own) draws every
 *       container solid HEM_COL_RAISED; Reduce Motion removes the bend;
 *   (d) only containers are glass: controls keep their flat fills;
 *   (e) the refraction bend inside the edge is drawn only where the whole container is over
 *       static chrome; over moving data the stronger blur is used and nothing bends.
 * No rim, edge, outline or highlight is drawn: the container separates by tint, blur, fill
 * and, on floating layers, the drop shadow only (tests/lint/no_rims.py).
 */
#ifndef HEM_APP_GLASS_H
#define HEM_APP_GLASS_H

#include <stdint.h>

#include "app/glass_region.h"
#include "app/nk.h"
#include "gpu/gpu_context.h"

#define HEM_GLASS_MAX 16

/** hem_ui_glass() flags */
enum {
    HEM_GLASS_SHADOW = 1, /* a floating layer: Harc's drop shadow under it */
};

/** Ask for a glass container of rect r (framebuffer px) with corner radius `radius` (px),
 *  drawn under whatever the window draws after this call. */
void hem_ui_glass(struct nk_command_buffer *cv, struct nk_rect r, float radius, int flags);

/** The display settings in effect this frame (the system's, or HEM's own): glass drawn solid,
 *  and reduced motion. Set once a frame by the app; read by the widgets. */
void hem_ui_set_display(int glass_solid, int reduce_motion);
int hem_ui_glass_solid(void);
int hem_ui_reduce_motion(void);
/** The glass transparency bias: 0 the lightest contrast-safe tint, 1 the most (Settings >
 *  Appearance). It never takes the tint under the safe one. */
void hem_ui_set_glass_solidness(float s);
/** The refraction bend (Settings > Appearance): off draws no bend anywhere. */
void hem_ui_set_bend(int on);
int hem_ui_bend(void);
float hem_ui_glass_solidness(void);

/** A glass container recorded by the UI renderer: its rect and where it falls in the draw
 *  list (index count before it). */
typedef struct HemGlassLayer {
    float x, y, w, h, radius;
    int flags;
    uint32_t elem;
} HemGlassLayer;

/** While the UI renderer converts a frame, glass requests are recorded into `out`. */
void hem_glass_record_begin(HemGlassLayer *out, int *n);
void hem_glass_record_end(void);

/** The GPU side: pipelines, the frame copy and the blur chain of one window. */
#define HEM_GLASS_LEVELS 4
typedef struct HemGlass {
    HemGpu *gpu;
    WGPUTextureFormat format;
    WGPUBindGroupLayout layout, tint_layout;
    WGPURenderPipeline down, blur_pass, glass, blit, measure;
    WGPUTexture tint_tex[2]; /* the containers' tints: this frame's and the last */
    WGPUTextureView tint_view[2];
    WGPUBindGroup tint_bind[2];
    int tint_cur;     /* the one this frame writes */
    int tint_cleared; /* it was cleared this frame */
    WGPUSampler sampler;
    WGPUBuffer uniforms;
    uint32_t w, h; /* framebuffer size the textures were made for */
    WGPUTexture frame;
    WGPUTextureView frame_view;
    WGPUBindGroup frame_bind;
    WGPUTexture level[HEM_GLASS_LEVELS], temp[HEM_GLASS_LEVELS];
    WGPUTextureView level_view[HEM_GLASS_LEVELS], temp_view[HEM_GLASS_LEVELS];
    WGPUBindGroup level_bind[HEM_GLASS_LEVELS], temp_bind[HEM_GLASS_LEVELS];
    uint32_t lw[HEM_GLASS_LEVELS], lh[HEM_GLASS_LEVELS];
    /* this frame */
    int n;
    int blur[HEM_GLASS_MAX];      /* the layer is glass (not solid): it needs the blur passes */
    int level_of[HEM_GLASS_MAX];  /* the blur level it samples */
    int taps[HEM_GLASS_MAX];      /* its Gaussian's taps on each side */
    float sigma[HEM_GLASS_MAX];   /* and its sigma (level texels) */
    float rect[HEM_GLASS_MAX][4]; /* its rect (framebuffer px) */
    float margin[HEM_GLASS_MAX];  /* how far its draw reaches past the rect (its shadow) */
    HemGlassRegions reg[HEM_GLASS_MAX]; /* the texels its passes draw (glass_region.h) */
    int any_blur;
    int whole; /* draw every pass over the whole level, as before the regions (--glass-check) */
} HemGlass;

int hem_glass_init(HemGlass *g, HemGpu *gpu, WGPUTextureFormat format);
void hem_glass_destroy(HemGlass *g);

/** Set up this frame's layers (uniforms, and the textures for a new size). `live` is the rect
 *  of the live field or 3D view (framebuffer px; w 0 when there is none), `scale` the
 *  display scale. Returns 1 when the frame must be drawn into the glass's frame copy. */
int hem_glass_prepare(HemGlass *g, const HemGlassLayer *layers, int n, uint32_t fb_w, uint32_t fb_h,
                      const float live[4], float scale, int solid, int reduce_motion, float dt,
                      float solidness);
/** The texture to draw the frame into when hem_glass_prepare() returned 1. */
WGPUTextureView hem_glass_frame_view(const HemGlass *g);
/** The blur passes for layer i, from the frame copy (between render passes): each pass is
 *  drawn only over the texels layer i reaches (src/app/glass_region.h). */
void hem_glass_blur(HemGlass *g, WGPUCommandEncoder enc, int i);
/** The blur passes of layers first .. first + count - 1 together (between render passes): one
 *  pass per level and step for all of them, each layer's draw over its own texels. The same
 *  texels hem_glass_blur() gives each layer, when the layers can share the frame they blur
 *  (nothing is drawn between them where hem_glass_reads() says they read) and
 *  hem_glass_can_share() says yes for every pair. */
void hem_glass_blur_group(HemGlass *g, WGPUCommandEncoder enc, int first, int count);
/** The frame px layer i's blur reads (x, y, w, h; w 0 when it reads none). */
void hem_glass_reads(const HemGlass *g, int i, float out[4]);
/** The frame px layer i's own draw covers (its rect, grown by its shadow's reach). */
void hem_glass_covers(const HemGlass *g, int i, float out[4]);
/** 1: layers i and j can be blurred together: where both write a texel they write the same
 *  number (the same level, sigma and taps, or different levels). */
int hem_glass_can_share(const HemGlass *g, int i, int j);
/** Draw layer i (shadow, then glass or the solid fill) into an open render pass. */
void hem_glass_draw(HemGlass *g, WGPURenderPassEncoder pass, int i);
/** Copy the frame copy to `target`. */
void hem_glass_blit(HemGlass *g, WGPUCommandEncoder enc, WGPUTextureView target);

#endif
