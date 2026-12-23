/*
 * Panels: status HUD, scene browser, simulation control, slice settings,
 * probe oscilloscope, log and the viewport overlay.
 */
#include "app/a11y_ui.h"
#include "app/agent.h"
#include "app/app.h"
#include "app/couplings_ui.h"
#include "app/sketch_view.h"
#include "project/recorder.h"
#include "app/inspect.h"
#include "app/plot_cols.h"
#include "app/ui_drawdata.h"
#include "doc/doc.h"
#include "doc/feature.h"
#include "doc/tools.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "io/si_units.h"
#include "io/slice_image.h"
#include "schema/options.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define S(x) ((x) * app->w->scale)

#ifdef __APPLE__
#define MOD "Cmd+"
#else
#define MOD "Ctrl+"
#endif

static const char *const k_comp_items[8] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz", "|E|", "|H|"};
static const char *const k_cmap_items[HEM_CMAP_COUNT] = {"Auto", "Night vision", "Diverging",
                                                         "Viridis", "Cividis"};
static const unsigned k_trace_colors[HEM_TRACE_COUNT] = HEM_TRACE_COLORS;

static struct nk_rect nkr(HemRect r) {
    return nk_rect(r.x, r.y, r.w, r.h);
}

static const char *unit_for(int comp) {
    return (comp >= 3 && comp != HEM_SLICE_ABS_E) ? "A/m" : "V/m";
}

static unsigned state_color(HemSimState s) {
    switch (s) {
    case HEM_SIM_RUNNING:
        return HEM_COL_WARN;
    case HEM_SIM_UNSTABLE:
    case HEM_SIM_ERROR:
        return HEM_COL_ALERT;
    case HEM_SIM_EMPTY:
        return HEM_COL_TEXT_DIM;
    default:
        return HEM_COL_ACCENT;
    }
}

/* A slider's node for screen readers: its number and range, which they step or set (the
 * keyboard has [ ] and Left / Right for the same). Call just before nk_slider_int. */
static void slider_node(struct nk_context *ctx, const char *name, int *v, int lo, int hi,
                        const char *text) {
    HemA11yNode *ak = hem_a11y_ui_add(ctx, HEM_A11Y_SLIDER, name, nk_widget_bounds(ctx));
    if (!ak) {
        return;
    }
    ak->has_num = 1;
    ak->num = *v;
    ak->num_min = lo;
    ak->num_max = hi;
    ak->num_step = 1.0;
    snprintf(ak->value, sizeof ak->value, "%s", text ? text : "");
    ak->actions |= HEM_A11Y_ACT_INCREMENT | HEM_A11Y_ACT_DECREMENT | HEM_A11Y_ACT_SET_VALUE;
    HemA11yAction a;
    int nv = *v;
    if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_INCREMENT, NULL)) {
        nv = *v + 1;
    } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_DECREMENT, NULL)) {
        nv = *v - 1;
    } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_SET_VALUE, &a) && a.has_num) {
        nv = (int)(a.num + 0.5);
    }
    *v = nv < lo ? lo : (nv > hi ? hi : nv);
}

/* -------------------------------------------------------------- status bar */

/* Label (secondary colour) followed by a value in the monospace font, in one cell, on one
 * baseline. */
static void stat_pair(struct nk_context *ctx, const char *label, const char *value, float scale) {
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    /* a read-out: its value changes on its own (the time while running), so it is a label a
     * screen reader reads on demand, not one that interrupts at every step */
    HemA11yNode *ak = hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, label, b);
    if (ak) {
        snprintf(ak->value, sizeof ak->value, "%s", value);
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *m = hem_theme_font_mono() ? hem_theme_font_mono() : f;
    const float bottom = b.y + (b.h + f->height) * 0.5f;
    const float lw = hem_ui_text_bottom(cv, f, b.x, bottom, label, HEM_COL_TEXT_DIM);
    hem_ui_text_bottom(cv, m, b.x + lw + HEM_UI_S2 * scale, bottom, value, HEM_COL_TITLE);
}

/* Width a stat pair needs (label, gap, value) in logical px. */
static float stat_width(struct nk_context *ctx, const char *label, const char *value, float scale) {
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *m = hem_theme_font_mono() ? hem_theme_font_mono() : f;
    return (f->width(f->userdata, f->height, label, (int)strlen(label)) + HEM_UI_S2 * scale +
            m->width(m->userdata, m->height, value, (int)strlen(value))) /
           scale;
}

static const char *state_title(HemSimState st) {
    switch (st) {
    case HEM_SIM_EMPTY:
        return "No scene";
    case HEM_SIM_READY:
        return "Ready";
    case HEM_SIM_RUNNING:
        return "Running";
    case HEM_SIM_PAUSED:
        return "Paused";
    case HEM_SIM_DONE:
        return "Complete";
    case HEM_SIM_UNSTABLE:
        return "Unstable";
    case HEM_SIM_ERROR:
        return "Error";
    }
    return "";
}

static int panel_begin(App *app, const char *name, struct nk_rect r, nk_flags flags);
static void panel_end(App *app);

/* The header floats over the view as glass, like the side panels (DESIGN.md, "Glass"). */
static void status_end(App *app, int plain) {
    if (plain) {
        nk_end(app->w->nk);
        nk_style_pop_style_item(app->w->nk);
    } else {
        panel_end(app);
    }
}

static void status_bar(App *app) {
    struct nk_context *ctx = app->w->nk;
    HemSim *sim = &app->sim;
    /* 8 px top and bottom: the 28 px menu titles fill the bar's height */
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(S(HEM_UI_PAD_X), S(HEM_UI_S2)));
    /* on the welcome page the menus are plain controls on the page: no bar, glass or solid */
    const int plain = app->start_open;
    if (plain) {
        nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    }
    if (!(plain ? nk_begin(ctx, "status", nkr(app->w->r_status), NK_WINDOW_NO_SCROLLBAR)
                : panel_begin(app, "status", nkr(app->w->r_status), NK_WINDOW_NO_SCROLLBAR))) {
        status_end(app, plain);
        nk_style_pop_vec2(ctx);
        return;
    }
    char buf[160], val[96];
    const float s = app->w->scale;
    const float h = app->w->r_status.h - S(HEM_UI_S4);
    /* Columns (logical px), each followed by the same 24 px gap: the mark and the menus, the
     * state, the step, then time, speed and memory while they fit (memory goes first), the
     * agent tag while the link runs, the GPU name in what is left (or nothing when under
     * 80 px), and the clock on the right. Widths come from the widest value each can show,
     * so nothing moves while the numbers change. */
    const float gap = 24.0f;
    const struct nk_user_font *tf =
        hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
    const float brand_w = (20 + 8) + tf->width(tf->userdata, tf->height, "HEM", 3) / s + 16;
    const float menus_w = hem_menu_bar_width(app) / s;
    const float state_w = 88.0f;
    /* unsaved changes show next to the run state ("Edited"); the column is always kept so
     * nothing moves when it appears */
    const float edit_w = 64.0f;
    const int edited = sim->has_scene && (app->scene_dirty || hem_history_unsaved(&app->hist));
    char step_max[64];
    snprintf(step_max, sizeof step_max, "%u / %u", sim->has_setup ? sim->setup.steps : 0u,
             sim->has_setup ? sim->setup.steps : 0u);
    const float step_w = stat_width(ctx, "Step", step_max, s);
    const float time_w = stat_width(ctx, "Time", "000.000 ps", s);
    const float speed_w = stat_width(ctx, "Speed", "0000.0 Mcell/s", s);
    const float mem_w = stat_width(ctx, "Memory", "00000.0 MiB", s);
    const int agent_on = hem_agent_running(app);
    const float agent_w = agent_on ? 80.0f : 0.0f;
    const float clock_w = 84.0f;
    const float avail = app->w->r_status.w / s - 2 * HEM_UI_PAD_X;
    float used = brand_w + menus_w + gap + state_w + edit_w + gap + step_w + gap + clock_w +
                 (agent_on ? agent_w + gap : 0.0f);
    const int show_time = used + time_w + gap <= avail;
    used += show_time ? time_w + gap : 0;
    const int show_speed = used + speed_w + gap <= avail;
    used += show_speed ? speed_w + gap : 0;
    const int show_mem = used + mem_w + gap <= avail;
    used += show_mem ? mem_w + gap : 0;
    const float gpu_w = avail - used - gap;
    nk_style_push_vec2(ctx, &ctx->style.window.spacing, nk_vec2(0, ctx->style.window.spacing.y));
    nk_layout_row_begin(ctx, NK_STATIC, h, 13);

    /* the mark and the name, then the menu titles */
    nk_layout_row_push(ctx, S(brand_w + menus_w));
    {
        struct nk_rect b;
        if (nk_widget(&b, ctx) != NK_WIDGET_INVALID) {
            struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
            const float mark = S(HEM_UI_S5);
            hem_ui_draw_mark(cv, b.x, b.y + (b.h - mark) * 0.5f, mark, s);
            const float bottom = b.y + (b.h + tf->height) * 0.5f;
            hem_ui_text_bottom(cv, tf, b.x + mark + S(HEM_UI_S2), bottom, "HEM", HEM_COL_TITLE);
            hem_menu_bar_draw(app, nk_rect(b.x + S(brand_w), b.y, S(menus_w), b.h));
        }
    }
    nk_layout_row_push(ctx, S(gap));
    nk_spacing(ctx, 1);
    nk_layout_row_push(ctx, S(state_w + gap));
    hem_ui_tag(ctx, state_title(sim->state), state_color(sim->state), sim->state == HEM_SIM_RUNNING,
               s);
    nk_layout_row_push(ctx, S(edit_w));
    if (edited) {
        const struct nk_rect eb = nk_widget_bounds(ctx);
        hem_ui_tag(ctx, "Edited", HEM_COL_WARN, 0, s);
        if (!app->w->menu_open && nk_input_is_mouse_hovering_rect(&ctx->input, eb)) {
            nk_tooltip(ctx, app->scene_dirty ? "Edits not applied yet (" MOD "Enter applies them)"
                                             : "Unsaved changes (" MOD "S saves them)");
        }
    } else {
        nk_spacing(ctx, 1);
    }

    nk_layout_row_push(ctx, S(step_w + gap));
    if (sim->has_setup) {
        snprintf(val, sizeof val, "%u / %u", hem_sim_step_index(sim), sim->setup.steps);
    } else {
        snprintf(val, sizeof val, "-");
    }
    stat_pair(ctx, "Step", val, s);

    if (show_time) {
        nk_layout_row_push(ctx, S(time_w + gap));
        hem_format_time(hem_sim_time(sim), val, sizeof val);
        stat_pair(ctx, "Time", val, s);
    }
    if (show_speed) {
        nk_layout_row_push(ctx, S(speed_w + gap));
        snprintf(val, sizeof val, "%.1f Mcell/s", sim->rate_mcells);
        stat_pair(ctx, "Speed", val, s);
    }
    if (show_mem) {
        nk_layout_row_push(ctx, S(mem_w + gap));
        snprintf(val, sizeof val, "%.1f MiB",
                 sim->has_setup ? (double)hem_fdtd_setup_gpu_bytes(&sim->setup) / 1048576.0 : 0.0);
        stat_pair(ctx, "Memory", val, s);
    }
    if (agent_on) {
        /* the link runs: a tag that opens its details (Agent menu has the rest) */
        nk_layout_row_push(ctx, S(agent_w + gap));
        struct nk_rect ab = nk_widget_bounds(ctx);
        hem_ui_tag(ctx, "Agent on", HEM_COL_ACCENT, hem_agent_idle(app) < 2.0, s);
        ab.w = S(agent_w);
        if (!app->w->menu_open && hem_ui_clicked(ctx, ab)) {
            app->agent_card = !app->agent_card;
        }
    }

    if (gpu_w >= 80) {
        nk_layout_row_push(ctx, S(gpu_w + gap));
        snprintf(buf, sizeof buf, "%.96s \xc2\xb7 %s", app->gpu.adapter_name,
                 hem_gpu_backend_name(app->gpu.backend_type));
        hem_ui_fit_text(ctx->style.font, buf, sizeof buf, S(gpu_w));
        struct nk_rect gb;
        if (nk_widget(&gb, ctx) != NK_WIDGET_INVALID) {
            const struct nk_user_font *f = ctx->style.font;
            const float bw = f->width(f->userdata, f->height, buf, (int)strlen(buf));
            hem_ui_text_bottom(nk_window_get_canvas(ctx), f, gb.x + S(gpu_w) - bw,
                               gb.y + (gb.h + f->height) * 0.5f, buf, HEM_COL_TEXT_DIM);
        }
    } else if (gpu_w > 0) {
        nk_layout_row_push(ctx, S(gpu_w + gap));
        nk_spacing(ctx, 1);
    }

    nk_layout_row_push(ctx, S(clock_w));
    time_t now = time(NULL);
    struct tm *utc = gmtime(&now);
    if (utc) {
        snprintf(buf, sizeof buf, "%02d:%02d:%02d UTC", utc->tm_hour, utc->tm_min, utc->tm_sec);
    } else {
        snprintf(buf, sizeof buf, "--:--:-- UTC");
    }
    {
        struct nk_rect cb;
        if (nk_widget(&cb, ctx) != NK_WIDGET_INVALID) {
            const struct nk_user_font *f = ctx->style.font;
            const struct nk_user_font *m = hem_theme_font_mono() ? hem_theme_font_mono() : f;
            const float cw = m->width(m->userdata, m->height, buf, (int)strlen(buf));
            hem_ui_text_bottom(nk_window_get_canvas(ctx), m, cb.x + cb.w - cw,
                               cb.y + (cb.h + f->height) * 0.5f, buf, HEM_COL_TEXT);
        }
    }
    nk_layout_row_end(ctx);
    nk_style_pop_vec2(ctx); /* spacing */
    status_end(app, plain);
    nk_style_pop_vec2(ctx); /* padding */
}

/* -------------------------------------------------------------- scene panel */

static void kv(struct nk_context *ctx, const char *k, const char *v, float scale) {
    nk_layout_row_dynamic(ctx, HEM_UI_ROW_KV * scale, 1);
    hem_ui_kv(ctx, k, v, HEM_COL_TITLE);
}

static void kvf(struct nk_context *ctx, const char *k, float scale, const char *fmt, ...) {
    char v[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof v, fmt, ap);
    va_end(ap);
    kv(ctx, k, v, scale);
}

/* Section title with a quiet 24 px icon button at the right end of its row (collapse a
 * column or the log). Returns 1 when the button was clicked. */
static int section_button(App *app, const char *title, HemIcon icon, const char *tooltip) {
    struct nk_context *ctx = app->w->nk;
    if (app->win_index > 0) {
        /* in a view window the button puts the panel back in the main window */
        icon = HEM_ICON_RESTORE;
        tooltip = "Put back in the main window";
    }
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_TITLE), 1);
    struct nk_rect b;
    const float bs = S(HEM_UI_ROW);
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        /* scrolled out of view: the button keeps its place in the Tab order */
        hem_ui_focus_widget(ctx, nk_rect(b.x + b.w - bs, b.y + b.h - bs, bs, bs),
                            hem_theme_radius(HEM_UI_R_SM) * app->w->scale, app->w->scale);
        return 0;
    }
    const struct nk_user_font *f =
        hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
    hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, title, b);
    hem_ui_text_bottom(nk_window_get_canvas(ctx), f, b.x, b.y + b.h - S(HEM_UI_S1), title,
                       HEM_COL_TITLE);
    const int hit = hem_ui_icon_at(ctx, nk_rect(b.x + b.w - bs, b.y + b.h - bs, bs, bs), icon,
                                   tooltip, app->w->scale);
    if (hit && app->win_index > 0) {
        app->request_dock_current = 1; /* the loop closes this window, the panel comes back */
        return 0;
    }
    return hit;
}

/* Section title that folds its section: the title or the chevron at the right end toggles
 * it (kept in the prefs). Returns 1 while the section is open. */
static int fold_section(App *app, const char *title, HemFold which, const char *what) {
    struct nk_context *ctx = app->w->nk;
    const unsigned bit = 1u << (unsigned)which;
    const int open = !(app->prefs.folded & bit);
    char tip[96];
    snprintf(tip, sizeof tip, "%s %s", open ? "Hide" : "Show", what);
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_TITLE), 1);
    struct nk_rect b;
    const float bs = S(HEM_UI_ROW);
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        /* scrolled out of view: the chevron keeps its place in the Tab order */
        hem_ui_focus_widget(ctx, nk_rect(b.x + b.w - bs, b.y + b.h - bs, bs, bs),
                            hem_theme_radius(HEM_UI_R_SM) * app->w->scale, app->w->scale);
        return open;
    }
    const struct nk_user_font *f =
        hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
    hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, title, b);
    hem_ui_text_bottom(nk_window_get_canvas(ctx), f, b.x, b.y + b.h - S(HEM_UI_S1), title,
                       HEM_COL_TITLE);
    const struct nk_rect icon = nk_rect(b.x + b.w - bs, b.y + b.h - bs, bs, bs);
    int toggle = hem_ui_icon_at(ctx, icon, open ? HEM_ICON_CHEVRON_UP : HEM_ICON_CHEVRON_DOWN, tip,
                                app->w->scale);
    if (!toggle && hem_ui_clicked(ctx, nk_rect(b.x, b.y, b.w - bs, b.h))) {
        toggle = 1; /* the title folds it too */
    }
    if (toggle) {
        app->prefs.folded ^= bit;
        hem_prefs_save(&app->prefs);
    }
    return !(app->prefs.folded & bit);
}

/* ------------------------------------------------------------ scene tree */

/* Rows of the scene tree share one text column: group headers draw their chevron in the
 * first 16 px and every label, header or row, starts 16 px in. */

/* Group header: chevron, dim label and count. Returns 1 while the group is open. */
static int tree_group(App *app, int bit, const char *label, int count) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
    struct nk_rect b;
    const int open = !(app->tree_closed & (1u << bit));
    const float ring_r = hem_theme_radius(HEM_UI_R_SM) * app->w->scale;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        /* scrolled out of view: it keeps its place in the Tab order, and screen readers and
         * agents still find it (marked off screen) and can open or fold it, as tree rows */
        int toggle = hem_ui_focus_widget(ctx, b, ring_r, app->w->scale);
        char name[96];
        snprintf(name, sizeof name, "%s  %d", label, count);
        HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_TREE_ITEM, name, b);
        if (ak) {
            ak->expanded = (signed char)open;
            ak->actions |=
                HEM_A11Y_ACT_CLICK | (open ? HEM_A11Y_ACT_COLLAPSE : HEM_A11Y_ACT_EXPAND);
            toggle |= hem_a11y_ui_take(
                ak, HEM_A11Y_ACT_CLICK | HEM_A11Y_ACT_EXPAND | HEM_A11Y_ACT_COLLAPSE, NULL);
        }
        if (toggle) {
            app->tree_closed ^= 1u << bit;
        }
        return open;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const int hover = nk_input_is_mouse_hovering_rect(&ctx->input, b);
    const struct nk_color c = hem_nk(hover ? HEM_COL_TEXT : HEM_COL_TEXT_DIM, 255);
    const float cx = b.x + S(HEM_UI_TREE_CHEVRON_X), cy = b.y + b.h * 0.5f, t = S(HEM_UI_S1);
    if (open) {
        nk_fill_triangle(cv, cx - t, cy - t * 0.6f, cx + t, cy - t * 0.6f, cx, cy + t * 0.8f, c);
    } else {
        nk_fill_triangle(cv, cx - t * 0.6f, cy - t, cx + t * 0.8f, cy, cx - t * 0.6f, cy + t, c);
    }
    char buf[96];
    snprintf(buf, sizeof buf, "%s  %d", label, count);
    hem_ui_text_bottom(cv, f, b.x + S(HEM_UI_TREE_TEXT_X), b.y + (b.h + f->height) * 0.5f, buf,
                       hover ? HEM_COL_TEXT : HEM_COL_TEXT_DIM);
    /* the keyboard opens and closes the group too (Tab, then Space or Enter) */
    int toggle = hem_ui_clicked(ctx, b) || hem_ui_focus_widget(ctx, b, ring_r, app->w->scale);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_TREE_ITEM, buf, b);
    if (ak) {
        ak->expanded = (signed char)open;
        ak->actions |= HEM_A11Y_ACT_CLICK | (open ? HEM_A11Y_ACT_COLLAPSE : HEM_A11Y_ACT_EXPAND);
        toggle |= hem_a11y_ui_take(
            ak, HEM_A11Y_ACT_CLICK | HEM_A11Y_ACT_EXPAND | HEM_A11Y_ACT_COLLAPSE, NULL);
    }
    if (toggle) {
        app->tree_closed ^= 1u << bit;
    }
    return open;
}

/* Selectable tree row (kind > 0), or a plain coloured row (kind 0). Long text is cut with
 * an ellipsis and shown whole in a tooltip. 1 when the pointer chose it this frame, 2 the
 * keyboard or a screen reader, else 0. */
static int tree_row(App *app, int kind, int index, const char *text, unsigned color) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        if (kind <= 0) {
            return 0;
        }
        /* scrolled out of view: it keeps its place in the Tab order, and screen readers and
         * agents still find it (marked off screen) and can choose it, as in Properties' lists */
        int keyed = hem_ui_focus_widget(ctx, b, hem_theme_radius(HEM_UI_R_SM) * app->w->scale,
                                        app->w->scale);
        const int sel = app->sel_kind == kind && app->sel_index == index;
        HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_TREE_ITEM, text, b);
        if (ak) {
            ak->selected = (unsigned char)sel;
            ak->actions |= HEM_A11Y_ACT_CLICK;
            keyed |= hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
        }
        if (keyed) {
            app->sel_kind = kind;
            app->sel_index = index;
            return 2;
        }
        return 0;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const int sel = kind > 0 && app->sel_kind == kind && app->sel_index == index;
    const int hover = kind > 0 && nk_input_is_mouse_hovering_rect(&ctx->input, b);
    /* the selected row is white with black text: a fill 18:1 against the panel, so the
     * selection is not shown by a colour alone (WCAG 2.2 1.4.1, 1.4.11) */
    if (sel || hover) {
        nk_fill_rect(cv, b, hem_theme_radius(HEM_UI_R_SM) * app->w->scale,
                     hem_nk(sel ? HEM_COL_PRIMARY : HEM_COL_HOVER, 255));
    }
    char buf[256];
    snprintf(buf, sizeof buf, "%s", text);
    const float room = b.w - S(HEM_UI_TREE_TEXT_X) - S(HEM_UI_S2);
    const int cut = hem_ui_fit_text(f, buf, sizeof buf, room);
    hem_ui_text_bottom(cv, f, b.x + S(HEM_UI_TREE_TEXT_X), b.y + (b.h + f->height) * 0.5f, buf,
                       kind == 0 ? color
                       : sel     ? HEM_COL_ON_PRIMARY
                       : hover   ? HEM_COL_TITLE
                                 : HEM_COL_TEXT);
    if (cut && nk_input_is_mouse_hovering_rect(&ctx->input, b)) {
        nk_tooltip(ctx, text);
    }
    int keyed =
        kind > 0 &&
        hem_ui_focus_widget(ctx, b, hem_theme_radius(HEM_UI_R_SM) * app->w->scale, app->w->scale);
    HemA11yNode *ak = kind > 0 ? hem_a11y_ui_control(ctx, HEM_A11Y_TREE_ITEM, text, b)
                               : hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, text, b);
    if (ak && kind > 0) {
        ak->selected = (unsigned char)sel;
        ak->actions |= HEM_A11Y_ACT_CLICK;
        keyed |= hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL); /* selects, like the keys */
    }
    int chosen = 0;
    if (kind > 0 && (hem_ui_clicked(ctx, b) || keyed)) {
        app->sel_kind = sel && !keyed ? 0 : kind; /* the keys select; a click on it again clears */
        app->sel_index = index;
        chosen = keyed ? 2 : 1;
    }
    const struct nk_mouse_button *rb = &ctx->input.mouse.buttons[NK_BUTTON_RIGHT];
    if (kind > 0 && rb->clicked && !rb->down && nk_input_is_mouse_hovering_rect(&ctx->input, b)) {
        app->sel_kind = kind; /* a right click selects the row, then its menu opens */
        app->sel_index = index;
        app->ctx_tree_hit = 1;
    }
    return chosen;
}

int hem_panels_tree_group(App *app, int bit, const char *label, int count) {
    return tree_group(app, bit, label, count);
}

int hem_panels_tree_row(App *app, int kind, int index, const char *text, unsigned color) {
    return tree_row(app, kind, index, text, color);
}

/* ------------------------------------------------------------ property editors */

/* Editors write straight into the in-memory scene and mark it dirty; "Apply" rebuilds the
 * grid. Values are kept in SI and shown with SI prefixes; typed values may carry units. */

/* Label column of the property rows: 40 % of the panel's content width. */
static float edit_label_w(App *app) {
    return nk_window_get_content_region(app->w->nk).w * 0.40f;
}

/* Help line of the option being drawn (edit_options): the label shows it as a tooltip. */
static const char *g_help;

/* An editor's label, with the option's help as its tooltip. */
static void label_cell(App *app, const char *k, int fit) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_rect b = nk_widget_bounds(ctx);
    if (fit) {
        hem_ui_label_fit(ctx, k, HEM_COL_TEXT_DIM, app->w->scale);
    } else {
        hem_ui_label(ctx, k, HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    }
    if (g_help && g_help[0] && !app->w->menu_open &&
        nk_input_is_mouse_hovering_rect(&ctx->input, b)) {
        nk_tooltip(ctx, g_help);
    }
}

/* A number with − / + steppers, its field keyed by `id` (fields with the same label stay
 * apart): `unit` "m", "s", "Hz" or "" for plain numbers. */
static void edit_num_id(App *app, const char *k, const char *id, double *v, const char *unit,
                        double lo, double hi) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_static(ctx, edit_label_w(app) - S(HEM_UI_GAP));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_static(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_end(ctx);
    label_cell(app, k, 1);
    if (hem_ui_quantity(ctx, id, v, unit, lo, hi)) {
        app->scene_dirty = 1;
    }
    char tip[128];
    snprintf(tip, sizeof tip, "Smaller %s", k);
    if (hem_ui_icon_button(ctx, HEM_ICON_MINUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT, tip,
                           app->w->scale)) {
        hem_ui_quantity_step(v, -1, lo, hi);
        app->scene_dirty = 1;
    }
    snprintf(tip, sizeof tip, "Larger %s", k);
    if (hem_ui_icon_button(ctx, HEM_ICON_PLUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT, tip,
                           app->w->scale)) {
        hem_ui_quantity_step(v, 1, lo, hi);
        app->scene_dirty = 1;
    }
}

static void edit_num(App *app, const char *k, double *v, const char *unit, double lo, double hi) {
    edit_num_id(app, k, k, v, unit, lo, hi);
}

/* Three fields under a caption (positions, sizes), keyed by `id`: typed values may carry
 * units. */
static void edit_vec3_id(App *app, const char *k, const char *id_base, double v[3],
                         const char *unit, double lo, double hi) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
    label_cell(app, k, 0);
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 3);
    static const char axes[3] = {'x', 'y', 'z'};
    for (int i = 0; i < 3; ++i) {
        char id[300];
        snprintf(id, sizeof id, "%s.%c", id_base, axes[i]);
        if (hem_ui_quantity(ctx, id, &v[i], unit, lo, hi)) {
            app->scene_dirty = 1;
        }
    }
}

static void edit_vec3(App *app, const char *k, double v[3], const char *unit, double lo,
                      double hi) {
    edit_vec3_id(app, k, k, v, unit, lo, hi);
}

static int edit_combo(App *app, const char *k, int value, const char **items, int count) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_static(ctx, edit_label_w(app) - S(HEM_UI_GAP));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    label_cell(app, k, 1);
    const float w = nk_widget_width(ctx);
    const int nv = hem_ui_combo(
        ctx, items, count, value, (int)S(HEM_UI_ROW),
        nk_vec2(w, S(HEM_UI_LIST_ROW) * (float)(count < 8 ? count : 8) + S(HEM_UI_S3)));
    if (nv != value) {
        app->scene_dirty = 1;
    }
    return nv;
}

/* lengths from a picometre to 10 km, frequencies from 1 Hz to 100 PHz, times to 1 ks */
#define LEN_MIN  1e-12
#define LEN_MAX  1e4
#define FREQ_MIN 1.0
#define FREQ_MAX 1e17

/* A text field for a name (or any short text). Names must not be empty: an emptied field
 * keeps the old name. */
static void edit_name(App *app, const char *k, char *name, int size) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_static(ctx, edit_label_w(app) - S(HEM_UI_GAP));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    label_cell(app, k, 1);
    char buf[128];
    snprintf(buf, sizeof buf, "%s", name);
    if (app->rename_focus && strcmp(k, "Name") == 0) { /* Edit > Rename, F2 */
        nk_edit_focus(ctx, 0);
        app->rename_focus = 0;
    }
    hem_ui_focus_edit(ctx);
    hem_ui_edit(ctx, NK_EDIT_FIELD, buf, size < (int)sizeof buf ? size : (int)sizeof buf, k, 1);
    if (buf[0] && strcmp(buf, name) != 0) {
        snprintf(name, (size_t)size, "%s", buf);
        app->scene_dirty = 1;
    }
}

/* A dim note across the panel (wraps). */
static void note(App *app, const char *text, unsigned color) {
    struct nk_context *ctx = app->w->nk;
    const float w = nk_window_get_content_region(ctx).w;
    nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, text, w, app->w->scale), 1);
    hem_ui_note(ctx, text, color, app->w->scale);
}

/* A caption over a group of editors inside Properties. */
static void subsection(App *app, const char *title) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_dynamic(ctx, S(HEM_UI_SUBSECTION_H), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) != NK_WIDGET_INVALID) {
        hem_ui_text_bottom(nk_window_get_canvas(ctx), ctx->style.font, b.x,
                           b.y + b.h - S(HEM_UI_S1), title, HEM_COL_TEXT);
    }
}

/* Editors for every option of an option set (src/schema/options.c) on `owner`: the same
 * description the MCP server gives agents, so people and agents edit the same things. */
static void edit_options(App *app, const HemOptionSet *set, void *owner) {
    struct nk_context *ctx = app->w->nk;
    if (!set || !owner) {
        return;
    }
    for (int i = 0; i < set->count; ++i) {
        const HemOption *o = &set->options[i];
        if (!hem_option_visible(o, owner)) {
            continue;
        }
        void *p = hem_option_ptr(o, owner);
        g_help = o->help;
        switch (o->type) {
        case HEM_OPT_NUMBER:
            edit_num(app, o->label, (double *)p, o->unit, o->min, o->max);
            break;
        case HEM_OPT_INTEGER: {
            int *v = (int *)p;
            double d = (double)*v;
            edit_num(app, o->label, &d, o->unit, o->min, o->max);
            *v = (int)lround(d);
            break;
        }
        case HEM_OPT_UINT: {
            unsigned *v = (unsigned *)p;
            double d = (double)*v;
            edit_num(app, o->label, &d, o->unit, o->min, o->max);
            *v = (unsigned)(d + 0.5);
            break;
        }
        case HEM_OPT_BOOL: {
            int *v = (int *)p;
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
            const struct nk_rect b = nk_widget_bounds(ctx);
            nk_bool on = *v != 0;
            if (hem_ui_toggle(ctx, o->label, &on, app->w->scale)) {
                *v = on ? 1 : 0;
                app->scene_dirty = 1;
            }
            if (o->help[0] && !app->w->menu_open &&
                nk_input_is_mouse_hovering_rect(&ctx->input, b)) {
                nk_tooltip(ctx, o->help);
            }
            break;
        }
        case HEM_OPT_ENUM: {
            const int cur = hem_option_enum_index(o, owner);
            const int nv = edit_combo(app, o->label, cur, (const char **)o->items, o->n_items);
            *(int *)p = o->values[nv >= 0 && nv < o->n_items ? nv : cur];
            break;
        }
        case HEM_OPT_VEC3:
            edit_vec3(app, o->label, (double *)p, o->unit, o->min, o->max);
            break;
        case HEM_OPT_STRING:
            edit_name(app, o->label, (char *)p, o->max_count);
            break;
        case HEM_OPT_FREQS: {
            int *n = (int *)((char *)owner + o->count_offset);
            double *f = (double *)p;
            double cnt = (double)(*n < 1 ? 1 : *n);
            edit_num(app, "Frequencies", &cnt, "", 1.0, (double)o->max_count);
            const int nn = (int)lround(cnt);
            for (int k = *n; k < nn; ++k) { /* new ones continue the last step */
                f[k] = k > 1 ? 2.0 * f[k - 1] - f[k - 2] : (k == 1 ? 1.5 * f[0] : f[0]);
            }
            *n = nn;
            for (int k = 0; k < nn; ++k) {
                char label[48];
                snprintf(label, sizeof label, nn == 1 ? "%s" : "%s %d", o->label, k + 1);
                edit_num(app, label, &f[k], o->unit, o->min, o->max);
            }
            break;
        }
        case HEM_OPT_RECT: {
            static const char *const parts[4] = {"First axis min", "First axis max",
                                                 "Second axis min", "Second axis max"};
            float *r = (float *)p;
            for (int k = 0; k < 4; ++k) {
                double d = (double)r[k];
                edit_num(app, parts[k], &d, o->unit, o->min, o->max);
                r[k] = (float)d;
            }
            break;
        }
        case HEM_OPT_OBJECT:
            subsection(app, o->label);
            edit_options(app, o->sub, p);
            break;
        default:
            break; /* JSON-only types: those sets are edited by edit_json_options */
        }
    }
    g_help = NULL;
}

