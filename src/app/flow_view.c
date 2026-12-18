/*
 * Flow view (see flow_view.h). Drawn with Nuklear primitives in the style of the other results
 * views: the world's run bar, the plane as one filled rectangle per cell (blocks of cells on
 * large planes, so a frame stays within a few tens of thousands of rectangles), arrows on a
 * coarser grid, a colour bar under the plane and the flow's numbers at the side.
 */
#include "app/flow_view.h"

#include "app/a11y_ui.h"
#include "app/app.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "fluid/fluid.h"
#include "io/si_units.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(x)      ((x) * app->w->scale)
#define NO_BG     hem_nk(HEM_COL_NONE, 0)
#define WELL      HEM_COL_PLOT_WELL
#define BODY      HEM_COL_FLOW_BODY
#define ARROW     HEM_COL_FLOW_ARROW
#define MAX_ARROW 32 /* arrows across the longer side */

void hem_flow_init(HemFlowView *fv) {
    /* the pictures stay with their windows' renderers (their slots are reused, not added) */
    const void *owner[HEM_FV_WINDOWS];
    int id[HEM_FV_WINDOWS];
    for (int k = 0; k < HEM_FV_WINDOWS; ++k) {
        owner[k] = fv->img_owner[k];
        id[k] = fv->img_id[k];
    }
    memset(fv, 0, sizeof *fv);
    for (int k = 0; k < HEM_FV_WINDOWS; ++k) {
        fv->img_owner[k] = owner[k];
        fv->img_id[k] = id[k];
    }
    snprintf(fv->quantity, sizeof fv->quantity, "speed");
    fv->axis = -1;
    fv->position = NAN;
    fv->arrows = 1;
}

/* ------------------------------------------------------------------ data */

/* The first fluid module of the app's world (its name in *name), or NULL. */
static void *module(App *app, const char **name) {
    HemWorld *w = app->world.w;
    for (int m = 0; w && m < hem_world_module_count(w); ++m) {
        void *st = fl_world_module(w, m, name);
        if (st) {
            return st;
        }
    }
    return NULL;
}

const char *hem_flow_module_name(App *app) {
    const char *name = NULL;
    return module(app, &name) ? name : NULL;
}

/* key, label, field, component (-1 the magnitude of a vector, -2 the field's only value) */
typedef struct Qty {
    const char *key, *label, *field;
    int comp;
} Qty;

static const Qty k_base[] = {
    {"speed", "Speed", "u", -1},
    {"ux", "Velocity x", "u", 0},
    {"uy", "Velocity y", "u", 1},
    {"uz", "Velocity z", "u", 2},
    {"p", "Pressure", "p", -2},
    {"vorticity", "Vorticity", "vorticity", -1},
    {"rho", "Density", "rho", -2},
    {"T", "Temperature", "T", -2},
    {"lighthill", "Lighthill source", "lighthill", -2},
    {"wall_heat", "Heat into walls", "wall_heat", -2},
    {"mach", "Mach number", "mach", -2},
};
#define NBASE ((int)(sizeof k_base / sizeof k_base[0]))

static int field_of(App *app, const char *mname, const char *field) {
    char fname[160];
    snprintf(fname, sizeof fname, "%s.%s", mname, field);
    return hem_world_find_field(app->world.w, fname);
}

int hem_flow_quantities(App *app, const char **keys, const char **labels, int max) {
    const char *mname = NULL;
    void *st = module(app, &mname);
    if (!st) {
        return 0;
    }
    int n = 0;
    for (int i = 0; i < NBASE && n < max; ++i) {
        if (field_of(app, mname, k_base[i].field) >= 0) {
            keys[n] = k_base[i].key;
            labels[n] = k_base[i].label;
            ++n;
        }
    }
    const FlConfig *cfg = fl_module_config(st);
    for (int i = 0; cfg && i < cfg->nscalar && n < max; ++i) {
        keys[n] = labels[n] = cfg->scalar[i].name;
        ++n;
    }
    return n;
}

