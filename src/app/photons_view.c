/*
 * Photons view (see photons_view.h). Drawn with Nuklear primitives in the style of the other
 * results views: a recessed well with the detector plane, where photons appear one by one and
 * build up the pattern, a histogram along the detector against the curve the wave predicts,
 * and a side bar with the numbers. The draw list is limited to 16-bit indices, so the pattern
 * is shown as a coarse density grid plus the most recent photons as dots.
 */
#include "app/photons_view.h"

#include "app/a11y_ui.h"
#include "app/app.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "io/si_units.h"
#include "fdtd/photons.h"
#include "hem/hem.h"
#include "io/slice_image.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(x)        ((x) * app->w->scale)
#define NO_BG       hem_nk(HEM_COL_NONE, 0)
#define WELL        HEM_COL_WELL
#define GRID        HEM_COL_GRID
#define GRID_2      HEM_COL_GRID_2
#define DOT         HEM_COL_PHOTON
#define RECENT_DOTS 400  /* newest photons drawn as dots */
#define GRID_CELLS  2400 /* most density cells drawn */

void hem_photons_init(HemPhotonView *pv) {
    memset(pv, 0, sizeof *pv);
    pv->anim_s = 6.0;
    pv->t_anim0 = -1.0;
}

void hem_photons_free(HemPhotonView *pv) {
    free(pv->flux);
    free(pv->dft);
    free(pv->hits);
    const double anim = pv->anim_s;
    const int det = pv->detector, show = pv->show_flux;
    hem_photons_init(pv);
    pv->anim_s = anim;
    pv->detector = det;
    pv->show_flux = show;
}

/* ------------------------------------------------------------------ data */

static int detector_count(const HemFdtdSetup *s) {
    int n = 0;
    for (uint32_t i = 0; i < s->nmon; ++i) {
        n += s->mon[i].photon;
    }
    return n;
}

static int detector_monitor(const HemFdtdSetup *s, int d) {
    int k = 0;
    for (uint32_t i = 0; i < s->nmon; ++i) {
        if (s->mon[i].photon && k++ == d) {
            return (int)i;
        }
    }
    return -1;
}

/* Read the detector again when the run moved (at most twice a second while it runs). */
static void refresh(App *app) {
    HemSim *sim = &app->sim;
    HemPhotonView *pv = &app->pv;
    if (!sim->has_solver || !sim->has_setup) {
        pv->valid = 0;
        return;
    }
    const HemFdtdSetup *s = &sim->setup;
    const int nd = detector_count(s);
    if (nd == 0) {
        pv->valid = 0;
        return;
    }
    if (pv->detector >= nd || pv->detector < 0) {
        pv->detector = 0;
    }
    const double now = hem_clock_seconds();
    const int moved = !pv->valid || pv->gen != sim->generation || pv->det_computed != pv->detector;
    const int stepped = pv->step != sim->solver.step;
    if (!moved && !(stepped && (sim->state != HEM_SIM_RUNNING || now - pv->t_refresh > 0.5))) {
        return;
    }
    const int mi = detector_monitor(s, pv->detector);
    const HemFdtdMonitor *m = &s->mon[mi];
    if (moved) {
        free(pv->dft);
        pv->dft = (float *)malloc((size_t)s->dft_count * sizeof(float));
    }
    const int nu = (int)m->w - 1, nv = (int)m->h - 1;
    if (moved || nu != pv->nu || nv != pv->nv) {
        free(pv->flux);
        pv->flux = (double *)malloc((size_t)nu * (size_t)nv * sizeof(double));
    }
    const long want = (long)m->photons < HEM_PV_MAX_SHOWN ? (long)m->photons : HEM_PV_MAX_SHOWN;
    if (moved || !pv->hits) {
        free(pv->hits);
        pv->hits = (double *)malloc(2 * (size_t)want * sizeof(double));
    }
    pv->t_refresh = now;
    if (!pv->dft || !pv->flux || !pv->hits || hem_fdtd_gpu_read_dft(&sim->solver, pv->dft) != 0) {
        pv->valid = 0;
        return;
    }
    const double d[3] = {s->dx, s->dy, s->dz};
    const uint32_t ua = m->axis == 0 ? 1u : 0u, va = m->axis == 2 ? 1u : 2u;
    pv->mi = mi;
    pv->nu = nu;
    pv->nv = nv;
    pv->du = d[ua];
    pv->dv = d[va];
    pv->ou = s->origin[ua] + (double)m->u0 * d[ua];
    pv->ov = s->origin[va] + (double)m->v0 * d[va];
    pv->frequency = m->freq[0];
    pv->photons = (long)m->photons;
    pv->seed = m->seed;
    hem_photon_flux(s, pv->dft, (uint32_t)mi, pv->flux);
    double e = 0.0;
    for (size_t i = 0; i < (size_t)nu * (size_t)nv; ++i) {
        e += fabs(pv->flux[i]);
    }
    pv->energy = e * pv->du * pv->dv;
    const long before = moved ? 0 : pv->n;
    pv->n = hem_photon_sample(pv->flux, nu, nv, want, pv->seed, pv->hits) == 0 ? want : 0;
    if (pv->n > 0 && before == 0) {
        pv->t_anim0 = now; /* light just arrived (or a new grid): start the build-up */
    }
    pv->valid = 1;
    pv->gen = sim->generation;
    pv->step = sim->solver.step;
    pv->det_computed = pv->detector;
}

