/*
 * The Sketch view's controls (sketch_ui.h). Icons follow the owner's mockups: strokes on a
 * 24-unit grid, scaled to the size asked for, in one colour.
 */
#include "app/sketch_ui.h"

#include "app/a11y_ui.h"
#include "app/glass.h"
#include "app/ui_drawdata.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "cad/sketch.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PI 3.14159265358979323846

/* ------------------------------------------------------------------ icons */

typedef struct Pen {
    struct nk_command_buffer *cv;
    float cx, cy, u, th;
    struct nk_color c;
} Pen;

static float px(const Pen *p, float x) {
    return p->cx + (x - 0.5f * HEM_UI_SK_ICON_UNITS) * p->u;
}
static float py(const Pen *p, float y) {
    return p->cy + (y - 0.5f * HEM_UI_SK_ICON_UNITS) * p->u;
}

static void ln(const Pen *p, float x0, float y0, float x1, float y1) {
    hem_vec_stroke_line(p->cv, px(p, x0), py(p, y0), px(p, x1), py(p, y1), p->th, p->c);
}

/* An open polyline through n points (grid units). */
static void pl(const Pen *p, int n, const float *xy) {
    float q[2 * 16] = {0};
    for (int i = 0; i < n && i < 16; ++i) {
        q[2 * i] = px(p, xy[2 * i]);
        q[2 * i + 1] = py(p, xy[2 * i + 1]);
    }
    hem_vec_stroke_polyline(p->cv, q, n < 16 ? n : 16, p->th, p->c);
}

static void pg(const Pen *p, int n, const float *xy) {
    float q[2 * 16] = {0};
    for (int i = 0; i < n && i < 16; ++i) {
        q[2 * i] = px(p, xy[2 * i]);
        q[2 * i + 1] = py(p, xy[2 * i + 1]);
    }
    hem_vec_stroke_polygon(p->cv, q, n < 16 ? n : 16, p->th, p->c);
}

static void circ(const Pen *p, float x, float y, float r) {
    hem_vec_stroke_circle(p->cv, nk_rect(px(p, x - r), py(p, y - r), 2 * r * p->u, 2 * r * p->u),
                          p->th, p->c);
}

static void dot(const Pen *p, float x, float y, float r) {
    hem_vec_fill_circle(p->cv, nk_rect(px(p, x - r), py(p, y - r), 2 * r * p->u, 2 * r * p->u),
                        p->c);
}

/* An arc about (x, y) from a0 to a1 degrees, screen angles (y down: 270 is up). */
static void arc(const Pen *p, float x, float y, float r, float a0, float a1) {
    float q[2 * 16] = {0};
    for (int i = 0; i < 16; ++i) {
        const double a = (a0 + (a1 - a0) * i / 15.0) * PI / 180.0;
        q[2 * i] = px(p, x + r * (float)cos(a));
        q[2 * i + 1] = py(p, y + r * (float)sin(a));
    }
    hem_vec_stroke_polyline(p->cv, q, 16, p->th, p->c);
}

static void rect(const Pen *p, float x, float y, float w, float h) {
    const float q[8] = {x, y, x + w, y, x + w, y + h, x, y + h};
    pg(p, 4, q);
}

/* A dashed line: dashes `d` units long, gaps as long; at most 512 dashes, counted with an
 * integer (nothing for a dash that is not positive or a length that is not finite). */
static void dash(const Pen *p, float x0, float y0, float x1, float y1, float d) {
    const float len = hypotf(x1 - x0, y1 - y0);
    if (!(d > 0.0f) || !isfinite(len) || !(len > 0.0f)) {
        return;
    }
    const float periods = len / (2.0f * d);
    if (!isfinite(periods)) {
        return;
    }
    const int n = periods > 512.0f ? 512 : (int)ceilf(periods);
    for (int i = 0; i < n; ++i) {
        const float s = (float)i * 2.0f * d;
        const float e = fminf(s + d, len);
        ln(p, x0 + (x1 - x0) * s / len, y0 + (y1 - y0) * s / len, x0 + (x1 - x0) * e / len,
           y0 + (y1 - y0) * e / len);
    }
}

