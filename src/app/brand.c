#include "app/brand.h"

#include "app/a11y_ui.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "hem/hem.h"
#include "embed/harcorp_wordmark_png.h"

#include <math.h>
#include <stdlib.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <stb_image.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

/* A decoded RGBA image (straight alpha). */
typedef struct Pixels {
    unsigned char *px;
    int w, h;
} Pixels;

static Pixels decode(const char *data, unsigned long size, const char *what) {
    Pixels p = {NULL, 0, 0};
    int n = 0;
    p.px = stbi_load_from_memory((const unsigned char *)data, (int)size, &p.w, &p.h, &n, 4);
    if (!p.px) {
        HEM_WARN("brand: cannot decode %s", what);
        p.w = p.h = 0;
    }
    return p;
}

/* One axis of an area-average (box) reduction from `n` source samples to `m` <= n: output i
 * covers source [i n/m, (i+1) n/m) and each source sample weighs by how much of it is inside. */
static void reduce_line(const float *src, int n, int stride_in, float *dst, int m, int stride_out) {
    const double k = (double)n / (double)m;
    for (int i = 0; i < m; ++i) {
        const double a = (double)i * k, b = (double)(i + 1) * k;
        const int j0 = (int)floor(a), j1 = (int)ceil(b);
        float acc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        for (int j = j0; j < j1 && j < n; ++j) {
            const double lo = j > a ? (double)j : a, hi = j + 1 < b ? (double)(j + 1) : b;
            const float w = (float)((hi - lo) / k);
            for (int c = 0; c < 4; ++c) {
                acc[c] += w * src[(size_t)j * (size_t)stride_in + (size_t)c];
            }
        }
        for (int c = 0; c < 4; ++c) {
            dst[(size_t)i * (size_t)stride_out + (size_t)c] = acc[c];
        }
    }
}

/* `s` reduced to w x h (no larger than s) by area averaging, as straight-alpha RGBA bytes:
 * a sharp image at the exact size it is drawn, which the UI's linear sampler (no mipmaps)
 * cannot give when it shrinks an image more than about 1.5 times. NULL if out of memory. */
static unsigned char *reduce(const Pixels *s, int w, int h) {
    const size_t sw = (size_t)s->w, sh = (size_t)s->h;
    float *pre = malloc(sw * sh * 4 * sizeof(float));
    float *mid = malloc((size_t)w * sh * 4 * sizeof(float));
    float *out = malloc((size_t)w * (size_t)h * 4 * sizeof(float));
    unsigned char *px = malloc((size_t)w * (size_t)h * 4);
    if (!pre || !mid || !out || !px) {
        free(pre);
        free(mid);
        free(out);
        free(px);
        return NULL;
    }
    for (size_t i = 0; i < sw * sh; ++i) {
        const float a = (float)s->px[i * 4 + 3] / 255.0f;
        for (int c = 0; c < 3; ++c) {
            pre[i * 4 + (size_t)c] = (float)s->px[i * 4 + (size_t)c] * a;
        }
        pre[i * 4 + 3] = a;
    }
    for (size_t y = 0; y < sh; ++y) { /* across, row by row */
        reduce_line(pre + y * sw * 4, s->w, 4, mid + y * (size_t)w * 4, w, 4);
    }
    for (int x = 0; x < w; ++x) { /* then down, column by column */
        reduce_line(mid + (size_t)x * 4, s->h, w * 4, out + (size_t)x * 4, h, w * 4);
    }
    for (size_t i = 0; i < (size_t)w * (size_t)h; ++i) {
        const float a = out[i * 4 + 3];
        for (int c = 0; c < 3; ++c) {
            const float v = a > 0.0f ? out[i * 4 + (size_t)c] / a : 0.0f;
            px[i * 4 + (size_t)c] = (unsigned char)fminf(255.0f, v + 0.5f);
        }
        px[i * 4 + 3] = (unsigned char)fminf(255.0f, a * 255.0f + 0.5f);
    }
    free(pre);
    free(mid);
    free(out);
    return px;
}

/* `s` baked at w x h into image `id` of `r` (0: a new image). Larger than the source, the
 * source itself is used and the sampler enlarges it. */
static struct nk_image bake(HemUiRenderer *r, int id, const Pixels *s, int w, int h) {
    if (!s->px) {
        return nk_image_id(0);
    }
    unsigned char *px = w > 0 && h > 0 && w < s->w && h < s->h ? reduce(s, w, h) : NULL;
    if (!px) {
        return hem_ui_renderer_set_image(r, id, s->px, s->w, s->h);
    }
    const struct nk_image img = hem_ui_renderer_set_image(r, id, px, w, h);
    free(px);
    return img;
}

void hem_brand_load(HemBrand *b, HemUiRenderer *r, float scale) {
    (void)r; /* images are baked into it at their first draw */
    if (!b->src) {
        const Pixels word = decode(hem_embed_harcorp_wordmark_png,
                                   hem_embed_harcorp_wordmark_png_size, "the wordmark");
        b->src = word.px;
        b->src_w = word.w;
        b->src_h = word.h;
        /* if the image cannot be read, the artwork's own proportions (its 1035 x 147 viewBox) */
        b->wordmark_aspect = word.h > 0 ? (float)word.w / (float)word.h : 1035.0f / 147.0f;
    }
    if (!(b->scale > 0.0f) || fabsf(b->scale - scale) >= 0.01f) {
        for (int p = 0; p < HEM_BRAND_PLACES; ++p) {
            b->baked_h[p] = 0; /* bake again at the next draw, at the new size */
        }
        b->scale = scale;
    }
}

void hem_brand_free(HemBrand *b) {
    stbi_image_free(b->src);
    b->src = NULL;
    b->src_w = b->src_h = 0;
}

void hem_brand_frame_begin(HemBrand *b) {
    for (int p = 0; p < HEM_BRAND_PLACES; ++p) {
        b->drawn[p] = 0;
        b->n_beside[p] = 0;
    }
}

void hem_brand_near(HemBrand *b, HemBrandPlace place, struct nk_rect r) {
    if (b->n_beside[place] < HEM_BRAND_NEAR_MAX && r.w > 0.0f && r.h > 0.0f) {
        b->beside[place][b->n_beside[place]++] = r;
    }
}

float hem_brand_draw_wordmark(struct nk_context *ctx, HemBrand *b, HemUiRenderer *r,
                              HemBrandPlace place, float x, float y, float fit_h,
                              struct nk_rect room) {
    /* on whole pixels, so the image maps one to one onto the screen */
    x = roundf(x);
    y = roundf(y);
    const float h = roundf(fit_h), w = roundf(h * b->wordmark_aspect);
    if (b->src && (int)h != b->baked_h[place]) {
        const Pixels src = {b->src, b->src_w, b->src_h};
        b->wordmark[place] = bake(r, b->wordmark[place].handle.id, &src, (int)w, (int)h);
        b->baked_h[place] = (int)h;
    }
    if (b->wordmark[place].handle.id > 0) {
        nk_draw_image(nk_window_get_canvas(ctx), nk_rect(x, y, w, h), &b->wordmark[place],
                      hem_nk(HEM_COL_WHITE, 255));
    }
    b->drawn[place] = 1;
    b->at[place] = nk_rect(x, y, w, h);
    b->room[place] = room;
    /* one image, named as it reads: the visible text is HARCORP (WCAG 2.2 SC 2.5.3) */
    hem_a11y_ui_image(ctx, nk_rect(x, y, w, h), HEM_BRAND_WORDMARK_NAME, NULL);
    return w;
}
