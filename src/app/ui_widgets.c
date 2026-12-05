#include "app/ui_widgets.h"

#include "app/theme.h"
#include "app/ui_theme.h"

#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------ animation state */

#define ANIM_SLOTS 128

typedef struct AnimSlot {
    unsigned key;
    float hover, press, on;
    long last_frame;
    int init; /* state seeded from the widget value on first use */
} AnimSlot;

static AnimSlot g_anim[ANIM_SLOTS];
static long g_frame = 0;
static float g_dt = 1.0f / 60.0f;
static double g_time = 0.0;

void hem_ui_frame(double dt) {
    g_frame++;
    g_dt = (float)(dt > 0.0 && dt < 0.25 ? dt : 1.0 / 60.0);
    g_time += g_dt;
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

static float approach(float v, float target, float rate) {
    const float k = 1.0f - expf(-rate * g_dt);
    return v + (target - v) * k;
}

static struct nk_color mix(struct nk_color a, struct nk_color b, float t) {
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return nk_rgba((int)(a.r + (b.r - a.r) * t), (int)(a.g + (b.g - a.g) * t),
                   (int)(a.b + (b.b - a.b) * t), (int)(a.a + (b.a - a.a) * t));
}

/* ------------------------------------------------------------------ drawing helpers */

/* Rectangle with small rounded corners and a 45-degree notch at the top-right corner. */
static void notched_rect(struct nk_command_buffer *cv, struct nk_rect r, float notch,
                         struct nk_color fill, struct nk_color edge, float line) {
    const float pts[10] = {r.x,           r.y,         r.x + r.w - notch, r.y,
                           r.x + r.w,     r.y + notch, r.x + r.w,         r.y + r.h,
                           r.x,           r.y + r.h};
    if (fill.a) {
        nk_fill_polygon(cv, pts, 5, fill);
    }
    if (edge.a) {
        nk_stroke_polygon(cv, pts, 5, line, edge);
    }
}

/* Letter-spaced text drawn glyph by glyph; returns the drawn width. */
static float spaced_width(const struct nk_user_font *f, const char *t, float spacing) {
    float w = 0.0f;
    const int n = (int)strlen(t);
    for (int i = 0; i < n; ++i) {
        w += f->width(f->userdata, f->height, t + i, 1) + (i + 1 < n ? spacing : 0.0f);
    }
    return w;
}

static void spaced_text(struct nk_command_buffer *cv, const struct nk_user_font *f, float x,
                        float y, const char *t, float spacing, struct nk_color c) {
    const int n = (int)strlen(t);
    for (int i = 0; i < n; ++i) {
        const float gw = f->width(f->userdata, f->height, t + i, 1);
        nk_draw_text(cv, nk_rect(x, y, gw + 2, f->height), t + i, 1, f, nk_rgba(0, 0, 0, 0), c);
        x += gw + spacing;
    }
}

static void draw_icon(struct nk_command_buffer *cv, HemIcon icon, float cx, float cy, float s,
                      struct nk_color c, float scale) {
    const float lw = 1.6f * scale;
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
    case HEM_ICON_RESET:
    case HEM_ICON_RELOAD: {
        /* 300-degree arc with an arrow head */
        float pts[2 * 14];
        int n = 0;
        for (int i = 0; i < 14; ++i) {
            const float a = (float)(0.35 + 5.2 * i / 13.0);
            pts[n++] = cx + 0.6f * s * cosf(a);
            pts[n++] = cy - 0.6f * s * sinf(a);
        }
        nk_stroke_polyline(cv, pts, 14, lw, c);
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
    case HEM_ICON_NONE:
        break;
    }
}

/* ------------------------------------------------------------------ button */

int hem_ui_button(struct nk_context *ctx, const char *label, HemIcon icon, HemButtonKind kind,
                  unsigned accent, float scale) {
    struct nk_rect b;
    const enum nk_widget_layout_states st = nk_widget(&b, ctx);
    if (st == NK_WIDGET_INVALID) {
        return 0;
    }
    const struct nk_input *in = &ctx->input;
    const int enabled = st != NK_WIDGET_ROM;
    const int hover = enabled && nk_input_is_mouse_hovering_rect(in, b);
    const int down = hover && nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    const int clicked = hover && nk_input_is_mouse_released(in, NK_BUTTON_LEFT);
    AnimSlot *an = anim_slot(ctx, label, b);
    an->hover = approach(an->hover, hover ? 1.0f : 0.0f, 18.0f);
    an->press = approach(an->press, down ? 1.0f : 0.0f, 30.0f);

    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_color acc = hem_nk(accent, 255);
    const float notch = 5.0f * scale;
    struct nk_color fill, edge, text;
    if (kind == HEM_BTN_PRIMARY) {
        fill = mix(hem_nk(accent, 215), acc, an->hover);
        fill = mix(fill, hem_nk(accent, 170), an->press);
        edge = hem_nk(accent, 255);
        text = hem_nk(HEM_COL_BG, 255);
    } else {
        const unsigned hov = kind == HEM_BTN_DANGER ? HEM_COL_ALERT : accent;
        fill = mix(hem_nk(0x121915, 255), hem_nk(hov, 34), an->hover);
        fill = mix(fill, hem_nk(hov, 60), an->press);
        edge = mix(hem_nk(0x2A3A31, 255), hem_nk(hov, 220), an->hover);
        text = mix(hem_nk(0xC9D9CE, 255), hem_nk(hov, 255), an->hover);
    }
    /* soft outer glow on hover */
    if (an->hover > 0.02f) {
        const float g = 2.0f * scale;
        const struct nk_color glow =
            kind == HEM_BTN_DANGER ? hem_nk(HEM_COL_ALERT, (unsigned char)(40 * an->hover))
                                   : hem_nk(accent, (unsigned char)(40 * an->hover));
        notched_rect(cv, nk_rect(b.x - g, b.y - g, b.w + 2 * g, b.h + 2 * g), notch + g,
                     nk_rgba(0, 0, 0, 0), glow, 2.0f * scale);
    }
    notched_rect(cv, b, notch, fill, edge, 1.0f * scale);
    /* top highlight line for a subtle raised look */
    if (kind != HEM_BTN_PRIMARY) {
        nk_stroke_line(cv, b.x + 1, b.y + 1.0f, b.x + b.w - notch - 1, b.y + 1.0f, 1.0f,
                       hem_nk(0xFFFFFF, (unsigned char)(10 + 10 * an->hover)));
    }

    const struct nk_user_font *f = ctx->style.font;
    const float spacing = 1.2f * scale;
    const float isz = icon != HEM_ICON_NONE ? 9.0f * scale : 0.0f;
    const float gap = (icon != HEM_ICON_NONE && label[0]) ? 7.0f * scale : 0.0f;
    const float tw = label[0] ? spaced_width(f, label, spacing) : 0.0f;
    const float total = isz + gap + tw;
    const float dy = an->press * 1.0f * scale;
    float x = b.x + (b.w - total) * 0.5f;
    const float cy = b.y + b.h * 0.5f + dy;
    if (icon != HEM_ICON_NONE) {
        draw_icon(cv, icon, x + isz * 0.5f, cy, isz, text, scale);
        x += isz + gap;
    }
    if (label[0]) {
        spaced_text(cv, f, x, cy - f->height * 0.5f, label, spacing, text);
    }
    return clicked;
}

/* ------------------------------------------------------------------ segmented control */

int hem_ui_segmented(struct nk_context *ctx, const char *const *items, int count, int selected,
                     float scale) {
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID || count < 1) {
        return selected;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_input *in = &ctx->input;
    const struct nk_user_font *f = ctx->style.font;
    AnimSlot *an = anim_slot(ctx, items[0], b);
    if (!an->init) {
        an->on = (float)selected; /* animated indicator position */
        an->init = 1;
    }
    nk_fill_rect(cv, b, 2.0f * scale, hem_nk(0x0A0E0C, 255));
    nk_stroke_rect(cv, b, 2.0f * scale, 1.0f * scale, hem_nk(0x24332A, 255));
    const float sw = b.w / (float)count;
    for (int i = 0; i < count; ++i) {
        struct nk_rect s = nk_rect(b.x + sw * (float)i, b.y, sw, b.h);
        if (nk_input_is_mouse_hovering_rect(in, s)) {
            nk_fill_rect(cv, nk_rect(s.x + 2, s.y + 2, s.w - 4, s.h - 4), 2.0f * scale,
                         hem_nk(HEM_COL_ACCENT, 18));
            if (nk_input_is_mouse_released(in, NK_BUTTON_LEFT)) {
                selected = i;
            }
        }
    }
    an->on = approach(an->on, (float)selected, 20.0f);
    const float pos = an->on;
    struct nk_rect ind = nk_rect(b.x + sw * pos + 2.0f * scale, b.y + 2.0f * scale,
                                 sw - 4.0f * scale, b.h - 4.0f * scale);
    nk_fill_rect(cv, ind, 2.0f * scale, hem_nk(HEM_COL_ACCENT, 46));
    nk_stroke_rect(cv, ind, 2.0f * scale, 1.0f * scale, hem_nk(HEM_COL_ACCENT, 200));
    nk_fill_rect(cv, nk_rect(ind.x + 4 * scale, ind.y + ind.h - 2.0f * scale, ind.w - 8 * scale,
                             1.5f * scale),
                 0, hem_nk(HEM_COL_ACCENT, 255));
    for (int i = 0; i < count; ++i) {
        const float spacing = 1.2f * scale;
        const float tw = spaced_width(f, items[i], spacing);
        const struct nk_color c =
            i == selected ? hem_nk(HEM_COL_ACCENT, 255) : hem_nk(HEM_COL_TEXT, 255);
        spaced_text(cv, f, b.x + sw * (float)i + (sw - tw) * 0.5f, b.y + (b.h - f->height) * 0.5f,
                    items[i], spacing, c);
    }
    return selected;
}

/* ------------------------------------------------------------------ toggle switch */

int hem_ui_toggle(struct nk_context *ctx, const char *label, int *value, float scale) {
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return 0;
    }
    const struct nk_input *in = &ctx->input;
    const int hover = nk_input_is_mouse_hovering_rect(in, b);
    int changed = 0;
    if (hover && nk_input_is_mouse_released(in, NK_BUTTON_LEFT)) {
        *value = !*value;
        changed = 1;
    }
    AnimSlot *an = anim_slot(ctx, label, b);
    if (!an->init) {
        an->on = *value ? 1.0f : 0.0f;
        an->init = 1;
    }
    an->on = approach(an->on, *value ? 1.0f : 0.0f, 22.0f);
    an->hover = approach(an->hover, hover ? 1.0f : 0.0f, 18.0f);

    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float tw = 26.0f * scale, th = 13.0f * scale;
    const struct nk_rect track = nk_rect(b.x, b.y + (b.h - th) * 0.5f, tw, th);
    const struct nk_color off_fill = hem_nk(0x0A0E0C, 255);
    const struct nk_color on_fill = hem_nk(HEM_COL_ACCENT, 60);
    nk_fill_rect(cv, track, 2.0f * scale, mix(off_fill, on_fill, an->on));
    nk_stroke_rect(cv, track, 2.0f * scale, 1.0f * scale,
                   mix(mix(hem_nk(0x2A3A31, 255), hem_nk(HEM_COL_ACCENT, 140), an->hover),
                       hem_nk(HEM_COL_ACCENT, 230), an->on));
    const float k = th - 4.0f * scale;
    const float kx = track.x + 2.0f * scale + (tw - k - 4.0f * scale) * an->on;
    nk_fill_rect(cv, nk_rect(kx, track.y + 2.0f * scale, k, k), 1.5f * scale,
                 mix(hem_nk(0x5A6B60, 255), hem_nk(HEM_COL_ACCENT, 255), an->on));

    const struct nk_user_font *f = ctx->style.font;
    const int n = (int)strlen(label);
    const float lw = f->width(f->userdata, f->height, label, n);
    nk_draw_text(cv, nk_rect(track.x + tw + 8.0f * scale, b.y + (b.h - f->height) * 0.5f, lw + 2,
                             f->height),
                 label, n, f, nk_rgba(0, 0, 0, 0),
                 mix(hem_nk(HEM_COL_TEXT, 255), hem_nk(0xE6F2EA, 255), an->hover));
    return changed;
}

