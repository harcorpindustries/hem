/*
 * Sound view (see sound_view.h). Drawn with Nuklear primitives in the style of the other results
 * views: a run bar, the pressure over time above the spectrum, and a side bar with the room
 * acoustics per octave. Traces are reduced to one minimum and maximum per pixel column, so a
 * long response draws in a few hundred segments.
 */
#include "app/sound_view.h"

#include "acoustics/acoustics.h"
#include "app/a11y_ui.h"
#include "app/app.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "io/si_units.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(x)     ((x) * app->w->scale)
#define NO_BG    hem_nk(HEM_COL_NONE, 0)
#define WELL     HEM_COL_PLOT_WELL
#define GRID     HEM_COL_PLOT_GRID
#define GRID_2   HEM_COL_PLOT_GRID_2
#define TRACE    k_traces[0] /* the first trace colour of theme.h */
#define TRACE2   k_traces[2] /* the third */
#define SV_PI    3.14159265358979323846
#define MAX_COLS 1200

static const unsigned k_traces[HEM_TRACE_COUNT] = HEM_TRACE_COLORS;

void hem_sound_init(HemSoundView *sv) {
    memset(sv, 0, sizeof *sv);
    sv->cached_probe = -1;
}

/* ------------------------------------------------------------------ data */

/* The first acoustics module of the app's world (its name in *name), or NULL. */
static void *module(App *app, const char **name) {
    HemWorld *w = app->world.w;
    for (int m = 0; w && m < hem_world_module_count(w); ++m) {
        void *st = ac_world_module(w, m, name);
        if (st) {
            return st;
        }
    }
    return NULL;
}

int hem_sound_probes(App *app, const char **out, int max) {
    const char *name = NULL;
    void *st = module(app, &name);
    const AcConfig *cfg = st ? ac_module_config(st) : NULL;
    int n = 0;
    for (int i = 0; cfg && i < cfg->nprobe && n < max; ++i) {
        out[n++] = cfg->probe[i].name;
    }
    return cfg ? cfg->nprobe : 0;
}

static const double *series(App *app, size_t *n, double *dt) {
    const char *name = NULL;
    void *st = module(app, &name);
    const AcConfig *cfg = st ? ac_module_config(st) : NULL;
    *n = 0;
    if (!cfg || cfg->nprobe == 0) {
        return NULL;
    }
    HemSoundView *sv = &app->sv;
    if (sv->probe < 0 || sv->probe >= cfg->nprobe) {
        sv->probe = 0;
    }
    return ac_module_probe_series(st, sv->probe, n, dt);
}

/* The spectrum and room acoustics again when the series grew (at most every half second
 * while it runs). */
static void refresh(App *app, const double *s, size_t n, double dt) {
    HemSoundView *sv = &app->sv;
    if (sv->cached_probe == sv->probe && sv->cached_n == n) {
        return;
    }
    sv->cached_probe = sv->probe;
    sv->cached_n = n;
    sv->serial = app->world.serial;
    const double fmax = 0.45 / dt, fmin = fmax / 1000.0 > 10.0 ? fmax / 1000.0 : 10.0;
    /* the transform at log-spaced frequencies, on at most 20000 samples (decimated) */
    const size_t step = n > 20000 ? n / 20000 + 1 : 1;
    for (int k = 0; k < HEM_SV_POINTS; ++k) {
        const double f = fmin * pow(fmax / fmin, (double)k / (HEM_SV_POINTS - 1));
        double re = 0.0, im = 0.0;
        for (size_t i = 0; i < n; i += step) {
            const double a = -2.0 * SV_PI * f * (double)(i + 1) * dt;
            re += s[i] * cos(a);
            im += s[i] * sin(a);
        }
        re *= dt * (double)step;
        im *= dt * (double)step;
        const double m = sqrt(re * re + im * im);
        sv->f[k] = f;
        sv->db[k] = m > 0.0 ? 20.0 * log10(m / AC_P_REF) : -200.0;
    }
    sv->have_room = ac_room_metrics(s, n, dt, 0.0, 1, &sv->broadband) == 0;
    sv->nbands = 0;
    static const double k_oct[HEM_SV_BANDS] = {63, 125, 250, 500, 1000, 2000, 4000, 8000};
    for (int b = 0; sv->have_room && b < HEM_SV_BANDS; ++b) {
        if (ac_room_metrics(s, n, dt, k_oct[b], 1, &sv->band[sv->nbands]) == 0) {
            ++sv->nbands;
        }
    }
}

