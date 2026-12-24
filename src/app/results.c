/*
 * Results views shown in place of the field viewport: far-field RCS (polar) and
 * S-parameters (magnitude, phase, Smith chart). Everything is drawn with Nuklear
 * primitives in the minimal style of DESIGN.md.
 */
#include "app/a11y_ui.h"
#include "app/app.h"
#include "app/sketch_view.h"
#include "app/flow_view.h"
#include "app/sound_view.h"
#include "app/struct_view.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "io/si_units.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(x)   ((x) * app->w->scale)
#define RS_PI  3.14159265358979323846
#define NO_BG  hem_nk(HEM_COL_NONE, 0)
#define GRID   HEM_COL_PLOT_GRID
#define GRID_2 HEM_COL_PLOT_GRID_2

static const unsigned k_colors[HEM_TRACE_COUNT] = HEM_TRACE_COLORS;

static struct nk_rect rr(HemRect r) {
    return nk_rect(r.x, r.y, r.w, r.h);
}

static const struct nk_user_font *small_font(struct nk_context *ctx) {
    const struct nk_user_font *f = hem_theme_font_small();
    return f ? f : ctx->style.font;
}

static float text_w(const struct nk_user_font *f, const char *s) {
    return f->width(f->userdata, f->height, s, (int)strlen(s));
}

/* While set, the text drawn with text_at is also a label for screen readers (side bars and
 * read-outs; not the axis ticks, which the plots' text alternatives cover). */
static struct nk_context *g_say;

/* align: 0 left, 1 centre, 2 right of x; vertically centred on y */
/* A trace's screen points (x y pairs), grown to the longest trace drawn; NULL when it cannot
 * grow. */
static float *trace_points(int n) {
    static float *buf;
    static int cap;
    if (n > cap) {
        float *grown = (float *)realloc(buf, (size_t)n * 2 * sizeof(float));
        if (!grown) {
            return NULL;
        }
        buf = grown;
        cap = n;
    }
    return buf;
}

/* A trace of any length: a polyline command keeps its count in 16 bits, so a long one goes in
 * pieces of HEM_TRACE_PIECE points, each starting on the point the one before ended on. */
#define HEM_TRACE_PIECE 4096
static void stroke_trace(struct nk_command_buffer *cv, const float *pts, int n, float thick,
                         struct nk_color c) {
    for (int s = 0; s == 0 || s < n - 1; s += HEM_TRACE_PIECE - 1) {
        const int m = n - s < HEM_TRACE_PIECE ? n - s : HEM_TRACE_PIECE;
        nk_stroke_polyline(cv, pts + 2 * s, m, thick, c);
    }
}

static void text_at(struct nk_command_buffer *cv, const struct nk_user_font *f, float x, float y,
                    const char *s, unsigned col, int align) {
    const float w = text_w(f, s);
    const float x0 = align == 1 ? x - w * 0.5f : (align == 2 ? x - w : x);
    if (g_say) {
        hem_a11y_ui_add(g_say, HEM_A11Y_LABEL, s, nk_rect(x0, y - f->height * 0.5f, w, f->height));
    }
    nk_draw_text(cv, nk_rect(x0, y - f->height * 0.5f, w + 2, f->height), s, (int)strlen(s), f,
                 NO_BG, hem_nk(col, 255));
}

static void empty_state(App *app, struct nk_rect area, const char *title, const char *hint) {
    hem_ui_state(app->w->nk, area, HEM_UI_STATE_EMPTY, title, hint);
}

/* ------------------------------------------------------------------ view tabs */

/* The tabs in order (view_mode of each: Slice 0, 3D 3, Far field 1, S-parameters 2, Photons 4,
 * Sound 5, Flow 6, Structures 7, Sketch 8: Modelling's, open or not). Full names always
 * (DESIGN.md, "Results views"). Only the views of capabilities that are on are tabs (DESIGN.md
 * "One tool, not a bundle", rule A.1). */
static const char *const k_tab_items[9] = {"Slice", "3D",   "Far field",  "S-parameters", "Photons",
                                           "Sound", "Flow", "Structures", "Sketch"};
static const int k_mode_of_tab[9] = {0, 3, 1, 2, 4, 5, 6, 7, HEM_VIEW_SKETCH};

/* The tabs shown: their names and view modes; returns how many. */
static int shown_tabs(const App *app, const char *names[9], int modes[9]) {
    int n = 0;
    for (int t = 0; t < 9; ++t) {
        /* the Sketch tab is there while Modelling is on, a sketch open or not (with none, the
         * view's empty state starts one) */
        if (hem_app_cap_on(app, hem_view_mode_capability(k_mode_of_tab[t]))) {
            names[n] = k_tab_items[t];
            modes[n++] = k_mode_of_tab[t];
        }
    }
    return n;
}

/* Rows the tabs take: one while all fit side by side with their whole names, else two rows
 * (the tab bar wraps rather than shortening its names). */
static int tab_rows(const App *app, float *w_out) {
    const HemRect v = app->w->r_view;
    /* the tabs start at the view's left; in 3D the top-right corner keeps room for the
     * navigation gizmo at its smallest (DESIGN.md, "3D view navigation") */
    const float corner = app->w->view_mode == 3 ? S(HEM_UI_GIZMO_MIN + HEM_UI_GAP) : 0.0f;
    const float avail = v.w - 2 * S(HEM_UI_INSET) - corner;
    const struct nk_user_font *f = app->w->nk ? app->w->nk->style.font : NULL;
    const float scale = app->w->scale;
    if (!f) {
        *w_out = avail;
        return 1;
    }
    const char *names[9];
    int modes[9];
    const int n = shown_tabs(app, names, modes);
    const float one = hem_ui_segmented_fit_w(f, names, n, scale);
    if (one <= avail || n < 2) {
        *w_out = one < avail ? one : avail;
        return 1;
    }
    const int half = (n + 1) / 2;
    const float first = hem_ui_segmented_fit_w(f, names, half, scale);
    const float second = hem_ui_segmented_fit_w(f, names + half, n - half, scale);
    const float two = first > second ? first : second;
    *w_out = two < avail ? two : avail;
    return 2;
}