/* The plane being shown: field, component, grid and layer. */
typedef struct Plane {
    void *st;
    const char *mname;
    const FlModel *m;
    const float *d; /* the field's data */
    const float *u; /* the velocity's */
    const HemGridSpec *g;
    int comp;         /* as Qty.comp */
    int axis, a1, a2; /* normal, then the plane's horizontal and vertical axes */
    long layer;
    size_t nc;
    char unit[32];
    const char *label;
} Plane;

static int plane_of(App *app, Plane *pl) {
    memset(pl, 0, sizeof *pl);
    HemFlowView *fv = &app->fv;
    pl->st = module(app, &pl->mname);
    if (!pl->st || !(pl->m = fl_module_model(pl->st))) {
        return -1;
    }
    const char *field = NULL;
    for (int i = 0; i < NBASE; ++i) {
        if (strcmp(fv->quantity, k_base[i].key) == 0) {
            field = k_base[i].field;
            pl->comp = k_base[i].comp;
            pl->label = k_base[i].label;
        }
    }
    if (!field) { /* a scalar, by its name */
        field = fv->quantity;
        pl->comp = -2;
        pl->label = fv->quantity;
    }
    int fi = field_of(app, pl->mname, field);
    if (fi < 0) { /* the quantity is not in this module: speed */
        snprintf(fv->quantity, sizeof fv->quantity, "speed");
        field = "u";
        pl->comp = -1;
        pl->label = "Speed";
        fi = field_of(app, pl->mname, field);
    }
    HemFieldInfo info;
    if (fi < 0 || hem_world_field_info(app->world.w, fi, &info) != 0) {
        return -1;
    }
    snprintf(pl->unit, sizeof pl->unit, "%s", info.unit);
    pl->d = hem_world_field_data(app->world.w, fi);
    const int ui = field_of(app, pl->mname, "u");
    pl->u = ui >= 0 ? hem_world_field_data(app->world.w, ui) : NULL;
    pl->g = hem_world_region_grid(app->world.w, info.region);
    if (!pl->d || !pl->g) {
        return -1;
    }
    if (pl->comp == -1 && info.components < 3) {
        pl->comp = -2;
    }
    const HemGridSpec *g = pl->g;
    int axis = fv->axis;
    if (axis < 0 || axis > 2) { /* the thinnest axis: a 2D run's plane */
        axis = 2;
        for (int a = 1; a >= 0; --a) {
            axis = g->n[a] < g->n[axis] ? a : axis;
        }
    }
    pl->axis = axis;
    pl->a1 = (axis + 1) % 3;
    pl->a2 = (axis + 2) % 3;
    if (axis == 1) { /* y normal: x across, z up */
        pl->a1 = 0;
        pl->a2 = 2;
    }
    const double f = isfinite(fv->position)
                         ? floor((fv->position - g->origin[axis]) / g->cell[axis])
                         : floor(0.5 * (double)g->n[axis]);
    pl->layer = f < 0.0 ? 0 : f > (double)g->n[axis] - 1.0 ? (long)g->n[axis] - 1 : (long)f;
    pl->nc = (size_t)g->n[0] * g->n[1] * g->n[2];
    return 0;
}

static size_t cell_at(const Plane *pl, long i, long j) {
    size_t idx[3];
    idx[pl->axis] = (size_t)pl->layer;
    idx[pl->a1] = (size_t)i;
    idx[pl->a2] = (size_t)j;
    return idx[0] + (size_t)pl->g->n[0] * (idx[1] + (size_t)pl->g->n[1] * idx[2]);
}

static int is_body(const Plane *pl, size_t q) {
    return pl->m && q < pl->m->ncell && (pl->m->info[q] & 3u) != FL_KIND_FLUID;
}