/* ------------------------------------------------------------------ settings kept as JSON */

/* Apply one value (NULL: remove the key) through the document operators (app/inspect.c); a
 * refused edit leaves the scene as it was and says why under the editors. Takes `value`. */
static cJSON *g_tool_params;

static void json_commit(App *app, const char *path, cJSON *value) {
    char err[256] = "";
    if (g_tool_params && strncmp(path, "params/", 7) == 0) {
        /* a tool's settings: its parameters, not the scene (applied on OK) */
        if (value) {
            hem_doc_set(g_tool_params, path + 7, value, err, sizeof err);
        } else {
            hem_doc_unset(g_tool_params, path + 7, err, sizeof err);
        }
        cJSON_Delete(value);
        return;
    }
    if (hem_inspect_set(&app->sim.scene, path, value, err, sizeof err) == 0) {
        app->inspect_error[0] = 0;
        app->scene_dirty = 1;
        app->checks_frame = -1;
    } else {
        snprintf(app->inspect_error, sizeof app->inspect_error, "%s", err);
    }
    cJSON_Delete(value);
}

static int json_button(App *app, const char *label) {
    return hem_ui_button(app->w->nk, label, HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                         app->w->scale);
}

/* Units the SI field parses and prefixes ("km", "ms", "GHz"); others go in the label. */
static int si_unit(const char *u) {
    static const char *const ok[] = {"m", "s", "Hz", "K", "Pa", "J", "W", "T", "A", "V", "N"};
    for (size_t i = 0; u && i < sizeof ok / sizeof ok[0]; ++i) {
        if (strcmp(u, ok[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static double json_num(const cJSON *v, double def) {
    return cJSON_IsNumber(v) ? v->valuedouble : def;
}

static void edit_json_options(App *app, const HemOptionSet *set, const cJSON *doc, const cJSON *obj,
                              const char *path, int depth);

/* A list of numbers (an array option without an element set): one row each, with add and
 * remove. */
static void edit_json_numbers(App *app, const HemOption *o, const char *lb, const cJSON *v,
                              const char *kp, const char *unit) {
    struct nk_context *ctx = app->w->nk;
    const int n = cJSON_GetArraySize(v);
    subsection(app, lb);
    for (int i = 0; i < n; ++i) {
        double d = json_num(cJSON_GetArrayItem(v, i), 0.0);
        const double before = d;
        char k[32], id[300];
        snprintf(k, sizeof k, "%d", i + 1);
        snprintf(id, sizeof id, "%s/%d", kp, i);
        edit_num_id(app, k, id, &d, unit, o->min, o->max);
        if (d != before) {
            cJSON *nv = cJSON_Duplicate(v, 1);
            cJSON_ReplaceItemInArray(nv, i, cJSON_CreateNumber(d));
            json_commit(app, kp, nv);
            return;
        }
    }
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
    if (json_button(app, "Add value")) {
        cJSON *nv = v ? cJSON_Duplicate(v, 1) : cJSON_CreateArray();
        cJSON_AddItemToArray(nv,
                             cJSON_CreateNumber(n > 0 ? json_num(cJSON_GetArrayItem(v, n - 1), 0.0)
                                                      : (o->min > 0.0 ? o->min : 0.0)));
        json_commit(app, kp, nv);
    } else if (n > 0 && json_button(app, "Remove last")) {
        cJSON *nv = cJSON_Duplicate(v, 1);
        cJSON_DeleteItemFromArray(nv, n - 1);
        json_commit(app, kp, nv);
    }
}

/* A temperature-dependent property: one value, or a table of (T, value) rows. */
static void edit_json_property(App *app, const HemOption *o, const char *lb, const cJSON *v,
                               const char *kp, const char *unit) {
    struct nk_context *ctx = app->w->nk;
    const cJSON *T = cJSON_GetObjectItemCaseSensitive(v, "T");
    if (!cJSON_IsArray(T)) {
        const cJSON *val = cJSON_IsObject(v) ? cJSON_GetObjectItemCaseSensitive(v, "value") : v;
        double d = json_num(val, 0.0);
        const double before = d;
        edit_num_id(app, lb, kp, &d, unit, o->min, o->max);
        if (d != before) {
            json_commit(app, kp, cJSON_CreateNumber(d));
            return;
        }
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        if (v && json_button(app, "Vary with temperature")) {
            cJSON *t = cJSON_CreateObject();
            const double Ts[2] = {273.15, 373.15}, vs[2] = {d, d};
            cJSON_AddItemToObject(t, "T", cJSON_CreateDoubleArray(Ts, 2));
            cJSON_AddItemToObject(t, "value", cJSON_CreateDoubleArray(vs, 2));
            json_commit(app, kp, t);
        }
        return;
    }
    const cJSON *val = cJSON_GetObjectItemCaseSensitive(v, "value");
    const int n = cJSON_GetArraySize(T);
    subsection(app, lb);
    for (int i = 0; i < n; ++i) {
        double t = json_num(cJSON_GetArrayItem(T, i), 0.0),
               x = json_num(cJSON_GetArrayItem(val, i), 0.0);
        const double t0 = t, x0 = x;
        char id[300];
        snprintf(id, sizeof id, "%s/T/%d", kp, i);
        edit_num_id(app, "At", id, &t, "K", 0.0, 1e9);
        snprintf(id, sizeof id, "%s/value/%d", kp, i);
        edit_num_id(app, "Value", id, &x, unit, o->min, o->max);
        if (t != t0 || x != x0) {
            cJSON *nv = cJSON_Duplicate(v, 1);
            cJSON_ReplaceItemInArray(cJSON_GetObjectItemCaseSensitive(nv, "T"), i,
                                     cJSON_CreateNumber(t));
            cJSON_ReplaceItemInArray(cJSON_GetObjectItemCaseSensitive(nv, "value"), i,
                                     cJSON_CreateNumber(x));
            json_commit(app, kp, nv);
            return;
        }
    }
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
    if (n < HEM_PROP_POINTS && json_button(app, "Add point")) {
        cJSON *nv = cJSON_Duplicate(v, 1);
        cJSON_AddItemToArray(
            cJSON_GetObjectItemCaseSensitive(nv, "T"),
            cJSON_CreateNumber(json_num(cJSON_GetArrayItem(T, n - 1), 300.0) + 100.0));
        cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(nv, "value"),
                             cJSON_CreateNumber(json_num(cJSON_GetArrayItem(val, n - 1), 0.0)));
        json_commit(app, kp, nv);
    } else if (json_button(app, n > 2 ? "Remove last point" : "One value")) {
        if (n > 2) {
            cJSON *nv = cJSON_Duplicate(v, 1);
            cJSON_DeleteItemFromArray(cJSON_GetObjectItemCaseSensitive(nv, "T"), n - 1);
            cJSON_DeleteItemFromArray(cJSON_GetObjectItemCaseSensitive(nv, "value"), n - 1);
            json_commit(app, kp, nv);
        } else {
            json_commit(app, kp, cJSON_CreateNumber(json_num(cJSON_GetArrayItem(val, 0), 0.0)));
        }
    }
}

/* A map of names to numbers (an ambient composition): a row per entry, and one to add. */
static void edit_json_map(App *app, const HemOption *o, const char *lb, const cJSON *v,
                          const char *kp, const char *unit) {
    struct nk_context *ctx = app->w->nk;
    subsection(app, lb);
    const cJSON *it;
    cJSON_ArrayForEach(it, v) {
        double d = json_num(it, 0.0);
        const double before = d;
        char id[300];
        snprintf(id, sizeof id, "%s/%s", kp, it->string);
        edit_num_id(app, it->string, id, &d, unit, o->min, o->max);
        if (d != before) {
            cJSON *nv = cJSON_Duplicate(v, 1);
            cJSON_ReplaceItemInObjectCaseSensitive(nv, it->string, cJSON_CreateNumber(d));
            json_commit(app, kp, nv);
            return;
        }
    }
    char add[300];
    snprintf(add, sizeof add, "%s/+", kp);
    char *name_buf = app->inspect_new_key;
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, S(HEM_UI_KEY_FIELD_W));
    nk_layout_row_template_end(ctx);
    hem_ui_focus_edit(ctx);
    hem_ui_edit(ctx, NK_EDIT_FIELD, name_buf, (int)sizeof app->inspect_new_key, "New key", 1);
    if (json_button(app, "Add") && name_buf[0]) {
        cJSON *nv = v ? cJSON_Duplicate(v, 1) : cJSON_CreateObject();
        cJSON_DeleteItemFromObjectCaseSensitive(nv, name_buf);
        cJSON_AddNumberToObject(nv, name_buf, o->min > 0.0 ? o->min : 0.0);
        json_commit(app, kp, nv);
        name_buf[0] = 0;
    }
}

/* A text value (a name, a field "module.field", a file path). */
static void edit_json_text(App *app, const char *label, const cJSON *v, const char *kp) {
    char buf[128], before[128];
    snprintf(buf, sizeof buf, "%s", cJSON_IsString(v) ? v->valuestring : "");
    memcpy(before, buf, sizeof buf);
    edit_name(app, label, buf, (int)sizeof buf);
    if (strcmp(buf, before) != 0) {
        json_commit(app, kp, cJSON_CreateString(buf));
    }
}

/* A physics module's kind: every module.<kind> set of the schema. */
static void edit_json_kind(App *app, const char *label, const cJSON *v, const char *kp) {
    const char *kinds[32];
    int nk = 0, ci = 0;
    for (int i = 0; i < hem_option_set_count() && nk < 32; ++i) {
        const HemOptionSet *s = hem_option_set_at(i);
        if (strncmp(s->id, "module.", 7) == 0) {
            if (cJSON_IsString(v) && strcmp(v->valuestring, s->id + 7) == 0) {
                ci = nk;
            }
            kinds[nk++] = s->id + 7;
        }
    }
    const int ni = edit_combo(app, label, ci, kinds, nk);
    if (ni != ci) {
        json_commit(app, kp, cJSON_CreateString(kinds[ni]));
    }
}

/* Under a shared option (a material's density): which other groups hold the same value, so
 * the scope of an edit is plain ("Shared with Thermal, Acoustic"). `path` is the group's. */
static void shared_hint(App *app, const HemOption *o, const cJSON *doc, const char *path) {
    char owner[256];
    snprintf(owner, sizeof owner, "%s", path);
    char *slash = strrchr(owner, '/');
    if (!slash) {
        return;
    }
    const char *self = slash + 1;
    *slash = 0;
    char text[256] = "";
    size_t len = 0;
    const cJSON *g;
    cJSON_ArrayForEach(g, hem_doc_get(doc, owner)) {
        if (!cJSON_IsObject(g) || !g->string || strcmp(g->string, self) == 0) {
            continue;
        }
        char sid[64];
        snprintf(sid, sizeof sid, "material.%s", g->string);
        const HemOptionSet *gs = hem_option_set_find(sid);
        if (gs && hem_option_find(gs, o->key) && len < sizeof text) {
            const int k = snprintf(text + len, sizeof text - len, "%s%s",
                                   len ? ", " : "Shared with ", gs->title);
            len += k > 0 ? (size_t)k : 0;
        }
    }
    if (len) {
        note(app, text, HEM_COL_TEXT_DIM);
    }
}

/* A new entry of a list of objects: each required key at its default (or the first choice). */
static cJSON *default_entry(const HemOptionSet *sub) {
    cJSON *e = cJSON_CreateObject();
    for (int i = 0; i < sub->count; ++i) {
        const HemOption *o = &sub->options[i];
        if (!o->required) {
            continue;
        }
        char buf[64];
        switch (o->type) {
        case HEM_OPT_ENUM:
            cJSON_AddStringToObject(
                e, o->key, o->def_str ? o->def_str : hem_option_choice(o, 0, buf, sizeof buf));
            break;
        case HEM_OPT_NUMBER:
        case HEM_OPT_INTEGER:
            cJSON_AddNumberToObject(e, o->key, o->def > o->min || !o->min_open ? o->def : o->max);
            break;
        case HEM_OPT_VEC3: {
            const double one[3] = {1.0, 1.0, 1.0};
            cJSON_AddItemToObject(e, o->key, cJSON_CreateDoubleArray(one, 3));
            break;
        }
        default:
            cJSON_AddStringToObject(e, o->key, o->def_str ? o->def_str : "a");
            break;
        }
    }
    return e;
}

/* A list of objects of another set (a heat module's boundaries, sources, ...): each entry with
 * its own editors and a remove button, then an add button. */
static void edit_json_list(App *app, const HemOption *o, const char *lb, const cJSON *doc,
                           const cJSON *v, const char *kp, int depth) {
    struct nk_context *ctx = app->w->nk;
    const HemOptionSet *sub = o->ref ? hem_option_set_find(o->ref) : NULL;
    if (!sub || depth >= 4) {
        return;
    }
    const int n = cJSON_GetArraySize(v);
    subsection(app, lb);
    for (int i = 0; i < n; ++i) {
        char title[96], path[300];
        snprintf(title, sizeof title, "%s %d", sub->title, i + 1);
        snprintf(path, sizeof path, "%s/%d", kp, i);
        subsection(app, title);
        edit_json_options(app, sub, doc, cJSON_GetArrayItem(v, i), path, depth + 1);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        char rm[128];
        snprintf(rm, sizeof rm, "Remove %s %d", sub->title, i + 1);
        if (json_button(app, rm)) {
            cJSON *nv = cJSON_Duplicate(v, 1);
            cJSON_DeleteItemFromArray(nv, i);
            json_commit(app, kp, nv);
            return;
        }
    }
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
    char add[96];
    snprintf(add, sizeof add, "Add %s", sub->title);
    if (json_button(app, add)) {
        cJSON *nv = cJSON_IsArray(v) ? cJSON_Duplicate(v, 1) : cJSON_CreateArray();
        cJSON_AddItemToArray(nv, default_entry(sub));
        json_commit(app, kp, nv);
    }
}

/* One option of a JSON-kept set: the value at `path`/key in `obj`. */
static void edit_json_option(App *app, const HemOption *o, const cJSON *doc, const cJSON *obj,
                             const char *path, int depth) {
    struct nk_context *ctx = app->w->nk;
    char lbuf[64], label[128], kp[256];
    const char *lb = hem_option_label(o, lbuf, sizeof lbuf);
    const int si = si_unit(o->unit);
    const char *unit = si ? o->unit : "";
    if (!si && o->unit && o->unit[0] && strcmp(o->unit, "1") != 0) {
        snprintf(label, sizeof label, "%s (%s)", lb, o->unit);
    } else {
        snprintf(label, sizeof label, "%s", lb);
    }
    snprintf(kp, sizeof kp, "%s/%s", path, o->key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, o->key);
    const double lo = o->min > -1e299 ? o->min : -1e300, hi = o->max < 1e299 ? o->max : 1e300;
    g_help = o->help;
    switch (o->type) {
    case HEM_OPT_NUMBER:
    case HEM_OPT_INTEGER:
    case HEM_OPT_UINT: {
        double d = json_num(v, o->def);
        const double before = d;
        edit_num_id(app, label, kp, &d, unit, o->type == HEM_OPT_UINT && lo < 0.0 ? 0.0 : lo, hi);
        if (d != before) {
            json_commit(app, kp,
                        cJSON_CreateNumber(o->type == HEM_OPT_NUMBER ? d : floor(d + 0.5)));
        }
        break;
    }
    case HEM_OPT_BOOL: {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        nk_bool on = cJSON_IsTrue(v);
        if (hem_ui_toggle(ctx, label, &on, app->w->scale)) {
            json_commit(app, kp, cJSON_CreateBool(on));
        }
        break;
    }
    case HEM_OPT_ENUM: {
        const char *items[32];
        char bufs[32][64];
        const int nc = hem_option_choice_count(o);
        const char *cur = cJSON_IsString(v) ? v->valuestring : o->def_str;
        int ci = 0;
        for (int i = 0; i < nc && i < 32; ++i) {
            items[i] = hem_option_choice(o, i, bufs[i], sizeof bufs[i]);
            if (cur && strcmp(items[i], cur) == 0) {
                ci = i;
            }
        }
        const int ni = edit_combo(app, label, ci, items, nc < 32 ? nc : 32);
        if (ni != ci && ni >= 0 && ni < nc) {
            json_commit(app, kp, cJSON_CreateString(items[ni]));
        }
        break;
    }
    case HEM_OPT_REF: {
        const char *names[HEM_MAX_REGIONS + 2];
        names[0] = "(default)";
        const int n = 1 + hem_inspect_names(doc, o->ref, names + 1, HEM_MAX_REGIONS);
        const char *cur = cJSON_IsString(v) ? v->valuestring : "";
        int ci = 0;
        for (int i = 1; i < n; ++i) {
            if (strcmp(names[i], cur) == 0) {
                ci = i;
            }
        }
        const int ni = edit_combo(app, label, ci, names, n);
        if (ni != ci) {
            json_commit(app, kp, ni == 0 ? NULL : cJSON_CreateString(names[ni]));
        }
        break;
    }
    case HEM_OPT_NAME:
        if (strcmp(o->key, "kind") == 0 && depth == 0 && strncmp(path, "physics/", 8) == 0) {
            edit_json_kind(app, label, v, kp);
        } else {
            edit_json_text(app, label, v, kp);
        }
        break;
    case HEM_OPT_STRING:
    case HEM_OPT_FIELD:
    case HEM_OPT_PATH:
        edit_json_text(app, label, v, kp);
        break;
    case HEM_OPT_VEC3: {
        double d[3];
        for (int a = 0; a < 3; ++a) {
            d[a] = cJSON_IsArray(v) ? json_num(cJSON_GetArrayItem(v, a), 0.0) : json_num(v, 0.0);
        }
        const double b0 = d[0], b1 = d[1], b2 = d[2];
        edit_vec3_id(app, label, kp, d, unit, lo, hi);
        if (d[0] != b0 || d[1] != b1 || d[2] != b2) {
            json_commit(app, kp, cJSON_CreateDoubleArray(d, 3));
        }
        break;
    }
    case HEM_OPT_PROPERTY:
        edit_json_property(app, o, label, v, kp, unit);
        if (o->flags & HEM_OPTF_SHARED) {
            shared_hint(app, o, doc, path);
        }
        if (v && !o->required) {
            char clear[160];
            snprintf(clear, sizeof clear, "Clear %s", lb);
            if (clear[6] >= 'A' && clear[6] <= 'Z') {
                clear[6] = (char)(clear[6] - 'A' + 'a'); /* "Clear density" */
            }
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
            if (json_button(app, clear)) {
                json_commit(app, kp, NULL); /* property.unset (a shared one: in every group) */
            }
        }
        break;
    case HEM_OPT_MAP:
        edit_json_map(app, o, label, v, kp, unit);
        break;
    case HEM_OPT_OBJECT: {
        const HemOptionSet *sub = hem_option_subset(o);
        if (sub && depth < 4) {
            subsection(app, label);
            edit_json_options(app, sub, doc, v, kp, depth + 1);
        }
        break;
    }
    case HEM_OPT_ARRAY:
        if (!o->ref) {
            edit_json_numbers(app, o, label, v, kp, unit);
        } else {
            edit_json_list(app, o, label, doc, v, kp, depth);
        }
        break;
    default:
        break; /* operator parameters and bound-only types */
    }
    g_help = NULL;
}

/* Editors for every option of a JSON-kept set on the object `obj` at document `path`. */
static void edit_json_options(App *app, const HemOptionSet *set, const cJSON *doc, const cJSON *obj,
                              const char *path, int depth) {
    for (int i = 0; set && i < set->count; ++i) {
        /* an option that does not apply here (a slice's axis on a volume output) is hidden;
         * property.set would refuse it too */
        if (hem_option_applies(set, &set->options[i], obj, NULL, 0)) {
            edit_json_option(app, &set->options[i], doc, obj, path, depth);
        }
    }
}

/* The page or list entry of the World group the selection points at. */
static void world_properties(App *app) {
    struct nk_context *ctx = app->w->nk;
    const int page = hem_world_sel_page(app->sel_index);
    const int entry = hem_world_sel_entry(app->sel_index);
    const HemWorldPageInfo *pg = hem_world_page(page);
    cJSON *doc = pg ? hem_inspect_doc(&app->sim.scene) : NULL;
    if (!doc) {
        return;
    }
    const cJSON *obj = cJSON_GetObjectItemCaseSensitive(doc, pg->key);
    if (!pg->is_list) {
        edit_json_options(app, hem_option_set_find(pg->set), doc, obj, pg->key, 0);
    } else if (entry < 0 || entry >= cJSON_GetArraySize(obj)) {
        const int n = cJSON_GetArraySize(obj);
        char buf[96];
        snprintf(buf, sizeof buf, "%d %s%s", n, pg->noun, n == 1 ? "" : "s");
        note(app, buf, HEM_COL_TEXT_DIM);
        snprintf(buf, sizeof buf, "Add %s", pg->noun);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        if (json_button(app, buf)) {
            char err[256] = "";
            const int at = hem_inspect_add(&app->sim.scene, page, NULL, err, sizeof err);
            if (at >= 0) {
                app->sel_index = hem_world_sel(page, at);
                app->inspect_error[0] = 0;
                app->scene_dirty = 1;
                app->checks_frame = -1;
            } else {
                snprintf(app->inspect_error, sizeof app->inspect_error, "%s", err);
            }
        }
    } else {
        const cJSON *e = cJSON_GetArrayItem(obj, entry);
        char path[96];
        snprintf(path, sizeof path, "%s/%d", pg->key, entry);
        edit_json_options(app, hem_inspect_entry_set(page, e), doc, e, path, 0);
        if (page == HEM_PAGE_FEATURES) {
            /* a custom feature's parameters, with its type's own option set */
            HemOptionSet *ps = hem_inspect_feature_params(doc, e);
            char pp[112];
            snprintf(pp, sizeof pp, "%s/params", path);
            if (ps) {
                subsection(app, "Parameters");
                edit_json_options(app, ps, doc, cJSON_GetObjectItemCaseSensitive(e, "params"), pp,
                                  1);
                hem_option_set_free(ps);
            } else {
                note(app, "Its feature type is not defined.", HEM_COL_WARN);
            }
        }
        char buf[96];
        snprintf(buf, sizeof buf, "Remove %s", pg->noun);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        if (json_button(app, buf)) {
            char err[256] = "";
            if (hem_inspect_remove(&app->sim.scene, page, entry, err, sizeof err) == 0) {
                app->sel_index = hem_world_sel(page, -1);
                app->inspect_error[0] = 0;
                app->scene_dirty = 1;
                app->checks_frame = -1;
            } else {
                snprintf(app->inspect_error, sizeof app->inspect_error, "%s", err);
            }
        }
    }
    cJSON_Delete(doc);
}

/* A material's physical property groups (thermal, fluid, ...), edited as JSON. */
static void material_physics(App *app, const char *name) {
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    if (!doc) {
        return;
    }
    const cJSON *mats = cJSON_GetObjectItemCaseSensitive(doc, "materials");
    const cJSON *m = NULL, *it;
    cJSON_ArrayForEach(it, mats) {
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
        if (cJSON_IsString(nm) && strcmp(nm->valuestring, name) == 0) {
            m = it;
        }
    }
    for (int i = 0; m && i < hem_inspect_json_set_count(); ++i) {
        const HemOptionSet *set = hem_option_set_find(hem_inspect_json_set(i));
        if (!set || strncmp(set->id, "material.", 9) != 0) {
            continue;
        }
        const char *group = set->id + 9;
        char path[160];
        snprintf(path, sizeof path, "materials/%s/%s", name, group);
        const cJSON *g = cJSON_GetObjectItemCaseSensitive(m, group);
        subsection(app, set->title);
        if (g) {
            edit_json_options(app, set, doc, g, path, 0);
        }
        nk_layout_row_dynamic(app->w->nk, S(HEM_UI_ROW), 1);
        char label[64];
        snprintf(label, sizeof label, g ? "Remove %s properties" : "Add %s properties", set->title);
        for (char *p = label + 4; *p; ++p) {
            *p = (char)((*p >= 'A' && *p <= 'Z') ? *p - 'A' + 'a' : *p);
        }
        if (json_button(app, label)) {
            json_commit(app, path, g ? NULL : cJSON_CreateObject());
        }
    }
    cJSON_Delete(doc);
}

/* An object's version 2 keys (its frame), edited as JSON. */
static void object_placement(App *app, const char *name) {
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    const cJSON *objects = doc ? cJSON_GetObjectItemCaseSensitive(doc, "objects") : NULL;
    const cJSON *it, *obj = NULL;
    cJSON_ArrayForEach(it, objects) {
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
        if (cJSON_IsString(nm) && strcmp(nm->valuestring, name) == 0) {
            obj = it;
        }
    }
    if (obj) {
        char path[96];
        snprintf(path, sizeof path, "objects/%s", name);
        edit_json_options(app, hem_option_set_find("object"), doc, obj, path, 0);
    }
    cJSON_Delete(doc);
}

static void edit_waveform(App *app, HemWaveform *w) {
    edit_options(app, hem_option_set_find("waveform"), w);
}

/* Dispersion terms of a material: each with its own editors, removable; add up to four. */
static void edit_poles(App *app, HemMaterial *m) {
    struct nk_context *ctx = app->w->nk;
    for (int k = 0; k < m->npoles && k < HEM_MAX_POLES; ++k) {
        char title[48];
        snprintf(title, sizeof title, "Dispersion term %d", k + 1);
        subsection(app, title);
        edit_options(app, hem_option_set_find("pole"), &m->poles[k]);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
        nk_spacing(ctx, 1);
        if (hem_ui_button(ctx, "Remove term", HEM_ICON_MINUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->w->scale)) {
            memmove(&m->poles[k], &m->poles[k + 1],
                    (size_t)(m->npoles - k - 1) * sizeof m->poles[0]);
            memset(&m->poles[m->npoles - 1], 0, sizeof m->poles[0]);
            --m->npoles;
            app->scene_dirty = 1;
            break;
        }
    }
    if (m->npoles < HEM_MAX_POLES) {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        if (hem_ui_button(ctx, "Add dispersion term", HEM_ICON_PLUS, HEM_BTN_SECONDARY,
                          HEM_COL_ACCENT, app->w->scale)) {
            HemPole *pl = &m->poles[m->npoles++];
            memset(pl, 0, sizeof *pl);
            pl->type = HEM_POLE_LORENTZ; /* a mild resonance as a starting point */
            pl->delta_eps = 1.0;
            pl->f0 = 1e9;
            pl->gamma = 1e8;
            app->scene_dirty = 1;
        }
    }
}

/* "electron", "positron" or "proton" when the charge and mass are a preset's; otherwise
 * "ion" (heavier than a proton's thousandth) or "custom". */
static const char *species_kind(const HemSpecies *sp) {
    static const char *const presets[3] = {"electron", "positron", "proton"};
    for (int i = 0; i < 3; ++i) {
        HemSpecies ref;
        if (hem_species_preset(presets[i], 1, 0.0, &ref) == 0 &&
            fabs(sp->charge - ref.charge) <= 1e-6 * fabs(ref.charge) &&
            fabs(sp->mass - ref.mass) <= 1e-6 * ref.mass) {
            return presets[i];
        }
    }
    return sp->mass > 1e-27 ? "ion" : "custom";
}

/* Direction combo: +X, -X, +Y, -Y, +Z, -Z from an axis and a sign. */
static void edit_direction(App *app, const char *k, int *axis, int *direction) {
    static const char *dirs[6] = {"+X", "\xe2\x88\x92X", "+Y", "\xe2\x88\x92Y",
                                  "+Z", "\xe2\x88\x92Z"};
    const int cur = (*axis % 3) * 2 + (*direction < 0 ? 1 : 0);
    const int nv = edit_combo(app, k, cur, dirs, 6);
    *axis = nv / 2;
    *direction = nv % 2 ? -1 : 1;
}

/* Collisions with a background gas (particles.collisions): the gas, then one set per colliding
 * species, each removable; electron and ion sets are added with sensible starting values. */
static void edit_collisions(App *app, HemScene *sc) {
    struct nk_context *ctx = app->w->nk;
    HemParticles *pp = sc->particles;
    subsection(app, "Collisions with a gas");
    if (!pp->collisions) {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        nk_bool on = 0;
        if (hem_ui_toggle(ctx, "Collisions with a gas", &on, app->w->scale) && on) {
            HemCollisions *c = hem_scene_collisions(sc);
            if (c) {
                c->enabled = 1;
            }
            app->scene_dirty = 1;
        }
        return;
    }
    HemCollisions *c = pp->collisions;
    edit_options(app, hem_option_set_find("collisions"), c);
    if (!c->enabled) {
        return;
    }
    for (int k = 0; k < c->n_sets; ++k) {
        char title[HEM_NAME_MAX + 32];
        snprintf(title, sizeof title, "Collisions of %s", c->sets[k].species);
        subsection(app, title);
        edit_options(app, hem_option_set_find("collision_set"), &c->sets[k]);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
        nk_spacing(ctx, 1);
        if (hem_ui_button(ctx, "Remove set", HEM_ICON_MINUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->w->scale)) {
            memmove(&c->sets[k], &c->sets[k + 1], (size_t)(c->n_sets - k - 1) * sizeof c->sets[0]);
            --c->n_sets;
            app->scene_dirty = 1;
            break;
        }
    }
    if (c->n_sets < HEM_MAX_COLLISION_SETS && pp->n_species > 0) {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
        for (int kind = 0; kind < 2; ++kind) {
            if (!hem_ui_button(ctx, kind == 0 ? "Add electron set" : "Add ion set", HEM_ICON_PLUS,
                               HEM_BTN_SECONDARY, HEM_COL_ACCENT, app->w->scale)) {
                continue;
            }
            /* the first species of the right sign without a set; ionisation makes the first
             * positive species */
            HemCollisionSet cs;
            hem_collision_set_defaults(&cs, kind == 0 ? HEM_COLL_ELECTRON : HEM_COLL_ION);
            int pick = -1, ion = -1;
            for (int i = 0; i < pp->n_species; ++i) {
                int used = 0;
                for (int j = 0; j < c->n_sets; ++j) {
                    used |= strcmp(c->sets[j].species, pp->species[i].name) == 0;
                }
                const int neg = pp->species[i].charge < 0.0;
                if (!used && pick < 0 && (kind == 0 ? neg : !neg)) {
                    pick = i;
                }
                if (!neg && ion < 0) {
                    ion = i;
                }
            }
            pick = pick >= 0 ? pick : 0;
            snprintf(cs.species, sizeof cs.species, "%s", pp->species[pick].name);
            if (ion >= 0) {
                snprintf(cs.ion_species, sizeof cs.ion_species, "%s", pp->species[ion].name);
            } else {
                cs.ionisation = 0;
            }
            hem_scene_add_collision_set(sc, &cs);
            app->scene_dirty = 1;
        }
    }
}

/* Secondary electron emission (particles.secondary_emission): on or off, then the rules, each
 * removable; a new rule takes the first positive species as the impacting one and the first
 * negative one as the electrons it releases. */
static void edit_emission(App *app, HemScene *sc) {
    struct nk_context *ctx = app->w->nk;
    HemParticles *pp = sc->particles;
    subsection(app, "Secondary emission");
    if (!pp->emission) {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        nk_bool on = 0;
        if (hem_ui_toggle(ctx, "Secondary emission", &on, app->w->scale) && on) {
            HemEmission *e = hem_scene_emission(sc);
            if (e) {
                e->enabled = 1;
            }
            app->scene_dirty = 1;
        }
        return;
    }
    HemEmission *e = pp->emission;
    edit_options(app, hem_option_set_find("emission"), e);
    if (!e->enabled) {
        return;
    }
    for (int k = 0; k < e->n_rules; ++k) {
        char title[2 * HEM_NAME_MAX + 32];
        snprintf(title, sizeof title, "%s on %s", e->rules[k].species,
                 e->rules[k].surface[0] ? e->rules[k].surface : "every surface");
        subsection(app, title);
        edit_options(app, hem_option_set_find("emission_rule"), &e->rules[k]);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
        nk_spacing(ctx, 1);
        if (hem_ui_button(ctx, "Remove rule", HEM_ICON_MINUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->w->scale)) {
            memmove(&e->rules[k], &e->rules[k + 1],
                    (size_t)(e->n_rules - k - 1) * sizeof e->rules[0]);
            --e->n_rules;
            app->scene_dirty = 1;
            break;
        }
    }
    if (e->n_rules < HEM_MAX_EMISSION_RULES && pp->n_species > 0) {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        if (hem_ui_button(ctx, "Add rule", HEM_ICON_PLUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->w->scale)) {
            HemEmissionRule r;
            hem_emission_rule_defaults(&r);
            int ion = -1, el = -1;
            for (int i = 0; i < pp->n_species; ++i) {
                if (pp->species[i].charge > 0.0 && ion < 0) {
                    ion = i;
                }
                if (pp->species[i].charge < 0.0 && el < 0) {
                    el = i;
                }
            }
            snprintf(r.species, sizeof r.species, "%s", pp->species[ion >= 0 ? ion : 0].name);
            snprintf(r.electrons, sizeof r.electrons, "%s", pp->species[el >= 0 ? el : 0].name);
            hem_scene_add_emission_rule(sc, &r);
            app->scene_dirty = 1;
        }
    }
}

static void particle_properties(App *app) {
    struct nk_context *ctx = app->w->nk;
    HemScene *sc = &app->sim.scene;
    HemParticles *pp = sc->particles;
    const float s = app->w->scale;
    if (!pp) {
        return;
    }
    if (app->sel_kind == HEM_SEL_PARTICLES) {
        double mx = (double)pp->max, seed = (double)pp->seed;
        edit_num(app, "Most particles", &mx, "", 1.0, 1e8);
        pp->max = (long)(mx + 0.5);
        edit_num(app, "Random seed", &seed, "", 0.0, 4294967295.0);
        pp->seed = (unsigned)(seed + 0.5);
        edit_vec3(app, "Static E", pp->static_e, "V/m", -1e12, 1e12);
        edit_vec3(app, "Static B", pp->static_b, "T", -1e4, 1e4);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        nk_bool hold = pp->hold_voltage;
        if (hem_ui_toggle(ctx, "Hold the static E voltage", &hold, app->w->scale)) {
            pp->hold_voltage = hold;
            app->scene_dirty = 1;
        }
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
        hem_ui_label_fit(ctx, "Static fields act on the particles only", HEM_COL_TEXT_DIM, s);
        edit_collisions(app, sc);
        edit_emission(app, sc);
    } else if (app->sel_kind == HEM_SEL_SPECIES && app->sel_index < pp->n_species) {
        HemSpecies *sp = &pp->species[app->sel_index];
        edit_name(app, "Name", sp->name, (int)sizeof sp->name);
        static const char *kinds[4] = {"Electron", "Positron", "Proton", "Custom"};
        static const char *const presets[3] = {"electron", "positron", "proton"};
        const char *k = species_kind(sp);
        int cur = 3;
        for (int i = 0; i < 3; ++i) {
            if (strcmp(k, presets[i]) == 0) {
                cur = i;
            }
        }
        const int nv = edit_combo(app, "Kind", cur, kinds, 4);
        HemSpecies ref;
        if (nv != cur && nv < 3 && hem_species_preset(presets[nv], 1, 0.0, &ref) == 0) {
            sp->charge = ref.charge;
            sp->mass = ref.mass;
        }
        double qe = sp->charge / HEM_QE;
        edit_num(app, "Charge (e)", &qe, "", -1e3, 1e3);
        if (qe != 0.0) {
            sp->charge = qe * HEM_QE;
        }
        edit_num(app, "Mass (kg)", &sp->mass, "", 1e-35, 1e-20);
        edit_num(app, "Weight", &sp->weight, "", 1e-6, 1e20);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
        hem_ui_label_fit(ctx, "Weight: real particles per simulated one", HEM_COL_TEXT_DIM, s);
    } else if (app->sel_kind == HEM_SEL_PSOURCE && app->sel_index < pp->n_sources) {
        HemParticleSource *ps = &pp->sources[app->sel_index];
        edit_name(app, "Name", ps->name, (int)sizeof ps->name);
        static const char *types[3] = {"Beam", "Plasma", "Emission (cathode)"};
        ps->type = (HemParticleSourceType)edit_combo(app, "Type", (int)ps->type % 3, types, 3);
        const char *names[HEM_MAX_SPECIES];
        const int nsp = pp->n_species < HEM_MAX_SPECIES ? pp->n_species : HEM_MAX_SPECIES;
        for (int i = 0; i < nsp; ++i) {
            names[i] = pp->species[i].name;
        }
        if (nsp > 0) {
            ps->species = edit_combo(app, "Species", ps->species, names, nsp);
        }
        if (ps->type == HEM_PSRC_BEAM) {
            edit_vec3(app, "Disc centre", ps->center, "m", -LEN_MAX, LEN_MAX);
            edit_num(app, "Radius", &ps->radius, "m", 0.0, LEN_MAX);
            edit_direction(app, "Direction", &ps->axis, &ps->direction);
            edit_num(app, "Energy", &ps->energy_ev, "eV", 1e-3, 1e12);
            edit_num(app, "Current", &ps->current, "A", 0.0, 1e9);
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
            nk_bool shaped = ps->has_waveform;
            if (hem_ui_toggle(ctx, "Shaped current", &shaped, app->w->scale)) {
                ps->has_waveform = shaped;
                if (shaped && ps->wave.amplitude == 0.0) {
                    ps->wave.type = HEM_WAVE_SINE;
                    ps->wave.amplitude = 1.0;
                    ps->wave.f0 = HEM_C0 / (20.0 * sc->cell[0]);
                }
                app->scene_dirty = 1;
            }
            if (ps->has_waveform) {
                edit_waveform(app, &ps->wave);
            }
        } else if (ps->type == HEM_PSRC_PLASMA) {
            edit_vec3(app, "Box min", ps->box_min, "m", -LEN_MAX, LEN_MAX);
            edit_vec3(app, "Box max", ps->box_max, "m", -LEN_MAX, LEN_MAX);
            edit_num(app, "Density (m\xe2\x81\xbb\xc2\xb3)", &ps->density, "", 1.0, 1e35);
            edit_num(app, "Temperature", &ps->temperature_ev, "eV", 0.0, 1e9);
            edit_vec3(app, "Drift", ps->drift, "m/s", -HEM_C0, HEM_C0);
        } else {
            edit_direction(app, "Emits toward", &ps->axis, &ps->direction);
            edit_num(app, "Plane at", &ps->center[ps->axis % 3], "m", -LEN_MAX, LEN_MAX);
            edit_vec3(app, "Area min", ps->box_min, "m", -LEN_MAX, LEN_MAX);
            edit_vec3(app, "Area max", ps->box_max, "m", -LEN_MAX, LEN_MAX);
            edit_num(app, "Energy", &ps->energy_ev, "eV", 0.0, 1e12);
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
            hem_ui_label_fit(ctx, "Put the plane one cell in front of a metal cathode",
                             HEM_COL_TEXT_DIM, s);
        }
    }
}

static void properties(App *app) {
    struct nk_context *ctx = app->w->nk;
    HemScene *sc = &app->sim.scene;
    const float s = app->w->scale;
    if (!app->sim.has_scene || app->sel_kind == 0) {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
        hem_ui_label(ctx, "Select an item above to edit it", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        return;
    }
    static const char *axes[3] = {"X", "Y", "Z"};
    char tmp[64];
    if (app->sel_kind == HEM_SEL_GRID) {
        edit_name(app, "Scene name", sc->name, (int)sizeof sc->name);
        /* the run's length as a number of steps or as a simulated time */
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        nk_bool by_time = sc->steps <= 0;
        if (hem_ui_toggle(ctx, "Length as a time", &by_time, app->w->scale)) {
            const double dt = hem_scene_dt(sc);
            if (by_time) {
                sc->duration = (double)sc->steps * dt;
                sc->steps = 0;
            } else {
                const double n = dt > 0.0 ? sc->duration / dt + 0.5 : 1000.0;
                sc->steps = n < 10.0 ? 10 : (n > 1e9 ? 1000000000L : (long)n);
            }
            app->scene_dirty = 1;
        }
        if (sc->steps > 0) {
            double st = (double)sc->steps;
            edit_num(app, "Steps", &st, "", 10.0, 1e9);
            sc->steps = (long)(st + 0.5);
        } else {
            edit_num(app, "Duration", &sc->duration, "s", 1e-20, 1e3);
        }
        edit_num(app, "Courant", &sc->courant, "", 0.05, 1.0);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        nk_bool conf = sc->conformal;
        if (hem_ui_toggle(ctx, "Conformal PEC", &conf, app->w->scale)) {
            sc->conformal = conf;
            app->scene_dirty = 1;
        }
        edit_options(app, hem_option_set_find("solver"), sc);
        if (sc->field_precision == HEM_PRECISION_PREVIEW) {
            note(app,
                 "Preview speed: 16-bit fields on the GPU, for a quick look. Results are "
                 "approximate; run at Full precision for results.",
                 HEM_COL_WARN);
        }
        edit_vec3(app, "Cell size", sc->cell, "m", LEN_MIN, LEN_MAX);
        edit_vec3(app, "Domain min", sc->domain_min, "m", -LEN_MAX, LEN_MAX);
        edit_vec3(app, "Domain max", sc->domain_max, "m", -LEN_MAX, LEN_MAX);
        (void)tmp;
    } else if (app->sel_kind == HEM_SEL_MATERIAL && app->sel_index < sc->n_materials) {
        HemMaterial *m = &sc->materials[app->sel_index];
        if (app->sel_index < 2) {
            kv(ctx, "Name", m->name, s);
            kv(ctx, "Type", m->pec ? "PEC (built-in)" : "Vacuum (built-in)", s);
        } else {
            edit_options(app, hem_option_set_find("material"), m);
            if (!m->pec) {
                edit_poles(app, m);
            }
            char mname[HEM_NAME_MAX];
            snprintf(mname, sizeof mname, "%s", m->name);
            material_physics(app, mname); /* may replace the scene: m is not used after */
        }
    } else if (app->sel_kind == HEM_SEL_OBJECT && app->sel_index < sc->n_shapes) {
        HemShape *sh = &sc->shapes[app->sel_index];
        static const char *const types[6] = {"Box",        "Sphere",    "Cylinder",
                                             "Mesh (STL)", "Thin wire", "Sheet"};
        const char *names[HEM_MAX_MATERIALS];
        for (int i = 0; i < sc->n_materials; ++i) {
            names[i] = sc->materials[i].name;
        }
        edit_name(app, "Name", sh->name, (int)sizeof sh->name);
        kv(ctx, "Type", types[sh->type], s);
        sh->material = edit_combo(app, "Material", sh->material, names, sc->n_materials);
        if (sh->type == HEM_SHAPE_MESH) {
            const char *path = hem_mesh_path(sh->mesh);
            const char *base = path;
            for (const char *p = path; *p; ++p) {
                if (*p == '/' || *p == '\\') {
                    base = p + 1;
                }
            }
            kv(ctx, "File", base, s);
            kvf(ctx, "Triangles", s, "%u", hem_mesh_triangle_count(sh->mesh));
            edit_num(app, "Scale (to m)", &sh->scale, "", 1e-15, 1e6);
            edit_vec3(app, "Offset", sh->translate, "m", -LEN_MAX, LEN_MAX);
            double mn[3], mx[3];
            hem_mesh_raw_bounds(sh->mesh, mn, mx);
            char a[32], b[32], c[32];
            hem_format_si((mx[0] - mn[0]) * sh->scale, "m", 3, 1, a, sizeof a);
            hem_format_si((mx[1] - mn[1]) * sh->scale, "m", 3, 1, b, sizeof b);
            hem_format_si((mx[2] - mn[2]) * sh->scale, "m", 3, 1, c, sizeof c);
            kvf(ctx, "Size", s, "%s \xc3\x97 %s \xc3\x97 %s", a, b, c);
        } else if (sh->type == HEM_SHAPE_BOX) {
            edit_vec3(app, "Min", sh->min, "m", -LEN_MAX, LEN_MAX);
            edit_vec3(app, "Max", sh->max, "m", -LEN_MAX, LEN_MAX);
        } else if (sh->type == HEM_SHAPE_WIRE) {
            edit_vec3(app, "Start", sh->min, "m", -LEN_MAX, LEN_MAX);
            edit_vec3(app, "End", sh->max, "m", -LEN_MAX, LEN_MAX);
            edit_num(app, "Radius", &sh->radius, "m", LEN_MIN, LEN_MAX);
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
            hem_ui_label_fit(ctx, "Along one axis; radius below half a cell", HEM_COL_TEXT_DIM,
                             app->w->scale);
        } else if (sh->type == HEM_SHAPE_SHEET) {
            edit_vec3(app, "Min", sh->min, "m", -LEN_MAX, LEN_MAX);
            edit_vec3(app, "Max", sh->max, "m", -LEN_MAX, LEN_MAX);
            edit_num(app, "Resistance (\xce\xa9/sq)", &sh->sheet_resistance, "", 0.0, 1e9);
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
            hem_ui_label_fit(ctx, "Min = max on the normal axis; 0 \xce\xa9/sq uses the material",
                             HEM_COL_TEXT_DIM, app->w->scale);
        } else {
            edit_vec3(app, sh->type == HEM_SHAPE_SPHERE ? "Centre" : "Base centre", sh->center, "m",
                      -LEN_MAX, LEN_MAX);
            edit_num(app, "Radius", &sh->radius, "m", LEN_MIN, LEN_MAX);
            if (sh->type == HEM_SHAPE_CYLINDER) {
                edit_num(app, "Height", &sh->height, "m", LEN_MIN, LEN_MAX);
                sh->axis = edit_combo(app, "Axis", sh->axis, axes, 3);
            }
        }
        char oname[HEM_NAME_MAX];
        snprintf(oname, sizeof oname, "%s", sh->name);
        object_placement(app, oname); /* may replace the scene: sh is not used after */
    } else if (app->sel_kind == HEM_SEL_SOURCE && app->sel_index < sc->n_sources) {
        edit_options(app, hem_option_set_find("source"), &sc->sources[app->sel_index]);
    } else if (app->sel_kind == HEM_SEL_PROBE && app->sel_index < sc->n_probes) {
        edit_options(app, hem_option_set_find("probe"), &sc->probes[app->sel_index]);
    } else if (app->sel_kind == HEM_SEL_PLANE_WAVE && sc->plane_wave.enabled) {
        edit_options(app, hem_option_set_find("plane_wave"), &sc->plane_wave);
        if (sc->plane_wave.polarization == sc->plane_wave.axis) {
            note(app, "The E field must be across the travel axis", HEM_COL_WARN);
        }
    } else if (app->sel_kind == HEM_SEL_PORT && app->sel_index < sc->n_ports) {
        edit_options(app, hem_option_set_find("port"), &sc->ports[app->sel_index]);
    } else if (app->sel_kind == HEM_SEL_SWEEP) {
        edit_options(app, hem_option_set_find("sparams"), &sc->sparams);
        note(app, "Simulation > Run S-parameter sweep drives each port in turn", HEM_COL_TEXT_DIM);
    } else if (app->sel_kind == HEM_SEL_MONITOR && app->sel_index < sc->n_monitors) {
        HemMonitor *m = &sc->monitors[app->sel_index];
        const char *kind = m->type == HEM_MONITOR_PHOTON_DETECTOR ? "photon_detector" : "monitor";
        edit_options(app, hem_option_set_find(kind), m);
    } else if (app->sel_kind == HEM_SEL_FAR_FIELD && sc->far_field.enabled) {
        edit_options(app, hem_option_set_find("far_field"), &sc->far_field);
        note(app, "Open the Far field view after a run for the radar cross-section",
             HEM_COL_TEXT_DIM);
    } else if (app->sel_kind == HEM_SEL_BOUNDARY) {
        edit_options(app, hem_option_set_find("boundaries"), sc);
        int cpml = 0;
        for (int f = 0; f < 6; ++f) {
            cpml |= sc->boundary[f] == HEM_BC_CPML;
        }
        if (cpml) {
            subsection(app, "Absorbing layer (PML)");
            edit_options(app, hem_option_set_find("pml"), &sc->pml);
        }
    } else if (app->sel_kind == HEM_SEL_WORLD) {
        world_properties(app);
    } else if (app->sel_kind == HEM_SEL_DESIGN) {
        hem_design_properties(app);
    } else if (app->sel_kind >= HEM_SEL_SPECIES) {
        particle_properties(app);
    }
    if (app->inspect_error[0]) {
        note(app, app->inspect_error, HEM_COL_ALERT);
    }
}

/* The side columns, their strips and the log float over the view as glass (DESIGN.md,
 * "Glass"): no solid background, for the window or the groups in it, while it is drawn;
 * adaptive glass under the whole window; and text on glass. Glass Off, Increase Contrast and
 * Reduce Transparency draw the glass solid. */
static int panel_begin(App *app, const char *name, struct nk_rect r, nk_flags flags) {
    struct nk_context *ctx = app->w->nk;
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    const int open = nk_begin(ctx, name, r, flags);
    if (open) {
        hem_ui_glass(nk_window_get_canvas(ctx), r, ctx->style.window.rounding, 0);
        hem_ui_glass_text(1);
    }
    return open;
}

static void panel_end(App *app) {
    struct nk_context *ctx = app->w->nk;
    hem_ui_glass_text(0);
    nk_end(ctx);
    nk_style_pop_style_item(ctx);
}

static void world_tree(App *app);

/* ------------------------------------------------------------ side panel tabs */

/* The left panel's tabs (DESIGN.md "One tool, not a bundle", rule B): Project (the scene tree)
 * and Tools; Library and Tasks join them once they have content (rule A.1). The collapse
 * button sits at the row's end. Returns 1 when the collapse button was pressed. */
static int side_tabs(App *app) {
    struct nk_context *ctx = app->w->nk;
    static const char *const tabs[2] = {"Project", "Tools"};
    /* the panel's title and its collapse button first, as every panel has them, then the tabs
     * on their own row (the Tab order: title button, tabs, content; WCAG 2.2 2.4.3) */
    const int collapse = section_button(app, tabs[app->prefs.side_tab == 1], HEM_ICON_CHEVRON_LEFT,
                                        "Collapse the side panel (" MOD "1 hides it)");
    if (app->win_index > 0) {
        return collapse;
    }
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
    hem_a11y_ui_name_next(ctx, "Side panel");
    const int tab = hem_ui_segmented(ctx, tabs, 2, app->prefs.side_tab == 1, app->w->scale);
    if (tab != (app->prefs.side_tab == 1)) {
        app->prefs.side_tab = tab;
        hem_prefs_save(&app->prefs);
    }
    return collapse;
}

/* One tool row: its name, its one line and its shortcut, a button for the keyboard and screen
 * readers (WCAG 2.2 2.1.1, 4.1.2), at least 24 px high (2.5.8). Returns 1 when picked. */
static int tool_row(App *app, const HemOperator *op) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *sf = hem_theme_font_small() ? hem_theme_font_small() : f;
    const struct nk_user_font *m = hem_theme_font_mono() ? hem_theme_font_mono() : f;
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW) + sf->height + S(HEM_UI_S1), 1);
    struct nk_rect b;
    const float ring_r = hem_theme_radius(HEM_UI_R_SM) * app->w->scale;
    const char *key = hem_operator_shortcut(op);
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        /* scrolled out of view: it keeps its place in the Tab order, and screen readers and
         * agents still find it (marked off screen) and can pick it, as scene tree rows */
        int pick = hem_ui_focus_widget(ctx, b, ring_r, app->w->scale);
        HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_BUTTON, op->title, b);
        if (ak) {
            snprintf(ak->description, sizeof ak->description, "%s%s%s", op->description,
                     key[0] ? " Shortcut: " : "", key);
            ak->actions |= HEM_A11Y_ACT_CLICK;
            pick |= hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
        }
        return pick;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const int hover = nk_input_is_mouse_hovering_rect(&ctx->input, b);
    if (hover) {
        nk_fill_rect(cv, b, ring_r, hem_nk(HEM_COL_HOVER, 255));
    }
    float right = b.x + b.w - S(HEM_UI_S2);
    if (key[0]) { /* the shortcut, right-aligned in dim mono text */
        const float kw = m->width(m->userdata, m->height, key, (int)strlen(key));
        hem_ui_text_bottom(cv, m, right - kw, b.y + S(HEM_UI_S1) + m->height, key,
                           HEM_COL_TEXT_DIM);
        right -= kw + S(HEM_UI_S3);
    }
    char name[96], line[192];
    snprintf(name, sizeof name, "%s", op->title);
    snprintf(line, sizeof line, "%s", op->description);
    const float tx = b.x + S(HEM_UI_S2);
    hem_ui_fit_text(f, name, sizeof name, right - tx);
    hem_ui_fit_text(sf, line, sizeof line, b.x + b.w - S(HEM_UI_S2) - tx);
    hem_ui_text_bottom(cv, f, tx, b.y + S(HEM_UI_S1) + f->height, name,
                       hover ? HEM_COL_TITLE : HEM_COL_TEXT);
    hem_ui_text_bottom(cv, sf, tx, b.y + b.h - S(HEM_UI_S1), line, HEM_COL_TEXT_DIM);
    int pick = hem_ui_clicked(ctx, b) || hem_ui_focus_widget(ctx, b, ring_r, app->w->scale);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_BUTTON, op->title, b);
    if (ak) {
        snprintf(ak->description, sizeof ak->description, "%s%s%s", op->description,
                 key[0] ? " Shortcut: " : "", key);
        ak->actions |= HEM_A11Y_ACT_CLICK;
        pick |= hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
    }
    return pick;
}

