#include "app/ui_widgets.h"

#include "app/a11y_ui.h"
#include "app/glass.h"
#include "app/theme.h"
#include "app/ui_drawdata.h"
#include "app/ui_theme.h"
#include "io/si_units.h"
#include "io/text_safe.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Round shapes, lines, triangles and paths at float precision, so knobs, handles, chevrons,
 * marks and icons are exact vector shapes at any size (app/ui_drawdata.h); rectangles keep
 * Nuklear's whole pixels, so their edges stay on device pixels. */
#define nk_fill_circle     hem_vec_fill_circle
#define nk_stroke_circle   hem_vec_stroke_circle
#define nk_stroke_line     hem_vec_stroke_line
#define nk_fill_triangle   hem_vec_fill_triangle
#define nk_stroke_polyline hem_vec_stroke_polyline
#define nk_stroke_polygon  hem_vec_stroke_polygon
#define nk_fill_polygon    hem_vec_fill_polygon

/* ------------------------------------------------------------------ animation state */

#define ANIM_SLOTS 128

/* a value moving to its target on Harc's spring (HEM_UI_EASE_SPRING over HEM_UI_DUR) */
typedef struct Tween {
    float from, to, t; /* start, target, time so far as a fraction of the duration */
} Tween;

typedef struct AnimSlot {
    unsigned key;
    float hover, press, on;
    Tween on_tw;
    long last_frame;
    int init; /* state seeded from the widget value on first use */
} AnimSlot;

static AnimSlot g_anim[ANIM_SLOTS];
static long g_frame = 0;
static float g_dt = 1.0f / 60.0f;
static double g_time = 0.0;
static struct nk_vec2 g_press = {-1e9f, -1e9f}; /* where the left button last went down */

/* Keyboard focus: Tab moves a ring through the focusable widgets of a window in the order they
 * are drawn (counted every frame), Space or Enter activates the one with the ring, a click or
 * Esc clears it. Each window has its ring (HemUiFocus); g_fs is the one in use. */
static HemUiFocus g_focus_none;
static HemUiFocus *g_fs = &g_focus_none;

static int g_glass_text;
static float g_win_w, g_win_h;

void hem_ui_set_window_size(float w, float h) {
    g_win_w = w;
    g_win_h = h;
}

void hem_ui_glass_text(int on) {
    g_glass_text = on && !hem_ui_glass_solid();
}

int hem_ui_on_glass(void) {
    return g_glass_text;
}

unsigned hem_ui_text_color(unsigned hex) {
    return g_glass_text && hex == HEM_COL_TEXT_DIM ? HEM_COL_TEXT : hex;
}

int hem_ui_text_patch_needed(unsigned hex) {
    return g_glass_text && hex != HEM_COL_TITLE && hex != HEM_COL_TEXT && hex != HEM_COL_TEXT_DIM &&
           hex != HEM_COL_ON_PRIMARY;
}

void hem_ui_audit_patch(struct nk_rect text, unsigned hex) {
    (void)hex;
    HemUiAudit *a = hem_ui_audit();
    if (a && a->on && a->n_patches < HEM_UI_AUDIT_PATCHES_MAX) {
        const float m = 0.15f * text.h;
        a->patches[a->n_patches].text = text;
        a->patches[a->n_patches].box =
            nk_rect(text.x - 2.0f * m, text.y - m, text.w + 4.0f * m, text.h + 2.0f * m);
        a->n_patches++;
    }
}

void hem_ui_text_patch(struct nk_command_buffer *cv, struct nk_rect r, unsigned hex) {
    if (!hem_ui_text_patch_needed(hex)) {
        return;
    }
    const float m = 0.15f * r.h;
    nk_fill_rect(cv, nk_rect(r.x - 2.0f * m, r.y - m, r.w + 4.0f * m, r.h + 2.0f * m),
                 hem_theme_radius(HEM_UI_R_XS) * (r.h / HEM_TYPE_BASE),
                 hem_nk(HEM_COL_RAISED, 255));
}

void hem_ui_frame(double dt) {
    g_frame++;
    g_dt = (float)(dt > 0.0 && dt < 0.25 ? dt : 1.0 / 60.0);
    g_time += g_dt;
}

void hem_ui_focus_use(HemUiFocus *f, float scale) {
    g_fs = f ? f : &g_focus_none;
    g_fs->scale = scale > 0.0f ? scale : 1.0f;
    if (g_fs->frame != g_frame) { /* this window's first widgets of the frame */
        g_fs->frame = g_frame;
        g_fs->last_n = g_fs->n;
        g_fs->n = 0;
        if (g_fs->focus > g_fs->last_n) {
            g_fs->focus = 0; /* what had the ring is gone */
        }
    }
}

void hem_ui_input(const struct nk_context *ctx) {
    if (nk_input_is_mouse_pressed(&ctx->input, NK_BUTTON_LEFT)) {
        g_press = ctx->input.mouse.pos;
        g_fs->focus = 0;
    }
}

void hem_ui_focus_move(int dir) {
    HemUiFocus *f = g_fs;
    if (f->last_n <= 0) {
        f->focus = 0;
    } else if (f->focus == 0) {
        f->focus = dir > 0 ? 1 : f->last_n;
    } else {
        f->focus = (f->focus - 1 + (dir > 0 ? 1 : -1) + f->last_n) % f->last_n + 1;
    }
}

int hem_ui_focus_active(void) {
    return g_fs->focus > 0;
}

void hem_ui_focus_activate(void) {
    if (g_fs->focus > 0 && !g_fs->suppress) {
        g_fs->act_frame = g_frame;
    }
}

void hem_ui_focus_clear(void) {
    g_fs->focus = 0;
}

/* ------------------------------------------------------------------ accessibility audit */

static HemUiAudit *g_audit;

HemUiAudit *hem_ui_audit(void) {
    return g_audit;
}

void hem_ui_audit_set(HemUiAudit *a) {
    g_audit = a;
}

static void audit_note(const char *what, const char *text) {
    if (g_audit && g_audit->n_notes < HEM_UI_AUDIT_NOTES_MAX) {
        snprintf(g_audit->notes[g_audit->n_notes++], sizeof g_audit->notes[0], "%s: %.70s", what,
                 text ? text : "");
    }
}

void hem_ui_audit_overlay(struct nk_rect r, HemUiOverlayKind kind) {
    if (g_audit && g_audit->n_overlays < HEM_UI_AUDIT_OVERLAYS_MAX) {
        g_audit->overlays[g_audit->n_overlays++] = (HemUiAuditOverlay){.r = r, .kind = kind};
    }
}

void hem_ui_audit_text(struct nk_rect r, const char *text) {
    if (g_audit && g_audit->n_texts < HEM_UI_AUDIT_TEXTS_MAX && r.w > 0.0f && r.h > 0.0f) {
        HemUiAuditText *t = &g_audit->texts[g_audit->n_texts++];
        t->r = r;
        snprintf(t->text, sizeof t->text, "%.47s", text ? text : "");
    } else if (g_audit && r.w > 0.0f && r.h > 0.0f) {
        g_audit->n_texts_lost++;
    }
}

void hem_ui_audit_status(const char *text, unsigned color) {
    if (!g_audit || color != HEM_COL_ALERT) {
        return;
    }
    /* an error says so in words, so red is never the only sign (WCAG 2.2 SC 1.4.1) */
    if (!text || (strncmp(text, "Error", 5) != 0 && strncmp(text, "FAIL", 4) != 0)) {
        g_audit->n_colour_only++;
        audit_note("colour only", text);
    }
}

/* A label `tw` wide drawn in a control `room` wide (WCAG 2.2 SC 1.4.4: nothing is cut off at
 * any interface size). */
static void audit_fit(const char *label, float tw, float room) {
    if (g_audit && tw > room + 0.5f) {
        g_audit->n_clipped++;
        audit_note("label cut off", label);
    }
}

