/*
 * Volume display helpers shared by the app's volume view and its tests: which grid nodes the
 * 3D texture samples (a uniform stride when the grid is larger than the texture cap), and the
 * transfer function that turns a field value into colour opacity. The GPU shader
 * (shaders/volume.wgsl) mirrors these functions.
 */
#ifndef HEM_IO_VOLUME_MAP_H
#define HEM_IO_VOLUME_MAP_H

#include <stdint.h>

/* Texture size limits: at most this many texels along an axis, and in total. */
#define HEM_VOLUME_MAX_AXIS  256u
#define HEM_VOLUME_MAX_TOTAL (8u * 1024u * 1024u)

/** Grid nodes covered by the volume texture: texel t along axis a samples node
 *  lo[a] + t * stride[a] for t in [0, dim[a]). */
typedef struct HemVolumeMap {
    uint32_t lo[3];     /* first node */
    uint32_t count[3];  /* nodes in the covered range */
    uint32_t stride[3]; /* nodes between texels (the same on every axis) */
    uint32_t dim[3];    /* texels */
} HemVolumeMap;

/** Map a grid of n[3] nodes. Without `include_pml`, the absorbing layers (pml_lo/pml_hi
 *  cells on each side) are left out. The stride grows until every axis fits `max_axis`
 *  texels and the total fits `max_total`. Returns -1 when nothing is left to show. */
int hem_volume_map(const uint32_t n[3], const uint32_t pml_lo[3], const uint32_t pml_hi[3],
                   int include_pml, uint32_t max_axis, uint32_t max_total, HemVolumeMap *m);

/** Node index along `axis` for texel `t`. */
uint32_t hem_volume_node(const HemVolumeMap *m, int axis, uint32_t t);

/** A magnitude normalised to the display range (|v| / range, >= 0) shaped for display:
 *  with log_db > 0 a logarithmic scale over that many dB (0 below), else a 0.6 gamma.
 *  Result in [0, 1]. The same curve as the slice view. */
float hem_volume_shape(float t, float log_db);

/** Opacity contributed by one ray step through a sample of shaped value `s`: zero below
 *  `threshold`, rising over 0.15 above it to `opacity` per reference step (one texel), and
 *  corrected for a step of `step_texels` so the look does not depend on the step size. */
float hem_volume_alpha(float s, float threshold, float opacity, float step_texels);

/** An isosurface level in dB below the display range, as a shaped value. */
float hem_volume_iso_level(float db_below_max, float log_db);

#endif