/* A dim group caption with a count, folding its group (All tools). Returns 1 while open. */
static int tools_group(App *app, int bit, const char *title, int count) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
    struct nk_rect b;
    const unsigned mask = bit < 32 ? 1u << (unsigned)bit : 0u;
    const int open = (app->tools_open & mask) != 0;
    const float ring_r = hem_theme_radius(HEM_UI_R_SM) * app->w->scale;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        hem_ui_focus_widget(ctx, b, ring_r, app->w->scale);
        return open;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const int hover = nk_input_is_mouse_hovering_rect(&ctx->input, b);
    const struct nk_color c = hem_nk(hover ? HEM_COL_TEXT : HEM_COL_TEXT_DIM, 255);
    const float cx = b.x + S(HEM_UI_TREE_CHEVRON_X), cy = b.y + b.h * 0.5f, t = S(HEM_UI_S1);
    if (open) {
        nk_fill_triangle(cv, cx - t, cy - t * 0.6f, cx + t, cy - t * 0.6f, cx, cy + t * 0.8f, c);
    } else {
        nk_fill_triangle(cv, cx - t * 0.6f, cy - t, cx + t * 0.8f, cy, cx - t * 0.6f, cy + t, c);
    }
    char buf[96];
    snprintf(buf, sizeof buf, "%s  %d", title, count);
    hem_ui_text_bottom(cv, f, b.x + S(HEM_UI_TREE_TEXT_X), b.y + (b.h + f->height) * 0.5f, buf,
                       hover ? HEM_COL_TEXT : HEM_COL_TEXT_DIM);
    int toggle = hem_ui_clicked(ctx, b) || hem_ui_focus_widget(ctx, b, ring_r, app->w->scale);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_TREE_ITEM, buf, b);
    if (ak) {
        ak->expanded = (signed char)open;
        ak->actions |= HEM_A11Y_ACT_CLICK | (open ? HEM_A11Y_ACT_COLLAPSE : HEM_A11Y_ACT_EXPAND);
        toggle |= hem_a11y_ui_take(
            ak, HEM_A11Y_ACT_CLICK | HEM_A11Y_ACT_EXPAND | HEM_A11Y_ACT_COLLAPSE, NULL);
    }
    if (toggle) {
        app->tools_open ^= mask;
    }
    return open;
}

static int tool_cap_on(const char *capability, void *user) {
    return hem_app_cap_on((const App *)user, capability);
}

/* The open tool's settings: the option set's editors on its parameters, OK and Cancel. */
static void tool_settings(App *app) {
    struct nk_context *ctx = app->w->nk;
    const HemOperator *op = app->tool_op;
    const struct nk_user_font *f =
        hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_TITLE), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) != NK_WIDGET_INVALID) {
        hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, op->title, b);
        hem_ui_text_bottom(nk_window_get_canvas(ctx), f, b.x, b.y + b.h - S(HEM_UI_S1), op->title,
                           HEM_COL_TITLE);
    }
    note(app, op->description, HEM_COL_TEXT_DIM);
    const HemAppTool *hook = hem_app_tool_find(op->name);
    /* OK and Cancel under the tool's line, so they stay in view above long settings */
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
    const int cancel = hem_ui_button(ctx, "Cancel", HEM_ICON_NONE, HEM_BTN_SECONDARY,
                                     HEM_COL_ACCENT, app->w->scale);
    const int ok =
        !(hook && hook->start) &&
        hem_ui_button(ctx, "OK", HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT, app->w->scale);
    if (hook && hook->start) {
        note(app, "Working in the view; Esc stops.", HEM_COL_TEXT_DIM);
    } else if (app->tool_params) {
        const HemOptionSet *set = hem_option_set_find(op->params);
        cJSON *doc = hem_inspect_doc(&app->sim.scene);
        char before[512];
        char *pb = cJSON_PrintUnformatted(app->tool_params);
        snprintf(before, sizeof before, "%s", pb ? pb : "");
        cJSON_free(pb);
        g_tool_params = app->tool_params;
        if (set) {
            edit_json_options(app, set, doc, app->tool_params, "params", 0);
        }
        g_tool_params = NULL;
        cJSON_Delete(doc);
        char *pa = cJSON_PrintUnformatted(app->tool_params);
        if (hook && hook->preview && pa && strcmp(pa, before) != 0) {
            hook->preview(app, app->tool_params);
        }
        cJSON_free(pa);
    }
    if (app->tool_error[0]) {
        char err[300];
        snprintf(err, sizeof err, "Error: %s", app->tool_error);
        note(app, err, HEM_COL_ALERT);
    }
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
    nk_bool fav = hem_app_tool_favourite(app, op->name);
    if (hem_ui_toggle(ctx, "In Favourites", &fav, app->w->scale)) {
        hem_app_tool_favourite_toggle(app, op->name);
    }
    if (ok || app->request_tool_ok) {
        app->request_tool_ok = 0;
        hem_app_tool_ok(app);
    } else if (cancel) {
        hem_app_tool_cancel(app);
    }
}

/* A section title of the Tools tab, a heading for screen readers and agents too. */
static void tools_heading(App *app, const char *title) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, title, b);
    hem_ui_text_bottom(nk_window_get_canvas(ctx), ctx->style.font, b.x,
                       b.y + (b.h + ctx->style.font->height) * 0.5f, title, HEM_COL_TEXT_DIM);
}

/* 1 when the operator names the selection's kind itself (not only "any selection"). */
static int names_kind(const HemOperator *op, const char *kind) {
    const HemOperatorInfo *in = hem_operator_info(op);
    return in && in->kinds && strstr(in->kinds, kind) != NULL;
}

void hem_tools_tab(App *app) {
    if (app->tool_op) {
        tool_settings(app);
        return;
    }
    if (!app->sim.has_scene) {
        note(app, "Open a scene to see its tools.", HEM_COL_TEXT_DIM);
        return;
    }
    const HemOpContext tctx = {tool_cap_on, NULL, app};
    const char *paths[1];
    char pbuf[160], title[96];
    const int np = hem_app_selection_paths(app, paths, 1, pbuf, sizeof pbuf);
    const HemSelection sel = {paths, np};
    hem_selection_title(&sel, NULL, title, sizeof title);
    if (np == 0) {
        snprintf(title, sizeof title, "Nothing selected: create");
    }
    tools_heading(app, title);
    if (hem_sketch_editing(app) && app->main_w.view_mode == HEM_VIEW_SKETCH) {
        /* the Sketch view's groups first, as its toolbar has them */
        hem_design_sketch_groups(app);
    }
    static const HemOperator *list[256];
    const int n = hem_tools_for_selection(&sel, NULL, &tctx, list, 256);
    const char *kind = hem_selection_kind_id(&sel, NULL);
    for (int pass = 0; pass < 2; ++pass) { /* the tools made for this kind first */
        for (int i = 0; i < n && i < 256; ++i) {
            if (names_kind(list[i], kind) == !pass && tool_row(app, list[i])) {
                hem_app_tool_pick(app, list[i]->name);
                return;
            }
        }
    }
    if (n == 0) {
        note(app, "No tools for this selection.", HEM_COL_TEXT_DIM);
    }
    if (app->n_tool_recent > 0) {
        tools_heading(app, "Your recent");
        for (int i = 0; i < app->n_tool_recent; ++i) {
            const HemOperator *op = hem_operator_find(app->tool_recent[i]);
            if (op && hem_tool_capability_on(op, &tctx) && tool_row(app, op)) {
                hem_app_tool_pick(app, op->name);
                return;
            }
        }
    }
    if (app->prefs.n_fav > 0) {
        tools_heading(app, "Favourites");
        for (int i = 0; i < app->prefs.n_fav; ++i) {
            const HemOperator *op = hem_operator_find(app->prefs.fav[i]);
            if (op && hem_tool_capability_on(op, &tctx) && tool_row(app, op)) {
                hem_app_tool_pick(app, op->name);
                return;
            }
        }
    }
    tools_heading(app, "All tools");
    const int na = hem_tools_all(&tctx, list, 256);
    int group = 0;
    for (int i = 0; i < na && i < 256;) {
        char ba[64], bb[64];
        const char *cat = hem_tool_category_title(hem_operator_category(list[i]), ba, sizeof ba);
        int j = i;
        while (j < na && j < 256 &&
               strcmp(hem_tool_category_title(hem_operator_category(list[j]), bb, sizeof bb),
                      cat) == 0) {
            ++j;
        }
        if (tools_group(app, group++, cat, j - i)) {
            for (int k = i; k < j; ++k) {
                if (tool_row(app, list[k])) {
                    hem_app_tool_pick(app, list[k]->name);
                    return;
                }
            }
        }
        i = j;
    }
}