static int rects_meet(struct nk_rect a, struct nk_rect b) {
    return a.w > 0.0f && a.h > 0.0f && b.w > 0.0f && b.h > 0.0f && a.x < b.x + b.w &&
           b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/* The ring is on a control outside its panel's visible area: scroll the panel (a window or a
 * group with a scroll bar) so the control is in view on the next frame. */
static void scroll_into_view(struct nk_context *ctx, struct nk_rect b) {
    if (!ctx->current || !ctx->current->layout) {
        return;
    }
    struct nk_panel *p = ctx->current->layout;
    if (!p->offset_y || (p->flags & NK_WINDOW_NO_SCROLLBAR) || b.h <= 0.0f) {
        return;
    }
    const struct nk_rect c = p->clip;
    const float margin = HEM_UI_S1 * g_fs->scale;
    float dy = 0.0f;
    if (b.y < c.y || b.h > c.h) {
        dy = b.y - c.y - margin; /* above, or taller than the panel: its top */
    } else if (b.y + b.h > c.y + c.h) {
        dy = b.y + b.h - (c.y + c.h) + margin;
    }
    if (dy != 0.0f) {
        const float y = (float)*p->offset_y + dy;
        *p->offset_y = (nk_uint)(y > 0.0f ? y : 0.0f);
    }
}

static const HemUiFocus *g_last_ring;
static int g_last_index, g_last_focused;

void hem_ui_focus_last(const HemUiFocus **ring, int *index, int *focused) {
    *ring = g_last_ring;
    *index = g_last_index;
    *focused = g_last_focused;
}

void hem_ui_focus_set(HemUiFocus *ring, int index) {
    if (ring && index > 0) {
        ring->focus = index;
    }
}

int hem_ui_focus_target(struct nk_context *ctx, struct nk_rect ring, struct nk_rect hit,
                        float radius, float scale) {
    const int idx = g_fs->n++;
    const int focused = idx + 1 == g_fs->focus && !g_fs->suppress;
    g_last_ring = g_fs;
    g_last_index = idx + 1;
    g_last_focused = focused;
    const struct nk_rect clip =
        ctx->current && ctx->current->layout ? ctx->current->layout->clip : nk_rect(0, 0, 0, 0);
    int drawn = 0, whole = 0;
    if (focused) {
        scroll_into_view(ctx, hit);
        if (rects_meet(ring, clip)) {
            /* the ring lies outside the control: a control at the edge of its panel's area
             * would have its ring cut by that edge, so it is drawn with the area grown by the
             * ring's width */
            struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
            const struct nk_rect old = cv->clip;
            /* Harc's ring: HEM_UI_FOCUS_W wide, HEM_UI_FOCUS_OFFSET outside the control, white
             * at 70 % (WCAG 2.2 2.4.7, 2.4.13); the stroke is centred half its width out */
            const float g = HEM_UI_FOCUS_OFFSET * scale, w = HEM_UI_FOCUS_W * scale;
            const float c = g + 0.5f * w, m = g + w + scale;
            const struct nk_rect wide =
                nk_rect(old.x - m, old.y - m, old.w + 2.0f * m, old.h + 2.0f * m);
            struct nk_rect outer = ring; /* the ring's outer edge: its gap plus its width */
            outer.x -= g + w;
            outer.y -= g + w;
            outer.w += 2.0f * (g + w);
            outer.h += 2.0f * (g + w);
            nk_push_scissor(cv, wide);
            nk_stroke_rect(cv, nk_rect(ring.x - c, ring.y - c, ring.w + 2 * c, ring.h + 2 * c),
                           radius + c, w, hem_nk(HEM_COL_FOCUS, HEM_A_FOCUS));
            nk_push_scissor(cv, old);
            drawn = 1;
            whole = outer.x >= wide.x - 0.5f && outer.y >= wide.y - 0.5f &&
                    outer.x + outer.w <= wide.x + wide.w + 0.5f &&
                    outer.y + outer.h <= wide.y + wide.h + 0.5f;
        }
    }
    if (g_audit && g_audit->n < HEM_UI_AUDIT_MAX) {
        g_audit->items[g_audit->n++] =
            (HemUiAuditItem){.ring_of = g_fs,
                             .index = idx + 1,
                             .hit = hit,
                             .ring = ring,
                             .clip = clip,
                             .focused = focused,
                             .drawn = drawn,
                             .ring_whole = whole,
                             .panel = ctx->current ? ctx->current->name_string : "?"};
    }
    if (focused && g_fs->act_frame > 0 && g_fs->act_frame >= g_frame - 1) {
        g_fs->act_frame = 0;
        return 1;
    }
    return 0;
}

int hem_ui_focus_widget(struct nk_context *ctx, struct nk_rect b, float radius, float scale) {
    return hem_ui_focus_target(ctx, b, b, radius, scale);
}

int hem_ui_text_editing(const struct nk_context *ctx) {
    for (const struct nk_window *w = ctx->begin; w; w = w->next) {
        if (w->edit.active || w->property.active) {
            return 1;
        }
        const struct nk_window *p = w->popup.win;
        if (p && (p->edit.active || p->property.active)) {
            return 1;
        }
    }
    return 0;
}

int hem_ui_focus_next(struct nk_context *ctx) {
    const struct nk_rect b = nk_widget_bounds(ctx);
    const float s = g_fs->scale;
    return hem_ui_focus_widget(ctx, b, hem_theme_radius(HEM_UI_R_SM) * s, s);
}

static void draw_icon(struct nk_command_buffer *cv, HemIcon icon, float cx, float cy, float s,
                      struct nk_color c, float scale);

void hem_ui_combo_chevron(struct nk_context *ctx, struct nk_rect b) {
    /* a small chevron in label-2 (6.62:1 on the control fill), the size of the panel headers'
     * chevrons, in place of Nuklear's triangle (DESIGN.md, "Inputs, sliders, combos") */
    const float scale = g_fs->scale > 0.0f ? g_fs->scale : 1.0f;
    const int hover = nk_input_is_mouse_hovering_rect(&ctx->input, b);
    draw_icon(nk_window_get_canvas(ctx), HEM_ICON_CHEVRON_DOWN, b.x + b.w - 0.5f * b.h,
              b.y + 0.5f * b.h, HEM_UI_ICON_SM * scale,
              hem_nk(hover ? HEM_COL_TITLE : HEM_COL_TEXT, 255), scale);
}

int hem_ui_combo(struct nk_context *ctx, const char *const *items, int count, int selected,
                 int item_height, struct nk_vec2 size) {
    const struct nk_rect b = nk_widget_bounds(ctx);
    const int keyed = hem_ui_focus_next(ctx);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_COMBO, NULL, b);
    int pick = -1;
    if (ak && count > 0) {
        snprintf(ak->value, sizeof ak->value, "%s",
                 selected >= 0 && selected < count ? items[selected] : "");
        ak->actions |= HEM_A11Y_ACT_CLICK | HEM_A11Y_ACT_SET_VALUE | HEM_A11Y_ACT_INCREMENT |
                       HEM_A11Y_ACT_DECREMENT;
        HemA11yAction a;
        if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_SET_VALUE, &a)) {
            for (int i = 0; i < count; ++i) {
                if (strcmp(items[i], a.value) == 0) {
                    pick = i;
                }
            }
        } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK | HEM_A11Y_ACT_INCREMENT, NULL)) {
            pick = (selected + 1) % count;
        } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_DECREMENT, NULL)) {
            pick = (selected + count - 1) % count;
        }
    }
    /* nk_combo, with its list on glass (a popover: DESIGN.md, "Glass") */
    int v = selected;
    if (count > 0) {
        const struct nk_vec2 sp = ctx->style.window.spacing;
        const struct nk_vec2 wp = ctx->style.window.combo_padding;
        const float most = (float)(count * item_height) + (float)(count + 2) * sp.y + 2.0f * wp.y;
        size.y = size.y < most ? size.y : most;
        /* the list stays inside the window: near the bottom edge it gets shorter (and
         * scrolls), keeping at least two rows */
        if (g_win_h > 0.0f) {
            const float below = g_win_h - (b.y + b.h) - 2.0f * sp.y - wp.y;
            const float least = 2.0f * (float)item_height + 2.0f * wp.y;
            size.y = size.y > below ? (below > least ? below : least) : size.y;
        }
        if (g_win_w > 0.0f && size.x > g_win_w - b.x) {
            size.x = g_win_w - b.x > b.w ? g_win_w - b.x : b.w;
        }
        nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
        const int open = nk_combo_begin_label(
            ctx, selected >= 0 && selected < count ? items[selected] : "", size);
        nk_style_pop_style_item(ctx);
        if (open) {
            hem_ui_glass(nk_window_get_canvas(ctx), nk_window_get_bounds(ctx),
                         ctx->style.window.rounding, HEM_GLASS_SHADOW);
            hem_ui_glass_text(1);
            nk_layout_row_dynamic(ctx, (float)item_height, 1);
            for (int i = 0; i < count; ++i) {
                if (nk_combo_item_label(ctx, items[i], NK_TEXT_LEFT)) {
                    v = i;
                }
            }
            hem_ui_glass_text(0);
            nk_combo_end(ctx);
        }
        hem_ui_combo_chevron(ctx, b);
    }
    if (pick >= 0) {
        return pick;
    }
    return keyed && count > 0 ? (selected + 1) % count : v;
}

void hem_ui_focus_edit(struct nk_context *ctx) {
    if (hem_ui_focus_next(ctx)) {
        nk_edit_focus(ctx, 0); /* the cursor goes into the field drawn next */
    }
}

static void centred_text(struct nk_command_buffer *cv, const struct nk_user_font *f, float cx,
                         float y, const char *s, unsigned col) {
    const int len = (int)strlen(s);
    const float w = f->width(f->userdata, f->height, s, len);
    nk_draw_text(cv, nk_rect(cx - w * 0.5f, y, w + 2.0f, f->height), s, len, f,
                 hem_nk(HEM_COL_NONE, 0), hem_nk(col, 255));
}

