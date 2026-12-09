#include "app/brand.h"

#include "hem/hem.h"
#include "embed/harcorp_mark_256_png.h"
#include "embed/harcorp_mark_64_png.h"
#include "embed/harcorp_wordmark_48_png.h"
#include "embed/harcorp_wordmark_png.h"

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

static struct nk_image load(HemUiRenderer *r, const char *data, unsigned long size,
                            const char *what) {
    int w = 0, h = 0, n = 0;
    unsigned char *px =
        stbi_load_from_memory((const unsigned char *)data, (int)size, &w, &h, &n, 4);
    if (!px) {
        HEM_WARN("brand: cannot decode %s", what);
        return nk_image_id(0);
    }
    struct nk_image img = hem_ui_renderer_add_image(r, px, w, h);
    stbi_image_free(px);
    return img;
}

void hem_brand_load(HemBrand *b, HemUiRenderer *r, float scale) {
    /* the mark is drawn at most about 56 logical px: 256 px covers it up to scale 4 */
    b->mark = scale > 1.0f ? load(r, hem_embed_harcorp_mark_256_png,
                                  hem_embed_harcorp_mark_256_png_size, "the mark")
                           : load(r, hem_embed_harcorp_mark_64_png,
                                  hem_embed_harcorp_mark_64_png_size, "the mark");
    /* the wordmark at 12 to 16 logical px: the 48 px version up to scale 3, else full size */
    b->wordmark = scale <= 3.0f ? load(r, hem_embed_harcorp_wordmark_48_png,
                                       hem_embed_harcorp_wordmark_48_png_size, "the wordmark")
                                : load(r, hem_embed_harcorp_wordmark_png,
                                       hem_embed_harcorp_wordmark_png_size, "the wordmark");
    b->wordmark_aspect = b->wordmark.h > 0 ? (float)b->wordmark.w / (float)b->wordmark.h : 5.0f;
}

void hem_brand_draw_mark(struct nk_command_buffer *cv, const HemBrand *b, float x, float y,
                         float size, unsigned char alpha) {
    if (b->mark.handle.id > 0) {
        nk_draw_image(cv, nk_rect(x, y, size, size), &b->mark, nk_rgba(255, 255, 255, alpha));
    }
}

float hem_brand_draw_wordmark(struct nk_command_buffer *cv, const HemBrand *b, float x, float y,
                              float height, unsigned char alpha) {
    const float w = height * b->wordmark_aspect;
    if (b->wordmark.handle.id > 0) {
        nk_draw_image(cv, nk_rect(x, y, w, height), &b->wordmark, nk_rgba(255, 255, 255, alpha));
    }
    return w;
}