static void scene_panel(App *app) {
    struct nk_context *ctx = app->w->nk;
    HemSim *sim = &app->sim;
    if (!panel_begin(app, "scene", nkr(app->w->r_scene), NK_WINDOW_BORDER)) {
        panel_end(app);
        return;
    }
    if (side_tabs(app)) {
        hem_app_set_panel(app, 0, HEM_PANEL_COLLAPSED);
    }
    if (app->prefs.side_tab == 1) {
        hem_tools_tab(app);
        panel_end(app);
        return;
    }
    /* opening, saving, undo and redo are in the File and Edit menus and their shortcuts */
    if (sim->error[0]) {
        /* "Error:" in words too, so the colour is not the only sign */
        char err[sizeof sim->error + 8];
        snprintf(err, sizeof err, "Error: %s", sim->error);
        const float w = nk_window_get_content_region(ctx).w;
        nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, err, w, app->w->scale), 1);
        hem_ui_note(ctx, err, HEM_COL_ALERT, app->w->scale);
    }
    if (sim->has_scene) {
        const HemScene *sc = &sim->scene;
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
        hem_ui_label_fit(ctx, sc->name, HEM_COL_TEXT, app->w->scale);
        char buf[200];
        tree_row(app, HEM_SEL_GRID, 0, "Grid and time", 0);
        /* the groups of a capability that is off leave no trace (DESIGN.md "One tool, not a
         * bundle", rule A.1); what they hold stays in the scene */
        const int em = hem_app_cap_on(app, "physics.em");
        const int part = hem_app_cap_on(app, "physics.particles");
        int n_photon = 0;
        for (int i = 0; i < sc->n_monitors; ++i) {
            n_photon += sc->monitors[i].type == HEM_MONITOR_PHOTON_DETECTOR;
        }
        if (em) {
            int pml = 0, pec = 0, per = 0;
            for (int f = 0; f < 6; ++f) {
                pml += sc->boundary[f] == HEM_BC_CPML;
                pec += sc->boundary[f] == HEM_BC_PEC;
                per += sc->boundary[f] == HEM_BC_PERIODIC;
            }
            snprintf(buf, sizeof buf, "Boundaries  \xc2\xb7  %s",
                     pml == 6   ? "absorbing"
                     : pec == 6 ? "metal"
                     : per == 6 ? "periodic"
                                : "mixed");
            tree_row(app, HEM_SEL_BOUNDARY, 0, buf, 0);
        }
        if (tree_group(app, 0, "Materials", sc->n_materials)) {
            for (int i = 0; i < sc->n_materials; ++i) {
                const HemMaterial *m = &sc->materials[i];
                if (m->pec) {
                    snprintf(buf, sizeof buf, "%s  \xc2\xb7  PEC", m->name);
                } else {
                    char er[32];
                    hem_format_number(m->eps_r, 3, er, sizeof er);
                    snprintf(buf, sizeof buf, "%s  \xc2\xb7  \xce\xb5r %s", m->name, er);
                }
                tree_row(app, 1, i, buf, 0);
            }
        }
        if (tree_group(app, 1, "Objects", sc->n_shapes)) {
            static const char *const types[6] = {"Box",  "Sphere",    "Cylinder",
                                                 "Mesh", "Thin wire", "Sheet"};
            for (int i = 0; i < sc->n_shapes; ++i) {
                const int mi = sc->shapes[i].material;
                snprintf(buf, sizeof buf, "%s  \xc2\xb7  %s, %s", sc->shapes[i].name,
                         types[(int)sc->shapes[i].type % 6],
                         mi >= 0 && mi < sc->n_materials ? sc->materials[mi].name : "?");
                tree_row(app, 2, i, buf, 0);
            }
        }
        if (em && tree_group(app, 2, "Sources",
                             sc->n_sources + sc->n_ports + (sc->plane_wave.enabled ? 1 : 0))) {
            if (sc->plane_wave.enabled) {
                snprintf(buf, sizeof buf, "Plane wave %c%c, E%c",
                         sc->plane_wave.direction > 0 ? '+' : '-', "XYZ"[sc->plane_wave.axis],
                         "xyz"[sc->plane_wave.polarization]);
                tree_row(app, HEM_SEL_PLANE_WAVE, 0, buf, 0);
            }
            for (int i = 0; i < sc->n_ports; ++i) {
                snprintf(buf, sizeof buf, "Port %s  \xc2\xb7  %c, %.0f \xce\xa9%s",
                         sc->ports[i].name, "XYZ"[sc->ports[i].axis], sc -> ports[i].impedance,
                         sc->ports[i].excite ? ", driven" : "");
                tree_row(app, HEM_SEL_PORT, i, buf, 0);
            }
            if (sc->n_ports > 0) {
                snprintf(buf, sizeof buf, "S-parameter sweep  \xc2\xb7  %d points",
                         sc->sparams.nfreq);
                tree_row(app, HEM_SEL_SWEEP, 0, buf, 0);
            }
            for (int i = 0; i < sc->n_sources; ++i) {
                snprintf(buf, sizeof buf, "%s  \xc2\xb7  %s", sc->sources[i].name,
                         hem_component_name(sc->sources[i].component));
                tree_row(app, 3, i, buf, 0);
            }
        }
        const int n_measure = em ? sc->n_probes + sc->n_monitors - (part ? 0 : n_photon) +
                                       (sc->far_field.enabled ? 1 : 0)
                              : part ? n_photon
                                     : 0;
        if ((em || (part && n_photon > 0)) && tree_group(app, 3, "Measurement", n_measure)) {
            for (int i = 0; i < sc->n_probes && em; ++i) {
                snprintf(buf, sizeof buf, "%s  \xc2\xb7  probe, %s", sc->probes[i].name,
                         hem_component_name(sc->probes[i].component));
                tree_row(app, HEM_SEL_PROBE, i, buf, 0);
            }
            for (int i = 0; i < sc->n_monitors; ++i) {
                const HemMonitor *m = &sc->monitors[i];
                if (!(m->type == HEM_MONITOR_PHOTON_DETECTOR ? part : em)) {
                    continue;
                }
                char pos[32];
                hem_format_length(m->position, pos, sizeof pos);
                snprintf(buf, sizeof buf, "%s  \xc2\xb7  %s, %c = %s", m->name,
                         m->type == HEM_MONITOR_PHOTON_DETECTOR ? "photon detector"
                                                                : "field monitor",
                         "XYZ"[m->axis % 3], pos);
                tree_row(app, HEM_SEL_MONITOR, i, buf, 0);
            }
            if (sc->far_field.enabled && em) {
                snprintf(buf, sizeof buf, "Far-field box  \xc2\xb7  %d frequenc%s",
                         sc->far_field.nfreq, sc->far_field.nfreq == 1 ? "y" : "ies");
                tree_row(app, HEM_SEL_FAR_FIELD, 0, buf, 0);
            }
        }
        const HemParticles *pp = sc->particles;
        if (pp && part && tree_group(app, 4, "Particles", pp->n_species + pp->n_sources)) {
            tree_row(app, HEM_SEL_PARTICLES, 0, "Particle settings", 0);
            for (int i = 0; i < pp->n_species; ++i) {
                char wt[32];
                hem_format_number(pp->species[i].weight, 3, wt, sizeof wt);
                snprintf(buf, sizeof buf, "%s  \xc2\xb7  %s, weight %s", pp->species[i].name,
                         species_kind(&pp->species[i]), wt);
                tree_row(app, HEM_SEL_SPECIES, i, buf, 0);
            }
            for (int i = 0; i < pp->n_sources; ++i) {
                const HemParticleSource *ps = &pp->sources[i];
                char a[32], b[32];
                if (ps->type == HEM_PSRC_BEAM) {
                    hem_format_si(ps->energy_ev, "eV", 3, 1, a, sizeof a);
                    hem_format_si(ps->current, "A", 3, 1, b, sizeof b);
                    snprintf(buf, sizeof buf, "%s  \xc2\xb7  Beam, %s, %s", ps->name, a, b);
                } else if (ps->type == HEM_PSRC_PLASMA) {
                    hem_format_si(ps->temperature_ev, "eV", 3, 1, a, sizeof a);
                    hem_format_sci(ps->density, 3, "m\xe2\x81\xbb\xc2\xb3", b, sizeof b);
                    snprintf(buf, sizeof buf, "%s  \xc2\xb7  Plasma, %s, %s", ps->name, b, a);
                } else {
                    snprintf(buf, sizeof buf, "%s  \xc2\xb7  Cathode, %s%c", ps->name,
                             ps->direction < 0 ? "\xe2\x88\x92" : "+", "XYZ"[ps->axis % 3]);
                }
                tree_row(app, HEM_SEL_PSOURCE, i, buf, 0);
            }
        }
    }
    if (sim->has_scene) {
        world_tree(app);
        hem_design_tree(app);
    } else if (!sim->error[0]) {
        note(app,
             "No scene open: File > Open, an example (File > Examples), or drop a scene file on "
             "the window.",
             HEM_COL_TEXT_DIM);
    }
    const int locked = sim->sweep_active; /* every port of a sweep runs the same scene */
    if (sim->has_scene && !locked) {
        /* the Insert menu's items, grouped the same way under their captions */
        const char *labels[32];
        int kinds[32];
        const int n = hem_menu_insert_rows(app, labels, kinds, 32);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        const float w = nk_widget_width(ctx);
        const struct nk_rect ib = nk_widget_bounds(ctx);
        /* its list on glass, like every combo's (DESIGN.md, "Glass") */
        nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
        const int open =
            nk_combo_begin_symbol_label(ctx, "Insert", NK_SYMBOL_PLUS,
                                        nk_vec2(w, S(HEM_UI_INSERT_ROW) * (float)n + S(HEM_UI_S3)));
        nk_style_pop_style_item(ctx);
        if (open) {
            hem_ui_glass(nk_window_get_canvas(ctx), nk_window_get_bounds(ctx),
                         ctx->style.window.rounding, HEM_GLASS_SHADOW);
            hem_ui_glass_text(1);
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
            for (int i = 0; i < n; ++i) {
                if (kinds[i] == -2) {
                    hem_ui_label(ctx, labels[i], HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
                } else if (nk_combo_item_label(ctx, labels[i], NK_TEXT_LEFT)) {
                    if (kinds[i] == -3) {
                        (void)hem_sketch_new(app, "XY"); /* New sketch */
                    } else if (kinds[i] < 0) {
                        app->request_add_mesh = 1;
                    } else {
                        app->request_add = kinds[i] + 1;
                    }
                }
            }
            hem_ui_glass_text(0);
            nk_combo_end(ctx);
        }
        hem_ui_combo_chevron(ctx, ib);
    }
    panel_end(app);
}

/* The World group of the scene tree: the world model's settings and lists (kept as JSON in
 * the scene and edited through the document operators, app/inspect.c). */
/* Entries of a world page that are shown: a physics module only while its capability is on. */
static int page_shown(const App *app, int pg, const cJSON *list) {
    int n = 0;
    const cJSON *e;
    cJSON_ArrayForEach(e, list) {
        const cJSON *kind = cJSON_GetObjectItemCaseSensitive(e, "kind");
        n += pg != HEM_PAGE_PHYSICS || !cJSON_IsString(kind) ||
             hem_app_cap_on(app, hem_capability_of_module(kind->valuestring));
    }
    return n;
}

static void world_tree(App *app) {
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    if (!doc) {
        return;
    }
    /* the pages and modules of capabilities that are off leave no trace (DESIGN.md "One tool,
     * not a bundle", rule A.1): the environment and frames are the World capability's, each
     * module its physics' */
    const int world_on = hem_app_cap_on(app, "world");
    int total = 0;
    for (int pg = 0; pg < HEM_PAGE_COUNT; ++pg) {
        const HemWorldPageInfo *info = hem_world_page(pg);
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(doc, info->key);
        if (!world_on && (pg == HEM_PAGE_ENVIRONMENT || pg == HEM_PAGE_FRAMES)) {
            continue;
        }
        total += info->is_list ? page_shown(app, pg, v) : (v != NULL);
    }
    /* custom features show once the document defines a feature type (MCP or the file) */
    const int features = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(doc, "feature_types"));
    if (tree_group(app, 5, "World", total)) {
        for (int pg = 0; pg < HEM_PAGE_COUNT; ++pg) {
            const HemWorldPageInfo *info = hem_world_page(pg);
            if ((pg == HEM_PAGE_FEATURE_TYPES || pg == HEM_PAGE_FEATURES) && features == 0) {
                continue;
            }
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(doc, info->key);
            char buf[160];
            if (!world_on && (pg == HEM_PAGE_ENVIRONMENT || pg == HEM_PAGE_FRAMES)) {
                continue;
            }
            if (!info->is_list) {
                snprintf(buf, sizeof buf, "%s%s", info->title, v ? "" : "  \xc2\xb7  not set");
                tree_row(app, HEM_SEL_WORLD, hem_world_sel(pg, -1), buf, 0);
                continue;
            }
            snprintf(buf, sizeof buf, "%s  \xc2\xb7  %d", info->title, page_shown(app, pg, v));
            tree_row(app, HEM_SEL_WORLD, hem_world_sel(pg, -1), buf, 0);
            int k = 0;
            const cJSON *e;
            cJSON_ArrayForEach(e, v) {
                const cJSON *nm = cJSON_GetObjectItemCaseSensitive(e, "name");
                const cJSON *from = cJSON_GetObjectItemCaseSensitive(e, "from");
                const cJSON *to = cJSON_GetObjectItemCaseSensitive(e, "to");
                const cJSON *field = cJSON_GetObjectItemCaseSensitive(e, "field");
                const cJSON *kind = cJSON_GetObjectItemCaseSensitive(e, "kind");
                if (pg == HEM_PAGE_PHYSICS && cJSON_IsString(kind) &&
                    !hem_app_cap_on(app, hem_capability_of_module(kind->valuestring))) {
                    ++k; /* hidden, still counted: selections keep their index */
                    continue;
                }
                if (cJSON_IsString(nm)) {
                    snprintf(buf, sizeof buf, "    %s%s%s", nm->valuestring,
                             cJSON_IsString(kind) ? "  \xc2\xb7  " : "",
                             cJSON_IsString(kind) ? kind->valuestring : "");
                } else if (cJSON_IsString(from) && cJSON_IsString(to)) {
                    snprintf(buf, sizeof buf, "    %s \xe2\x86\x92 %s", from->valuestring,
                             to->valuestring);
                } else {
                    snprintf(buf, sizeof buf, "    %s%s%s",
                             cJSON_IsString(field) ? field->valuestring : info->noun,
                             cJSON_IsString(kind) ? "  \xc2\xb7  " : "",
                             cJSON_IsString(kind) ? kind->valuestring : "");
                }
                tree_row(app, HEM_SEL_WORLD, hem_world_sel(pg, k++), buf, 0);
            }
        }
    }
    cJSON_Delete(doc);
}

/* Name of what is selected, for the Properties title ("" when nothing is). */
static const char *selection_name(const App *app) {
    const HemScene *sc = &app->sim.scene;
    const int i = app->sel_index;
    if (!app->sim.has_scene || i < 0) {
        return "";
    }
    const HemParticles *pp = sc->particles;
    switch (app->sel_kind) {
    case HEM_SEL_GRID:
        return "Grid and time";
    case HEM_SEL_MATERIAL:
        return i < sc->n_materials ? sc->materials[i].name : "";
    case HEM_SEL_OBJECT:
        return i < sc->n_shapes ? sc->shapes[i].name : "";
    case HEM_SEL_SOURCE:
        return i < sc->n_sources ? sc->sources[i].name : "";
    case HEM_SEL_PROBE:
        return i < sc->n_probes ? sc->probes[i].name : "";
    case HEM_SEL_PARTICLES:
        return "Particle settings";
    case HEM_SEL_PLANE_WAVE:
        return "Plane wave";
    case HEM_SEL_PORT:
        return i < sc->n_ports ? sc->ports[i].name : "";
    case HEM_SEL_MONITOR:
        return i < sc->n_monitors ? sc->monitors[i].name : "";
    case HEM_SEL_FAR_FIELD:
        return "Far-field box";
    case HEM_SEL_BOUNDARY:
        return "Boundaries";
    case HEM_SEL_SWEEP:
        return "S-parameter sweep";
    case HEM_SEL_SPECIES:
        return pp && i < pp->n_species ? pp->species[i].name : "";
    case HEM_SEL_PSOURCE:
        return pp && i < pp->n_sources ? pp->sources[i].name : "";
    case HEM_SEL_WORLD: {
        const HemWorldPageInfo *pg = hem_world_page(hem_world_sel_page(i));
        return pg ? pg->title : "";
    }
    case HEM_SEL_DESIGN: {
        static char name[96];
        return hem_design_selection_name(app, name, sizeof name);
    }
    default:
        return "";
    }
}

/* Properties of the selected item, under the scene tree (its own scrolling window). */
static void props_panel(App *app) {
    struct nk_context *ctx = app->w->nk;
    const HemSim *sim = &app->sim;
    const int locked = sim->sweep_active;
    if (!panel_begin(app, "properties", nkr(app->w->r_props), NK_WINDOW_BORDER)) {
        panel_end(app);
        return;
    }
    {
        /* the title says what is selected: "Properties · sphere" */
        char title[128];
        const char *what = selection_name(app);
        if (what && what[0]) {
            snprintf(title, sizeof title, "Properties  \xc2\xb7  %s", what);
        } else {
            snprintf(title, sizeof title, "Properties");
        }
        hem_ui_fit_text(hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font, title,
                        sizeof title, nk_window_get_content_region(ctx).w);
        hem_ui_section(ctx, title, app->w->scale);
    }
    if (locked) {
        static const char msg[] = "Editing is paused while the S-parameter sweep runs. Cancel "
                                  "the sweep to edit now.";
        const float w = nk_window_get_content_region(ctx).w;
        nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, msg, w, app->w->scale), 1);
        hem_ui_note(ctx, msg, HEM_COL_WARN, app->w->scale);
        panel_end(app);
        return;
    }
    if (app->sim.has_scene && hem_sel_can_delete(app->sel_kind)) {
        const int dup = hem_sel_can_duplicate(app->sel_kind);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
        if (dup && hem_ui_button(ctx, "Duplicate", HEM_ICON_PLUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                                 app->w->scale)) {
            app->request_duplicate = 1;
        } else if (!dup) {
            nk_spacing(ctx, 1);
        }
        if (hem_ui_button(ctx, "Delete", HEM_ICON_MINUS, HEM_BTN_DANGER, HEM_COL_ACCENT,
                          app->w->scale)) {
            app->request_delete = 1;
        }
    }
    if (app->scene_dirty) {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
        hem_ui_tag(ctx, "Edited, not applied yet", HEM_COL_WARN, 0, app->w->scale);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
        if (hem_ui_button(ctx, "Apply", HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                          app->w->scale)) {
            app->request_apply = 1;
        }
        if (hem_ui_button(ctx, "Revert", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->w->scale)) {
            app->request_revert = 1;
        }
    }
    properties(app);
    panel_end(app);
}

/* -------------------------------------------------------------- control panel */

/* The Probes plot's trace p as plot units (-1 .. 1; in dB of its peak with plot_db). */
typedef struct TraceSrc {
    const float *hist;
    uint32_t np, p;
    float peak;
    int db;
} TraceSrc;

static float trace_sample(const void *user, uint32_t n) {
    const TraceSrc *t = (const TraceSrc *)user;
    float v = t->hist[(size_t)n * t->np + t->p] / t->peak;
    if (t->db) {
        const float a = fabsf(v);
        v = a > 1e-6f ? 1.0f + 20.0f * log10f(a) / 60.0f : -1.0f;
        v = v < -1.0f ? -1.0f : v * 2.0f - 1.0f;
    }
    return isfinite(v) ? v : 0.0f;
}

static void oscilloscope(App *app, float height) {
    struct nk_context *ctx = app->w->nk;
    HemSim *sim = &app->sim;
    nk_layout_row_dynamic(ctx, height, 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    /* plot well and graticule 10 x 8 in the plot tones of DESIGN.md (no outline) */
    const float rad = hem_theme_radius(HEM_UI_R_SM) * app->w->scale;
    nk_fill_rect(cv, b, rad, hem_nk(HEM_COL_WELL, 255));
    app->w->r_plot = (HemRect){b.x, b.y, b.w, b.h};
    /* the graticule, the traces and the cursors keep inside the well's rounded corners: they
     * are clipped to the largest rectangle the rounded one holds, (1 - 1/sqrt 2) of the radius
     * in from each edge */
    const struct nk_rect clip_was = cv->clip;
    {
        const float in = ceilf(rad * 0.2929f);
        const struct nk_rect inner = nk_rect(b.x + in, b.y + in, b.w - 2 * in, b.h - 2 * in);
        const float x0 = fmaxf(inner.x, clip_was.x), y0 = fmaxf(inner.y, clip_was.y);
        const float x1 = fminf(inner.x + inner.w, clip_was.x + clip_was.w);
        const float y1 = fminf(inner.y + inner.h, clip_was.y + clip_was.h);
        nk_push_scissor(cv, nk_rect(x0, y0, fmaxf(x1 - x0, 0.0f), fmaxf(y1 - y0, 0.0f)));
    }
    for (int i = 1; i < 10; ++i) {
        float x = b.x + b.w * (float)i / 10.0f;
        nk_stroke_line(cv, x, b.y, x, b.y + b.h, HEM_UI_HAIRLINE_PX, hem_nk(HEM_COL_GRID, 255));
    }
    for (int i = 1; i < 8; ++i) {
        float y = b.y + b.h * (float)i / 8.0f;
        nk_stroke_line(cv, b.x, y, b.x + b.w, y, HEM_UI_HAIRLINE_PX,
                       hem_nk(i == 4 ? HEM_COL_GRID_2 : HEM_COL_GRID, 255));
    }
    if (!sim->has_setup || !sim->setup.nprobe || sim->probe_upto < 2) {
        nk_push_scissor(cv, clip_was);
        if (!sim->has_scene) {
            hem_ui_state(ctx, b, HEM_UI_STATE_EMPTY, "No scene", "Open a scene to record signals");
        } else if (!sim->has_setup) {
            hem_ui_state(ctx, b, HEM_UI_STATE_EMPTY, "Not built yet",
                         "Apply the scene (or Run) to record its probes");
        } else if (!sim->setup.nprobe) {
            hem_ui_state(ctx, b, HEM_UI_STATE_EMPTY, "No probes",
                         "Insert > Probe, or Probe at the pointer on the slice");
        } else if (sim->state == HEM_SIM_RUNNING) {
            hem_ui_state(ctx, b, HEM_UI_STATE_LOADING, "Recording", "The traces start shortly");
        } else {
            hem_ui_state(ctx, b, HEM_UI_STATE_EMPTY, "No signal yet",
                         "Run the simulation to record the probes");
        }
        return;
    }
    const uint32_t np = sim->setup.nprobe;
    const uint32_t total = sim->setup.steps;
    const uint32_t have = sim->probe_upto;
    const int nplot = (int)(np < HEM_MAX_PLOT_PROBES ? np : HEM_MAX_PLOT_PROBES);
    /* per-trace normalisation so E and H probes share the screen */
    for (int p = 0; p < nplot; ++p) {
        if (app->plot_hidden[p]) {
            continue;
        }
        float peak = 0.0f;
        for (uint32_t n = 0; n < have; ++n) {
            float v = fabsf(sim->probe_hist[(size_t)n * np + (uint32_t)p]);
            if (v > peak && isfinite(v)) {
                peak = v;
            }
        }
        if (peak <= 0.0f) {
            continue;
        }
        /* one column per pixel, each its samples' least to greatest and reaching where the
         * trace left the column before (plot_cols.h): vertical bars that always meet, so
         * the trace is unbroken at any width and scale */
        const int cols = (int)b.w < HEM_PLOT_COLS_MAX ? (int)b.w : HEM_PLOT_COLS_MAX;
        static float clo[HEM_PLOT_COLS_MAX], chi[HEM_PLOT_COLS_MAX];
        const TraceSrc src = {sim->probe_hist, np, (uint32_t)p, peak, app->plot_db};
        hem_plot_columns(trace_sample, &src, have, total, cols, clo, chi);
        const struct nk_color col = hem_nk(k_trace_colors[p], HEM_A_TRACE);
        const float yc = b.y + b.h * 0.5f, amp = b.h * 0.45f;
        const float w = HEM_UI_HAIRLINE * app->w->scale; /* at least a device pixel */
        const float cw = b.w / (float)cols;
        for (int x = 0; x < cols && clo[x] <= chi[x]; ++x) {
            const float px = b.x + ((float)x + 0.5f) * cw;
            float y0 = yc - chi[x] * amp, y1 = yc - clo[x] * amp;
            if (y1 - y0 < w) { /* a flat stretch: a dot as tall as the line is wide */
                const float m = 0.5f * (y0 + y1);
                y0 = m - 0.5f * w;
                y1 = m + 0.5f * w;
            }
            hem_vec_stroke_line(cv, px, y0, px, y1, fmaxf(w, cw), col);
        }
    }
    {
        /* the traces in words and as a table (WCAG 2.2 SC 1.1.1) */
        const HemFdtdSetup *g = &sim->setup;
        HemA11yPlot pl = {.title = "Probe signals",
                          .x_name = "time",
                          .x_unit = "s",
                          .x0 = 0.0,
                          .dx = g->dt,
                          .note = app->plot_db ? "The plot shows each trace in dB of its peak"
                                               : "The plot scales each trace to its peak"};
        for (int p = 0; p < nplot && pl.ns < HEM_A11Y_PLOT_SERIES; ++p) {
            if (!app->plot_hidden[p]) {
                pl.s[pl.ns++] = (HemA11ySeries){.name = g->probe_name[p],
                                                .unit = g->probe_comp[p] >= HEM_HX ? "A/m" : "V/m",
                                                .yf = sim->probe_hist + p,
                                                .stride = np,
                                                .n = (int)have};
            }
        }
        hem_a11y_ui_plot(ctx, b, &pl);
    }
    /* sweep cursor at the current step, and the replayed step while reviewing */
    float cx = b.x + b.w * (float)hem_sim_step_index(sim) / (float)total;
    nk_stroke_line(cv, cx, b.y, cx, b.y + b.h, HEM_UI_HAIRLINE_PX,
                   hem_nk(HEM_COL_WARN, HEM_A_GUIDE));
    const HemTimeline *tl = &app->tl;
    if (tl->reviewing && tl->count > 0) {
        const float rx = b.x + b.w * (float)tl->step[tl->cursor] / (float)total;
        nk_stroke_line(cv, rx, b.y, rx, b.y + b.h, HEM_UI_STROKE_TRACE * app->w->scale,
                       hem_nk(HEM_COL_TITLE, HEM_A_CURSOR));
    }
    nk_push_scissor(cv, clip_was);
}

/* Pre-run checks under the run controls: "No issues" with the grid resolution when all is
 * well (not "Ready": that word belongs to the run state in the top bar), otherwise each
 * issue in its level's colour and its fix as a button. */
static void checks_block(App *app) {
    struct nk_context *ctx = app->w->nk;
    HemSim *sim = &app->sim;
    if (!sim->has_scene) {
        return;
    }
    if (app->checks_frame < 0 || app->frame - app->checks_frame >= 15) {
        hem_checks_run(&sim->scene, &app->checks);
        if (!hem_app_cap_on(app, "physics.em")) {
            app->checks.n = 0; /* the pre-run checks are the electromagnetic run's */
        }
        app->checks_frame = app->frame;
    }
    const HemCheckReport *r = &app->checks;
    int serious = 0;
    for (int i = 0; i < r->n; ++i) {
        serious += r->items[i].level != HEM_CHECK_INFO;
    }
    char buf[256];
    if (!serious) {
        nk_layout_row_template_begin(ctx, S(HEM_UI_ROW_KV));
        nk_layout_row_template_push_static(ctx, S(HEM_UI_CHECK_LABEL_W));
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_end(ctx);
        hem_ui_tag(ctx, "No issues", HEM_COL_ACCENT, 0, app->w->scale);
        if (r->cells_per_wl > 0.0) {
            char fq[32];
            hem_format_si(r->f_hi, "Hz", 3, 1, fq, sizeof fq);
            snprintf(buf, sizeof buf, "%.0f cells per wavelength at %s", r->cells_per_wl, fq);
            hem_ui_fit_text(ctx->style.font, buf, sizeof buf, nk_widget_width(ctx));
            hem_ui_label(ctx, buf, HEM_COL_TEXT_DIM, NK_TEXT_RIGHT);
        } else {
            nk_spacing(ctx, 1);
        }
    }
    const float w = nk_window_get_content_region(ctx).w;
    if (sim->has_setup && hem_sim_step_index(sim) == 0) {
        /* the recording budget before the run (Phase 11b): frames of the plane on view, their
         * GPU memory, and about what a saved project keeps of them; gone once the run starts,
         * so it takes no room from the panel while it runs */
        uint32_t pw = 0, ph = 0;
        hem_slice_dims(&sim->setup, app->w->view.axis, &pw, &ph);
        const uint64_t frame = 2ull * ((3ull * pw * ph * 4u + 255u) / 256u * 256u);
        uint64_t cap = frame ? (256ull << 20) / frame : 0;
        cap = cap > HEM_TIMELINE_MAX_FRAMES ? HEM_TIMELINE_MAX_FRAMES : cap;
        if (cap > sim->setup.steps) {
            cap = sim->setup.steps;
        }
        HemRecordingBudget b;
        hem_recording_budget(pw, ph, (int)cap, &b);
        const int bounded = app->prefs.rec_error_e > 0.0 || app->prefs.rec_error_h > 0.0;
        char mem[32], disk[32];
        hem_format_si((double)(frame * cap), "B", 3, 1, mem, sizeof mem);
        hem_format_si((double)(bounded ? b.bounded : b.lossless), "B", 2, 1, disk, sizeof disk);
        if (app->prefs.save_recording) {
            snprintf(buf, sizeof buf,
                     "Recording: %d frames of %u \xc3\x97 %u, %s on the GPU, about %s saved",
                     (int)cap, pw, ph, mem, disk);
        } else {
            snprintf(buf, sizeof buf,
                     "Recording: %d frames of %u \xc3\x97 %u, %s on the GPU (not saved)", (int)cap,
                     pw, ph, mem);
        }
        nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, buf, w, app->w->scale), 1);
        hem_ui_note(ctx, buf, HEM_COL_TEXT_DIM, app->w->scale);
    }
    if (hem_sketch_slows_run(app)) {
        /* the owner's Main mockup: why the run is slower while a sketch is open */
        static const char note[] = "The run slows down while you draw, so sketching stays "
                                   "smooth. It goes back to full speed when you stop.";
        nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, note, w, app->w->scale), 1);
        hem_ui_note(ctx, note, HEM_COL_TEXT, app->w->scale);
    }
    for (int i = 0; i < r->n && i < 4; ++i) {
        const HemCheck *c = &r->items[i];
        const unsigned col = c->level == HEM_CHECK_ERROR  ? HEM_COL_ALERT
                             : c->level == HEM_CHECK_WARN ? HEM_COL_WARN
                                                          : HEM_COL_TEXT_DIM;
        /* the level in words as well as in colour */
        snprintf(buf, sizeof buf, "%s%s",
                 c->level == HEM_CHECK_ERROR  ? "Error: "
                 : c->level == HEM_CHECK_WARN ? "Warning: "
                                              : "",
                 c->text);
        nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, buf, w, app->w->scale), 1);
        hem_ui_note(ctx, buf, col, app->w->scale);
        if (c->fix != HEM_FIX_NONE) {
            nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_S4));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_CHECK_FIX_W));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            nk_spacing(ctx, 1);
            if (hem_ui_button(ctx, c->fix_label, HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                              app->w->scale)) {
                app->request_fix = i + 1;
            }
            nk_spacing(ctx, 1);
        }
    }
}

/* 1 when a row of a `lw` label, a toggle labelled `label` and `rest` px more fits the panel;
 * otherwise the rest goes on a row of its own, so nothing is cut off at a large interface
 * size (WCAG 2.2 SC 1.4.4). */
static int toggle_row_fits(App *app, float lw, const char *label, float rest) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_user_font *f = ctx->style.font;
    const float tw = S(HEM_UI_SWITCH_W + HEM_UI_GAP) +
                     f->width(f->userdata, f->height, label, (int)strlen(label));
    const float gaps = ctx->style.window.spacing.x * 2.0f;
    return lw + tw + rest + gaps + S(HEM_UI_NUDGE) <= nk_window_get_content_region(ctx).w;
}

