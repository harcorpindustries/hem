/*
 * Structures view (see struct_view.h). Drawn with Nuklear primitives in the style of the Flow
 * view: the world's run bar, a row of controls, the plane as one picture (a pixel per cell) or,
 * deformed, as quads of blocks of cells moved by their displacement over the undeformed plane
 * drawn faint, a colour bar under it and the module's report at the side.
 */
#include "app/struct_view.h"

#include "app/a11y_ui.h"
#include "app/app.h"
#include "app/flow_view.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "io/si_units.h"
#include "struct/struct.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(x)       ((x) * app->w->scale)
#define NO_BG      hem_nk(HEM_COL_NONE, 0)
#define MAX_QUADS  2500 /* deformed blocks: the UI's 16-bit indices hold a few thousand */
#define GHOST      56   /* alpha of the undeformed plane under the deformed one */
#define DEF_MARGIN 0.12 /* of the plane on each side, kept free for the deformed shape */

void hem_struct_init(HemStructView *stv) {
    /* the pictures stay with their windows' renderers (their slots are reused, not added) */
    const void *owner[HEM_STV_WINDOWS];
    int id[HEM_STV_WINDOWS];
    for (int k = 0; k < HEM_STV_WINDOWS; ++k) {
        owner[k] = stv->img_owner[k];
        id[k] = stv->img_id[k];
    }
    memset(stv, 0, sizeof *stv);
    for (int k = 0; k < HEM_STV_WINDOWS; ++k) {
        stv->img_owner[k] = owner[k];
        stv->img_id[k] = id[k];
    }
    snprintf(stv->quantity, sizeof stv->quantity, "displacement");
    stv->axis = -1;
    stv->position = NAN;
    stv->deformed = 1;
    stv->shown_magnification = 1.0;
}

/* ------------------------------------------------------------------ data */

/* The first structures module of the app's world (its name in *name), or NULL. */
static void *module(App *app, const char **name) {
    HemWorld *w = app->world.w;
    for (int m = 0; w && m < hem_world_module_count(w); ++m) {
        void *st = sm_world_module(w, m, name);
        if (st) {
            return st;
        }
    }
    return NULL;
}

const char *hem_struct_module_name(App *app) {
    const char *name = NULL;
    return module(app, &name) ? name : NULL;
}

void *hem_struct_module_state(App *app) {
    const char *name = NULL;
    return module(app, &name);
}

static int is_modal(void *st) {
    const SmConfig *cfg = st ? sm_module_config(st) : NULL;
    return cfg && cfg->analysis == SM_MODAL;
}

void hem_struct_sync(App *app) {
    const char *name = NULL;
    void *st = module(app, &name);
    if (!is_modal(st) || !app->sim.has_scene) {
        return;
    }
    const int want = hem_struct_doc_mode(&app->sim.scene, name);
    if (want >= 1 && want != sm_module_config(st)->mode_shown) {
        sm_module_show_mode(st, want); /* a mode past the ones found: the module keeps its own */
    }
}

int hem_struct_pick_mode(App *app, int mode, char *err, size_t n) {
    const char *name = NULL;
    void *st = module(app, &name);
    if (!st) {
        snprintf(err, n, "the world has no structures module (build it first)");
        return -1;
    }
    int count = 0;
    sm_module_frequencies(st, &count);
    if (!is_modal(st) || count == 0) {
        snprintf(err, n, "'%s' has no modes: struct_mode needs analysis modal", name);
        return -1;
    }
    if (mode < 1 || mode > count) {
        snprintf(err, n, "struct_mode %d is not one of the %d modes found (1 to %d)", mode, count,
                 count);
        return -1;
    }
    if (hem_struct_doc_mode(&app->sim.scene, name) != mode) {
        /* the pending edits become a step of their own, then this one */
        hem_history_track(&app->hist, &app->sim.scene);
        if (hem_struct_doc_set_mode(&app->sim.scene, name, mode, err, n) != 0) {
            return -1;
        }
        hem_history_track(&app->hist, &app->sim.scene);
        app->scene_dirty = 1;
        app->checks_frame = -1;
    }
    sm_module_show_mode(st, mode);
    return 0;
}

static int plane_of(App *app, HemStructPlane *pl, const char **mname) {
    void *st = module(app, mname);
    if (!st) {
        memset(pl, 0, sizeof *pl);
        return -1;
    }
    HemStructView *stv = &app->stv;
    if (hem_struct_qty_find(stv->quantity) < 0) {
        snprintf(stv->quantity, sizeof stv->quantity, "displacement");
    }
    return hem_struct_plane(app->world.w, *mname, stv->quantity, stv->axis, stv->position,
                            sm_module_cell_materials(st), pl);
}