/* ------------------------------------------------------------------ status tag */

void hem_ui_tag(struct nk_context *ctx, const char *text, unsigned color, int blink, float scale) {
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const float spacing = 1.2f * scale;
    const float tw = spaced_width(f, text, spacing);
    const float pad = 8.0f * scale, dot = 6.0f * scale;
    const float w = pad + dot + 6.0f * scale + tw + pad;
    const float h = f->height + 6.0f * scale;
    const struct nk_rect r = nk_rect(b.x, b.y + (b.h - h) * 0.5f, w, h);
    nk_fill_rect(cv, r, 2.0f * scale, hem_nk(color, 28));
    nk_stroke_rect(cv, r, 2.0f * scale, 1.0f * scale, hem_nk(color, 120));
    float a = 1.0f;
    if (blink) {
        a = 0.45f + 0.55f * (0.5f + 0.5f * (float)sin(g_time * 5.0));
    }
    nk_fill_rect(cv, nk_rect(r.x + pad, r.y + (h - dot) * 0.5f, dot, dot), 1.0f * scale,
                 hem_nk(color, (unsigned char)(255 * a)));
    spaced_text(cv, f, r.x + pad + dot + 6.0f * scale, r.y + (h - f->height) * 0.5f, text,
                spacing, hem_nk(color, 255));
}