HemRect hem_results_tabs_rect(const App *app) {
    const HemRect v = app->w->r_view;
    float w = 0.0f;
    const int rows = tab_rows(app, &w);
    return (HemRect){v.x + S(HEM_UI_INSET), v.y + S(HEM_UI_INSET_Y), w,
                     (float)rows * S(HEM_UI_VIEW_TABS_H)};
}

int hem_results_tabs_rows(const App *app) {
    float w = 0.0f;
    return tab_rows(app, &w);
}

int hem_results_tabs_layout(const App *app, const char *const **names, struct nk_rect seg[9]) {
    static const char *shown[9];
    int modes[9];
    const HemRect t = hem_results_tabs_rect(app);
    const int rows = hem_results_tabs_rows(app);
    const struct nk_user_font *f = app->w->nk ? app->w->nk->style.font : NULL;
    const int n = shown_tabs(app, shown, modes);
    *names = shown;
    if (!f) {
        return 0;
    }
    hem_ui_segmented_fit_rects(f, shown, n, rows, nk_rect(t.x, t.y, t.w, t.h), app->w->scale, seg);
    return n;
}

void hem_results_tabs(App *app) {
    struct nk_context *ctx = app->w->nk;
    const char *names[9];
    int modes[9];
    const int n = shown_tabs(app, names, modes);
    int cur = 0;
    for (int k = 0; k < n; ++k) {
        cur = modes[k] == app->w->view_mode ? k : cur;
    }
    const HemRect t = hem_results_tabs_rect(app);
    const int rows = hem_results_tabs_rows(app);
    const float h = t.h;
    const struct nk_rect r = nk_rect(t.x, t.y, t.w, t.h);
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    if (nk_begin(ctx, "viewtabs", r, NK_WINDOW_NO_SCROLLBAR)) {
        nk_layout_row_dynamic(ctx, h, 1);
        hem_a11y_ui_name_next(ctx, "View");
        /* a panel over the viewport: glass, no shadow (DESIGN.md, "Glass") */
        hem_ui_glass(nk_window_get_canvas(ctx), r, hem_theme_radius(HEM_UI_R_SM) * app->w->scale,
                     0);
        hem_ui_glass_text(1);
        const int tab = hem_ui_segmented_fit(ctx, names, n, cur, rows, app->w->scale);
        hem_ui_glass_text(0);
        if (tab >= 0 && tab < n) {
            app->w->view_mode = modes[tab];
        }
    }
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}

/* ------------------------------------------------------------------ far field */

/* dBsm of plane p (0: phi 0/180, 1: phi 90/270) at angle a in [0, 360) degrees measured from
 * +theta = 0, sweeping through phi = p*90 first and back through phi = p*90 + 180. */
static float plane_value(const HemSim *sim, int f, int p, int ai) {
    const int n = HEM_FF_POINTS - 1; /* samples per 180 deg */
    int cut = p, t = ai;
    if (ai > n) {
        cut = p + 2;
        t = 2 * n - ai;
    }
    return sim->ff_dbsm[((size_t)f * HEM_FF_CUTS + (size_t)cut) * HEM_FF_POINTS + (size_t)t];
}

/* Look-up of a direction given as (theta, phi) in degrees on one of the four cuts. */
static float cut_value(const HemSim *sim, int f, double theta, double phi) {
    const int cut = ((int)lround(phi / 90.0) % 4 + 4) % 4;
    const int t = (int)lround(theta / 180.0 * (HEM_FF_POINTS - 1));
    return sim->ff_dbsm[((size_t)f * HEM_FF_CUTS + (size_t)cut) * HEM_FF_POINTS + (size_t)t];
}

/* Spherical angles of an axis direction (axis 0..2, sign +-1) in degrees. */
static void axis_angles(int axis, int sign, double *theta, double *phi) {
    if (axis == 2) {
        *theta = sign > 0 ? 0.0 : 180.0;
        *phi = 0.0;
    } else {
        *theta = 90.0;
        *phi = axis == 0 ? (sign > 0 ? 0.0 : 180.0) : (sign > 0 ? 90.0 : 270.0);
    }
}