/* The colour range shown: the one set, or automatic over the plane's solid cells. */
static void range_of(const HemStructView *stv, const HemStructPlane *pl, double *lo, double *hi) {
    if (stv->range[1] > stv->range[0] && isfinite(stv->range[0]) && isfinite(stv->range[1])) {
        *lo = stv->range[0];
        *hi = stv->range[1];
    } else {
        hem_struct_range(pl, lo, hi);
    }
}

/* The magnification shown: the one set, or automatic for the plane's largest displacement. */
static double magnification_of(const HemStructView *stv, const HemStructPlane *pl) {
    if (stv->magnification > 0.0 && isfinite(stv->magnification)) {
        return stv->magnification;
    }
    const double e1 = pl->g->n[pl->a1] * pl->g->cell[pl->a1];
    const double e2 = pl->g->n[pl->a2] * pl->g->cell[pl->a2];
    return hem_struct_auto_magnification(hem_struct_plane_umax(pl), fmax(e1, e2));
}

/* ------------------------------------------------------------------ drawing */

static const struct nk_user_font *small_font(struct nk_context *ctx) {
    const struct nk_user_font *f = hem_theme_font_small();
    return f ? f : ctx->style.font;
}

static float text_w(const struct nk_user_font *f, const char *s) {
    return f->width(f->userdata, f->height, s, (int)strlen(s));
}

/* While set, text_at's text is also a label for screen readers (the side bar's numbers). */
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

static unsigned colour(int sgn, double v, double lo, double hi) {
    return hem_flow_colormap(sgn, hi > lo ? (v - lo) / (hi - lo) : 0.5);
}

/* The plane as a picture (a pixel per cell, a block of cells per pixel past 4096), void cells
 * transparent; drawn at `alpha`. */
static void plane_image(App *app, struct nk_rect r, const HemStructPlane *pl, double lo, double hi,
                        int alpha) {
    HemStructView *stv = &app->stv;
    const long n1 = (long)pl->g->n[pl->a1], n2 = (long)pl->g->n[pl->a2];
    long blk = 1;
    while (n1 / blk > 4096 || n2 / blk > 4096) {
        ++blk;
    }
    const int iw = (int)((n1 + blk - 1) / blk), ih = (int)((n2 + blk - 1) / blk);
    unsigned char *px = (unsigned char *)malloc((size_t)iw * (size_t)ih * 4u);
    for (int y = 0; px && y < ih; ++y) {
        for (int x = 0; x < iw; ++x) {
            long ic = (long)x * blk + blk / 2, jc = (long)(ih - 1 - y) * blk + blk / 2;
            ic = ic < n1 ? ic : n1 - 1;
            jc = jc < n2 ? jc : n2 - 1; /* rows go up: j = 0 at the bottom */
            const size_t q = hem_struct_cell(pl, ic, jc);
            const double v = hem_struct_value(pl, q);
            const int solid = hem_struct_solid(pl, q) && isfinite(v);
            const unsigned col = solid ? colour(pl->q->sgn, v, lo, hi) : HEM_COL_WELL;
            unsigned char *o = px + 4u * ((size_t)y * (size_t)iw + (size_t)x);
            o[0] = (unsigned char)(col >> 16);
            o[1] = (unsigned char)(col >> 8);
            o[2] = (unsigned char)col;
            o[3] = solid ? 255 : 0;
        }
    }
    HemUiRenderer *ui = &app->w->ui;
    int slot = -1;
    for (int k = 0; k < HEM_STV_WINDOWS && slot < 0; ++k) {
        slot = stv->img_owner[k] == ui ? k : slot;
    }
    for (int k = 0; k < HEM_STV_WINDOWS && slot < 0; ++k) {
        slot = stv->img_owner[k] == NULL ? k : slot;
    }
    slot = slot < 0 ? 0 : slot;
    const struct nk_image img =
        px ? hem_ui_renderer_set_image(ui, stv->img_owner[slot] == ui ? stv->img_id[slot] : 0, px,
                                       iw, ih)
           : nk_image_id(0);
    free(px);
    if (img.handle.id > 0) {
        stv->img_owner[slot] = ui;
        stv->img_id[slot] = img.handle.id;
        nk_draw_image(nk_window_get_canvas(app->w->nk), r, &img,
                      hem_nk(HEM_COL_WHITE, (unsigned char)alpha));
    }
}

/* The deformed shape: blocks of cells as quads whose corners move by the in-plane displacement
 * of their nodes times `mag`; (x0, y0) the undeformed plane's top-left corner, pw x ph its size
 * on screen. */
