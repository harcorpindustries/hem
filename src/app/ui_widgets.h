/*
 * Minimal flat widgets: filled / quiet / danger buttons (optionally icon-only with a
 * tooltip), segmented control, toggle switch and status dot. No borders; surfaces are
 * separated by tone. Corners <= 8 px; hover/press states animate smoothly.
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
    HEM_ICON_PLUS,
    HEM_ICON_SAVE,
    HEM_ICON_EXPORT,
    HEM_ICON_HOME,
    HEM_ICON_UNDO,
    HEM_ICON_REDO
} HemIcon;

/** Advance widget animations; call once per frame with the frame time in seconds. */
void hem_ui_frame(double dt);

/** Note where the left button went down; call once per frame after the input is fed. A
 *  widget acts only when the press started on it and is let go over it. */
void hem_ui_input(const struct nk_context *ctx);
/** 1 when the left button was released over `r` this frame after being pressed inside it. */
int hem_ui_clicked(const struct nk_context *ctx, struct nk_rect r);

/** Button with optional icon. `accent` is the palette colour (0xRRGGBB) of the style. */
int hem_ui_button(struct nk_context *ctx, const char *label, HemIcon icon, HemButtonKind kind,
                  unsigned accent, float scale);

/** Square icon-only button with a tooltip on hover. */
int hem_ui_icon_button(struct nk_context *ctx, HemIcon icon, HemButtonKind kind, unsigned accent,
                       const char *tooltip, float scale);

/** Segmented control; returns the (possibly changed) selected index. */
int hem_ui_segmented(struct nk_context *ctx, const char *const *items, int count, int selected,
                     float scale);

/** Toggle switch with a label on its right. Returns 1 when the value changed. */
int hem_ui_toggle(struct nk_context *ctx, const char *label, int *value, float scale);

/** Clickable card: optional kicker line in `kicker_color`, a title, and a dim body that
 *  wraps onto as many lines as fit. Returns 1 when clicked. */
int hem_ui_card(struct nk_context *ctx, const char *kicker, unsigned kicker_color,
                const char *title, const char *body, float scale);

/** Note: a status dot followed by body text wrapped over several lines. Give the row the
 *  height from hem_ui_note_height for the row's width. */
void hem_ui_note(struct nk_context *ctx, const char *text, unsigned color, float scale);
float hem_ui_note_height(struct nk_context *ctx, const char *text, float width, float scale);

/** Status dot followed by text, e.g. "Running". `blink` pulses the dot. */
void hem_ui_tag(struct nk_context *ctx, const char *text, unsigned color, int blink, float scale);

#endif
