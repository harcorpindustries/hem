/*
 * Modern tactical widgets: icon buttons in four styles, segmented control,
 * toggle switch and status tag. Corners stay sharp (radius <= 3 px, plus a
 * 45-degree notch), hover/press states animate smoothly.
 */
#ifndef HEM_APP_UI_WIDGETS_H
#define HEM_APP_UI_WIDGETS_H

#include "app/nk.h"

typedef enum HemButtonKind {
    HEM_BTN_PRIMARY = 0, /* solid accent, dark label (main action) */
    HEM_BTN_SECONDARY,   /* raised surface, hairline border */
    HEM_BTN_DANGER       /* secondary that turns red on hover */
} HemButtonKind;

typedef enum HemIcon {
    HEM_ICON_NONE = 0,
    HEM_ICON_PLAY,
    HEM_ICON_PAUSE,
    HEM_ICON_STEP,
    HEM_ICON_RESET,
    HEM_ICON_LOAD,
    HEM_ICON_RELOAD,
    HEM_ICON_DEMO,
    HEM_ICON_MINUS,
    HEM_ICON_PLUS
} HemIcon;

/** Advance widget animations; call once per frame with the frame time in seconds. */
void hem_ui_frame(double dt);

/** Button with optional icon. `accent` is the palette colour (0xRRGGBB) of the style. */
int hem_ui_button(struct nk_context *ctx, const char *label, HemIcon icon, HemButtonKind kind,
                  unsigned accent, float scale);

/** Segmented control; returns the (possibly changed) selected index. */
int hem_ui_segmented(struct nk_context *ctx, const char *const *items, int count, int selected,
                     float scale);

/** Toggle switch with a label on its right. Returns 1 when the value changed. */
int hem_ui_toggle(struct nk_context *ctx, const char *label, int *value, float scale);

/** Small tinted tag with a status dot, e.g. "RUNNING". `blink` pulses the dot. */
void hem_ui_tag(struct nk_context *ctx, const char *text, unsigned color, int blink, float scale);

#endif