static void deformed_quads(App *app, const HemStructPlane *pl, float x0, float y0, float pw,
                           float ph, double mag, double lo, double hi) {
    struct nk_command_buffer *cv = nk_window_get_canvas(app->w->nk);
    const long n1 = (long)pl->g->n[pl->a1], n2 = (long)pl->g->n[pl->a2];
    long blk = 1;
    while ((n1 + blk - 1) / blk * ((n2 + blk - 1) / blk) > MAX_QUADS) {
        ++blk;
    }
    const double sx = pw / (n1 * pl->g->cell[pl->a1]), sy = ph / (n2 * pl->g->cell[pl->a2]);
    for (long bj = 0; bj < n2; bj += blk) {
        for (long bi = 0; bi < n1; bi += blk) {
            const long ie = bi + blk < n1 ? bi + blk : n1, je = bj + blk < n2 ? bj + blk : n2;
            const long ic = (bi + ie - 1) / 2, jc = (bj + je - 1) / 2;
            const size_t q = hem_struct_cell(pl, ic, jc);
            const double v = hem_struct_value(pl, q);
            if (!hem_struct_solid(pl, q) || !isfinite(v)) {
                continue;
            }
            const long ci[4] = {bi, ie, ie, bi}, cj[4] = {bj, bj, je, je};
            float pts[8];
            for (int k = 0; k < 4; ++k) {
                double d[2];
                hem_struct_node_disp(pl, ci[k], cj[k], d);
                pts[2 * k] = x0 + (float)((ci[k] * pl->g->cell[pl->a1] + mag * d[0]) * sx);
                pts[2 * k + 1] = y0 + ph - (float)((cj[k] * pl->g->cell[pl->a2] + mag * d[1]) * sy);
            }
            nk_fill_polygon(cv, pts, 4, hem_nk(colour(pl->q->sgn, v, lo, hi), 255));
        }
    }
}