static void polar_plot(App *app, struct nk_rect b, int f) {
    struct nk_command_buffer *cv = nk_window_get_canvas(app->w->nk);
    const struct nk_user_font *sf = small_font(app->w->nk);
    const HemSim *sim = &app->sim;
    const int n = HEM_FF_POINTS - 1;
    float vmax = -1e30f;
    for (int p = 0; p < 2; ++p) {
        for (int a = 0; a < 2 * n; ++a) {
            const float v = plane_value(sim, f, p, a);
            vmax = v > vmax ? v : vmax;
        }
    }
    {
        /* the two cuts in words and as a table (WCAG 2.2 SC 1.1.1) */
        static double cuts[2][2 * (HEM_FF_POINTS - 1)];
        for (int p = 0; p < 2; ++p) {
            for (int a = 0; a < 2 * n; ++a) {
                cuts[p][a] = plane_value(sim, f, p, a);
            }
        }
        HemA11yPlot pl = {.title = "Bistatic RCS pattern",
                          .x_name = "angle from the axis",
                          .x_unit = "\xc2\xb0",
                          .x0 = 0.0,
                          .dx = 180.0 / n,
                          .ns = 2,
                          .note = "Polar plot, 40 dB range"};
        pl.s[0] = (HemA11ySeries){
            .name = "phi 0 / 180 degree plane", .unit = "dBsm", .yd = cuts[0], .n = 2 * n};
        pl.s[1] = (HemA11ySeries){
            .name = "phi 90 / 270 degree plane", .unit = "dBsm", .yd = cuts[1], .n = 2 * n};
        hem_a11y_ui_plot(app->w->nk, b, &pl);
    }
    const float top = 5.0f * ceilf(vmax / 5.0f), range = 40.0f;
    const float cx = b.x + b.w * 0.5f, cy = b.y + b.h * 0.5f;
    const float R = (b.w < b.h ? b.w : b.h) * 0.5f - S(HEM_UI_POLAR_MARGIN);
    if (R < S(HEM_UI_S10)) {
        return;
    }
    /* rings every 10 dB, spokes every 30 deg */
    char buf[32];
    for (int k = 0; k <= 4; ++k) {
        const float r = R * (float)(4 - k) / 4.0f;
        nk_stroke_circle(cv, nk_rect(cx - r, cy - r, 2 * r, 2 * r), HEM_UI_HAIRLINE_PX,
                         hem_nk(k == 0 ? GRID_2 : GRID, 255));
        if (k < 4) {
            hem_format_number((double)(top - 10.0f * (float)k), 3, buf, sizeof buf);
            text_at(cv, sf, cx + S(HEM_UI_S1), cy - r + S(HEM_UI_S2), buf, HEM_COL_TEXT_DIM, 0);
        }
    }
    for (int d = 0; d < 360; d += 30) {
        const float a = (float)(d * RS_PI / 180.0);
        nk_stroke_line(cv, cx, cy, cx + R * sinf(a), cy - R * cosf(a), HEM_UI_HAIRLINE_PX,
                       hem_nk(GRID, 255));
        hem_format_fixed(d <= 180 ? d : d - 360, 0, "\xc2\xb0", 0, buf, sizeof buf);
        text_at(cv, sf, cx + (R + S(HEM_UI_POLAR_LABEL)) * sinf(a),
                cy - (R + S(HEM_UI_S3)) * cosf(a), buf, HEM_COL_TEXT_DIM, 1);
    }
    /* traces: two full planes */
    float pts[2 * (2 * (HEM_FF_POINTS - 1) + 1)];
    for (int p = 0; p < 2; ++p) {
        int m = 0;
        for (int a = 0; a <= 2 * n; ++a) {
            const float v = plane_value(sim, f, p, a % (2 * n));
            float r = (v - (top - range)) / range;
            r = r < 0.0f ? 0.0f : (r > 1.0f ? 1.0f : r);
            const float ang = (float)(a * 180.0 / n * RS_PI / 180.0);
            pts[m++] = cx + R * r * sinf(ang);
            pts[m++] = cy - R * r * cosf(ang);
        }
        nk_stroke_polyline(cv, pts, m / 2, S(HEM_UI_STROKE_EMPH), hem_nk(k_colors[p], HEM_A_MARK));
    }
}