void hem_ui_state(struct nk_context *ctx, struct nk_rect area, HemUiStateKind kind,
                  const char *title, const char *hint) {
    if (area.w <= 0.0f || area.h <= 0.0f || !title) {
        return;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *tf =
        hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
    const struct nk_user_font *bf = ctx->style.font;
    char t[192];
    if (kind == HEM_UI_STATE_LOADING) {
        static const char *const dots[4] = {"", ".", "..", "..."};
        snprintf(t, sizeof t, "%s%s", title, dots[(int)(g_time * 2.0) % 4]);
    } else if (kind == HEM_UI_STATE_ERROR) {
        snprintf(t, sizeof t, "Error: %s", title);
    } else {
        snprintf(t, sizeof t, "%s", title);
    }
    HemA11yNode *ak = hem_a11y_ui_add(
        ctx, kind == HEM_UI_STATE_ERROR ? HEM_A11Y_STATUS : HEM_A11Y_LABEL, title, area);
    if (ak) {
        if (kind == HEM_UI_STATE_ERROR) {
            snprintf(ak->name, sizeof ak->name, "Error: %s", title);
            ak->live = HEM_A11Y_LIVE_ASSERTIVE;
        }
        snprintf(ak->description, sizeof ak->description, "%s", hint ? hint : "");
    }
    const float gap = bf->height * 0.4f;
    const int both = hint && hint[0] && area.h >= tf->height + gap + bf->height;
    const float block = tf->height + (both ? gap + bf->height : 0.0f);
    const float y = area.y + (area.h - block) * 0.45f;
    const float cx = area.x + area.w * 0.5f;
    /* a narrow area: the lines end in an ellipsis rather than being cut at both edges (the
     * whole text stays in the accessibility node) */
    const float room = area.w - 2.0f * bf->height;
    hem_ui_fit_text(tf, t, sizeof t, room);
    centred_text(cv, tf, cx, y, t, kind == HEM_UI_STATE_ERROR ? HEM_COL_ALERT : HEM_COL_TITLE);
    if (both) {
        char h[192];
        snprintf(h, sizeof h, "%s", hint);
        hem_ui_fit_text(bf, h, sizeof h, room);
        centred_text(cv, bf, cx, y + tf->height + gap, h, HEM_COL_TEXT_DIM);
    }
}

void hem_ui_cancel_press(void) {
    g_press = nk_vec2(-1e9f, -1e9f);
}

int hem_ui_clicked(const struct nk_context *ctx, struct nk_rect r) {
    const struct nk_input *in = &ctx->input;
    return nk_input_is_mouse_hovering_rect(in, r) &&
           nk_input_is_mouse_released(in, NK_BUTTON_LEFT) && g_press.x >= r.x &&
           g_press.x < r.x + r.w && g_press.y >= r.y && g_press.y < r.y + r.h;
}

static unsigned hash_str(unsigned h, const char *s) {
    for (; *s; ++s) {
        h = (h ^ (unsigned char)*s) * 16777619u;
    }
    return h;
}

/* Stable per-widget key: window name + label + layout position. */
static AnimSlot *anim_slot(struct nk_context *ctx, const char *label, struct nk_rect b) {
    unsigned h = 2166136261u;
    const uintptr_t window = (uintptr_t)ctx; /* the same field in two windows: two entries */
    for (size_t k = 0; k < sizeof window; ++k) {
        h = (h ^ (unsigned)((window >> (8 * k)) & 0xFFu)) * 16777619u;
    }
    if (ctx->current) {
        h = hash_str(h, ctx->current->name_string);
    }
    h = hash_str(h, label);
    h = (h ^ (unsigned)(int)b.x) * 16777619u;
    h = (h ^ (unsigned)(int)b.y) * 16777619u;
    AnimSlot *free_slot = NULL, *oldest = &g_anim[0];
    for (int i = 0; i < ANIM_SLOTS; ++i) {
        AnimSlot *a = &g_anim[i];
        if (a->key == h && a->last_frame >= g_frame - 2) {
            a->last_frame = g_frame;
            return a;
        }
        if (!free_slot && a->last_frame < g_frame - 2) {
            free_slot = a;
        }
        if (a->last_frame < oldest->last_frame) {
            oldest = a;
        }
    }
    AnimSlot *a = free_slot ? free_slot : oldest;
    memset(a, 0, sizeof *a);
    a->key = h;
    a->last_frame = g_frame;
    return a;
}

/* hover and press fades: quick and exponential; instant under Reduce Motion */
static float approach(float v, float target, float rate) {
    if (hem_ui_reduce_motion()) {
        return target;
    }
    const float k = 1.0f - expf(-rate * g_dt);
    return v + (target - v) * k;
}

/* y of the cubic Bezier (0,0) (x1,y1) (x2,y2) (1,1) where its x is `x` (CSS cubic-bezier) */
static float bezier_at(float x) {
    static const float e[4] = HEM_UI_EASE_SPRING;
    float lo = 0.0f, hi = 1.0f, s = x;
    for (int i = 0; i < 24; ++i) { /* x(s) rises with s: bisect */
        const float u = 1.0f - s;
        const float xs = 3.0f * u * u * s * e[0] + 3.0f * u * s * s * e[2] + s * s * s;
        if (xs < x) {
            lo = s;
        } else {
            hi = s;
        }
        s = 0.5f * (lo + hi);
    }
    const float u = 1.0f - s;
    return 3.0f * u * u * s * e[1] + 3.0f * u * s * s * e[3] + s * s * s;
}

/* a state change (a switch, a segment): Harc's spring, HEM_UI_DUR long; under Reduce Motion
 * the value jumps */
static float spring(float v, Tween *tw, float target) {
    if (hem_ui_reduce_motion()) {
        tw->from = tw->to = target;
        tw->t = 1.0f;
        return target;
    }
    if (target != tw->to) {
        tw->from = v;
        tw->to = target;
        tw->t = 0.0f;
    }
    tw->t += g_dt / HEM_UI_DUR;
    if (tw->t >= 1.0f) {
        tw->t = 1.0f;
        return target;
    }
    return tw->from + (tw->to - tw->from) * bezier_at(tw->t);
}

static struct nk_color mix(struct nk_color a, struct nk_color b, float t) {
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return nk_rgba((int)(a.r + (b.r - a.r) * t), (int)(a.g + (b.g - a.g) * t),
                   (int)(a.b + (b.b - a.b) * t), (int)(a.a + (b.a - a.a) * t));
}

/* ------------------------------------------------------------------ drawing helpers */

/* an icon's arc from a0 to a1 radians (y down), cut at the device's size into pieces within
 * HEM_UI_TESS_TOL px of it, each drawn with an exact edge (app/ui_drawdata.h): a vector path
 * at any size, never a scaled picture. Returns its points in pts (at most max). */
static int icon_arc(float cx, float cy, float r, float a0, float a1, float *pts, int max) {
    int n = hem_ui_arc_pieces(r, a1 - a0, HEM_UI_TESS_TOL);
    n = n + 1 > max ? max - 1 : n;
    for (int i = 0; i <= n; ++i) {
        const float a = a0 + (a1 - a0) * (float)i / (float)n;
        pts[2 * i] = cx + r * cosf(a);
        pts[2 * i + 1] = cy + r * sinf(a);
    }
    return n + 1;
}

static void draw_icon(struct nk_command_buffer *cv, HemIcon icon, float cx, float cy, float s,
                      struct nk_color c, float scale) {
    const float lw = HEM_UI_STROKE_EMPH * scale;
    switch (icon) {
    case HEM_ICON_PLAY: {
        const float p[6] = {cx - 0.45f * s, cy - 0.6f * s, cx + 0.6f * s, cy,
                            cx - 0.45f * s, cy + 0.6f * s};
        nk_fill_triangle(cv, p[0], p[1], p[2], p[3], p[4], p[5], c);
        break;
    }
    case HEM_ICON_PAUSE:
        nk_fill_rect(cv, nk_rect(cx - 0.55f * s, cy - 0.6f * s, 0.38f * s, 1.2f * s), 0, c);
        nk_fill_rect(cv, nk_rect(cx + 0.17f * s, cy - 0.6f * s, 0.38f * s, 1.2f * s), 0, c);
        break;
    case HEM_ICON_STEP:
        nk_fill_triangle(cv, cx - 0.6f * s, cy - 0.55f * s, cx + 0.25f * s, cy, cx - 0.6f * s,
                         cy + 0.55f * s, c);
        nk_fill_rect(cv, nk_rect(cx + 0.32f * s, cy - 0.55f * s, 0.28f * s, 1.1f * s), 0, c);
        break;
    case HEM_ICON_STEP_BACK:
        nk_fill_triangle(cv, cx + 0.6f * s, cy - 0.55f * s, cx - 0.25f * s, cy, cx + 0.6f * s,
                         cy + 0.55f * s, c);
        nk_fill_rect(cv, nk_rect(cx - 0.6f * s, cy - 0.55f * s, 0.28f * s, 1.1f * s), 0, c);
        break;
    case HEM_ICON_RESET:
    case HEM_ICON_RELOAD: {
        /* 300-degree arc with an arrow head */
        float pts[2 * 128];
        const int n = icon_arc(cx, cy, 0.6f * s, -0.35f, -5.55f, pts, 128);
        nk_stroke_polyline(cv, pts, n, lw, c);
        const float ex = pts[0], ey = pts[1];
        nk_fill_triangle(cv, ex - 0.35f * s, ey - 0.05f * s, ex + 0.3f * s, ey - 0.05f * s, ex,
                         ey + 0.4f * s, c);
        if (icon == HEM_ICON_RESET) {
            nk_fill_rect(cv, nk_rect(cx - 0.12f * s, cy - 0.12f * s, 0.24f * s, 0.24f * s), 0, c);
        }
        break;
    }
    case HEM_ICON_LOAD:
        nk_stroke_line(cv, cx, cy - 0.65f * s, cx, cy + 0.2f * s, lw, c);
        nk_fill_triangle(cv, cx - 0.38f * s, cy, cx + 0.38f * s, cy, cx, cy + 0.42f * s, c);
        nk_stroke_line(cv, cx - 0.6f * s, cy + 0.65f * s, cx + 0.6f * s, cy + 0.65f * s, lw, c);
        break;
    case HEM_ICON_DEMO: {
        /* target reticle */
        nk_stroke_circle(cv, nk_rect(cx - 0.55f * s, cy - 0.55f * s, 1.1f * s, 1.1f * s), lw, c);
        nk_fill_rect(cv, nk_rect(cx - 0.12f * s, cy - 0.12f * s, 0.24f * s, 0.24f * s), 0, c);
        break;
    }
    case HEM_ICON_MINUS:
        nk_stroke_line(cv, cx - 0.5f * s, cy, cx + 0.5f * s, cy, lw, c);
        break;
    case HEM_ICON_PLUS:
        nk_stroke_line(cv, cx - 0.5f * s, cy, cx + 0.5f * s, cy, lw, c);
        nk_stroke_line(cv, cx, cy - 0.5f * s, cx, cy + 0.5f * s, lw, c);
        break;
    case HEM_ICON_SAVE:
        /* tray with a down arrow into it */
        nk_stroke_line(cv, cx, cy - 0.65f * s, cx, cy + 0.05f * s, lw, c);
        nk_fill_triangle(cv, cx - 0.36f * s, cy - 0.12f * s, cx + 0.36f * s, cy - 0.12f * s, cx,
                         cy + 0.3f * s, c);
        nk_stroke_line(cv, cx - 0.6f * s, cy + 0.25f * s, cx - 0.6f * s, cy + 0.65f * s, lw, c);
        nk_stroke_line(cv, cx - 0.6f * s, cy + 0.65f * s, cx + 0.6f * s, cy + 0.65f * s, lw, c);
        nk_stroke_line(cv, cx + 0.6f * s, cy + 0.65f * s, cx + 0.6f * s, cy + 0.25f * s, lw, c);
        break;
    case HEM_ICON_EXPORT:
        /* arrow leaving a tray */
        nk_stroke_line(cv, cx, cy + 0.3f * s, cx, cy - 0.35f * s, lw, c);
        nk_fill_triangle(cv, cx - 0.36f * s, cy - 0.25f * s, cx + 0.36f * s, cy - 0.25f * s, cx,
                         cy - 0.68f * s, c);
        nk_stroke_line(cv, cx - 0.6f * s, cy + 0.25f * s, cx - 0.6f * s, cy + 0.65f * s, lw, c);
        nk_stroke_line(cv, cx - 0.6f * s, cy + 0.65f * s, cx + 0.6f * s, cy + 0.65f * s, lw, c);
        nk_stroke_line(cv, cx + 0.6f * s, cy + 0.65f * s, cx + 0.6f * s, cy + 0.25f * s, lw, c);
        break;
    case HEM_ICON_HOME:
        /* house: roof triangle over a box */
        nk_stroke_line(cv, cx - 0.7f * s, cy - 0.05f * s, cx, cy - 0.7f * s, lw, c);
        nk_stroke_line(cv, cx, cy - 0.7f * s, cx + 0.7f * s, cy - 0.05f * s, lw, c);
        nk_stroke_line(cv, cx - 0.5f * s, cy - 0.2f * s, cx - 0.5f * s, cy + 0.65f * s, lw, c);
        nk_stroke_line(cv, cx - 0.5f * s, cy + 0.65f * s, cx + 0.5f * s, cy + 0.65f * s, lw, c);
        nk_stroke_line(cv, cx + 0.5f * s, cy + 0.65f * s, cx + 0.5f * s, cy - 0.2f * s, lw, c);
        break;
    case HEM_ICON_UNDO:
    case HEM_ICON_REDO: {
        /* half-circle arc over the top, arrow head at the start end pointing down */
        const float m = icon == HEM_ICON_UNDO ? 1.0f : -1.0f;
        float pts[2 * 128];
        const int n = icon_arc(cx, cy + 0.3f * s, 0.55f * s, -3.14159265f, 0.0f, pts, 128);
        nk_stroke_polyline(cv, pts, n, lw, c);
        const float ex = cx - m * 0.55f * s, ey = cy + 0.3f * s;
        nk_fill_triangle(cv, ex - 0.32f * s, ey - 0.05f * s, ex + 0.32f * s, ey - 0.05f * s, ex,
                         ey + 0.4f * s, c);
        break;
    }
    case HEM_ICON_CHEVRON_LEFT:
    case HEM_ICON_CHEVRON_RIGHT: {
        const float d = icon == HEM_ICON_CHEVRON_LEFT ? -1.0f : 1.0f;
        const float pts[6] = {cx - d * 0.25f * s, cy - 0.5f * s, cx + d * 0.25f * s, cy,
                              cx - d * 0.25f * s, cy + 0.5f * s};
        nk_stroke_polyline(cv, pts, 3, lw, c);
        break;
    }
    case HEM_ICON_CHEVRON_UP:
    case HEM_ICON_CHEVRON_DOWN: {
        const float d = icon == HEM_ICON_CHEVRON_UP ? -1.0f : 1.0f;
        const float pts[6] = {cx - 0.5f * s,      cy - d * 0.25f * s, cx,
                              cy + d * 0.25f * s, cx + 0.5f * s,      cy - d * 0.25f * s};
        nk_stroke_polyline(cv, pts, 3, lw, c);
        break;
    }
    case HEM_ICON_MAXIMISE:
    case HEM_ICON_RESTORE: {
        /* four corner brackets; maximise points them out, restore in */
        const float o = 0.65f * s, k = 0.3f * s;
        for (int i = 0; i < 4; ++i) {
            const float sx = (i & 1) ? 1.0f : -1.0f, sy = (i & 2) ? 1.0f : -1.0f;
            const float x = cx + sx * o, y = cy + sy * o;
            const float dx = icon == HEM_ICON_MAXIMISE ? -sx * k : sx * k;
            const float dy = icon == HEM_ICON_MAXIMISE ? -sy * k : sy * k;
            const float ax = icon == HEM_ICON_MAXIMISE ? x : x - sx * k;
            const float ay = icon == HEM_ICON_MAXIMISE ? y : y - sy * k;
            nk_stroke_line(cv, ax, ay, ax + dx, ay, lw, c);
            nk_stroke_line(cv, ax, ay, ax, ay + dy, lw, c);
        }
        break;
    }
    case HEM_ICON_MORE:
        for (int i = -1; i <= 1; ++i) {
            const float d = 0.26f * s;
            nk_fill_circle(cv, nk_rect(cx + (float)i * 0.6f * s - 0.5f * d, cy - 0.5f * d, d, d),
                           c);
        }
        break;
    case HEM_ICON_CUBE:
    case HEM_ICON_VOLUME: {
        /* on a 22-unit square, units of s / 14 (the shapes of DESIGN.md's mock-up) */
        const float u = s / HEM_UI_ICON_UNITS;
        const float hx[12] = {cx - 7 * u, cy - 4 * u, cx, cy - 7 * u, cx + 7 * u, cy - 4 * u,
                              cx + 7 * u, cy + 4 * u, cx, cy + 7 * u, cx - 7 * u, cy + 4 * u};
        if (icon == HEM_ICON_VOLUME) {
            struct nk_color f = c;
            f.a = (nk_byte)(f.a * HEM_UI_ICON_FILL_A);
            nk_fill_polygon(cv, hx, 6, f);
            nk_stroke_polygon(cv, hx, 6, lw, c);
        } else {
            nk_stroke_polygon(cv, hx, 6, lw, c);
            const float in[6] = {cx - 7 * u, cy - 4 * u, cx, cy - u, cx + 7 * u, cy - 4 * u};
            nk_stroke_polyline(cv, in, 3, lw, c);
            nk_stroke_line(cv, cx, cy - u, cx, cy + 7 * u, lw, c);
        }
        break;
    }
    case HEM_ICON_ORTHO: {
        const float u = s / HEM_UI_ICON_UNITS;
        nk_stroke_rect(cv, nk_rect(cx - 7 * u, cy - 7 * u, 14 * u, 14 * u), HEM_UI_ICON_CORNER * u,
                       lw, c);
        nk_stroke_line(cv, cx - 7 * u, cy, cx + 7 * u, cy, lw, c);
        nk_stroke_line(cv, cx, cy - 7 * u, cx, cy + 7 * u, lw, c);
        break;
    }
    case HEM_ICON_FRAME_ALL:
    case HEM_ICON_FRAME_SEL: {
        const float u = s / HEM_UI_ICON_UNITS, o = 8 * u, k = 5 * u;
        for (int i = 0; i < 4; ++i) {
            const float sx = (i & 1) ? 1.0f : -1.0f, sy = (i & 2) ? 1.0f : -1.0f;
            const float x = cx + sx * o, y = cy + sy * o;
            nk_stroke_line(cv, x, y, x - sx * k, y, lw, c);
            nk_stroke_line(cv, x, y, x, y - sy * k, lw, c);
        }
        if (icon == HEM_ICON_FRAME_ALL) {
            nk_stroke_rect(cv, nk_rect(cx - 3.5f * u, cy - 3.5f * u, 7 * u, 7 * u),
                           HEM_UI_ICON_CORNER * u, lw, c);
        } else {
            nk_stroke_circle(cv, nk_rect(cx - 3.5f * u, cy - 3.5f * u, 7 * u, 7 * u), lw, c);
        }
        break;
    }
    case HEM_ICON_XRAY: {
        const float u = s / HEM_UI_ICON_UNITS;
        float pts[2 * 32];
        for (int k = 0; k < 8; ++k) { /* a dashed ring: eight dashes */
            const float a0 = (float)k * 0.785398f;
            const int n = icon_arc(cx, cy, 7 * u, a0, a0 + 0.42f, pts, 32);
            nk_stroke_polyline(cv, pts, n, lw, c);
        }
        nk_stroke_circle(cv, nk_rect(cx - 3 * u, cy - 3 * u, 6 * u, 6 * u), lw, c);
        break;
    }
    case HEM_ICON_SLICE: {
        const float u = s / HEM_UI_ICON_UNITS;
        const float d[8] = {cx - 8 * u, cy + 2 * u, cx, cy - 2 * u,
                            cx + 8 * u, cy + 2 * u, cx, cy + 6 * u};
        nk_stroke_polygon(cv, d, 4, lw, c);
        for (int k = 0; k < 3; ++k) { /* the dashed stem above it */
            const float y0 = cy - 8 * u + (float)k * 2 * u;
            nk_stroke_line(cv, cx, y0, cx, y0 + u, lw, c);
        }
        break;
    }
    case HEM_ICON_NONE:
        break;
    }
}

int hem_ui_icon_at(struct nk_context *ctx, struct nk_rect r, HemIcon icon, const char *tooltip,
                   float scale) {
    const struct nk_input *in = &ctx->input;
    const int hover = nk_input_is_mouse_hovering_rect(in, r);
    const int down = hover && nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    if (hover) {
        nk_fill_rect(cv, r, hem_theme_radius(HEM_UI_R_SM) * scale,
                     hem_nk(down ? HEM_COL_PRESSED : HEM_COL_HOVER, 255));
    }
    draw_icon(cv, icon, r.x + r.w * 0.5f, r.y + r.h * 0.5f, HEM_UI_ICON_SM * scale,
              hem_nk(hover ? HEM_COL_TITLE : HEM_COL_TEXT, 255), scale);
    if (tooltip && hover && !down) {
        nk_tooltip(ctx, tooltip);
    }
    const int keyed = hem_ui_focus_widget(ctx, r, hem_theme_radius(HEM_UI_R_SM) * scale, scale);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_BUTTON, tooltip, r);
    int pressed = 0;
    if (ak) {
        ak->actions |= HEM_A11Y_ACT_CLICK;
        pressed = hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
    }
    return (hover && hem_ui_clicked(ctx, r)) || keyed || pressed;
}