static double value(const Plane *pl, size_t q) {
    if (pl->comp == -1) {
        const double x = pl->d[q], y = pl->d[pl->nc + q], z = pl->d[2 * pl->nc + q];
        return sqrt(x * x + y * y + z * z);
    }
    return pl->comp >= 0 ? pl->d[(size_t)pl->comp * pl->nc + q] : pl->d[q];
}

/* Signed quantities get a diverging map centred on zero. */
static int is_signed(const Plane *pl) {
    return pl->comp >= 0 || strcmp(pl->label, "Pressure") == 0 ||
           strcmp(pl->label, "Lighthill source") == 0;
}

/* ------------------------------------------------------------------ colours */

/* viridis, as a few stops interpolated */
static unsigned viridis(double t) {
    static const unsigned k[9] = HEM_VIRIDIS_STOPS;
    t = !(t > 0.0) ? 0.0 : t > 1.0 ? 1.0 : t; /* NaN too */
    const double x = t * 8.0;
    const int i = x >= 8.0 ? 7 : (int)x;
    const double f = x - i;
    unsigned out = 0;
    for (int s = 16; s >= 0; s -= 8) {
        const double a = (k[i] >> s) & 0xFF, b = (k[i + 1] >> s) & 0xFF;
        out |= (unsigned)(a + (b - a) * f + 0.5) << s;
    }
    return out;
}

/* blue - near-black - red, so the view's dark surface reads as zero */
static unsigned diverging(double t) {
    t = !(t > 0.0) ? 0.0 : t > 1.0 ? 1.0 : t; /* NaN too */
    const double s = 2.0 * t - 1.0, a = fabs(s);
    const double lo[3] = {0x16, 0x1C, 0x1A};
    const double hi[3] = {s < 0.0 ? 0x3D : 0xFF, s < 0.0 ? 0x8B : 0x6B, s < 0.0 ? 0xFF : 0x4A};
    unsigned out = 0;
    for (int c = 0; c < 3; ++c) {
        out = (out << 8) | (unsigned)(lo[c] + (hi[c] - lo[c]) * pow(a, 0.8) + 0.5);
    }
    return out;
}

unsigned hem_flow_colormap(int sgn, double t) {
    return sgn ? diverging(t) : viridis(t);
}