static void far_field_view(App *app, struct nk_rect area) {
    struct nk_context *ctx = app->w->nk;
    HemSim *sim = &app->sim;
    if (!sim->has_scene || !sim->scene.far_field.enabled) {
        empty_state(app, area, "No far-field box in this scene",
                    "Add a \"far_field\" block with a box and frequencies, "
                    "as in examples/plane_wave_sphere.json");
        return;
    }
    if (sim->ff_busy) {
        char msg[64], pc[16];
        hem_format_fixed(sim->ff_total ? 100.0 * sim->ff_done / sim->ff_total : 0.0, 0, "%", 0, pc,
                         sizeof pc);
        snprintf(msg, sizeof msg, "%s done", pc);
        hem_ui_state(app->w->nk, area, HEM_UI_STATE_LOADING, "Computing the far field", msg);
        return;
    }
    if (!sim->ff_ready) {
        empty_state(app, area, "Far field not computed yet",
                    "Run the simulation to completion; the pattern is computed at the end");
        return;
    }
    if (app->w->ff_freq >= sim->ff_nfreq) {
        app->w->ff_freq = 0;
    }
    /* controls: frequency picker + export */
    char labels[HEM_MAX_DFT_FREQS][24];
    const char *items[HEM_MAX_DFT_FREQS];
    for (int f = 0; f < sim->ff_nfreq; ++f) {
        hem_format_si(sim->ff_freq[f], "Hz", 3, 1, labels[f], sizeof labels[f]);
        items[f] = labels[f];
    }
    nk_layout_row_template_begin(ctx, S(HEM_UI_PLOT_TOOL_H));
    nk_layout_row_template_push_static(ctx, S(HEM_UI_PLOT_TOOL_W_FREQ * (float)sim->ff_nfreq));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, S(HEM_UI_PLOT_TOOL_W_SM));
    nk_layout_row_template_end(ctx);
    hem_a11y_ui_name_next(ctx, "Frequency");
    app->w->ff_freq = hem_ui_segmented(ctx, items, sim->ff_nfreq, app->w->ff_freq, app->w->scale);
    nk_spacing(ctx, 1);
    if (hem_ui_button(ctx, "Export .csv", HEM_ICON_EXPORT, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        app->request_export_ff = 1;
    }
    const struct nk_rect c = nk_window_get_content_region(ctx);
    const float used = nk_widget_bounds(ctx).y - c.y;
    nk_layout_row_dynamic(ctx, c.h - used - S(HEM_UI_S1), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float side = S(HEM_UI_PLOT_SIDE_W);
    struct nk_rect plot = nk_rect(b.x, b.y, b.w - side, b.h);
    polar_plot(app, plot, app->w->ff_freq);

    /* side bar: legend and key values (read out to screen readers too) */
    g_say = ctx;
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *mf = hem_theme_font_mono() ? hem_theme_font_mono() : f;
    float y = b.y + S(HEM_UI_S4);
    const float x = b.x + b.w - side + S(HEM_UI_S2);
    static const char *const plane_names[2] = {"\xcf\x86 = 0\xc2\xb0 / 180\xc2\xb0 plane",
                                               "\xcf\x86 = 90\xc2\xb0 / 270\xc2\xb0 plane"};
    for (int p = 0; p < 2; ++p) {
        nk_fill_rect(cv,
                     nk_rect(x, y - S(HEM_UI_NUDGE_SM), S(HEM_UI_LEGEND_SWATCH_W),
                             S(HEM_UI_LEGEND_SWATCH_H)),
                     HEM_UI_R_SWATCH, hem_nk(k_colors[p], 255));
        text_at(cv, f, x + S(HEM_UI_LEGEND_TEXT_X), y, plane_names[p], HEM_COL_TEXT, 0);
        y += S(HEM_UI_LEGEND_ROW);
    }
    y += S(HEM_UI_LEGEND_GAP);
    char buf[64];
    const HemPlaneWave *pw = &sim->scene.plane_wave;
    const int fi = app->w->ff_freq;
    float vmax = -1e30f;
    double tmax = 0.0, pmax = 0.0;
    for (int cut = 0; cut < HEM_FF_CUTS; ++cut) {
        for (int t = 0; t < HEM_FF_POINTS; ++t) {
            const float v =
                sim->ff_dbsm[((size_t)fi * HEM_FF_CUTS + (size_t)cut) * HEM_FF_POINTS + (size_t)t];
            if (v > vmax) {
                vmax = v;
                tmax = 180.0 * t / (HEM_FF_POINTS - 1);
                pmax = cut * 90.0;
            }
        }
    }
    struct {
        const char *label;
        double value;
        int show;
    } rows[3];
    double th, ph;
    rows[0].label = "Peak";
    rows[0].value = vmax;
    rows[0].show = 1;
    axis_angles(pw->axis, -pw->direction, &th, &ph);
    rows[1].label = "Backscatter";
    rows[1].value = cut_value(sim, fi, th, ph);
    rows[1].show = pw->enabled;
    axis_angles(pw->axis, pw->direction, &th, &ph);
    rows[2].label = "Forward";
    rows[2].value = cut_value(sim, fi, th, ph);
    rows[2].show = pw->enabled;
    for (int i = 0; i < 3; ++i) {
        if (!rows[i].show) {
            continue;
        }
        text_at(cv, f, x, y, rows[i].label, HEM_COL_TEXT_DIM, 0);
        hem_format_fixed(rows[i].value, 2, "dBsm", 0, buf, sizeof buf);
        text_at(cv, mf, b.x + b.w - S(HEM_UI_S1), y, buf, HEM_COL_TITLE, 2);
        y += S(HEM_UI_S5);
    }
    {
        char ta[16], pa[16];
        hem_format_fixed(tmax, 0, "\xc2\xb0", 0, ta, sizeof ta);
        hem_format_fixed(pmax, 0, "\xc2\xb0", 0, pa, sizeof pa);
        snprintf(buf, sizeof buf, "at \xce\xb8 %s  \xcf\x86 %s", ta, pa);
    }
    text_at(cv, small_font(ctx), x, y, buf, HEM_COL_TEXT_DIM, 0);
    y += S(HEM_UI_SECTION_STEP);
    text_at(cv, small_font(ctx), x, y, "Bistatic RCS, 40 dB range", HEM_COL_TEXT_DIM, 0);
    g_say = NULL;
}

/* ------------------------------------------------------------------ S-parameters */

static double sp_db(const HemSParams *sp, int f, int i, int j) {
    const double re = sp->s[f][i][j][0], im = sp->s[f][i][j][1];
    return 10.0 * log10(re * re + im * im + 1e-30);
}

static double sp_phase(const HemSParams *sp, int f, int i, int j) {
    return atan2(sp->s[f][i][j][1], sp->s[f][i][j][0]) * 180.0 / RS_PI;
}

static int trace_visible(const App *app, int idx) {
    return !((app->sp_hidden >> idx) & 1u);
}

/* Cartesian plot of every visible S_ij against frequency; returns the hovered frequency
 * index or -1. */
static int xy_plot(App *app, struct nk_rect b, int phase, double ymin, double ymax, double ystep,
                   const char *ylabel) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *sf = small_font(ctx);
    const HemSParams *sp = &app->sim.sp;
    const float l = b.x + S(HEM_UI_PLOT_AXIS_W), r = b.x + b.w - S(HEM_UI_S2),
                t = b.y + S(HEM_UI_S2), bt = b.y + b.h - S(HEM_UI_S5);
    if (r - l < S(HEM_UI_S10) || bt - t < S(HEM_UI_PLOT_MIN_H)) {
        return -1;
    }
    nk_fill_rect(cv, nk_rect(l, t, r - l, bt - t), 0, hem_nk(HEM_COL_PLOT_WELL, 255));
    char buf[32];
    /* an integer counter: a float loop counter can stall or skip (FLP30-C) */
    const int ny = ystep > 0.0 && ymax >= ymin ? (int)floor((ymax + 1e-9 - ymin) / ystep) : -1;
    for (int k = 0; k <= ny; ++k) {
        const double y = ymin + k * ystep;
        const float py = bt - (float)((y - ymin) / (ymax - ymin)) * (bt - t);
        nk_stroke_line(cv, l, py, r, py, HEM_UI_HAIRLINE_PX, hem_nk(GRID, 255));
        hem_format_fixed(y, 0, "", 0, buf, sizeof buf);
        text_at(cv, sf, l - S(HEM_UI_PLOT_TICK_GAP), py, buf, HEM_COL_TEXT_DIM, 2);
    }
    text_at(cv, sf, b.x, t + S(HEM_UI_NUDGE), ylabel, HEM_COL_TEXT_DIM, 0);
    const double f0 = sp->freq[0], f1 = sp->freq[sp->nfreq - 1];
    const double fspan = f1 > f0 ? f1 - f0 : 1.0;
    const double fscale = hem_si_prefix(f1, NULL); /* GHz, THz, ... for the axis */
    for (int k = 0; k <= 5; ++k) {
        const float px = l + (r - l) * (float)k / 5.0f;
        nk_stroke_line(cv, px, t, px, bt, HEM_UI_HAIRLINE_PX, hem_nk(GRID, 255));
        hem_format_number((f0 + fspan * k / 5.0) / fscale, 3, buf, sizeof buf);
        text_at(cv, sf, px, bt + S(HEM_UI_PLOT_TICK_Y), buf, HEM_COL_TEXT_DIM, 1);
    }
    const struct nk_rect old_clip = cv->clip;
    nk_push_scissor(cv, nk_rect(l, t, r - l, bt - t));
    /* every frequency is drawn; the accessible table below keeps to its first 2048 */
    const int nf = sp->nfreq;
    float *pts = trace_points(nf);
    for (int i = 0; pts && i < sp->nports; ++i) {
        for (int j = 0; j < sp->nports; ++j) {
            const int idx = i * sp->nports + j;
            if (!trace_visible(app, idx)) {
                continue;
            }
            int m = 0;
            for (int f = 0; f < nf; ++f) {
                const double v = phase ? sp_phase(sp, f, i, j) : sp_db(sp, f, i, j);
                double y = (v - ymin) / (ymax - ymin);
                y = y < -0.05 ? -0.05 : (y > 1.05 ? 1.05 : y);
                pts[m++] = l + (float)((sp->freq[f] - f0) / fspan) * (r - l);
                pts[m++] = bt - (float)y * (bt - t);
            }
            stroke_trace(cv, pts, m / 2, S(HEM_UI_STROKE_TRACE),
                         hem_nk(k_colors[idx % 6], HEM_A_MARK));
        }
    }
    nk_push_scissor(cv, old_clip);
    {
        /* the visible traces in words and as a table (WCAG 2.2 SC 1.1.1) */
        static double vals[HEM_A11Y_PLOT_SERIES][2048];
        const int na = nf < 2048 ? nf : 2048;
        static char names[HEM_A11Y_PLOT_SERIES][24];
        HemA11yPlot pl = {.title = phase ? "S-parameter phase" : "S-parameter magnitude",
                          .x_name = "frequency",
                          .x_unit = "Hz",
                          .x = sp->freq};
        for (int i = 0; i < sp->nports; ++i) {
            for (int j = 0; j < sp->nports && pl.ns < HEM_A11Y_PLOT_SERIES; ++j) {
                if (!trace_visible(app, i * sp->nports + j)) {
                    continue;
                }
                for (int f = 0; f < na; ++f) {
                    vals[pl.ns][f] = phase ? sp_phase(sp, f, i, j) : sp_db(sp, f, i, j);
                }
                snprintf(names[pl.ns], sizeof names[0], "S%d%d", i + 1, j + 1);
                pl.s[pl.ns] = (HemA11ySeries){.name = names[pl.ns],
                                              .unit = phase ? "\xc2\xb0" : "dB",
                                              .yd = vals[pl.ns],
                                              .n = na};
                pl.ns++;
            }
        }
        hem_a11y_ui_plot(ctx, b, &pl);
    }
    /* hover cursor */
    const struct nk_input *in = &ctx->input;
    if (in->mouse.pos.x >= l && in->mouse.pos.x <= r && in->mouse.pos.y >= t &&
        in->mouse.pos.y <= bt) {
        const double fx = f0 + (in->mouse.pos.x - l) / (r - l) * fspan;
        int best = 0;
        for (int f = 1; f < sp->nfreq; ++f) {
            if (fabs(sp->freq[f] - fx) < fabs(sp->freq[best] - fx)) {
                best = f;
            }
        }
        return best;
    }
    return -1;
}

