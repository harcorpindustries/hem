/*
 * Harcorp Industries branding: the company mark and one-line lockup (assets/brand/, embedded
 * at build time) as UI images, and the strings that credit the company. HEM's own product
 * mark (hem_ui_draw_mark) stays separate from the company's.
 *
 * Rules (assets/brand/README.md): white on HEM's dark surfaces, proportions kept, clear space
 * of at least a quarter of the mark's height around it; only in the welcome screen's header
 * and the About sheet, never on every panel. The app draws the one-line lockup
 * (harcorp_wordmark_line.png: HARCORP, then INDUSTRIES at half its height), so INDUSTRIES
 * stays at least 8 px tall; the stacked wordmark would make it 2 px at these sizes.
 */
#ifndef HEM_APP_BRAND_H
#define HEM_APP_BRAND_H

#include "app/nk.h"
#include "app/ui_render.h"

#define HEM_BRAND_COMPANY "Harcorp Industries"
#define HEM_BRAND_URL     "https://harcorp.ai"
#define HEM_BRAND_CREDIT  "HEM by Harcorp Industries"

/** Where the lockup is drawn; each place has its own size (HEM_UI_BRAND_* in theme.h). */
typedef enum HemBrandPlace {
    HEM_BRAND_HEADER, /* the welcome screen's header: mark 20 px, wordmark 16 px */
    HEM_BRAND_ABOUT,  /* the About sheet: mark 40 px, wordmark 20 px */
    HEM_BRAND_PLACES
} HemBrandPlace;

typedef struct HemBrand {
    /* baked at the exact pixel size of each place for the display scale, so they stay crisp
     * (the UI sampler has no mipmaps) */
    struct nk_image mark[HEM_BRAND_PLACES];     /* square, white */
    struct nk_image wordmark[HEM_BRAND_PLACES]; /* "HARCORP INDUSTRIES" on one line, white */
    float wordmark_aspect;                      /* width / height */
    float scale;                                /* the display scale they were baked for */
} HemBrand;

/** Decode the embedded images and bake them at each place's size for `scale` into `r`.
 *  Called again when the display scale changes; it replaces the images in place. Images with
 *  id 0 draw nothing if decoding fails. */
void hem_brand_load(HemBrand *b, HemUiRenderer *r, float scale);

/** The lockup's width at `place` in pixels: mark, gap and wordmark. */
float hem_brand_lockup_width(const HemBrand *b, HemBrandPlace place, float scale);

/** Draw the lockup (the mark, then the wordmark centred on it) with its top left at (x, y),
 *  and add it to the screen-reader tree as an image named "Harcorp Industries". Returns its
 *  width. */
float hem_brand_draw_lockup(struct nk_context *ctx, const HemBrand *b, HemBrandPlace place, float x,
                            float y, float scale);

#endif