/* The plane in b, keeping the cells square. Returns the hovered cell (i, j) or 0. */
static int plane_plot(App *app, struct nk_rect b, const HemStructPlane *pl, const char *mname,
                      long *hi_i, long *hi_j) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *sf = small_font(ctx);
    HemStructView *stv = &app->stv;
    const HemGridSpec *g = pl->g;
    const long n1 = (long)g->n[pl->a1], n2 = (long)g->n[pl->a2];
    const double w1 = n1 * g->cell[pl->a1], w2 = n2 * g->cell[pl->a2];
    const float bar = S(HEM_UI_FLOW_BAR_H);
    const float aw = b.w, ah = b.h - bar;
    const double grow = stv->deformed ? 1.0 + 2.0 * DEF_MARGIN : 1.0;
    const float sc = (float)fmin(aw / (w1 * grow), ah / (w2 * grow));
    const float pw = (float)(w1 * sc), ph = (float)(w2 * sc);
    const float x0 = b.x + (aw - pw) * 0.5f, y0 = b.y + (ah - ph) * 0.5f;
    const float wx = stv->deformed ? b.x : x0 - S(HEM_UI_NUDGE),
                wy = stv->deformed ? b.y : y0 - S(HEM_UI_NUDGE);
    const float ww = stv->deformed ? aw : pw + 2 * S(HEM_UI_NUDGE),
                wh = stv->deformed ? ah : ph + 2 * S(HEM_UI_NUDGE);
    nk_fill_rect(cv, nk_rect(wx, wy, ww, wh), S(HEM_UI_R_INSET), hem_nk(HEM_COL_WELL, 255));
    double lo, hi;
    range_of(stv, pl, &lo, &hi);
    const double mag = magnification_of(stv, pl);
    stv->shown_lo = lo;
    stv->shown_hi = hi;
    stv->shown_magnification = mag;
    {
        /* the plane in words (WCAG 2.2 SC 1.1.1): what, where, the range shown, the shape */
        char a[48], z[48], pos[48], um[48], d[640];
        hem_a11y_format(lo, pl->unit, a, sizeof a);
        hem_a11y_format(hi, pl->unit, z, sizeof z);
        hem_a11y_format(hem_struct_plane_umax(pl), "m", um, sizeof um);
        hem_format_length((double)pl->layer * g->cell[pl->axis], pos, sizeof pos);
        char shape[160];
        if (stv->deformed) {
            char mg[32];
            hem_format_number(mag, 3, mg, sizeof mg);
            snprintf(shape, sizeof shape,
                     "drawn on the deformed shape, displacements magnified %s times, over the "
                     "undeformed plane drawn faint",
                     mg);
        } else {
            snprintf(shape, sizeof shape, "drawn undeformed");
        }
        snprintf(d, sizeof d,
                 "%s of %s on the plane normal to %c at layer %ld (%s from the grid's start), "
                 "%ld by %ld cells; colours from %s to %s; void cells empty; the largest "
                 "in-plane displacement %s; %s. The side bar has the module's report; File > "
                 "Export saves the plane as a table.",
                 pl->q->label, mname, "xyz"[pl->axis], pl -> layer, pos, n1, n2, a, z, um, shape);
        hem_a11y_ui_image(ctx, b, "Structures plane", d);
    }
    if (stv->deformed) {
        plane_image(app, nk_rect(x0, y0, pw, ph), pl, lo, hi, GHOST);
        const struct nk_rect old_clip = cv->clip;
        nk_push_scissor(cv, nk_rect(b.x, b.y, aw, ah));
        deformed_quads(app, pl, x0, y0, pw, ph, mag, lo, hi);
        nk_push_scissor(cv, old_clip);
    } else {
        plane_image(app, nk_rect(x0, y0, pw, ph), pl, lo, hi, 255);
    }
    /* axes' names inside the plane's corner, on a dark chip */
    char buf[96], la[40], lb[40];
    const char *ax = "xyz";
    snprintf(buf, sizeof buf, "%c \xe2\x86\x92  %c \xe2\x86\x91", ax[pl->a1], ax[pl->a2]);
    {
        const float tw = text_w(sf, buf) + S(HEM_UI_FLOW_CHIP_PAD_X),
                    th = sf->height + S(HEM_UI_FLOW_CHIP_PAD_Y);
        const float cx = stv->deformed ? b.x : x0, cy = stv->deformed ? b.y + ah : y0 + ph;
        nk_fill_rect(cv, nk_rect(cx + S(HEM_UI_S1), cy - th - S(HEM_UI_S1), tw, th),
                     S(HEM_UI_R_INSET), hem_nk(HEM_COL_WELL, HEM_A_GLYPH));
        text_at(cv, sf, cx + S(HEM_UI_FLOW_LABEL_X), cy - S(HEM_UI_S1) - th * 0.5f, buf,
                HEM_COL_TEXT, 0);
    }
    /* the colour bar */
    const float bx = x0, bw = pw < S(HEM_UI_FLOW_BAR_MIN_W) ? S(HEM_UI_FLOW_BAR_MIN_W) : pw,
                by = b.y + b.h - S(HEM_UI_FLOW_BAR_Y);
    const int nb = 64;
    for (int k = 0; k < nb; ++k) {
        const double t = (k + 0.5) / nb;
        nk_fill_rect(cv, nk_rect(bx + bw * (float)k / nb, by, bw / nb + 0.5f, S(HEM_UI_S2)), 0,
                     hem_nk(hem_flow_colormap(pl->q->sgn, t), 255));
    }
    hem_format_si(lo, pl->unit, 3, 0, la, sizeof la);
    hem_format_si(hi, pl->unit, 3, 0, lb, sizeof lb);
    text_at(cv, sf, bx, by - S(HEM_UI_S2), la, HEM_COL_TEXT_DIM, 0);
    text_at(cv, sf, bx + bw, by - S(HEM_UI_S2), lb, HEM_COL_TEXT_DIM, 2);
    text_at(cv, sf, bx + bw * 0.5f, by - S(HEM_UI_S2), pl->q->label, HEM_COL_TEXT, 1);
    const struct nk_input *in = &ctx->input;
    if (in->mouse.pos.x >= x0 && in->mouse.pos.x < x0 + pw && in->mouse.pos.y >= y0 &&
        in->mouse.pos.y < y0 + ph) {
        const float cw = pw / (float)n1, ch = ph / (float)n2;
        *hi_i = (long)((in->mouse.pos.x - x0) / cw);
        *hi_j = (long)((y0 + ph - in->mouse.pos.y) / ch);
        *hi_i = *hi_i < n1 ? *hi_i : n1 - 1;
        *hi_j = *hi_j < n2 ? *hi_j : n2 - 1;
        return 1;
    }
    return 0;
}

static void row(struct nk_command_buffer *cv, const struct nk_user_font *f, struct nk_rect b,
                float *y, const char *k, const char *v, unsigned col) {
    if (*y > b.y + b.h - 8.0f) {
        return;
    }
    text_at(cv, f, b.x + 10.0f, *y, k, HEM_COL_TEXT_DIM, 0);
    text_at(cv, f, b.x + b.w - 10.0f, *y, v, col, 2);
    *y += f->height + 6.0f;
}

static const char *analysis_name(int a) {
    return a == SM_STATIC ? "Statics" : a == SM_MODAL ? "Modes" : "Elastic waves";
}

