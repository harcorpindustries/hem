/*
 * Harcorp Industries branding: the HARCORP wordmark (assets/brand/harcorp_wordmark.png,
 * rasterised from harcorp_wordmark.svg and embedded at build time) as a UI image, and the
 * strings that credit the company. The logo is the word HARCORP alone, with no symbol; the
 * full name stays in text (the credit line, the copyright, the window title). HEM's own
 * product mark (hem_ui_draw_mark) is separate.
 *
 * Rules (assets/brand/README.md): white at full opacity on HEM's dark surfaces, proportions
 * kept, clear space of at least half the wordmark's height around it, never under 16 px tall;
 * only in the welcome screen's header and the About sheet, never on every panel.
 */
#ifndef HEM_APP_BRAND_H
#define HEM_APP_BRAND_H

#include "app/nk.h"
#include "app/ui_render.h"

#define HEM_BRAND_COMPANY "Harcorp Industries"
#define HEM_BRAND_URL     "https://harcorp.ai"
#define HEM_BRAND_CREDIT  "HEM by Harcorp Industries"
/* the wordmark image's accessible name: the text it shows (WCAG 2.2 SC 2.5.3, Label in Name) */
#define HEM_BRAND_WORDMARK_NAME "Harcorp"

/** Where the wordmark is drawn; each place has its own size (HEM_UI_BRAND_* in theme.h). */
typedef enum HemBrandPlace {
    HEM_BRAND_HEADER, /* the welcome screen's header: 16 px tall */
    HEM_BRAND_ABOUT,  /* the About sheet: 24 px tall */
    HEM_BRAND_PLACES
} HemBrandPlace;

typedef struct HemBrand {
    /* baked at the exact pixel size of each place for the display scale, so it stays crisp
     * (the UI sampler has no mipmaps) */
    struct nk_image wordmark[HEM_BRAND_PLACES]; /* "HARCORP", white */
    float wordmark_aspect;                      /* width / height */
    float scale;                                /* the display scale it was baked for */
} HemBrand;

/** Decode the embedded wordmark and bake it at each place's size for `scale` into `r`.
 *  Called again when the display scale changes; it replaces the images in place. Images with
 *  id 0 draw nothing if decoding fails. */
void hem_brand_load(HemBrand *b, HemUiRenderer *r, float scale);

/** The wordmark's width and height at `place` in pixels. */
float hem_brand_wordmark_width(const HemBrand *b, HemBrandPlace place, float scale);
float hem_brand_wordmark_height(HemBrandPlace place, float scale);

/** Draw the wordmark with its top left at (x, y) and add it to the screen-reader tree as one
 *  image named "Harcorp" (HEM_BRAND_WORDMARK_NAME). Returns its width. */
float hem_brand_draw_wordmark(struct nk_context *ctx, const HemBrand *b, HemBrandPlace place,
                              float x, float y, float scale);

#endif
