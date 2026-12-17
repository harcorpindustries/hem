/*
 * The glass blur drawn only where a container needs it (src/app/glass_region.h).
 *
 * A model of the GPU chain in doubles (shaders/glass.wgsl: fs_down's one bilinear tap at each
 * texel's centre, fs_blur's taps along one axis, the clamp-to-edge sampler) blurs random
 * frames twice: over the whole of every level, as HEM did, and only inside the regions, with
 * every other texel NaN. Wherever the container samples its backdrop (its rectangle and the
 * pixel beyond each edge, as fs_glass and fs_measure do) the two must be the same number, so
 * the regions never leave out a texel a pass reads, even at a weight of zero; and the regions
 * must stay near the container's size, which is the saving.
 */
#include "hem_test.h"

#include "app/glass_region.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define LEVELS 4

typedef struct Img {
    int w, h;
    double *p;
} Img;

static Img img_new(int w, int h, double fill) {
    Img m = {w, h, malloc(sizeof(double) * (size_t)w * (size_t)h)};
    for (int i = 0; i < w * h; ++i) {
        m.p[i] = fill;
    }
    return m;
}

static double texel(const Img *m, int x, int y) {
    x = x < 0 ? 0 : (x >= m->w ? m->w - 1 : x);
    y = y < 0 ? 0 : (y >= m->h ? m->h - 1 : y);
    return m->p[y * m->w + x];
}

/* the bilinear sampler at normalized (u, v), clamp to edge */
static double sample(const Img *m, double u, double v) {
    const double x = u * m->w - 0.5, y = v * m->h - 0.5;
    const double x0 = floor(x), y0 = floor(y);
    const double fx = x - x0, fy = y - y0;
    const int i = (int)x0, j = (int)y0;
    return (1 - fy) * ((1 - fx) * texel(m, i, j) + fx * texel(m, i + 1, j)) +
           fy * ((1 - fx) * texel(m, i, j + 1) + fx * texel(m, i + 1, j + 1));
}

static int inside(const HemGlassRect *r, int x, int y) {
    return r && x >= (int)r->x && y >= (int)r->y && x < (int)(r->x + r->w) &&
           y < (int)(r->y + r->h);
}

/* fs_down into dst from src, at the texels of r (NULL: all) */
static void down(Img *dst, const Img *src, const HemGlassRect *r) {
    for (int y = 0; y < dst->h; ++y) {
        for (int x = 0; x < dst->w; ++x) {
            if (!r || inside(r, x, y)) {
                dst->p[y * dst->w + x] = sample(src, (x + 0.5) / dst->w, (y + 0.5) / dst->h);
            }
        }
    }
}

/* fs_blur along (dx, dy) */
static void blur(Img *dst, const Img *src, int dx, int dy, double sigma, int taps,
                 const HemGlassRect *r) {
    for (int y = 0; y < dst->h; ++y) {
        for (int x = 0; x < dst->w; ++x) {
            if (r && !inside(r, x, y)) {
                continue;
            }
            double acc = 0.0, ws = 0.0;
            for (int k = -taps; k <= taps; ++k) {
                const double w = exp(-0.5 * k * k / (sigma * sigma));
                acc += w * sample(src, (x + 0.5) / src->w + (double)dx * k / src->w,
                                  (y + 0.5) / src->h + (double)dy * k / src->h);
                ws += w;
            }
            dst->p[y * dst->w + x] = acc / ws;
        }
    }
}

/* the chain down to `level`, then the Gaussian; regions or the whole of each level */
static Img chain(const Img *frame, int level, double sigma, int taps, const HemGlassRegions *g) {
    Img lv[LEVELS];
    for (int k = 0; k <= level; ++k) {
        lv[k] = img_new(frame->w >> (k + 1), frame->h >> (k + 1), g ? NAN : 0.0);
        down(&lv[k], k ? &lv[k - 1] : frame, g ? &g->down[k] : NULL);
    }
    Img tmp = img_new(lv[level].w, lv[level].h, g ? NAN : 0.0);
    blur(&tmp, &lv[level], 1, 0, sigma, taps, g ? &g->across : NULL);
    Img out = img_new(lv[level].w, lv[level].h, g ? NAN : 0.0);
    blur(&out, &tmp, 0, 1, sigma, taps, g ? &g->final : NULL);
    for (int k = 0; k <= level; ++k) {
        free(lv[k].p);
    }
    free(tmp.p);
    return out;
}

static unsigned g_seed = 12345u;
static double rnd(void) {
    g_seed = g_seed * 1664525u + 1013904223u;
    return (double)(g_seed >> 8) / (double)(1u << 24);
}

