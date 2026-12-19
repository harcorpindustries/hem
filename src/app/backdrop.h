#ifndef HEM_APP_BACKDROP_H
#define HEM_APP_BACKDROP_H

#include "gpu/gpu_context.h"

typedef struct HemBackdrop {
    WGPURenderPipeline pipeline;
    WGPUBindGroupLayout layout;
    WGPUBindGroup bind_group;
    WGPUBuffer uniforms;
    float radius; /* card corner radius in framebuffer pixels */
    /* the welcome screen's background instead of the card (src/app/welcome_bg.h) */
    int welcome;
    float welcome_scale; /* the window's scale */
    double welcome_t;    /* its time, s: it advances only while it moves */
    int plain;           /* no dot grid: the 3D view, which has its ground grid instead */
} HemBackdrop;

int hem_backdrop_init(HemBackdrop *b, HemGpu *gpu, WGPUTextureFormat format);
/** Upload per-frame uniforms (call before beginning the render pass). */
void hem_backdrop_update(HemBackdrop *b, HemGpu *gpu, float width, float height, float time,
                         int effects);
/** Same, for a sub-rectangle of the framebuffer (draw with a matching scissor). */
void hem_backdrop_update_rect(HemBackdrop *b, HemGpu *gpu, float x, float y, float width,
                              float height, float time, int effects);
void hem_backdrop_draw(HemBackdrop *b, WGPURenderPassEncoder pass);
void hem_backdrop_destroy(HemBackdrop *b);

#endif
