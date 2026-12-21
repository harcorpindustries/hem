/*
 * Design tokens: typography, the layout grid and the data colours, plus the generated Harc
 * tokens (theme_tokens.h: colours, radii, spacing, glass, shadow, motion, focus ring). The
 * single source of truth for every colour, type size, radius and spacing used by the UI,
 * viewport and plots (DESIGN.md). unit.ui_tokens checks that the app's code uses them.
 */
#ifndef HEM_APP_THEME_H
#define HEM_APP_THEME_H

typedef struct HemRgba {
    unsigned char r, g, b, a;
} HemRgba;

#define HEM_RGB(hex)                                                                               \
    ((HemRgba){(unsigned char)(((hex) >> 16) & 0xFF), (unsigned char)(((hex) >> 8) & 0xFF),        \
               (unsigned char)((hex) & 0xFF), 255})

/* colours, radii, the 4 px grid, glass, shadow, motion and the focus ring: generated from the
 * Harc design-token map (docs/design/harc-tokens.json, tools/design_tokens.py) */
#include "app/theme_tokens.h"

/* the components' sizes, opacities and data colours, by role */
#include "app/theme_roles.h"

/* typography (ISO 9241-112:2025 and 9241-125:2017: a few sizes, one face per role). The base
 * size in logical px, then each role as a multiple of it; all are multiplied by the display
 * scale. DESIGN.md, "Typography" */
#define HEM_TYPE_BASE    14.0f /* Inter Regular: labels, buttons, rows, properties */
#define HEM_TYPE_TITLE   1.05f /* Inter Medium: section titles */
#define HEM_TYPE_SMALL   0.86f /* Inter Regular: dense captions, plot ticks */
#define HEM_TYPE_MONO    0.92f /* JetBrains Mono: live values, readouts, the log */
#define HEM_TYPE_DISPLAY 1.75f /* Inter Medium: tour captions */
#define HEM_TYPE_LEAD    1.22f /* Inter Regular: tour caption subtitles */

/* hairline and stroke widths (logical px) */
#define HEM_UI_HAIRLINE 1.0f

/* the timeline's scrubber (logical px; DESIGN.md, "Timeline") */
#define HEM_UI_SCRUB_TRACK  4.0f  /* the track */
#define HEM_UI_SCRUB_THUMB  18.0f /* the round thumb, across */
#define HEM_UI_SCRUB_TICK_H 12.0f /* the loop's ticks, high; markers sit just above them */
#define HEM_UI_SCRUB_LOOP   8.0f  /* the track inside the loop: twice as thick */
#define HEM_UI_SCRUB_TICK   2.0f  /* the loop's in and out ticks, wide (the thumb's height) */
#define HEM_UI_SCRUB_MARKER 8.0f  /* a marker's diamond, across, above the track */

/* categorical colours: probe and S-parameter traces, in order, and particle species. Every
 * pair stays apart (CIEDE2000 >= 10) for protanopia, deuteranopia and tritanopia as well as
 * normal vision (unit.colormap_cvd). The species set is the Okabe-Ito palette (Okabe and Ito
 * 2008, "Color Universal Design"). Traces are also used as text: >= 4.5:1 on the panel. */
#define HEM_TRACE_COUNT 6
#define HEM_TRACE_COLORS                                                                           \
    { 0x5BFF8F, 0xFFB000, 0x7FC8FF, 0xFF5E9C, 0xC9D9CE, 0x9C7BFF }
#define HEM_SPECIES_COLORS                                                                         \
    { 0x56B4E9, 0xE69F00, 0x009E73, 0xF0E442, 0xCC79A7, 0xD55E00 }

/* the welcome screen's background (DESIGN.md, "Start screen"; src/app/welcome_bg.c): soft
 * light drifting under the page's glass, never seen except through it. Decoration, not data
 * and not chrome: no meaning rides on these colours, and the adaptive glass tint keeps the
 * page's text at 4.5:1 over any of them (unit.welcome_bg). Each light is its colour at its
 * centre and, from 60 % of its radius, its edge colour, fading out at its rim. */
