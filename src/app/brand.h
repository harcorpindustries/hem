/*
 * Harcorp Industries branding: the company mark and wordmark (assets/brand/, embedded at
 * build time) as UI images, and the strings that credit the company. HEM's own product mark
 * (hem_ui_draw_mark) stays separate from the company's.
 *
 * Rules (assets/brand/README.md): white on HEM's dark surfaces, proportions kept, clear space
 * of at least a quarter of the mark's height around it; only in the welcome screen's header
 * and the About sheet, never on every panel.
 */
#ifndef HEM_APP_BRAND_H
#define HEM_APP_BRAND_H

#include "app/nk.h"
#include "app/ui_render.h"

#define HEM_BRAND_COMPANY "Harcorp Industries"
#define HEM_BRAND_URL     "https://harcorp.ai"
#define HEM_BRAND_CREDIT  "HEM by Harcorp Industries"

typedef struct HemBrand {
    struct nk_image mark;     /* square, white */
    struct nk_image wordmark; /* "HARCORP INDUSTRIES", white, about 5 : 1 */
    float wordmark_aspect;    /* width / height */
} HemBrand;

/** Decode the embedded images (the mark at 256 or 64 px for the display scale, the wordmark
 *  at full or 48 px height) into `r`. Images with id 0 draw nothing if decoding fails. */
void hem_brand_load(HemBrand *b, HemUiRenderer *r, float scale);

/** Draw the mark `size` px square at (x, y). */
void hem_brand_draw_mark(struct nk_command_buffer *cv, const HemBrand *b, float x, float y,
                         float size, unsigned char alpha);
/** Draw the wordmark `height` px tall at (x, y); returns its width. */
float hem_brand_draw_wordmark(struct nk_command_buffer *cv, const HemBrand *b, float x, float y,
                              float height, unsigned char alpha);

#endif