/* A cubic Bezier (grid units). */
static void bez(const Pen *p, const float *c) {
    float q[2 * 12];
    for (int i = 0; i < 12; ++i) {
        const float t = (float)i / 11.0f, s = 1.0f - t;
        const float b0 = s * s * s, b1 = 3 * s * s * t, b2 = 3 * s * t * t, b3 = t * t * t;
        q[2 * i] = px(p, b0 * c[0] + b1 * c[2] + b2 * c[4] + b3 * c[6]);
        q[2 * i + 1] = py(p, b0 * c[1] + b1 * c[3] + b2 * c[5] + b3 * c[7]);
    }
    hem_vec_stroke_polyline(p->cv, q, 12, p->th, p->c);
}

HemSkIcon hem_sk_con_icon(int kind) {
    if (kind >= HEM_SKC_COINCIDENT && kind <= HEM_SKC_FIX) {
        return (HemSkIcon)(HEM_SKI_COINCIDENT + kind);
    }
    return HEM_SKI_DIMENSION;
}

void hem_sk_icon(struct nk_command_buffer *cv, HemSkIcon icon, float cx, float cy, float size,
                 struct nk_color c, float scale) {
    const Pen p = {cv, cx, cy, size / HEM_UI_SK_ICON_UNITS, HEM_UI_STROKE_EMPH * scale, c};
    switch (icon) {
    case HEM_SKI_SELECT: {
        const float q[] = {6, 3, 19, 11, 13, 13, 11, 19};
        pg(&p, 4, q);
        break;
    }
    case HEM_SKI_LINE:
        ln(&p, 5, 19, 19, 5);
        break;
    case HEM_SKI_POLYLINE: {
        const float q[] = {4, 18, 9, 9, 15, 15, 20, 4};
        pl(&p, 4, q);
        break;
    }
    case HEM_SKI_RECTANGLE:
        rect(&p, 4, 6, 16, 12);
        break;
    case HEM_SKI_CIRCLE:
        circ(&p, 12, 12, 8);
        break;
    case HEM_SKI_ARC:
        arc(&p, 13.9f, 16.4f, 9, 170, 305);
        break;
    case HEM_SKI_ELLIPSE: {
        float q[2 * 16];
        for (int i = 0; i < 16; ++i) {
            const double a = 2.0 * PI * i / 16.0;
            q[2 * i] = 12 + 9 * (float)cos(a);
            q[2 * i + 1] = 12 + 6 * (float)sin(a);
        }
        pg(&p, 16, q);
        break;
    }
    case HEM_SKI_SPLINE: {
        const float a[] = {3, 17, 7, 7, 10, 21, 13, 13}, b[] = {13, 13, 16, 5, 18, 7, 21, 9};
        bez(&p, a);
        bez(&p, b);
        break;
    }
    case HEM_SKI_POINT:
        circ(&p, 12, 12, 2.5f);
        ln(&p, 12, 4, 12, 7);
        ln(&p, 12, 17, 12, 20);
        ln(&p, 4, 12, 7, 12);
        ln(&p, 17, 12, 20, 12);
        break;
    case HEM_SKI_CONSTRUCTION:
        dash(&p, 4, 20, 20, 4, 3);
        break;
    case HEM_SKI_COINCIDENT:
        circ(&p, 9, 12, 4);
        circ(&p, 15, 12, 4);
        break;
    case HEM_SKI_POINT_ON:
        ln(&p, 4, 18, 20, 6);
        circ(&p, 12, 12, 3);
        break;
    case HEM_SKI_HORIZONTAL:
        ln(&p, 4, 12, 20, 12);
        ln(&p, 4, 8, 4, 16);
        ln(&p, 20, 8, 20, 16);
        break;
    case HEM_SKI_VERTICAL:
        ln(&p, 12, 4, 12, 20);
        ln(&p, 8, 4, 16, 4);
        ln(&p, 8, 20, 16, 20);
        break;
    case HEM_SKI_PARALLEL:
        ln(&p, 7, 19, 13, 5);
        ln(&p, 11, 19, 17, 5);
        break;
    case HEM_SKI_PERPENDICULAR: {
        const float q[] = {12, 15, 16, 15, 16, 19};
        ln(&p, 5, 19, 19, 19);
        ln(&p, 12, 19, 12, 5);
        pl(&p, 3, q);
        break;
    }
    case HEM_SKI_COLLINEAR:
        ln(&p, 3, 12, 10, 12);
        ln(&p, 14, 12, 21, 12);
        dot(&p, 12, 12, 1.2f);
        break;
    case HEM_SKI_TANGENT:
        circ(&p, 12, 14, 5);
        ln(&p, 3, 9, 21, 9);
        break;
    case HEM_SKI_CURVATURE:
        ln(&p, 3, 9, 21, 9);
        arc(&p, 12, 19, 10, 200, 340);
        break;
    case HEM_SKI_CONCENTRIC:
        circ(&p, 12, 12, 4);
        circ(&p, 12, 12, 8);
        break;
    case HEM_SKI_EQUAL:
        ln(&p, 5, 9, 19, 9);
        ln(&p, 5, 15, 19, 15);
        break;
    case HEM_SKI_SYMMETRIC:
        dash(&p, 12, 3, 12, 21, 2);
        circ(&p, 6, 12, 2.5f);
        circ(&p, 18, 12, 2.5f);
        break;
    case HEM_SKI_MIDPOINT: {
        const float q[] = {8, 12, 12, 7, 16, 12};
        ln(&p, 3, 16, 21, 16);
        pl(&p, 3, q);
        dot(&p, 12, 16, 2);
        break;
    }
    case HEM_SKI_FIX:
        rect(&p, 6, 11, 12, 9);
        ln(&p, 9, 11, 9, 8);
        ln(&p, 15, 11, 15, 8);
        arc(&p, 12, 8, 3, 180, 360);
        break;
    case HEM_SKI_DIMENSION: {
        const float a[] = {7, 9, 4, 12, 7, 15}, b[] = {17, 9, 20, 12, 17, 15};
        ln(&p, 4, 12, 20, 12);
        pl(&p, 3, a);
        pl(&p, 3, b);
        ln(&p, 4, 6, 4, 18);
        ln(&p, 20, 6, 20, 18);
        break;
    }
    case HEM_SKI_TRIM:
        circ(&p, 6, 7, 2.5f);
        circ(&p, 6, 17, 2.5f);
        ln(&p, 8, 8.5f, 20, 17);
        ln(&p, 8, 15.5f, 20, 7);
        break;
    case HEM_SKI_EXTEND:
        ln(&p, 3, 12, 13, 12);
        dash(&p, 13, 12, 20, 12, 2);
        ln(&p, 21, 5, 21, 19);
        break;
    case HEM_SKI_SPLIT:
        ln(&p, 3, 19, 10, 13);
        ln(&p, 14, 11, 21, 5);
        ln(&p, 8, 7, 16, 17);
        break;
    case HEM_SKI_OFFSET:
        rect(&p, 4, 4, 16, 16);
        rect(&p, 8, 8, 8, 8);
        break;
    case HEM_SKI_MIRROR: {
        const float a[] = {9, 7, 4, 17, 9, 17}, b[] = {15, 7, 20, 17, 15, 17};
        dash(&p, 12, 3, 12, 21, 2);
        pg(&p, 3, a);
        pg(&p, 3, b);
        break;
    }
    case HEM_SKI_FILLET:
        ln(&p, 4, 20, 4, 12);
        arc(&p, 12, 12, 8, 180, 270);
        ln(&p, 12, 4, 20, 4);
        break;
    case HEM_SKI_CHAMFER: {
        const float q[] = {4, 20, 4, 10, 10, 4, 20, 4};
        pl(&p, 4, q);
        break;
    }
    case HEM_SKI_PATTERN:
        rect(&p, 4, 4, 6, 6);
        rect(&p, 14, 4, 6, 6);
        rect(&p, 4, 14, 6, 6);
        rect(&p, 14, 14, 6, 6);
        break;
    case HEM_SKI_UNDO: {
        const float q[] = {9, 6, 4, 11, 9, 16};
        pl(&p, 3, q);
        ln(&p, 4, 11, 14, 11);
        arc(&p, 14, 16, 5, 270, 450);
        ln(&p, 14, 21, 12, 21);
        break;
    }
    case HEM_SKI_REDO: {
        const float q[] = {15, 6, 20, 11, 15, 16};
        pl(&p, 3, q);
        ln(&p, 20, 11, 10, 11);
        arc(&p, 10, 16, 5, 270, 90);
        ln(&p, 10, 21, 12, 21);
        break;
    }
    case HEM_SKI_CHECK: {
        const float q[] = {5, 12, 10, 17, 19, 7};
        pl(&p, 3, q);
        break;
    }
    case HEM_SKI_CHEVRON: {
        const float q[] = {6, 9, 12, 15, 18, 9};
        pl(&p, 3, q);
        break;
    }
    case HEM_SKI_MORE:
        dot(&p, 6, 12, 1.8f);
        dot(&p, 12, 12, 1.8f);
        dot(&p, 18, 12, 1.8f);
        break;
    case HEM_SKI_DELETE: {
        const float a[] = {10, 7, 10, 5, 14, 5, 14, 7}, b[] = {7, 7, 8, 19, 16, 19, 17, 7};
        ln(&p, 5, 7, 19, 7);
        pl(&p, 4, a);
        pl(&p, 4, b);
        break;
    }
    case HEM_SKI_WARN: {
        const float q[] = {12, 3, 22, 21, 2, 21};
        pg(&p, 3, q);
        ln(&p, 12, 10, 12, 14);
        dot(&p, 12, 17.5f, 1.2f);
        break;
    }
    case HEM_SKI_INFO:
        circ(&p, 12, 12, 9);
        ln(&p, 12, 11, 12, 16);
        dot(&p, 12, 8, 1.2f);
        break;
    case HEM_SKI_CLOSE:
        ln(&p, 6, 6, 18, 18);
        ln(&p, 18, 6, 6, 18);
        break;
    case HEM_SKI_GRID:
        rect(&p, 4, 4, 16, 16);
        ln(&p, 9.3f, 4, 9.3f, 20);
        ln(&p, 14.7f, 4, 14.7f, 20);
        ln(&p, 4, 9.3f, 20, 9.3f);
        ln(&p, 4, 14.7f, 20, 14.7f);
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ controls */

static float tw(const struct nk_user_font *f, const char *s) {
    return f->width(f->userdata, f->height, s, (int)strlen(s));
}

float hem_sk_button_w(const struct nk_user_font *f, const char *label, float scale) {
    if (!label || !label[0]) {
        return HEM_UI_SK_BTN * scale;
    }
    return (HEM_UI_SK_ICON + HEM_UI_S2 + HEM_UI_S3 + HEM_UI_S4) * scale + tw(f, label);
}

int hem_sk_button(struct nk_context *ctx, struct nk_rect r, HemSkIcon icon, const char *label,
                  const char *name, const char *desc, unsigned flags, float scale, int *hover) {
    const struct nk_input *in = &ctx->input;
    const int dis = (flags & HEM_SKB_DISABLED) != 0, on = (flags & HEM_SKB_ON) != 0;
    const int hv = nk_input_is_mouse_hovering_rect(in, r);
    const int down = hv && !dis && nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float rad = hem_theme_radius(HEM_UI_R_SM) * scale;
    if (on) {
        nk_fill_rect(cv, r, rad, hem_nk(HEM_COL_PRIMARY, 255));
    } else if (hv && !dis) {
        nk_fill_rect(cv, r, rad,
                     hem_nk(down ? HEM_COL_GLASS_PRESSED : HEM_COL_GLASS_HOVER,
                            down ? HEM_A_GLASS_PRESSED : HEM_A_GLASS_HOVER));
    }
    const struct nk_color ink =
        hem_nk(on ? HEM_COL_ON_PRIMARY : (hv ? HEM_COL_TITLE : HEM_COL_TEXT),
               dis ? HEM_A_SK_DISABLED : 255);
    const float isz = HEM_UI_SK_ICON * scale;
    const float ix = label && label[0] ? r.x + HEM_UI_S3 * scale + 0.5f * isz : r.x + 0.5f * r.w;
    hem_sk_icon(cv, icon, ix, r.y + 0.5f * r.h, isz, ink, scale);
    if (label && label[0]) {
        const struct nk_user_font *f = ctx->style.font;
        const float lx = ix + 0.5f * isz + HEM_UI_S2 * scale;
        nk_draw_text(cv, nk_rect(lx, r.y + 0.5f * (r.h - f->height), r.x + r.w - lx, f->height),
                     label, (int)strlen(label), f, hem_nk(HEM_COL_NONE, 0), ink);
    }
    if (hover) {
        *hover = hv;
    }
    const int keyed = hem_ui_focus_widget(ctx, r, rad, scale);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_BUTTON, name, r);
    int pressed = 0;
    if (ak) {
        snprintf(ak->description, sizeof ak->description, "%s", desc ? desc : "");
        ak->actions |= HEM_A11Y_ACT_CLICK;
        ak->disabled = (unsigned char)dis;
        if (flags & HEM_SKB_TOGGLE) {
            ak->toggled = (signed char)on;
        }
        if (flags & HEM_SKB_MENU) {
            ak->expanded = (signed char)on;
        }
        ak->selected = (unsigned char)(on && !(flags & (HEM_SKB_TOGGLE | HEM_SKB_MENU)));
        pressed = hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
    }
    return !dis && ((hv && hem_ui_clicked(ctx, r)) || keyed || pressed);
}

float hem_sk_kbd(struct nk_command_buffer *cv, const struct nk_user_font *f, float x, float cy,
                 const char *key, float scale) {
    const float pad = HEM_UI_SK_KBD_PAD * scale, w = tw(f, key) + 2.0f * pad;
    const float h = f->height + HEM_UI_S1 * scale;
    if (cv) {
        const struct nk_rect r = nk_rect(x, cy - 0.5f * h, w, h);
        nk_fill_rect(cv, r, hem_theme_radius(HEM_UI_R_XS) * scale, hem_nk(HEM_COL_SK_KBD, 255));
        nk_draw_text(cv, nk_rect(x + pad, cy - 0.5f * f->height, w, f->height), key,
                     (int)strlen(key), f, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
    }
    return w;
}

float hem_sk_wrap(struct nk_command_buffer *cv, const struct nk_user_font *f, float x, float y,
                  float w, const char *text, unsigned color) {
    const float lh = f->height * HEM_UI_SK_LEADING;
    float h = 0.0f;
    const char *p = text;
    while (p && *p) {
        while (*p == ' ') {
            ++p;
        }
        if (!*p) {
            break;
        }
        int take = -1;
        for (int i = 0; p[i]; ++i) {
            if (p[i + 1] == ' ' || !p[i + 1]) {
                if (f->width(f->userdata, f->height, p, i + 1) > w && take > 0) {
                    break;
                }
                take = i + 1;
            }
        }
        if (cv) {
            nk_draw_text(cv, nk_rect(x, y + h, w, f->height), p, take, f, hem_nk(HEM_COL_NONE, 0),
                         hem_nk(color, 255));
        }
        h += lh;
        p += take;
    }
    return h > 0.0f ? h - (lh - f->height) : 0.0f;
}

void hem_sk_tooltip(struct nk_context *ctx, struct nk_rect anchor, struct nk_rect bounds,
                    const char *title, const char *key, const char *help, float scale) {
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *bf = ctx->style.font;
    const struct nk_user_font *sf = hem_theme_font_small() ? hem_theme_font_small() : bf;
    const float pad = HEM_UI_S3 * scale, w = HEM_UI_SK_TIP_W * scale;
    const float iw = w - 2.0f * pad;
    const float hh = hem_sk_wrap(NULL, sf, 0, 0, iw, help, 0);
    const float h = 2.0f * pad + bf->height + (hh > 0.0f ? HEM_UI_S1 * scale + hh : 0.0f);
    /* right of the anchor, else below it, else left; inside the view */
    float x = anchor.x + anchor.w + HEM_UI_S2 * scale, y = anchor.y;
    if (x + w > bounds.x + bounds.w) {
        x = anchor.x;
        y = anchor.y + anchor.h + HEM_UI_S2 * scale;
    }
    x = fmaxf(bounds.x, fminf(x, bounds.x + bounds.w - w));
    y = fmaxf(bounds.y, fminf(y, bounds.y + bounds.h - h));
    const struct nk_rect r = nk_rect(x, y, w, h);
    hem_ui_glass(cv, r, hem_theme_radius(HEM_UI_R_MD) * scale, HEM_GLASS_SHADOW);
    nk_draw_text(cv, nk_rect(x + pad, y + pad, iw, bf->height), title, (int)strlen(title), bf,
                 hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
    if (key && key[0]) {
        const float kw = hem_sk_kbd(NULL, sf, 0, 0, key, scale);
        hem_sk_kbd(cv, sf, x + w - pad - kw, y + pad + 0.5f * bf->height, key, scale);
    }
    if (hh > 0.0f) {
        hem_sk_wrap(cv, sf, x + pad, y + pad + bf->height + HEM_UI_S1 * scale, iw, help,
                    HEM_COL_TEXT);
    }
}

int hem_sk_menu_row(struct nk_context *ctx, struct nk_rect r, HemSkIcon icon, const char *label,
                    const char *key, int disabled, float scale) {
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *sf = hem_theme_font_small() ? hem_theme_font_small() : f;
    const int hv = nk_input_is_mouse_hovering_rect(&ctx->input, r) && !disabled;
    const float rad = hem_theme_radius(HEM_UI_R_SM) * scale;
    if (hv) {
        nk_fill_rect(cv, r, rad, hem_nk(HEM_COL_GLASS_HOVER, HEM_A_GLASS_HOVER));
    }
    const struct nk_color ink =
        hem_nk(hv ? HEM_COL_TITLE : HEM_COL_TEXT, disabled ? HEM_A_SK_DISABLED : 255);
    const float isz = HEM_UI_SK_BADGE_ICON * scale, x0 = r.x + HEM_UI_S3 * scale;
    hem_sk_icon(cv, icon, x0 + 0.5f * isz, r.y + 0.5f * r.h, isz, ink, scale);
    const float lx = x0 + isz + HEM_UI_S3 * scale;
    nk_draw_text(cv, nk_rect(lx, r.y + 0.5f * (r.h - f->height), r.x + r.w - lx, f->height), label,
                 (int)strlen(label), f, hem_nk(HEM_COL_NONE, 0), ink);
    if (key && key[0]) {
        const float kw = hem_sk_kbd(NULL, sf, 0, 0, key, scale);
        hem_sk_kbd(cv, sf, r.x + r.w - HEM_UI_S3 * scale - kw, r.y + 0.5f * r.h, key, scale);
    }
    const int keyed = hem_ui_focus_widget(ctx, r, rad, scale);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_MENU_ITEM, label, r);
    int pressed = 0;
    if (ak) {
        ak->actions |= HEM_A11Y_ACT_CLICK;
        ak->disabled = (unsigned char)disabled;
        pressed = hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
    }
    return !disabled && ((hv && hem_ui_clicked(ctx, r)) || keyed || pressed);
}
