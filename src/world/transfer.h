/*
 * Moving a field component from one grid to another (CPU; the GPU kernels in
 * shaders/numerics/linalg.wgsl do the same arithmetic in float).
 *
 * A component's samples sit at origin + (i + off) * cell for i < count on each axis.
 *   trilinear     the destination sample takes the source interpolated at its position, or
 *                 `fill` when it lies outside the source samples' range
 *   conservative  cell-centred only: each destination cell takes the volume-weighted mean of the
 *                 source cells it overlaps, with `fill` for the part no source cell covers; the
 *                 integral (value times volume) is kept where the destination covers the source
 */
#ifndef HEM_WORLD_TRANSFER_H
#define HEM_WORLD_TRANSFER_H

#include "hem/world.h"

#include <stddef.h>

typedef struct HemSamples {
    double origin[3], cell[3], off[3];
    size_t count[3];
} HemSamples;

/* The samples of component `comp` of a field at `loc` on `grid`. */
HemSamples hem_samples(const HemGridSpec *grid, HemFieldLocation loc, int comp);
size_t hem_samples_total(const HemSamples *s);
int hem_location_components(HemFieldLocation loc, int requested);

/* 0 on success, -1 for a combination that is not supported (conservative off cell centres). */
int hem_transfer(const HemSamples *src, const float *in, const HemSamples *dst, float *out,
                 HemTransferMode mode, double fill);

/* For the GPU kernels (hem_gpu_num_transfer): destination sample i along axis a sits at source
 * index first[a] + i * step[a] (conservative: cell edges, in source cells). */
void hem_transfer_map(const HemSamples *src, const HemSamples *dst, HemTransferMode mode,
                      double first[3], double step[3]);

/* Sum of value times cell volume over a cell-centred component. */
double hem_cell_integral(const HemSamples *s, const float *v);

#endif
