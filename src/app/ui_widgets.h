/*
 * Minimal flat widgets: filled / quiet / danger buttons (optionally icon-only with a
 * tooltip), segmented control, toggle switch and status dot. No borders; surfaces are
 * separated by tone. Corners <= 8 px; hover/press states animate smoothly.
 */
#ifndef HEM_APP_UI_WIDGETS_H
#define HEM_APP_UI_WIDGETS_H

#include <stddef.h>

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
    HEM_ICON_REDO,
    HEM_ICON_CHEVRON_LEFT,
    HEM_ICON_CHEVRON_RIGHT,
    HEM_ICON_CHEVRON_UP,
    HEM_ICON_CHEVRON_DOWN,
    HEM_ICON_MAXIMISE, /* four corners pointing out */
    HEM_ICON_RESTORE   /* four corners pointing in */
} HemIcon;

/** Quiet icon button at `r` in the current window (no layout cell): `HOVER` fill on hover,
 *  text colour icon, tooltip. Returns 1 when clicked. */
int hem_ui_icon_at(struct nk_context *ctx, struct nk_rect r, HemIcon icon, const char *tooltip,
                   float scale);

/** Advance widget animations; call once per frame with the frame time in seconds. */
void hem_ui_frame(double dt);

/** Note where the left button went down; call once per frame after the input is fed. A
 *  widget acts only when the press started on it and is let go over it. */
void hem_ui_input(const struct nk_context *ctx);
/** Forget the current press, so its release acts on nothing (a press that closed a menu). */
void hem_ui_cancel_press(void);

/** Keyboard focus (Tab, Shift+Tab, Space / Enter, Esc). Move the ring, ask whether a widget
 *  has it, activate it, drop it. */
void hem_ui_focus_move(int dir);
int hem_ui_focus_active(void);
void hem_ui_focus_activate(void);
void hem_ui_focus_clear(void);
/** Register a focusable control at `b` (drawn this frame; an empty rect keeps its place in
 *  the Tab order when it is scrolled out of view): draws the focus ring when it has the
 *  focus and returns 1 when Space or Enter activated it. */
int hem_ui_focus_widget(struct nk_context *ctx, struct nk_rect b, float radius, float scale);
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

/** Field for a physical quantity kept in SI base units (`unit` "m", "s", "Hz"; "" for a
 *  plain number). Shows the value with an SI prefix ("30 nm") and takes typed values with or
 *  without one ("10 nm", "2.5e-8", "1.2 um"); a bare number keeps the prefix on show. The
 *  value is clamped to [lo, hi]. `id` must be unique in the window. 1 when it changed. */
int hem_ui_quantity(struct nk_context *ctx, const char *id, double *v, const char *unit, double lo,
                    double hi);

/** Step `v` one round step (about 1 % of its size, see hem_si_step) up or down, within
 *  [lo, hi]. */
void hem_ui_quantity_step(double *v, int dir, double lo, double hi);

/** Text link: `color` text that turns title colour on hover. Returns 1 when clicked. */
int hem_ui_link(struct nk_context *ctx, const char *text, unsigned color, nk_flags align);

/** Key-value row cell pair: a dim label on the left of `b` and a mono value on the right, on
 *  one baseline. Takes one widget (the whole row width). */
void hem_ui_kv(struct nk_context *ctx, const char *key, const char *value, unsigned value_color);

/** Label that shortens itself with an ellipsis to fit its cell, showing the whole text in a
 *  tooltip on hover when it was cut. */
void hem_ui_label_fit(struct nk_context *ctx, const char *text, unsigned color, float scale);

/** Shorten `text` in place with a trailing ellipsis until it is at most `width` wide. Returns
 *  1 when it was cut. */
int hem_ui_fit_text(const struct nk_user_font *f, char *text, size_t size, float width);

/** The HEM mark: an accent rounded square with a dark wave across it, `size` px square. */
void hem_ui_draw_mark(struct nk_command_buffer *cv, float x, float y, float size, float scale);

/** Draw text with its bottom on `bottom` (texts of different fonts drawn this way share a
 *  baseline closely enough). Returns the width drawn. */
float hem_ui_text_bottom(struct nk_command_buffer *cv, const struct nk_user_font *f, float x,
                         float bottom, const char *text, unsigned color);

#endif