/* ------------------------------------------------------------------ drawing */

static const struct nk_user_font *small_font(struct nk_context *ctx) {
    const struct nk_user_font *f = hem_theme_font_small();
    return f ? f : ctx->style.font;
}

static float text_w(const struct nk_user_font *f, const char *s) {
    return f->width(f->userdata, f->height, s, (int)strlen(s));
}

/* While set, text_at's text is also a label for screen readers (the room acoustics table). */
static struct nk_context *g_say;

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

/* the shared empty state: centred, and ended with an ellipsis in a narrow view */
static void empty_state(App *app, struct nk_rect area, const char *title, const char *hint) {
    hem_ui_state(app->w->nk, area, HEM_UI_STATE_EMPTY, title, hint);
}

/* A plot frame with its axes; returns the inner rectangle (l, t, r, b). */
static void frame(App *app, struct nk_rect b, const char *title, float *l, float *t, float *r,
                  float *bt) {
    struct nk_command_buffer *cv = nk_window_get_canvas(app->w->nk);
    *l = b.x + S(HEM_UI_PLOT_AXIS_W_LG);
    *r = b.x + b.w - S(HEM_UI_S3);
    *t = b.y + S(HEM_UI_PLOT_TOP);
    *bt = b.y + b.h - S(HEM_UI_PLOT_TOP);
    nk_fill_rect(cv, nk_rect(*l, *t, *r - *l, *bt - *t), S(HEM_UI_S1), hem_nk(WELL, 255));
    text_at(cv, small_font(app->w->nk), *l, b.y + S(HEM_UI_PLOT_TITLE_Y), title, HEM_COL_TEXT, 0);
}

/* The pressure over time: min / max per pixel column. Returns the hovered sample or -1. */
static long time_plot(App *app, struct nk_rect b, const double *s, size_t n, double dt) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *sf = small_font(ctx);
    const int db = app->sv.log_time;
    float l, t, r, bt;
    frame(app, b, db ? "Level over time (dB re 20 \xc2\xb5Pa)" : "Pressure over time (Pa)", &l, &t,
          &r, &bt);
    double lo = 0.0, hi = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double v = db ? (s[i] != 0.0 ? 20.0 * log10(fabs(s[i]) / AC_P_REF) : -100.0) : s[i];
        lo = i == 0 || v < lo ? v : lo;
        hi = i == 0 || v > hi ? v : hi;
    }
    if (db) {
        lo = fmax(lo, hi - 80.0);
    } else {
        const double m = fmax(fabs(lo), fabs(hi));
        lo = -m;
        hi = m;
    }
    if (!(hi > lo)) {
        hi = lo + 1.0;
    }
    const double T = (double)n * dt;
    char buf[64];
    for (int k = 0; k <= 4; ++k) {
        const float y = bt - (float)k / 4.0f * (bt - t);
        nk_stroke_line(cv, l, y, r, y, HEM_UI_HAIRLINE_PX,
                       hem_nk(k == 2 && !db ? GRID_2 : GRID, 255));
        hem_format_number(lo + (hi - lo) * k / 4.0, 3, buf, sizeof buf);
        text_at(cv, sf, l - S(HEM_UI_PLOT_TICK_GAP), y, buf, HEM_COL_TEXT_DIM, 2);
    }
    for (int k = 0; k <= 5; ++k) {
        const float x = l + (float)k / 5.0f * (r - l);
        nk_stroke_line(cv, x, t, x, bt, HEM_UI_HAIRLINE_PX, hem_nk(GRID, 255));
        hem_format_si(T * k / 5.0, "s", 3, 0, buf, sizeof buf);
        /* the last time ends at the frame's right edge instead of running past the view */
        text_at(cv, sf, x, bt + S(HEM_UI_PLOT_TICK_Y), buf, HEM_COL_TEXT_DIM, k == 5 ? 2 : 1);
    }
    int cols = (int)(r - l);
    cols = cols > MAX_COLS ? MAX_COLS : (cols < 2 ? 2 : cols);
    float pts[4 * MAX_COLS];
    int m = 0;
    for (int c = 0; c < cols && n > 0; ++c) {
        const size_t a = (size_t)((double)c / cols * (double)n);
        size_t e = (size_t)((double)(c + 1) / cols * (double)n);
        e = e > a ? e : a + 1;
        e = e < n ? e : n;
        double mn = 0.0, mx = 0.0;
        for (size_t i = a; i < e; ++i) {
            const double v = db ? (s[i] != 0.0 ? 20.0 * log10(fabs(s[i]) / AC_P_REF) : lo) : s[i];
            mn = i == a || v < mn ? v : mn;
            mx = i == a || v > mx ? v : mx;
        }
        const float x = l + ((float)c + 0.5f) / (float)cols * (r - l);
        const float y0 = bt - (float)((fmax(mn, lo) - lo) / (hi - lo)) * (bt - t);
        const float y1 = bt - (float)((fmax(mx, lo) - lo) / (hi - lo)) * (bt - t);
        pts[m++] = x;
        pts[m++] = y0;
        pts[m++] = x;
        pts[m++] = y1;
    }
    if (m >= 4) {
        nk_stroke_polyline(cv, pts, m / 2, S(HEM_UI_STROKE_FINE), hem_nk(TRACE, HEM_A_TRACE));
    }
    const struct nk_input *in = &ctx->input;
    if (n > 0 && in->mouse.pos.x >= l && in->mouse.pos.x <= r && in->mouse.pos.y >= t &&
        in->mouse.pos.y <= bt) {
        const long i = (long)((in->mouse.pos.x - l) / (r - l) * (double)n);
        return i < 0 ? 0 : (i >= (long)n ? (long)n - 1 : i);
    }
    return -1;
}