int hem_ui_slider_cells(struct nk_context *ctx, const char *id, int *v, int lo, int hi, int *active,
                        float scale) {
    static unsigned drag_key; /* the slider being dragged (window and id), 0 none */
    struct nk_rect b;
    if (active) {
        *active = 0;
    }
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID || hi < lo) {
        return 0;
    }
    unsigned key = hash_str(2166136261u, id);
    if (ctx->current) {
        key = hash_str(key, ctx->current->name_string);
    }
    key = key ? key : 1u;
    const struct nk_style_slider *st = &ctx->style.slider;
    const struct nk_input *in = &ctx->input;
    const float cur = st->cursor_size.x;
    const float travel = b.w - cur > 1.0f ? b.w - cur : 1.0f;
    const int down = nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    if (drag_key == 0u && down && nk_input_has_mouse_click_down_in_rect(in, NK_BUTTON_LEFT, b, 1)) {
        drag_key = key; /* a press on the track or the knob */
    }
    if (drag_key == key && !down) {
        drag_key = 0u;
    }
    const int dragging = drag_key == key;
    const int old = *v;
    float t;
    if (dragging) {
        t = (in->mouse.pos.x - b.x - 0.5f * cur) / travel;
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        const int n = (int)lroundf((float)lo + t * (float)(hi - lo));
        *v = n < lo ? lo : (n > hi ? hi : n);
    } else {
        t = hi > lo ? (float)(*v - lo) / (float)(hi - lo) : 0.0f;
    }
    if (active) {
        *active = dragging;
    }
    /* the track, filled to the knob, and the knob, as nk_draw_slider draws them */
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const int hover = dragging || nk_input_is_mouse_hovering_rect(in, b);
    const float cx = b.x + 0.5f * cur + t * travel, cy = b.y + 0.5f * b.h;
    const float bh = st->bar_height;
    nk_fill_rect(cv, nk_rect(b.x, cy - 0.5f * bh, b.w, bh), st->rounding,
                 hover ? st->bar_hover : st->bar_normal);
    nk_fill_rect(cv, nk_rect(b.x, cy - 0.5f * bh, cx - b.x, bh), st->rounding, st->bar_filled);
    const struct nk_style_item *ki =
        dragging ? &st->cursor_active : (hover ? &st->cursor_hover : &st->cursor_normal);
    hem_vec_fill_circle(cv, nk_rect(cx - 0.5f * cur, cy - 0.5f * cur, cur, cur), ki->data.color);
    (void)scale;
    return *v != old;
}

int hem_ui_nav_button(struct nk_context *ctx, struct nk_rect r, HemIcon icon, const char *name,
                      const char *tooltip, int toggled, int on, float scale) {
    const struct nk_input *in = &ctx->input;
    const int hover = nk_input_is_mouse_hovering_rect(in, r);
    const int down = hover && nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    const int lit = toggled >= 0 ? toggled != 0 : on;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float rad = hem_theme_radius(HEM_UI_R_SM) * scale;
    if (lit) {
        nk_fill_rect(cv, r, rad, hem_nk(HEM_COL_PRIMARY, 255));
    } else if (hover) {
        nk_fill_rect(cv, r, rad, hem_nk(down ? HEM_COL_PRESSED : HEM_COL_HOVER, 255));
    }
    draw_icon(cv, icon, r.x + r.w * 0.5f, r.y + r.h * 0.5f, HEM_UI_NAV_ICON * scale,
              hem_nk(lit ? HEM_COL_ON_PRIMARY : (hover ? HEM_COL_TITLE : HEM_COL_TEXT), 255),
              scale);
    if (hover && !down) {
        nk_tooltip(ctx, tooltip ? tooltip : name);
    }
    const int keyed = hem_ui_focus_widget(ctx, r, rad, scale);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_BUTTON, name, r);
    int pressed = 0;
    if (ak) {
        ak->actions |= HEM_A11Y_ACT_CLICK;
        ak->toggled = (signed char)(toggled < 0 ? -1 : toggled != 0);
        pressed = hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
    }
    return (hover && hem_ui_clicked(ctx, r)) || keyed || pressed;
}

/* ------------------------------------------------------------------ button */