/* random frames, containers, levels and blurs: the restricted chain gives the same samples */
static void test_same_samples(void) {
    int cases = 0, bad = 0;
    double saved = 0.0;
    for (int c = 0; c < 120; ++c) {
        const int fw = 64 + (int)(rnd() * 140), fh = 48 + (int)(rnd() * 100);
        Img frame = img_new(fw, fh, 0.0);
        for (int i = 0; i < fw * fh; ++i) {
            frame.p[i] = rnd();
        }
        const int level = (int)(rnd() * LEVELS) % LEVELS;
        const double sigma = 0.5 + rnd() * 5.5;
        const int taps = (int)ceil(3.0 * sigma);
        /* a container anywhere, partly off the frame now and then */
        const float rect[4] = {
            (float)floor(rnd() * fw * 1.1 - fw * 0.1), (float)floor(rnd() * fh * 1.1 - fh * 0.1),
            (float)floor(4 + rnd() * fw * 0.6), (float)floor(4 + rnd() * fh * 0.6)};
        uint32_t lw[LEVELS], lh[LEVELS];
        for (int k = 0; k < LEVELS; ++k) {
            lw[k] = (uint32_t)(fw >> (k + 1));
            lh[k] = (uint32_t)(fh >> (k + 1));
        }
        HemGlassRegions g;
        hem_glass_regions(rect, (uint32_t)fw, (uint32_t)fh, lw, lh, level, taps, &g);
        Img full = chain(&frame, level, sigma, taps, NULL);
        /* the restricted chain sees the frame only inside g.frame: what HEM may draw over
         * outside it before the blur does not change the blur (src/app/glass.c groups) */
        Img seen = img_new(fw, fh, NAN);
        for (int y = 0; y < fh; ++y) {
            for (int x = 0; x < fw; ++x) {
                if (inside(&g.frame, x, y)) {
                    seen.p[y * fw + x] = frame.p[y * fw + x];
                }
            }
        }
        Img part = chain(&seen, level, sigma, taps, &g);
        free(seen.p);
        /* every pixel the container covers, and one beyond each edge, at fs_glass's sample */
        for (int py = (int)rect[1] - 1; py <= (int)(rect[1] + rect[3]); ++py) {
            for (int px = (int)rect[0] - 1; px <= (int)(rect[0] + rect[2]); ++px) {
                if (px < 0 || py < 0 || px >= fw || py >= fh) {
                    continue;
                }
                const double u = (px + 0.5) / fw, v = (py + 0.5) / fh;
                const double a = sample(&full, u, v), b = sample(&part, u, v);
                ++cases;
                if (!(a == b)) {
                    if (++bad < 5) {
                        fprintf(stderr,
                                "frame %dx%d level %d rect %g,%g %gx%g: px %d,%d %g vs %g\n", fw,
                                fh, level, rect[0], rect[1], rect[2], rect[3], px, py, a, b);
                    }
                }
            }
        }
        const double whole = (double)lw[0] * lh[0];
        double drawn = (double)g.down[0].w * g.down[0].h;
        saved += 1.0 - drawn / whole;
        free(frame.p);
        free(full.p);
        free(part.p);
    }
    printf("glass regions: %d samples compared, %d differ; the first downsample draws %.0f %% "
           "less on average\n",
           cases, bad, 100.0 * saved / 120.0);
    CHECK(cases > 10000);
    CHECK(bad == 0);
}

/* a small container far from the edges blurs a small part of a large frame */
static void test_small_container(void) {
    const uint32_t lw[LEVELS] = {800, 400, 200, 100}, lh[LEVELS] = {450, 225, 112, 56};
    const float rect[4] = {700.0f, 400.0f, 200.0f, 44.0f};
    HemGlassRegions g;
    hem_glass_regions(rect, 1600, 900, lw, lh, 2, 11, &g);
    /* level 2 is 8 px a texel: 25 x 6 texels, a few more for the taps and the sampler */
    CHECK(g.final.w >= 25 && g.final.w <= 25 + 8);
    CHECK(g.final.h >= 6 && g.final.h <= 6 + 8);
    CHECK(g.across.w == g.final.w && g.across.h <= g.final.h + 2 * 12);
    CHECK(g.down[2].w <= g.final.w + 2 * 12);
    CHECK((double)g.down[0].w * g.down[0].h < 0.15 * 800.0 * 450.0);
    /* off the frame: nothing */
    const float off[4] = {2000.0f, 10.0f, 100.0f, 100.0f};
    hem_glass_regions(off, 1600, 900, lw, lh, 2, 11, &g);
    CHECK(g.final.w == 0 && g.across.w == 0 && g.down[0].w == 0);
}

int main(void) {
    RUN_TEST(test_same_samples);
    RUN_TEST(test_small_container);
    return TEST_EXIT();
}