#define HEM_COL_WELCOME_TOP       0x10131C /* the sky: lightest at the top centre */
#define HEM_COL_WELCOME_BASE      0x050506 /* ... fading to this */
#define HEM_COL_WELCOME_WARM      0xFFB040 /* the warm light, upper left */
#define HEM_COL_WELCOME_WARM_EDGE 0xFF9F0A
#define HEM_COL_WELCOME_COOL      0x5AD2EB /* the cool light, right */
#define HEM_COL_WELCOME_COOL_EDGE 0x40C8E0
#define HEM_COL_WELCOME_DEEP      0x788CFF /* the deep light, bottom */
#define HEM_COL_WELCOME_RING      0xFFFFFF /* the slow ripples */
#define HEM_A_WELCOME_WARM        0.80f    /* opacity at the centre ... */
#define HEM_A_WELCOME_WARM_EDGE   0.25f    /* ... and at 60 % of the radius */
#define HEM_A_WELCOME_COOL        0.75f
#define HEM_A_WELCOME_COOL_EDGE   0.22f
#define HEM_A_WELCOME_DEEP        0.45f
#define HEM_A_WELCOME_RING        0.10f  /* the first ripple; the second is 0.8 of it */
#define HEM_UI_WELCOME_RING_R     320.0f /* a ripple's radius (logical px) ... */
#define HEM_UI_WELCOME_RING_GAP   30.0f  /* ... its rings' spacing ... */
#define HEM_UI_WELCOME_RING_W     1.5f   /* ... and their width */

/* layout grid (logical px; multiplied by the display scale). Everything sits on a 4 px base
 * unit: see "Spacing and layout" in DESIGN.md */
#define HEM_UI_UNIT      4.0f
#define HEM_UI_PAD_X     16.0f /* panel padding, left and right */
#define HEM_UI_PAD_Y     12.0f /* panel padding, top and bottom */
#define HEM_UI_GAP       8.0f  /* between widgets, across and down; between panels */
#define HEM_UI_ROW       24.0f /* control rows: buttons, fields, combos, toggles, list rows */
#define HEM_UI_ROW_KV    20.0f /* key-value rows */
#define HEM_UI_ROW_TITLE 28.0f /* section titles (text sits on the bottom 4 px) */
#define HEM_UI_LABEL_W   72.0f /* label column of label + control rows */
#define HEM_UI_INSET     16.0f /* viewport overlays from the viewport's left and right edge */
#define HEM_UI_INSET_Y   12.0f /* ... and from its top and bottom edge */
#define HEM_UI_BAR_H     44.0f /* top bar */
#define HEM_UI_MENU_ROW  28.0f /* menu item */
#define HEM_UI_ICON_GAP  8.0f  /* icon to text */

/* the Harcorp wordmark (src/app/brand_fit.c, assets/brand/README.md): HARCORP alone, its
 * capitals the full height of the image, sized for a desktop screen seen from 50 to 70 cm.
 * Never under HEM_UI_BRAND_MIN_H, twice the capitals of HEM's smallest text (ISO
 * 9241-303:2011 5.5.4, character height); when room is short the padding shrinks first */
#define HEM_UI_BRAND_MIN_H        16.0f /* the least height, anywhere */
#define HEM_UI_BRAND_HEADER_H     16.0f /* welcome header, window 1280 logical px wide or less */
#define HEM_UI_BRAND_HEADER_MAX_H 20.0f /* ... 1600 or more (1 px per 80 px between) */
#define HEM_UI_BRAND_ABOUT_H      24.0f /* About sheet */
#define HEM_UI_BRAND_GAP          20.0f /* header: the version to the hairline */
#define HEM_UI_BRAND_GAP_TIGHT    12.0f /* ... when room is short */
#define HEM_UI_BRAND_PAD          16.0f /* header: the hairline to the wordmark */
#define HEM_UI_BRAND_PAD_TIGHT    8.0f  /* ... when room is short */

static inline float hem_theme_radius(float r) {
    if (r < 0.0f) {
        return 0.0f;
    }
    return r > HEM_UI_RADIUS_MAX ? HEM_UI_RADIUS_MAX : r;
}

static inline double hem_theme_channel(unsigned hex, int shift) {
    return (double)((hex >> shift) & 0xFF) / 255.0;
}

#endif