static void smith_chart(App *app, struct nk_rect b, int hover_f) {
    struct nk_command_buffer *cv = nk_window_get_canvas(app->w->nk);
    const struct nk_user_font *sf = small_font(app->w->nk);
    const HemSParams *sp = &app->sim.sp;
    const float R = (b.w < b.h ? b.w : b.h) * 0.5f - S(HEM_UI_POLAR_MARGIN_SM);
    if (R < S(HEM_UI_S10)) {
        return;
    }
    const float cx = b.x + b.w * 0.5f, cy = b.y + b.h * 0.5f;
    nk_fill_circle(cv, nk_rect(cx - R, cy - R, 2 * R, 2 * R), hem_nk(HEM_COL_PLOT_WELL, 255));
    /* constant resistance circles: centre r/(1+r), radius 1/(1+r) */
    static const double rs[4] = {0.0, 0.5, 1.0, 2.0};
    for (int k = 0; k < 4; ++k) {
        const double c = rs[k] / (1.0 + rs[k]), rad = 1.0 / (1.0 + rs[k]);
        const float px = cx + (float)c * R, pr = (float)rad * R;
        nk_stroke_circle(cv, nk_rect(px - pr, cy - pr, 2 * pr, 2 * pr), HEM_UI_HAIRLINE_PX,
                         hem_nk(k == 0 ? GRID_2 : GRID, 255));
    }
    /* constant reactance arcs: centre (1, 1/x), radius 1/|x|, clipped to the unit circle */
    static const double xs[6] = {0.5, 1.0, 2.0, -0.5, -1.0, -2.0};
    for (int k = 0; k < 6; ++k) {
        float pts[2 * 96];
        int m = 0;
        const double rad = 1.0 / fabs(xs[k]);
        for (int s = 0; s < 96; ++s) {
            const double a = 2.0 * RS_PI * s / 95.0;
            const double u = 1.0 + rad * cos(a), v = 1.0 / xs[k] + rad * sin(a);
            if (u * u + v * v <= 1.0 + 1e-9) {
                pts[m++] = cx + (float)u * R;
                pts[m++] = cy - (float)v * R;
            } else if (m >= 4) {
                nk_stroke_polyline(cv, pts, m / 2, HEM_UI_HAIRLINE_PX, hem_nk(GRID, 255));
                m = 0;
            } else {
                m = 0;
            }
        }
        if (m >= 4) {
            nk_stroke_polyline(cv, pts, m / 2, HEM_UI_HAIRLINE_PX, hem_nk(GRID, 255));
        }
    }
    nk_stroke_line(cv, cx - R, cy, cx + R, cy, HEM_UI_HAIRLINE_PX, hem_nk(GRID_2, 255));
    text_at(cv, sf, cx - R, cy - S(HEM_UI_S2), "0", HEM_COL_TEXT_DIM, 0);
    text_at(cv, sf, cx + R, cy - S(HEM_UI_S2), "\xe2\x88\x9e", HEM_COL_TEXT_DIM, 2);
    /* reflection traces S_ii */
    const int nf = sp->nfreq;
    float *pts = trace_points(nf);
    for (int i = 0; pts && i < sp->nports; ++i) {
        const int idx = i * sp->nports + i;
        if (!trace_visible(app, idx)) {
            continue;
        }
        int m = 0;
        for (int f = 0; f < nf; ++f) {
            double u = sp->s[f][i][i][0], v = sp->s[f][i][i][1];
            const double mag = sqrt(u * u + v * v);
            if (mag > 1.0) {
                u /= mag;
                v /= mag;
            }
            pts[m++] = cx + (float)u * R;
            pts[m++] = cy - (float)v * R;
        }
        stroke_trace(cv, pts, m / 2, S(HEM_UI_STROKE_EMPH),
                     hem_nk(k_colors[idx % 6], HEM_A_TRACE_EMPH));
        if (hover_f >= 0 && hover_f < nf) {
            const float d = S(HEM_UI_POLAR_PEAK);
            nk_fill_circle(
                cv, nk_rect(pts[2 * hover_f] - d * 0.5f, pts[2 * hover_f + 1] - d * 0.5f, d, d),
                hem_nk(k_colors[idx % 6], 255));
        }
    }
}

