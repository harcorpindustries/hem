/*
 * The Sketch view's controls (DESIGN.md "Sketcher"; the owner's Main, Conflict and Shortcuts
 * mockups): the tool icons, drawn as vectors on a 24-unit grid; a tool button on glass with
 * its on, hover and disabled states, its place in the Tab order and its node for screen readers
 * and agents; the tooltip card with a tool's name, key and how to use it; key chips; and the
 * rows of a menu over the view. sketch_view.c lays them out.
 */
#ifndef HEM_APP_SKETCH_UI_H
#define HEM_APP_SKETCH_UI_H

#include "app/nk.h"

typedef enum HemSkIcon {
    HEM_SKI_NONE = 0,
    HEM_SKI_SELECT,
    HEM_SKI_LINE,
    HEM_SKI_POLYLINE,
    HEM_SKI_RECTANGLE,
    HEM_SKI_CIRCLE,
    HEM_SKI_ARC,
    HEM_SKI_ELLIPSE,
    HEM_SKI_SPLINE,
    HEM_SKI_POINT,
    HEM_SKI_CONSTRUCTION,
    /* constraints, in HemSkCon order from coincident to fix */
    HEM_SKI_COINCIDENT,
    HEM_SKI_POINT_ON,
    HEM_SKI_HORIZONTAL,
    HEM_SKI_VERTICAL,
    HEM_SKI_PARALLEL,
    HEM_SKI_PERPENDICULAR,
    HEM_SKI_COLLINEAR,
    HEM_SKI_TANGENT,
    HEM_SKI_CURVATURE,
    HEM_SKI_CONCENTRIC,
    HEM_SKI_EQUAL,
    HEM_SKI_SYMMETRIC,
    HEM_SKI_MIDPOINT,
    HEM_SKI_FIX,
    HEM_SKI_DIMENSION,
    /* editing */
    HEM_SKI_TRIM,
    HEM_SKI_EXTEND,
    HEM_SKI_SPLIT,
    HEM_SKI_OFFSET,
    HEM_SKI_MIRROR,
    HEM_SKI_FILLET,
    HEM_SKI_CHAMFER,
    HEM_SKI_PATTERN,
    /* the rest of the bar and the cards */
    HEM_SKI_UNDO,
    HEM_SKI_REDO,
    HEM_SKI_CHECK,
    HEM_SKI_CHEVRON,
    HEM_SKI_MORE,
    HEM_SKI_DELETE,
    HEM_SKI_WARN,
    HEM_SKI_INFO,
    HEM_SKI_CLOSE,
    HEM_SKI_GRID,
    HEM_SKI_COUNT
} HemSkIcon;

/* The icon of a constraint kind (HemSkCon): HEM_SKI_DIMENSION for every dimension. */
HemSkIcon hem_sk_con_icon(int kind);

/* Draw `icon` `size` px across, centred on (cx, cy). */
void hem_sk_icon(struct nk_command_buffer *cv, HemSkIcon icon, float cx, float cy, float size,
                 struct nk_color c, float scale);

enum {
    HEM_SKB_ON = 1,       /* the active tool: the primary fill */
    HEM_SKB_DISABLED = 2, /* needs a selection first: dimmed, does nothing */
    HEM_SKB_TOGGLE = 4,   /* a switch (construction): told to screen readers as on or off */
    HEM_SKB_MENU = 8      /* opens a menu (Edit): told as expanded or not */
};

/* A tool button at `r` on glass: the icon (and `label` right of it when given), the on, hover,
 * pressed and disabled states, its Tab stop and the focus ring, a node named `name` with
 * `desc` for screen readers and agents. *hover (may be NULL) says whether the pointer is on
 * it. 1 when clicked, keyed or pressed by a screen reader (never while disabled). */
int hem_sk_button(struct nk_context *ctx, struct nk_rect r, HemSkIcon icon, const char *label,
                  const char *name, const char *desc, unsigned flags, float scale, int *hover);

/* The width of a button with `label` (an icon alone: square). */
float hem_sk_button_w(const struct nk_user_font *f, const char *label, float scale);

/* A key's chip ("L", "Esc") with its left edge at x, centred on cy; its width. Drawn only when
 * cv is not NULL. */
float hem_sk_kbd(struct nk_command_buffer *cv, const struct nk_user_font *f, float x, float cy,
                 const char *key, float scale);

/* Text wrapped at spaces into lines `w` wide from (x, y), drawn when cv is not NULL; the
 * height it takes. */
float hem_sk_wrap(struct nk_command_buffer *cv, const struct nk_user_font *f, float x, float y,
                  float w, const char *text, unsigned color);

/* The tooltip card of a tool: its name, its key (may be "") and how to use it, at the side of
 * `anchor` that has room inside `bounds`. */
void hem_sk_tooltip(struct nk_context *ctx, struct nk_rect anchor, struct nk_rect bounds,
                    const char *title, const char *key, const char *help, float scale);

/* A row of a menu over the view at `r`: icon, label, key; hover and focus; a menu item for
 * screen readers. 1 when chosen. */
int hem_sk_menu_row(struct nk_context *ctx, struct nk_rect r, HemSkIcon icon, const char *label,
                    const char *key, int disabled, float scale);

#endif