static unsigned colour(int sgn, double v, double lo, double hi) {
    const double t = hi > lo ? (v - lo) / (hi - lo) : 0.5;
    return sgn ? diverging(t) : viridis(t);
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

/* the shared empty state: centred, and ended with an ellipsis in a narrow view */
static void empty_state(App *app, struct nk_rect area, const char *title, const char *hint) {
    hem_ui_state(app->w->nk, area, HEM_UI_STATE_EMPTY, title, hint);
}

static void arrow(struct nk_command_buffer *cv, float x, float y, float dx, float dy, float w,
                  struct nk_color c) {
    const float len = sqrtf(dx * dx + dy * dy);
    if (len < 1.5f) {
        nk_fill_circle(cv, nk_rect(x - w, y - w, 2 * w, 2 * w), c);
        return;
    }
    const float ex = x + dx, ey = y + dy, ux = dx / len, uy = dy / len;
    const float hl = fminf(len * 0.4f, 4.0f * w + 2.0f);
    nk_stroke_line(cv, x, y, ex - ux * hl * 0.6f, ey - uy * hl * 0.6f, w, c);
    nk_fill_triangle(cv, ex, ey, ex - ux * hl - uy * hl * 0.5f, ey - uy * hl + ux * hl * 0.5f,
                     ex - ux * hl + uy * hl * 0.5f, ey - uy * hl - ux * hl * 0.5f, c);
}

/* The plane in b, keeping the cells square. Returns the hovered cell (i, j) or 0. */
static int plane_plot(App *app, struct nk_rect b, const Plane *pl, long *hi_i, long *hi_j) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *sf = small_font(ctx);
    HemFlowView *fv = &app->fv;
    const HemGridSpec *g = pl->g;
    const long n1 = (long)g->n[pl->a1], n2 = (long)g->n[pl->a2];
    const double w1 = n1 * g->cell[pl->a1], w2 = n2 * g->cell[pl->a2];
    const float bar = S(HEM_UI_FLOW_BAR_H);
    const float aw = b.w, ah = b.h - bar;
    const float sc = (float)fmin(aw / w1, ah / w2);
    const float pw = (float)(w1 * sc), ph = (float)(w2 * sc);
    const float x0 = b.x + (aw - pw) * 0.5f, y0 = b.y + (ah - ph) * 0.5f;
    nk_fill_rect(cv,
                 nk_rect(x0 - S(HEM_UI_NUDGE), y0 - S(HEM_UI_NUDGE), pw + 2 * S(HEM_UI_NUDGE),
                         ph + 2 * S(HEM_UI_NUDGE)),
                 S(HEM_UI_R_INSET), hem_nk(WELL, 255));
    /* the colour range: automatic over the fluid cells, or the one set */
    const int sgn = is_signed(pl);
    double lo = INFINITY, hi = -INFINITY;
    for (long j = 0; j < n2; ++j) {
        for (long i = 0; i < n1; ++i) {
            const size_t q = cell_at(pl, i, j);
            const double v = value(pl, q);
            if (!is_body(pl, q) && isfinite(v)) {
                lo = fmin(lo, v);
                hi = fmax(hi, v);
            }
        }
    }
    if (fv->range[1] > fv->range[0] && isfinite(fv->range[0]) && isfinite(fv->range[1])) {
        lo = fv->range[0];
        hi = fv->range[1];
    } else if (!(hi >= lo)) {
        lo = 0.0;
        hi = 1.0;
    } else if (sgn) {
        const double m = fmax(fabs(lo), fabs(hi));
        lo = -m;
        hi = m;
    }
    if (!(hi > lo) || !isfinite(hi - lo)) {
        lo = isfinite(lo) ? lo : 0.0;
        hi = lo + (lo != 0.0 ? fabs(lo) * 1e-6 : 1.0);
    }
    fv->shown_lo = lo;
    fv->shown_hi = hi;
    {
        /* the plane in words (WCAG 2.2 SC 1.1.1): what, where, the range shown */
        char a[48], z[48], pos[48], d[512];
        hem_a11y_format(lo, pl->unit, a, sizeof a);
        hem_a11y_format(hi, pl->unit, z, sizeof z);
        hem_format_length((double)pl->layer * g->cell[pl->axis], pos, sizeof pos);
        snprintf(d, sizeof d,
                 "%s of %s on the plane normal to %c at layer %ld (%s from the grid's start), "
                 "%ld by %ld cells; colours from %s to %s; bodies in grey%s. The side bar has "
                 "the forces and flow rates; File > Export saves the plane as a table.",
                 pl->label ? pl->label : "Field", pl->mname ? pl->mname : "the flow",
                 "xyz"[pl->axis], pl -> layer, pos, n1, n2, a, z,
                 fv -> arrows ? ", arrows for the velocity" : "");
        hem_a11y_ui_image(ctx, b, "Flow plane", d);
    }
    /* the cells as one picture (a pixel per cell, a block of cells per pixel past 4096): the
     * UI's 16-bit indices hold about 8000 rectangles, not a plane of cells */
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
            const size_t q = cell_at(pl, ic, jc);
            const double v = value(pl, q);
            const unsigned col = is_body(pl, q) ? BODY
                                 : isfinite(v)  ? colour(sgn, v, lo, hi)
                                                : WELL;
            unsigned char *o = px + 4u * ((size_t)y * (size_t)iw + (size_t)x);
            o[0] = (unsigned char)(col >> 16);
            o[1] = (unsigned char)(col >> 8);
            o[2] = (unsigned char)col;
            o[3] = 255;
        }
    }
    HemUiRenderer *ui = &app->w->ui;
    int slot = -1;
    for (int k = 0; k < HEM_FV_WINDOWS && slot < 0; ++k) {
        slot = fv->img_owner[k] == ui ? k : slot;
    }
    for (int k = 0; k < HEM_FV_WINDOWS && slot < 0; ++k) {
        slot = fv->img_owner[k] == NULL ? k : slot;
    }
    slot = slot < 0 ? 0 : slot;
    const struct nk_image img =
        px ? hem_ui_renderer_set_image(ui, fv->img_owner[slot] == ui ? fv->img_id[slot] : 0, px, iw,
                                       ih)
           : nk_image_id(0);
    free(px);
    if (img.handle.id > 0) {
        fv->img_owner[slot] = ui;
        fv->img_id[slot] = img.handle.id;
        nk_draw_image(cv, nk_rect(x0, y0, pw, ph), &img, hem_nk(HEM_COL_WHITE, 255));
    }
    const float cw = pw / (float)n1, ch = ph / (float)n2;
    /* arrows: the in-plane velocity, scaled to the fastest cell of the plane */
    if (fv->arrows && pl->u) {
        const long step = (n1 > n2 ? n1 : n2) / MAX_ARROW > 1 ? (n1 > n2 ? n1 : n2) / MAX_ARROW : 1;
        double umax = 0.0;
        for (long j = 0; j < n2; ++j) {
            for (long i = 0; i < n1; ++i) {
                const size_t q = cell_at(pl, i, j);
                if (!is_body(pl, q)) {
                    const double a = pl->u[(size_t)pl->a1 * pl->nc + q],
                                 c = pl->u[(size_t)pl->a2 * pl->nc + q];
                    const double m = sqrt(a * a + c * c);
                    umax = isfinite(m) ? fmax(umax, m) : umax; /* an unstable run: NaN */
                }
            }
        }
        const float span = (float)step * fminf(cw, ch) * 0.9f;
        for (long j = step / 2; umax > 0.0 && j < n2; j += step) {
            for (long i = step / 2; i < n1; i += step) {
                const size_t q = cell_at(pl, i, j);
                if (is_body(pl, q)) {
                    continue;
                }
                const double a = pl->u[(size_t)pl->a1 * pl->nc + q],
                             c = pl->u[(size_t)pl->a2 * pl->nc + q];
                if (!isfinite(a) || !isfinite(c)) {
                    continue; /* NaN coordinates would spoil the whole frame's drawing */
                }
                const float cx = x0 + ((float)i + 0.5f) * cw, cy = y0 + ph - ((float)j + 0.5f) * ch;
                arrow(cv, cx, cy, (float)(a / umax) * span, -(float)(c / umax) * span,
                      S(HEM_UI_STROKE_GLYPH), hem_nk(ARROW, HEM_A_GLYPH));
            }
        }
    }
    /* axes' names and the colour bar */
    char buf[96], la[40], lb[40];
    const char *ax = "xyz";
    /* inside the plane's corners, on a dark chip, so nothing outside it is covered */
    snprintf(buf, sizeof buf, "%c \xe2\x86\x92  %c \xe2\x86\x91", ax[pl->a1], ax[pl->a2]);
    {
        const float tw = text_w(sf, buf) + S(HEM_UI_FLOW_CHIP_PAD_X),
                    th = sf->height + S(HEM_UI_FLOW_CHIP_PAD_Y);
        nk_fill_rect(cv, nk_rect(x0 + S(HEM_UI_S1), y0 + ph - th - S(HEM_UI_S1), tw, th),
                     S(HEM_UI_R_INSET), hem_nk(WELL, HEM_A_GLYPH));
        text_at(cv, sf, x0 + S(HEM_UI_FLOW_LABEL_X), y0 + ph - S(HEM_UI_S1) - th * 0.5f, buf,
                HEM_COL_TEXT, 0);
    }
    const float bx = x0, bw = pw < S(HEM_UI_FLOW_BAR_MIN_W) ? S(HEM_UI_FLOW_BAR_MIN_W) : pw,
                by = b.y + b.h - S(HEM_UI_FLOW_BAR_Y);
    const int nb = 64;
    for (int k = 0; k < nb; ++k) {
        const double t = (k + 0.5) / nb;
        nk_fill_rect(cv, nk_rect(bx + bw * (float)k / nb, by, bw / nb + 0.5f, S(HEM_UI_S2)), 0,
                     hem_nk(sgn ? diverging(t) : viridis(t), 255));
    }
    hem_format_si(lo, pl->unit, 3, 0, la, sizeof la);
    hem_format_si(hi, pl->unit, 3, 0, lb, sizeof lb);
    text_at(cv, sf, bx, by - S(HEM_UI_S2), la, HEM_COL_TEXT_DIM, 0);
    text_at(cv, sf, bx + bw, by - S(HEM_UI_S2), lb, HEM_COL_TEXT_DIM, 2);
    text_at(cv, sf, bx + bw * 0.5f, by - S(HEM_UI_S2), pl->label, HEM_COL_TEXT, 1);
    const struct nk_input *in = &ctx->input;
    if (in->mouse.pos.x >= x0 && in->mouse.pos.x < x0 + pw && in->mouse.pos.y >= y0 &&
        in->mouse.pos.y < y0 + ph) {
        *hi_i = (long)((in->mouse.pos.x - x0) / cw);
        *hi_j = (long)((y0 + ph - in->mouse.pos.y) / ch);
        *hi_i = *hi_i < n1 ? *hi_i : n1 - 1;
        *hi_j = *hi_j < n2 ? *hi_j : n2 - 1;
        return 1;
    }
    return 0;
}

