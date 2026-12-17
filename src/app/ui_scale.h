/*
 * The size of text and controls (DESIGN.md, "Adaptive size"). The operating system's content
 * scale is the starting point. With the interface size on Auto, HEM fine-tunes it, within
 * HEM_UI_AUTO_MIN..MAX of it, so the base text's capital height subtends about
 * HEM_UI_ARCMIN_TARGET minutes of arc at HEM_UI_VIEW_MM, from the monitor's physical size.
 * With a size chosen (75 to 200 %), that size of the system's scale is used. Either way two
 * floors hold whenever the monitor's density is known: the capital height never falls below
 * HEM_UI_ARCMIN_MIN, and a 24 px row never below the physical size of 24 CSS reference pixels
 * (WCAG 2.2 2.5.8). Pure functions: unit.ui_scale tests them.
 *
 * The layout class (compact, regular, wide) from the window's width in logical px is here
 * too, with hysteresis so a window resized across a breakpoint does not flicker.
 */
#ifndef HEM_APP_UI_SCALE_H
#define HEM_APP_UI_SCALE_H

#define HEM_UI_VIEW_MM       600.0 /* viewing distance (ISO 9241-303 design distance) */
#define HEM_UI_ARCMIN_TARGET 21.0  /* capital height aimed at: 20 to 22 minutes of arc */
#define HEM_UI_ARCMIN_MIN    16.0  /* never below */
/* Inter's capital height per pixel of font size as HEM bakes it: Nuklear sizes a font by
 * stb_truetype's ScaleForPixelHeight, so "14 px" is ascender to descender (hhea 1984 + 494 =
 * 2478 units), and the capital (OS/2 sCapHeight 1490 units, Inter 4.1) is 1490 / 2478 of it */
#define HEM_UI_CAP_PER_PX    0.6013
#define HEM_UI_AUTO_MIN      0.80 /* Auto stays within -20 % ... */
#define HEM_UI_AUTO_MAX      1.25 /* ... and +25 % of the system's scale */
#define HEM_UI_PPI_MIN       50.0 /* a density outside 50 to 600 ppi is not believed */
#define HEM_UI_PPI_MAX       600.0
#define HEM_UI_REF_PX_DEG    0.0213 /* the CSS reference pixel's visual angle (degrees) */
#define HEM_UI_TARGET_CSS_PX 24.0   /* WCAG 2.2 2.5.8 target size, CSS px */

/** What is known of the monitor the window is on. */
typedef struct HemScreen {
    float os_scale;     /* the system's content scale (framebuffer px per logical px) */
    int mode_w, mode_h; /* its video mode */
    int mode_in_points; /* 1 when the mode is in points (macOS): physical px = points x scale */
    int mm_w, mm_h;     /* its physical size, 0 when not reported */
    int work_w, work_h; /* its work area in framebuffer px, 0 when not known */
} HemScreen;

/* The smallest window, in logical px, that the layout is proven at (gui.a11y_size): a scale
 * that would leave the monitor's work area smaller is held at the largest that doesn't */
#define HEM_UI_LEAST_W 960.0
#define HEM_UI_LEAST_H 540.0

enum {
    HEM_SCALE_PHYSICAL = 0, /* the density is known and believed */
    HEM_SCALE_NO_SIZE,      /* the monitor reports no physical size */
    HEM_SCALE_IMPLAUSIBLE   /* it reports one that can't be right (EDID junk, a projector) */
};

/** The result, and why. */
typedef struct HemScaleInfo {
    float scale;      /* framebuffer px per logical px for the UI */
    float factor;     /* scale / os_scale */
    float ppi;        /* the physical density used (0 when not known) */
    float cap_arcmin; /* the base text's capital height in minutes of arc (0 when not known) */
    int source;       /* HEM_SCALE_* */
    int floored;      /* a floor raised the scale */
    int capped;       /* the monitor's work area held it down */
    int max_pct;      /* the largest interface size in 5 % steps the work area takes */
    int pct;          /* the size in effect, in percent of the system's scale */
} HemScaleInfo;

/** Framebuffer pixels per inch of `scr` (the pixels HEM draws: on macOS the backing store,
 *  the mode in points times the scale, which a "More Space" setting draws larger than the
 *  panel and scales down), or 0 with *source set when unknown or implausible. */
double hem_screen_ppi(const HemScreen *scr, int *source);

/** The UI scale for `scr` with interface size `pct` (75 to 200 % of the system's scale; 100
 *  is exactly the system's), and, with `comfortable`, the system's scale first fine-tuned
 *  toward HEM_UI_ARCMIN_TARGET (rounded up to sixteenths) and held above the physical
 *  floors. Never past the work-area cap. `info` may be NULL. */
float hem_ui_scale_compute(const HemScreen *scr, int pct, int comfortable, HemScaleInfo *info);

/** The capital height of the base text at `scale` on a `ppi` display, minutes of arc. */
double hem_ui_cap_arcmin(double scale, double ppi);

/** Layout classes by window width in logical px. */
enum { HEM_LAYOUT_COMPACT = 0, HEM_LAYOUT_REGULAR = 1, HEM_LAYOUT_WIDE = 2 };
#define HEM_LAYOUT_COMPACT_BELOW 1200.0f /* compact under this width ... */
#define HEM_LAYOUT_WIDE_FROM     2200.0f /* ... wide from this one */
#define HEM_LAYOUT_HYSTERESIS    40.0f   /* a class holds until the width is this far past */

/** The class for logical width `w`, given the class now (`prev`, -1 for none). */
int hem_layout_class(float w, int prev);

#endif