static int button_impl(struct nk_context *ctx, const char *label, HemIcon icon, HemButtonKind kind,
                       unsigned accent, const char *tooltip, const char *name, float scale) {
    struct nk_rect b;
    const enum nk_widget_layout_states st = nk_widget(&b, ctx);
    if (st == NK_WIDGET_INVALID) {
        /* scrolled out of view: keeps its place in the Tab order, and the ring scrolls to it */
        hem_ui_focus_widget(ctx, b, hem_theme_radius(HEM_UI_R_SM) * scale, scale);
        return 0;
    }
    const struct nk_input *in = &ctx->input;
    /* NK_WIDGET_ROM says only that the pointer is not over the widget: the keyboard and a
     * screen reader still use it. Only a disabled widget is disabled. */
    const int enabled = st != NK_WIDGET_DISABLED;
    const int hover = st == NK_WIDGET_VALID && nk_input_is_mouse_hovering_rect(in, b);
    const int down = hover && nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    const int clicked = hover && hem_ui_clicked(ctx, b);
    AnimSlot *an = anim_slot(ctx, tooltip ? tooltip : label, b);
    an->hover = approach(an->hover, hover ? 1.0f : 0.0f, 20.0f);
    an->press = approach(an->press, down ? 1.0f : 0.0f, 30.0f);

    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float r = hem_theme_radius(HEM_UI_R_SM) * scale;
    struct nk_color fill, text;
    if (kind == HEM_BTN_PRIMARY) {
        /* monochrome: white with black on it, whatever the state (the state has its own tag
         * with words); Harc's brightness steps on hover and press */
        (void)accent;
        fill = mix(hem_nk(HEM_COL_PRIMARY, 255), hem_nk(HEM_COL_PRIMARY_HOVER, 255), an->hover);
        fill = mix(fill, hem_nk(HEM_COL_PRIMARY_PRESS, 255), an->press);
        text = hem_nk(HEM_COL_ON_PRIMARY, 255);
    } else if (kind == HEM_BTN_DANGER) {
        /* destructive: red-filled with white text from the start (5.38:1), so the action is
         * red before the pointer reaches it */
        fill = mix(hem_nk(HEM_COL_DANGER, 255), hem_nk(HEM_COL_DANGER_HOVER, 255), an->hover);
        fill = mix(fill, hem_nk(HEM_COL_DANGER_PRESS, 255), an->press);
        text = hem_nk(HEM_COL_DANGER_TEXT, 255);
    } else {
        fill = mix(hem_nk(HEM_COL_HEADER, 255), hem_nk(HEM_COL_HOVER, 255), an->hover);
        fill = mix(fill, hem_nk(HEM_COL_PRESSED, 255), an->press);
        text = mix(hem_nk(HEM_COL_TEXT, 255), hem_nk(HEM_COL_TITLE, 255), an->hover);
    }
    nk_fill_rect(cv, b, r, fill);

    const struct nk_user_font *f = ctx->style.font;
    const float isz = icon != HEM_ICON_NONE ? HEM_UI_ICON_SM * scale : 0.0f;
    const float gap = (icon != HEM_ICON_NONE && label[0]) ? HEM_UI_ICON_LABEL_GAP * scale : 0.0f;
    const int n = (int)strlen(label);
    const float tw = n ? f->width(f->userdata, f->height, label, n) : 0.0f;
    const float total = isz + gap + tw;
    float x = b.x + (b.w - total) * 0.5f;
    const float cy = b.y + b.h * 0.5f;
    if (icon != HEM_ICON_NONE) {
        draw_icon(cv, icon, x + isz * 0.5f, cy, isz, text, scale);
        x += isz + gap;
    }
    if (n) {
        nk_draw_text(cv, nk_rect(x, cy - f->height * 0.5f, tw + 2, f->height), label, n, f,
                     hem_nk(HEM_COL_NONE, 0), text);
    }
    audit_fit(label, total, b.w);
    if (tooltip && hover && !down) {
        nk_tooltip(ctx, tooltip);
    }
    const int keyed = hem_ui_focus_widget(ctx, b, r, scale) && enabled;
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_BUTTON,
                                          name       ? name
                                          : label[0] ? label
                                                     : tooltip,
                                          b);
    int pressed = 0;
    if (ak) {
        ak->disabled = !enabled;
        if (enabled) {
            ak->actions |= HEM_A11Y_ACT_CLICK;
            pressed = hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
        }
    }
    return clicked || keyed || pressed;
}

int hem_ui_button(struct nk_context *ctx, const char *label, HemIcon icon, HemButtonKind kind,
                  unsigned accent, float scale) {
    return button_impl(ctx, label, icon, kind, accent, NULL, NULL, scale);
}

int hem_ui_button_named(struct nk_context *ctx, const char *label, const char *name,
                        HemButtonKind kind, float scale) {
    return button_impl(ctx, label, HEM_ICON_NONE, kind, HEM_COL_ACCENT, NULL, name, scale);
}

int hem_ui_icon_button(struct nk_context *ctx, HemIcon icon, HemButtonKind kind, unsigned accent,
                       const char *tooltip, float scale) {
    return button_impl(ctx, "", icon, kind, accent, tooltip, NULL, scale);
}

/* ------------------------------------------------------------------ card */

/* Lay out `text` wrapped at word boundaries inside `r` (drawn when cv is non-NULL); stops at
 * the last line that fits in r.h. Returns the number of lines. */
static int draw_wrapped(struct nk_command_buffer *cv, const struct nk_user_font *f,
                        struct nk_rect r, const char *text, struct nk_color col) {
    const float lh = f->height * 1.3f;
    float y = r.y;
    int lines = 0;
    const char *p = text;
    while (*p && y + f->height <= r.y + r.h + 0.5f) {
        while (*p == ' ') {
            ++p;
        }
        int fit = 0, last_space = -1;
        for (int i = 0; p[i]; ++i) {
            if (p[i] == ' ') {
                last_space = i;
            }
            if (f->width(f->userdata, f->height, p, i + 1) > r.w) {
                break;
            }
            fit = i + 1;
        }
        int n = fit;
        if (p[fit] && last_space > 0 && last_space < fit) {
            n = last_space;
        }
        if (n <= 0) {
            break;
        }
        if (cv) {
            nk_draw_text(cv, nk_rect(r.x, y, r.w + 2, f->height), p, n, f, hem_nk(HEM_COL_NONE, 0),
                         col);
        }
        ++lines;
        p += n;
        y += lh;
    }
    return lines;
}

float hem_ui_note_height(struct nk_context *ctx, const char *text, float width, float scale) {
    const struct nk_user_font *f = ctx->style.font;
    const float indent = HEM_UI_S4 * scale;
    const int lines =
        draw_wrapped(NULL, f, nk_rect(0, 0, width - indent, 1e6f), text, hem_nk(HEM_COL_NONE, 0));
    return (float)(lines > 0 ? lines : 1) * f->height * 1.3f;
}

static void status_mark(struct nk_command_buffer *cv, float x, float cy, float s, unsigned color,
                        float scale);

void hem_ui_note(struct nk_context *ctx, const char *text, unsigned color, float scale) {
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    /* an error or a warning is a status a screen reader says when it appears */
    HemA11yNode *ak = hem_a11y_ui_add(
        ctx, color == HEM_COL_ALERT || color == HEM_COL_WARN ? HEM_A11Y_STATUS : HEM_A11Y_LABEL,
        text, b);
    if (ak && ak->role == HEM_A11Y_STATUS) {
        ak->live = color == HEM_COL_ALERT ? HEM_A11Y_LIVE_ASSERTIVE : HEM_A11Y_LIVE_POLITE;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const float dot = HEM_UI_S2 * scale, indent = HEM_UI_S4 * scale;
    hem_ui_audit_status(text, color);
    const struct nk_rect d = nk_rect(b.x, b.y + (f->height - dot) * 0.5f, dot, dot);
    if (hem_ui_on_glass() && color != HEM_COL_TITLE) { /* a coloured mark on glass: a patch */
        const float m = HEM_UI_STATUS_PATCH * scale;
        nk_fill_rect(cv, nk_rect(d.x - m, d.y - m, d.w + 2 * m, d.h + 2 * m), dot * 0.5f + m,
                     hem_nk(HEM_COL_RAISED, 255));
    }
    status_mark(cv, d.x - HEM_UI_NUDGE * scale, d.y + 0.5f * d.h, HEM_UI_S3 * scale, color, scale);
    draw_wrapped(cv, f, nk_rect(b.x + indent, b.y, b.w - indent, b.h), text,
                 hem_nk(HEM_COL_TEXT, 255));
}

int hem_ui_card(struct nk_context *ctx, const char *kicker, unsigned kicker_color,
                const char *title, const char *body, float scale) {
    struct nk_rect b;
    const enum nk_widget_layout_states st = nk_widget(&b, ctx);
    const float radius = hem_theme_radius(HEM_UI_R_MD) * scale;
    if (st == NK_WIDGET_INVALID) {
        hem_ui_focus_widget(ctx, b, radius, scale); /* keeps its place in the Tab order */
        return 0;
    }
    const struct nk_input *in = &ctx->input;
    /* NK_WIDGET_ROM says only that the pointer is not over the widget: the keyboard and a
     * screen reader still use it. Only a disabled widget is disabled. */
    const int enabled = st != NK_WIDGET_DISABLED;
    const int hover = st == NK_WIDGET_VALID && nk_input_is_mouse_hovering_rect(in, b);
    const int down = hover && nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    int clicked = (hover && hem_ui_clicked(ctx, b)) ||
                  (hem_ui_focus_widget(ctx, b, radius, scale) && enabled);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_BUTTON, title, b);
    if (ak) {
        snprintf(ak->description, sizeof ak->description, "%s%s%s", kicker ? kicker : "",
                 kicker && kicker[0] && body && body[0] ? ". " : "", body ? body : "");
        ak->disabled = !enabled;
        ak->actions |= HEM_A11Y_ACT_CLICK;
        clicked |= enabled && hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
    }
    AnimSlot *an = anim_slot(ctx, title, b);
    an->hover = approach(an->hover, hover ? 1.0f : 0.0f, 20.0f);
    an->press = approach(an->press, down ? 1.0f : 0.0f, 30.0f);

    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    struct nk_color fill = mix(hem_nk(HEM_COL_HEADER, 255), hem_nk(HEM_COL_HOVER, 255), an->hover);
    fill = mix(fill, hem_nk(HEM_COL_PRESSED, 255), an->press);
    nk_fill_rect(cv, b, hem_theme_radius(HEM_UI_R_MD) * scale, fill);

    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *tf = hem_theme_font_title() ? hem_theme_font_title() : f;
    const struct nk_user_font *sf = hem_theme_font_small() ? hem_theme_font_small() : f;
    /* 16 px inset on the 4 px grid, like the panels */
    const float px = HEM_UI_S4 * scale, w = b.w - 2 * px;
    float y = b.y + HEM_UI_S3 * scale;
    if (kicker && kicker[0]) {
        nk_draw_text(cv, nk_rect(b.x + px, y, w, sf->height), kicker, (int)strlen(kicker), sf,
                     hem_nk(HEM_COL_NONE, 0), hem_nk(kicker_color, 255));
        y += sf->height + HEM_UI_S1 * scale;
    }
    const struct nk_color tcol =
        mix(hem_nk(HEM_COL_TITLE, HEM_A_MARK), hem_nk(HEM_COL_TITLE, 255), an->hover);
    char tbuf[160];
    snprintf(tbuf, sizeof tbuf, "%s", title);
    hem_ui_fit_text(tf, tbuf, sizeof tbuf, w);
    nk_draw_text(cv, nk_rect(b.x + px, y, w, tf->height), tbuf, (int)strlen(tbuf), tf,
                 hem_nk(HEM_COL_NONE, 0), tcol);
    y += tf->height + HEM_UI_S1 * scale;
    if (body && body[0]) {
        /* on the card's fill: label-2 (label-3 is below 4.5:1 on a fill) */
        draw_wrapped(cv, f, nk_rect(b.x + px, y, w, b.y + b.h - HEM_UI_S3 * scale - y), body,
                     hem_nk(HEM_COL_TEXT, 255));
    }
    return clicked;
}

/* ------------------------------------------------------------------ segmented control */

/* A segment's share of its row: the same for all, or (content-sized) its label's width plus
 * the padding on both sides. */
static float seg_weight(const struct nk_user_font *f, const char *label, int fit, float scale) {
    if (!fit) {
        return 1.0f;
    }
    return f->width(f->userdata, f->height, label, (int)strlen(label)) +
           2.0f * HEM_UI_SEG_PAD_X * scale;
}

/* Segment i of `count` in b, laid out in `rows` rows of ceil(count / rows) segments, the rows
 * splitting b's height; each row fills b's width, its segments in proportion to their
 * weights. */
static struct nk_rect seg_rect(struct nk_rect b, const float *wt, int count, int rows, int i) {
    const int per = (count + rows - 1) / rows;
    const int row = i / per, first = row * per;
    const int last = first + per < count ? first + per : count;
    float sum = 0.0f, before = 0.0f;
    for (int k = first; k < last; ++k) {
        sum += wt[k];
        if (k < i) {
            before += wt[k];
        }
    }
    const float rh = b.h / (float)rows;
    const float x = sum > 0.0f ? b.w * before / sum : 0.0f;
    const float w = sum > 0.0f ? b.w * wt[i] / sum : 0.0f;
    return nk_rect(b.x + x, b.y + rh * (float)row, w, rh);
}

