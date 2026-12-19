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
    HEM_ICON_STEP_BACK, /* the step mirrored: one frame back */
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
    HEM_ICON_RESTORE,  /* four corners pointing in */
    HEM_ICON_MORE,     /* three dots: an overflow menu */
    /* the 3D view's navigation column */
    HEM_ICON_CUBE,      /* a box in perspective: the perspective projection */
    HEM_ICON_ORTHO,     /* a square with a cross: the orthographic projection */
    HEM_ICON_FRAME_ALL, /* corner brackets round a square: frame everything */
    HEM_ICON_FRAME_SEL, /* corner brackets round a dot: frame the selection */
    HEM_ICON_XRAY,      /* a dashed ring round a ring: see through the objects */
    HEM_ICON_SLICE,     /* a plane with a dashed stem: the field slice */
    HEM_ICON_VOLUME     /* a shaded box: the field as a volume */
} HemIcon;

/** Quiet icon button at `r` in the current window (no layout cell): `HOVER` fill on hover,
 *  text colour icon, tooltip. Returns 1 when clicked. */
/** Text drawn from here on sits on glass (DESIGN.md, "Glass", rule (a)): label-3 steps up to
 *  label-2, and any other colour (a status, a dim mark) gets a small solid HEM_COL_RAISED patch
 *  behind it. Set by the containers that draw glass; off when glass is drawn solid. */
void hem_ui_glass_text(int on);
/** The dropdown chevron of a combo whose header is `b` (drawn after the combo's begin, or its
 *  end when it is open). */
void hem_ui_combo_chevron(struct nk_context *ctx, struct nk_rect b);
/** The size of the window being built (framebuffer px): popovers stay inside it. */
void hem_ui_set_window_size(float w, float h);
int hem_ui_on_glass(void);
/** The colour to draw text of colour `hex` in, here. */
unsigned hem_ui_text_color(unsigned hex);
/** Under text of colour `hex` drawn at r on glass, the solid patch rule (a) asks for. */
void hem_ui_text_patch(struct nk_command_buffer *cv, struct nk_rect r, unsigned hex);

int hem_ui_icon_at(struct nk_context *ctx, struct nk_rect r, HemIcon icon, const char *tooltip,
                   float scale);
/** A slider over the whole cells lo..hi (the slice's position): a press anywhere on it takes
 *  the knob there, and while dragged the knob follows the pointer exactly, the value the cell
 *  nearest to it (rounded, not truncated), so it never trails the pointer by a cell; let go,
 *  the knob settles on that cell. Drawn as Nuklear's slider is styled (ui_theme.c). `*active`
 *  (may be NULL) says whether it is being dragged. Returns 1 when the value changed. */
int hem_ui_slider_cells(struct nk_context *ctx, const char *id, int *v, int lo, int hi, int *active,
                        float scale);
/** An icon button at `r` for a toolbar on glass (the 3D view's navigation column): `name` is
 *  its accessible name, `tooltip` what the pointer shows (NULL: the name); `toggled` -1 for a
 *  plain button, else its on (1) or off (0) state, drawn as the primary fill and told to screen
 *  readers as pressed; `on` draws the primary fill for a plain button too (the state it
 *  shows). Returns 1 when clicked, keyed (Space / Enter with the ring) or pressed by a screen
 *  reader. */
int hem_ui_nav_button(struct nk_context *ctx, struct nk_rect r, HemIcon icon, const char *name,
                      const char *tooltip, int toggled, int on, float scale);

/** Advance widget animations; call once per frame with the frame time in seconds. */
void hem_ui_frame(double dt);

/** Note where the left button went down; call once per frame after the input is fed. A
 *  widget acts only when the press started on it and is let go over it. */
void hem_ui_input(const struct nk_context *ctx);
/** Forget the current press, so its release acts on nothing (a press that closed a menu). */
void hem_ui_cancel_press(void);

/** One window's keyboard focus ring: each OS window keeps its own (App.w->focus), so Tab in
 *  one window never moves the ring in another. Zero-initialised: no widget has the focus. */
typedef struct HemUiFocus {
    int focus;      /* index + 1 of the focused widget, 0 none */
    int n, last_n;  /* focusable widgets drawn so far this frame / in the last frame */
    long act_frame; /* frame Space / Enter was pressed for the focused widget */
    long frame;     /* frame its count was last started */
    float scale;    /* the window's scale (sizes the ring) */
    int suppress;   /* the window is behind a dialog, sheet or menu: its widgets keep their
                       places in the Tab order, but the ring is neither drawn nor acted on */
} HemUiFocus;

/** Make `f` the ring the widgets drawn next register with (when a window's frame or input
 *  starts); the first call in a frame starts its count afresh. */
void hem_ui_focus_use(HemUiFocus *f, float scale);
/** Keyboard focus (Tab, Shift+Tab, Space / Enter, Esc) of the ring in use. Move the ring, ask
 *  whether a widget has it, activate it, drop it. */