/* Events shown now: from 1 to all on a logarithmic clock, so single photons are seen first. */
static long shown(const HemPhotonView *pv) {
    if (pv->n <= 0) {
        return 0;
    }
    if (pv->anim_s <= 0.0 || pv->t_anim0 < 0.0) {
        return pv->n;
    }
    const double frac = (hem_clock_seconds() - pv->t_anim0) / pv->anim_s;
    if (frac >= 1.0) {
        return pv->n;
    }
    const long k = (long)floor(exp(log((double)pv->n) * (frac > 0.0 ? frac : 0.0)));
    return k < 1 ? 1 : (k > pv->n ? pv->n : k);
}

int hem_photons_export(App *app, const char *path) {
    HemPhotonView *pv = &app->pv;
    if (!pv->valid || pv->n <= 0) {
        return -1;
    }
    double *hits = (double *)malloc(2 * (size_t)pv->photons * sizeof(double));
    if (!hits) {
        return -1;
    }
    int rc = hem_photon_sample(pv->flux, pv->nu, pv->nv, pv->photons, pv->seed, hits);
    if (rc == 0) {
        for (long k = 0; k < pv->photons; ++k) {
            hits[2 * k] = pv->ou + hits[2 * k] * pv->du;
            hits[2 * k + 1] = pv->ov + hits[2 * k + 1] * pv->dv;
        }
        const HemFdtdMonitor *m = &app->sim.setup.mon[pv->mi];
        rc = hem_photon_write_csv(path, m->name, (int)m->axis, pv->frequency, pv->energy, hits,
                                  pv->photons);
    }
    free(hits);
    return rc;
}

/* ------------------------------------------------------------------ drawing helpers */

static const struct nk_user_font *small_font(struct nk_context *ctx) {
    const struct nk_user_font *f = hem_theme_font_small();
    return f ? f : ctx->style.font;
}

static float text_w(const struct nk_user_font *f, const char *s) {
    return f->width(f->userdata, f->height, s, (int)strlen(s));
}

/* align: 0 left, 1 centre, 2 right of x; vertically centred on y */
/* While set, text_at's text is also a label for screen readers (the side bar). */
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

static void empty_state(App *app, struct nk_rect area, const char *title, const char *hint) {
    hem_ui_state(app->w->nk, area, HEM_UI_STATE_EMPTY, title, hint);
}

/* Fill a grid of gu x gv values over rectangle r with the viridis colour map (v up). */
static void draw_grid(struct nk_command_buffer *cv, struct nk_rect r, const float *val, int gu,
                      int gv) {
    HemSliceStyle sty;
    memset(&sty, 0, sizeof sty);
    sty.cmap = HEM_IMAGE_CMAP_VIRIDIS;
    sty.scale = 1;
    uint8_t *rgba = NULL;
    if (hem_slice_to_rgba(val, gu, gv, &sty, &rgba) < 0.0f) {
        return;
    }
    const float cw = r.w / (float)gu, ch = r.h / (float)gv;
    for (int iv = 0; iv < gv; ++iv) {
        /* image rows run top-down with +v up: row 0 is the highest v */
        const uint8_t *row = rgba + (size_t)(gv - 1 - iv) * (size_t)gu * 4u;
        for (int iu = 0; iu < gu; ++iu) {
            const uint8_t *p = row + (size_t)iu * 4u;
            if (p[0] < 12 && p[1] < 14 && p[2] < 12) {
                continue; /* background: leave the well showing */
            }
            nk_fill_rect(cv,
                         nk_rect(r.x + cw * (float)iu, r.y + r.h - ch * (float)(iv + 1), cw + 0.5f,
                                 ch + 0.5f),
                         0.0f, nk_rgba(p[0], p[1], p[2], 255));
        }
    }
    free(rgba);
}

