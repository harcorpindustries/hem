#include "app/ui_theme.h"

#include <string.h>

struct nk_color hem_nk(unsigned hex, unsigned char alpha) {
    return nk_rgba((int)((hex >> 16) & 0xFF), (int)((hex >> 8) & 0xFF), (int)(hex & 0xFF),
                   (int)alpha);
}

void hem_theme_apply(struct nk_context *ctx, float scale) {
    struct nk_color t[NK_COLOR_COUNT];
    t[NK_COLOR_TEXT] = hem_nk(HEM_COL_TEXT, 255);
    t[NK_COLOR_WINDOW] = hem_nk(HEM_COL_PANEL, 245);
    t[NK_COLOR_HEADER] = hem_nk(HEM_COL_HEADER, 255);
    t[NK_COLOR_BORDER] = hem_nk(HEM_COL_BORDER, 255);
    t[NK_COLOR_BUTTON] = hem_nk(0x111714, 255);
    t[NK_COLOR_BUTTON_HOVER] = hem_nk(0x18231D, 255);
    t[NK_COLOR_BUTTON_ACTIVE] = hem_nk(0x1F3327, 255);
    t[NK_COLOR_TOGGLE] = hem_nk(0x151C18, 255);
    t[NK_COLOR_TOGGLE_HOVER] = hem_nk(0x1C2721, 255);
    t[NK_COLOR_TOGGLE_CURSOR] = hem_nk(HEM_COL_ACCENT, 255);
    t[NK_COLOR_SELECT] = hem_nk(0x111714, 255);
    t[NK_COLOR_SELECT_ACTIVE] = hem_nk(0x2A2410, 255);
    t[NK_COLOR_SLIDER] = hem_nk(0x151C18, 255);
    t[NK_COLOR_SLIDER_CURSOR] = hem_nk(HEM_COL_ACCENT, 200);
    t[NK_COLOR_SLIDER_CURSOR_HOVER] = hem_nk(HEM_COL_ACCENT, 255);
    t[NK_COLOR_SLIDER_CURSOR_ACTIVE] = hem_nk(HEM_COL_WARN, 255);
    t[NK_COLOR_PROPERTY] = hem_nk(0x111714, 255);
    t[NK_COLOR_EDIT] = hem_nk(0x0A0E0C, 255);
    t[NK_COLOR_EDIT_CURSOR] = hem_nk(HEM_COL_ACCENT, 255);
    t[NK_COLOR_COMBO] = hem_nk(0x111714, 255);
    t[NK_COLOR_CHART] = hem_nk(0x0A0E0C, 255);
    t[NK_COLOR_CHART_COLOR] = hem_nk(HEM_COL_ACCENT, 255);
    t[NK_COLOR_CHART_COLOR_HIGHLIGHT] = hem_nk(HEM_COL_WARN, 255);
    t[NK_COLOR_SCROLLBAR] = hem_nk(0x0A0E0C, 255);
    t[NK_COLOR_SCROLLBAR_CURSOR] = hem_nk(0x24332A, 255);
    t[NK_COLOR_SCROLLBAR_CURSOR_HOVER] = hem_nk(0x2F4437, 255);
    t[NK_COLOR_SCROLLBAR_CURSOR_ACTIVE] = hem_nk(HEM_COL_ACCENT, 160);
    t[NK_COLOR_TAB_HEADER] = hem_nk(HEM_COL_HEADER, 255);
    t[NK_COLOR_KNOB] = hem_nk(0x151C18, 255);
    t[NK_COLOR_KNOB_CURSOR] = hem_nk(HEM_COL_ACCENT, 200);
    t[NK_COLOR_KNOB_CURSOR_HOVER] = hem_nk(HEM_COL_ACCENT, 255);
    t[NK_COLOR_KNOB_CURSOR_ACTIVE] = hem_nk(HEM_COL_WARN, 255);
    nk_style_from_table(ctx, t);

    struct nk_style *s = &ctx->style;
    const float r0 = hem_theme_radius(HEM_UI_R0) * scale;
    const float rs = hem_theme_radius(HEM_UI_R_SM) * scale;
    const float rm = hem_theme_radius(HEM_UI_R_MD) * scale; /* popups */
    s->window.popup_border = 1.0f * scale;
    (void)rm;
    const float rl = hem_theme_radius(HEM_UI_R_LG) * scale;
    (void)rl;

    s->window.rounding = r0;
    s->window.border = 1.0f * scale;
    s->window.group_border = 1.0f * scale;
    s->window.padding = nk_vec2(12 * scale, 10 * scale);
    s->window.group_padding = nk_vec2(4 * scale, 4 * scale);
    s->window.spacing = nk_vec2(6 * scale, 6 * scale);
    s->window.scrollbar_size = nk_vec2(6 * scale, 6 * scale);
    s->window.border_color = hem_nk(HEM_COL_BORDER, 255);
    s->window.group_border_color = hem_nk(HEM_COL_BORDER, 255);
    s->window.popup_border_color = hem_nk(HEM_COL_ACCENT, 120);
    s->window.combo_border_color = hem_nk(HEM_COL_ACCENT, 120);
    s->window.header.padding = nk_vec2(8 * scale, 4 * scale);
    s->window.header.label_normal = hem_nk(HEM_COL_ACCENT, 255);
    s->window.header.label_hover = hem_nk(HEM_COL_ACCENT, 255);
    s->window.header.label_active = hem_nk(HEM_COL_ACCENT, 255);

    s->button.rounding = rs;
    s->button.border = 1.0f * scale;
    s->button.border_color = hem_nk(0x2A3A31, 255);
    s->button.text_normal = hem_nk(HEM_COL_TEXT, 255);
    s->button.text_hover = hem_nk(HEM_COL_ACCENT, 255);
    s->button.text_active = hem_nk(HEM_COL_WARN, 255);
    s->button.padding = nk_vec2(4 * scale, 2 * scale);
    s->contextual_button.rounding = r0;
    s->menu_button.rounding = r0;

    s->checkbox.border = 1.0f * scale;
    s->checkbox.border_color = hem_nk(0x2A3A31, 255);
    s->checkbox.text_normal = hem_nk(HEM_COL_TEXT, 255);
    s->checkbox.text_hover = hem_nk(HEM_COL_ACCENT, 255);
    s->checkbox.text_active = hem_nk(HEM_COL_ACCENT, 255);
    s->option.border = 1.0f * scale;
    s->option.border_color = hem_nk(0x2A3A31, 255);
    s->option.text_normal = hem_nk(HEM_COL_TEXT, 255);
    s->option.text_hover = hem_nk(HEM_COL_ACCENT, 255);
    s->option.text_active = hem_nk(HEM_COL_ACCENT, 255);

    s->selectable.rounding = r0;
    s->selectable.text_normal = hem_nk(HEM_COL_TEXT, 255);
    s->selectable.text_hover = hem_nk(HEM_COL_ACCENT, 255);
    s->selectable.text_normal_active = hem_nk(HEM_COL_WARN, 255);
    s->selectable.text_hover_active = hem_nk(HEM_COL_WARN, 255);

    s->slider.rounding = rs;
    s->slider.bar_height = 2.0f * scale;
    s->slider.cursor_size = nk_vec2(10 * scale, 10 * scale);
    s->slider.bar_normal = hem_nk(0x24332A, 255);
    s->slider.bar_hover = hem_nk(0x2F4437, 255);
    s->slider.bar_active = hem_nk(HEM_COL_ACCENT, 180);
    s->slider.bar_filled = hem_nk(HEM_COL_ACCENT, 200);

    s->progress.rounding = r0;
    s->progress.cursor_rounding = r0;
    s->progress.border = 1.0f * scale;
    s->progress.border_color = hem_nk(HEM_COL_BORDER, 255);
    s->progress.normal = nk_style_item_color(hem_nk(0x0A0E0C, 255));
    s->progress.cursor_normal = nk_style_item_color(hem_nk(HEM_COL_ACCENT, 200));
    s->progress.cursor_hover = nk_style_item_color(hem_nk(HEM_COL_ACCENT, 230));
    s->progress.cursor_active = nk_style_item_color(hem_nk(HEM_COL_WARN, 230));

    s->property.rounding = rs;
    s->property.border = 1.0f * scale;
    s->property.border_color = hem_nk(0x2A3A31, 255);
    s->property.label_normal = hem_nk(HEM_COL_TEXT, 255);
    s->property.label_hover = hem_nk(HEM_COL_ACCENT, 255);
    s->property.label_active = hem_nk(HEM_COL_WARN, 255);
    s->property.edit.rounding = r0;
    s->property.dec_button.rounding = r0;
    s->property.inc_button.rounding = r0;

    s->edit.rounding = rs;
    s->edit.border = 1.0f * scale;
    s->edit.border_color = hem_nk(0x2A3A31, 255);
    s->edit.text_normal = hem_nk(HEM_COL_TEXT, 255);
    s->edit.text_hover = hem_nk(HEM_COL_TEXT, 255);
    s->edit.text_active = hem_nk(HEM_COL_ACCENT, 255);
    s->edit.selected_normal = hem_nk(HEM_COL_ACCENT, 255);
    s->edit.selected_text_normal = hem_nk(HEM_COL_BG, 255);
    s->edit.scrollbar.rounding = r0;

    s->chart.rounding = r0;
    s->chart.border = 1.0f * scale;
    s->chart.border_color = hem_nk(HEM_COL_BORDER, 255);

    s->scrollh.rounding = r0;
    s->scrollh.rounding_cursor = r0;
    s->scrollv.rounding = r0;
    s->scrollv.rounding_cursor = r0;
    s->scrollh.show_buttons = 0;
    s->scrollv.show_buttons = 0;

    s->tab.rounding = r0;
    s->tab.border = 0.0f;
    s->tab.text = hem_nk(HEM_COL_ACCENT, 255);
    s->tab.tab_minimize_button.rounding = r0;
    s->tab.tab_maximize_button.rounding = r0;
    s->tab.node_minimize_button.rounding = r0;
    s->tab.node_maximize_button.rounding = r0;

    s->combo.rounding = rs;
    s->combo.border = 1.0f * scale;
    s->combo.border_color = hem_nk(0x2A3A31, 255);
    s->combo.label_normal = hem_nk(HEM_COL_TEXT, 255);
    s->combo.label_hover = hem_nk(HEM_COL_ACCENT, 255);
    s->combo.label_active = hem_nk(HEM_COL_WARN, 255);
    s->combo.button.rounding = r0;
}

