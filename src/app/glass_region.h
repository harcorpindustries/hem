/*
 * The part of the blur chain one glass container needs (DESIGN.md, "How HEM draws glass").
 *
 * The container samples its blurred backdrop only inside its own rectangle (the bend moves
 * samples inward, and outside the rectangle the glass is not drawn), so each downsample and
 * Gaussian pass needs to fill only the texels that rectangle reaches, grown by the taps of the
 * passes after it. Drawing just those, with a scissor, gives the same texels the whole-frame
 * passes gave inside it, at a fraction of the cost on a software rasterizer (lavapipe, WARP),
 * where every pass's cost is its texel count.
 *
 * The frame px the first halving reads tell which containers can share a copy of the frame:
 * one whose reads nothing drawn since the last copy falls on gets the same blur from it.
 *
 * Pure arithmetic, no GPU: unit.glass_region checks it.
 */
#ifndef HEM_APP_GLASS_REGION_H
#define HEM_APP_GLASS_REGION_H

#include <stdint.h>

/* a rectangle of texels; w or h 0 when there is nothing to draw */
typedef struct HemGlassRect {
    uint32_t x, y, w, h;
} HemGlassRect;

/* the regions of one container's passes */
typedef struct HemGlassRegions {
    HemGlassRect down[8]; /* down[k]: the texels of blur level k the downsample writes */
    HemGlassRect across;  /* the first Gaussian pass (across), into the level's temp texture */
    HemGlassRect final;   /* the second (down), back into the level: what the glass samples */
    HemGlassRect frame;   /* the frame px the first downsample reads: what the blur depends on */
} HemGlassRegions;

/** The regions for a container at `rect` (x, y, w, h in framebuffer px) of a frame fb_w x
 *  fb_h, blurred at `level` (0 .. 7) of a chain whose level k is lw[k] x lh[k] texels, with
 *  `taps` Gaussian taps on each side. Each region is grown by a texel beyond what the bilinear
 *  taps read, so rounding in the sampler can never reach a texel that was not written. */
void hem_glass_regions(const float rect[4], uint32_t fb_w, uint32_t fb_h, const uint32_t *lw,
                       const uint32_t *lh, int level, int taps, HemGlassRegions *out);

#endif