/* ------------------------------------------------------------------ panels */

/* The detector plane: photons (density + newest dots) or the flux. */
static void plane_panel(App *app, struct nk_rect box, long k) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const HemPhotonView *pv = &app->pv;
    nk_fill_rect(cv, box, S(HEM_UI_R_CHIP), hem_nk(WELL, 255));
    const struct nk_rect in =
        nk_rect(box.x + S(HEM_UI_PLOT_INSET), box.y + S(HEM_UI_PLOT_INSET),
                box.w - 2 * S(HEM_UI_PLOT_INSET), box.h - 2 * S(HEM_UI_PLOT_INSET));
    if (in.w < S(HEM_UI_S5) || in.h < S(HEM_UI_S5)) {
        return;
    }
    const double lu = pv->nu * pv->du, lv = pv->nv * pv->dv;
    {
        /* the detector plane in words (WCAG 2.2 SC 1.1.1); the histogram has the numbers */
        char wu[48], wv[48], d[320];
        hem_format_length(lu, wu, sizeof wu);
        hem_format_length(lv, wv, sizeof wv);
        snprintf(d, sizeof d,
                 "Where the first %ld photons hit the detector, %s by %s (%d by %d cells), with "
                 "the wave's intensity behind them. The histogram below counts them across it.",
                 k, wu, wv, pv->nu, pv->nv);
        hem_a11y_ui_image(ctx, box, "Photon hits on the detector", d);
    }
    const double sc = fmin(in.w / lu, in.h / lv);
    float pw = (float)(lu * sc), ph = (float)(lv * sc);
    int stretched = 0;
    if (ph < in.h * 0.5f) { /* a thin strip (a 2-D scene): widen it so the pattern shows */
        ph = in.h * 0.5f;
        stretched = 1;
    }
    if (pw < in.w * 0.5f) {
        pw = in.w * 0.5f;
        stretched = 1;
    }
    const struct nk_rect p = nk_rect(in.x + (in.w - pw) * 0.5f, in.y + (in.h - ph) * 0.5f, pw, ph);
    nk_stroke_rect(cv, p, 0.0f, HEM_UI_HAIRLINE_PX, hem_nk(GRID_2, 255));

    /* density grid: about GRID_CELLS cells with the plane's on-screen aspect */
    int gu = (int)floor(sqrt((double)GRID_CELLS * pw / ph));
    gu = gu < 1 ? 1 : (gu > pv->nu ? pv->nu : gu);
    int gv = GRID_CELLS / gu;
    gv = gv < 1 ? 1 : (gv > pv->nv ? pv->nv : gv);
    float *val = (float *)calloc((size_t)gu * (size_t)gv, sizeof(float));
    if (val) {
        if (app->pv.show_flux) {
            for (int iv = 0; iv < pv->nv; ++iv) {
                for (int iu = 0; iu < pv->nu; ++iu) {
                    const int bu = iu * gu / pv->nu, bv = iv * gv / pv->nv;
                    val[bu + (size_t)gu * bv] += (float)fabs(pv->flux[iu + (size_t)pv->nu * iv]);
                }
            }
            draw_grid(cv, p, val, gu, gv);
        } else if (k > RECENT_DOTS) {
            for (long i = 0; i < k - RECENT_DOTS; ++i) {
                int bu = (int)(pv->hits[2 * i] / pv->nu * gu);
                int bv = (int)(pv->hits[2 * i + 1] / pv->nv * gv);
                bu = bu < 0 ? 0 : (bu >= gu ? gu - 1 : bu);
                bv = bv < 0 ? 0 : (bv >= gv ? gv - 1 : bv);
                val[bu + (size_t)gu * bv] += 1.0f;
            }
            draw_grid(cv, p, val, gu, gv);
        }
        free(val);
    }
    if (!app->pv.show_flux) {
        const float r = S(HEM_UI_PHOTON_DOT);
        for (long i = k > RECENT_DOTS ? k - RECENT_DOTS : 0; i < k; ++i) {
            const float x = p.x + (float)(pv->hits[2 * i] / pv->nu) * p.w;
            const float y = p.y + p.h - (float)(pv->hits[2 * i + 1] / pv->nv) * p.h;
            nk_fill_rect(cv, nk_rect(x - r, y - r, 2 * r, 2 * r), 0.0f, hem_nk(DOT, HEM_A_MARK));
        }
    }
    /* axis labels: u along the bottom, extents with the SI prefix that suits them */
    const struct nk_user_font *sf = small_font(ctx);
    static const char *const ax[3] = {"x", "y", "z"};
    const int axis = (int)app->sim.setup.mon[pv->mi].axis;
    const int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
    char buf[96], a[32], b2[32];
    hem_format_length(pv->ou, a, sizeof a);
    snprintf(buf, sizeof buf, "%s %s", ax[ua], a);
    text_at(cv, sf, p.x, p.y + p.h + S(HEM_UI_PLOT_TITLE_Y), buf, HEM_COL_TEXT_DIM, 0);
    hem_format_length(pv->ou + lu, a, sizeof a);
    text_at(cv, sf, p.x + p.w, p.y + p.h + S(HEM_UI_PLOT_TITLE_Y), a, HEM_COL_TEXT_DIM, 2);
    hem_format_length(pv->ov, a, sizeof a);
    hem_format_length(pv->ov + lv, b2, sizeof b2);
    snprintf(buf, sizeof buf, "%s %s to %s%s", ax[va], a, b2,
             stretched ? " (stretched to fit)" : "");
    text_at(cv, sf, p.x, p.y - S(HEM_UI_PLOT_TITLE_Y), buf, HEM_COL_TEXT_DIM, 0);
}

