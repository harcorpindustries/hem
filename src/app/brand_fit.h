/*
 * How big the HARCORP wordmark is drawn: from the window, the display scale (100 to 300 %)
 * and the interface size (100 to 200 %), without a window or a GPU, so the rules can be
 * tested on their own (tests/unit/test_brand_fit.c).
 *
 * Rules (assets/brand/README.md, DESIGN.md "Brand"):
 *  - the sizes are for a desktop screen seen from about 50 to 70 cm, in logical px (the app's
 *    px over its scale);
 *  - the welcome header's wordmark grows with the window, HEM_UI_BRAND_HEADER_H at 1280
 *    logical px wide or less to HEM_UI_BRAND_HEADER_MAX_H at 1600 or more;
 *  - when the room runs short, the padding around it shrinks first (to its tight value),
 *    then the wordmark, but never below HEM_UI_BRAND_MIN_H; if even that does not fit it is
 *    left out, never clipped, squeezed or drawn over something else;
 *  - whole pixels, the width from the artwork's proportions, so the baked image maps one to
 *    one onto the screen.
 */
#ifndef HEM_APP_BRAND_FIT_H
#define HEM_APP_BRAND_FIT_H

typedef struct HemBrandFit {
    int show;  /* 0: no room even at the least size; draw nothing */
    int tight; /* 1: the padding was shrunk to its tight value */
    float h;   /* the wordmark's height in px (whole) */
    float w;   /* its width in px (whole) */
} HemBrandFit;

/** The welcome header's preferred wordmark height in logical px for a window `view_w`
 *  logical px wide. */
float hem_brand_header_h(float view_w);

/** Fit a wordmark of proportions `aspect` (width / height) into `room` px across, after
 *  `lead` logical px of padding (or `lead_tight` when space is short), at `scale` px per
 *  logical px: `pref_h` logical px tall if it fits, never under `min_h`. */
HemBrandFit hem_brand_fit(float pref_h, float min_h, float aspect, float room, float lead,
                          float lead_tight, float scale);

#endif
