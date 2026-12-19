/*
 * Volume view of the field in the 3D tab (shaders/volume.wgsl): a compute pass samples the
 * live E or H field into a 3D texture (the shaped display value, RGBA8; the grid is
 * strided down past HEM_VOLUME_MAX_AXIS texels per axis or HEM_VOLUME_MAX_TOTAL in all),
 * and a full-screen pass ray-marches it into the 3D view's image: an emission-absorption
 * cloud, up to two isosurfaces, or both, stopping at the opaque geometry's depth.
 */
#ifndef HEM_APP_VOLUME_H
#define HEM_APP_VOLUME_H

#include "app/prefs.h"
#include "app/sim.h"
#include "app/slice.h"
#include "io/volume_map.h"

typedef struct HemVolume {
    HemGpu *gpu;
    WGPUComputePipeline build;
    WGPURenderPipeline draw;
    WGPUBuffer build_ubo, draw_ubo, stats;
    WGPUSampler sampler;
    WGPUTexture tex;
    WGPUTextureView view;
    uint32_t tex_dim[3];
    WGPUBindGroup bind_build;
    unsigned build_generation;
    WGPUBindGroup bind_draw;
    WGPUTextureView draw_depth; /* depth view the draw bind group was made for */
    HemReadback stats_rb;

    HemVolumeMap map;
    double box_min[3], box_max[3]; /* world positions of the first and last texel nodes */
    float vol_max;                 /* last measured max |value| in the volume */
    float display_range;           /* range the texture was built with (field units) */
    int is_signed;                 /* a field component (else a magnitude) */
    int cmap;                      /* 0 night vision, 1 diverging, 2 viridis, 3 cividis */
    float log_db;                  /* > 0: the texture holds a log scale over this many dB */
    uint64_t built_key;            /* what the texture holds (step, settings) */
    uint32_t frame;
    int valid; /* the texture holds the current field */
} HemVolume;

int hem_volume_init(HemVolume *v, HemGpu *gpu);
void hem_volume_destroy(HemVolume *v);

/** Rebuild the texture from the live field when the step or the settings changed. Call each
 *  frame the 3D view shows the volume. */
void hem_volume_update(HemVolume *v, HemSim *sim, const HemSliceSettings *st,
                       const HemVolumeSettings *vs);

/** Ray-march the volume into `color` (the 3D view's resolved image, premultiplied), behind
 *  the geometry whose depth is in `depth_ms` (4x multisampled). `inv_vp` is the inverse
 *  view-projection (column-major), `ortho` an orthographic camera (the rays parallel, from
 *  the near plane, instead of from `eye`), `interacting` lowers the step budget while the
 *  camera moves or the solver runs. */
void hem_volume_encode(HemVolume *v, WGPUCommandEncoder enc, WGPUTextureView color,
                       WGPUTextureView depth_ms, uint32_t w, uint32_t h, const float inv_vp[16],
                       const double eye[3], int ortho, const HemVolumeSettings *vs,
                       int interacting);

/** The 3D view recreated its render targets (resize): drop the bind group made for the old
 *  depth view, so the next draw binds the new one. */
void hem_volume_forget_targets(HemVolume *v);

/** Steps and step size (in texels) for a quality preset. */
void hem_volume_budget(int quality, int interacting, float *max_steps, float *step_texels);

#endif