void hem_ui_focus_move(int dir);
int hem_ui_focus_active(void);
void hem_ui_focus_activate(void);
void hem_ui_focus_clear(void);
/** Register a focusable control at `b` (its layout rect, also when it is scrolled out of
 *  view): draws the focus ring when it has the focus and returns 1 when Space or Enter
 *  activated it. A control that gets the ring outside its panel's visible area is scrolled
 *  into view (WCAG 2.2 SC 2.4.11, focus not obscured). */
int hem_ui_focus_widget(struct nk_context *ctx, struct nk_rect b, float radius, float scale);
/** The same for a control whose pointer target `hit` is larger than the ring drawn round
 *  `ring` (a toggle: the ring goes round the switch, the whole row takes the click). */
int hem_ui_focus_target(struct nk_context *ctx, struct nk_rect ring, struct nk_rect hit,
                        float radius, float scale);
/** The control registered last with a ring this frame: its ring, place and whether it has
 *  the focus (the accessibility tree links its node to them). */
void hem_ui_focus_last(const HemUiFocus **ring, int *index, int *focused);
/** Put `ring`'s focus on its control `index` (a screen reader moved the focus there). */
void hem_ui_focus_set(HemUiFocus *ring, int index);
/** 1 while a text or number field has the cursor (it keeps Tab, Space and Enter for itself).
 *  Unlike nk_item_is_any_active(), where the pointer is does not count. */
int hem_ui_text_editing(const struct nk_context *ctx);
/** The next widget of the layout is focusable (a text or number field): with the ring on it,
 *  Space or Enter puts the cursor in it. */
void hem_ui_focus_edit(struct nk_context *ctx);
/** The next widget of the layout is focusable (a choice): 1 when Space or Enter activated it
 *  (the caller moves to the next choice). */
int hem_ui_focus_next(struct nk_context *ctx);
/** nk_combo in the Tab order: with the ring on it, Space or Enter picks the next choice. */
int hem_ui_combo(struct nk_context *ctx, const char *const *items, int count, int selected,
                 int item_height, struct nk_vec2 size);
/** 1 when the left button was released over `r` this frame after being pressed inside it. */
int hem_ui_clicked(const struct nk_context *ctx, struct nk_rect r);

/** What a panel shows when it has nothing to show yet: empty (nothing there; the hint says how
 *  to add it), loading (being computed; the title's dots move) or an error (the title in the
 *  alert colour, with "Error:" so the colour is not the only sign). Centred in `area`; the hint
 *  is left out when the area is too low for both lines. */
typedef enum HemUiStateKind {
    HEM_UI_STATE_EMPTY = 0,
    HEM_UI_STATE_LOADING,
    HEM_UI_STATE_ERROR
} HemUiStateKind;
void hem_ui_state(struct nk_context *ctx, struct nk_rect area, HemUiStateKind kind,
                  const char *title, const char *hint);

/** Button with optional icon. `accent` is the palette colour (0xRRGGBB) of the style. */
int hem_ui_button(struct nk_context *ctx, const char *label, HemIcon icon, HemButtonKind kind,
                  unsigned accent, float scale);
/** A text button whose name for screen readers differs from its label (several "Resume"
 *  buttons, each "Resume <project>"). */
int hem_ui_button_named(struct nk_context *ctx, const char *label, const char *name,
                        HemButtonKind kind, float scale);

/** Square icon-only button with a tooltip on hover. */
int hem_ui_icon_button(struct nk_context *ctx, HemIcon icon, HemButtonKind kind, unsigned accent,
                       const char *tooltip, float scale);

/** Segmented control; returns the (possibly changed) selected index. */
int hem_ui_segmented(struct nk_context *ctx, const char *const *items, int count, int selected,
                     float scale);

/** Segmented control whose segments are as wide as their labels (plus HEM_UI_SEG_PAD_X on
 *  each side), stretched together to the widget's width, in `rows` rows of
 *  ceil(count / rows) segments that split its height (a wrapped tab bar); returns the selected
 *  index. At most 16 segments. */
int hem_ui_segmented_fit(struct nk_context *ctx, const char *const *items, int count, int selected,
                         int rows, float scale);

/** The segments' rectangles hem_ui_segmented_fit lays out in `b` (`out` holds `count`; at
 *  most 16), for the layout checks. */
void hem_ui_segmented_fit_rects(const struct nk_user_font *f, const char *const *items, int count,
                                int rows, struct nk_rect b, float scale, struct nk_rect *out);

/** The width hem_ui_segmented_fit needs to show `count` labels whole in one row. */
float hem_ui_segmented_fit_w(const struct nk_user_font *f, const char *const *items, int count,
                             float scale);

/** Toggle switch with a label on its right. Returns 1 when the value changed. */
int hem_ui_toggle(struct nk_context *ctx, const char *label, int *value, float scale);
/** The switch alone, for a toolbar short of room: `label` stays its accessible name and
 *  becomes its tooltip. */
int hem_ui_toggle_compact(struct nk_context *ctx, const char *label, int *value, float scale);

/** What a scrubber's track shows besides the position: a loop between frames `loop_first` and
 *  `loop_last` (none when `loop_first` < 0) and markers at frames `marker[0..n_marker)`. */