static void sparams_view(App *app, struct nk_rect area) {
    struct nk_context *ctx = app->w->nk;
    HemSim *sim = &app->sim;
    if (!sim->has_scene || sim->scene.n_ports == 0) {
        empty_state(app, area, "No ports in this scene",
                    "Add lumped \"ports\" and an \"sparams\" sweep, "
                    "as in examples/parallel_plate_ports.json");
        return;
    }
    char buf[160];
    /* controls */
    nk_layout_row_template_begin(ctx, S(HEM_UI_PLOT_TOOL_H));
    nk_layout_row_template_push_static(ctx, S(HEM_UI_PLOT_TOOL_W_LG));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, S(HEM_UI_PLOT_TOOL_W_SM));
    nk_layout_row_template_push_static(ctx, S(HEM_UI_PLOT_TOOL_W_XS));
    nk_layout_row_template_end(ctx);
    if (sim->sweep_active) {
        if (hem_ui_button(ctx, "Cancel sweep", HEM_ICON_NONE, HEM_BTN_DANGER, HEM_COL_ACCENT,
                          app->w->scale)) {
            app->request_sweep_cancel = 1;
        }
        snprintf(buf, sizeof buf, "Driving port %d of %d (%s)", sim->sweep_port + 1, sim->sp.nports,
                 sim->sp.name[sim->sweep_port]);
        hem_ui_tag(ctx, buf, HEM_COL_WARN, 1, app->w->scale);
    } else {
        if (hem_ui_button(ctx, "Run sweep", HEM_ICON_PLAY, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                          app->w->scale)) {
            app->request_sweep = 1;
        }
        if (sim->sp_ready) {
            char fa[24], fb[24];
            hem_format_si(sim->sp.freq[0], "Hz", 3, 1, fa, sizeof fa);
            hem_format_si(sim->sp.freq[sim->sp.nfreq - 1], "Hz", 3, 1, fb, sizeof fb);
            snprintf(buf, sizeof buf, "%d ports, %d points, %s to %s", sim->sp.nports,
                     sim->sp.nfreq, fa, fb);
        } else if (sim->scene.sparams.nfreq < 1) {
            snprintf(buf, sizeof buf, "The scene needs an \"sparams\" sweep (start, stop, points)");
        } else {
            snprintf(buf, sizeof buf, "One run per port; %d ports", sim->scene.n_ports);
        }
        hem_ui_label(ctx, buf, HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    }
    const int can_export = sim->sp_ready && !sim->sweep_active;
    if (can_export) {
        if (hem_ui_button(ctx, "Touchstone", HEM_ICON_EXPORT, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->w->scale)) {
            app->request_export_sp = 1;
        }
        if (hem_ui_button(ctx, "CSV", HEM_ICON_EXPORT, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->w->scale)) {
            app->request_export_sp = 2;
        }
    } else {
        nk_spacing(ctx, 2);
    }
    const struct nk_rect c = nk_window_get_content_region(ctx);
    const float used = nk_widget_bounds(ctx).y - c.y;
    nk_layout_row_dynamic(ctx, c.h - used - S(HEM_UI_S1), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    if (!sim->sp_ready) {
        hem_ui_state(app->w->nk, b, sim->sweep_active ? HEM_UI_STATE_LOADING : HEM_UI_STATE_EMPTY,
                     sim->sweep_active ? "Sweep running" : "No S-parameters yet",
                     sim->sweep_active ? "Results appear when every port has been driven"
                                       : "Press Run sweep to drive each port in turn");
        return;
    }
    const HemSParams *sp = &sim->sp;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    /* legend rows at the bottom (wrapping when many ports): click to toggle */
    const float row_h = S(HEM_UI_LEGEND_ROW);
    const struct nk_user_font *f = ctx->style.font;
    const float lx0 = b.x + S(HEM_UI_PLOT_AXIS_W);
    int leg_rows = 1;
    for (int pass = 0; pass < 2; ++pass) {
        float lx = lx0;
        int row = 0;
        for (int i = 0; i < sp->nports; ++i) {
            for (int j = 0; j < sp->nports; ++j) {
                const int idx = i * sp->nports + j;
                if (idx >= 32) {
                    continue;
                }
                snprintf(buf, sizeof buf, "S%d%d", i + 1, j + 1);
                const float w = S(HEM_UI_LEGEND_TEXT_X_SM) + text_w(f, buf) + S(HEM_UI_S4);
                if (lx > lx0 && lx + w > b.x + b.w) {
                    lx = lx0;
                    ++row;
                }
                if (pass == 1) {
                    const float ly = b.y + b.h - (float)(leg_rows - row) * row_h + row_h * 0.5f;
                    const struct nk_rect hit = nk_rect(lx, ly - row_h * 0.5f, w, row_h);
                    const int vis = trace_visible(app, idx);
                    nk_fill_rect(cv,
                                 nk_rect(lx, ly - S(HEM_UI_LEGEND_SWATCH_H * 0.5f),
                                         S(HEM_UI_LEGEND_SWATCH_W_SM), S(HEM_UI_LEGEND_SWATCH_H)),
                                 HEM_UI_R_SWATCH, hem_nk(k_colors[idx % 6], vis ? 255 : 60));
                    text_at(cv, f, lx + S(HEM_UI_LEGEND_TEXT_X_SM), ly, buf,
                            vis ? HEM_COL_TEXT : HEM_COL_TEXT_DIM, 0);
                    if (hem_ui_clicked(ctx, hit)) {
                        app->sp_hidden ^= 1u << idx;
                    }
                }
                lx += w;
            }
        }
        leg_rows = row + 1;
    }
    const float leg_h = row_h * (float)leg_rows;
    /* plots: magnitude (top) and phase (bottom) on the left, Smith chart on the right */
    const float body_h = b.h - leg_h - S(HEM_UI_S1);
    const float smith_w = body_h < b.w * 0.42f ? body_h : b.w * 0.42f;
    const float pw = b.w - smith_w - S(HEM_UI_S3);
    double lo = 0.0;
    for (int fi = 0; fi < sp->nfreq; ++fi) {
        for (int i = 0; i < sp->nports; ++i) {
            for (int j = 0; j < sp->nports; ++j) {
                if (trace_visible(app, i * sp->nports + j)) {
                    const double v = sp_db(sp, fi, i, j);
                    lo = v < lo ? v : lo;
                }
            }
        }
    }
    lo = lo < -60.0 ? -60.0 : 10.0 * floor(lo / 10.0 - 0.001);
    if (lo > -10.0) {
        lo = -10.0;
    }
    const int h1 = xy_plot(app, nk_rect(b.x, b.y, pw, body_h * 0.58f), 0, lo, 0.0,
                           lo < -30.0 ? 10.0 : 5.0, "dB");
    const int h2 = xy_plot(app, nk_rect(b.x, b.y + body_h * 0.58f, pw, body_h * 0.42f), 1, -180.0,
                           180.0, 90.0, "deg");
    const int hover = h1 >= 0 ? h1 : h2;
    smith_chart(app, nk_rect(b.x + pw + S(HEM_UI_S3), b.y, smith_w, body_h), hover);
    {
        const char *pre = "";
        hem_si_prefix(sp->freq[sp->nfreq - 1], &pre);
        char unit[16];
        snprintf(unit, sizeof unit, "%sHz", pre);
        text_at(cv, small_font(ctx), b.x + pw * 0.5f + S(HEM_UI_GAUGE_UNIT_X),
                b.y + body_h * 0.58f - S(HEM_UI_GAUGE_UNIT_Y), unit, HEM_COL_TEXT_DIM, 1);
    }
    if (hover >= 0) {
        /* readout box */
        const struct nk_user_font *mf = hem_theme_font_mono() ? hem_theme_font_mono() : f;
        float bx = ctx->input.mouse.pos.x + S(HEM_UI_POINTER_GAP),
              by = ctx->input.mouse.pos.y + S(HEM_UI_POINTER_GAP);
        int rows = 1;
        for (int k = 0; k < sp->nports * sp->nports && k < 32; ++k) {
            rows += trace_visible(app, k);
        }
        const float bw = S(HEM_UI_TIP_W), bh = S(HEM_UI_TIP_ROW) * (float)rows + S(HEM_UI_S2);
        if (bx + bw > b.x + b.w) {
            bx -= bw + S(HEM_UI_TIP_FLIP);
        }
        if (by + bh > b.y + b.h) {
            by -= bh + S(HEM_UI_TIP_FLIP);
        }
        nk_fill_rect(cv, nk_rect(bx, by, bw, bh), S(HEM_UI_R_CHIP),
                     hem_nk(HEM_COL_HEADER, HEM_A_POPOVER));
        hem_format_si(sp->freq[hover], "Hz", 4, 0, buf, sizeof buf);
        float yy = by + S(HEM_UI_TIP_TEXT_Y);
        text_at(cv, mf, bx + S(HEM_UI_S2), yy, buf, HEM_COL_TITLE, 0);
        for (int i = 0; i < sp->nports; ++i) {
            for (int j = 0; j < sp->nports; ++j) {
                const int idx = i * sp->nports + j;
                if (idx >= 32 || !trace_visible(app, idx)) {
                    continue;
                }
                yy += S(HEM_UI_TIP_ROW);
                char mag[24], ph[24];
                hem_format_fixed(sp_db(sp, hover, i, j), 2, "dB", 0, mag, sizeof mag);
                hem_format_fixed(sp_phase(sp, hover, i, j), 1, "\xc2\xb0", 0, ph, sizeof ph);
                hem_text_pad_left(mag, sizeof mag, 10); /* columns line up in the mono font */
                hem_text_pad_left(ph, sizeof ph, 7);
                snprintf(buf, sizeof buf, "S%d%d %s %s", i + 1, j + 1, mag, ph);
                text_at(cv, mf, bx + S(HEM_UI_S2), yy, buf, k_colors[idx % 6], 0);
            }
        }
    }
}

/* ------------------------------------------------------------------ entry */

void hem_results_view(App *app) {
    if (app->w->view_mode == 0) {
        return;
    }
    struct nk_context *ctx = app->w->nk;
    const HemRect v = app->w->r_view;
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(S(HEM_UI_S4), S(HEM_UI_S3)));
    if (nk_begin(ctx, "results", rr(v), NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_BACKGROUND)) {
        const struct nk_user_font *tf =
            hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
        /* the title shares the tabs' row, right of them, while there is room, else goes
         * under them */
        const HemRect tabs = hem_results_tabs_rect(app);
        const float room = v.x + v.w - S(HEM_UI_INSET) - (tabs.x + tabs.w + S(HEM_UI_GAP));
        if (room < S(HEM_UI_RESULTS_TABS_MIN)) {
            nk_layout_row_dynamic(ctx, tabs.h, 1);
            nk_spacing(ctx, 1);
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_TITLE), 1);
        } else {
            nk_layout_row_begin(ctx, NK_STATIC, S(HEM_UI_ROW_TITLE), 2);
            nk_layout_row_push(ctx, tabs.x + tabs.w + S(HEM_UI_GAP) - (v.x + S(HEM_UI_S4)));
            nk_spacing(ctx, 1);
            nk_layout_row_push(ctx, room);
        }
        struct nk_rect tb;
        if (nk_widget(&tb, ctx) != NK_WIDGET_INVALID) {
            text_at(nk_window_get_canvas(ctx), tf, tb.x, tb.y + tb.h * 0.5f,
                    app->w->view_mode == HEM_VIEW_SKETCH ? hem_sketch_view_title(app)
                    : app->w->view_mode == 1             ? "Far-field RCS"
                    : app->w->view_mode == 4             ? "Photons"
                    : app->w->view_mode == 5             ? "Sound"
                    : app->w->view_mode == 6             ? "Flow"
                    : app->w->view_mode == 7             ? "Structures"
                                                         : "S-parameters",
                    HEM_COL_TITLE, 0);
        }
        if (room >= S(HEM_UI_RESULTS_TABS_MIN)) {
            nk_layout_row_end(ctx);
        }
        const struct nk_rect area = nk_window_get_content_region(ctx);
        if (app->w->view_mode == 1) {
            far_field_view(app, area);
        } else if (app->w->view_mode == 4) {
            hem_photons_draw(app, area);
        } else if (app->w->view_mode == 5) {
            hem_sound_draw(app, area);
        } else if (app->w->view_mode == 6) {
            hem_flow_draw(app, area);
        } else if (app->w->view_mode == 7) {
            hem_struct_draw(app, area);
        } else if (app->w->view_mode == HEM_VIEW_SKETCH) {
            hem_sketch_view_draw(app, area);
        } else {
            sparams_view(app, area);
        }
    }
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}