/* The module's report (read out to screen readers). */
static void side_bar(App *app, struct nk_rect b, void *st, const char *mname) {
    struct nk_command_buffer *cv = nk_window_get_canvas(app->w->nk);
    const struct nk_user_font *sf = small_font(app->w->nk);
    nk_fill_rect(cv, b, S(HEM_UI_R_CHIP), hem_nk(HEM_COL_HEADER, HEM_A_CARD));
    SmReport r;
    if (sm_module_report(st, &r) != 0) {
        return;
    }
    g_say = app->w->nk;
    char v[160], t[96];
    float y = b.y + S(HEM_UI_CARD_TITLE_Y);
    text_at(cv, app->w->nk->style.font, b.x + S(HEM_UI_CARD_INSET), y, mname, HEM_COL_TITLE, 0);
    y += S(HEM_UI_CARD_HEAD);
    row(cv, sf, b, &y, "Analysis", analysis_name(r.analysis), HEM_COL_TEXT);
    if (r.active > 0) {
        snprintf(v, sizeof v, "%d cells, %s", r.active, r.on_gpu ? "GPU" : "CPU");
        row(cv, sf, b, &y, "Solid", v, HEM_COL_TEXT);
    }
    if (r.analysis == SM_DYNAMIC) {
        hem_format_si(r.time, "s", 4, 0, t, sizeof t);
        snprintf(v, sizeof v, "%ld steps, %s", r.steps, t);
        row(cv, sf, b, &y, "Run", v, HEM_COL_TEXT);
    } else if (r.analysis == SM_STATIC) {
        char res[32];
        hem_format_sci(r.residual, 2, "", res, sizeof res);
        snprintf(v, sizeof v, "%ld (%d iterations, %s)", r.steps, r.iterations, res);
        row(cv, sf, b, &y, "Solves", v, HEM_COL_TEXT);
    }
    if (r.analysis != SM_MODAL) {
        hem_format_si(r.energy_stored, "J", 4, 0, v, sizeof v);
        row(cv, sf, b, &y, "Energy stored", v, HEM_COL_TEXT);
        hem_format_si(r.energy_in, "J", 4, 0, v, sizeof v);
        row(cv, sf, b, &y, "Work put in", v, HEM_COL_TEXT);
    }
    hem_format_si(r.u_max, "m", 4, 0, v, sizeof v);
    row(cv, sf, b, &y, r.analysis == SM_MODAL ? "Largest (scaled)" : "Largest displacement", v,
        HEM_COL_TEXT);
    hem_format_si(r.vm_max, "Pa", 4, 0, v, sizeof v);
    row(cv, sf, b, &y, "Largest von Mises", v, HEM_COL_TEXT);
    if (r.analysis == SM_DYNAMIC) {
        hem_format_si(r.v_max, "m/s", 4, 0, v, sizeof v);
        row(cv, sf, b, &y, "Fastest", v, HEM_COL_TEXT);
    }
    int count = 0;
    const double *f = sm_module_frequencies(st, &count);
    if (f && count > 0) {
        const int shown = sm_module_config(st)->mode_shown;
        y += S(HEM_UI_CARD_GAP);
        text_at(cv, sf, b.x + S(HEM_UI_CARD_INSET), y, "Natural frequencies", HEM_COL_TITLE, 0);
        y += sf->height + S(HEM_UI_CARD_GAP);
        for (int k = 0; k < count; ++k) {
            snprintf(t, sizeof t, "Mode %d%s", k + 1, k + 1 == shown ? " (shown)" : "");
            hem_format_si(f[k], "Hz", 5, 0, v, sizeof v);
            row(cv, sf, b, &y, t, v, k + 1 == shown ? HEM_COL_TITLE : HEM_COL_TEXT);
        }
    }
    g_say = NULL;
}

/* The controls, in groups laid out left to right and onto as many rows as the view's width
 * needs: the quantity, the plane, the deformed shape, its scale, and the mode shown. */
enum { G_SHOW = 0, G_PLANE, G_DEFORMED, G_SCALE, G_MODE, G_COUNT };

static const float k_cells[G_COUNT][3] = {
    {40, 170, 0}, {44, 108, 112}, {150, 0, 0}, {40, 88, 56}, {44, 160, 0}};

static float group_w(int g, float scale) {
    float w = 0.0f;
    int n = 0;
    for (int k = 0; k < 3 && k_cells[g][k] > 0.0f; ++k, ++n) {
        w += k_cells[g][k];
    }
    return (w + HEM_UI_GAP * (float)n) * scale;
}