/* Photons per bin along u, against the counts the flux predicts for the same number. */
static void histogram_panel(App *app, struct nk_rect box, long k) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const HemPhotonView *pv = &app->pv;
    const struct nk_user_font *sf = small_font(ctx);
    nk_fill_rect(cv, box, S(HEM_UI_R_CHIP), hem_nk(WELL, 255));
    const float l = box.x + S(HEM_UI_PLOT_AXIS_W), r = box.x + box.w - S(HEM_UI_PLOT_INSET),
                t = box.y + S(HEM_UI_S8), bt = box.y + box.h - S(HEM_UI_S5);
    if (r - l < S(HEM_UI_S10) || bt - t < S(HEM_UI_S6)) {
        return;
    }
    const int bins = pv->nu < 60 ? pv->nu : 60;
    double count[60], expect[60];
    hem_photon_histogram(pv->hits, k, pv->nu, bins, count);
    hem_photon_expected(pv->flux, pv->nu, pv->nv, bins, k, expect);
    double ymax = 1.0;
    for (int b = 0; b < bins; ++b) {
        ymax = fmax(ymax, fmax(count[b], expect[b]));
    }
    {
        /* the histogram in words and as a table (WCAG 2.2 SC 1.1.1) */
        HemA11yPlot hp = {.title = "Photon hits across the detector",
                          .x_name = "position across the detector",
                          .x_unit = "m",
                          .x0 = 0.5 * pv->nu * pv->du / bins,
                          .dx = pv->nu * pv->du / bins,
                          .ns = 2};
        hp.s[0] = (HemA11ySeries){.name = "Photons counted", .unit = "", .yd = count, .n = bins};
        hp.s[1] =
            (HemA11ySeries){.name = "Expected from the wave", .unit = "", .yd = expect, .n = bins};
        hem_a11y_ui_plot(ctx, box, &hp);
    }
    ymax *= 1.1;
    char buf[48];
    for (int g = 0; g <= 4; ++g) {
        const float y = bt - (bt - t) * (float)g / 4.0f;
        nk_stroke_line(cv, l, y, r, y, HEM_UI_HAIRLINE_PX, hem_nk(g == 0 ? GRID_2 : GRID, 255));
        snprintf(buf, sizeof buf, "%.0f", ymax * g / 4.0);
        text_at(cv, sf, l - S(HEM_UI_PLOT_TICK_GAP), y, buf, HEM_COL_TEXT_DIM, 2);
    }
    const float bw = (r - l) / (float)bins;
    for (int b = 0; b < bins; ++b) {
        const float h = (float)(count[b] / ymax) * (bt - t);
        if (h > 0.0f) {
            nk_fill_rect(cv, nk_rect(l + bw * (float)b + 0.5f, bt - h, bw - 1.0f, h), 0.0f,
                         hem_nk(HEM_COL_ACCENT, HEM_A_BAR));
        }
    }
    float pts[2 * 60];
    for (int b = 0; b < bins; ++b) {
        pts[2 * b] = l + bw * ((float)b + 0.5f);
        pts[2 * b + 1] = bt - (float)(expect[b] / ymax) * (bt - t);
    }
    nk_stroke_polyline(cv, pts, bins, S(HEM_UI_STROKE_TRACE),
                       hem_nk(HEM_COL_WARN, HEM_A_TRACE_EMPH));
    /* title and legend along the top */
    text_at(cv, sf, box.x + S(HEM_UI_PLOT_INSET), box.y + S(HEM_UI_PHOTON_LEGEND_Y),
            "Photons per bin", HEM_COL_TEXT_DIM, 0);
    float x = r - S(HEM_UI_PHOTON_LEGEND_W);
    nk_fill_rect(
        cv, nk_rect(x, box.y + S(HEM_UI_PHOTON_SWATCH_Y), S(HEM_UI_PHOTON_SWATCH_W), S(HEM_UI_S2)),
        0.0f, hem_nk(HEM_COL_ACCENT, HEM_A_BAR));
    text_at(cv, sf, x + S(HEM_UI_S4), box.y + S(HEM_UI_PHOTON_LEGEND_Y), "Detected", HEM_COL_TEXT,
            0);
    x += S(HEM_UI_PHOTON_LEGEND_STEP);
    nk_fill_rect(cv,
                 nk_rect(x, box.y + S(HEM_UI_PHOTON_LINE_Y), S(HEM_UI_LEGEND_SWATCH_W),
                         S(HEM_UI_PHOTON_LINE_H)),
                 0.0f, hem_nk(HEM_COL_WARN, HEM_A_TRACE_EMPH));
    text_at(cv, sf, x + S(HEM_UI_S5), box.y + S(HEM_UI_PHOTON_LEGEND_Y), "Predicted by the wave",
            HEM_COL_TEXT, 0);
}