static void control_panel(App *app) {
    struct nk_context *ctx = app->w->nk;
    HemSim *sim = &app->sim;
    const float s = app->w->scale;
    if (!panel_begin(app, "control", nkr(app->w->r_sim), NK_WINDOW_BORDER)) {
        panel_end(app);
        return;
    }
    char buf[160];
    if (section_button(app, "Simulation", HEM_ICON_CHEVRON_RIGHT,
                       "Collapse the Simulation panel (" MOD "2 hides it)")) {
        hem_app_set_panel(app, 1, HEM_PANEL_COLLAPSED);
    }
    nk_layout_row_template_begin(ctx, S(HEM_UI_S8));
    nk_layout_row_template_push_static(ctx, S(HEM_UI_RUN_BTN_W));
    nk_layout_row_template_push_static(ctx, S(HEM_UI_S8));
    nk_layout_row_template_push_static(ctx, S(HEM_UI_S8));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    const int running = sim->state == HEM_SIM_RUNNING;
    if (hem_ui_icon_button(ctx, running ? HEM_ICON_PAUSE : HEM_ICON_PLAY, HEM_BTN_PRIMARY,
                           running ? HEM_COL_WARN : HEM_COL_ACCENT,
                           running ? "Pause (Space)" : "Run (Space)", s)) {
        app->request_run = 1;
    }
    if (hem_ui_icon_button(ctx, HEM_ICON_STEP, HEM_BTN_SECONDARY, HEM_COL_ACCENT, "Step once (.)",
                           s)) {
        app->request_step = 1;
    }
    if (hem_ui_icon_button(ctx, HEM_ICON_RESET, HEM_BTN_DANGER, HEM_COL_ACCENT, "Reset fields (R)",
                           s)) {
        app->request_reset = 1;
    }
    if (sim->has_setup) {
        hem_format_fixed(100.0 * (double)hem_sim_step_index(sim) / (double)sim->setup.steps, 0, "%",
                         0, buf, sizeof buf);
        hem_ui_mono(ctx, buf, HEM_COL_TEXT, NK_TEXT_RIGHT);
        nk_layout_row_dynamic(ctx, S(HEM_UI_S1), 1);
        nk_size cur = hem_sim_step_index(sim);
        nk_progress(ctx, &cur, sim->setup.steps, nk_false);
    } else {
        nk_spacing(ctx, 1);
    }
    /* speed, exports and the overlay toggles are in the Simulation, File and View menus */
    checks_block(app);
    hem_app_couplings_block(app);

    if (sim->has_setup && fold_section(app, "Grid", HEM_FOLD_GRID, "the grid details")) {
        const HemFdtdSetup *g = &sim->setup;
        char a[32], b[32], c[32];
        kvf(ctx, "Size", s, "%u \xc3\x97 %u \xc3\x97 %u", g->nx, g->ny, g->nz);
        kvf(ctx, "Nodes", s, "%.3f M", (double)g->n * 1e-6);
        hem_format_si(g->dx, "m", 3, 1, a, sizeof a);
        hem_format_si(g->dy, "m", 3, 1, b, sizeof b);
        hem_format_si(g->dz, "m", 3, 1, c, sizeof c);
        if (strcmp(a, b) == 0 && strcmp(a, c) == 0) {
            kv(ctx, "Cell", a, s);
        } else {
            kvf(ctx, "Cell", s, "%s \xc3\x97 %s \xc3\x97 %s", a, b, c);
        }
        hem_format_time(g->dt, a, sizeof a);
        kv(ctx, "Time step", a, s);
        kvf(ctx, "PML", s, "%u / %u / %u cells", g->np[0], g->np[1], g->np[2]);
    }

    /* Display: how the field is drawn (the Display menu has the same settings). Label column,
     * then the control, so every control starts at one x */
    if (!fold_section(app, "Display", HEM_FOLD_DISPLAY, "the display settings")) {
        panel_end(app);
        return;
    }
    const float lw = S(HEM_UI_LABEL_W);
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_static(ctx, lw);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    hem_ui_label(ctx, "Plane", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    {
        static const char *const axes[3] = {"YZ", "XZ", "XY"};
        const int a = hem_ui_segmented(ctx, axes, 3, app->w->view.axis, s);
        if (a != app->w->view.axis) {
            app->w->view.axis = a;
            hem_app_default_view(app);
        }
    }
    if (sim->has_setup) {
        const HemFdtdSetup *g = &sim->setup;
        const uint32_t nmax[3] = {g->nx, g->ny, g->nz};
        const double d[3] = {g->dx, g->dy, g->dz};
        nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
        nk_layout_row_template_push_static(ctx, lw);
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_push_static(ctx, S(HEM_UI_COMPONENT_W));
        nk_layout_row_template_end(ctx);
        hem_ui_label(ctx, "Slice", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        slider_node(ctx, "Slice", &app->w->view.index, 0, (int)nmax[app->w->view.axis] - 1, NULL);
        {
            const struct nk_rect sb = nk_widget_bounds(ctx);
            app->w->r_slice_slider = (HemRect){sb.x, sb.y, sb.w, sb.h};
        }
        /* the knob follows the pointer, the plane the nearest cell (DESIGN.md, "Inputs,
         * sliders, combos"); while it is dragged the recording keeps to its plane */
        hem_ui_slider_cells(ctx, "slice", &app->w->view.index, 0, (int)nmax[app->w->view.axis] - 1,
                            &app->w->slice_dragging, s);
        char pos[32];
        hem_format_length(g->origin[app->w->view.axis] + app->w->view.index * d[app->w->view.axis],
                          pos, sizeof pos);
        snprintf(buf, sizeof buf, "%c %s", "xyz"[app->w->view.axis], pos);
        hem_ui_mono(ctx, buf, HEM_COL_TITLE, NK_TEXT_RIGHT);
    }
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_static(ctx, lw);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    hem_ui_label(ctx, "Field", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    app->w->view.component =
        hem_ui_combo(ctx, k_comp_items, 8, app->w->view.component, (int)S(HEM_UI_ROW),
                     nk_vec2(nk_widget_width(ctx), S(HEM_UI_LIST_ROW) * 8 + S(HEM_UI_S3)));
    hem_ui_label(ctx, "Colour map", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    app->w->view.colormap =
        hem_ui_combo(ctx, k_cmap_items, HEM_CMAP_COUNT, app->w->view.colormap, (int)S(HEM_UI_ROW),
                     nk_vec2(nk_widget_width(ctx), S(HEM_UI_LIST_ROW) * 4 + S(HEM_UI_S3)));
    const int range_wide = toggle_row_fits(app, lw, "Auto", S(HEM_UI_RANGE_W));
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_static(ctx, lw);
    nk_layout_row_template_push_dynamic(ctx);
    if (range_wide) {
        nk_layout_row_template_push_static(ctx, S(HEM_UI_RANGE_W));
    }
    nk_layout_row_template_end(ctx);
    hem_ui_label(ctx, "Range", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    nk_bool ar = app->w->view.auto_range;
    if (hem_ui_toggle(ctx, "Auto", &ar, app->w->scale)) {
        if (!ar) {
            app->w->view.range = app->w->slice->display_range;
        }
        app->w->view.auto_range = ar;
    }
    if (!range_wide) { /* a narrow panel: the value on its own row */
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
    }
    {
        char q[48];
        hem_format_si(app->w->slice->display_range, unit_for(app->w->view.component), 4, 0, q,
                      sizeof q);
        snprintf(buf, sizeof buf, "\xc2\xb1%s", q);
    }
    hem_ui_mono(ctx, buf, HEM_COL_TITLE, NK_TEXT_RIGHT);
    if (!app->w->view.auto_range) {
        nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
        nk_layout_row_template_push_static(ctx, lw);
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_end(ctx);
        nk_spacing(ctx, 1);
        if (hem_ui_button(ctx, "Halve", HEM_ICON_MINUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT, s)) {
            app->w->view.range *= 0.5f;
        }
        if (hem_ui_button(ctx, "Double", HEM_ICON_PLUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT, s)) {
            app->w->view.range *= 2.0f;
        }
    }
    const int scale_wide = toggle_row_fits(app, lw, "Log", S(HEM_UI_RANGE_W));
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_static(ctx, lw);
    nk_layout_row_template_push_dynamic(ctx);
    if (scale_wide) {
        nk_layout_row_template_push_static(ctx, S(HEM_UI_RANGE_W));
    }
    nk_layout_row_template_end(ctx);
    hem_ui_label(ctx, "Scale", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    nk_bool lg = app->w->view.log_scale;
    if (hem_ui_toggle(ctx, "Log", &lg, app->w->scale)) {
        app->w->view.log_scale = lg;
    }
    if (app->w->view.log_scale) {
        if (!scale_wide) {
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        }
        /* a quantity field, so Tab reaches it like every other value (WCAG 2.2 SC 2.1.1) */
        double db = app->w->view.log_db;
        hem_a11y_ui_name_next(ctx, "Log scale range"); /* its label is the switch's row */
        if (hem_ui_quantity(ctx, "log_db", &db, "dB", 10.0, 120.0)) {
            app->w->view.log_db = (float)db;
        }
    } else if (scale_wide) {
        nk_spacing(ctx, 1);
    }

    panel_end(app);
}

/* Particles: rows under the plot (count, kinetic and field energy, then the current each
 * tracked metal object collects). */
static int particle_rows(const App *app) {
    return app->part.has_stats ? 3 + app->part.nobj : 0;
}

/* Current collected by tracked object j over the last two samples, A. */
static double collected_current(const App *app, int j) {
    const HemParticleView *v = &app->part;
    if (v->nh < 2 || !app->sim.has_setup) {
        return 0.0;
    }
    const int k = v->nh - 1;
    const double ds = (double)v->h_step[k] - (double)v->h_step[k - 1];
    if (ds <= 0.0) {
        return 0.0;
    }
    const double dq = v->h_q[(size_t)k * HEM_PART_OBJECTS + (size_t)j] -
                      v->h_q[(size_t)(k - 1) * HEM_PART_OBJECTS + (size_t)j];
    return dq / (ds * app->sim.setup.dt);
}

/* The Particles plot: count, kinetic and field energy over the run, each scaled to its own
 * largest value (the rows say the values), in the oscilloscope's plot well. */
static void particle_plot(App *app, float height) {
    struct nk_context *ctx = app->w->nk;
    const HemParticleView *v = &app->part;
    nk_layout_row_dynamic(ctx, height, 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    nk_fill_rect(cv, b, hem_theme_radius(HEM_UI_R_SM) * app->w->scale, hem_nk(HEM_COL_WELL, 255));
    for (int i = 1; i < 10; ++i) {
        const float x = b.x + b.w * (float)i / 10.0f;
        nk_stroke_line(cv, x, b.y, x, b.y + b.h, HEM_UI_HAIRLINE_PX, hem_nk(HEM_COL_GRID, 255));
    }
    for (int i = 1; i < 4; ++i) {
        const float y = b.y + b.h * (float)i / 4.0f;
        nk_stroke_line(cv, b.x, y, b.x + b.w, y, HEM_UI_HAIRLINE_PX, hem_nk(HEM_COL_GRID, 255));
    }
    if (v->nh < 2 || !app->sim.has_setup || app->sim.setup.steps == 0) {
        return;
    }
    const double total = (double)app->sim.setup.steps;
    const double *series[3] = {v->h_count, v->h_kinetic, v->h_field};
    {
        /* the history in words and as a table (WCAG 2.2 SC 1.1.1); x is the step */
        static double *steps;
        static int cap;
        if (v->nh > cap) {
            double *grown = (double *)realloc(steps, sizeof *steps * (size_t)v->nh);
            if (grown) {
                steps = grown;
                cap = v->nh;
            }
        }
        if (steps && cap >= v->nh) {
            for (int i = 0; i < v->nh; ++i) {
                steps[i] = (double)v->h_step[i];
            }
            HemA11yPlot pl = {.title = "Charged particles over the run",
                              .x_name = "step",
                              .x_unit = "",
                              .x = steps,
                              .note = "The plot scales each line to its peak"};
            pl.s[pl.ns++] =
                (HemA11ySeries){.name = "Particles", .unit = "", .yd = v->h_count, .n = v->nh};
            pl.s[pl.ns++] = (HemA11ySeries){
                .name = "Kinetic energy", .unit = "J", .yd = v->h_kinetic, .n = v->nh};
            if (v->has_field) {
                pl.s[pl.ns++] = (HemA11ySeries){
                    .name = "Field energy", .unit = "J", .yd = v->h_field, .n = v->nh};
            }
            hem_a11y_ui_plot(ctx, b, &pl);
        }
    }
    for (int t = 0; t < 3; ++t) {
        double peak = 0.0;
        for (int i = 0; i < v->nh; ++i) {
            peak = fabs(series[t][i]) > peak ? fabs(series[t][i]) : peak;
        }
        if (!(peak > 0.0) || (t == 2 && !v->has_field)) {
            continue;
        }
        const struct nk_color col = hem_nk(k_trace_colors[t], HEM_A_TRACE);
        for (int i = 1; i < v->nh; ++i) {
            const float x0 = b.x + b.w * (float)((double)v->h_step[i - 1] / total);
            const float x1 = b.x + b.w * (float)((double)v->h_step[i] / total);
            const float y0 = b.y + b.h * (0.95f - 0.9f * (float)(series[t][i - 1] / peak));
            const float y1 = b.y + b.h * (0.95f - 0.9f * (float)(series[t][i] / peak));
            nk_stroke_line(cv, x0, y0, x1, y1, HEM_UI_HAIRLINE * app->w->scale, col);
        }
    }
}

static void particles_block(App *app) {
    struct nk_context *ctx = app->w->nk;
    const HemParticleView *v = &app->part;
    const float s = app->w->scale;
    char buf[96], val[48];
    hem_ui_section(ctx, "Particles", s);
    particle_plot(app, S(HEM_UI_PART_PLOT_H));
    for (int r = 0; r < particle_rows(app); ++r) {
        unsigned color = HEM_COL_TEXT;
        if (r == 0) {
            snprintf(buf, sizeof buf, "Particles");
            snprintf(val, sizeof val, "%ld", v->count);
            color = k_trace_colors[0];
        } else if (r == 1) {
            snprintf(buf, sizeof buf, "Kinetic energy");
            hem_format_si(v->kinetic, "J", 4, 0, val, sizeof val);
            color = k_trace_colors[1];
        } else if (r == 2) {
            snprintf(buf, sizeof buf, "Field energy");
            if (v->has_field) {
                hem_format_si(v->field, "J", 4, 0, val, sizeof val);
            } else {
                snprintf(val, sizeof val, "large grid: off");
            }
            color = k_trace_colors[2];
        } else {
            const int j = r - 3, o = v->obj[j];
            snprintf(buf, sizeof buf, "Current into %s",
                     o < app->sim.scene.n_shapes ? app->sim.scene.shapes[o].name : "?");
            hem_format_si(collected_current(app, j), "A", 4, 0, val, sizeof val);
            color = HEM_COL_TEXT_DIM;
        }
        nk_layout_row_template_begin(ctx, S(HEM_UI_ROW_KV));
        nk_layout_row_template_push_static(ctx, S(HEM_UI_S4));
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_push_static(ctx, S(HEM_UI_PART_VALUE_W));
        nk_layout_row_template_end(ctx);
        struct nk_rect sw;
        if (nk_widget(&sw, ctx) != NK_WIDGET_INVALID && r < 3) {
            const float q = S(HEM_UI_S2);
            nk_fill_rect(nk_window_get_canvas(ctx), nk_rect(sw.x, sw.y + (sw.h - q) * 0.5f, q, q),
                         0, hem_nk(color, 255));
        }
        hem_ui_label_fit(ctx, buf, HEM_COL_TEXT, s);
        hem_ui_mono(ctx, val, r < 3 ? color : HEM_COL_TEXT, NK_TEXT_RIGHT);
    }
    if (v->dropped > 0) {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
        snprintf(buf, sizeof buf, "%ld dropped: the store is full (particles.max)", v->dropped);
        hem_ui_label_fit(ctx, buf, HEM_COL_WARN, s);
    }
}

/* Probe signals under the Simulation panel: the plot takes the room the legend leaves, down
 * to 64 px; below that the window scrolls. */
static void probes_panel(App *app) {
    struct nk_context *ctx = app->w->nk;
    HemSim *sim = &app->sim;
    const float s = app->w->scale;
    if (!panel_begin(app, "probes", nkr(app->w->r_probes), NK_WINDOW_BORDER)) {
        panel_end(app);
        return;
    }
    char buf[160];
    hem_ui_section(ctx, "Probes", s);
    const int legend_rows =
        sim->has_setup ? (int)(sim->setup.nprobe < HEM_MAX_PLOT_PROBES ? sim->setup.nprobe
                                                                       : HEM_MAX_PLOT_PROBES)
                       : 0;
    const int extra_row = sim->has_setup && sim->setup.nprobe > HEM_MAX_PLOT_PROBES;
    /* legend rows (24 + 8 gap each: their show / hide swatches are 24 px targets), the "more
     * not plotted" row (20 + 8), the log toggle row (24 + 8) and the bottom padding: the plot
     * takes what is left, so the last row ends inside the panel and the focus ring finds it
     * wholly in view (WCAG 2.2 SC 2.4.12) */
    /* with particles: their section, plot and rows below */
    const int prow = particle_rows(app) + (app->part.dropped > 0 ? 1 : 0);
    const float particles_h = prow > 0 ? HEM_UI_PART_TITLE_H + HEM_UI_PART_PLOT_H + HEM_UI_GAP +
                                             HEM_UI_PART_ROW * (float)prow
                                       : 0.0f;
    float remaining = app->w->r_probes.h - (nk_widget_bounds(ctx).y - app->w->r_probes.y) -
                      S((HEM_UI_ROW + HEM_UI_GAP) * (float)legend_rows +
                        (HEM_UI_ROW_KV + HEM_UI_GAP) * (float)extra_row +
                        (HEM_UI_ROW + HEM_UI_GAP) + HEM_UI_PAD_Y + HEM_UI_GAP + particles_h);
    if (remaining < S(HEM_UI_PROBE_PLOT_MIN_H)) {
        remaining = S(HEM_UI_PROBE_PLOT_MIN_H); /* small windows: the plot shrinks before the legend
                                                   is clipped */
    }
    oscilloscope(app, remaining);
    if (sim->has_setup && sim->setup.nprobe) {
        const HemFdtdSetup *g = &sim->setup;
        const int nplot = (int)(g->nprobe < HEM_MAX_PLOT_PROBES ? g->nprobe : HEM_MAX_PLOT_PROBES);
        for (int p = 0; p < nplot; ++p) {
            /* the swatch shows or hides the trace: a 24 px target in the Tab order, a switch
             * for screen readers (WCAG 2.2 SC 2.1.1, 2.5.8, 4.1.2) */
            nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_S6));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_push_static(ctx, S(HEM_UI_PART_VALUE_W));
            nk_layout_row_template_end(ctx);
            struct nk_rect sw;
            const int vis = nk_widget(&sw, ctx) != NK_WIDGET_INVALID;
            int flip = hem_ui_focus_widget(ctx, sw, hem_theme_radius(HEM_UI_R_SM) * s, s);
            char show[96];
            snprintf(show, sizeof show, "Show %s", g->probe_name[p]);
            HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_SWITCH, show, sw);
            if (ak) {
                ak->toggled = (signed char)!app->plot_hidden[p];
                ak->actions |= HEM_A11Y_ACT_CLICK;
                flip |= hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
            }
            if (vis) {
                const float q = S(HEM_UI_S2);
                struct nk_rect sq =
                    nk_rect(sw.x + (sw.w - q) * 0.5f, sw.y + (sw.h - q) * 0.5f, q, q);
                nk_fill_rect(nk_window_get_canvas(ctx), sq, 0,
                             hem_nk(k_trace_colors[p], app->plot_hidden[p] ? 50 : 255));
                flip |= hem_ui_clicked(ctx, sw);
            }
            if (flip) {
                app->plot_hidden[p] = !app->plot_hidden[p];
            }
            snprintf(buf, sizeof buf, "%s  \xc2\xb7  %s", g->probe_name[p],
                     hem_component_name(g->probe_comp[p]));
            hem_ui_label_fit(ctx, buf, HEM_COL_TEXT, s);
            float last =
                sim->probe_upto
                    ? sim->probe_hist[(size_t)(sim->probe_upto - 1) * g->nprobe + (uint32_t)p]
                    : 0.0f;
            hem_format_si_signed(last, g->probe_comp[p] >= HEM_HX ? "A/m" : "V/m", 4, buf,
                                 sizeof buf);
            hem_ui_mono(ctx, buf, k_trace_colors[p], NK_TEXT_RIGHT);
        }
        if (g->nprobe > HEM_MAX_PLOT_PROBES) {
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
            snprintf(buf, sizeof buf, "%u more not plotted: File > Export > Probe signals",
                     g->nprobe - HEM_MAX_PLOT_PROBES);
            hem_ui_label_fit(ctx, buf, HEM_COL_TEXT_DIM, s);
        }
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1); /* the whole row: no cut-off label */
        nk_bool db = app->plot_db;
        if (hem_ui_toggle(ctx, "Log scale (60 dB)", &db, app->w->scale)) {
            app->plot_db = db;
        }
    }
    if (particle_rows(app) > 0) {
        particles_block(app);
    }
    panel_end(app);
}

/* -------------------------------------------------------------- log panel */

static void log_panel(App *app) {
    struct nk_context *ctx = app->w->nk;
    if (!panel_begin(app, "log", nkr(app->w->r_log), NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        panel_end(app);
        return;
    }
    if (section_button(app, "Log", HEM_ICON_CHEVRON_DOWN, "Collapse the log (" MOD "3 hides it)")) {
        hem_app_set_panel(app, 2, HEM_PANEL_COLLAPSED);
    }
    /* The lines group fills what the title row leaves of the window's content region, cut
     * down to whole lines: the group then ends on a line boundary, so following the tail
     * never leaves the top line half hidden (and the window never clips the group). */
    static nk_uint scroll_x = 0, scroll_y = 0;
    const HemLogView *lb = &app->log_view;
    const float line_h = S(HEM_UI_LOG_LINE) + ctx->style.window.spacing.y;
    const float pad = ctx->style.window.group_padding.y;
    /* from below the title row to the bottom of what the window shows */
    const struct nk_panel *pl = ctx->current->layout;
    const float next_y = pl->at_y + pl->row.height; /* row.height includes the spacing */
    /* the group's horizontal scrollbar takes its height at the bottom of the view */
    const float bar = ctx->style.window.scrollbar_size.y;
    const float room = pl->clip.y + pl->clip.h - next_y - 2.0f * pad - bar;
    int fit = (int)((room + ctx->style.window.spacing.y) / line_h);
    fit = fit < 1 ? 1 : fit;
    const float group_h = (float)fit * line_h - ctx->style.window.spacing.y + 2.0f * pad + bar;
    nk_layout_row_dynamic(ctx, group_h, 1);
    if (lb->serial != app->log_seen) {
        if (app->log_follow) { /* follow the tail, unless the user scrolled back */
            scroll_y =
                (int)lb->count > fit ? (nk_uint)((float)((int)lb->count - fit) * line_h) : 0u;
        }
        app->log_seen = lb->serial;
    }
    if (hem_theme_font_mono()) {
        nk_style_push_font(ctx, hem_theme_font_mono());
    }
    if (nk_group_scrolled_offset_begin(ctx, &scroll_x, &scroll_y, "log-lines", 0)) {
        char buf[64];
        if (lb->count == 0) {
            nk_layout_row_dynamic(ctx, S(HEM_UI_LOG_LINE), 1);
            hem_ui_label(ctx, "No messages yet", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        }
        for (unsigned i = 0; i < lb->count; ++i) {
            const HemLogLine *l = &lb->lines[i];
            nk_layout_row_template_begin(ctx, S(HEM_UI_LOG_LINE));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_LOG_TIME_W));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_LOG_LEVEL_W));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            const struct nk_rect lb_row = nk_widget_bounds(ctx);
            const struct nk_mouse_button *rb = &ctx->input.mouse.buttons[NK_BUTTON_RIGHT];
            if (rb->clicked && !rb->down && ctx->input.mouse.pos.y >= lb_row.y &&
                ctx->input.mouse.pos.y < lb_row.y + lb_row.h &&
                nk_input_is_mouse_hovering_rect(&ctx->input, nkr(app->w->r_log))) {
                app->log_line_hit = (int)i + 1; /* its context menu is about this line */
            }
            int minutes = (int)(l->t / 60.0);
            snprintf(buf, sizeof buf, "[T+%02d:%06.3f]", minutes, l->t - 60.0 * minutes);
            hem_ui_label(ctx, buf, HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            unsigned c = l->level == HEM_LOG_FAIL   ? HEM_COL_ALERT
                         : l->level == HEM_LOG_WARN ? HEM_COL_WARN
                         : l->level == HEM_LOG_INFO ? HEM_COL_ACCENT
                                                    : HEM_COL_TEXT_DIM;
            hem_ui_label(ctx, hem_log_level_tag(l->level), c, NK_TEXT_LEFT);
            nk_label(ctx, l->text, NK_TEXT_LEFT);
        }
        nk_group_end(ctx);
        /* follow new lines only while the view is at (or near) the bottom */
        const float content = (float)lb->count * line_h;
        const float view = group_h - 2.0f * pad;
        app->log_follow = (float)scroll_y + view >= content - 2.0f * line_h;
    }
    if (hem_theme_font_mono()) {
        nk_style_pop_font(ctx);
    }
    panel_end(app);
}

/* -------------------------------------------------------------- collapsed panels */

/* A collapsed side column: a 36 px strip with the button that opens it again. */
static void column_strip(App *app, const char *name, HemRect r, int which) {
    struct nk_context *ctx = app->w->nk;
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    if (panel_begin(app, name, nkr(r), NK_WINDOW_NO_SCROLLBAR)) {
        const float bs = S(HEM_UI_ROW);
        if (hem_ui_icon_at(ctx, nk_rect(r.x + (r.w - bs) * 0.5f, r.y + S(HEM_UI_PAD_Y), bs, bs),
                           which == 0 ? HEM_ICON_CHEVRON_RIGHT : HEM_ICON_CHEVRON_LEFT,
                           which == 0 ? "Show the Scene panel" : "Show the Simulation panel",
                           app->w->scale)) {
            hem_app_set_panel(app, which, HEM_PANEL_OPEN);
        }
    }
    panel_end(app);
    nk_style_pop_vec2(ctx);
}

/* The collapsed log: one row with its title, the latest line and the button that opens it. */
static void log_strip(App *app) {
    struct nk_context *ctx = app->w->nk;
    const HemRect r = app->w->r_log;
    nk_style_push_vec2(ctx, &ctx->style.window.padding,
                       nk_vec2(S(HEM_UI_PAD_X), S(HEM_UI_LOG_STRIP_PAD_Y)));
    if (panel_begin(app, "log_strip", nkr(r), NK_WINDOW_NO_SCROLLBAR)) {
        nk_layout_row_template_begin(ctx, r.h - S(HEM_UI_S3));
        nk_layout_row_template_push_static(ctx, S(HEM_UI_LOG_STRIP_TITLE_W));
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_push_static(ctx, S(HEM_UI_ROW));
        nk_layout_row_template_end(ctx);
        hem_ui_label(ctx, "Log", HEM_COL_TITLE, NK_TEXT_LEFT);
        const HemLogView *lb = &app->log_view;
        if (lb->count > 0) {
            const HemLogLine *l = &lb->lines[lb->count - 1];
            if (hem_theme_font_mono()) {
                nk_style_push_font(ctx, hem_theme_font_mono());
            }
            hem_ui_label_fit(ctx, l->text, HEM_COL_TEXT_DIM, app->w->scale);
            if (hem_theme_font_mono()) {
                nk_style_pop_font(ctx);
            }
        } else {
            nk_spacing(ctx, 1);
        }
        struct nk_rect b;
        if (nk_widget(&b, ctx) != NK_WIDGET_INVALID) {
            const float bs = S(HEM_UI_ROW);
            if (hem_ui_icon_at(ctx, nk_rect(b.x, b.y + (b.h - bs) * 0.5f, bs, bs),
                               HEM_ICON_CHEVRON_UP, "Show the log", app->w->scale)) {
                hem_app_set_panel(app, 2, HEM_PANEL_OPEN);
            }
        }
    }
    panel_end(app);
    nk_style_pop_vec2(ctx);
}

/* -------------------------------------------------------------- viewport overlay */

/* Where pos (a node of comp) is drawn on the slice, and how many cells it lies off the plane. */
static int project(const App *app, const double pos[3], HemComponent comp, float *sx, float *sy,
                   int *off_plane) {
    const HemFdtdSetup *g = &app->sim.setup;
    uint32_t ijk[3];
    hem_fdtd_node_for(g, comp, pos, ijk);
    int ua, va;
    if (app->w->view.axis == 0) {
        ua = 1;
        va = 2;
    } else if (app->w->view.axis == 1) {
        ua = 0;
        va = 2;
    } else {
        ua = 0;
        va = 1;
    }
    uint32_t w, h;
    hem_slice_dims(g, app->w->view.axis, &w, &h);
    const HemRect r = app->w->r_slice;
    *sx = r.x + ((float)ijk[ua] + 0.5f) / (float)w * r.w;
    *sy = r.y + r.h - ((float)ijk[va] + 0.5f) / (float)h * r.h;
    *off_plane = abs((int)ijk[app->w->view.axis] - app->w->view.index);
    return 1;
}

static float text_width(const struct nk_user_font *f, const char *t) {
    return f->width(f->userdata, f->height, t, (int)strlen(t));
}

static int rects_overlap(struct nk_rect a, struct nk_rect b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/* The texts drawn over the view this frame, for the layout checks (--layout-out): nothing but
 * the content, the corner label and the colour bar's (gui.view_clear). */
#define VIEW_TEXTS_MAX 64
static char g_view_text[VIEW_TEXTS_MAX][96];
static struct nk_rect g_view_text_r[VIEW_TEXTS_MAX];
static int g_view_texts;

int hem_view_texts(const char **texts, struct nk_rect *rects, int max) {
    int n = 0;
    for (; n < g_view_texts && n < max; ++n) {
        texts[n] = g_view_text[n];
        rects[n] = g_view_text_r[n];
    }
    return n;
}

static void overlay_text(struct nk_command_buffer *cv, const struct nk_user_font *f, float x,
                         float y, const char *t, unsigned hex, unsigned char a) {
    int len = (int)strlen(t);
    if (g_view_texts < VIEW_TEXTS_MAX) {
        snprintf(g_view_text[g_view_texts], sizeof g_view_text[0], "%s", t);
        g_view_text_r[g_view_texts++] =
            nk_rect(x, y, f->width(f->userdata, f->height, t, len), f->height);
    }
    float tw = f->width(f->userdata, f->height, t, len);
    nk_draw_text(cv, nk_rect(x, y, tw + 2, f->height), t, len, f, hem_nk(HEM_COL_NONE, 0),
                 hem_nk(hex, a));
    hem_ui_audit_text(nk_rect(x, y, tw, f->height), t); /* no two labels drawn over each other */
}

/* Sources and probes on the slice (DESIGN.md "View markers"). Only those on the plane or a
 * cell from it get a glyph; those further off are faint dots, one per few-pixel bin so
 * thousands of them cost no more than the view's area, and no name. Names are for markers on
 * the plane, and only where they cover no other label; above HEM_VIEW_NAMES_MAX markers on the
 * plane there are none, and the pointer's readout names the marker under it instead. */
#define HEM_VIEW_NAMES_MAX 40
#define HEM_VIEW_PLACED    (HEM_VIEW_NAMES_MAX + 8)

typedef struct SliceMarkerName {
    float x, y; /* the glyph's centre */
    const char *name;
    unsigned hex;
} SliceMarkerName;

typedef struct SliceMarkers {
    SliceMarkerName names[HEM_VIEW_NAMES_MAX]; /* on the plane, in view: may get a name */
    int n_names;
    int n_on;          /* markers on the plane */
    int n_near;        /* glyphs drawn (on the plane or a cell from it) */
    int n_far;         /* further off, in view */
    int n_dots;        /* faint dots drawn for them */
    const char *hover; /* the glyph under the pointer */
} SliceMarkers;

static void slice_markers(App *app, struct nk_command_buffer *cv, SliceMarkers *m) {
    /* a 12-sided reticle ring: a probe is small, 22 segments add vertices and no roundness */
    static float ring[24];
    static int ring_init;
    if (!ring_init) {
        for (int k = 0; k < 12; ++k) {
            ring[2 * k] = cosf((float)k * 0.5235988f);
            ring[2 * k + 1] = sinf((float)k * 0.5235988f);
        }
        ring_init = 1;
    }
    const HemScene *sc = &app->sim.scene;
    const HemRect v = app->w->r_view;
    const float q = S(HEM_UI_MARKER_R), bin = S(HEM_UI_MARKER_DOT_BIN), dot = S(HEM_UI_MARKER_DOT);
    const float lw = S(HEM_UI_STROKE_FINE), tick_in = S(HEM_UI_RETICLE_IN),
                tick_out = S(HEM_UI_RETICLE_OUT); /* the reticle's strokes */
    const int pulse = ((long)(hem_clock_seconds() * 3.0)) & 1;
    const float mx = (float)app->w->mouse_x, my = (float)app->w->mouse_y;
    float best = S(HEM_UI_MARKER_HOVER_R) * S(HEM_UI_MARKER_HOVER_R);
    const int bins_w = (int)(v.w / bin) + 1, bins_h = (int)(v.h / bin) + 1;
    unsigned char *seen = NULL;
    memset(m, 0, sizeof *m);
    const int n = sc->n_sources + sc->n_probes;
    for (int k = 0; k < n; ++k) {
        const int is_src = k < sc->n_sources;
        const int i = is_src ? k : k - sc->n_sources;
        const double *pos = is_src ? sc->sources[i].position : sc->probes[i].position;
        const HemComponent comp = is_src ? sc->sources[i].component : sc->probes[i].component;
        const unsigned hex = is_src ? HEM_COL_WARN : HEM_COL_ACCENT;
        float x, y;
        int off;
        project(app, pos, comp, &x, &y, &off);
        m->n_on += off == 0;
        if (x < v.x - q || x > v.x + v.w + q || y < v.y - q || y > v.y + v.h + q) {
            continue; /* panned or zoomed out of the view */
        }
        if (off > 1) {
            m->n_far++;
            const int bx = (int)((x - v.x) / bin), by = (int)((y - v.y) / bin);
            if (bx < 0 || by < 0 || bx >= bins_w || by >= bins_h) {
                continue;
            }
            if (!seen) {
                seen = (unsigned char *)calloc((size_t)bins_w * (size_t)bins_h, 1);
                if (!seen) {
                    continue;
                }
            }
            unsigned char *b = &seen[(size_t)by * (size_t)bins_w + (size_t)bx];
            if (!*b) {
                *b = 1;
                m->n_dots++;
                nk_fill_rect(cv, nk_rect(x - 0.5f * dot, y - 0.5f * dot, dot, dot), 0,
                             hem_nk(hex, HEM_A_TRAIL));
            }
            continue;
        }
        m->n_near++;
        const unsigned char a = off ? 120 : (is_src && !pulse ? 150 : 255);
        if (is_src) { /* amber diamond */
            const float pts[8] = {x, y - q, x + q, y, x, y + q, x - q, y};
            nk_stroke_polygon(cv, pts, 4, S(HEM_UI_STROKE_TRACE), hem_nk(hex, a));
        } else { /* green reticle */
            const struct nk_color c = hem_nk(hex, a);
            float pts[24];
            for (int j = 0; j < 12; ++j) {
                pts[2 * j] = x + q * ring[2 * j];
                pts[2 * j + 1] = y + q * ring[2 * j + 1];
            }
            nk_stroke_polygon(cv, pts, 12, lw, c);
            nk_stroke_line(cv, x - q - tick_out, y, x - q + tick_in, y, lw, c);
            nk_stroke_line(cv, x + q - tick_in, y, x + q + tick_out, y, lw, c);
            nk_stroke_line(cv, x, y - q - tick_out, x, y - q + tick_in, lw, c);
            nk_stroke_line(cv, x, y + q - tick_in, x, y + q + tick_out, lw, c);
        }
        const char *name = is_src ? sc->sources[i].name : sc->probes[i].name;
        if (off == 0 && m->n_names < HEM_VIEW_NAMES_MAX) {
            m->names[m->n_names++] = (SliceMarkerName){x, y, name, hex};
        }
        if (app->w->cursor_u >= 0) {
            const float d2 = (x - mx) * (x - mx) + (y - my) * (y - my);
            if (d2 < best) {
                best = d2;
                m->hover = name;
            }
        }
    }
    free(seen);
}

/* The names of the markers on the plane, each right, left, above or below its glyph where it
 * stays in the view and covers none of the `placed` labels (the view's captions first).
 * Returns how many were drawn. */
static int slice_marker_names(App *app, struct nk_command_buffer *cv, const struct nk_user_font *f,
                              const SliceMarkers *m, struct nk_rect *placed, int *n_placed) {
    if (m->n_on > HEM_VIEW_NAMES_MAX) {
        return 0; /* too many to read: the readout names the one under the pointer */
    }
    int drawn = 0;
    const HemRect v = app->w->r_view;
    const float q = S(HEM_UI_MARKER_R), gap = S(HEM_UI_MARKER_NAME_GAP);
    for (int i = 0; i < m->n_names && *n_placed < HEM_VIEW_PLACED; ++i) {
        const SliceMarkerName *nm = &m->names[i];
        const float tw = text_width(f, nm->name), th = f->height;
        const struct nk_rect at[4] = {nk_rect(nm->x + q + gap, nm->y - th * 0.5f, tw, th),
                                      nk_rect(nm->x - q - gap - tw, nm->y - th * 0.5f, tw, th),
                                      nk_rect(nm->x - tw * 0.5f, nm->y - q - gap - th, tw, th),
                                      nk_rect(nm->x - tw * 0.5f, nm->y + q + gap, tw, th)};
        for (int k = 0; k < 4; ++k) {
            const struct nk_rect r = at[k];
            int clear =
                r.x >= v.x && r.y >= v.y && r.x + r.w <= v.x + v.w && r.y + r.h <= v.y + v.h;
            for (int j = 0; j < *n_placed && clear; ++j) {
                clear = !rects_overlap(r, placed[j]);
            }
            if (clear) {
                overlay_text(cv, f, r.x, r.y, nm->name, nm->hex, 255);
                placed[(*n_placed)++] = r;
                ++drawn;
                break;
            }
        }
    }
    return drawn;
}

/* Colour bar of the field view's colour map (src/io/slice_image.c matches shaders/slice.wgsl
 * and shaders/volume.wgsl), linear 0.6 gamma like the unlogged slice, with the low and high
 * ends of `range` under it. */
static void colour_bar(App *app, struct nk_command_buffer *cv, const struct nk_user_font *f,
                       float cbx, float cby, float cbw, float cbh, float range) {
    char buf[64];
    int cmap = app->w->view.colormap;
    if (cmap == HEM_CMAP_AUTO) {
        cmap = app->w->view.component >= HEM_SLICE_ABS_E ? HEM_CMAP_VIRIDIS : HEM_CMAP_DIVERGING;
    }
    const int signed_map = app->w->view.component < HEM_SLICE_ABS_E && cmap != HEM_CMAP_NIGHT;
    enum { RAMP = 48 };
    float ramp[RAMP];
    for (int i = 0; i < RAMP; ++i) {
        const float t = (float)i / (float)(RAMP - 1);
        ramp[i] = signed_map ? 2.0f * t - 1.0f : t;
    }
    HemSliceStyle st;
    memset(&st, 0, sizeof st);
    st.cmap = cmap == HEM_CMAP_NIGHT       ? HEM_IMAGE_CMAP_NIGHT
              : cmap == HEM_CMAP_DIVERGING ? HEM_IMAGE_CMAP_DIVERGING
              : cmap == HEM_CMAP_CIVIDIS   ? HEM_IMAGE_CMAP_CIVIDIS
                                           : HEM_IMAGE_CMAP_VIRIDIS;
    st.is_signed = signed_map;
    st.range = 1.0f;
    st.scale = 1;
    uint8_t *px = NULL;
    if (hem_slice_to_rgba(ramp, RAMP, 1, &st, &px) >= 0.0f && px) {
        for (int i = 0; i < RAMP; ++i) {
            const uint8_t *c = px + 4 * i;
            nk_fill_rect(cv, nk_rect(cbx + cbw * (float)i / RAMP, cby, cbw / RAMP + 1, cbh), 0,
                         nk_rgba(c[0], c[1], c[2], 255));
        }
    }
    free(px);
    if (app->w->view.log_scale) {
        snprintf(buf, sizeof buf, signed_map ? "\xc2\xb1%.0f dB" : "\xe2\x88\x92%.0f dB",
                 (double)app->w->view.log_db);
    } else if (signed_map) {
        hem_format_si(-(double)range, unit_for(app->w->view.component), 3, 1, buf, sizeof buf);
    } else {
        snprintf(buf, sizeof buf, "0");
    }
    overlay_text(cv, f, cbx, cby + cbh + S(HEM_UI_S1), buf, HEM_COL_TEXT_DIM, 255);
    {
        char q[48];
        hem_format_si(range, unit_for(app->w->view.component), 3, 1, q, sizeof q);
        snprintf(buf, sizeof buf, "+%s", q);
    }
    overlay_text(cv, f, cbx + cbw - f->width(f->userdata, f->height, buf, (int)strlen(buf)),
                 cby + cbh + S(HEM_UI_S1), buf, HEM_COL_TEXT_DIM, 255);
    /* a recording kept within an error bound says so wherever it is shown (Phase 11b) */
    const HemTimeline *tl = &app->tl;
    const int comp = app->w->view.component;
    const int magnetic = comp == 3 || comp == 4 || comp == 5 || comp == 7;
    const double bound = magnetic ? tl->bound_h : tl->bound_e;
    if (tl->reviewing && tl->from_file && bound > 0.0) {
        char q[48], lbl[96];
        hem_format_si(bound, magnetic ? "A/m" : "V/m", 3, 1, q, sizeof q);
        snprintf(lbl, sizeof lbl, "Recorded within \xc2\xb1%s", q);
        overlay_text(cv, f, cbx, cby - f->height - S(HEM_UI_S1), lbl, HEM_COL_TEXT_DIM, 255);
    }
}

/* The view's bottom band (DESIGN.md, "Timeline"): the timeline row and the colour bar beside
 * it share one band and nothing else is drawn in it. The view draws no navigation hint: the
 * gestures are in Help > Keyboard shortcuts and the command palette (Navigate). */

/* the view has a colour bar: the field slice always, the 3D view when its volume is shown */
static int view_legend_on(const App *app) {
    return app->w->view_mode != 3 ||
           (app->prefs.volume.mode != HEM_VOLUME_OFF && app->volume.valid);
}

/* the bottom of the band */
static float view_band_bottom(App *app) {
    const HemRect v = app->w->r_view;
    return v.y + v.h - S(HEM_UI_INSET_Y);
}

/* The colour bar's chip (DESIGN.md, "Timeline"): a solid well (data never on glass) at the
 * view's right, above the playback bar's row, holding the bar with its tick labels under it
 * and, with `title` (the 3D volume's), a title over it. *cbx, *cby: where the bar goes. */
static struct nk_rect view_colour_chip(App *app, const char *title, float *cbx, float *cby) {
    const struct nk_user_font *f = app->w->nk->style.font;
    const HemRect v = app->w->r_view;
    const float cbw = S(HEM_UI_COLOUR_BAR_W), cbh = S(HEM_UI_COLOUR_BAR_H);
    const float pad = S(HEM_UI_COLOUR_CHIP_PAD);
    const float tw = title ? text_width(f, title) : 0.0f;
    const float head = title ? f->height + S(HEM_UI_S1) : 0.0f;
    const float w = fmaxf(cbw, tw) + 2 * pad;
    const float h = head + cbh + S(HEM_UI_COLOUR_BAR_GAP) + f->height + 2 * pad;
    const float bottom = view_band_bottom(app) - S(HEM_UI_TIMELINE_H + HEM_UI_GAP);
    const struct nk_rect r = nk_rect(v.x + v.w - S(HEM_UI_INSET) - w, bottom - h, w, h);
    if (cbx) {
        *cbx = r.x + r.w - pad - cbw;
    }
    if (cby) {
        *cby = r.y + pad + head;
    }
    return r;
}

static void view_colour_chip_fill(App *app, struct nk_command_buffer *cv, struct nk_rect r) {
    nk_fill_rect(cv, r, S(HEM_UI_R_CHIP), hem_nk(HEM_COL_WELL, 255));
    app->w->r_colour_chip = (HemRect){r.x, r.y, r.w, r.h};
}

static float view_timeline_top(App *app);

static void viewport_overlay(App *app) {
    struct nk_context *ctx = app->w->nk;
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    if (nk_begin(ctx, "viewport", nkr(app->w->r_view),
                 NK_WINDOW_BACKGROUND | NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        const struct nk_user_font *f = ctx->style.font;
        HemSim *sim = &app->sim;
        char buf[200];
        const HemRect v = app->w->r_view;
        {
            /* the field picture in words (WCAG 2.2 SC 1.1.1): what is shown, where, the scale */
            HemA11yNode *ak = hem_a11y_ui_add(ctx, HEM_A11Y_IMAGE, "Field slice", nkr(v));
            if (ak && sim->has_setup) {
                const HemFdtdSetup *g = &sim->setup;
                const double d[3] = {g->dx, g->dy, g->dz};
                const int ax = app->w->view.axis;
                char pos[32];
                char range[48];
                hem_format_length(g->origin[ax] + app->w->view.index * d[ax], pos, sizeof pos);
                hem_format_si(app->w->slice->display_range, unit_for(app->w->view.component), 3, 1,
                              range, sizeof range);
                snprintf(ak->description, sizeof ak->description,
                         "%s on the plane %c = %s, colour range %s%s, step %u, %s",
                         k_comp_items[app->w->view.component & 7], "xyz"[ax], pos,
                         app -> w -> view.component >= 6 ? "0 to " : "\xc2\xb1", range,
                         hem_sim_step_index(sim), hem_sim_state_name(sim->state));
            } else if (ak) {
                snprintf(ak->description, sizeof ak->description, "No scene loaded");
            }
        }
        nk_push_scissor(cv, nkr(v));
        if (sim->has_setup) {
            const HemRect r = app->w->r_slice;
            const HemFdtdSetup *g = &sim->setup;
            nk_stroke_rect(cv, nkr(r), 0, HEM_UI_HAIRLINE_PX, hem_nk(HEM_COL_ACCENT, HEM_A_GUIDE));
            /* axis ticks along the slice edges at a round spacing for the size on show (1, 2
             * or 5 times a power of ten: 10 mm for a 140 mm slice, 100 nm for a 1.4 µm one) */
            int ua = app->w->view.axis == 0 ? 1 : 0, va = app->w->view.axis == 2 ? 1 : 2;
            const double d[3] = {g->dx, g->dy, g->dz};
            uint32_t w, h;
            hem_slice_dims(g, app->w->view.axis, &w, &h);
            const double len_u = (double)(w - 1) * d[ua], len_v = (double)(h - 1) * d[va];
            const double tick = hem_si_tick(len_u > len_v ? len_u : len_v, 12);
            for (int t = 0; t <= 200; ++t) {
                const double at = t * tick;
                const double fu = at / len_u, fv = at / len_v;
                if (fu > 1.0 && fv > 1.0) {
                    break;
                }
                if (fu <= 1.0) {
                    float x = r.x + (float)fu * r.w;
                    nk_stroke_line(cv, x, r.y + r.h, x, r.y + r.h + S(HEM_UI_TICK_LEN),
                                   HEM_UI_HAIRLINE_PX, hem_nk(HEM_COL_ACCENT, HEM_A_TICK));
                }
                if (fv <= 1.0) {
                    float y = r.y + r.h - (float)fv * r.h;
                    nk_stroke_line(cv, r.x - S(HEM_UI_TICK_LEN), y, r.x, y, HEM_UI_HAIRLINE_PX,
                                   hem_nk(HEM_COL_ACCENT, HEM_A_TICK));
                }
            }
            char len[32], tk[32];
            hem_format_si(len_u, "m", 4, 1, len, sizeof len);
            hem_format_si(tick, "m", 3, 1, tk, sizeof tk);
            snprintf(buf, sizeof buf, "%c -> %s  (ticks %s)", "XYZ"[ua], len, tk);
            /* the view's own labels, which marker names and the pointer readout keep clear
             * of; the axis caption is drawn after the markers, over them */
            struct nk_rect labels[HEM_VIEW_PLACED];
            int n_labels = 4;
            char caption[sizeof buf];
            snprintf(caption, sizeof caption, "%s", buf);
            labels[0] = nk_rect(r.x + S(HEM_UI_S2), r.y + r.h - f->height - S(HEM_UI_S1),
                                text_width(f, buf), f->height);
            /* the vertical length goes at the slice's top left once the header is placed: it
             * moves below the header's lines when the slice reaches up beside them */
            char v_label[48];
            hem_format_si(len_v, "m", 4, 1, len, sizeof len);
            snprintf(v_label, sizeof v_label, "%c ^ %s", "XYZ"[va], len);

            /* TFSF box: dashed amber outline where the plane cuts it */
            if (g->tfsf) {
                const int32_t idx2 = 2 * app->w->view.index;
                const int a = app->w->view.axis;
                if (idx2 >= g->tf_lo2[a] && idx2 <= g->tf_hi2[a]) {
                    uint32_t pw_, ph_;
                    hem_slice_dims(g, a, &pw_, &ph_);
                    const int32_t big = 0x3FFFFFF;
                    float u0 = g->tf_lo2[ua] < -big ? 0.0f : (float)g->tf_lo2[ua] * 0.5f;
                    float u1 = g->tf_hi2[ua] > big ? (float)(pw_ - 1) : (float)g->tf_hi2[ua] * 0.5f;
                    float v0 = g->tf_lo2[va] < -big ? 0.0f : (float)g->tf_lo2[va] * 0.5f;
                    float v1 = g->tf_hi2[va] > big ? (float)(ph_ - 1) : (float)g->tf_hi2[va] * 0.5f;
                    const float x0 = r.x + (u0 + 0.5f) / (float)pw_ * r.w;
                    const float x1 = r.x + (u1 + 0.5f) / (float)pw_ * r.w;
                    const float y0 = r.y + r.h - (v0 + 0.5f) / (float)ph_ * r.h;
                    const float y1 = r.y + r.h - (v1 + 0.5f) / (float)ph_ * r.h;
                    const struct nk_color bc = hem_nk(HEM_COL_WARN, HEM_A_SOURCE_BOX);
                    const float dash = S(HEM_UI_DASH);
                    /* integer counters: a float loop counter can stall or skip (FLP30-C) */
                    const int ndx = x1 > x0 ? (int)ceilf((x1 - x0) / (2 * dash)) : 0;
                    const int ndy = y0 > y1 ? (int)ceilf((y0 - y1) / (2 * dash)) : 0;
                    for (int k = 0; k < ndx; ++k) {
                        const float x = x0 + (float)k * 2 * dash;
                        float xe = fminf(x + dash, x1);
                        nk_stroke_line(cv, x, y0, xe, y0, HEM_UI_HAIRLINE_PX, bc);
                        nk_stroke_line(cv, x, y1, xe, y1, HEM_UI_HAIRLINE_PX, bc);
                    }
                    for (int k = 0; k < ndy; ++k) {
                        const float y = y1 + (float)k * 2 * dash;
                        float ye = fminf(y + dash, y0);
                        nk_stroke_line(cv, x0, y, x0, ye, HEM_UI_HAIRLINE_PX, bc);
                        nk_stroke_line(cv, x1, y, x1, ye, HEM_UI_HAIRLINE_PX, bc);
                    }
                    const struct nk_rect tl = nk_rect(x0 + S(HEM_UI_S1), y1 + S(HEM_UI_NUDGE),
                                                      text_width(f, "TF/SF"), f->height);
                    overlay_text(cv, f, tl.x, tl.y, "TF/SF", HEM_COL_WARN, 200);
                    labels[n_labels++] = tl;
                }
            }

            /* charged particles near the plane, under the markers */
            hem_particles_draw_slice(app, cv);

            /* sources (amber diamonds) and probes (green reticles) near the plane */
            SliceMarkers markers;
            slice_markers(app, cv, &markers);

            /* the corner label (DESIGN.md "One tool, not a bundle", rule B): the plane and the
             * field at the bottom left, over the timeline, as the 3D view's; nothing at the
             * view's top but its tabs. The navigation keys are in the command search and the
             * Keyboard shortcuts sheet, not over the view. */
            char pos[32], rng[48], l1[96], l2[96];
            hem_format_length(g->origin[app->w->view.axis] +
                                  app->w->view.index * d[app->w->view.axis],
                              pos, sizeof pos);
            hem_format_si(app->w->slice->display_range, unit_for(app->w->view.component), 3, 0, rng,
                          sizeof rng);
            snprintf(l1, sizeof l1, "%s plane  \xc2\xb7  %c = %s",
                     app->w->view.axis == 0 ? "YZ" : (app->w->view.axis == 1 ? "XZ" : "XY"),
                     "xyz"[app->w->view.axis], pos);
            snprintf(l2, sizeof l2, "%s  \xc2\xb7  \xc2\xb1%s  \xc2\xb7  Zoom %.2fx",
                     k_comp_items[app->w->view.component], rng, (double)app->w->zoom);
            {
                const float lh = f->height + S(HEM_UI_NUDGE);
                const float bottom = view_timeline_top(app) - S(HEM_UI_GAP);
                const float lx = v.x + S(HEM_UI_INSET), ly = bottom - 2 * lh;
                const float lw = fmaxf(text_width(f, l1), text_width(f, l2));
                labels[2] = nk_rect(lx, ly, lw, 2 * lh);
                if (ly > v.y + S(HEM_UI_INSET_Y) && lw <= v.w - 2 * S(HEM_UI_INSET)) {
                    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, l1,
                                    nk_rect(lx, ly, text_width(f, l1), f->height));
                    overlay_text(cv, f, lx, ly, l1, HEM_COL_TITLE, 255);
                    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, l2,
                                    nk_rect(lx, ly + lh, text_width(f, l2), f->height));
                    overlay_text(cv, f, lx, ly + lh, l2, HEM_COL_TEXT_DIM, 255);
                } else {
                    labels[2] = nk_rect(lx, ly, 0, 0);
                }
                /* the vertical length at the slice's top left; the words go where they would
                 * cover the corner label */
                const float vx = r.x + S(HEM_UI_S2), vy = r.y + S(HEM_UI_S1);
                labels[1] = nk_rect(vx, vy, text_width(f, v_label), f->height);
                if (rects_overlap(labels[1], labels[2])) {
                    labels[1] = nk_rect(vx, vy, 0, 0);
                } else {
                    overlay_text(cv, f, vx, vy, v_label, HEM_COL_TEXT_DIM, 255);
                }
                if (rects_overlap(labels[0], labels[1]) || rects_overlap(labels[0], labels[2])) {
                    labels[0] = nk_rect(labels[0].x, labels[0].y, 0, 0); /* not drawn */
                }
            }
            {
                /* the colour bar and its range under it (drawn below) */
                const float cw = S(HEM_UI_READOUT_W);
                /* (the whole timeline row's height: the bar is centred on it) */
                labels[3] =
                    nk_rect(v.x + v.w - cw - S(HEM_UI_INSET),
                            v.y + v.h - S(HEM_UI_INSET_Y) - S(HEM_UI_S10), cw, S(HEM_UI_S10));
            }
            app->w->slice_names = slice_marker_names(app, cv, f, &markers, labels, &n_labels);
            if (labels[0].w > 0.0f) { /* the caption where it clears the header (above) */
                overlay_text(cv, f, labels[0].x, labels[0].y, caption, HEM_COL_TEXT_DIM, 255);
            }
            app->w->slice_glyphs = markers.n_near;
            app->w->slice_dots = markers.n_dots;

            /* crosshair + readout */
            if (app->w->cursor_u >= 0) {
                const float mx = (float)app->w->mouse_x, my = (float)app->w->mouse_y;
                const struct nk_color ch = hem_nk(HEM_COL_ACCENT, HEM_A_CROSSHAIR);
                nk_stroke_line(cv, r.x, my, r.x + r.w, my, HEM_UI_HAIRLINE_PX, ch);
                nk_stroke_line(cv, mx, r.y, mx, r.y + r.h, HEM_UI_HAIRLINE_PX, ch);
                double pu = g->origin[ua] + app->w->cursor_u * d[ua];
                double pv = g->origin[va] + app->w->cursor_v * d[va];
                char su[32], sv[32];
                hem_format_length(pu, su, sizeof su);
                hem_format_length(pv, sv, sizeof sv);
                char sval[48];
                hem_format_si_signed(
                    app->w->slice->cursor_valid ? (double)app->w->slice->cursor_value : 0.0,
                    unit_for(app->w->view.component), 4, sval, sizeof sval);
                snprintf(buf, sizeof buf, "%c %s  %c %s  %s %s%s%s", "XYZ"[ua], su, "XYZ"[va], sv,
                         k_comp_items[app->w->view.component], sval,
                         markers.hover ? "  \xc2\xb7  " : "", markers.hover ? markers.hover : "");
                const float bw =
                    f->width(f->userdata, f->height, buf, (int)strlen(buf)) + S(HEM_UI_S3);
                const float bh = f->height + S(HEM_UI_S2);
                /* below right of the pointer, else below left, above right, above left: the
                 * first place wholly in the view that covers none of the view's labels (at
                 * 200 % the readout is wide enough to meet the axis length) */
                float bx = 0.0f, by = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    float tx = k & 1 ? mx - bw - S(HEM_UI_POINTER_GAP) : mx + S(HEM_UI_POINTER_GAP);
                    float ty = k & 2 ? my - bh - S(HEM_UI_POINTER_GAP) : my + S(HEM_UI_POINTER_GAP);
                    tx = fminf(fmaxf(tx, v.x + S(HEM_UI_S1)), v.x + v.w - bw - S(HEM_UI_S1));
                    ty = fminf(fmaxf(ty, v.y + S(HEM_UI_S1)), v.y + v.h - bh - S(HEM_UI_S1));
                    int clear = 1;
                    for (int j = 0; j < n_labels && clear; ++j) {
                        clear = !rects_overlap(nk_rect(tx, ty, bw, bh), labels[j]);
                    }
                    if (k == 0 || clear) {
                        bx = tx;
                        by = ty;
                    }
                    if (clear) {
                        break;
                    }
                }
                nk_fill_rect(cv, nk_rect(bx, by, bw, f->height + S(HEM_UI_S2)), 0,
                             hem_nk(HEM_COL_BG, HEM_A_READOUT));
                nk_stroke_rect(cv, nk_rect(bx, by, bw, f->height + S(HEM_UI_S2)), 0,
                               HEM_UI_HAIRLINE_PX, hem_nk(HEM_COL_ACCENT, HEM_A_READOUT_EDGE));
                overlay_text(cv, f, bx + S(HEM_UI_READOUT_PAD_X), by + S(HEM_UI_S1), buf,
                             HEM_COL_ACCENT, 255);
            }

            /* the colour bar bottom right, on its own chip above the playback bar's row */
            const float cbw = S(HEM_UI_COLOUR_BAR_W), cbh = S(HEM_UI_COLOUR_BAR_H);
            float cbx, cby;
            const struct nk_rect chip = view_colour_chip(app, NULL, &cbx, &cby);
            view_colour_chip_fill(app, cv, chip);
            colour_bar(app, cv, f, cbx, cby, cbw, cbh, app->w->slice->display_range);
            /* the particles' energy (or species) legend above the chip */
            hem_particles_draw_legend(app, cv, f, chip.y - S(HEM_UI_GAP));
        } else {
            overlay_text(cv, f, v.x + S(HEM_UI_INSET), v.y + S(HEM_UI_INSET_Y), "No scene loaded",
                         HEM_COL_TITLE, 255);
            overlay_text(cv, f, v.x + S(HEM_UI_INSET),
                         v.y + S(HEM_UI_INSET_Y + HEM_UI_S1) + f->height,
                         "Open a scene (File > Open), drop one on the window, or pick an example",
                         HEM_COL_TEXT_DIM, 255);
        }
    }
    nk_end(ctx);
    nk_style_pop_style_item(ctx);
}

/* 3D view: toolbar (top left) and a one-line hint (bottom left). */
/* The 3D view in words (WCAG 2.2 SC 1.1.1): the objects, the field and its slice, the
 * volume display and the camera. */
static void view3d_words(App *app, struct nk_rect area) {
    if (!hem_a11y_ui_on()) {
        return;
    }
    const HemView3D *v3 = &app->w->v3d;
    char d[320];
    size_t at = 0;
    if (!app->sim.has_scene) {
        hem_a11y_ui_image(app->w->nk, area, "3D view", "No scene loaded");
        return;
    }
    const HemScene *sc = &app->sim.scene;
    int hidden = 0;
    for (int i = 0; i < sc->n_shapes && i < v3->n_hidden; ++i) {
        hidden += v3->hidden && v3->hidden[i];
    }
    at += (size_t)snprintf(d + at, sizeof d - at, "%d object%s", sc->n_shapes,
                           sc->n_shapes == 1 ? "" : "s");
    for (int i = 0; i < sc->n_shapes && i < 6 && at < sizeof d - 1; ++i) {
        at += (size_t)snprintf(d + at, sizeof d - at, "%s%s", i ? ", " : ": ", sc->shapes[i].name);
        at = at < sizeof d ? at : sizeof d - 1;
    }
    if (sc->n_shapes > 6 && at < sizeof d - 1) {
        at += (size_t)snprintf(d + at, sizeof d - at, " and %d more", sc->n_shapes - 6);
        at = at < sizeof d ? at : sizeof d - 1;
    }
    if (hidden && at < sizeof d - 1) {
        at += (size_t)snprintf(d + at, sizeof d - at, " (%d hidden)", hidden);
        at = at < sizeof d ? at : sizeof d - 1;
    }
    if (app->sim.has_setup && v3->show_slice && at < sizeof d - 1) {
        const HemFdtdSetup *g = &app->sim.setup;
        const double cell[3] = {g->dx, g->dy, g->dz};
        const int ax = app->w->view.axis;
        char pos[32];
        hem_format_length(g->origin[ax] + app->w->view.index * cell[ax], pos, sizeof pos);
        at += (size_t)snprintf(d + at, sizeof d - at, ". Field %s on the slice %c = %s",
                               k_comp_items[app->w->view.component & 7], "xyz"[ax], pos);
        at = at < sizeof d ? at : sizeof d - 1;
    }
    if (app->prefs.volume.mode != HEM_VOLUME_OFF && at < sizeof d - 1) {
        static const char *const vm[4] = {"off", "a cloud", "isosurfaces",
                                          "a cloud and isosurfaces"};
        at += (size_t)snprintf(d + at, sizeof d - at, ", the field's volume as %s",
                               vm[app->prefs.volume.mode & 3]);
        at = at < sizeof d ? at : sizeof d - 1;
    }
    if (at < sizeof d - 1) {
        char dist[32];
        hem_format_length(v3->dist, dist, sizeof dist);
        snprintf(d + at, sizeof d - at,
                 ". %s, %s. Camera %s from the centre, turned %.0f degrees about the vertical "
                 "and %.0f degrees up%s.",
                 hem_cam3d_view_name(hem_view3d_view(v3)),
                 v3->ortho ? "orthographic" : "perspective", dist,
                 v3->yaw * 180.0 / 3.14159265358979, v3->pitch * 180.0 / 3.14159265358979,
                 v3->xray ? "; x-ray on" : "");
    }
    hem_a11y_ui_image(app->w->nk, area, "3D view", d);
}

/* The 3D volume colour bar's title: what the volume shows. */
static void volume_title(const App *app, char *title, size_t n) {
    const HemVolumeSettings *vs = &app->prefs.volume;
    const char *comp = k_comp_items[app->w->view.component & 7];
    const int db1 = (int)lroundf(fminf(vs->iso_db, 999.0f));
    const int db2 = (int)lroundf(fminf(vs->iso2_db, 999.0f));
    if (vs->mode == HEM_VOLUME_CLOUD) {
        snprintf(title, n, "Volume  \xc2\xb7  %s", comp);
    } else if (vs->two_levels) {
        snprintf(title, n, "%s  \xc2\xb7  \xe2\x88\x92%d / \xe2\x88\x92%d dB", comp, db1, db2);
    } else {
        snprintf(title, n, "%s  \xc2\xb7  isosurface \xe2\x88\x92%d dB", comp, db1);
    }
}

/* The timeline bar's top when it is shown in this view (timeline_bar places it), else the
 * bottom of the view's band: what the corner label and the navigation column stay above. */
static float view_timeline_top(App *app) {
    const float bottom = view_band_bottom(app);
    if (app->tl.count < 2 || !app->sim.has_setup) {
        return bottom;
    }
    return bottom - S(HEM_UI_TIMELINE_H);
}

/* A disc of radius r at (x, y), or only its rim `rim` wide, with a dark halo round it so it
 * keeps 3:1 against a bright field behind (WCAG 2.2 SC 1.4.11); drawn by the 3D view as part
 * of its picture, so it is an exact circle at any size (DESIGN.md, "3D view navigation"). */
static void gizmo_disc(HemView3D *v3, float x, float y, float r, float rim, unsigned fill,
                       float fill_a, unsigned edge, float scale) {
    const float h = HEM_UI_STROKE_HALO * scale;
    hem_view3d_mark_disc(v3, x, y, r + h, 0.0f, HEM_COL_GIZMO_INK, HEM_A_GIZMO_HALO / 255.0f);
    hem_view3d_mark_disc(v3, x, y, r, 0.0f, fill, fill_a);
    if (rim > 0.0f) {
        hem_view3d_mark_disc(v3, x, y, r, rim, edge, 1.0f);
    }
}

static void centred_label(struct nk_command_buffer *cv, const struct nk_user_font *f, float x,
                          float y, const char *t, struct nk_color c) {
    const int n = (int)strlen(t);
    const float w = f->width(f->userdata, f->height, t, n);
    nk_draw_text(cv, nk_rect(x - 0.5f * w, y - 0.5f * f->height, w + 2, f->height), t, n, f,
                 hem_nk(HEM_COL_NONE, 0), c);
}

/* The navigation gizmo (DESIGN.md, "3D view navigation"), drawn bare on the view: the three
 * axes from its centre to the filled +X, +Y, +Z circles with their letters, the hollow -X,
 * -Y, -Z circles, all turning with the camera, the nearer on top. A circle under the pointer
 * or the keyboard ring grows and names itself; a click looks from that side (from the other
 * side when the view is already there); a drag anywhere on the gizmo orbits. */
static void gizmo(App *app, struct nk_rect g) {
    struct nk_context *ctx = app->w->nk;
    HemView3D *v3 = &app->w->v3d;
    const float sc = app->w->scale;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_input *in = &ctx->input;
    HemCam3d cam;
    hem_view3d_camera(v3, &cam);
    const float rp = S(HEM_UI_GIZMO_R_POS), rn = S(HEM_UI_GIZMO_R_NEG),
                grow = S(HEM_UI_GIZMO_R_GROW);
    const float cx = g.x + 0.5f * g.w, cy = g.y + 0.5f * g.h;
    const float reach = fmaxf(0.5f * g.w - rp - grow, rp);
    HemGizmoEnd ends[6];
    hem_gizmo_layout(&cam, cx, cy, reach, ends);
    const float mx = in->mouse.pos.x, my = in->mouse.pos.y;
    const int over = nk_input_is_mouse_hovering_rect(in, g);
    const int hit = over ? hem_gizmo_hit(ends, rp, rn, mx, my) : -1;
    const int hot = hit >= 0 ? ends[hit].view : -1;

    /* the pointer: a press on the gizmo starts a drag that orbits once it moves; a release
     * that did not move, over the circle it pressed, is a click */
    if (over && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT)) {
        app->w->gizmo_drag = 1;
        app->w->gizmo_press = hot;
        app->w->gizmo_travel = 0.0;
    }
    int look = -1;
    if (app->w->gizmo_drag) {
        const float dx = in->mouse.delta.x, dy = in->mouse.delta.y;
        app->w->gizmo_travel += fabs((double)dx) + fabs((double)dy);
        if (app->w->gizmo_travel >= S(HEM_UI_DRAG_SLOP) && (dx != 0.0f || dy != 0.0f)) {
            hem_view3d_orbit(v3, dx / sc, dy / sc);
        }
        if (!nk_input_is_mouse_down(in, NK_BUTTON_LEFT)) {
            if (app->w->gizmo_travel < S(HEM_UI_DRAG_SLOP) && hot >= 0 &&
                hot == app->w->gizmo_press) {
                look = hot;
            }
            app->w->gizmo_drag = 0;
        }
    }

    /* the keyboard ring and screen readers: one control per circle in a fixed order (+X,
     * -X, +Y, -Y, +Z, -Z), whatever the depth order they are drawn in; registered after the
     * drawing below so the ring lies on top */
    int ring_on = -1;
    float pos_x[6], pos_y[6];
    for (int i = 0; i < 6; ++i) {
        pos_x[ends[i].view] = ends[i].x;
        pos_y[ends[i].view] = ends[i].y;
        app->w->gizmo_x[ends[i].view] = ends[i].x;
        app->w->gizmo_y[ends[i].view] = ends[i].y;
    }
    static const unsigned cols[3] = {HEM_COL_AXIS_X, HEM_COL_AXIS_Y, HEM_COL_AXIS_Z};
    static const char *const letters[3] = {"X", "Y", "Z"};
    static const char *const neg[3] = {"\xe2\x88\x92X", "\xe2\x88\x92Y", "\xe2\x88\x92Z"};
    const struct nk_user_font *f = ctx->style.font;
    hem_view3d_marks_clear(v3);
    hem_sketch_marks_3d(app); /* sketches on their planes, under the gizmo */
    if (app->w->gizmo_drag && app->w->gizmo_travel >= S(HEM_UI_DRAG_SLOP)) {
        /* while it is dragged, a faint disc shows the area that orbits */
        hem_view3d_mark_disc(v3, cx, cy, 0.5f * g.w, 0.0f, HEM_COL_TITLE,
                             HEM_A_GIZMO_HOVER / 255.0f);
    }
    const int focus_view = app->w->gizmo_ring;
    for (int i = 0; i < 6; ++i) {
        const HemGizmoEnd *e = &ends[i];
        const int ax = e->view / 2, minus = e->view & 1;
        const int lit = e->view == hot || e->view == focus_view;
        if (!minus) {
            /* the axis line to its positive end, under that end's circle, with a halo */
            hem_view3d_mark_line(v3, cx, cy, e->x, e->y,
                                 (HEM_UI_STROKE_GIZMO + 2 * HEM_UI_STROKE_HALO) * sc,
                                 HEM_COL_GIZMO_INK, HEM_A_GIZMO_HALO / 255.0f);
            hem_view3d_mark_line(v3, cx, cy, e->x, e->y, HEM_UI_STROKE_GIZMO * sc, cols[ax], 1.0f);
            const float r = rp + (lit ? grow : 0.0f);
            gizmo_disc(v3, e->x, e->y, r, 0.0f, cols[ax], 1.0f, cols[ax], sc);
            if (lit) { /* a white ring round the one under the pointer or the ring */
                hem_view3d_mark_disc(v3, e->x, e->y, r + grow, HEM_UI_STROKE_EMPH * sc,
                                     HEM_COL_TITLE, 1.0f);
            }
            /* the letter is text, drawn over every mark: left out where a nearer circle
             * covers this one */
            int covered = 0;
            for (int j = i + 1; j < 6 && !covered; ++j) {
                const float dx = ends[j].x - e->x, dy = ends[j].y - e->y;
                const float rj = (ends[j].view & 1) ? rn : rp;
                covered = dx * dx + dy * dy < (0.6f * rp + rj) * (0.6f * rp + rj);
            }
            if (!covered) {
                centred_label(cv, f, e->x, e->y, letters[ax], hem_nk(HEM_COL_GIZMO_INK, 255));
            }
        } else if (lit) {
            /* hollow until pointed at: then dark inside, with its name (-X) */
            const float r = rp + grow;
            gizmo_disc(v3, e->x, e->y, r, HEM_UI_STROKE_GIZMO_RIM * sc, HEM_COL_GIZMO_INK, 1.0f,
                       cols[ax], sc);
            hem_view3d_mark_disc(v3, e->x, e->y, r + grow, HEM_UI_STROKE_EMPH * sc, HEM_COL_TITLE,
                                 1.0f);
            centred_label(cv, f, e->x, e->y, neg[ax], hem_nk(HEM_COL_TITLE, 255));
        } else {
            gizmo_disc(v3, e->x, e->y, rn, HEM_UI_STROKE_GIZMO_RIM * sc, cols[ax],
                       HEM_A_GIZMO_HOLLOW / 255.0f, cols[ax], sc);
        }
    }
    app->w->gizmo_ring = -1;
    for (int view = 0; view < 6; ++view) {
        const float r = ((view & 1) ? rn : rp) + grow;
        const struct nk_rect b = nk_rect(pos_x[view] - r, pos_y[view] - r, 2 * r, 2 * r);
        char name[64], tip[64];
        snprintf(name, sizeof name, "Look from %s (%s)", hem_cam3d_axis_words(view),
                 hem_cam3d_side_word(view));
        snprintf(tip, sizeof tip, "Look from %s%c (%s)", (view & 1) ? "\xe2\x88\x92" : "+",
                 "XYZ"[view / 2], hem_cam3d_side_word(view));
        const int keyed = hem_ui_focus_widget(ctx, b, r, sc);
        const HemUiFocus *ring = NULL;
        int idx = 0, foc = 0;
        hem_ui_focus_last(&ring, &idx, &foc);
        if (foc) {
            ring_on = view;
        }
        HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_BUTTON, name, b);
        int pressed = 0;
        if (ak) {
            ak->actions |= HEM_A11Y_ACT_CLICK;
            pressed = hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
        }
        if (keyed || pressed) {
            look = view;
        }
        if (view == hot && !app->w->gizmo_drag) {
            nk_tooltip(ctx, tip);
        }
    }
    app->w->gizmo_ring = ring_on;
    if (look >= 0) {
        hem_view3d_look_from(v3, look);
    }
}