static void row(struct nk_command_buffer *cv, const struct nk_user_font *f, struct nk_rect b,
                float *y, const char *k, const char *v) {
    if (*y > b.y + b.h - 8.0f) {
        return;
    }
    text_at(cv, f, b.x + 10.0f, *y, k, HEM_COL_TEXT_DIM, 0);
    text_at(cv, f, b.x + b.w - 10.0f, *y, v, HEM_COL_TEXT, 2);
    *y += f->height + 6.0f;
}

/* The flow's numbers: the run, then forces, planes and budgets (read out to screen readers). */
static void side_bar_draw(App *app, struct nk_rect b, const Plane *pl);
static void side_bar(App *app, struct nk_rect b, const Plane *pl) {
    g_say = app->w->nk;
    side_bar_draw(app, b, pl);
    g_say = NULL;
}

static void side_bar_draw(App *app, struct nk_rect b, const Plane *pl) {
    struct nk_command_buffer *cv = nk_window_get_canvas(app->w->nk);
    const struct nk_user_font *sf = small_font(app->w->nk);
    nk_fill_rect(cv, b, S(HEM_UI_R_CHIP), hem_nk(HEM_COL_HEADER, HEM_A_CARD));
    FlReport r;
    memset(&r, 0, sizeof r);
    if (fl_module_report(pl->st, &r) != 0) {
        return;
    }
    char v[64], t[96];
    float y = b.y + S(HEM_UI_CARD_TITLE_Y);
    text_at(cv, app->w->nk->style.font, b.x + S(HEM_UI_CARD_INSET), y, pl->mname, HEM_COL_TITLE, 0);
    y += S(HEM_UI_CARD_HEAD);
    snprintf(v, sizeof v, "%d cells, %s", r.active, r.on_gpu ? "GPU" : "CPU");
    row(cv, sf, b, &y, "Fluid", v);
    hem_format_number(r.reynolds, 4, v, sizeof v);
    row(cv, sf, b, &y, "Reynolds", v);
    snprintf(v, sizeof v, "%.3f", r.mach_max);
    row(cv, sf, b, &y, "Mach (fastest)", v);
    hem_format_si(r.u_max, "m/s", 3, 0, v, sizeof v);
    row(cv, sf, b, &y, "Fastest", v);
    {
        char p0[32], p1[32];
        hem_format_si(r.p_min, "Pa", 3, 0, p0, sizeof p0);
        hem_format_si(r.p_max, "Pa", 3, 0, p1, sizeof p1);
        snprintf(t, sizeof t, "%s to %s", p0, p1);
        row(cv, sf, b, &y, "Pressure", t);
    }
    if (r.compressible) {
        char d0[32], d1[32];
        hem_format_number(r.rho_min, 4, d0, sizeof d0);
        hem_format_number(r.rho_max, 4, d1, sizeof d1);
        snprintf(t, sizeof t, "%s to %s kg/m\xc2\xb3", d0, d1);
        row(cv, sf, b, &y, "Density", t);
        hem_format_si(r.sound_speed, "m/s", 4, 0, v, sizeof v);
        row(cv, sf, b, &y, "Sound speed", v);
        snprintf(v, sizeof v, "%.4f  \xc2\xb7  %ld steps", r.gamma, r.steps);
        row(cv, sf, b, &y, "gamma", v);
    } else {
        snprintf(v, sizeof v, "%.4f  \xc2\xb7  %ld steps", r.tau, r.steps);
        row(cv, sf, b, &y, "tau", v);
    }
    if (r.mass_initial > 0.0) {
        hem_format_sci((r.mass - r.mass_initial - r.mass_inflow) / r.mass_initial, 3, "", v,
                       sizeof v);
        row(cv, sf, b, &y, "Mass drift", v);
    }
    if (r.t_max > r.t_min) {
        snprintf(v, sizeof v, "%.2f to %.2f K", r.t_min, r.t_max);
        row(cv, sf, b, &y, "Temperature", v);
        hem_format_si(r.heat_to_walls, "W", 3, 0, v, sizeof v);
        row(cv, sf, b, &y, "Heat into bodies", v);
    }
    for (int k = 0; k < r.nforce; ++k) {
        y += S(HEM_UI_CARD_GAP);
        text_at(cv, sf, b.x + S(HEM_UI_CARD_INSET), y, r.force[k].name, HEM_COL_TITLE, 0);
        y += sf->height + S(HEM_UI_CARD_GAP);
        snprintf(v, sizeof v, "%.3f  (now %.3f)", r.force[k].cd, r.force[k].cd_now);
        row(cv, sf, b, &y, "Cd", v);
        snprintf(v, sizeof v, "%.3f  (now %.3f)", r.force[k].cl, r.force[k].cl_now);
        row(cv, sf, b, &y, "Cl", v);
        if (r.force[k].strouhal > 0.0) {
            snprintf(v, sizeof v, "%.4f", r.force[k].strouhal);
        } else {
            snprintf(v, sizeof v, "not periodic yet");
        }
        row(cv, sf, b, &y, "Strouhal", v);
    }
    for (int k = 0; k < r.nplane; ++k) {
        hem_format_si(r.plane[k].flow, "m\xc2\xb3/s", 3, 0, v, sizeof v);
        row(cv, sf, b, &y, r.plane[k].name, v);
    }
}

