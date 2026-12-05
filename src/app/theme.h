/*
 * Tactical theme palette and shape scale. Single source of truth for every
 * color and corner radius used by the UI, viewport and plots.
 */
#ifndef HEM_APP_THEME_H
#define HEM_APP_THEME_H

typedef struct HemRgba {
    unsigned char r, g, b, a;
} HemRgba;

#define HEM_RGB(hex)                                                                               \
    ((HemRgba){(unsigned char)(((hex) >> 16) & 0xFF), (unsigned char)(((hex) >> 8) & 0xFF),        \
               (unsigned char)((hex) & 0xFF), 255})

/* palette */
#define HEM_COL_BG         0x07090A /* window background */
#define HEM_COL_PANEL      0x0D1110 /* panel body */
#define HEM_COL_HEADER     0x121815 /* panel header */
#define HEM_COL_BORDER     0x1F2A24 /* 1px borders / dividers */
#define HEM_COL_ACCENT     0x5BFF8F /* phosphor green: highlights, active */
#define HEM_COL_WARN       0xFFB000 /* amber: running, warnings, selection */
#define HEM_COL_ALERT      0xFF3B30 /* red: errors, instability */
#define HEM_COL_TEXT       0x9DB5A5 /* body text */
#define HEM_COL_TEXT_DIM   0x4A5A50 /* disabled */

/* shape: pointy UI, radius never exceeds 12px */
#define HEM_UI_RADIUS_MAX 12.0f
#define HEM_UI_R0         0.0f  /* panels, viewport, plots, status bar */
#define HEM_UI_R_SM       2.0f  /* buttons, inputs, toggles */
#define HEM_UI_R_MD       6.0f  /* popups, tooltips, combos */
#define HEM_UI_R_LG       12.0f /* modal dialogs only */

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