/* The column under the gizmo: Perspective / Orthographic, Frame all, Frame selected, then
 * X-ray, Slice and Volume, as icon buttons on one glass panel. One column of 40 px buttons
 * where it fits above the bottom band, smaller buttons (28 px, never under 24) in a shorter
 * view, else two columns of three. */
static void nav_column(App *app, struct nk_rect g, float limit) {
    struct nk_context *ctx = app->w->nk;
    HemView3D *v3 = &app->w->v3d;
    const float sc = app->w->scale;
    const float pad = S(HEM_UI_NAV_PAD), div = fmaxf(S(HEM_UI_NAV_DIVIDER), 1.0f);
    const float top = g.y + g.h + S(HEM_UI_GAP);
    const float room = limit - top;
    float btn = S(HEM_UI_NAV_BTN);
    int cols = 1;
    const float one_h_min = 6 * S(HEM_UI_NAV_BTN_MIN) + 8 * pad + div;
    if (6 * btn + 8 * pad + div > room) {
        btn = fmaxf(S(HEM_UI_NAV_BTN_MIN), (room - 8 * pad - div) / 6.0f);
        if (one_h_min > room) {
            cols = 2;
            btn = fminf(S(HEM_UI_NAV_BTN), fmaxf(S(HEM_UI_NAV_BTN_MIN), (room - 4 * pad) / 3.0f));
        }
    }
    const float w = cols == 1 ? btn + 2 * pad : 2 * btn + 4 * pad + div;
    const float h = cols == 1 ? 6 * btn + 8 * pad + div : 3 * btn + 4 * pad;
    const struct nk_rect r = nk_rect(g.x + 0.5f * g.w - 0.5f * w, top, w, h);
    app->w->r_toolbar = (HemRect){r.x, r.y, r.w, r.h};
    struct nk_rect vol_b = {0, 0, 0, 0};
    if (nk_begin(ctx, "view3dnav", r, NK_WINDOW_NO_SCROLLBAR)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        /* a panel over the view: glass, no shadow (DESIGN.md, "Glass") */
        hem_ui_glass(cv, r, hem_theme_radius(HEM_UI_R_MD) * sc, 0);
        hem_ui_glass_text(1);
        struct nk_rect b[6];
        for (int k = 0; k < 6; ++k) {
            const int group = k / 3, i = k % 3;
            if (cols == 1) {
                b[k] = nk_rect(r.x + pad,
                               r.y + pad + (float)k * (btn + pad) + (float)group * (2 * pad + div),
                               btn, btn);
            } else {
                b[k] = nk_rect(r.x + pad + (float)group * (btn + 2 * pad + div),
                               r.y + pad + (float)i * (btn + pad), btn, btn);
            }
        }
        /* the line between the camera's group and the display's */
        const struct nk_color line = hem_nk(HEM_COL_PRESSED, 255);
        if (cols == 1) {
            const float y = b[3].y - pad - div;
            nk_fill_rect(cv, nk_rect(r.x + pad, y, btn, div), 0, line);
        } else {
            const float x = b[3].x - pad - div;
            nk_fill_rect(cv, nk_rect(x, r.y + pad, div, h - 2 * pad), 0, line);
        }
        const int ortho = v3->ortho;
        if (hem_ui_nav_button(
                ctx, b[0], ortho ? HEM_ICON_ORTHO : HEM_ICON_CUBE,
                ortho ? "Perspective (now orthographic)" : "Orthographic (now perspective)",
                ortho ? "Perspective (Alt+5)" : "Orthographic (Alt+5)", -1, ortho, sc)) {
            hem_app_set_projection(app, !ortho);
        }
        if (hem_ui_nav_button(ctx, b[1], HEM_ICON_FRAME_ALL, "Frame all", "Frame all (Home)", -1, 0,
                              sc)) {
            hem_app_frame3d(app, 0);
        }
        if (hem_ui_nav_button(ctx, b[2], HEM_ICON_FRAME_SEL, "Frame selected",
                              "Frame selected (Shift+F)", -1, 0, sc)) {
            hem_app_frame3d(app, 1);
        }
        if (hem_ui_nav_button(ctx, b[3], HEM_ICON_XRAY, "X-ray", "X-ray: see through objects",
                              v3->xray, 0, sc)) {
            v3->xray = !v3->xray;
        }
        if (hem_ui_nav_button(ctx, b[4], HEM_ICON_SLICE, "Slice", "The field slice in 3D",
                              v3->show_slice, 0, sc)) {
            v3->show_slice = !v3->show_slice;
        }
        static const char *const vnames[4] = {"Volume (now off)", "Volume (now cloud)",
                                              "Volume (now isosurfaces)",
                                              "Volume (now cloud and isosurfaces)"};
        const int m = app->prefs.volume.mode & 3;
        vol_b = b[5];
        if (hem_ui_nav_button(ctx, b[5], HEM_ICON_VOLUME, vnames[m],
                              "Volume: off, cloud, isosurfaces (B cycles)", -1, m != 0, sc)) {
            app->w->vol_menu_open = !app->w->vol_menu_open;
        }
        hem_ui_glass_text(0);
    }
    nk_end(ctx);
    if (app->w->vol_menu_open && vol_b.w > 0.0f) {
        /* the Volume choices: a glass popover left of the button, inside the view; ordinary
         * buttons, so Tab and screen readers reach them in order */
        const HemRect v = app->w->r_view;
        const float gap = S(HEM_UI_GAP), row = S(HEM_UI_LIST_ROW);
        const float mw = S(HEM_UI_VOLUME_MENU_W), mh = 4 * row + 5 * gap;
        const float mx = fmaxf(v.x + S(HEM_UI_INSET), r.x - gap - mw);
        const float my = fminf(vol_b.y, view_timeline_top(app) - S(HEM_UI_GAP) - mh);
        const struct nk_rect mr = nk_rect(mx, fmaxf(my, v.y), mw, mh);
        static const char *const items[4] = {"Off", "Cloud", "Isosurfaces", "Cloud + isosurfaces"};
        int pick = -1;
        nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(gap, gap));
        if (nk_begin(ctx, "view3dvolume", mr, NK_WINDOW_NO_SCROLLBAR)) {
            hem_ui_glass(nk_window_get_canvas(ctx), mr, hem_theme_radius(HEM_UI_R_MD) * sc,
                         HEM_GLASS_SHADOW);
            hem_ui_glass_text(1);
            nk_layout_row_dynamic(ctx, row, 1);
            const int cur = app->prefs.volume.mode & 3;
            for (int i = 0; i < 4; ++i) {
                if (hem_ui_button(ctx, items[i], HEM_ICON_NONE,
                                  i == cur ? HEM_BTN_PRIMARY : HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                                  sc)) {
                    pick = i;
                }
            }
            hem_ui_glass_text(0);
        }
        nk_end(ctx);
        nk_style_pop_vec2(ctx);
        const struct nk_input *in = &ctx->input;
        if (pick >= 0 && pick != (app->prefs.volume.mode & 3)) {
            app->prefs.volume.mode = pick;
            hem_prefs_save(&app->prefs);
        }
        if (pick >= 0 || (nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT) &&
                          !nk_input_is_mouse_hovering_rect(in, mr) &&
                          !nk_input_is_mouse_hovering_rect(in, vol_b))) {
            app->w->vol_menu_open = 0; /* closes on a pick or a click elsewhere */
        }
    }
}

