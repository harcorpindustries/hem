#include "app/glass_region.h"

#include <math.h>

/* an interval of texels, both ends included; empty when lo > hi */
typedef struct Span {
    long lo, hi;
} Span;

/* the texels of a source `src` texels wide that a pass `dst` texels wide reads, with one
 * bilinear tap at each written texel's centre, for the written texels s */
static Span source_of(Span s, uint32_t src, uint32_t dst) {
    const double k = (double)src / (double)dst;
    Span r = {(long)floor(((double)s.lo + 0.5) * k - 0.5) - 1,
              (long)floor(((double)s.hi + 0.5) * k - 0.5) + 2};
    return r;
}

static Span grow(Span s, long n) {
    Span r = {s.lo - n, s.hi + n};
    return r;
}

static Span clamp_span(Span s, uint32_t size) {
    if (s.lo < 0) {
        s.lo = 0;
    }
    if (s.hi > (long)size - 1) {
        s.hi = (long)size - 1;
    }
    return s;
}

static HemGlassRect rect_of(Span x, Span y) {
    HemGlassRect r = {0, 0, 0, 0};
    if (x.lo > x.hi || y.lo > y.hi) {
        return r;
    }
    r.x = (uint32_t)x.lo;
    r.y = (uint32_t)y.lo;
    r.w = (uint32_t)(x.hi - x.lo + 1);
    r.h = (uint32_t)(y.hi - y.lo + 1);
    return r;
}

/* the level texels the container samples from framebuffer px [p0, p1] (a sample at p reads
 * the texels either side of p * size / fb - 0.5), with 2 px for the antialiased edge */
static Span sampled(double p0, double p1, uint32_t fb, uint32_t size) {
    const double k = (double)size / (double)fb;
    Span r = {(long)floor((p0 - 2.0) * k - 0.5) - 1, (long)floor((p1 + 2.0) * k - 0.5) + 2};
    return r;
}

void hem_glass_regions(const float rect[4], uint32_t fb_w, uint32_t fb_h, const uint32_t *lw,
                       const uint32_t *lh, int level, int taps, HemGlassRegions *out) {
    const HemGlassRect none = {0, 0, 0, 0};
    for (int k = 0; k < 8; ++k) {
        out->down[k] = none;
    }
    out->across = out->final = out->frame = none;
    if (fb_w == 0 || fb_h == 0 || level < 0 || level > 7 || rect[2] <= 0.0f || rect[3] <= 0.0f) {
        return;
    }
    const long t = (long)(taps > 0 ? taps : 0) + 1;
    /* the second pass writes what the glass samples; the first, that grown down by the taps;
     * the downsample, that grown across by the taps */
    Span fx = clamp_span(sampled(rect[0], (double)rect[0] + rect[2], fb_w, lw[level]), lw[level]);
    Span fy = clamp_span(sampled(rect[1], (double)rect[1] + rect[3], fb_h, lh[level]), lh[level]);
    out->final = rect_of(fx, fy);
    if (out->final.w == 0) { /* off the frame: nothing to blur */
        return;
    }
    Span ay = clamp_span(grow(fy, t), lh[level]);
    out->across = rect_of(fx, ay);
    Span dx = clamp_span(grow(fx, t), lw[level]);
    Span dy = ay;
    out->down[level] = rect_of(dx, dy);
    /* each level from the one above it */
    for (int k = level; k > 0; --k) {
        dx = clamp_span(source_of(dx, lw[k - 1], lw[k]), lw[k - 1]);
        dy = clamp_span(source_of(dy, lh[k - 1], lh[k]), lh[k - 1]);
        out->down[k - 1] = rect_of(dx, dy);
    }
    /* and the frame px the first downsample reads */
    out->frame = rect_of(clamp_span(source_of(dx, fb_w, lw[0]), fb_w),
                         clamp_span(source_of(dy, fb_h, lh[0]), fb_h));
}
