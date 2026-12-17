#include "app/ui_theme.h"

#include "app/a11y_ui.h"
#include "app/ui_widgets.h"

#include <string.h>

struct nk_color hem_nk(unsigned hex, unsigned char alpha) {
    return nk_rgba((int)((hex >> 16) & 0xFF), (int)((hex >> 8) & 0xFF), (int)(hex & 0xFF),
                   (int)alpha);
}

static const struct nk_user_font *g_font_title, *g_font_mono, *g_font_small;

static const unsigned k_traces[HEM_TRACE_COUNT] = HEM_TRACE_COLORS;

void hem_theme_set_fonts(const struct nk_user_font *title, const struct nk_user_font *mono,
                         const struct nk_user_font *small) {
    g_font_title = title;
    g_font_mono = mono;
    g_font_small = small;
}

const struct nk_user_font *hem_theme_font_title(void) {
    return g_font_title;
}

const struct nk_user_font *hem_theme_font_mono(void) {
    return g_font_mono;
}

const struct nk_user_font *hem_theme_font_small(void) {
    return g_font_small;
}

void hem_theme_apply(struct nk_context *ctx, float scale) {
    struct nk_color t[NK_COLOR_COUNT];
    t[NK_COLOR_TEXT] = hem_nk(HEM_COL_TEXT, 255);
    t[NK_COLOR_WINDOW] = hem_nk(HEM_COL_PANEL, 255);
    t[NK_COLOR_HEADER] = hem_nk(HEM_COL_PANEL, 255);
    t[NK_COLOR_BORDER] = hem_nk(HEM_COL_PANEL, 0); /* no borders, rims or outlines */
    t[NK_COLOR_BUTTON] = hem_nk(HEM_COL_HEADER, 255);
    t[NK_COLOR_BUTTON_HOVER] = hem_nk(HEM_COL_HOVER, 255);
    t[NK_COLOR_BUTTON_ACTIVE] = hem_nk(HEM_COL_PRESSED, 255);
    t[NK_COLOR_TOGGLE] = hem_nk(HEM_COL_HEADER, 255);
    t[NK_COLOR_TOGGLE_HOVER] = hem_nk(HEM_COL_HOVER, 255);
    t[NK_COLOR_TOGGLE_CURSOR] = hem_nk(HEM_COL_PRIMARY, 255);
    t[NK_COLOR_SELECT] = hem_nk(HEM_COL_PANEL, 255);
    t[NK_COLOR_SELECT_ACTIVE] = hem_nk(HEM_COL_PRIMARY, 255);
    t[NK_COLOR_SLIDER] = hem_nk(HEM_COL_TOGGLE_OFF, 255);
    t[NK_COLOR_SLIDER_CURSOR] = hem_nk(HEM_COL_TITLE, 255);
    t[NK_COLOR_SLIDER_CURSOR_HOVER] = hem_nk(HEM_COL_WHITE, 255);
    t[NK_COLOR_SLIDER_CURSOR_ACTIVE] = hem_nk(HEM_COL_PRIMARY, 255);
    /* fields: a 3:1 fill (1.4.11) with label text, no rim */
    t[NK_COLOR_PROPERTY] = hem_nk(HEM_COL_FIELD, 255);
    t[NK_COLOR_EDIT] = hem_nk(HEM_COL_FIELD, 255);
    t[NK_COLOR_EDIT_CURSOR] = hem_nk(HEM_COL_PRIMARY, 255);
    t[NK_COLOR_COMBO] = hem_nk(HEM_COL_HEADER, 255);
    t[NK_COLOR_CHART] = hem_nk(HEM_COL_WELL, 255);
    /* a chart's line is data: the first trace colour (data colours are not the chrome's) */
    t[NK_COLOR_CHART_COLOR] = hem_nk(k_traces[0], 255);
    t[NK_COLOR_CHART_COLOR_HIGHLIGHT] = hem_nk(k_traces[1], 255);
    t[NK_COLOR_SCROLLBAR] = hem_nk(HEM_COL_PANEL, 0);
    t[NK_COLOR_SCROLLBAR_CURSOR] = hem_nk(HEM_COL_SCROLL, 255);
    t[NK_COLOR_SCROLLBAR_CURSOR_HOVER] = hem_nk(HEM_COL_SCROLL_HOVER, 255);
    t[NK_COLOR_SCROLLBAR_CURSOR_ACTIVE] = hem_nk(HEM_COL_SCROLL_DRAG, 255);
    t[NK_COLOR_TAB_HEADER] = hem_nk(HEM_COL_PANEL, 255);
    t[NK_COLOR_KNOB] = hem_nk(HEM_COL_HEADER, 255);
    t[NK_COLOR_KNOB_CURSOR] = hem_nk(HEM_COL_TITLE, 255);
    t[NK_COLOR_KNOB_CURSOR_HOVER] = hem_nk(HEM_COL_WHITE, 255);
    t[NK_COLOR_KNOB_CURSOR_ACTIVE] = hem_nk(HEM_COL_PRIMARY, 255);
    nk_style_from_table(ctx, t);

    struct nk_style *s = &ctx->style;
    const float rs = hem_theme_radius(HEM_UI_R_SM) * scale;
    const float rm = hem_theme_radius(HEM_UI_R_MD) * scale;
    const struct nk_color none = hem_nk(HEM_COL_NONE, 0);

    s->window.rounding = rm;
    s->window.border = 0.0f;
    s->window.group_border = 0.0f;
    s->window.popup_border = 0.0f;
    s->window.combo_border = 0.0f;
    s->window.contextual_border = 0.0f;
    s->window.tooltip_border = 0.0f;
    s->window.padding = nk_vec2(HEM_UI_PAD_X * scale, HEM_UI_PAD_Y * scale);
    s->window.group_padding = nk_vec2(0, HEM_UI_GROUP_PAD_Y * scale);
    s->window.popup_padding = nk_vec2(HEM_UI_POPUP_PAD * scale, HEM_UI_POPUP_PAD * scale);
    s->window.combo_padding = nk_vec2(HEM_UI_POPUP_PAD * scale, HEM_UI_POPUP_PAD * scale);
    s->window.tooltip_padding = nk_vec2(HEM_UI_BUTTON_PAD_X * scale, HEM_UI_BUTTON_PAD_Y * scale);
    s->window.spacing = nk_vec2(HEM_UI_GAP * scale, HEM_UI_GAP * scale);
    s->window.scrollbar_size = nk_vec2(HEM_UI_SCROLLBAR_W * scale, HEM_UI_SCROLLBAR_W * scale);
    s->window.min_row_height_padding = HEM_UI_ROW_PAD * scale;
    s->window.border_color = none;
    s->window.fixed_background = nk_style_item_color(hem_nk(HEM_COL_PANEL, 255));
    s->window.background = hem_nk(HEM_COL_PANEL, 255);

    s->button.rounding = rs;
    s->button.border = 0.0f;
    s->button.border_color = none;
    s->button.text_normal = hem_nk(HEM_COL_TEXT, 255);
    s->button.text_hover = hem_nk(HEM_COL_TITLE, 255);
    s->button.text_active = hem_nk(HEM_COL_TITLE, 255);
    s->button.padding = nk_vec2(HEM_UI_BUTTON_PAD_X * scale, HEM_UI_BUTTON_PAD_Y * scale);
    s->contextual_button.rounding = rs;
    s->menu_button.rounding = rs;

    s->checkbox.border = 0.0f;
    s->option.border = 0.0f;

    s->selectable.rounding = rs;
    s->selectable.padding = nk_vec2(HEM_UI_BUTTON_PAD_X * scale, HEM_UI_SELECT_PAD_Y * scale);
    s->selectable.normal = nk_style_item_color(none);
    s->selectable.hover = nk_style_item_color(hem_nk(HEM_COL_HOVER, 255));
    s->selectable.pressed = nk_style_item_color(hem_nk(HEM_COL_PRESSED, 255));
    /* selected: white with black text, so selection is a fill change, not a colour alone */
    s->selectable.normal_active = nk_style_item_color(hem_nk(HEM_COL_PRIMARY, 255));
    s->selectable.hover_active = nk_style_item_color(hem_nk(HEM_COL_PRIMARY_HOVER, 255));
    s->selectable.pressed_active = nk_style_item_color(hem_nk(HEM_COL_PRIMARY_PRESS, 255));
    s->selectable.text_normal = hem_nk(HEM_COL_TEXT, 255);
    s->selectable.text_hover = hem_nk(HEM_COL_TITLE, 255);
    s->selectable.text_pressed = hem_nk(HEM_COL_TITLE, 255);
    s->selectable.text_normal_active = hem_nk(HEM_COL_ON_PRIMARY, 255);
    s->selectable.text_hover_active = hem_nk(HEM_COL_ON_PRIMARY, 255);
    s->selectable.text_pressed_active = hem_nk(HEM_COL_ON_PRIMARY, 255);

    s->slider.rounding = HEM_UI_R_TRACK * scale;
    s->slider.bar_height = HEM_UI_SLIDER_TRACK_H * scale;
    s->slider.cursor_size = nk_vec2(HEM_UI_SLIDER_KNOB * scale, HEM_UI_SLIDER_KNOB * scale);
    s->slider.normal = nk_style_item_color(none);
    s->slider.hover = nk_style_item_color(none);
    s->slider.active = nk_style_item_color(none);
    s->slider.bar_normal = hem_nk(HEM_COL_TOGGLE_OFF, 255);
    s->slider.bar_hover = hem_nk(HEM_COL_TOGGLE_OFF_H, 255);
    s->slider.bar_active = hem_nk(HEM_COL_TOGGLE_OFF_H, 255);
    s->slider.bar_filled = hem_nk(HEM_COL_PRIMARY, 255);
    s->slider.cursor_normal = nk_style_item_color(hem_nk(HEM_COL_TITLE, 255));
    s->slider.cursor_hover = nk_style_item_color(hem_nk(HEM_COL_WHITE, 255));
    s->slider.cursor_active = nk_style_item_color(hem_nk(HEM_COL_PRIMARY, 255));

    s->progress.rounding = hem_theme_radius(HEM_UI_R_XS) * scale;
    s->progress.cursor_rounding = hem_theme_radius(HEM_UI_R_XS) * scale;
    s->progress.border = 0.0f;
    s->progress.padding = nk_vec2(0, 0);
    s->progress.normal = nk_style_item_color(hem_nk(HEM_COL_TOGGLE_OFF, 255));
    s->progress.hover = nk_style_item_color(hem_nk(HEM_COL_TOGGLE_OFF, 255));
    s->progress.active = nk_style_item_color(hem_nk(HEM_COL_TOGGLE_OFF, 255));
    s->progress.cursor_normal = nk_style_item_color(hem_nk(HEM_COL_PRIMARY, 255));
    s->progress.cursor_hover = nk_style_item_color(hem_nk(HEM_COL_PRIMARY, 255));
    s->progress.cursor_active = nk_style_item_color(hem_nk(HEM_COL_PRIMARY, 255));

    s->property.rounding = rs;
    s->property.border = 0.0f;
    /* on the field fill only label text reaches 4.5:1 */
    s->property.normal = nk_style_item_color(hem_nk(HEM_COL_FIELD, 255));
    s->property.hover = nk_style_item_color(hem_nk(HEM_COL_FIELD, 255));
    s->property.active = nk_style_item_color(hem_nk(HEM_COL_FIELD, 255));
    s->property.label_normal = hem_nk(HEM_COL_TITLE, 255);
    s->property.label_hover = hem_nk(HEM_COL_TITLE, 255);
    s->property.label_active = hem_nk(HEM_COL_TITLE, 255);
    s->property.edit.rounding = 0.0f;
    s->property.edit.border = 0.0f;
    s->property.dec_button.rounding = rs;
    s->property.inc_button.rounding = rs;
    s->property.dec_button.border = 0.0f;
    s->property.inc_button.border = 0.0f;
    s->property.dec_button.text_normal = hem_nk(HEM_COL_TITLE, 255);
    s->property.inc_button.text_normal = hem_nk(HEM_COL_TITLE, 255);
    s->property.edit.text_normal = hem_nk(HEM_COL_TITLE, 255);
    s->property.edit.text_hover = hem_nk(HEM_COL_TITLE, 255);
    s->property.edit.text_active = hem_nk(HEM_COL_TITLE, 255);
    s->property.sym_left = NK_SYMBOL_MINUS;
    s->property.sym_right = NK_SYMBOL_PLUS;

    s->edit.rounding = rs;
    s->edit.border = 0.0f;
    s->edit.padding = nk_vec2(HEM_UI_BUTTON_PAD_X * scale, HEM_UI_BUTTON_PAD_Y * scale);
    s->edit.text_normal = hem_nk(HEM_COL_TITLE, 255);
    s->edit.text_hover = hem_nk(HEM_COL_TITLE, 255);
    s->edit.text_active = hem_nk(HEM_COL_TITLE, 255);
    s->edit.selected_normal = hem_nk(HEM_COL_PRIMARY, 255);
    s->edit.selected_hover = hem_nk(HEM_COL_PRIMARY, 255);
    s->edit.selected_text_normal = hem_nk(HEM_COL_ON_PRIMARY, 255);
    s->edit.selected_text_hover = hem_nk(HEM_COL_ON_PRIMARY, 255);
    s->edit.normal = nk_style_item_color(hem_nk(HEM_COL_FIELD, 255));
    s->edit.hover = nk_style_item_color(hem_nk(HEM_COL_FIELD, 255));
    s->edit.active = nk_style_item_color(hem_nk(HEM_COL_FIELD, 255));

    s->chart.rounding = rs;
    s->chart.border = 0.0f;

    s->scrollh.rounding = HEM_UI_R_TRACK * scale;
    s->scrollh.rounding_cursor = HEM_UI_R_TRACK * scale;
    s->scrollv.rounding = HEM_UI_R_TRACK * scale;
    s->scrollv.rounding_cursor = HEM_UI_R_TRACK * scale;
    s->scrollh.border = 0.0f;
    s->scrollv.border = 0.0f;
    s->scrollh.show_buttons = 0;
    s->scrollv.show_buttons = 0;

    s->tab.rounding = rs;
    s->tab.border = 0.0f;
    s->tab.background = nk_style_item_color(none);
    s->tab.text = hem_nk(HEM_COL_TEXT_DIM, 255);
    s->tab.indent = HEM_UI_TREE_INDENT * scale;
    s->tab.node_minimize_button.normal = nk_style_item_color(none);
    s->tab.node_maximize_button.normal = nk_style_item_color(none);
    s->tab.node_minimize_button.hover = nk_style_item_color(none);
    s->tab.node_maximize_button.hover = nk_style_item_color(none);
    s->tab.node_minimize_button.text_normal = hem_nk(HEM_COL_TEXT_DIM, 255);
    s->tab.node_maximize_button.text_normal = hem_nk(HEM_COL_TEXT_DIM, 255);
    s->tab.node_minimize_button.border = 0.0f;
    s->tab.node_maximize_button.border = 0.0f;
    s->tab.sym_minimize = NK_SYMBOL_TRIANGLE_RIGHT;
    s->tab.sym_maximize = NK_SYMBOL_TRIANGLE_DOWN;

    s->combo.rounding = rs;
    s->combo.border = 0.0f;
    s->combo.label_normal = hem_nk(HEM_COL_TEXT, 255);
    s->combo.label_hover = hem_nk(HEM_COL_TITLE, 255);
    s->combo.label_active = hem_nk(HEM_COL_TITLE, 255);
    /* no triangle: hem_ui_combo_chevron() draws a small chevron (Nuklear's own chevron
     * symbol strokes at the border width, which is 0 here) */
    s->combo.sym_normal = NK_SYMBOL_NONE;
    s->combo.sym_hover = NK_SYMBOL_NONE;
    s->combo.sym_active = NK_SYMBOL_NONE;
    s->combo.symbol_normal = hem_nk(HEM_COL_TEXT, 255); /* label-3 is below 4.5:1 on a fill */
    s->combo.symbol_hover = hem_nk(HEM_COL_TITLE, 255);
    s->combo.button.normal = nk_style_item_color(none);
    s->combo.button.hover = nk_style_item_color(none);
    s->combo.button.active = nk_style_item_color(none);
    s->combo.button.border = 0.0f;
    s->combo.content_padding = nk_vec2(HEM_UI_BUTTON_PAD_X * scale, HEM_UI_BUTTON_PAD_Y * scale);
}