/* Bottom left of the 3D view: which view it is and how it is projected ("Top ·
 * Orthographic", "User view · Perspective"), and the ground grid's spacing under it. */
static void view3d_corner_label(App *app) {
    struct nk_context *ctx = app->w->nk;
    const HemRect v = app->w->r_view;
    const HemView3D *v3 = &app->w->v3d;
    const struct nk_user_font *f = ctx->style.font;
    char l1[64], l2[48] = "";
    snprintf(l1, sizeof l1, "%s  \xc2\xb7  %s", hem_cam3d_view_name(hem_view3d_view(v3)),
             v3->ortho ? "Orthographic" : "Perspective");
    if (v3->grid && v3->grid_spacing > 0.0) {
        char sp[32];
        hem_format_si(v3->grid_spacing, "m", 3, 1, sp, sizeof sp);
        snprintf(l2, sizeof l2, "Grid %s", sp);
    }
    const float lh = f->height + S(HEM_UI_NUDGE);
    const float bottom = view_timeline_top(app) - S(HEM_UI_GAP);
    const float y = bottom - (l2[0] ? 2 * lh : lh);
    const float x = v.x + S(HEM_UI_INSET);
    const float w = fmaxf(text_width(f, l1), text_width(f, l2)) + S(HEM_UI_S2);
    if (y < v.y + S(HEM_UI_INSET_Y) || w > v.w - 2 * S(HEM_UI_INSET)) {
        return;
    }
    const struct nk_rect r = nk_rect(x, y, w, bottom - y);
    if (nk_begin(ctx, "view3dlabel", r,
                 NK_WINDOW_BACKGROUND | NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, l1, nk_rect(x, y, text_width(f, l1), f->height));
        overlay_text(cv, f, x, y, l1, HEM_COL_TITLE, 255);
        if (l2[0]) {
            hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, l2,
                            nk_rect(x, y + lh, text_width(f, l2), f->height));
            overlay_text(cv, f, x, y + lh, l2, HEM_COL_TEXT_DIM, 255);
        }
    }
    nk_end(ctx);
}

static void view3d_overlay(App *app) {
    struct nk_context *ctx = app->w->nk;
    const HemRect v = app->w->r_view;
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    /* the top-right corner (DESIGN.md, "3D view navigation"): the gizmo as large as the room
     * right of the view tabs allows (132 px at most, the tabs keep room for its smallest),
     * the column of view buttons under it, kept above the bottom band */
    const HemRect tabs = hem_results_tabs_rect(app);
    const float right = v.x + v.w - S(HEM_UI_INSET);
    const float free_w = right - (tabs.x + tabs.w + S(HEM_UI_GAP));
    const float gs = fminf(S(HEM_UI_GIZMO), fmaxf(free_w, S(HEM_UI_GIZMO_MIN)));
    const struct nk_rect g = nk_rect(right - gs, v.y + S(HEM_UI_INSET_Y), gs, gs);
    app->w->r_gizmo = (HemRect){g.x, g.y, g.w, g.h};
    if (nk_begin(ctx, "view3dgizmo", g, NK_WINDOW_NO_SCROLLBAR)) {
        hem_a11y_ui_name_next(ctx, "View direction");
        gizmo(app, g);
        view3d_words(app, nkr(v));
    }
    nk_end(ctx);
    /* the column stays above the timeline and the volume's colour bar with its title */
    float limit = view_timeline_top(app);
    if (app->prefs.volume.mode != HEM_VOLUME_OFF && app->volume.valid) {
        char title[96];
        volume_title(app, title, sizeof title);
        limit = fminf(limit, view_colour_chip(app, title, NULL, NULL).y);
    }
    nav_column(app, g, limit - S(HEM_UI_GAP));
    view3d_corner_label(app);
    if (app->prefs.volume.mode != HEM_VOLUME_OFF && app->volume.valid) {
        /* the volume's colour bar and range, bottom right like the slice view's */
        if (nk_begin(ctx, "view3dlegend", nkr(v),
                     NK_WINDOW_BACKGROUND | NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT)) {
            struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
            const struct nk_user_font *f = ctx->style.font;
            const float cbw = S(HEM_UI_COLOUR_BAR_W), cbh = S(HEM_UI_COLOUR_BAR_H);
            char title[96];
            volume_title(app, title, sizeof title);
            float cbx, cby;
            const struct nk_rect chip = view_colour_chip(app, title, &cbx, &cby);
            view_colour_chip_fill(app, cv, chip);
            colour_bar(app, cv, f, cbx, cby, cbw, cbh, app->volume.display_range);
            /* the title over the colour bar, right-aligned to it, on the same chip */
            const float tw = text_width(f, title);
            overlay_text(cv, f, cbx + cbw - tw, cby - S(HEM_UI_S1) - f->height, title,
                         HEM_COL_TEXT_DIM, 255);
        }
        nk_end(ctx);
    }
    if (!app->sim.has_scene) {
        if (nk_begin(ctx, "view3dempty", nkr(v),
                     NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT | NK_WINDOW_BACKGROUND)) {
            hem_ui_state(ctx, nkr(v), HEM_UI_STATE_EMPTY, "No scene loaded",
                         "Open a scene (File > Open), drop one on the window, or pick an example");
        }
        nk_end(ctx);
    }
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}

/* Tour caption: a card centred near the bottom of the viewport, fading in on change. */
static void tour_caption(App *app) {
    const HemTour *t = &app->tour;
    if (!t->active || !t->title[0]) {
        return;
    }
    struct nk_context *ctx = app->w->nk;
    const HemRect v = app->w->r_view;
    const struct nk_user_font *tf = &app->w->ui.font_display->handle;
    const struct nk_user_font *f = &app->w->ui.font_lead->handle;
    const float pad = S(HEM_UI_S6);
    const float tw = tf->width(tf->userdata, tf->height, t->title, (int)strlen(t->title));
    const float sw = f->width(f->userdata, f->height, t->sub, (int)strlen(t->sub));
    const float w = fminf(v.w - 2 * S(HEM_UI_S6), fmaxf(tw, sw) + 2 * pad + S(HEM_UI_CAPTION_GAP));
    const float h = tf->height + f->height + S(HEM_UI_CAPTION_EXTRA_H);
    const struct nk_rect r =
        nk_rect(v.x + (v.w - w) * 0.5f, v.y + v.h - h - S(HEM_UI_CAPTION_BOTTOM), w, h);
    float a = (float)(t->t_caption / 0.35);
    a = a > 1.0f ? 1.0f : a;
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    if (nk_begin(ctx, "caption", r, NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        nk_fill_rect(cv, r, hem_theme_radius(HEM_UI_R_MD),
                     hem_nk(HEM_COL_PANEL, (nk_byte)(238 * a)));
        nk_fill_rect(cv, nk_rect(r.x, r.y + S(HEM_UI_S4), S(HEM_UI_S1), h - S(HEM_UI_S8)), 0,
                     hem_nk(HEM_COL_ACCENT, (nk_byte)(255 * a)));
        nk_draw_text(
            cv,
            nk_rect(r.x + pad + S(HEM_UI_CAPTION_GAP), r.y + S(HEM_UI_S4), w - 2 * pad, tf->height),
            t->title, (int)strlen(t->title), tf, hem_nk(HEM_COL_NONE, 0),
            hem_nk(HEM_COL_TITLE, (nk_byte)(255 * a)));
        nk_draw_text(cv,
                     nk_rect(r.x + pad + S(HEM_UI_CAPTION_GAP),
                             r.y + S(HEM_UI_CAPTION_SUB_Y) + tf->height, w - 2 * pad, f->height),
                     t->sub, (int)strlen(t->sub), f, hem_nk(HEM_COL_NONE, 0),
                     hem_nk(HEM_COL_TEXT, (nk_byte)(255 * a)));
    }
    nk_end(ctx);
    nk_style_pop_style_item(ctx);
}

const char *hem_confirm_question(const App *app) {
    switch (app->confirm_kind) {
    case HEM_CONFIRM_RESET:
        return "discard the run?";
    case HEM_CONFIRM_RECOVER:
        return "recover unsaved work?";
    case HEM_CONFIRM_MESHES:
        return "load mesh files from outside the document's folder?";
    default:
        return "save changes?";
    }
}

/* `path` cut from the front to fit `width`, so the file's name stays: "…/models/part.stl". */
static void fit_path_tail(const struct nk_user_font *f, const char *path, char *out, size_t size,
                          float width) {
    snprintf(out, size, "%s", path);
    const size_t len = strlen(path);
    if (f->width(f->userdata, f->height, path, (int)len) <= width) {
        return;
    }
    static const char k_dots[] = "\xe2\x80\xa6"; /* U+2026 */
    for (size_t cut = 1; cut < len; ++cut) {
        const char *tail = path + cut;
        if (((unsigned char)*tail & 0xC0u) == 0x80u) { /* token-lint: ok: UTF-8 bit mask */
            continue;                                  /* not the start of a character */
        }
        snprintf(out, size, "%s%s", k_dots, tail);
        if (f->width(f->userdata, f->height, out, (int)strlen(out)) <= width) {
            return;
        }
    }
}

/* "Load mesh files from outside?": the document names mesh files outside its own folder
 * (scene/mesh_gate.h). Don't load is the default (Esc and Enter), Load once the other answer;
 * each file is named by its resolved path (the end of it when long, the whole in the
 * accessibility tree). */
static void mesh_dialog(App *app, struct nk_context *ctx, const struct nk_rect full) {
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *tf =
        hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
    const struct nk_user_font *f = ctx->style.font;
    const HemMeshGate *g = &app->mesh_gate;
    const int shown = g->n_listed < HEM_UI_DIALOG_PATHS_MAX ? g->n_listed : HEM_UI_DIALOG_PATHS_MAX;
    const int more = g->n_outside - shown;
    const float pad = S(HEM_UI_SHEET_PAD), line = f->height + S(HEM_UI_S1);
    float w = S(HEM_UI_DIALOG_W_PATHS);
    if (w > full.w - 2 * S(HEM_UI_S4)) {
        w = full.w - 2 * S(HEM_UI_S4); /* the window less 16 px a side */
    }
    const int lines = 1 + shown + (more > 0) + 1; /* what, the files, "and N more", the risk */
    const float h = pad + tf->height + S(HEM_UI_S4) + (float)lines * line + S(HEM_UI_S4) +
                    S(HEM_UI_DIALOG_BTN_H) + pad;
    const struct nk_rect card = nk_rect((full.w - w) * 0.5f, (full.h - h) * 0.45f, w, h);
    hem_ui_glass(cv, card, hem_theme_radius(HEM_UI_R_LG) * app->w->scale, HEM_GLASS_SHADOW);
    hem_ui_glass_text(1);
    hem_ui_audit_overlay(card, HEM_UI_OVERLAY_MODAL);
    static const char k_title[] = "Load mesh files from outside the folder?";
    hem_a11y_ui_pane(ctx, HEM_A11Y_DIALOG, k_title);
    const float tw = w - 2 * pad;
    float y = card.y + pad;
    nk_draw_text(cv, nk_rect(card.x + pad, y, tw, tf->height), k_title, (int)strlen(k_title), tf,
                 hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
    y += tf->height + S(HEM_UI_S4);
    const char *name = app->mesh_doc;
    for (const char *p = app->mesh_doc; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            name = p + 1;
        }
    }
    char text[1400];
    snprintf(text, sizeof text, "%.200s names %d mesh file%s outside its own folder:",
             name[0] ? name : "This document", g->n_outside, g->n_outside == 1 ? "" : "s");
    char cut[1400];
    fit_path_tail(f, text, cut, sizeof cut, tw);
    nk_draw_text(cv, nk_rect(card.x + pad, y, tw, f->height), cut, (int)strlen(cut), f,
                 hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TEXT, 255));
    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, text, card);
    y += line;
    for (int i = 0; i < shown; ++i) {
        fit_path_tail(f, g->outside[i], cut, sizeof cut, tw - S(HEM_UI_S4));
        nk_draw_text(cv, nk_rect(card.x + pad + S(HEM_UI_S4), y, tw - S(HEM_UI_S4), f->height), cut,
                     (int)strlen(cut), f, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TEXT, 255));
        hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, g->outside[i], card);
        y += line;
    }
    if (more > 0) {
        snprintf(text, sizeof text, "and %d more (the log lists them)", more);
        nk_draw_text(cv, nk_rect(card.x + pad + S(HEM_UI_S4), y, tw - S(HEM_UI_S4), f->height),
                     text, (int)strlen(text), f, hem_nk(HEM_COL_NONE, 0),
                     hem_nk(HEM_COL_TEXT_DIM, 255));
        hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, text, card);
        y += line;
    }
    static const char k_risk[] =
        "Load them only if you trust it: a saved project keeps copies of them.";
    fit_path_tail(f, k_risk, cut, sizeof cut, tw);
    nk_draw_text(cv, nk_rect(card.x + pad, y, tw, f->height), cut, (int)strlen(cut), f,
                 hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TEXT_DIM, 255));
    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, k_risk, card);
    /* Don't load (primary: the default, as Esc and Enter) and Load once */
    nk_layout_space_begin(ctx, NK_STATIC, full.h, 2);
    const float bh = S(HEM_UI_DIALOG_BTN_H), by = card.y + h - pad - bh;
    const float bw = S(HEM_UI_DIALOG_BTN_W_WIDE);
    float bx = card.x + w - S(HEM_UI_S6) - bw;
    nk_layout_space_push(ctx, nk_rect(bx, by, bw, bh));
    if (hem_ui_button(ctx, "Don't load", HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        app->confirm_choice = 3;
    }
    bx -= S(HEM_UI_S2) + bw;
    nk_layout_space_push(ctx, nk_rect(bx, by, bw, bh));
    if (hem_ui_button(ctx, "Load once", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        app->confirm_choice = 1;
    }
    nk_layout_space_end(ctx);
    hem_ui_glass_text(0);
}

/* "Save changes?" over a dimmed window. Answers go to app->confirm_choice. */
void hem_confirm_dialog(App *app) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_rect full = nk_rect(0, 0, (float)app->w->fb_w, (float)app->w->fb_h);
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    if (nk_begin(ctx, "confirm", full, NK_WINDOW_NO_SCROLLBAR)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        nk_fill_rect(cv, full, 0, hem_nk(HEM_COL_SCRIM, HEM_A_SCRIM));
        if (app->confirm_kind == HEM_CONFIRM_MESHES) {
            mesh_dialog(app, ctx, full);
        } else {
            const float w = S(HEM_UI_DIALOG_W), h = S(HEM_UI_DIALOG_H);
            const struct nk_rect card = nk_rect((full.w - w) * 0.5f, (full.h - h) * 0.45f, w, h);
            hem_ui_glass(cv, card, hem_theme_radius(HEM_UI_R_LG) * app->w->scale, HEM_GLASS_SHADOW);
            hem_ui_glass_text(1);
            hem_ui_audit_overlay(card, HEM_UI_OVERLAY_MODAL);
            hem_a11y_ui_pane(ctx, HEM_A11Y_DIALOG, NULL);
            const char *name = app->current_path;
            for (const char *p = app->current_path; *p; ++p) {
                if (*p == '/' || *p == '\\') {
                    name = p + 1;
                }
            }
            const int reset = app->confirm_kind == HEM_CONFIRM_RESET;
            const int recover = app->confirm_kind == HEM_CONFIRM_RECOVER;
            char title[160];
            if (recover) {
                snprintf(title, sizeof title, "Recover unsaved work?");
            } else if (reset) {
                snprintf(title, sizeof title, "Discard the run at step %u?",
                         hem_sim_step_index(&app->sim));
            } else if (name[0]) {
                snprintf(title, sizeof title, "Save changes to %.100s?", name);
            } else {
                snprintf(title, sizeof title, "Save changes to this scene?");
            }
            const struct nk_user_font *tf =
                hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
            const struct nk_user_font *f = ctx->style.font;
            nk_draw_text(cv,
                         nk_rect(card.x + S(HEM_UI_SHEET_PAD), card.y + S(HEM_UI_SHEET_PAD),
                                 w - 2 * S(HEM_UI_SHEET_PAD), tf->height),
                         title, (int)strlen(title), tf, hem_nk(HEM_COL_NONE, 0),
                         hem_nk(HEM_COL_TITLE, 255));
            const char *body = recover  ? "HEM closed before your last changes were saved."
                               : !reset ? "Your edits are lost if you don't save them."
                               : app->scene_dirty
                                   ? "Edits are applied; the fields restart from zero."
                                   : "Fields, probe traces and recording restart from zero.";
            nk_draw_text(cv,
                         nk_rect(card.x + S(HEM_UI_SHEET_PAD), card.y + S(HEM_UI_DIALOG_BODY_Y),
                                 w - 2 * S(HEM_UI_SHEET_PAD), f->height),
                         body, (int)strlen(body), f, hem_nk(HEM_COL_NONE, 0),
                         hem_nk(HEM_COL_TEXT_DIM, 255));
            hem_a11y_ui_pane(ctx, HEM_A11Y_DIALOG, title);
            hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, body, card);
            nk_layout_space_begin(ctx, NK_STATIC, full.h, 3);
            const float bh = S(HEM_UI_DIALOG_BTN_H), by = card.y + h - S(HEM_UI_SHEET_PAD) - bh;
            float bx = card.x + w - S(HEM_UI_S6);
            const float bw[3] = {S(HEM_UI_DIALOG_BTN_W), S(HEM_UI_DIALOG_BTN_W_WIDE),
                                 S(HEM_UI_DIALOG_BTN_W)};
            if (recover) { /* Recover (primary), Discard (danger) and Not now */
                bx -= bw[0];
                nk_layout_space_push(ctx, nk_rect(bx, by, bw[0], bh));
                if (hem_ui_button(ctx, "Recover", HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                                  app->w->scale)) {
                    app->confirm_choice = 1;
                }
                bx -= S(HEM_UI_S2) + bw[1];
                nk_layout_space_push(ctx, nk_rect(bx, by, bw[1], bh));
                if (hem_ui_button(ctx, "Discard", HEM_ICON_NONE, HEM_BTN_DANGER, HEM_COL_ACCENT,
                                  app->w->scale)) {
                    app->confirm_choice = 2;
                }
            } else if (reset) { /* Discard (danger) and Cancel */
                bx -= bw[1];
                nk_layout_space_push(ctx, nk_rect(bx, by, bw[1], bh));
                const char *go = app->pending == HEM_PENDING_RESET  ? "Reset"
                                 : app->pending == HEM_PENDING_STEP ? "Apply"
                                                                    : "Run again";
                if (hem_ui_button(ctx, go, HEM_ICON_NONE, HEM_BTN_DANGER, HEM_COL_ACCENT,
                                  app->w->scale)) {
                    app->confirm_choice = 2;
                }
            } else {
                bx -= bw[0];
                nk_layout_space_push(ctx, nk_rect(bx, by, bw[0], bh));
                if (hem_ui_button(ctx, "Save", HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                                  app->w->scale)) {
                    app->confirm_choice = 1;
                }
                bx -= S(HEM_UI_S2) + bw[1];
                nk_layout_space_push(ctx, nk_rect(bx, by, bw[1], bh));
                if (hem_ui_button(ctx, "Don't save", HEM_ICON_NONE, HEM_BTN_DANGER, HEM_COL_ACCENT,
                                  app->w->scale)) {
                    app->confirm_choice = 2;
                }
            }
            bx -= S(HEM_UI_S2) + bw[2];
            nk_layout_space_push(ctx, nk_rect(bx, by, bw[2], bh));
            if (hem_ui_button(ctx, recover ? "Not now" : "Cancel", HEM_ICON_NONE, HEM_BTN_SECONDARY,
                              HEM_COL_ACCENT, app->w->scale)) {
                app->confirm_choice = 3;
            }
            nk_layout_space_end(ctx);
        }
    }
    hem_ui_glass_text(0);
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}