static struct nk_rect rect_lerp(struct nk_rect a, struct nk_rect b, float t) {
    return nk_rect(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.w + (b.w - a.w) * t,
                   a.h + (b.h - a.h) * t);
}

#define SEG_MAX 16 /* segments in one control */

static int segmented_impl(struct nk_context *ctx, const char *const *items, int count, int selected,
                          int rows, int fit, float scale) {
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID || count < 1) {
        hem_ui_focus_widget(ctx, b, hem_theme_radius(HEM_UI_R_SM) * scale, scale);
        return selected;
    }
    if (count > SEG_MAX) {
        count = SEG_MAX;
    }
    if (rows < 1) {
        rows = 1;
    }
    if (rows > count) {
        rows = count;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_input *in = &ctx->input;
    const struct nk_user_font *f = ctx->style.font;
    const float r = hem_theme_radius(HEM_UI_R_SM) * scale;
    float wt[SEG_MAX];
    struct nk_rect seg[SEG_MAX];
    for (int i = 0; i < count; ++i) {
        wt[i] = seg_weight(f, items[i], fit, scale);
    }
    for (int i = 0; i < count; ++i) {
        seg[i] = seg_rect(b, wt, count, rows, i);
    }
    if (hem_ui_focus_widget(ctx, b, r, scale)) {
        selected = (selected + 1) % count; /* Space / Enter: the next choice */
    }
    /* a radio group with a radio button per choice; the group takes the focus */
    HemA11yNode *ag = hem_a11y_ui_control(ctx, HEM_A11Y_RADIO_GROUP, NULL, b);
    if (ag) {
        snprintf(ag->value, sizeof ag->value, "%s", items[selected]);
        ag->actions |= HEM_A11Y_ACT_INCREMENT | HEM_A11Y_ACT_DECREMENT;
        if (hem_a11y_ui_take(ag, HEM_A11Y_ACT_INCREMENT, NULL)) {
            selected = (selected + 1) % count;
        } else if (hem_a11y_ui_take(ag, HEM_A11Y_ACT_DECREMENT, NULL)) {
            selected = (selected + count - 1) % count;
        }
        hem_a11y_ui_enter(ag); /* its choices go under it */
        for (int i = 0; i < count; ++i) {
            HemA11yNode *ri = hem_a11y_ui_add(ctx, HEM_A11Y_RADIO, items[i], seg[i]);
            if (ri) {
                ri->toggled = (signed char)(i == selected);
                ri->selected = (unsigned char)(i == selected);
                ri->actions |= HEM_A11Y_ACT_CLICK;
                if (hem_a11y_ui_take(ri, HEM_A11Y_ACT_CLICK, NULL)) {
                    selected = i;
                }
            }
        }
        hem_a11y_ui_close();
    }
    AnimSlot *an = anim_slot(ctx, items[0], b);
    if (!an->init) {
        an->on = (float)selected;
        an->init = 1;
    }
    const int glass = hem_ui_on_glass(); /* on a glass panel the glass is its track */
    if (!glass) {
        nk_fill_rect(cv, b, r, hem_nk(HEM_COL_WELL, 255));
    }
    int hovered = -1;
    for (int i = 0; i < count; ++i) {
        if (nk_input_is_mouse_hovering_rect(in, seg[i])) {
            hovered = i;
            if (hem_ui_clicked(ctx, seg[i])) {
                selected = i;
            }
        }
    }
    if (!an->on_tw.t && an->on_tw.from == an->on_tw.to) {
        an->on_tw.from = an->on_tw.to = an->on; /* first use: no move */
        an->on_tw.t = 1.0f;
    }
    an->on = spring(an->on, &an->on_tw, (float)selected);
    /* the indicator slides from segment to segment (through the ones between, row by row) */
    float on = an->on < 0.0f ? 0.0f : an->on;
    if (on > (float)(count - 1)) {
        on = (float)(count - 1);
    }
    const int i0 = (int)on;
    const int i1 = i0 + 1 < count ? i0 + 1 : i0;
    const struct nk_rect at = rect_lerp(seg[i0], seg[i1], on - (float)i0);
    const float pad = HEM_UI_SEG_INSET * scale;
    const struct nk_rect ind = nk_rect(at.x + pad, at.y + pad, at.w - 2 * pad, at.h - 2 * pad);
    /* the selected segment: white with black text, a fill change, not a colour alone */
    nk_fill_rect(cv, ind, r - HEM_UI_NUDGE_SM * scale, hem_nk(HEM_COL_PRIMARY, 255));
    for (int i = 0; i < count; ++i) {
        const int n = (int)strlen(items[i]);
        const float tw = f->width(f->userdata, f->height, items[i], n);
        const struct nk_rect sr = seg[i];
        audit_fit(items[i], tw, sr.w);
        const unsigned c = i == selected  ? HEM_COL_ON_PRIMARY
                           : i == hovered ? (glass ? HEM_COL_TITLE : HEM_COL_TEXT)
                                          : hem_ui_text_color(HEM_COL_TEXT_DIM);
        nk_draw_text(
            cv,
            nk_rect(sr.x + (sr.w - tw) * 0.5f, sr.y + (sr.h - f->height) * 0.5f, tw + 2, f->height),
            items[i], n, f, hem_nk(HEM_COL_NONE, 0), hem_nk(c, 255));
    }
    return selected;
}

int hem_ui_segmented(struct nk_context *ctx, const char *const *items, int count, int selected,
                     float scale) {
    return segmented_impl(ctx, items, count, selected, 1, 0, scale);
}

int hem_ui_segmented_fit(struct nk_context *ctx, const char *const *items, int count, int selected,
                         int rows, float scale) {
    return segmented_impl(ctx, items, count, selected, rows, 1, scale);
}

void hem_ui_segmented_fit_rects(const struct nk_user_font *f, const char *const *items, int count,
                                int rows, struct nk_rect b, float scale, struct nk_rect *out) {
    if (!f || count < 1 || count > SEG_MAX) {
        return;
    }
    rows = rows < 1 ? 1 : (rows > count ? count : rows);
    float wt[SEG_MAX];
    for (int i = 0; i < count; ++i) {
        wt[i] = seg_weight(f, items[i], 1, scale);
    }
    for (int i = 0; i < count; ++i) {
        out[i] = seg_rect(b, wt, count, rows, i);
    }
}

float hem_ui_segmented_fit_w(const struct nk_user_font *f, const char *const *items, int count,
                             float scale) {
    float w = 0.0f;
    for (int i = 0; f && i < count; ++i) {
        w += seg_weight(f, items[i], 1, scale);
    }
    return w;
}

/* ------------------------------------------------------------------ toggle switch */

static int toggle_impl(struct nk_context *ctx, const char *label, int *value, float scale,
                       int show_label) {
    struct nk_rect b;
    const float fw = HEM_UI_SWITCH_W * scale,
                fh = HEM_UI_SWITCH_H * scale; /* the ring goes round the switch */
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        hem_ui_focus_target(ctx, nk_rect(b.x, b.y + (b.h - fh) * 0.5f, fw, fh), b, fh * 0.5f,
                            scale);
        return 0;
    }
    const struct nk_input *in = &ctx->input;
    const int hover = nk_input_is_mouse_hovering_rect(in, b);
    int changed = 0;
    /* the ring goes round the switch; the whole row takes the click */
    const int keyed = hem_ui_focus_target(ctx, nk_rect(b.x, b.y + (b.h - fh) * 0.5f, fw, fh), b,
                                          fh * 0.5f, scale);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_SWITCH, label, b);
    int pressed = 0;
    if (ak) {
        ak->actions |= HEM_A11Y_ACT_CLICK;
        pressed = hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
    }
    if ((hover && hem_ui_clicked(ctx, b)) || keyed || pressed) {
        *value = !*value;
        changed = 1;
    }
    if (ak) {
        ak->toggled = (signed char)(*value != 0);
    }
    AnimSlot *an = anim_slot(ctx, label, b);
    if (!an->init) {
        an->on = *value ? 1.0f : 0.0f;
        an->init = 1;
    }
    if (!an->on_tw.t && an->on_tw.from == an->on_tw.to) {
        an->on_tw.from = an->on_tw.to = an->on; /* first use: no move */
        an->on_tw.t = 1.0f;
    }
    an->on = spring(an->on, &an->on_tw, *value ? 1.0f : 0.0f);
    an->hover = approach(an->hover, hover ? 1.0f : 0.0f, 20.0f);

    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float tw = HEM_UI_SWITCH_W * scale, th = HEM_UI_SWITCH_H * scale;
    const struct nk_rect track = nk_rect(b.x, b.y + (b.h - th) * 0.5f, tw, th);
    const struct nk_color off =
        mix(hem_nk(HEM_COL_TOGGLE_OFF, 255), hem_nk(HEM_COL_TOGGLE_OFF_H, 255), an->hover);
    nk_fill_rect(cv, track, th * 0.5f, mix(off, hem_nk(HEM_COL_PRIMARY, 255), an->on));
    const float k = th - 2 * HEM_UI_SWITCH_INSET * scale;
    const float kx =
        track.x + HEM_UI_SWITCH_INSET * scale + (tw - k - 2 * HEM_UI_SWITCH_INSET * scale) * an->on;
    /* the knob is a circle at float precision: it glides, it doesn't step a pixel at a time */
    nk_fill_circle(cv, nk_rect(kx, track.y + HEM_UI_SWITCH_INSET * scale, k, k),
                   mix(hem_nk(HEM_COL_KNOB_OFF, 255), hem_nk(HEM_COL_ON_PRIMARY, 255), an->on));

    if (!show_label) {
        if (hover && !nk_input_is_mouse_down(in, NK_BUTTON_LEFT)) {
            nk_tooltip(ctx, label);
        }
        return changed;
    }
    const struct nk_user_font *f = ctx->style.font;
    const int n = (int)strlen(label);
    const float lw = f->width(f->userdata, f->height, label, n);
    audit_fit(label, tw + HEM_UI_S2 * scale + lw, b.w);
    nk_draw_text(cv,
                 nk_rect(track.x + tw + HEM_UI_S2 * scale, b.y + (b.h - f->height) * 0.5f, lw + 2,
                         f->height),
                 label, n, f, hem_nk(HEM_COL_NONE, 0),
                 mix(hem_nk(HEM_COL_TEXT, 255), hem_nk(HEM_COL_TITLE, 255), an->hover));
    return changed;
}

int hem_ui_toggle(struct nk_context *ctx, const char *label, int *value, float scale) {
    return toggle_impl(ctx, label, value, scale, 1);
}

int hem_ui_toggle_compact(struct nk_context *ctx, const char *label, int *value, float scale) {
    return toggle_impl(ctx, label, value, scale, 0);
}

/* ------------------------------------------------------------------ scrubber */