/* The spectrum on a log frequency axis. Returns the hovered point or -1. */
static int spectrum_plot(App *app, struct nk_rect b) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *sf = small_font(ctx);
    const HemSoundView *sv = &app->sv;
    float l, t, r, bt;
    frame(app, b, "Spectrum (dB re 20 \xc2\xb5Pa/Hz)", &l, &t, &r, &bt);
    double hi = -200.0;
    for (int k = 0; k < HEM_SV_POINTS; ++k) {
        hi = fmax(hi, sv->db[k]);
    }
    hi = 10.0 * ceil(hi / 10.0);
    const double lo = hi - 60.0;
    const double f0 = sv->f[0], f1 = sv->f[HEM_SV_POINTS - 1];
    char buf[64];
    for (int k = 0; k <= 6; ++k) {
        const float y = bt - (float)k / 6.0f * (bt - t);
        nk_stroke_line(cv, l, y, r, y, HEM_UI_HAIRLINE_PX, hem_nk(GRID, 255));
        hem_format_fixed(lo + 10.0 * k, 0, "", 0, buf, sizeof buf);
        text_at(cv, sf, l - S(HEM_UI_PLOT_TICK_GAP), y, buf, HEM_COL_TEXT_DIM, 2);
    }
    /* decades by an integer exponent: with a float counter, f0 <= 0 never ended the loop */
    const int e0 = f0 > 0.0 ? (int)floor(log10(f0)) : 0;
    const int e1 = f0 > 0.0 && f1 > f0 ? (int)floor(log10(f1)) : e0 - 1;
    for (int e = e0; e <= e1; ++e) {
        const double d = pow(10.0, e);
        for (int k = 1; k < 10; ++k) {
            const double f = d * k;
            if (f < f0 || f > f1) {
                continue;
            }
            const float x = l + (float)(log(f / f0) / log(f1 / f0)) * (r - l);
            nk_stroke_line(cv, x, t, x, bt, HEM_UI_HAIRLINE_PX,
                           hem_nk(k == 1 ? GRID_2 : GRID, 255));
            if (k == 1) {
                hem_format_si(f, "Hz", 3, 0, buf, sizeof buf);
                text_at(cv, sf, x, bt + S(HEM_UI_PLOT_TICK_Y), buf, HEM_COL_TEXT_DIM, 1);
            }
        }
    }
    float pts[2 * HEM_SV_POINTS];
    for (int k = 0; k < HEM_SV_POINTS; ++k) {
        double y = (sv->db[k] - lo) / (hi - lo);
        y = y < -0.02 ? -0.02 : (y > 1.02 ? 1.02 : y);
        pts[2 * k] = l + (float)k / (HEM_SV_POINTS - 1) * (r - l);
        pts[2 * k + 1] = bt - (float)y * (bt - t);
    }
    const struct nk_rect old_clip = cv->clip;
    nk_push_scissor(cv, nk_rect(l, t, r - l, bt - t));
    nk_stroke_polyline(cv, pts, HEM_SV_POINTS, S(HEM_UI_STROKE_TRACE), hem_nk(TRACE2, HEM_A_MARK));
    nk_push_scissor(cv, old_clip);
    const struct nk_input *in = &ctx->input;
    if (in->mouse.pos.x >= l && in->mouse.pos.x <= r && in->mouse.pos.y >= t &&
        in->mouse.pos.y <= bt) {
        const int k = (int)((in->mouse.pos.x - l) / (r - l) * (HEM_SV_POINTS - 1) + 0.5f);
        return k < 0 ? 0 : (k >= HEM_SV_POINTS ? HEM_SV_POINTS - 1 : k);
    }
    return -1;
}

