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

/* palette (minimal / flat: surfaces separated by spacing and tone, not borders) */
#define HEM_COL_BG       0x090B0A /* app background */
#define HEM_COL_PANEL    0x111514 /* panel surface */
#define HEM_COL_HEADER   0x161B19 /* raised surface: inputs, idle controls */
#define HEM_COL_BORDER   0x1F2623 /* hairlines where a divider is still needed */
#define HEM_COL_HOVER    0x1D2421 /* control hover */
#define HEM_COL_PRESSED  0x262E2A /* control pressed / selected */
#define HEM_COL_TITLE    0xE7EEEA /* titles and primary text */
#define HEM_COL_ACCENT   0x5BFF8F /* green: primary actions, active state */
#define HEM_COL_WARN     0xFFB000 /* amber: running, warnings */
#define HEM_COL_ALERT    0xFF5D54 /* red: errors, instability (>= 4.5:1 on every surface) */
#define HEM_COL_TEXT     0xB9C6BF /* body text */
#define HEM_COL_TEXT_DIM 0x8B9791 /* secondary labels (>= 4.5:1 on every surface) */

/* categorical colours: probe and S-parameter traces, in order, and particle species. Every
 * pair stays apart (CIEDE2000 >= 10) for protanopia, deuteranopia and tritanopia as well as
 * normal vision (unit.colormap_cvd). The species set is the Okabe-Ito palette (Okabe and Ito
 * 2008, "Color Universal Design"). Traces are also used as text: >= 4.5:1 on the panel. */
#define HEM_TRACE_COUNT 6
#define HEM_TRACE_COLORS                                                                           \
    { 0x5BFF8F, 0xFFB000, 0x7FC8FF, 0xFF5E9C, 0xC9D9CE, 0x9C7BFF }
#define HEM_SPECIES_COLORS                                                                         \
    { 0x56B4E9, 0xE69F00, 0x009E73, 0xF0E442, 0xCC79A7, 0xD55E00 }

/* shape: radius never exceeds 12px; the minimal style uses at most 8px */
#define HEM_UI_RADIUS_MAX 12.0f
#define HEM_UI_R0         0.0f /* full-bleed areas */
#define HEM_UI_R_SM       6.0f /* buttons, inputs, toggles */
#define HEM_UI_R_MD       8.0f /* panels, cards, popups */
#define HEM_UI_R_LG       8.0f /* dialogs */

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