int hem_ui_scrubber(struct nk_context *ctx, const char *name, int *v, int max, float scale,
                    const HemUiTrackMarks *marks) {
    struct nk_rect b;
    const enum nk_widget_layout_states st = nk_widget(&b, ctx);
    const int old = *v;
    if (max < 1) {
        max = 1;
    }
    const int keyed = hem_ui_focus_widget(ctx, b, HEM_UI_FOCUS_R_SWITCH * scale, scale);
    if (st == NK_WIDGET_INVALID) {
        return 0;
    }
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_SLIDER, name, b);
    if (ak) {
        ak->has_num = 1;
        ak->num = *v;
        ak->num_min = 0;
        ak->num_max = max;
        ak->num_step = 1.0;
        ak->actions |= HEM_A11Y_ACT_INCREMENT | HEM_A11Y_ACT_DECREMENT | HEM_A11Y_ACT_SET_VALUE;
        HemA11yAction a;
        if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_INCREMENT, NULL)) {
            *v += 1;
        } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_DECREMENT, NULL)) {
            *v -= 1;
        } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_SET_VALUE, &a) && a.has_num) {
            *v = (int)(a.num + 0.5);
        }
    }
    if (keyed) {
        *v += 1; /* Space / Enter: the next frame */
    }
    const float thumb = HEM_UI_SCRUB_THUMB * scale, track = HEM_UI_SCRUB_TRACK * scale;
    const float x0 = b.x + 0.5f * thumb, x1 = b.x + b.w - 0.5f * thumb;
    const struct nk_input *in = &ctx->input;
    const int over = nk_input_is_mouse_hovering_rect(in, b);
    const int held = in->mouse.buttons[NK_BUTTON_LEFT].down &&
                     nk_input_has_mouse_click_down_in_rect(in, NK_BUTTON_LEFT, b, nk_true);
    if (held && x1 > x0) {
        const float t = (in->mouse.pos.x - x0) / (x1 - x0);
        *v = (int)floorf((t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t)) * (float)max + 0.5f);
    }
    *v = *v < 0 ? 0 : (*v > max ? max : *v);
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float cy = b.y + 0.5f * b.h;
    const float tx = x0 + (x1 - x0) * (float)*v / (float)max;
    /* one track, one thickness: the rest in the off-track fill, the part played in white */
    nk_fill_rect(cv, nk_rect(x0, cy - 0.5f * track, x1 - x0, track), 0.5f * track,
                 hem_nk(over || held ? HEM_COL_TOGGLE_OFF_H : HEM_COL_TOGGLE_OFF, 255));
    nk_fill_rect(cv, nk_rect(x0, cy - 0.5f * track, tx - x0, track), 0.5f * track,
                 hem_nk(HEM_COL_PRIMARY, 255));
    if (marks && marks->loop_first >= 0) {
        /* the loop: the track twice as thick between a white tick at each end, played or
         * not as along the rest; its thickness, not a colour, marks it */
        const float loop = HEM_UI_SCRUB_LOOP * scale, tick = HEM_UI_SCRUB_TICK * scale;
        const int f0 = marks->loop_first < max ? marks->loop_first : max;
        const int f1 =
            marks->loop_last < f0 ? f0 : (marks->loop_last > max ? max : marks->loop_last);
        const float lx0 = x0 + (x1 - x0) * (float)f0 / (float)max;
        const float lx1 = x0 + (x1 - x0) * (float)f1 / (float)max;
        nk_fill_rect(cv, nk_rect(lx0, cy - 0.5f * loop, lx1 - lx0, loop), HEM_UI_R0 * scale,
                     hem_nk(over || held ? HEM_COL_TOGGLE_OFF_H : HEM_COL_TOGGLE_OFF, 255));
        const float played = tx < lx1 ? tx : lx1;
        if (played > lx0) {
            nk_fill_rect(cv, nk_rect(lx0, cy - 0.5f * loop, played - lx0, loop), HEM_UI_R0 * scale,
                         hem_nk(HEM_COL_PRIMARY, 255));
        }
        const float th = HEM_UI_SCRUB_TICK_H * scale;
        nk_fill_rect(cv, nk_rect(lx0 - 0.5f * tick, cy - 0.5f * th, tick, th), HEM_UI_R0 * scale,
                     hem_nk(HEM_COL_PRIMARY, 255));
        nk_fill_rect(cv, nk_rect(lx1 - 0.5f * tick, cy - 0.5f * th, tick, th), HEM_UI_R0 * scale,
                     hem_nk(HEM_COL_PRIMARY, 255));
    }
    if (marks) {
        /* markers: white diamonds just above the track (white keeps 9.89:1 on glass over a
         * white backdrop, where an orange mark would need a solid patch) */
        const float d = 0.5f * HEM_UI_SCRUB_MARKER * scale;
        const float my = cy - 0.5f * HEM_UI_SCRUB_TICK_H * scale - 0.5f * d;
        for (int i = 0; i < marks->n_marker; ++i) {
            const int f =
                marks->marker[i] < 0 ? 0 : (marks->marker[i] > max ? max : marks->marker[i]);
            const float mx = x0 + (x1 - x0) * (float)f / (float)max;
            const float pts[8] = {mx, my - d, mx + d, my, mx, my + d, mx - d, my};
            nk_fill_polygon(cv, pts, 4, hem_nk(HEM_COL_PRIMARY, 255));
        }
    }
    nk_fill_circle(cv, nk_rect(tx - 0.5f * thumb, cy - 0.5f * thumb, thumb, thumb),
                   hem_nk(HEM_COL_PRIMARY, 255));
    return *v != old;
}

/* ------------------------------------------------------------------ status */

/* A status mark next to its words (approved point 7: colour never alone): an error is a red
 * disc with a cross, a warning an orange triangle with a bar and a dot, OK or ready (the
 * primary, white) a check mark; anything else a dot. `s` is the mark's size. */
static void status_mark(struct nk_command_buffer *cv, float x, float cy, float s, unsigned color,
                        float scale) {
    const float lw = 1.6f * (scale > 1.0f ? scale : 1.0f);
    const struct nk_color c = hem_nk(color, 255), ink = hem_nk(HEM_COL_BG, 255);
    if (color == HEM_COL_ALERT) {
        nk_fill_circle(cv, nk_rect(x, cy - 0.5f * s, s, s), c);
        const float q = 0.22f * s, mx = x + 0.5f * s;
        nk_stroke_line(cv, mx - q, cy - q, mx + q, cy + q, lw, ink);
        nk_stroke_line(cv, mx - q, cy + q, mx + q, cy - q, lw, ink);
    } else if (color == HEM_COL_WARN) {
        nk_fill_triangle(cv, x + 0.5f * s, cy - 0.55f * s, x + s, cy + 0.45f * s, x, cy + 0.45f * s,
                         c);
        const float mx = x + 0.5f * s;
        nk_stroke_line(cv, mx, cy - 0.2f * s, mx, cy + 0.1f * s, lw, ink);
        nk_fill_circle(cv, nk_rect(mx - 0.08f * s, cy + 0.2f * s, 0.16f * s, 0.16f * s), ink);
    } else if (color == HEM_COL_PRIMARY) {
        const float pts[6] = {x + 0.1f * s,  cy, x + 0.4f * s, cy + 0.3f * s, x + 0.95f * s,
                              cy - 0.35f * s};
        nk_stroke_polyline(cv, pts, 3, lw, c);
    } else {
        const float d = 0.7f * s;
        nk_fill_circle(cv, nk_rect(x + 0.5f * (s - d), cy - 0.5f * d, d, d), c);
    }
}

void hem_ui_tag(struct nk_context *ctx, const char *text, unsigned color, int blink, float scale) {
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    /* a state (Ready, Running, Edited): a status whose changes are announced politely; its
     * node keeps one id while the words change ("Status" is the name, the words the value) */
    HemA11yNode *ak = hem_a11y_ui_add(ctx, HEM_A11Y_STATUS, "Status", b);
    if (ak) {
        snprintf(ak->value, sizeof ak->value, "%s", text);
        ak->live = HEM_A11Y_LIVE_POLITE;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const float dot = HEM_UI_S2 * scale, mark = HEM_UI_S3 * scale;
    hem_ui_audit_status(text, color);
    if (blink) { /* running: the dot pulses, except under Reduce Motion */
        if (!hem_ui_reduce_motion()) {
            const float a = 0.5f + 0.5f * (float)sin(g_time * 4.0);
            const float h = dot + HEM_UI_S2 * scale * a;
            nk_fill_rect(
                cv, nk_rect(b.x + (dot - h) * 0.5f, b.y + (b.h - h) * 0.5f, h, h), h * 0.5f,
                hem_nk(color, (unsigned char)(HEM_A_PULSE * (1.0f - a) + HEM_A_PULSE_MIN)));
        }
        nk_fill_rect(cv, nk_rect(b.x, b.y + (b.h - dot) * 0.5f, dot, dot), dot * 0.5f,
                     hem_nk(color, 255));
    } else {
        status_mark(cv, b.x - HEM_UI_NUDGE * scale, b.y + 0.5f * b.h, mark, color, scale);
    }
    const int n = (int)strlen(text);
    const float tw = f->width(f->userdata, f->height, text, n);
    nk_draw_text(
        cv,
        nk_rect(b.x + dot + HEM_UI_S2 * scale, b.y + (b.h - f->height) * 0.5f, tw + 2, f->height),
        text, n, f, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
}

/* ------------------------------------------------------------------ quantity field */

typedef struct QField {
    unsigned key;
    long last_frame;
    int active;
    char text[64];
} QField;

#define QFIELDS 32
static QField g_q[QFIELDS];

static QField *qfield(struct nk_context *ctx, const char *id) {
    unsigned h = 2166136261u;
    if (ctx->current) {
        h = hash_str(h, ctx->current->name_string);
    }
    h = hash_str(h, id);
    QField *oldest = &g_q[0];
    for (int i = 0; i < QFIELDS; ++i) {
        if (g_q[i].key == h && g_q[i].last_frame >= g_frame - 2) {
            g_q[i].last_frame = g_frame;
            return &g_q[i];
        }
        if (g_q[i].last_frame < oldest->last_frame) {
            oldest = &g_q[i];
        }
    }
    memset(oldest, 0, sizeof *oldest);
    oldest->key = h;
    oldest->last_frame = g_frame;
    return oldest;
}

static void quantity_text(double v, const char *unit, char *out, size_t size) {
    if (unit && unit[0]) {
        hem_format_si(v, unit, 5, 1, out, size);
    } else {
        snprintf(out, size, "%.6g", v); /* units-lint: ok: editable text strtod reads back */
    }
}

/* A text field's text, caret and selection for screen readers (in characters, as Nuklear
 * counts them); while it has the cursor it has the screen reader's focus. */
static void a11y_text_state(struct nk_context *ctx, HemA11yNode *ak, const char *text,
                            nk_flags ev) {
    snprintf(ak->value, sizeof ak->value, "%s", text);
    if ((ev & NK_EDIT_ACTIVE) && ctx->current) {
        const struct nk_text_edit *te = &ctx->text_edit;
        ak->has_selection = 1;
        ak->caret = te->select_start != te->select_end ? te->select_end : te->cursor;
        ak->anchor = te->select_start != te->select_end ? te->select_start : te->cursor;
        ak->focused = 1;
    }
}

nk_flags hem_ui_edit(struct nk_context *ctx, nk_flags flags, char *buf, int size, const char *name,
                     int in_ring) {
    const struct nk_rect b = nk_widget_bounds(ctx);
    HemA11yNode *ak = in_ring ? hem_a11y_ui_control(ctx, HEM_A11Y_TEXT_INPUT, name, b)
                              : hem_a11y_ui_add(ctx, HEM_A11Y_TEXT_INPUT, name, b);
    nk_flags extra = 0;
    if (ak) {
        ak->actions |= HEM_A11Y_ACT_SET_VALUE;
        HemA11yAction a;
        if (size > 0 && hem_a11y_ui_take(ak, HEM_A11Y_ACT_SET_VALUE, &a)) {
            snprintf(buf, (size_t)size, "%s", a.value); /* as if typed and committed */
            extra = NK_EDIT_COMMITED;
        }
    }
    const nk_flags ev = nk_edit_string_zero_terminated(ctx, flags, buf, size, nk_filter_default);
    if (ak) {
        a11y_text_state(ctx, ak, buf, ev);
    }
    return ev | extra;
}

int hem_ui_quantity(struct nk_context *ctx, const char *id, double *v, const char *unit, double lo,
                    double hi) {
    QField *q = qfield(ctx, id);
    if (!q->active) {
        quantity_text(*v, unit, q->text, sizeof q->text);
    }
    const struct nk_rect fb = nk_widget_bounds(ctx);
    hem_ui_focus_edit(ctx);
    /* a text field with its value as text and as a number in SI base units */
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_TEXT_INPUT, NULL, fb);
    int changed = 0;
    if (ak) {
        ak->has_num = 1;
        ak->num = *v;
        ak->num_min = lo;
        ak->num_max = hi;
        ak->actions |= HEM_A11Y_ACT_SET_VALUE | HEM_A11Y_ACT_INCREMENT | HEM_A11Y_ACT_DECREMENT;
        HemA11yAction a;
        double nv = *v;
        if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_SET_VALUE, &a)) {
            if (a.has_num) {
                nv = a.num;
            } else if (hem_parse_si(a.value, unit ? unit : "", 1.0, &nv) != 0) {
                nv = *v;
            }
        } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_INCREMENT, NULL)) {
            hem_ui_quantity_step(&nv, 1, lo, hi);
        } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_DECREMENT, NULL)) {
            hem_ui_quantity_step(&nv, -1, lo, hi);
        }
        nv = nv < lo ? lo : (nv > hi ? hi : nv);
        if (nv != *v) {
            *v = nv;
            changed = 1;
            q->active = 0;
            quantity_text(*v, unit, q->text, sizeof q->text);
        }
    }
    const nk_flags ev =
        nk_edit_string_zero_terminated(ctx, (nk_flags)NK_EDIT_FIELD | (nk_flags)NK_EDIT_SIG_ENTER,
                                       q->text, (int)sizeof q->text, nk_filter_default);
    if (ak) {
        a11y_text_state(ctx, ak, q->text, ev);
    }
    if (ev & NK_EDIT_ACTIVATED) {
        q->active = 1;
    }
    if (ev & (NK_EDIT_COMMITTED | NK_EDIT_DEACTIVATED)) {
        /* a bare number keeps the prefix the field was showing */
        const double bare = unit && unit[0] ? hem_si_prefix(*v, NULL) : 1.0;
        double nv = 0.0;
        if (hem_parse_si(q->text, unit ? unit : "", bare, &nv) == 0) {
            nv = nv < lo ? lo : (nv > hi ? hi : nv);
            if (nv != *v) {
                *v = nv;
                changed = 1;
            }
        }
        q->active = 0;
        if (ev & NK_EDIT_COMMITTED) {
            nk_edit_unfocus(ctx);
        }
        quantity_text(*v, unit, q->text, sizeof q->text);
    }
    return changed;
}