void hem_ui_section(struct nk_context *ctx, const char *title, float scale) {
    nk_layout_row_dynamic(ctx, HEM_UI_ROW_TITLE * scale, 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, title, b);
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = g_font_title ? g_font_title : ctx->style.font;
    const int n = (int)strlen(title);
    const float tw = f->width(f->userdata, f->height, title, n);
    nk_draw_text(
        cv, nk_rect(b.x, b.y + b.h - f->height - HEM_UI_TITLE_BASELINE * scale, tw + 2, f->height),
        title, n, f, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
}

/* Rule (a): a status colour on glass sits on a solid patch. The patch holds the whole text
 * (a value with its unit) with equal padding, on the side the text is aligned to: the text is
 * drawn inset by the padding, so the patch's outer edge is the widget's (the chart's edge in
 * the Probes panel), at every interface size. 1 when it drew the label. */
static int patched_label(struct nk_context *ctx, struct nk_rect b, const char *text, unsigned hex,
                         nk_flags align) {
    if (!hem_ui_on_glass() || !hem_ui_text_patch_needed(hex)) {
        return 0;
    }
    struct nk_rect w;
    if (nk_widget(&w, ctx) == NK_WIDGET_INVALID) {
        return 1;
    }
    (void)b;
    const struct nk_user_font *f = ctx->style.font;
    const int n = (int)strlen(text);
    const float m = 0.15f * f->height, pad = 2.0f * m;
    float tw = f->width(f->userdata, f->height, text, n);
    tw = tw < w.w - 2.0f * pad ? tw : w.w - 2.0f * pad;
    float x = w.x + pad;
    if (align & NK_TEXT_ALIGN_RIGHT) {
        x = w.x + w.w - pad - tw;
    } else if (align & NK_TEXT_ALIGN_CENTERED) {
        x = w.x + 0.5f * (w.w - tw);
    }
    const struct nk_rect t = nk_rect(x, w.y + 0.5f * (w.h - f->height), tw, f->height);
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    hem_ui_text_patch(cv, t, hex);
    nk_draw_text(cv, nk_rect(t.x, t.y, t.w + 1.0f, t.h), text, n, f, hem_nk(HEM_COL_NONE, 0),
                 hem_nk(hem_ui_text_color(hex), 255));
    hem_ui_audit_patch(t, hex);
    return 1;
}

void hem_ui_label(struct nk_context *ctx, const char *text, unsigned hex, nk_flags align) {
    /* a label names the control drawn next to it for screen readers too */
    const struct nk_rect b = nk_widget_bounds(ctx);
    hem_a11y_ui_label(ctx, text, b);
    if (patched_label(ctx, b, text, hex, align)) {
        return;
    }
    nk_label_colored(ctx, text, align, hem_nk(hem_ui_text_color(hex), 255));
}

void hem_ui_mono(struct nk_context *ctx, const char *text, unsigned hex, nk_flags align) {
    const struct nk_rect b = nk_widget_bounds(ctx);
    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, text, b); /* a value read out */
    if (g_font_mono) {
        nk_style_push_font(ctx, g_font_mono);
    }
    if (!patched_label(ctx, b, text, hex, align)) {
        nk_label_colored(ctx, text, align, hem_nk(hem_ui_text_color(hex), 255));
    }
    if (g_font_mono) {
        nk_style_pop_font(ctx);
    }
}