static void group_draw(App *app, int g, void *st, const HemStructPlane *pl, const double *freq,
                       int count) {
    struct nk_context *ctx = app->w->nk;
    HemStructView *stv = &app->stv;
    const float sc = app->w->scale;
    const float row_h = S(HEM_UI_ROW);
    if (g == G_SHOW) {
        const char *labels[16];
        const int nq = hem_struct_qty_count();
        for (int i = 0; i < nq && i < 16; ++i) {
            labels[i] = hem_struct_qty(i)->label;
        }
        hem_ui_label(ctx, "Show", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        const int qi = hem_struct_qty_find(stv->quantity);
        const int nqi = hem_ui_combo(
            ctx, labels, nq, qi < 0 ? 0 : qi, (int)row_h,
            nk_vec2(S(HEM_UI_STV_QTY_LIST_W), S(HEM_UI_LIST_ROW) * (float)nq + S(HEM_UI_S3)));
        if (nqi != qi && nqi >= 0 && nqi < nq) {
            snprintf(stv->quantity, sizeof stv->quantity, "%s", hem_struct_qty(nqi)->key);
        }
    } else if (g == G_PLANE) {
        hem_ui_label(ctx, "Plane", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        static const char *const axes[3] = {"x", "y", "z"};
        const int cur_axis = pl ? pl->axis : (stv->axis < 0 ? 2 : stv->axis);
        const int na = hem_ui_segmented(ctx, axes, 3, cur_axis, sc);
        if (na != cur_axis) {
            stv->axis = na;
            stv->position = NAN; /* the middle of the new plane */
        }
        if (pl) {
            const HemGridSpec *gs = pl->g;
            double pos = gs->origin[pl->axis] + ((double)pl->layer + 0.5) * gs->cell[pl->axis];
            hem_a11y_ui_name_next(ctx, "Plane position");
            if (hem_ui_quantity(ctx, "struct_position", &pos, "m", gs->origin[pl->axis],
                                gs->origin[pl->axis] + gs->n[pl->axis] * gs->cell[pl->axis])) {
                stv->position = pos;
            }
        } else {
            nk_spacing(ctx, 1);
        }
    } else if (g == G_DEFORMED) {
        hem_ui_toggle(ctx, "Deformed shape", &stv->deformed, sc);
    } else if (g == G_SCALE) {
        hem_ui_label(ctx, "Scale", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        double mag = stv->magnification > 0.0 ? stv->magnification : stv->shown_magnification;
        hem_a11y_ui_name_next(ctx, "Deformation scale");
        if (hem_ui_quantity(ctx, "struct_magnification", &mag, "", 1e-3, 1e12)) {
            stv->magnification = mag;
        }
        if (hem_ui_button(ctx, "Auto", HEM_ICON_NONE,
                          stv->magnification > 0.0 ? HEM_BTN_SECONDARY : HEM_BTN_PRIMARY,
                          HEM_COL_ACCENT, sc)) {
            stv->magnification = 0.0;
        }
    } else if (g == G_MODE) {
        /* the mode shown: the scene's mode_shown, so the pick is an undoable edit */
        hem_ui_label(ctx, "Mode", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        static char items[HEM_STV_MODES][48];
        const char *ptr[HEM_STV_MODES];
        for (int k = 0; k < count; ++k) {
            char f[32];
            hem_format_si(freq[k], "Hz", 4, 0, f, sizeof f);
            snprintf(items[k], sizeof items[k], "%d  \xc2\xb7  %s", k + 1, f);
            ptr[k] = items[k];
        }
        const int cur = sm_module_config(st)->mode_shown - 1;
        const int pick =
            hem_ui_combo(ctx, ptr, count, cur >= 0 && cur < count ? cur : 0, (int)row_h,
                         nk_vec2(S(HEM_UI_STV_MODE_LIST_W),
                                 fminf(S(HEM_UI_LIST_ROW) * (float)count + S(HEM_UI_S3),
                                       S(HEM_UI_STV_MODE_LIST_H))));
        if (pick != cur && pick >= 0 && pick < count) {
            char err[256] = "";
            if (hem_struct_pick_mode(app, pick + 1, err, sizeof err) != 0) {
                hem_app_notice(app, HEM_COL_WARN, "%s", err);
            }
        }
    }
}

static void controls(App *app, void *st, const HemStructPlane *pl) {
    struct nk_context *ctx = app->w->nk;
    const float sc = app->w->scale;
    int count = 0;
    const double *freq = st ? sm_module_frequencies(st, &count) : NULL;
    count = count > HEM_STV_MODES ? HEM_STV_MODES : count;
    const int ng = freq && count > 0 ? G_COUNT : G_MODE;
    const float wide = nk_window_get_content_region(ctx).w;
    int g = 0;
    while (g < ng) {
        /* as many groups as fit on this row (at least one) */
        int end = g + 1;
        float used = group_w(g, sc);
        while (end < ng && used + group_w(end, sc) + S(HEM_UI_GAP) <= wide) {
            used += group_w(end, sc) + S(HEM_UI_GAP);
            ++end;
        }
        nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
        for (int k = g; k < end; ++k) {
            for (int c = 0; c < 3 && k_cells[k][c] > 0.0f; ++c) {
                nk_layout_row_template_push_static(ctx, S(k_cells[k][c]));
            }
        }
        nk_layout_row_template_end(ctx);
        for (int k = g; k < end; ++k) {
            group_draw(app, k, st, pl, freq, count);
        }
        g = end;
    }
}

void hem_struct_draw(App *app, struct nk_rect area) {
    struct nk_context *ctx = app->w->nk;
    HemWorldRun *wr = &app->world;
    char buf[768];
    /* the run bar, as in the Sound and Flow views */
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
    (void)area;
    hem_struct_sync(app);
    const char *mname = NULL;
    HemStructPlane pl;
    int have = plane_of(app, &pl, &mname) == 0;
    void *st = module(app, &mname);
    if (st) {
        controls(app, st, have ? &pl : NULL);
        if (have) { /* a control may have changed what is shown */
            have = plane_of(app, &pl, &mname) == 0;
        }
    }
    const struct nk_rect c = nk_window_get_content_region(ctx);
    const float used = nk_widget_bounds(ctx).y - c.y;
    nk_layout_row_dynamic(ctx, c.h - used - S(HEM_UI_S1), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    if (!st || !have) {
        hem_ui_state(ctx, b, HEM_UI_STATE_EMPTY, "No structures in this scene",
                     "Add a structures module (World \xe2\x96\xb8 Physics), as in "
                     "examples/world/struct_bracket.json");
        return;
    }
    HemStructView *stv = &app->stv;
    stv->shown_axis = pl.axis;
    stv->shown_position = pl.g->origin[pl.axis] + ((double)pl.layer + 0.5) * pl.g->cell[pl.axis];
    snprintf(stv->shown_unit, sizeof stv->shown_unit, "%s", pl.unit);
    const float side = b.w > S(HEM_UI_SIDE_BREAK) ? S(HEM_UI_SIDE_W) : 0.0f;
    const struct nk_rect plot =
        nk_rect(b.x, b.y + S(HEM_UI_FLOW_TOP), b.w - side - (side > 0 ? S(HEM_UI_S3) : 0),
                b.h - S(HEM_UI_FLOW_TOP));
    long hi = -1, hj = -1;
    const int hover = plane_plot(app, plot, &pl, mname, &hi, &hj);
    if (side > 0) {
        side_bar(app, nk_rect(b.x + b.w - side, b.y, side, b.h), st, mname);
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *mf = small_font(ctx);
    if (hover) {
        const size_t q = hem_struct_cell(&pl, hi, hj);
        double p[3];
        p[pl.axis] = stv->shown_position;
        p[pl.a1] = pl.g->origin[pl.a1] + ((double)hi + 0.5) * pl.g->cell[pl.a1];
        p[pl.a2] = pl.g->origin[pl.a2] + ((double)hj + 0.5) * pl.g->cell[pl.a2];
        char vv[40];
        if (!hem_struct_solid(&pl, q)) {
            snprintf(vv, sizeof vv, "void");
        } else {
            hem_format_si(hem_struct_value(&pl, q), pl.unit, 4, 0, vv, sizeof vv);
        }
        char px[32], py[32], pz[32];
        hem_format_si(p[0], "m", 4, 0, px, sizeof px);
        hem_format_si(p[1], "m", 4, 0, py, sizeof py);
        hem_format_si(p[2], "m", 4, 0, pz, sizeof pz);
        snprintf(buf, sizeof buf, "(%s, %s, %s)  %s = %s", px, py, pz, pl.q->label, vv);
    } else {
        char pos[32], mg[32];
        hem_format_si(stv->shown_position, "m", 4, 0, pos, sizeof pos);
        hem_format_number(stv->shown_magnification, 3, mg, sizeof mg);
        snprintf(buf, sizeof buf, "%s.%s  \xc2\xb7  plane %c = %s%s%s", mname, stv->quantity,
                 "xyz"[pl.axis], pos, stv -> deformed ? "  \xc2\xb7  deformed \xc3\x97" : "",
                 stv->deformed ? mg : "");
    }
    text_at(cv, mf, plot.x + plot.w - S(HEM_UI_S1), b.y + S(HEM_UI_S2), buf, HEM_COL_TEXT, 2);
}

/* ------------------------------------------------------------------ export and state */

int hem_struct_export(App *app, const char *path) {
    const char *mname = NULL;
    HemStructPlane pl;
    if (plane_of(app, &pl, &mname) != 0) {
        return -1;
    }
    FILE *fp = fopen(path, "w");
    if (!fp) {
        return -1;
    }
    fprintf(fp, "x_m,y_m,z_m,%s_%s,ux_m,uy_m,uz_m\n", app->stv.quantity,
            pl.unit[0] ? pl.unit : "1");
    const long n1 = (long)pl.g->n[pl.a1], n2 = (long)pl.g->n[pl.a2];
    for (long j = 0; j < n2; ++j) {
        for (long i = 0; i < n1; ++i) {
            double p[3];
            p[pl.axis] = pl.g->origin[pl.axis] + ((double)pl.layer + 0.5) * pl.g->cell[pl.axis];
            p[pl.a1] = pl.g->origin[pl.a1] + ((double)i + 0.5) * pl.g->cell[pl.a1];
            p[pl.a2] = pl.g->origin[pl.a2] + ((double)j + 0.5) * pl.g->cell[pl.a2];
            const size_t q = hem_struct_cell(&pl, i, j);
            if (!hem_struct_solid(&pl, q)) {
                fprintf(fp, "%.9g,%.9g,%.9g,,,,\n", p[0], p[1], p[2]);
            } else {
                fprintf(fp, "%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g\n", p[0], p[1], p[2],
                        hem_struct_value(&pl, q), pl.u[q], pl.u[pl.nc + q], pl.u[2 * pl.nc + q]);
            }
        }
    }
    return fclose(fp) == 0 ? 0 : -1;
}

static const char *axis_name(int a) {
    return a == 0 ? "x" : a == 1 ? "y" : a == 2 ? "z" : "auto";
}

void hem_struct_state(App *app, cJSON *o) {
    const HemStructView *stv = &app->stv;
    cJSON_AddStringToObject(o, "quantity", stv->quantity);
    cJSON_AddStringToObject(o, "axis", axis_name(stv->axis));
    if (isfinite(stv->position)) {
        cJSON_AddNumberToObject(o, "position", stv->position);
    }
    const double rg[2] = {stv->range[0], stv->range[1]};
    cJSON_AddItemToObject(o, "range", cJSON_CreateDoubleArray(rg, 2));
    cJSON_AddBoolToObject(o, "deformed", stv->deformed);
    cJSON_AddNumberToObject(o, "magnification", stv->magnification);
    const char *keys[16];
    const int nq = hem_struct_qty_count();
    for (int i = 0; i < nq && i < 16; ++i) {
        keys[i] = hem_struct_qty(i)->key;
    }
    cJSON_AddItemToObject(o, "quantities", cJSON_CreateStringArray(keys, nq));
    hem_struct_sync(app);
    const char *mname = NULL;
    void *st = module(app, &mname);
    if (!st) {
        return;
    }
    cJSON_AddStringToObject(o, "module", mname);
    const SmConfig *cfg = sm_module_config(st);
    static const char *const an[3] = {"dynamic", "static", "modal"};
    cJSON_AddStringToObject(o, "analysis", an[cfg->analysis % 3]);
    HemStructPlane pl;
    if (plane_of(app, &pl, &mname) == 0) {
        double lo, hi;
        range_of(stv, &pl, &lo, &hi);
        cJSON_AddStringToObject(o, "shown_axis", axis_name(pl.axis));
        cJSON_AddNumberToObject(o, "shown_position",
                                pl.g->origin[pl.axis] +
                                    ((double)pl.layer + 0.5) * pl.g->cell[pl.axis]);
        const double sr[2] = {lo, hi};
        cJSON_AddItemToObject(o, "shown_range", cJSON_CreateDoubleArray(sr, 2));
        cJSON_AddStringToObject(o, "unit", pl.unit);
        cJSON_AddNumberToObject(o, "shown_magnification", magnification_of(stv, &pl));
    }
    SmReport r;
    if (sm_module_report(st, &r) == 0) {
        cJSON *ro = cJSON_AddObjectToObject(o, "report");
        cJSON_AddNumberToObject(ro, "steps", (double)r.steps);
        cJSON_AddNumberToObject(ro, "time_s", r.time);
        cJSON_AddNumberToObject(ro, "u_max_m", r.u_max);
        cJSON_AddNumberToObject(ro, "von_mises_max_pa", r.vm_max);
        cJSON_AddNumberToObject(ro, "energy_stored_j", r.energy_stored);
        cJSON_AddNumberToObject(ro, "energy_in_j", r.energy_in);
        cJSON_AddNumberToObject(ro, "active_cells", r.active);
        cJSON_AddBoolToObject(ro, "on_gpu", r.on_gpu);
    }
    int count = 0;
    const double *f = sm_module_frequencies(st, &count);
    if (f && count > 0) {
        cJSON_AddItemToObject(o, "frequencies_hz", cJSON_CreateDoubleArray(f, count));
        cJSON_AddNumberToObject(o, "mode_shown", cfg->mode_shown);
    }
}
