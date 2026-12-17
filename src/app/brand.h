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

#include "app/brand_fit.h"
#include "app/nk.h"
#include "app/ui_render.h"

#define HEM_BRAND_COMPANY "Harcorp Industries"
#define HEM_BRAND_URL     "https://harcorp.ai"
#define HEM_BRAND_CREDIT  "HEM by Harcorp Industries"
/* the wordmark image's accessible name: the text it shows (WCAG 2.2 SC 2.5.3, Label in Name) */
#define HEM_BRAND_WORDMARK_NAME "Harcorp"

/** Where the wordmark is drawn; each place has its own size (HEM_UI_BRAND_* in theme.h and
 *  the rules of brand_fit.h). */
typedef enum HemBrandPlace {
    HEM_BRAND_HEADER, /* the welcome screen's header: 16 to 20 logical px, with the window */
    HEM_BRAND_ABOUT,  /* the About sheet: 24 logical px */
    HEM_BRAND_PLACES
} HemBrandPlace;

#define HEM_BRAND_NEAR_MAX 8 /* things drawn next to the wordmark, for --brand-check */

typedef struct HemBrand {
    /* baked at the exact pixel size it is drawn at each place, again whenever that size
     * changes (window, display scale, interface size), so it stays crisp: the UI sampler has
     * no mipmaps */
    struct nk_image wordmark[HEM_BRAND_PLACES]; /* "HARCORP", white */
    int baked_h[HEM_BRAND_PLACES];              /* the px height it was baked at; 0: none */
    unsigned char *src;                         /* the decoded image (RGBA), kept to re-bake */
    int src_w, src_h;
    float wordmark_aspect; /* width / height */
    float scale;           /* the display scale last seen */
    /* this frame, for the size and overlap check (`hem --brand-check`): where the wordmark was
     * drawn, the room it was given and what was drawn next to it, in px */
    int drawn[HEM_BRAND_PLACES];
    struct nk_rect at[HEM_BRAND_PLACES], room[HEM_BRAND_PLACES];
    struct nk_rect beside[HEM_BRAND_PLACES][HEM_BRAND_NEAR_MAX];
    int n_beside[HEM_BRAND_PLACES];
} HemBrand;

/** Decode the embedded wordmark once (into `r`'s images as they are needed) and note the
 *  display scale; when it changes, every place is baked again at its next draw. Images with
 *  id 0 draw nothing if decoding fails. */
void hem_brand_load(HemBrand *b, HemUiRenderer *r, float scale);
/** Free the decoded image (the baked ones belong to the renderer). */
void hem_brand_free(HemBrand *b);

/** Forget the last frame's drawing (before the panels are built). */
void hem_brand_frame_begin(HemBrand *b);
/** Something drawn next to the wordmark at `place` this frame (a label, a button), which it
 *  must not overlap. */
void hem_brand_near(HemBrand *b, HemBrandPlace place, struct nk_rect r);

/** Draw the wordmark `fit_h` px tall (from hem_brand_fit) with its top left at (x, y), inside
 *  `room`, baking it into `r` first if that size is new, and add it to the screen-reader tree
 *  as one image named "Harcorp" (HEM_BRAND_WORDMARK_NAME). Returns its width. */
float hem_brand_draw_wordmark(struct nk_context *ctx, HemBrand *b, HemUiRenderer *r,
                              HemBrandPlace place, float x, float y, float fit_h,
                              struct nk_rect room);

#endif