void hem_flow_draw(App *app, struct nk_rect area) {
    struct nk_context *ctx = app->w->nk;
    HemWorldRun *wr = &app->world;
    char buf[768];
    /* the run bar, as in the Sound view */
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
    Plane pl;
    if (plane_of(app, &pl) != 0) {
        empty_state(app, b, "No flow in this scene",
                    "Add a fluid module (World \xe2\x96\xb8 Physics, or the fluid.setup "
                    "operator), as in examples/world/fluid_cylinder.json");
        return;
    }
    HemFlowView *fv = &app->fv;
    fv->shown_axis = pl.axis;
    fv->shown_position = pl.g->origin[pl.axis] + ((double)pl.layer + 0.5) * pl.g->cell[pl.axis];
    snprintf(fv->shown_unit, sizeof fv->shown_unit, "%s", pl.unit);
    const float side = b.w > S(HEM_UI_SIDE_BREAK) ? S(HEM_UI_SIDE_W) : 0.0f;
    const struct nk_rect plot =
        nk_rect(b.x, b.y + S(HEM_UI_FLOW_TOP), b.w - side - (side > 0 ? S(HEM_UI_S3) : 0),
                b.h - S(HEM_UI_FLOW_TOP));
    long hi = -1, hj = -1;
    const int hover = plane_plot(app, plot, &pl, &hi, &hj);
    if (side > 0) {
        side_bar(app, nk_rect(b.x + b.w - side, b.y, side, b.h), &pl);
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *mf = small_font(ctx);
    char pos[32];
    hem_format_si(fv->shown_position, "m", 4, 0, pos, sizeof pos);
    if (hover) {
        const size_t q = cell_at(&pl, hi, hj);
        double p[3];
        p[pl.axis] = fv->shown_position;
        p[pl.a1] = pl.g->origin[pl.a1] + ((double)hi + 0.5) * pl.g->cell[pl.a1];
        p[pl.a2] = pl.g->origin[pl.a2] + ((double)hj + 0.5) * pl.g->cell[pl.a2];
        char vv[40];
        if (is_body(&pl, q)) {
            snprintf(vv, sizeof vv, "a body");
        } else {
            hem_format_si(value(&pl, q), pl.unit, 4, 0, vv, sizeof vv);
        }
        char px[32], py[32], pz[32];
        hem_format_si(p[0], "m", 4, 0, px, sizeof px);
        hem_format_si(p[1], "m", 4, 0, py, sizeof py);
        hem_format_si(p[2], "m", 4, 0, pz, sizeof pz);
        snprintf(buf, sizeof buf, "(%s, %s, %s)  %s = %s", px, py, pz, pl.label, vv);
    } else {
        snprintf(buf, sizeof buf, "%s.%s  \xc2\xb7  plane %c = %s", pl.mname, fv->quantity,
                 "xyz"[pl.axis], pos);
    }
    text_at(cv, mf, plot.x + plot.w - S(HEM_UI_S1), b.y + S(HEM_UI_S2), buf, HEM_COL_TEXT, 2);
}

/* ------------------------------------------------------------------ export */

int hem_flow_export(App *app, const char *path) {
    Plane pl;
    if (plane_of(app, &pl) != 0) {
        return -1;
    }
    FILE *fp = fopen(path, "w");
    if (!fp) {
        return -1;
    }
    fprintf(fp, "x_m,y_m,z_m,%s_%s\n", app->fv.quantity, pl.unit[0] ? pl.unit : "1");
    const long n1 = (long)pl.g->n[pl.a1], n2 = (long)pl.g->n[pl.a2];
    for (long j = 0; j < n2; ++j) {
        for (long i = 0; i < n1; ++i) {
            double p[3];
            p[pl.axis] = pl.g->origin[pl.axis] + ((double)pl.layer + 0.5) * pl.g->cell[pl.axis];
            p[pl.a1] = pl.g->origin[pl.a1] + ((double)i + 0.5) * pl.g->cell[pl.a1];
            p[pl.a2] = pl.g->origin[pl.a2] + ((double)j + 0.5) * pl.g->cell[pl.a2];
            const size_t q = cell_at(&pl, i, j);
            if (is_body(&pl, q)) {
                fprintf(fp, "%.9g,%.9g,%.9g,\n", p[0], p[1], p[2]);
            } else {
                fprintf(fp, "%.9g,%.9g,%.9g,%.9g\n", p[0], p[1], p[2], value(&pl, q));
            }
        }
    }
    return fclose(fp) == 0 ? 0 : -1;
}
