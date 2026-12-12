/*
 * Field slice view: GPU extraction of one grid plane into a colormapped
 * texture, drawn as a textured rectangle in the viewport.
 */
#ifndef HEM_APP_SLICE_H
#define HEM_APP_SLICE_H

#include "app/sim.h"
#include "gpu/readback.h"

enum {
    HEM_CMAP_AUTO = 0, /* viridis for magnitudes, diverging for signed components */
    HEM_CMAP_NIGHT,
    HEM_CMAP_DIVERGING,
    HEM_CMAP_VIRIDIS,
    HEM_CMAP_CIVIDIS,
    HEM_CMAP_COUNT
};
enum { HEM_SLICE_ABS_E = 6, HEM_SLICE_ABS_H = 7 };

typedef struct HemSliceSettings {
    int axis;      /* plane normal 0..2 */
    int index;     /* node index along the normal */
    int component; /* 0..5 Ex..Hz, 6 |E|, 7 |H| */
    int colormap;  /* HEM_CMAP_* */
    int auto_range;
    float range;   /* manual range (field units) */
    int log_scale; /* logarithmic colour scale */
    float log_db;  /* dynamic range of the log scale, dB */
    int show_materials;
    int show_pml;
    int effects;
    int smooth; /* field interpolated between cells; material outlines drawn at screen
                 * resolution instead of into the texture */
} HemSliceSettings;

typedef struct HemSlice {
    HemGpu *gpu;
    WGPUComputePipeline pipe;
    WGPUBuffer params, stats;
    WGPUBindGroup bind;
    unsigned bind_generation;
    WGPUTexture tex;
    WGPUTextureView view;
    uint32_t w, h;
    WGPURenderPipeline quad;
    WGPUBuffer quad_ubo;
    WGPUSampler sampler;
    WGPUBindGroup quad_bind;
    HemReadback stats_rb;
    float slice_max;     /* last measured max |value| on the slice */
    float display_range; /* range used for the colormap */
    float cursor_value;
    int cursor_valid;
    int valid; /* texture holds a slice of the current solver */
} HemSlice;

int hem_slice_init(HemSlice *s, HemGpu *gpu, WGPUTextureFormat target_format);
void hem_slice_destroy(HemSlice *s);
/** Plane dimensions (u, v) for a setup and normal axis. */
void hem_slice_dims(const HemFdtdSetup *setup, int axis, uint32_t *w, uint32_t *h);
struct HemTimeline;

/** Extract the slice on the GPU. cursor_u/v < 0 disables the probe value. When `tl` is
 *  reviewing a recording of this plane, the recorded frame is shown instead of the live
 *  fields (tl may be NULL). */
void hem_slice_update(HemSlice *s, HemSim *sim, const HemSliceSettings *st, int cursor_u,
                      int cursor_v, const struct HemTimeline *tl);
/** Upload the quad rectangle (NDC x0, y_bottom, x1, y_top); call before the pass. `smooth`
 *  interpolates the field between cells; `outlines` draws material boundaries one screen
 *  pixel wide on the cell edges (with smooth; otherwise they are in the texture). */
void hem_slice_prepare_draw(HemSlice *s, const float rect_ndc[4], int effects, int smooth,
                            int outlines);
void hem_slice_draw(HemSlice *s, WGPURenderPassEncoder pass);

#endif