int hem_ui_button_chamfer(struct nk_context *ctx, const char *label, unsigned accent, int active,
                          float scale) {
    struct nk_rect b;
    enum nk_widget_layout_states st = nk_widget(&b, ctx);
    if (st == NK_WIDGET_INVALID) {
        return 0;
    }
    const struct nk_input *in = &ctx->input;
    const int hover = st != NK_WIDGET_ROM && nk_input_is_mouse_hovering_rect(in, b);
    const int pressed = hover && nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    const int clicked = hover && nk_input_is_mouse_released(in, NK_BUTTON_LEFT);
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float c = 7.0f * scale;
    const float pts[12] = {b.x + c,       b.y,       b.x + b.w, b.y,       b.x + b.w, b.y + b.h - c,
                           b.x + b.w - c, b.y + b.h, b.x,       b.y + b.h, b.x,       b.y + c};
    struct nk_color fill = active ? hem_nk(accent, pressed ? 255 : 210)
                                  : hem_nk(pressed ? 0x1F3327 : (hover ? 0x18231D : 0x111714), 255);
    struct nk_color edge = hem_nk(accent, (unsigned char)(hover || active ? 255 : 150));
    nk_fill_polygon(cv, pts, 6, fill);
    nk_stroke_polygon(cv, pts, 6, 1.0f * scale, edge);
    const struct nk_user_font *f = ctx->style.font;
    const int len = (int)strlen(label);
    const float tw = f->width(f->userdata, f->height, label, len);
    struct nk_rect tr =
        nk_rect(b.x + (b.w - tw) * 0.5f, b.y + (b.h - f->height) * 0.5f, tw + 2, f->height);
    struct nk_color text =
        active ? hem_nk(HEM_COL_BG, 255) : hem_nk(hover ? accent : 0xC9D9CE, 255);
    nk_draw_text(cv, tr, label, len, f, nk_rgba(0, 0, 0, 0), text);
    return clicked;
}