typedef struct HemUiTrackMarks {
    int loop_first, loop_last;
    const int *marker;
    int n_marker;
} HemUiTrackMarks;

/** A scrubber: one track thickness (4 px), the part played filled white, a round white thumb;
 *  click or drag on it, or step it with the keys of a slider. `*v` in 0..max; 1 if it moved.
 *  `name` names it for screen readers. `marks` (or NULL) adds the loop, drawn as the track
 *  twice as thick between two white ticks, and the markers, white diamonds above the track:
 *  shapes, not colours, tell them apart (WCAG 2.2 1.4.1). */
int hem_ui_scrubber(struct nk_context *ctx, const char *name, int *v, int max, float scale,
                    const HemUiTrackMarks *marks);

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

/** A text field (nk_edit_string_zero_terminated) that screen readers read: its text, caret
 *  and selection, and a value they can set (returned as NK_EDIT_COMMITED). `name` NULL takes
 *  the label drawn before it; `in_ring` 1 when hem_ui_focus_edit() registered it just before. */
nk_flags hem_ui_edit(struct nk_context *ctx, nk_flags flags, char *buf, int size, const char *name,
                     int in_ring);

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

/* ------------------------------------------------------------------ accessibility audit
 * What the accessibility checks (`hem --a11y-test`, tests/CMakeLists.txt) read back: every
 * focusable control registered while the audit is on (its pointer target, its ring, the
 * visible area of its panel, whether it had the ring and whether the ring was drawn), the
 * overlays drawn over the panels (notices, sheets, dialogs) and the problems the
 * widgets found themselves (a label cut off by its control, a status shown by colour alone).
 * Off by default: costs nothing in normal use. */
typedef struct HemUiAuditItem {
    const HemUiFocus *ring_of; /* the ring the control registered with */
    int index;                 /* its place in that ring's Tab order (1-based) */
    struct nk_rect hit, ring, clip;
    int focused, drawn; /* it had the ring; the ring was drawn */
    int ring_whole;     /* the ring was drawn whole, not cut by its panel's edge */
    const char *panel;  /* the nk window (or group) it is in, for the report */
} HemUiAuditItem;

typedef enum HemUiOverlayKind {
    HEM_UI_OVERLAY_NOTICE = 0,
    HEM_UI_OVERLAY_MODAL /* a sheet's or a dialog's card */
} HemUiOverlayKind;

typedef struct HemUiAuditOverlay {
    struct nk_rect r;
    HemUiOverlayKind kind;
} HemUiAuditOverlay;

#define HEM_UI_AUDIT_MAX          2048
#define HEM_UI_AUDIT_OVERLAYS_MAX 32
#define HEM_UI_AUDIT_NOTES_MAX    16
#define HEM_UI_AUDIT_TEXTS_MAX    128
#define HEM_UI_AUDIT_PATCHES_MAX  64

/* A status-coloured text on glass and the solid patch under it (rule (a)). */
typedef struct HemUiAuditPatch {
    struct nk_rect text, box;
} HemUiAuditPatch;

/* A label drawn straight on a canvas (the views' captions, axis names and hints), so the
 * checks can find two drawn over one another. */
typedef struct HemUiAuditText {
    struct nk_rect r;
    char text[48];
} HemUiAuditText;

typedef struct HemUiAudit {
    int on;
    int n, n_overlays;
    HemUiAuditItem items[HEM_UI_AUDIT_MAX];
    HemUiAuditOverlay overlays[HEM_UI_AUDIT_OVERLAYS_MAX];
    int n_clipped;                          /* labels wider than their control */
    int n_colour_only;                      /* alert-coloured status without the word "Error" */
    char notes[HEM_UI_AUDIT_NOTES_MAX][96]; /* the first problems, for the test's report */
    int n_notes;
    /* this frame's labels on the views' canvases (cleared with n) */
    HemUiAuditText texts[HEM_UI_AUDIT_TEXTS_MAX];
    int n_texts;
    int n_texts_lost; /* labels past HEM_UI_AUDIT_TEXTS_MAX, not recorded */
    HemUiAuditPatch patches[HEM_UI_AUDIT_PATCHES_MAX];
    int n_patches;
} HemUiAudit;

/** The audit (NULL: off). Clear it before the frame it records. */
HemUiAudit *hem_ui_audit(void);
void hem_ui_audit_set(HemUiAudit *a);
void hem_ui_audit_overlay(struct nk_rect r, HemUiOverlayKind kind);
/** A label `text` drawn in `r` on a canvas. */
void hem_ui_audit_text(struct nk_rect r, const char *text);
/** Rule (a)'s patch is needed under text in `hex` on glass. */
int hem_ui_text_patch_needed(unsigned hex);
/** A status text drawn on a patch (`text` its rect): the checks find text outside its box. */
void hem_ui_audit_patch(struct nk_rect text, unsigned hex);
/** A text shown in `color` that may carry a state: alert red needs the word "Error". */
void hem_ui_audit_status(const char *text, unsigned color);

#endif