static void side_bar_draw(App *app, struct nk_rect box, long k);
/* The side bar, read out to screen readers too. */
static void side_bar(App *app, struct nk_rect box, long k) {
    g_say = app->w->nk;
    side_bar_draw(app, box, k);
    g_say = NULL;
}

static void side_bar_draw(App *app, struct nk_rect box, long k) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const HemPhotonView *pv = &app->pv;
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *mf = hem_theme_font_mono() ? hem_theme_font_mono() : f;
    const struct nk_user_font *sf = small_font(ctx);
    /* rows on the 4 px grid; label and value on one baseline; nothing below the box */
    const float x = box.x + S(HEM_UI_S4), xr = box.x + box.w - S(HEM_UI_S1);
    const float bottom_limit = box.y + box.h;
    float y = box.y + S(HEM_UI_S4);
    char buf[96];
    const HemFdtdMonitor *m = &app->sim.setup.mon[pv->mi];
    text_at(cv, f, x, y, m->name, HEM_COL_TITLE, 0);
    y += S(HEM_UI_PHOTON_ROW);
    const double photon_j = HEM_PLANCK * pv->frequency;
    struct {
        const char *label;
        char value[48];
    } rows[5];
    hem_format_freq(pv->frequency, rows[0].value, sizeof rows[0].value);
    rows[0].label = "Frequency";
    snprintf(rows[1].value, sizeof rows[1].value, "%ld / %ld", k, pv->n);
    rows[1].label = "Photons";
    hem_format_sci(pv->energy, 4, "J/Hz", rows[2].value, sizeof rows[2].value);
    rows[2].label = "Energy";
    hem_format_sci(photon_j > 0 ? pv->energy / photon_j : 0, 4, "Hz\xe2\x81\xbb\xc2\xb9",
                   rows[3].value, sizeof rows[3].value);
    rows[3].label = "Photon density";
    hem_format_si(photon_j / 1.602176634e-19, "eV", 4, 0, rows[4].value, sizeof rows[4].value);
    rows[4].label = "Photon energy";
    for (int i = 0; i < 5 && y + S(HEM_UI_S3) < bottom_limit; ++i) {
        const float base = y + f->height * 0.5f;
        hem_ui_text_bottom(cv, f, x, base, rows[i].label, HEM_COL_TEXT_DIM);
        const float vw =
            mf->width(mf->userdata, mf->height, rows[i].value, (int)strlen(rows[i].value));
        hem_ui_text_bottom(cv, mf, xr - vw, base, rows[i].value, HEM_COL_TITLE);
        y += S(HEM_UI_S6);
    }
    y += S(HEM_UI_S3);
    static const char *const note[] = {
        "Each photon lands with a probability", "set by the wave's energy flux at",
        "this frequency. Semi-classical:", "quantum states of light are not", "simulated."};
    for (size_t i = 0; i < sizeof note / sizeof note[0] && y + S(HEM_UI_S2) < bottom_limit; ++i) {
        text_at(cv, sf, x, y, note[i], HEM_COL_TEXT_DIM, 0);
        y += S(HEM_UI_S4);
    }
    if (pv->photons > pv->n && y + S(HEM_UI_S4) < bottom_limit) {
        y += S(HEM_UI_S2);
        snprintf(buf, sizeof buf, "Showing %ld of %ld; export has all", pv->n, pv->photons);
        text_at(cv, sf, x, y, buf, HEM_COL_TEXT_DIM, 0);
    }
}