void hem_ui_quantity_step(double *v, int dir, double lo, double hi) {
    double step = hem_si_step(*v);
    if (*v == 0.0) {
        step = lo > 0.0 ? lo : hem_si_step(hi > 0.0 ? hi * 1e-3 : 1.0);
    }
    double nv = *v + (double)dir * step;
    nv = nv < lo ? lo : (nv > hi ? hi : nv);
    *v = nv;
}

/* ------------------------------------------------------------------ text helpers */

int hem_ui_fit_text(const struct nk_user_font *f, char *text, size_t size, float width) {
    int n = (int)strlen(text);
    if (f->width(f->userdata, f->height, text, n) <= width) {
        return 0;
    }
    static const char ell[] = "\xe2\x80\xa6";
    /* the kept text plus the ellipsis (3 bytes) and the terminator must fit in `size` (and in
     * tmp below); start from the longest such prefix that ends on a whole character */
    if (size < sizeof ell) {
        text[0] = '\0';
        return 1;
    }
    const size_t room = size - sizeof ell < 480u ? size - sizeof ell : 480u;
    n = (int)hem_utf8_fit(text, room) + 1; /* the loop steps back one character first */
    while (n > 0) {
        --n;
        while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80) {
            --n; /* whole UTF-8 characters only */
        }
        char tmp[512];
        snprintf(tmp, sizeof tmp, "%.*s%s", n, text, ell);
        if (f->width(f->userdata, f->height, tmp, (int)strlen(tmp)) <= width) {
            hem_utf8_copy(text, size, tmp);
            return 1;
        }
    }
    text[0] = '\0';
    return 1;
}

float hem_ui_text_bottom(struct nk_command_buffer *cv, const struct nk_user_font *f, float x,
                         float bottom, const char *text, unsigned color) {
    const int n = (int)strlen(text);
    const float w = f->width(f->userdata, f->height, text, n);
    const struct nk_rect r = nk_rect(x, bottom - f->height, w + 2, f->height);
    hem_ui_text_patch(cv, r, color);
    nk_draw_text(cv, r, text, n, f, hem_nk(HEM_COL_NONE, 0), hem_nk(hem_ui_text_color(color), 255));
    return w;
}

void hem_ui_label_fit(struct nk_context *ctx, const char *text, unsigned color, float scale) {
    (void)scale;
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    const struct nk_user_font *f = ctx->style.font;
    hem_a11y_ui_label(ctx, text, b); /* the whole text, also when it is cut on screen */
    char buf[512];
    snprintf(buf, sizeof buf, "%s", text);
    const int cut = hem_ui_fit_text(f, buf, sizeof buf, b.w);
    nk_draw_text(
        nk_window_get_canvas(ctx), nk_rect(b.x, b.y + (b.h - f->height) * 0.5f, b.w + 2, f->height),
        buf, (int)strlen(buf), f, hem_nk(HEM_COL_NONE, 0), hem_nk(hem_ui_text_color(color), 255));
    if (cut && nk_input_is_mouse_hovering_rect(&ctx->input, b)) {
        nk_tooltip(ctx, text);
    }
}

void hem_ui_kv(struct nk_context *ctx, const char *key, const char *value, unsigned value_color) {
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    HemA11yNode *ak = hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, key, b);
    if (ak) {
        snprintf(ak->value, sizeof ak->value, "%s", value);
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *m = hem_theme_font_mono() ? hem_theme_font_mono() : f;
    /* one baseline: the bottoms of both texts on the body font's line in the row */
    const float bottom = b.y + (b.h + f->height) * 0.5f;
    const float kw = hem_ui_text_bottom(cv, f, b.x, bottom, key, HEM_COL_TEXT_DIM);
    char v[256];
    snprintf(v, sizeof v, "%s", value);
    const int cut =
        hem_ui_fit_text(m, v, sizeof v, b.w - kw - HEM_UI_GAP * (f->height / HEM_TYPE_BASE));
    const float vw = m->width(m->userdata, m->height, v, (int)strlen(v));
    hem_ui_text_bottom(cv, m, b.x + b.w - vw, bottom, v, value_color);
    if (cut && nk_input_is_mouse_hovering_rect(&ctx->input, b)) {
        nk_tooltip(ctx, value);
    }
}

int hem_ui_link(struct nk_context *ctx, const char *text, unsigned color, nk_flags align) {
    struct nk_rect b;
    const enum nk_widget_layout_states st = nk_widget(&b, ctx);
    if (st == NK_WIDGET_INVALID) {
        hem_ui_focus_widget(ctx, b, 0.0f, g_fs->scale); /* keeps its place in the Tab order */
        return 0;
    }
    const struct nk_user_font *f = ctx->style.font;
    const int n = (int)strlen(text);
    const float tw = f->width(f->userdata, f->height, text, n);
    float x = b.x;
    if (align & NK_TEXT_ALIGN_RIGHT) {
        x = b.x + b.w - tw;
    } else if (align & NK_TEXT_ALIGN_CENTERED) {
        x = b.x + (b.w - tw) * 0.5f;
    }
    const struct nk_rect hit = nk_rect(x, b.y, tw, b.h);
    const int hover = st != NK_WIDGET_ROM && nk_input_is_mouse_hovering_rect(&ctx->input, hit);
    /* white and underlined (approved point 18): the underline, not a colour, says "link" */
    (void)color;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float ty = b.y + (b.h - f->height) * 0.5f;
    nk_draw_text(cv, nk_rect(x, ty, tw + 2, f->height), text, n, f, hem_nk(HEM_COL_NONE, 0),
                 hem_nk(HEM_COL_LINK, 255));
    const float lw = g_fs->scale > 1.0f ? g_fs->scale : 1.0f;
    const float uy = ty + f->height + (hover ? HEM_UI_LINK_LINE_HOVER : HEM_UI_LINK_LINE) * lw;
    nk_stroke_line(cv, x, uy, x + tw, uy, (hover ? HEM_UI_LINK_LINE_HOVER : HEM_UI_LINK_LINE) * lw,
                   hem_nk(HEM_COL_LINK, 255));
    const int keyed = hem_ui_focus_widget(ctx, hit, 0.0f, g_fs->scale) && st != NK_WIDGET_DISABLED;
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_LINK, text, hit);
    int pressed = 0;
    if (ak && st != NK_WIDGET_DISABLED) {
        ak->actions |= HEM_A11Y_ACT_CLICK;
        pressed = hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
    }
    return (hover && hem_ui_clicked(ctx, hit)) || keyed || pressed;
}

void hem_ui_draw_mark(struct nk_command_buffer *cv, float x, float y, float size, float scale) {
    /* HEM's mark, the faceted lotus atom: eight solid diamond petals (the tips of four orbits)
     * around a solid nucleus, in near-white. The design is the 100-unit square of
     * assets/brand/hem_mark.svg; its 6..94 part fills the size x size box. */
    const float k = size / 88.0f;
    const float cx = x + 44.0f * k, cy = y + 44.0f * k;
    const struct nk_color c = hem_nk(HEM_COL_TITLE, 255);
    const float round_w = fmaxf(HEM_UI_STROKE_MARK_MIN * scale, 3.2f * k); /* softens the corners */
    for (int i = 0; i < 8; ++i) {
        const float a = (float)i * 0.78539816f - 1.57079633f;
        const float ux = cosf(a), uy = sinf(a), vx = -uy, vy = ux;
        const float r[4] = {19.0f, 27.0f, 42.0f, 27.0f};
        const float w[4] = {0.0f, 7.8f, 0.0f, -7.8f};
        float pts[8];
        for (int j = 0; j < 4; ++j) {
            pts[2 * j] = cx + (r[j] * ux + w[j] * vx) * k;
            pts[2 * j + 1] = cy + (r[j] * uy + w[j] * vy) * k;
        }
        nk_fill_polygon(cv, pts, 4, c);
        nk_stroke_polygon(cv, pts, 4, round_w, c);
    }
    const float rn = fmaxf(HEM_UI_MARK_NUCLEUS_MIN * scale, 9.0f * k);
    nk_fill_circle(cv, nk_rect(cx - rn, cy - rn, 2.0f * rn, 2.0f * rn), c);
}