/* The bar's Loop and markers button opens the timeline's context menu on the frame after its
 * click, so the release that pressed it can't also pick the menu item under the pointer. */
static struct {
    const void *win; /* the window whose button was pressed, or NULL */
    float x, y;
    int keyboard;
} g_tl_menu;

/* Timeline under the field view: play the recorded frames, scrub, or go back to live. */
#define HEM_TL_ROW_WIDGETS 16 /* the timeline row's widgets at most, with room to spare */

static void timeline_bar(App *app) {
    HemTimeline *tl = &app->tl;
    HemSim *sim = &app->sim;
    if (g_tl_menu.win == (const void *)app->w) {
        g_tl_menu.win = NULL;
        hem_menu_context_open(app, HEM_CTX_TIMELINE, g_tl_menu.x, g_tl_menu.y, g_tl_menu.keyboard);
    }
    /* shown whenever there is a recording, in the slice and the 3D view; on another plane
     * than the recorded one it stays usable (probes, charts and particles follow it) and offers
     * to go back to that plane */
    if (tl->count < 2 || !sim->has_setup) {
        return;
    }
    const int off_plane = hem_app_off_recorded_plane(app);
    struct nk_context *ctx = app->w->nk;
    const HemRect v = app->w->r_view;
    const float h = S(HEM_UI_S10);
    /* the view's bottom band, its whole width (view_band_bottom); the colour bar sits on its
     * own chip above it. compute_layout keeps the slice clear of both. */
    const struct nk_user_font *f = ctx->style.font;
    const float bottom = view_band_bottom(app);
    const float right = S(HEM_UI_INSET), y = bottom - h;
    const struct nk_rect r = nk_rect(v.x + S(HEM_UI_INSET), y, v.w - S(HEM_UI_INSET) - right, h);
    if (r.w < S(HEM_UI_TIMELINE_ROW_MIN_W)) {
        return;
    }
    app->w->r_timeline = (HemRect){r.x, r.y, r.w, r.h}; /* scrolling over it scrubs */
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    if (nk_begin(ctx, "timeline", r, NK_WINDOW_NO_SCROLLBAR)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        /* a panel over the viewport: glass (DESIGN.md, "Glass") */
        hem_ui_glass(cv, r, hem_theme_radius(HEM_UI_R_MD) * app->w->scale, 0);
        hem_ui_glass_text(1);
        /* one row on the 4 px grid, everything centred on it (DESIGN.md, "Timeline"): previous
         * frame, Play / Pause (the one white primary), next frame | scrubber | Go to and its
         * step field, the time, Speed | Live; 8 px within a group, 16 px between groups. The
         * readouts are fixed widths of the monospace digits, so they don't jitter. A narrow row
         * drops Speed, then Go to, then the time, before anything would overlap */
        const struct nk_user_font *m = hem_theme_font_mono() ? hem_theme_font_mono() : f;
        char probe[32], tmax[32];
        snprintf(probe, sizeof probe, "%u", sim->setup.steps);
        for (char *c = probe; *c; ++c) {
            *c = '8';
        }
        hem_format_time(sim->setup.steps * sim->setup.dt, tmax, sizeof tmax);
        const float pad = S(HEM_UI_S2), group = S(HEM_UI_S4), within = S(HEM_UI_S2);
        const float btn = S(HEM_UI_TIMELINE_BTN), live_w = S(HEM_UI_TIMELINE_LIVE_W);
        const float nav_w = 3 * btn + 2 * within;
        const float goto_lw = text_width(f, "Go to") + S(HEM_UI_NUDGE);
        const float goto_w = goto_lw + within + text_width(m, probe) + S(HEM_UI_S6);
        const float time_w = text_width(m, tmax) + S(HEM_UI_NUDGE);
        const float speed_lw = text_width(f, "Speed") + S(HEM_UI_NUDGE);
        const float speed_w = speed_lw + within + S(HEM_UI_TIMELINE_SPEED_W);
        /* after Live, past a divider: focus on the working area (and back) */
        const float fs_w = group + S(HEM_UI_NAV_DIVIDER) + group + btn;
        const float inner = r.w - 2 * pad - fs_w;
        const float least_scrub = S(HEM_UI_TIMELINE_SCRUB_MIN);
        const float plane_w = text_width(f, "Recorded plane") + S(HEM_UI_S6);
        int show_speed = 1, show_goto = 1, show_time = 1;
        /* the Loop and markers button sits right of the scrubber, 8 px from it */
        float used = nav_w + group + btn + within + group + goto_w + within + time_w + within +
                     speed_w + within + live_w + (off_plane ? plane_w + within : 0.0f);
        if (inner - used < least_scrub) {
            show_speed = 0;
            used -= speed_w + within;
        }
        if (inner - used < least_scrub) {
            show_goto = 0;
            used -= goto_w + within;
        }
        if (inner - used < least_scrub) {
            show_time = 0;
            used -= time_w + within;
        }
        const float scrub_w = inner - used;
        const float row_h = S(HEM_UI_TIMELINE_ROW_H);
        const float cy = (h - row_h) * 0.5f; /* row offset inside the window */
        /* room for every widget the row can hold (13 with Recorded plane: Nuklear puts one
         * past the count on a row of its own, under the bar, where it is never seen) */
        nk_layout_space_begin(ctx, NK_STATIC, h, HEM_TL_ROW_WIDGETS);
        float x = pad;
        const int at = tl->reviewing ? tl->cursor : tl->count - 1;
        nk_layout_space_push(ctx, nk_rect(x, cy, btn, row_h));
        if (hem_ui_icon_button(ctx, HEM_ICON_STEP_BACK, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                               "Previous frame (Left, J)", app->w->scale)) {
            tl->playing = 0;
            hem_timeline_seek(tl, at - 1);
        }
        x += btn + within;
        nk_layout_space_push(ctx, nk_rect(x, cy, btn, row_h));
        const int playing = tl->playing && tl->reviewing;
        if (hem_ui_icon_button(
                ctx, playing ? HEM_ICON_PAUSE : HEM_ICON_PLAY, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                playing ? "Pause playback (K)" : "Play the recording (L)", app->w->scale)) {
            if (playing) {
                tl->playing = 0;
            } else {
                hem_timeline_play(tl); /* within the loop when one is set */
            }
        }
        x += btn + within;
        nk_layout_space_push(ctx, nk_rect(x, cy, btn, row_h));
        if (hem_ui_icon_button(ctx, HEM_ICON_STEP, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                               "Next frame (Right)", app->w->scale)) {
            tl->playing = 0;
            hem_timeline_seek(tl, at + 1);
        }
        x += btn + group;
        int cur = tl->reviewing ? tl->cursor : tl->count - 1;
        nk_layout_space_push(ctx, nk_rect(x, cy, scrub_w, row_h));
        /* the loop and the markers on the track, as recorded frames */
        int marker_frames[HEM_TL_MAX_MARKERS];
        HemUiTrackMarks mk = {-1, -1, marker_frames, tl->marks.n};
        for (int i = 0; i < tl->marks.n; ++i) {
            marker_frames[i] = hem_timeline_frame_at_step(tl, tl->marks.marker[i]);
        }
        if (hem_tl_loop_frames(&tl->marks, tl->step, tl->count, &mk.loop_first, &mk.loop_last) ==
            0) {
            mk.loop_first = -1;
        }
        if (hem_ui_scrubber(ctx, "Recorded frame", &cur, tl->count - 1, app->w->scale, &mk)) {
            tl->playing = 0;
            hem_timeline_seek(tl, cur);
        }
        x += scrub_w + within;
        /* Loop and markers: the commands of the timeline's context menu, from a button, so a
         * pointer, the keyboard (Tab, then Space) and a screen reader reach every one */
        nk_layout_space_push(ctx, nk_rect(x, cy, btn, row_h));
        if (hem_ui_icon_button(ctx, HEM_ICON_MORE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                               "Loop and markers (I, O, M)", app->w->scale)) {
            /* from the button's top: a menu ends there when it opens upward, as it does from
             * the bar along the view's bottom */
            g_tl_menu.win = (const void *)app->w;
            g_tl_menu.x = r.x + x;
            g_tl_menu.y = r.y + cy;
            g_tl_menu.keyboard = hem_ui_focus_active();
        }
        x += btn + group;
        const uint32_t step = tl->reviewing ? tl->step[tl->cursor] : hem_sim_step_index(sim);
        const unsigned rc = tl->reviewing ? HEM_COL_WARN : HEM_COL_TEXT;
        char tt[32];
        if (show_goto) {
            /* Go to: a typed solver step; the recorded frame at or before it is shown */
            nk_layout_space_push(ctx, nk_rect(x, cy, goto_lw, row_h));
            hem_ui_label(ctx, "Go to", HEM_COL_TEXT, NK_TEXT_LEFT);
            nk_layout_space_push(
                ctx, nk_rect(x + goto_lw + within, cy, goto_w - goto_lw - within, row_h));
            double want = (double)step;
            if (hem_ui_quantity(ctx, "timeline_goto", &want, "", 0.0, (double)sim->setup.steps)) {
                tl->playing = 0;
                hem_timeline_seek(tl, hem_timeline_frame_at_step(tl, (uint32_t)(want + 0.5)));
            }
            x += goto_w + within;
        }
        if (show_time) {
            hem_format_time(step * sim->setup.dt, tt, sizeof tt);
            nk_layout_space_push(ctx, nk_rect(x, cy, time_w, row_h));
            hem_ui_mono(ctx, tt, rc, NK_TEXT_RIGHT);
            x += time_w + within;
        }
        if (show_speed) {
            /* Speed: how fast the recording plays */
            nk_layout_space_push(ctx, nk_rect(x, cy, speed_lw, row_h));
            hem_ui_label(ctx, "Speed", HEM_COL_TEXT, NK_TEXT_LEFT);
            const float menu_w = speed_w - speed_lw - within;
            nk_layout_space_push(ctx, nk_rect(x + speed_lw + within, cy, menu_w, row_h));
            const int sel =
                tl->speed >= 0 && tl->speed < HEM_TL_SPEEDS ? tl->speed : HEM_TL_SPEED_1X;
            const int next = hem_ui_combo(
                ctx, hem_timeline_speed_names, HEM_TL_SPEEDS, sel, (int)row_h,
                nk_vec2(menu_w, (row_h + S(HEM_UI_S1)) * (float)HEM_TL_SPEEDS + S(HEM_UI_S3)));
            tl->speed = next;
            x += speed_w + within;
        }
        if (off_plane) {
            /* the slice is on another plane: back to the recorded one */
            nk_layout_space_push(
                ctx, nk_rect(r.w - pad - fs_w - live_w - within - plane_w, cy, plane_w, row_h));
            if (hem_ui_button(ctx, "Recorded plane", HEM_ICON_NONE, HEM_BTN_SECONDARY,
                              HEM_COL_ACCENT, app->w->scale)) {
                hem_app_show_recorded_plane(app);
            }
        }
        nk_layout_space_push(ctx, nk_rect(r.w - pad - fs_w - live_w, cy, live_w, row_h));
        if (tl->reviewing) {
            if (hem_ui_button(ctx, "Live", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                              app->w->scale)) {
                hem_timeline_live(tl);
            }
        } else {
            hem_ui_tag(ctx, "Live", HEM_COL_ACCENT, sim->state == HEM_SIM_RUNNING, app->w->scale);
        }
        {
            /* the divider, then the button (DESIGN.md, "Timeline") */
            const float dx = r.w - pad - btn - group - S(HEM_UI_NAV_DIVIDER);
            nk_fill_rect(cv,
                         nk_rect(r.x + dx, r.y + cy + S(HEM_UI_S1), S(HEM_UI_NAV_DIVIDER),
                                 row_h - S(HEM_UI_S2)),
                         0, hem_nk(HEM_COL_PRESSED, 255));
            nk_layout_space_push(ctx, nk_rect(r.w - pad - btn, cy, btn, row_h));
            const struct nk_rect fb = nk_widget_bounds(ctx);
            app->w->r_focus_btn = (HemRect){fb.x, fb.y, fb.w, fb.h};
            if (hem_ui_icon_button(ctx, app->focus ? HEM_ICON_RESTORE : HEM_ICON_MAXIMISE,
                                   HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                                   app->focus ? "Show the panels again (" MOD "Shift+F)"
                                              : "Focus on the working area (" MOD "Shift+F)",
                                   app->w->scale)) {
                hem_app_toggle_focus(app);
            }
        }
        nk_layout_space_end(ctx);
        hem_ui_glass_text(0);
    }
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}

/* Agent link card: start or stop the link, and what a client needs to connect. */
static void agent_card(App *app) {
    if (!app->agent_card) {
        app->w->r_agent = (HemRect){0, 0, 0, 0};
        return;
    }
    struct nk_context *ctx = app->w->nk;
    const int on = hem_agent_running(app);
    const float w = S(HEM_UI_AGENT_W);
    static const char intro_off[] =
        "Let an AI agent (any MCP client) open, edit and run the scene in this window. The "
        "link only takes connections from this computer, with a token.";
    static const char intro_on[] =
        "An agent connected to this link works on the scene in this window. Each change it "
        "makes is one undo step.";
    const char *intro = on ? intro_on : intro_off;
    const float note_h = hem_ui_note_height(ctx, intro, w - 2 * S(HEM_UI_AGENT_PAD), app->w->scale);
    const float h = S(HEM_UI_AGENT_PAD + HEM_UI_AGENT_ROW + HEM_UI_GAP) + note_h + S(HEM_UI_S2) +
                    (on ? S(3 * HEM_UI_AGENT_ROW + HEM_UI_GAP) : 0.0f) +
                    S(HEM_UI_AGENT_BTN_H + HEM_UI_AGENT_PAD);
    const HemRect v = app->w->r_view;
    const HemRect tabs = hem_results_tabs_rect(app); /* the card goes under the view tabs */
    const HemRect r = {v.x + v.w - w - S(HEM_UI_INSET),
                       app->start_open ? v.y + S(HEM_UI_INSET_Y) : tabs.y + tabs.h + S(HEM_UI_GAP),
                       w, h};
    app->w->r_agent = r;
    /* no taller than the viewport below it: the card scrolls instead */
    const float max_h = v.y + v.h - S(HEM_UI_INSET_Y) - r.y;
    if (app->w->r_agent.h > max_h && max_h > S(HEM_UI_AGENT_MIN_H)) {
        app->w->r_agent.h = max_h;
    }
    if (nk_begin(ctx, "agent", nkr(app->w->r_agent), 0)) {
        hem_ui_section(ctx, "AI agent link", app->w->scale);
        nk_layout_row_dynamic(ctx, note_h, 1);
        hem_ui_note(ctx, intro, on ? HEM_COL_ACCENT : HEM_COL_TEXT_DIM, app->w->scale);
        if (on) {
            char buf[96];
            nk_layout_row_dynamic(ctx, S(HEM_UI_S1), 1);
            nk_layout_row_template_begin(ctx, S(HEM_UI_AGENT_ROW));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_AGENT_LABEL_W));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            hem_ui_label(ctx, "Address", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            snprintf(buf, sizeof buf, "http://127.0.0.1:%d/mcp", hem_agent_port(app));
            hem_ui_mono(ctx, buf, HEM_COL_TEXT, NK_TEXT_LEFT);
            hem_ui_label(ctx, "Token", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            hem_ui_mono(ctx, hem_agent_token(app), HEM_COL_TEXT, NK_TEXT_LEFT);
            hem_ui_label(ctx, "Activity", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            const double idle = hem_agent_idle(app);
            if (idle < 2.0) {
                hem_ui_tag(ctx, "Agent working", HEM_COL_ACCENT, 1, app->w->scale);
            } else if (idle < 1e8) {
                snprintf(buf, sizeof buf, "%ld requests, last %.0f s ago", hem_agent_requests(app),
                         idle);
                hem_ui_label(ctx, buf, HEM_COL_TEXT, NK_TEXT_LEFT);
            } else {
                hem_ui_label(ctx, "Waiting for an agent to connect", HEM_COL_TEXT, NK_TEXT_LEFT);
            }
        }
        nk_layout_row_dynamic(ctx, S(HEM_UI_S2), 1);
        nk_layout_row_template_begin(ctx, S(HEM_UI_AGENT_BTN_H));
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_push_static(ctx, S(HEM_UI_AGENT_BTN_W));
        nk_layout_row_template_push_static(ctx, S(HEM_UI_AGENT_BTN_W_SM));
        nk_layout_row_template_end(ctx);
        if (on) {
            if (hem_ui_button(ctx, "Copy client config", HEM_ICON_NONE, HEM_BTN_PRIMARY,
                              HEM_COL_ACCENT, app->w->scale)) {
                char cfg[512];
                hem_agent_config(app, cfg, sizeof cfg);
                glfwSetClipboardString(app->w->window, cfg);
                HEM_INFO("agent link: client configuration copied");
            }
            if (hem_ui_button(ctx, "Stop", HEM_ICON_NONE, HEM_BTN_DANGER, HEM_COL_ACCENT,
                              app->w->scale)) {
                app->request_agent = 2;
            }
        } else {
            if (hem_ui_button(ctx, "Start link", HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                              app->w->scale)) {
                app->request_agent = 1;
            }
            nk_spacing(ctx, 1);
        }
        if (hem_ui_button(ctx, "Close", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->w->scale)) {
            app->agent_card = 0;
        }
    }
    nk_end(ctx);
}

/* Notice: a short message near the bottom of the viewport for a few seconds; click to close. */
static void notice_toast(App *app) {
    if (!app->notice[0] || glfwGetTime() > app->notice_until) {
        return;
    }
    struct nk_context *ctx = app->w->nk;
    const HemRect v = app->w->r_view;
    const struct nk_user_font *f = ctx->style.font;
    const float pad = S(HEM_UI_S3), dot = S(HEM_UI_S2);
    float w = f->width(f->userdata, f->height, app->notice, (int)strlen(app->notice)) + 2 * pad +
              dot + S(HEM_UI_S2);
    if (w > v.w - S(HEM_UI_TOAST_MARGIN)) {
        w = v.w - S(HEM_UI_TOAST_MARGIN);
    }
    const float h = f->height + S(HEM_UI_S4);
    /* above the bottom band (timeline and colour bar) */
    const float band =
        view_legend_on(app)
            ? view_band_bottom(app) - view_colour_chip(app, NULL, NULL, NULL).y + S(HEM_UI_GAP)
            : S(HEM_UI_TIMELINE_H + HEM_UI_GAP);
    const struct nk_rect r =
        nk_rect(v.x + (v.w - w) * 0.5f, view_band_bottom(app) - band - h, w, h);
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    hem_ui_audit_overlay(r, HEM_UI_OVERLAY_NOTICE);
    hem_ui_audit_status(app->notice, app->notice_color);
    if (nk_begin(ctx, "notice", r, NK_WINDOW_NO_SCROLLBAR)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        /* said when it appears: errors at once, the rest when the reader is idle */
        HemA11yNode *ak = hem_a11y_ui_add(ctx, HEM_A11Y_STATUS, "Notice", r);
        if (ak) {
            snprintf(ak->value, sizeof ak->value, "%s", app->notice);
            ak->live =
                app->notice_color == HEM_COL_ALERT ? HEM_A11Y_LIVE_ASSERTIVE : HEM_A11Y_LIVE_POLITE;
        }
        nk_fill_rect(cv, r, hem_theme_radius(HEM_UI_R_MD) * app->w->scale,
                     hem_nk(HEM_COL_HEADER, HEM_A_POPOVER));
        nk_fill_rect(cv, nk_rect(r.x + pad, r.y + (h - dot) * 0.5f, dot, dot), dot * 0.5f,
                     hem_nk(app->notice_color, 255));
        nk_push_scissor(cv, r);
        nk_draw_text(cv,
                     nk_rect(r.x + pad + dot + S(HEM_UI_S2), r.y + (h - f->height) * 0.5f,
                             w - 2 * pad - dot - S(HEM_UI_S2), f->height),
                     app->notice, (int)strlen(app->notice), f, hem_nk(HEM_COL_NONE, 0),
                     hem_nk(HEM_COL_TITLE, 255));
        if (hem_ui_clicked(ctx, r)) {
            app->notice_until = 0.0;
        }
    }
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}

/* The log, open or as a strip. */
static void log_area(App *app) {
    const int st = app->w->layout->log;
    if (st == HEM_PANEL_OPEN) {
        log_panel(app);
    } else if (st == HEM_PANEL_COLLAPSED) {
        log_strip(app);
    }
}

/* The welcome screen's background (app/welcome_bg.h): its Pause button, shown while the
 * background is (WCAG 2.2 2.2.2), sized for the longer of its two names so it never jumps. */
static const char k_bg_pause[] = "Pause background", k_bg_play[] = "Play background";

int hem_start_bg_shown(const App *app) {
    return app->start_open && app->win_index == 0 && !hem_ui_glass_solid();
}

float hem_start_bg_button_width(App *app) {
    if (!hem_start_bg_shown(app)) {
        return 0.0f;
    }
    const struct nk_user_font *f = app->w->nk->style.font;
    const float tw = f->width(f->userdata, f->height, k_bg_pause, (int)strlen(k_bg_pause));
    return ceilf(tw + S(2 * HEM_UI_PAD_X + HEM_UI_ROW)); /* padding, icon and its gap */
}

void hem_start_bg_button(App *app) {
    /* paused also when the system or HEM's Reduce motion holds it still: then the button
     * offers Play, which turns the setting on again for when motion is allowed */
    const int on = app->prefs.welcome_motion;
    if (hem_ui_button(app->w->nk, on ? k_bg_pause : k_bg_play, on ? HEM_ICON_PAUSE : HEM_ICON_PLAY,
                      HEM_BTN_SECONDARY, HEM_COL_ACCENT, app->w->scale)) {
        app->prefs.welcome_motion = !on;
        hem_prefs_save(&app->prefs);
    }
}

/* The welcome page on glass: one glass layer over the whole window, under the menus (where
 * HEM draws them) and the page, so the background shows through it blurred and tinted and the
 * page's text keeps 4.5:1 (DESIGN.md, "Start screen"). Glass drawn solid keeps the solid page. */
static int welcome_page_glass(App *app) {
    if (!hem_start_bg_shown(app)) {
        return 0;
    }
    struct nk_context *ctx = app->w->nk;
    const struct nk_rect r = nk_rect(0, 0, (float)app->w->fb_w, (float)app->w->fb_h);
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    if (nk_begin(ctx, "welcome_glass", r,
                 NK_WINDOW_BACKGROUND | NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT)) {
        hem_ui_glass(nk_window_get_canvas(ctx), r, HEM_UI_R0, 0);
    }
    nk_end(ctx);
    return 1;
}

static void build_panels(App *app) {
    const HemLayout *L = app->w->layout;
    g_view_texts = 0; /* the texts over the view, counted again this frame */
    if (app->start_open) {
        const int glass = welcome_page_glass(app); /* leaves the page's background hidden */
        if (glass) {
            hem_ui_glass_text(1);
        }
        if (!app->native_menu) {
            status_bar(app); /* the menus, as plain controls on the page */
        }
        hem_start_screen(app);
        if (glass) {
            hem_ui_glass_text(0);
            nk_style_pop_style_item(app->w->nk);
        }
        log_area(app);
        agent_card(app);
        return;
    }
    if (app->caps_page_open && app->win_index == 0) {
        status_bar(app); /* the menus stay; the page covers the panels and the view */
        hem_capabilities_page(app);
        log_area(app);
        agent_card(app);
        notice_toast(app);
        return;
    }
    /* drawn in reading order, which is the Tab order (WCAG 2.2 SC 2.4.3): the top bar, the
     * left column, the working area from its top to its bottom, the right column, the log.
     * Windows drawn later sit on top, so the view's tabs and timeline come after the view. */
    status_bar(app);
    if (L->left == HEM_PANEL_OPEN) {
        scene_panel(app);
        props_panel(app);
    } else if (L->left == HEM_PANEL_COLLAPSED) {
        column_strip(app, "scene_strip", app->w->r_left, 0);
    }
    if (app->w->view_mode == 0) {
        viewport_overlay(app);
        hem_results_tabs(app);
    } else if (app->w->view_mode == 3) {
        /* the tabs first (top left), then the gizmo and its column (top right) */
        hem_results_tabs(app);
        view3d_overlay(app);
    } else {
        /* the results views fill a window kept behind the others, so the tabs at their top
         * come first in the Tab order and still draw on top; the view's own controls follow,
         * below them (WCAG 2.2 SC 2.4.3) */
        hem_results_tabs(app);
        hem_results_view(app);
    }
    if (app->w->view_mode == 0 || app->w->view_mode == 3) {
        timeline_bar(app);
    }
    if (L->right == HEM_PANEL_OPEN) {
        control_panel(app);
        if (hem_app_cap_on(app, "physics.em")) { /* the electromagnetic probes' plot */
            probes_panel(app);
        }
    } else if (L->right == HEM_PANEL_COLLAPSED) {
        column_strip(app, "control_strip", app->w->r_right, 1);
    }
    log_area(app);
    tour_caption(app);
    agent_card(app);
    notice_toast(app);
}

/* A view window's contents (src/app/windows.c): one working area, or one panel moved out of
 * the main window, filling the window with the usual 8 px margin. */
static void build_window(App *app, int kind) {
    const float s = app->w->scale, gap = HEM_UI_GAP * s;
    const float W = (float)app->w->fb_w, H = (float)app->w->fb_h;
    const HemRect all = {gap, gap, W - 2 * gap, H - 2 * gap};
    const HemRect top = {gap, gap, W - 2 * gap, (H - 3 * gap) * 0.42f};
    const HemRect bottom = {gap, top.y + top.h + gap, W - 2 * gap, H - top.h - 3 * gap};
    app->w->r_timeline = (HemRect){0, 0, 0, 0};
    app->w->r_toolbar = (HemRect){0, 0, 0, 0};
    switch (kind) {
    case 0: /* HEM_WIN_VIEW: compute_layout placed r_view; drawn top to bottom (Tab order) */
        if (app->w->view_mode == 0) {
            viewport_overlay(app);
        } else if (app->w->view_mode == 3) {
            view3d_overlay(app);
        } else {
            hem_results_tabs(app); /* the results view's window stays behind its tabs */
            hem_results_view(app);
        }
        if (app->w->view_mode == 0 || app->w->view_mode == 3) {
            hem_results_tabs(app);
            timeline_bar(app);
        }
        notice_toast(app);
        break;
    case 1: /* HEM_WIN_SCENE */
        app->w->r_scene = top;
        app->w->r_props = bottom;
        scene_panel(app);
        props_panel(app);
        break;
    case 2: /* HEM_WIN_SIM */
        app->w->r_sim = (HemRect){top.x, top.y, top.w, (H - 3 * gap) * 0.55f};
        app->w->r_probes = (HemRect){gap, app->w->r_sim.y + app->w->r_sim.h + gap, W - 2 * gap,
                                     H - app->w->r_sim.h - 3 * gap};
        control_panel(app);
        if (hem_app_cap_on(app, "physics.em")) { /* the electromagnetic probes' plot */
            probes_panel(app);
        }
        break;
    default: /* HEM_WIN_LOG */
        app->w->r_log = all;
        log_panel(app);
        break;
    }
}

static void build_main(App *app, int kind) {
    (void)kind;
    build_panels(app);
}

/* Build a window's panels with its menus: a right click opens the context menu of what is under
 * it, in whichever window it is (the same commands, wherever they are started from). While a
 * dialog, a sheet or a menu is up the panels are drawn but see no input; dialogs and sheets
 * are shown by the main window only. */
static void build_with_menus(App *app, void (*build)(App *, int), int kind) {
    /* the project's capabilities as the scene now has them; a view of one that is off goes
     * back to the Slice (an undo, an agent's change or File > Capabilities may have turned it
     * off) */
    hem_app_caps_refresh(app);
    app->w->view_mode = hem_app_view_allowed(app, app->w->view_mode);
    app->w->r_timeline = (HemRect){0, 0, 0, 0};    /* set again if the timeline is drawn */
    app->w->r_focus_btn = (HemRect){0, 0, 0, 0};   /* with its focus button */
    app->w->r_colour_chip = (HemRect){0, 0, 0, 0}; /* and the colour bar's chip */
    app->w->r_toolbar = (HemRect){0, 0, 0, 0};     /* and the 3D view's column and gizmo */
    app->w->r_gizmo = (HemRect){0, 0, 0, 0};
    if (!app->confirm_open && !app->sheet && !app->w->menu_open) {
        app->w->modal_focus.focus = 0; /* the next sheet or dialog starts without the ring */
        build(app, kind);
        hem_menu_context_frame(app); /* a right click opens the menu of what is under it */
        hem_menu_frame(app);         /* a press on a menu title opens it */
        return;
    }
    /* the panels are drawn but see no input while a dialog, sheet or menu is up; their
     * controls keep their places in the Tab order, without the ring */
    struct nk_context *ctx = app->w->nk;
    app->w->focus.suppress = 1;
    const struct nk_input saved = ctx->input;
    ctx->input.mouse.pos = ctx->input.mouse.prev = nk_vec2(-1e5f, -1e5f);
    ctx->input.mouse.delta = nk_vec2(0, 0);
    ctx->input.mouse.scroll_delta = nk_vec2(0, 0);
    for (int i = 0; i < NK_BUTTON_MAX; ++i) {
        ctx->input.mouse.buttons[i].down = 0;
        ctx->input.mouse.buttons[i].clicked = 0;
    }
    for (int i = 0; i < NK_KEY_MAX; ++i) {
        ctx->input.keyboard.keys[i].down = 0;
        ctx->input.keyboard.keys[i].clicked = 0;
    }
    ctx->input.keyboard.text_len = 0;
    build(app, kind);
    ctx->input = saved;
    app->w->focus.suppress = 0;
    if (app->confirm_open || app->sheet) {
        if (app->win_index == 0) {
            /* Tab moves through the dialog's or the sheet's own controls */
            hem_ui_focus_use(&app->w->modal_focus, app->w->scale);
            if (app->confirm_open) {
                hem_confirm_dialog(app);
            } else {
                hem_sheet_frame(app);
            }
            hem_ui_focus_use(&app->w->focus, app->w->scale);
        }
    } else {
        hem_menu_frame(app);
    }
}

void hem_panels_build(App *app) {
    hem_ui_set_radius_cap(HEM_UI_RADIUS_MAX * app->w->scale); /* this window's 8 px */
    build_with_menus(app, build_main, 0);
}

void hem_panels_build_window(App *app, int kind) {
    hem_ui_set_radius_cap(HEM_UI_RADIUS_MAX * app->w->scale);
    build_with_menus(app, build_window, kind);
}