void hem_ui_section(struct nk_context *ctx, const char *title, float scale) {
    nk_layout_row_dynamic(ctx, 20.0f * scale, 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    /* accent marker */
    const float my = b.y + b.h * 0.5f;
    nk_fill_rect(cv, nk_rect(b.x, my - 5.0f * scale, 2.0f * scale, 10.0f * scale), 0,
                 hem_nk(HEM_COL_ACCENT, 255));
    /* letter-spaced uppercase title */
    float x = b.x + 8.0f * scale;
    for (const char *p = title; *p; ++p) {
        char ch = (*p >= 'a' && *p <= 'z') ? (char)(*p - 32) : *p;
        const float gw = f->width(f->userdata, f->height, &ch, 1);
        nk_draw_text(cv, nk_rect(x, my - f->height * 0.5f, gw + 2, f->height), &ch, 1, f,
                     nk_rgba(0, 0, 0, 0), hem_nk(0xDDEBE2, 255));
        x += gw + 1.5f * scale;
    }
    /* fading rule to the right */
    const float x0 = x + 8.0f * scale, x1 = b.x + b.w;
    if (x0 < x1) {
        nk_fill_rect_multi_color(cv, nk_rect(x0, my, x1 - x0, 1.0f * scale),
                                 hem_nk(HEM_COL_ACCENT, 90), hem_nk(HEM_COL_ACCENT, 0),
                                 hem_nk(HEM_COL_ACCENT, 0), hem_nk(HEM_COL_ACCENT, 90));
    }
}

void hem_ui_brackets(struct nk_context *ctx, unsigned hex, float scale) {
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    struct nk_rect r = nk_window_get_bounds(ctx);
    nk_push_scissor(cv, r);
    const float m = 2.0f * scale, l = 12.0f * scale, t = 1.5f * scale;
    const struct nk_color c = hem_nk(hex, 230);
    const float x0 = r.x + m, y0 = r.y + m, x1 = r.x + r.w - m, y1 = r.y + r.h - m;
    nk_stroke_line(cv, x0, y0, x0 + l, y0, t, c);
    nk_stroke_line(cv, x0, y0, x0, y0 + l, t, c);
    nk_stroke_line(cv, x1, y0, x1 - l, y0, t, c);
    nk_stroke_line(cv, x1, y0, x1, y0 + l, t, c);
    nk_stroke_line(cv, x0, y1, x0 + l, y1, t, c);
    nk_stroke_line(cv, x0, y1, x0, y1 - l, t, c);
    nk_stroke_line(cv, x1, y1, x1 - l, y1, t, c);
    nk_stroke_line(cv, x1, y1, x1, y1 - l, t, c);
}

void hem_ui_label(struct nk_context *ctx, const char *text, unsigned hex, nk_flags align) {
    nk_label_colored(ctx, text, align, hem_nk(hex, 255));
}