static void cell(struct nk_command_buffer *cv, const struct nk_user_font *f, float x, float y,
                 double v, int decimals, unsigned col) {
    char buf[32];
    if (isfinite(v)) {
        hem_format_fixed(v, decimals, "", 0, buf, sizeof buf);
    } else {
        snprintf(buf, sizeof buf, "\xe2\x80\x94"); /* an em dash: the decay is too short */
    }
    text_at(cv, f, x, y, buf, col, 2);
}

/* The room acoustics per band, in a table. */
static void room_table(App *app, struct nk_rect b) {
    struct nk_command_buffer *cv = nk_window_get_canvas(app->w->nk);
    const struct nk_user_font *sf = small_font(app->w->nk);
    const HemSoundView *sv = &app->sv;
    nk_fill_rect(cv, b, S(HEM_UI_R_CHIP), hem_nk(HEM_COL_HEADER, HEM_A_CARD));
    text_at(cv, app->w->nk->style.font, b.x + S(HEM_UI_CARD_INSET), b.y + S(HEM_UI_CARD_TITLE_Y),
            "Room acoustics", HEM_COL_TITLE, 0);
    if (!sv->have_room) {
        text_at(cv, sf, b.x + S(HEM_UI_CARD_INSET), b.y + S(HEM_UI_CARD_BODY_Y),
                "Needs a recorded response", HEM_COL_TEXT_DIM, 0);
        return;
    }
    static const char *const heads[5] = {"Band", "EDT s", "T30 s", "C80 dB", "D50"};
    const float col_w = (b.w - S(HEM_UI_S5)) / 5.0f;
    float y = b.y + S(HEM_UI_CARD_BODY_Y);
    for (int c = 0; c < 5; ++c) {
        text_at(cv, sf, b.x + S(HEM_UI_CARD_INSET) + col_w * (float)(c + 1) - S(HEM_UI_S1), y,
                heads[c], HEM_COL_TEXT_DIM, 2);
    }
    for (int k = -1; k < sv->nbands; ++k) {
        y += S(HEM_UI_CARD_ROW);
        if (y > b.y + b.h - S(HEM_UI_S2)) {
            break;
        }
        const AcRoomMetrics *m = k < 0 ? &sv->broadband : &sv->band[k];
        char label[24];
        if (k < 0) {
            snprintf(label, sizeof label, "All");
        } else {
            hem_format_si(m->centre, "Hz", 3, 0, label, sizeof label);
        }
        const unsigned col = k < 0 ? HEM_COL_TITLE : HEM_COL_TEXT;
        text_at(cv, sf, b.x + S(HEM_UI_CARD_INSET) + col_w - S(HEM_UI_S1), y, label, col, 2);
        const double t30 = isfinite(m->t30) ? m->t30 : m->t20;
        cell(cv, sf, b.x + S(HEM_UI_CARD_INSET) + col_w * 2 - S(HEM_UI_S1), y, m->edt, 3, col);
        cell(cv, sf, b.x + S(HEM_UI_CARD_INSET) + col_w * 3 - S(HEM_UI_S1), y, t30, 3, col);
        cell(cv, sf, b.x + S(HEM_UI_CARD_INSET) + col_w * 4 - S(HEM_UI_S1), y, m->c80, 1, col);
        cell(cv, sf, b.x + S(HEM_UI_CARD_INSET) + col_w * 5 - S(HEM_UI_S1), y, m->d50, 2, col);
    }
}