/* ------------------------------------------------------------------ entry */

void hem_photons_draw(App *app, struct nk_rect area) {
    struct nk_context *ctx = app->w->nk;
    HemSim *sim = &app->sim;
    HemPhotonView *pv = &app->pv;
    int nd_scene = 0;
    for (int i = 0; sim->has_scene && i < sim->scene.n_monitors; ++i) {
        nd_scene += sim->scene.monitors[i].type == HEM_MONITOR_PHOTON_DETECTOR;
    }
    if (!sim->has_scene || nd_scene == 0) {
        empty_state(app, area, "No photon detector in this scene",
                    "Add a monitor with \"type\": \"photon_detector\", as in "
                    "examples/double_slit.json");
        return;
    }
    refresh(app);
    if (!pv->valid) {
        empty_state(app, area, "Photon detector not ready", "Apply the scene's edits, then run it");
        return;
    }
    if (pv->n == 0) {
        empty_state(app, area, "No light at the detector yet",
                    "Run the simulation: photons appear once the wave reaches the detector");
        return;
    }
    const int nd = detector_count(&sim->setup);
    /* controls: photons / flux, detector picker, replay, export */
    static const char *const modes[2] = {"Photons", "Intensity"};
    const char *names[4];
    const int shown_det = nd < 4 ? nd : 4;
    for (int d = 0; d < shown_det; ++d) {
        names[d] = sim->setup.mon[detector_monitor(&sim->setup, d)].name;
    }
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_static(ctx, S(HEM_UI_PHOTON_PLANE_W));
    if (nd > 1) {
        nk_layout_row_template_push_static(ctx, S(HEM_UI_S3));
        nk_layout_row_template_push_static(ctx, S(HEM_UI_PHOTON_DET_W * (float)shown_det));
    }
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, S(HEM_UI_PHOTON_MODE_W));
    nk_layout_row_template_push_static(ctx, S(HEM_UI_PHOTON_ACTION_W));
    nk_layout_row_template_end(ctx);
    pv->show_flux = hem_ui_segmented(ctx, modes, 2, pv->show_flux, app->w->scale);
    if (nd > 1) {
        nk_spacing(ctx, 1);
        pv->detector = hem_ui_segmented(ctx, names, shown_det, pv->detector, app->w->scale);
    }
    nk_spacing(ctx, 1);
    if (hem_ui_button(ctx, "Replay", HEM_ICON_PLAY, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        pv->t_anim0 = hem_clock_seconds();
    }
    if (hem_ui_button(ctx, "Export .csv", HEM_ICON_EXPORT, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        app->request_export_photons = 1;
    }
    const struct nk_rect c = nk_window_get_content_region(ctx);
    const float used = nk_widget_bounds(ctx).y - c.y;
    nk_layout_row_dynamic(ctx, c.h - used - S(HEM_UI_S1), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    const long k = shown(pv);
    const float side = b.w > S(HEM_UI_PHOTON_BREAK) ? S(HEM_UI_PHOTON_SIDE_W) : 0.0f;
    const float mw = b.w - side - (side > 0 ? S(HEM_UI_S3) : 0.0f);
    const float h1 = b.h * 0.56f, gap = S(HEM_UI_S3);
    plane_panel(app, nk_rect(b.x, b.y + S(HEM_UI_PLOT_INSET), mw, h1 - S(HEM_UI_PLOT_INSET)), k);
    histogram_panel(app, nk_rect(b.x, b.y + h1 + gap, mw, b.h - h1 - gap), k);
    if (side > 0) {
        side_bar(app, nk_rect(b.x + b.w - side, b.y, side, b.h), k);
    }
}