void hem_sound_draw(App *app, struct nk_rect area) {
    struct nk_context *ctx = app->w->nk;
    HemWorldRun *wr = &app->world;
    char buf[768];
    /* the run bar: run / pause the world, its state and time */
    nk_layout_row_template_begin(ctx, S(HEM_UI_PLOT_TOOL_H));
    nk_layout_row_template_push_static(ctx, S(HEM_UI_PLOT_TOOL_W));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, S(HEM_UI_PLOT_TOOL_W));
    nk_layout_row_template_end(ctx);
    const int can_run =
        wr->state == HEM_WR_READY || wr->state == HEM_WR_PAUSED || wr->state == HEM_WR_RUNNING;
    if (hem_ui_button(ctx, wr->state == HEM_WR_RUNNING ? "Pause" : "Run world",
                      wr->state == HEM_WR_RUNNING ? HEM_ICON_PAUSE : HEM_ICON_PLAY,
                      can_run ? HEM_BTN_PRIMARY : HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale) &&
        can_run) {
        app->request_world_run = 1;
    }
    char tbuf[32];
    hem_format_si(hem_world_run_time(wr), "s", 4, 0, tbuf, sizeof tbuf);
    if (wr->state == HEM_WR_ERROR) {
        snprintf(buf, sizeof buf, "%.500s", wr->error);
    } else {
        snprintf(buf, sizeof buf, "%s  \xc2\xb7  t = %s", hem_world_run_state_name(wr->state),
                 tbuf);
    }
    hem_ui_label(ctx, buf, wr->state == HEM_WR_ERROR ? HEM_COL_ALERT : HEM_COL_TEXT_DIM,
                 NK_TEXT_LEFT);
    if (hem_ui_button(ctx, "Rebuild", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        app->request_world_build = 1;
    }
    const struct nk_rect c = nk_window_get_content_region(ctx);
    const float used = nk_widget_bounds(ctx).y - c.y;
    nk_layout_row_dynamic(ctx, c.h - used - S(HEM_UI_S1), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    (void)area;
    const char *mname = NULL;
    if (!module(app, &mname)) {
        empty_state(app, b, "No sound in this scene",
                    "Add an acoustics module (World \xe2\x96\xb8 Physics) with a probe, as in "
                    "examples/world/acoustics_room.json");
        return;
    }
    size_t n = 0;
    double dt = 0.0;
    const double *s = series(app, &n, &dt);
    if (!s || n < 2) {
        empty_state(app, b, "No sound recorded yet",
                    "Run the world; the module's probes record the pressure every step");
        return;
    }
    refresh(app, s, n, dt);
    {
        /* the plots in words and as tables (WCAG 2.2 SC 1.1.1) */
        const AcConfig *cf = ac_module_config(module(app, &mname));
        const char *pn = cf && app->sv.probe < cf->nprobe ? cf->probe[app->sv.probe].name : "probe";
        HemA11yPlot tp = {.title = "Pressure over time",
                          .x_name = "time",
                          .x_unit = "s",
                          .x0 = dt,
                          .dx = dt,
                          .ns = 1};
        tp.s[0] = (HemA11ySeries){.name = pn, .unit = "Pa", .yd = s, .n = (int)n};
        hem_a11y_ui_plot(ctx, b, &tp);
        HemA11yPlot fp = {.title = "Spectrum",
                          .x_name = "frequency",
                          .x_unit = "Hz",
                          .x = app->sv.f,
                          .ns = 1,
                          .note = "Levels in dB re 20 micropascals per hertz"};
        fp.s[0] = (HemA11ySeries){.name = pn, .unit = "dB", .yd = app->sv.db, .n = HEM_SV_POINTS};
        hem_a11y_ui_plot(ctx, b, &fp);
    }
    /* the probe's name and sample count, the plots, and the room acoustics at the side */
    const float side = b.w > S(HEM_UI_SOUND_BREAK) ? S(HEM_UI_SOUND_SIDE_W) : 0.0f;
    const struct nk_rect plots = nk_rect(b.x, b.y, b.w - side - (side > 0 ? S(HEM_UI_S3) : 0), b.h);
    const int show = app->sv.show;
    long hover_t = -1;
    int hover_f = -1;
    if (show == 0) {
        const float hh = plots.h * 0.5f;
        hover_t =
            time_plot(app, nk_rect(plots.x, plots.y, plots.w, hh - S(HEM_UI_PLOT_GAP)), s, n, dt);
        hover_f = spectrum_plot(app, nk_rect(plots.x, plots.y + hh, plots.w, hh));
    } else if (show == 1) {
        hover_t = time_plot(app, plots, s, n, dt);
    } else {
        hover_f = spectrum_plot(app, plots);
    }
    if (side > 0) {
        g_say = ctx; /* the table's text is read out too */
        room_table(app, nk_rect(b.x + b.w - side, b.y, side, b.h));
        g_say = NULL;
    }
    /* hover readout */
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *mf = small_font(ctx);
    const AcConfig *cfg = ac_module_config(module(app, &mname));
    const char *pname = cfg && app->sv.probe < cfg->nprobe ? cfg->probe[app->sv.probe].name : "";
    if (hover_t >= 0) {
        char ta[32], pa[32];
        hem_format_si((double)(hover_t + 1) * dt, "s", 4, 0, ta, sizeof ta);
        hem_format_si(s[hover_t], "Pa", 4, 0, pa, sizeof pa);
        snprintf(buf, sizeof buf, "%s.%s  t = %s  p = %s", mname, pname, ta, pa);
    } else if (hover_f >= 0) {
        char fa[32], da[32];
        hem_format_si(app->sv.f[hover_f], "Hz", 4, 0, fa, sizeof fa);
        hem_format_fixed(app->sv.db[hover_f], 1, "dB", 0, da, sizeof da);
        snprintf(buf, sizeof buf, "%s.%s  f = %s  %s", mname, pname, fa, da);
    } else {
        char ra[32];
        hem_format_si(1.0 / dt, "Hz", 4, 1, ra, sizeof ra);
        snprintf(buf, sizeof buf, "%s.%s  \xc2\xb7  %zu samples at %s", mname, pname, n, ra);
    }
    text_at(cv, mf, plots.x + plots.w - S(HEM_UI_S3), plots.y + S(HEM_UI_PLOT_TITLE_Y), buf,
            HEM_COL_TEXT, 2);
}

/* ------------------------------------------------------------------ exports */

int hem_sound_export(App *app, int what, const char *path) {
    const char *mname = NULL;
    void *st = module(app, &mname);
    size_t n = 0;
    double dt = 0.0;
    const double *s = series(app, &n, &dt);
    if (!st || !s || n == 0) {
        return -1;
    }
    char err[256] = "";
    if (what == 1) {
        double *y = NULL;
        size_t ny = 0;
        if (ac_auralise(s, n, dt, 48000.0, NULL, 0, 0.0, &y, &ny, err, sizeof err) != 0) {
            return -1;
        }
        double peak = 0.0;
        for (size_t i = 0; i < ny; ++i) {
            peak = fmax(peak, fabs(y[i]));
        }
        float *f = (float *)malloc((ny ? ny : 1) * sizeof(float));
        for (size_t i = 0; f && i < ny; ++i) {
            f[i] = (float)(peak > 0.0 ? 0.891 * y[i] / peak : 0.0);
        }
        const int rc = f ? ac_wav_write(path, f, ny, 1, 48000.0, 0, err, sizeof err) : -1;
        free(f);
        free(y);
        return rc;
    }
    FILE *fp = fopen(path, "w");
    if (!fp) {
        return -1;
    }
    if (what == 0) {
        fprintf(fp, "time_s,pressure_pa\n");
        for (size_t i = 0; i < n; ++i) {
            fprintf(fp, "%.9g,%.9g\n", (double)(i + 1) * dt, s[i]);
        }
    } else {
        refresh(app, s, n, dt);
        const HemSoundView *sv = &app->sv;
        fprintf(fp, "band_hz,edt_s,t20_s,t30_s,c50_db,c80_db,d50,centre_time_s\n");
        for (int k = -1; k < sv->nbands; ++k) {
            const AcRoomMetrics *m = k < 0 ? &sv->broadband : &sv->band[k];
            fprintf(fp, "%g,%.6g,%.6g,%.6g,%.4g,%.4g,%.4g,%.6g\n", k < 0 ? 0.0 : m->centre, m->edt,
                    m->t20, m->t30, m->c50, m->c80, m->d50, m->ts);
        }
    }
    return fclose(fp) == 0 ? 0 : -1;
}
