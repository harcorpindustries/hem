/*
 * The Sketch view (sketch_view.h). Each frame it reads the sketch from the document, builds the
 * solver's sketch for its geometry, and draws: the grid, the curves (solid; construction
 * geometry dashed; free geometry in the accent colour, fully defined in the text colour, picked
 * thicker on a dark halo), the points (filled when defined, rings when free), the constraint
 * glyphs and the dimensions on chips (conflicting ones in the error tone with "!", redundant
 * ones in brackets: never colour alone), and while a tool draws, the snap cue with its name and
 * the preview. The pointer picks, drags points (sketch.drag), pans (right or middle button) and
 * zooms (scroll); the tools add geometry through the operators, with the constraints the snaps
 * imply.
 */
#include "app/sketch_view.h"

#include "app/a11y_ui.h"
#include "app/app.h"
#include "app/cam3d.h"
#include "app/glass.h"
#include "app/inspect.h"
#include "app/prefs.h"
#include "app/sketch_ui.h"
#include "app/ui_drawdata.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "cad/design.h"
#include "hem/hem.h"
#include "cad/snap.h"
#include "cad/sketch_ops.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(x) ((x) * app->w->scale)

/* ------------------------------------------------------------------ tools */

static const struct {
    const char *name, *key, *help;
    int clicks; /* clicks that finish it (0: until Enter) */
    HemSkIcon icon;
} k_tools[HEM_SKT_COUNT] = {
    {"Select", "Esc",
     "Click geometry to select it (Shift adds), drag a point to move it, click a constraint's "
     "badge to select it.",
     0, HEM_SKI_SELECT},
    {"Point", ".", "Click to place a point.", 1, HEM_SKI_POINT},
    {"Line", "L", "Click the start, then the end. Type a length for an exact value.", 2,
     HEM_SKI_LINE},
    {"Polyline", "P",
     "Click each corner; Enter or Esc ends it, a click on the first corner closes it. Type a "
     "length for an exact side.",
     0, HEM_SKI_POLYLINE},
    {"Arc", "A", "Click its centre, its start, then its end (counter-clockwise).", 3, HEM_SKI_ARC},
    {"Circle", "C", "Click its centre, then a point on it. Type a radius for an exact size.", 2,
     HEM_SKI_CIRCLE},
    {"Ellipse", "E", "Click its centre, the end of its long axis, then a point on it.", 3,
     HEM_SKI_ELLIPSE},
    {"Spline", "S", "Click each control point; Enter ends it.", 0, HEM_SKI_SPLINE},
    {"Rectangle", "R",
     "Click two opposite corners. Type a width, then Tab and a height, for exact sizes.", 2,
     HEM_SKI_RECTANGLE},
    {"Dimension", "D",
     "Click a line for its length, a circle or arc for its size, or two points for the "
     "distance between them; then type the value.",
     0, HEM_SKI_DIMENSION},
    {"Trim", "T", "Click the piece of a curve to cut away, up to where other curves cross it.", 0,
     HEM_SKI_TRIM},
    {"Extend", "", "Click near the end of a line or arc to stretch it to the next curve.", 0,
     HEM_SKI_EXTEND},
    {"Split", "", "Click a line, arc or spline where it should be cut in two.", 0, HEM_SKI_SPLIT},
};

/* A tool that draws geometry from clicks in the plane (snapping, previews, typed values). */
static int draws(int tool) {
    return tool >= HEM_SKT_POINT && tool <= HEM_SKT_RECTANGLE;
}

const char *hem_sketch_tool_name(int tool) {
    return tool >= 0 && tool < HEM_SKT_COUNT ? k_tools[tool].name : "";
}
const char *hem_sketch_tool_key(int tool) {
    return tool >= 0 && tool < HEM_SKT_COUNT ? k_tools[tool].key : "";
}
const char *hem_sketch_tool_help(int tool) {
    return tool >= 0 && tool < HEM_SKT_COUNT ? k_tools[tool].help : "";
}

static void entry_close(HemDesignUi *d) {
    d->entry = HEM_SKE_NONE;
    d->entry_field = 0;
    d->entry_commit = 0;
    d->entry_text[0][0] = d->entry_text[1][0] = 0;
    d->entry_target[0] = 0;
}

void hem_sketch_set_tool(App *app, int tool) {
    HemDesignUi *d = &app->design;
    d->draw_tool = tool >= 0 && tool < HEM_SKT_COUNT ? tool : HEM_SKT_SELECT;
    d->n_clicks = 0;
    d->drag[0] = 0;
    d->menu = HEM_SKM_NONE;
    if (d->entry == HEM_SKE_DRAW || d->entry == HEM_SKE_VALUE) {
        entry_close(d);
    }
}

static const char *sget(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

/* ------------------------------------------------------------------ opening and finishing */

int hem_sketch_edit(App *app, const char *sketch) {
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    const cJSON *sk = hem_design_find(cJSON_GetObjectItemCaseSensitive(doc, "sketches"), sketch);
    const char *id = sget(sk, "id");
    int rc = -1;
    if (id) {
        HemDesignUi *d = &app->design;
        if (app->w->view_mode != HEM_VIEW_SKETCH) {
            d->prev_view = app->w->view_mode;
        }
        snprintf(d->editing, sizeof d->editing, "%s", id);
        snprintf(d->sketch, sizeof d->sketch, "%s", id);
        d->ppm = 0.0; /* fitted on the first frame */
        d->n_picks = 0;
        d->constraint[0] = 0;
        d->help = 0;
        entry_close(d);
        hem_sketch_set_tool(app, HEM_SKT_SELECT);
        app->w->view_mode = HEM_VIEW_SKETCH;
        /* the sketch is what Properties shows */
        const int i = hem_design_index(cJSON_GetObjectItemCaseSensitive(doc, "sketches"), id);
        app->sel_kind = HEM_SEL_DESIGN;
        app->sel_index = hem_design_sel(2, i);
        rc = 0;
    }
    cJSON_Delete(doc);
    return rc;
}

void hem_sketch_finish(App *app) {
    HemDesignUi *d = &app->design;
    d->editing[0] = 0;
    hem_sketch_set_tool(app, HEM_SKT_SELECT);
    entry_close(d);
    d->help = 0;
    if (app->w->view_mode == HEM_VIEW_SKETCH) {
        app->w->view_mode = d->prev_view != HEM_VIEW_SKETCH ? d->prev_view : 3;
    }
}

int hem_sketch_new(App *app, const char *plane) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "plane", plane && plane[0] ? plane : "XY");
    cJSON *res = NULL;
    char err[256] = "";
    int rc = hem_app_tool_run(app, "sketch.create", p, &res, err, sizeof err);
    cJSON_Delete(p);
    const char *id = sget(res, "id");
    if (rc == 0 && (!id || hem_sketch_edit(app, id) != 0)) {
        rc = -1;
        snprintf(err, sizeof err, "the new sketch was not found");
    }
    if (rc == 0) {
        const char *name = sget(res, "name") ? sget(res, "name") : id;
        hem_app_notice(app, HEM_COL_ACCENT, "New sketch %s on %s", name,
                       plane && plane[0] ? plane : "XY");
    } else {
        hem_app_notice(app, HEM_COL_WARN, "No new sketch: %s", err);
    }
    cJSON_Delete(res);
    return rc;
}

/* The Tools tab's New sketch: after its OK, the new sketch opens in the Sketch view. */
static void created(App *app, const cJSON *result) {
    const char *id = sget(result, "id");
    if (id) {
        (void)hem_sketch_edit(app, id);
    }
}

static const HemAppTool k_app_tools[] = {{"sketch.create", NULL, NULL, NULL, created}};

const HemAppTool *hem_sketch_app_tools(int *count) {
    *count = (int)(sizeof k_app_tools / sizeof k_app_tools[0]);
    return k_app_tools;
}

const char *hem_sketch_view_title(const App *app) {
    static char title[96];
    if (!app->design.editing[0]) {
        return "Sketch";
    }
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    const cJSON *sk =
        hem_design_find(cJSON_GetObjectItemCaseSensitive(doc, "sketches"), app->design.editing);
    snprintf(title, sizeof title, "Sketch  \xc2\xb7  %s", sget(sk, "name") ? sget(sk, "name") : "");
    cJSON_Delete(doc);
    return title;
}

int hem_sketch_editing(const App *app) {
    return app->design.editing[0] != 0;
}

int hem_sketch_slows_run(const App *app) {
    return app->design.editing[0] && app->main_w.view_mode == HEM_VIEW_SKETCH &&
           app->sim.state == HEM_SIM_RUNNING;
}

/* ------------------------------------------------------------------ the frame's data */

typedef struct Frame {
    cJSON *doc;
    const cJSON *sk, *ents, *cons, *solve;
    HemDesignVars vars;
    HemSketch s;
    int built;
    struct nk_rect area;
    double cx, cy, ppm;
    HemCurve2 *curves; /* the entities that are curves */
    int *curve_ent;
    int nc;
    double *pts; /* the point entities, x y pairs */
    int *pt_ent;
    int np;
} Frame;

static void to_screen(const Frame *f, double u, double v, float *x, float *y) {
    *x = (float)(f->area.x + 0.5 * f->area.w + (u - f->cx) * f->ppm);
    *y = (float)(f->area.y + 0.5 * f->area.h - (v - f->cy) * f->ppm);
}

static void to_plane(const Frame *f, double x, double y, double *u, double *v) {
    *u = f->cx + (x - (f->area.x + 0.5 * f->area.w)) / f->ppm;
    *v = f->cy - (y - (f->area.y + 0.5 * f->area.h)) / f->ppm;
}

static void frame_free(Frame *f) {
    for (int i = 0; i < f->nc; ++i) {
        hem_curve2_free(&f->curves[i]);
    }
    free(f->curves);
    free(f->curve_ent);
    free(f->pts);
    free(f->pt_ent);
    if (f->built) {
        hem_sketch_free(&f->s);
    }
    hem_design_vars_free(&f->vars);
    cJSON_Delete(f->doc);
    memset(f, 0, sizeof *f);
}

/* Read the sketch being edited. 0, or -1 when it is gone. */
static int frame_load(App *app, Frame *f) {
    memset(f, 0, sizeof *f);
    f->doc = hem_inspect_doc(&app->sim.scene);
    f->sk =
        hem_design_find(cJSON_GetObjectItemCaseSensitive(f->doc, "sketches"), app->design.editing);
    if (!f->sk) {
        cJSON_Delete(f->doc);
        f->doc = NULL;
        return -1;
    }
    f->ents = cJSON_GetObjectItemCaseSensitive(f->sk, "entities");
    f->cons = cJSON_GetObjectItemCaseSensitive(f->sk, "constraints");
    f->solve = cJSON_GetObjectItemCaseSensitive(f->sk, "solve");
    char err[256];
    if (hem_design_vars(f->doc, &f->vars, err, sizeof err) != 0) {
        memset(&f->vars, 0, sizeof f->vars);
    }
    f->built = hem_design_sketch_build(f->sk, &f->vars, &f->s, err, sizeof err) == 0;
    if (!f->built) {
        return 0;
    }
    const int n = f->s.n_ent;
    f->curves = (HemCurve2 *)calloc((size_t)(n > 0 ? n : 1), sizeof *f->curves);
    f->curve_ent = (int *)calloc((size_t)(n > 0 ? n : 1), sizeof(int));
    f->pts = (double *)calloc((size_t)(n > 0 ? 2 * n : 2), sizeof(double));
    f->pt_ent = (int *)calloc((size_t)(n > 0 ? n : 1), sizeof(int));
    if (!f->curves || !f->curve_ent || !f->pts || !f->pt_ent) {
        return 0;
    }
    for (int i = 0; i < n; ++i) {
        if (f->s.ent[i].kind == HEM_SK_POINT) {
            f->pts[2 * f->np] = f->s.ent[i].at[0];
            f->pts[2 * f->np + 1] = f->s.ent[i].at[1];
            f->pt_ent[f->np++] = i;
        } else if (hem_design_entity_curve(&f->s, i, &f->curves[f->nc]) == 0) {
            f->curve_ent[f->nc++] = i;
        }
    }
    return 0;
}

static const char *ent_id(const Frame *f, int i) {
    return sget(cJSON_GetArrayItem(f->ents, i), "id");
}

static int in_list(const cJSON *arr, const char *id, const char *key) {
    const cJSON *x;
    cJSON_ArrayForEach(x, arr) {
        const char *v = key ? sget(x, key) : (cJSON_IsString(x) ? x->valuestring : NULL);
        if (v && id && strcmp(v, id) == 0) {
            return 1;
        }
    }
    return 0;
}

static int is_free(const Frame *f, int i) {
    return in_list(cJSON_GetObjectItemCaseSensitive(f->solve, "free"), ent_id(f, i), "entity");
}

static int is_picked(const App *app, const char *id) {
    for (int i = 0; id && i < app->design.n_picks; ++i) {
        if (strcmp(app->design.picks[i], id) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Fit the sketch into `room` (the part of the view the bars and cards leave free). */
static void fit(App *app, Frame *f, struct nk_rect room) {
    double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
    for (int i = 0; i < f->np; ++i) {
        for (int a = 0; a < 2; ++a) {
            lo[a] = fmin(lo[a], f->pts[2 * i + a]);
            hi[a] = fmax(hi[a], f->pts[2 * i + a]);
        }
    }
    for (int i = 0; i < f->nc; ++i) {
        double cl[2], ch[2];
        hem_curve2_box(&f->curves[i], cl, ch);
        for (int a = 0; a < 2; ++a) {
            lo[a] = fmin(lo[a], cl[a]);
            hi[a] = fmax(hi[a], ch[a]);
        }
    }
    if (!(room.w > 0.0f) || !(room.h > 0.0f)) {
        room = f->area;
    }
    const double margin = S(HEM_UI_SK_FIT_MARGIN);
    const double w = fmax(room.w - 2.0 * margin, 1.0), h = fmax(room.h - 2.0 * margin, 1.0);
    /* the room's centre, from the view's centre (where cx, cy are drawn), in pixels */
    const double ox = room.x + 0.5 * room.w - (f->area.x + 0.5 * f->area.w);
    const double oy = room.y + 0.5 * room.h - (f->area.y + 0.5 * f->area.h);
    double mid[2] = {0.0, 0.0};
    if (lo[0] > hi[0]) { /* nothing yet: 0.1 m across, the origin in the middle */
        app->design.ppm = fmin(room.w, room.h) / 0.1;
    } else {
        const double ex = fmax(hi[0] - lo[0], 1e-6), ey = fmax(hi[1] - lo[1], 1e-6);
        app->design.ppm = fmin(w / ex, h / ey);
        mid[0] = 0.5 * (lo[0] + hi[0]);
        mid[1] = 0.5 * (lo[1] + hi[1]);
    }
    app->design.cx = mid[0] - ox / app->design.ppm;
    app->design.cy = mid[1] + oy / app->design.ppm;
}

/* ------------------------------------------------------------------ drawing helpers */

static float text_w(const struct nk_user_font *fnt, const char *s) {
    return fnt->width(fnt->userdata, fnt->height, s, (int)strlen(s));
}

/* The part of the segment (x0, y0)-(x1, y1) inside the rectangle (Liang-Barsky), as
 * parameters 0 <= *t0 <= *t1 <= 1 along it; 0 when none of it is inside. */
static int clip_segment(struct nk_rect r, double x0, double y0, double x1, double y1, double *t0,
                        double *t1) {
    const double dx = x1 - x0, dy = y1 - y0;
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {x0 - r.x, r.x + r.w - x0, y0 - r.y, r.y + r.h - y0};
    double a = 0.0, b = 1.0;
    for (int k = 0; k < 4; ++k) {
        if (!isfinite(p[k]) || !isfinite(q[k])) {
            return 0;
        }
        if (p[k] == 0.0) {
            if (q[k] < 0.0) {
                return 0;
            }
        } else {
            const double t = q[k] / p[k];
            if (p[k] < 0.0) {
                a = fmax(a, t);
            } else {
                b = fmin(b, t);
            }
        }
    }
    *t0 = a;
    *t1 = b;
    return a < b;
}

/* A dashed polyline, clipped to `clip`. Each segment's dashes are counted with an integer in
 * double maths, at most HEM_SK_MAX_DASHES of them; a segment that would need more is drawn
 * solid, so a long line zoomed far in costs no more than a short one. */
#define HEM_SK_MAX_DASHES 512
static void dashed(App *app, struct nk_command_buffer *cv, const float *p, int n, float thick,
                   struct nk_color c, struct nk_rect clip) {
    const double dash = S(HEM_UI_SK_DASH), period = 2.0 * dash;
    double carry = 0.0; /* how far into the dash pattern the segment starts */
    for (int i = 0; i + 1 < n; ++i) {
        const double x0 = p[2 * i], y0 = p[2 * i + 1], x1 = p[2 * i + 2], y1 = p[2 * i + 3];
        const double len = hypot(x1 - x0, y1 - y0);
        double ta, tb;
        if (!(len > 0.0) || !isfinite(len) || !clip_segment(clip, x0, y0, x1, y1, &ta, &tb)) {
            carry = isfinite(len) ? fmod(carry + len, period) : 0.0;
            continue;
        }
        const double s0 = ta * len, s1 = tb * len; /* the visible part, along the segment */
        const double k0 = floor((carry + s0) / period), k1 = ceil((carry + s1) / period);
        if (!(k1 - k0 <= HEM_SK_MAX_DASHES)) {
            hem_vec_stroke_line(cv, (float)(x0 + (x1 - x0) * ta), (float)(y0 + (y1 - y0) * ta),
                                (float)(x0 + (x1 - x0) * tb), (float)(y0 + (y1 - y0) * tb), thick,
                                c);
        } else {
            const int m = (int)(k1 - k0);
            for (int k = 0; k < m; ++k) {
                /* dash k: from (k0 + k) periods to half a period further, along the line */
                const double d0 = fmax((k0 + k) * period - carry, s0);
                const double d1 = fmin((k0 + k) * period + dash - carry, s1);
                if (d1 > d0) {
                    const double a = d0 / len, b = d1 / len;
                    hem_vec_stroke_line(cv, (float)(x0 + (x1 - x0) * a),
                                        (float)(y0 + (y1 - y0) * a), (float)(x0 + (x1 - x0) * b),
                                        (float)(y0 + (y1 - y0) * b), thick, c);
                }
            }
        }
        carry = fmod(carry + len, period);
    }
}

/* A chip: text on a dark rounded fill at (x, y) (its centre). Its rectangle. */
static struct nk_rect chip(App *app, struct nk_command_buffer *cv, const struct nk_user_font *fnt,
                           float x, float y, const char *text, unsigned color) {
    const float pad = S(HEM_UI_SK_GLYPH_PAD), h = S(HEM_UI_SK_GLYPH);
    const float w = text_w(fnt, text) + 2.0f * pad;
    const struct nk_rect r = nk_rect(x - 0.5f * w, y - 0.5f * h, w, h);
    nk_fill_rect(cv, r, hem_theme_radius(HEM_UI_R_XS) * app->w->scale,
                 hem_nk(HEM_COL_SK_CHIP, HEM_A_SK_CHIP));
    nk_draw_text(cv, nk_rect(r.x + pad, y - 0.5f * fnt->height, w, fnt->height), text,
                 (int)strlen(text), fnt, hem_nk(HEM_COL_NONE, 0), hem_nk(color, 255));
    return r;
}

/* ------------------------------------------------------------------ the grid */

static void grid(App *app, const Frame *f, struct nk_command_buffer *cv) {
    const double sp = hem_grid_spacing(1.0 / f->ppm, S(HEM_UI_SK_GRID_MIN));
    double u0, v0, u1, v1;
    to_plane(f, f->area.x, f->area.y + f->area.h, &u0, &v0);
    to_plane(f, f->area.x + f->area.w, f->area.y, &u1, &v1);
    /* in doubles first: far out or zoomed far in, u / sp is past what a long holds */
    const double di0 = floor(u0 / sp), di1 = ceil(u1 / sp);
    const double dj0 = floor(v0 / sp), dj1 = ceil(v1 / sp);
    if (!(sp > 0.0) || !(di1 - di0 <= 2000.0) || !(dj1 - dj0 <= 2000.0) ||
        !(fabs(di0) < 1e15 && fabs(di1) < 1e15 && fabs(dj0) < 1e15 && fabs(dj1) < 1e15)) {
        return;
    }
    const long i0 = (long)di0, i1 = (long)di1, j0 = (long)dj0, j1 = (long)dj1;
    const float th = S(HEM_UI_SK_STROKE_GRID);
    for (long i = i0; i <= i1; ++i) {
        float x, y;
        to_screen(f, (double)i * sp, 0.0, &x, &y);
        const unsigned char a = i == 0 || app->design.grid_off
                                    ? 0
                                    : (i % 5 == 0 ? HEM_A_SK_GRID_MAJOR : HEM_A_SK_GRID_MINOR);
        if (a) {
            hem_vec_stroke_line(cv, x, f->area.y, x, f->area.y + f->area.h, th,
                                hem_nk(HEM_COL_SK_GRID, a));
        }
    }
    for (long j = j0; j <= j1; ++j) {
        float x, y;
        to_screen(f, 0.0, (double)j * sp, &x, &y);
        const unsigned char a = j == 0 || app->design.grid_off
                                    ? 0
                                    : (j % 5 == 0 ? HEM_A_SK_GRID_MAJOR : HEM_A_SK_GRID_MINOR);
        if (a) {
            hem_vec_stroke_line(cv, f->area.x, y, f->area.x + f->area.w, y, th,
                                hem_nk(HEM_COL_SK_GRID, a));
        }
    }
    /* the plane's axes, with their letters beside the colours */
    float ox, oy;
    to_screen(f, 0.0, 0.0, &ox, &oy);
    const struct nk_user_font *fnt = app->w->nk->style.font;
    if (oy >= f->area.y && oy <= f->area.y + f->area.h) {
        hem_vec_stroke_line(cv, f->area.x, oy, f->area.x + f->area.w, oy, th,
                            hem_nk(HEM_COL_AXIS_X, HEM_A_SK_GRID_AXIS));
        nk_draw_text(cv,
                     nk_rect(f->area.x + f->area.w - S(HEM_UI_S4), oy - fnt->height - S(HEM_UI_S1),
                             S(HEM_UI_S4), fnt->height),
                     "x", 1, fnt, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_AXIS_X, 255));
    }
    if (ox >= f->area.x && ox <= f->area.x + f->area.w) {
        hem_vec_stroke_line(cv, ox, f->area.y, ox, f->area.y + f->area.h, th,
                            hem_nk(HEM_COL_AXIS_Y, HEM_A_SK_GRID_AXIS));
        nk_draw_text(cv, nk_rect(ox + S(HEM_UI_S1), f->area.y, S(HEM_UI_S4), fnt->height), "y", 1,
                     fnt, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_AXIS_Y, 255));
    }
}

/* ------------------------------------------------------------------ geometry */

/* The screen polyline of curve k (malloc'd, 2 floats a point); its count. */
static int curve_poly(const Frame *f, int k, float **out) {
    double *pts = NULL, *ts = NULL;
    /* a quarter pixel, but no finer than a millionth of the curve's size: zoomed far in on a
     * big curve, the pixel tolerance would ask for millions of points each frame */
    double lo[2], hi[2];
    hem_curve2_box(&f->curves[k], lo, hi);
    const double size = hypot(hi[0] - lo[0], hi[1] - lo[1]);
    const double tol = fmax(0.25 / f->ppm, isfinite(size) ? 1e-6 * size : 0.0);
    const int n = hem_curve2_tessellate(&f->curves[k], tol, 0.2, &pts, &ts);
    *out = NULL;
    if (n > 0) {
        *out = (float *)malloc((size_t)n * 2 * sizeof(float));
        for (int i = 0; *out && i < n; ++i) {
            to_screen(f, pts[2 * i], pts[2 * i + 1], &(*out)[2 * i], &(*out)[2 * i + 1]);
        }
    }
    free(pts);
    free(ts);
    return *out ? n : 0;
}

/* Entity e is held by constraint ci (a hovered constraint lights up its curves). */
static int holds(const Frame *f, int ci, int e) {
    if (ci < 0 || ci >= f->s.n_con) {
        return 0;
    }
    const HemSkConstraint *c = &f->s.con[ci];
    return c->a == e || c->b == e || c->c == e;
}

/* The index of the constraint with this id, or -1. */
static int con_index(const Frame *f, const char *id) {
    return id && id[0] ? hem_design_index(f->cons, id) : -1;
}

/* Entity e is held by a constraint that clashes with others. */
static int clashes(const Frame *f, int e) {
    const cJSON *x;
    cJSON_ArrayForEach(x, cJSON_GetObjectItemCaseSensitive(f->solve, "conflicting")) {
        if (cJSON_IsString(x) && holds(f, con_index(f, x->valuestring), e)) {
            return 1;
        }
    }
    return 0;
}

/* Geometry in the state colours of the owner's mockup: under-defined in blue, fully defined in
 * near-white, clashing in orange and dashed (so colour is never the only cue); construction
 * geometry dashed; picked geometry thicker on a dark halo; the curves of the constraint under
 * the pointer on a soft glow. */
static void draw_geometry(App *app, const Frame *f, struct nk_command_buffer *cv) {
    const int hov =
        con_index(f, app->design.hover_con[0] ? app->design.hover_con : app->design.constraint);
    for (int k = 0; k < f->nc; ++k) {
        const int e = f->curve_ent[k];
        const char *id = ent_id(f, e);
        float *p = NULL;
        const int n = curve_poly(f, k, &p);
        if (n < 2) {
            free(p);
            continue;
        }
        const int picked = is_picked(app, id), clash = clashes(f, e);
        const unsigned col = picked  ? HEM_COL_PRIMARY
                             : clash ? HEM_COL_SK_CONFLICT
                                     : (is_free(f, e) ? HEM_COL_SK_UNDER : HEM_COL_SK_DEFINED);
        if (holds(f, hov, e)) {
            hem_vec_stroke_polyline(cv, p, n, S(HEM_UI_SK_HIGHLIGHT * 2.0f),
                                    hem_nk(HEM_COL_SK_INFO, HEM_A_SK_HIGHLIGHT));
        }
        if (picked) {
            hem_vec_stroke_polyline(cv, p, n, S(HEM_UI_SK_STROKE_PICK + HEM_UI_STROKE_HALO * 2.0f),
                                    hem_nk(HEM_COL_GIZMO_INK, 255));
        }
        /* Increase Contrast: plain curves as thick as the clashing ones */
        const float th = S(picked                   ? HEM_UI_SK_STROKE_PICK
                           : clash || app->contrast_on ? HEM_UI_SK_STROKE_CONFLICT
                                                       : HEM_UI_SK_STROKE);
        if (f->s.ent[e].construction || clash) {
            dashed(app, cv, p, n, th, hem_nk(col, 255), f->area);
        } else {
            hem_vec_stroke_polyline(cv, p, n, th, hem_nk(col, 255));
        }
        free(p);
    }
    const float r = S(HEM_UI_SK_POINT);
    for (int k = 0; k < f->np; ++k) {
        const int e = f->pt_ent[k];
        float x, y;
        to_screen(f, f->pts[2 * k], f->pts[2 * k + 1], &x, &y);
        const int fr = is_free(f, e), picked = is_picked(app, ent_id(f, e));
        if (holds(f, hov, e)) {
            hem_vec_fill_circle(cv, nk_rect(x - 3 * r, y - 3 * r, 6 * r, 6 * r),
                                hem_nk(HEM_COL_SK_INFO, HEM_A_SK_HIGHLIGHT));
        }
        if (picked) {
            hem_vec_fill_circle(cv, nk_rect(x - 2 * r, y - 2 * r, 4 * r, 4 * r),
                                hem_nk(HEM_COL_PRIMARY, 255));
        }
        if (fr && app->design.show_free) { /* Show free points: a ring round each */
            hem_vec_stroke_circle(cv, nk_rect(x - 3 * r, y - 3 * r, 6 * r, 6 * r),
                                  S(HEM_UI_SK_STROKE), hem_nk(HEM_COL_SK_UNDER, 255));
        }
        if (fr) { /* free: a ring; defined: filled */
            hem_vec_fill_circle(cv, nk_rect(x - r, y - r, 2 * r, 2 * r),
                                hem_nk(HEM_COL_GIZMO_INK, 255));
            hem_vec_stroke_circle(cv, nk_rect(x - r, y - r, 2 * r, 2 * r), S(HEM_UI_SK_STROKE),
                                  hem_nk(HEM_COL_SK_UNDER, 255));
        } else {
            hem_vec_fill_circle(
                cv, nk_rect(x - r, y - r, 2 * r, 2 * r),
                hem_nk(f->s.ent[e].construction ? HEM_COL_TEXT_DIM : HEM_COL_SK_DEFINED, 255));
        }
    }
}

/* ------------------------------------------------------------------ glyphs and dimensions */

/* Where an entity's glyphs sit: a point's own place, a curve's middle. */
static void anchor(const Frame *f, int e, float *x, float *y) {
    const HemSkEntity *x0 = &f->s.ent[e];
    double u = 0.0, v = 0.0;
    if (x0->kind == HEM_SK_POINT) {
        u = x0->at[0];
        v = x0->at[1];
    } else if (x0->kind == HEM_SK_LINE) {
        u = 0.5 * (f->s.ent[x0->p[0]].at[0] + f->s.ent[x0->p[1]].at[0]);
        v = 0.5 * (f->s.ent[x0->p[0]].at[1] + f->s.ent[x0->p[1]].at[1]);
    } else {
        for (int k = 0; k < f->nc; ++k) {
            if (f->curve_ent[k] == e) {
                double t0, t1, p[2];
                hem_curve2_domain(&f->curves[k], &t0, &t1);
                hem_curve2_point(&f->curves[k], 0.5 * (t0 + t1), p);
                u = p[0];
                v = p[1];
            }
        }
    }
    to_screen(f, u, v, x, y);
}

typedef struct Chip {
    struct nk_rect r;
    int con;
} Chip;

static void con_text(const Frame *f, const cJSON *k, int ci, char *buf, size_t size, int *conflict,
                     int *redundant) {
    const char *kid = sget(k, "id");
    *conflict = in_list(cJSON_GetObjectItemCaseSensitive(f->solve, "conflicting"), kid, NULL);
    *redundant = in_list(cJSON_GetObjectItemCaseSensitive(f->solve, "redundant"), kid, NULL);
    const HemSkConstraint *c = &f->s.con[ci];
    char core[160];
    if (hem_design_con_is_dimension(c->kind)) {
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(k, "measured");
        char v[64] = "";
        hem_design_format(cJSON_IsNumber(m) ? m->valuedouble : c->value,
                          hem_design_con_qty(c->kind), v, sizeof v);
        char *deg = strstr(v, " deg");
        if (deg) {
            snprintf(deg, sizeof v - (size_t)(deg - v), "\xc2\xb0"); /* 30° */
        }
        const char *expr = sget(k, "value");
        const char *pre = c->kind == HEM_SKC_RADIUS     ? "R "
                          : c->kind == HEM_SKC_DIAMETER ? "\xc3\x98 "
                                                        : "";
        if (expr && c->driving &&
            strpbrk(expr, "abcdfghijklnopqrstuvwxyz_ABCDEFGHIJKLMNOPQRSTUVWXYZ") &&
            strcmp(expr, v) != 0) {
            snprintf(core, sizeof core, "%s%s = %s", pre, expr, v);
        } else {
            snprintf(core, sizeof core, "%s%s", pre, v);
        }
        if (!c->driving) {
            char tmp[170];
            snprintf(tmp, sizeof tmp, "(%s)", core);
            snprintf(core, sizeof core, "%.157s", tmp);
        }
    } else {
        snprintf(core, sizeof core, "%s", hem_design_con_title(c->kind));
    }
    snprintf(buf, size, "%s%s%s%s", *conflict ? "!" : "", *redundant ? "[" : "", core,
             *redundant ? "]" : "");
}

/* A geometric constraint's badge centred on (x, y): its icon on a dark tile; the selected or
 * hovered one filled; a clashing one ringed in orange with a dashed ring, a redundant one in
 * the warning tone, never colour alone (the hover card and the conflict card name them). */
static struct nk_rect badge(App *app, struct nk_command_buffer *cv, float x, float y, HemSkCon kind,
                            int chosen, int conflict, int redundant) {
    const float h = S(HEM_UI_SK_BADGE), rr = hem_theme_radius(HEM_UI_R_THUMB) * app->w->scale;
    const struct nk_rect r = nk_rect(x - 0.5f * h, y - 0.5f * h, h, h);
    nk_fill_rect(cv, r, rr, hem_nk(chosen ? HEM_COL_PRIMARY : HEM_COL_RAISED, 255));
    const unsigned edge = conflict ? HEM_COL_SK_CONFLICT : redundant ? HEM_COL_WARN : HEM_COL_TEXT;
    if (conflict || redundant) {
        const float q[10] = {r.x,       r.y, r.x + r.w, r.y, r.x + r.w,
                             r.y + r.h, r.x, r.y + r.h, r.x, r.y};
        dashed(app, cv, q, 5, S(HEM_UI_SK_STROKE), hem_nk(edge, 255),
               nk_rect(r.x - h, r.y - h, 3.0f * h, 3.0f * h));
    } else if (!chosen) {
        nk_stroke_rect(cv, r, rr, S(HEM_UI_SK_STROKE_GRID), hem_nk(edge, HEM_A_SK_EDGE));
    }
    hem_sk_icon(cv, hem_sk_con_icon(kind), x, y, S(HEM_UI_SK_BADGE_ICON),
                hem_nk(chosen     ? HEM_COL_ON_PRIMARY
                       : conflict ? HEM_COL_SK_CONFLICT
                                  : HEM_COL_TITLE,
                       255),
                app->w->scale);
    return r;
}

static int draw_constraints(App *app, const Frame *f, struct nk_command_buffer *cv, Chip *chips,
                            int max) {
    const struct nk_user_font *fnt =
        hem_theme_font_small() ? hem_theme_font_small() : app->w->nk->style.font;
    int stack[4096] = {0}; /* glyphs placed on each entity so far */
    int n = 0, ci = 0;
    const float off = S(HEM_UI_SK_DIM_OFFSET), step = S(HEM_UI_SK_BADGE + HEM_UI_SK_GLYPH_PAD);
    const cJSON *k;
    cJSON_ArrayForEach(k, f->cons) {
        const int i = ci++;
        if (i >= f->s.n_con || n >= max) {
            break;
        }
        const HemSkConstraint *c = &f->s.con[i];
        char text[200];
        int conflict, redundant;
        con_text(f, k, i, text, sizeof text, &conflict, &redundant);
        const char *kid = sget(k, "id") ? sget(k, "id") : "";
        const int chosen =
            strcmp(app->design.constraint, kid) == 0 || strcmp(app->design.hover_con, kid) == 0;
        const unsigned col = conflict    ? HEM_COL_SK_CONFLICT
                             : redundant ? HEM_COL_WARN
                             : chosen    ? HEM_COL_TITLE
                                         : HEM_COL_TEXT;
        float x = 0.0f, y = 0.0f;
        const struct nk_color line = hem_nk(col, 255);
        const float th = S(HEM_UI_SK_STROKE_GRID);
        if (hem_design_con_is_dimension(c->kind)) {
            /* the dimension line and its value */
            float ax, ay, bx, by;
            if ((c->kind == HEM_SKC_LENGTH && c->a >= 0) ||
                ((c->kind == HEM_SKC_DISTANCE || c->kind == HEM_SKC_HDISTANCE ||
                  c->kind == HEM_SKC_VDISTANCE) &&
                 f->s.ent[c->a].kind == HEM_SK_POINT && c->b >= 0 &&
                 f->s.ent[c->b].kind == HEM_SK_POINT)) {
                const HemSkEntity *ea = &f->s.ent[c->a];
                const double *p = c->kind == HEM_SKC_LENGTH ? f->s.ent[ea->p[0]].at : ea->at;
                const double *q =
                    c->kind == HEM_SKC_LENGTH ? f->s.ent[ea->p[1]].at : f->s.ent[c->b].at;
                double qq[2] = {q[0], q[1]};
                if (c->kind == HEM_SKC_HDISTANCE) {
                    qq[1] = p[1];
                } else if (c->kind == HEM_SKC_VDISTANCE) {
                    qq[0] = p[0];
                }
                to_screen(f, p[0], p[1], &ax, &ay);
                to_screen(f, qq[0], qq[1], &bx, &by);
                const float len = hypotf(bx - ax, by - ay);
                const float nx = len > 0.0f ? -(by - ay) / len : 0.0f,
                            ny = len > 0.0f ? (bx - ax) / len : -1.0f;
                hem_vec_stroke_line(cv, ax, ay, ax + nx * off * 1.2f, ay + ny * off * 1.2f, th,
                                    line);
                hem_vec_stroke_line(cv, bx, by, bx + nx * off * 1.2f, by + ny * off * 1.2f, th,
                                    line);
                hem_vec_stroke_line(cv, ax + nx * off, ay + ny * off, bx + nx * off, by + ny * off,
                                    th, line);
                x = 0.5f * (ax + bx) + nx * off;
                y = 0.5f * (ay + by) + ny * off;
            } else if ((c->kind == HEM_SKC_RADIUS || c->kind == HEM_SKC_DIAMETER) && c->a >= 0) {
                const HemSkEntity *ea = &f->s.ent[c->a];
                const double *ctr = f->s.ent[ea->p[0]].at;
                const double r = ea->kind == HEM_SK_ARC ? hypot(f->s.ent[ea->p[1]].at[0] - ctr[0],
                                                                f->s.ent[ea->p[1]].at[1] - ctr[1])
                                                        : ea->radius;
                to_screen(f, ctr[0], ctr[1], &ax, &ay);
                to_screen(f, ctr[0] + r * 0.70710678, ctr[1] + r * 0.70710678, &bx, &by);
                hem_vec_stroke_line(cv, ax, ay, bx, by, th, line);
                x = bx + off * 0.7f;
                y = by - off * 0.7f;
            } else if (c->kind == HEM_SKC_DISTANCE && c->b >= 0) {
                /* point (or line) to line: the perpendicular */
                const HemSkEntity *lb = &f->s.ent[c->b];
                const double *q = f->s.ent[c->a].kind == HEM_SK_POINT
                                      ? f->s.ent[c->a].at
                                      : f->s.ent[f->s.ent[c->a].p[0]].at;
                const double *l0 = f->s.ent[lb->p[0]].at, *l1 = f->s.ent[lb->p[1]].at;
                const double dx = l1[0] - l0[0], dy = l1[1] - l0[1], dd = dx * dx + dy * dy;
                const double t = dd > 0.0 ? ((q[0] - l0[0]) * dx + (q[1] - l0[1]) * dy) / dd : 0.0;
                to_screen(f, q[0], q[1], &ax, &ay);
                to_screen(f, l0[0] + t * dx, l0[1] + t * dy, &bx, &by);
                hem_vec_stroke_line(cv, ax, ay, bx, by, th, line);
                x = 0.5f * (ax + bx);
                y = 0.5f * (ay + by);
            } else {
                anchor(f, c->a, &x, &y);
                if (c->b >= 0) {
                    float x2, y2;
                    anchor(f, c->b, &x2, &y2);
                    x = 0.5f * (x + x2);
                    y = 0.5f * (y + y2);
                }
                y -= off;
            }
            chips[n].r = chip(app, cv, fnt, x, y, text, col);
            chips[n++].con = i;
            continue;
        }
        /* a geometric constraint: a glyph by each entity it holds (points and lines) */
        const int ents[3] = {c->a, c->b, c->c};
        for (int j = 0; j < 3 && n < max; ++j) {
            const int e = ents[j];
            if (e < 0 || (j > 0 &&
                          (c->kind == HEM_SKC_SYMMETRIC || c->kind == HEM_SKC_MIDPOINT ||
                           c->kind == HEM_SKC_POINT_ON) &&
                          j != 0)) {
                continue;
            }
            anchor(f, e, &x, &y);
            const int at = e < 4096 ? stack[e]++ : 0;
            chips[n].r = badge(app, cv, x + off * 0.6f, y - off * 0.6f - (float)at * step, c->kind,
                               chosen, conflict, redundant);
            chips[n++].con = i;
        }
    }
    return n;
}

/* ------------------------------------------------------------------ snapping */

typedef struct Snap {
    HemSnapResult r;
    char on[17], ref[17]; /* the entity it snapped to; aligned: the point it is level with */
} Snap;

static Snap snap_at(App *app, const Frame *f, double u, double v) {
    HemDesignUi *d = &app->design;
    Snap out;
    memset(&out, 0, sizeof out);
    HemSnapInput in;
    memset(&in, 0, sizeof in);
    in.at[0] = u;
    in.at[1] = v;
    in.tol = S(HEM_UI_SK_REACH) / f->ppm;
    in.curves = f->curves;
    in.n_curves = f->nc;
    /* the sketch's points and the tool's own clicks so far (aligned with the last one) */
    double *pts = (double *)malloc((size_t)(f->np + d->n_clicks + 1) * 2 * sizeof(double));
    if (pts) {
        memcpy(pts, f->pts, (size_t)f->np * 2 * sizeof(double));
        for (int k = 0; k < d->n_clicks; ++k) {
            pts[2 * (f->np + k)] = d->clicks[k][0];
            pts[2 * (f->np + k) + 1] = d->clicks[k][1];
        }
    }
    in.points = pts ? pts : f->pts;
    in.n_points = pts ? f->np + d->n_clicks : f->np;
    if (d->n_clicks > 0) {
        in.has_from = 1;
        in.from[0] = d->clicks[d->n_clicks - 1][0];
        in.from[1] = d->clicks[d->n_clicks - 1][1];
    }
    in.grid = hem_grid_spacing(1.0 / f->ppm, S(HEM_UI_SK_GRID_MIN)) / 5.0;
    out.r = hem_snap(&in);
    free(pts);
    if (out.r.point >= f->np && out.r.point < f->np + d->n_clicks) {
        /* one of the tool's own clicks: "#k" */
        if (out.r.kind == HEM_SNAP_ALIGNED) {
            snprintf(out.ref, sizeof out.ref, "#%d", out.r.point - f->np);
        } else {
            out.r.kind = HEM_SNAP_NONE; /* a click on its own earlier click: nothing to join */
            out.r.at[0] = u;
            out.r.at[1] = v;
        }
    } else if (out.r.point >= 0 && out.r.point < f->np) {
        const char *id = ent_id(f, f->pt_ent[out.r.point]);
        if (out.r.kind == HEM_SNAP_ALIGNED) {
            snprintf(out.ref, sizeof out.ref, "%s", id ? id : "");
        } else {
            snprintf(out.on, sizeof out.on, "%s", id ? id : "");
        }
    } else if (out.r.curve >= 0 && out.r.curve < f->nc) {
        const char *id = ent_id(f, f->curve_ent[out.r.curve]);
        snprintf(out.on, sizeof out.on, "%s", id ? id : "");
        if (out.r.kind == HEM_SNAP_INTERSECTION && out.r.curve2 >= 0 && out.r.curve2 < f->nc) {
            const char *id2 = ent_id(f, f->curve_ent[out.r.curve2]);
            snprintf(out.ref, sizeof out.ref, "%s", id2 ? id2 : "");
        }
    }
    return out;
}

static void draw_snap(App *app, const Frame *f, struct nk_command_buffer *cv, const Snap *sn) {
    if (sn->r.kind == HEM_SNAP_NONE) {
        return;
    }
    float x, y;
    to_screen(f, sn->r.at[0], sn->r.at[1], &x, &y);
    const float h = S(HEM_UI_SK_SNAP), th = S(HEM_UI_SK_STROKE);
    const struct nk_color c = hem_nk(HEM_COL_TITLE, 255);
    switch (sn->r.kind) {
    case HEM_SNAP_ENDPOINT:
        nk_stroke_rect(cv, nk_rect(x - h, y - h, 2 * h, 2 * h), 0, th, c);
        break;
    case HEM_SNAP_MIDPOINT:
        hem_vec_stroke_line(cv, x - h, y + h, x + h, y + h, th, c);
        hem_vec_stroke_line(cv, x - h, y + h, x, y - h, th, c);
        hem_vec_stroke_line(cv, x + h, y + h, x, y - h, th, c);
        break;
    case HEM_SNAP_CENTRE:
    case HEM_SNAP_TANGENT:
        hem_vec_stroke_circle(cv, nk_rect(x - h, y - h, 2 * h, 2 * h), th, c);
        break;
    case HEM_SNAP_INTERSECTION:
    case HEM_SNAP_NEAREST:
        hem_vec_stroke_line(cv, x - h, y - h, x + h, y + h, th, c);
        hem_vec_stroke_line(cv, x - h, y + h, x + h, y - h, th, c);
        break;
    case HEM_SNAP_ALIGNED: {
        double ru = sn->r.at[0], rv = sn->r.at[1];
        if (sn->ref[0] == '#') {
            const int k = (int)strtol(sn->ref + 1, NULL, 10);
            if (k >= 0 && k < app->design.n_clicks) {
                ru = app->design.clicks[k][0];
                rv = app->design.clicks[k][1];
            }
        }
        for (int k = 0; k < f->np; ++k) {
            const char *id = ent_id(f, f->pt_ent[k]);
            if (id && strcmp(id, sn->ref) == 0) {
                ru = f->pts[2 * k];
                rv = f->pts[2 * k + 1];
            }
        }
        float rx, ry;
        to_screen(f, ru, rv, &rx, &ry);
        const float pts[4] = {rx, ry, x, y};
        dashed(app, cv, pts, 2, th, hem_nk(HEM_COL_TITLE, HEM_A_SK_PREVIEW), f->area);
        hem_vec_stroke_line(cv, x - h, y, x + h, y, th, c);
        hem_vec_stroke_line(cv, x, y - h, x, y + h, th, c);
        break;
    }
    default:
        hem_vec_stroke_line(cv, x - h, y, x + h, y, th, c);
        hem_vec_stroke_line(cv, x, y - h, x, y + h, th, c);
        break;
    }
    const struct nk_user_font *fnt =
        hem_theme_font_small() ? hem_theme_font_small() : app->w->nk->style.font;
    const char *name = hem_snap_kind_name(sn->r.kind);
    char label[48];
    snprintf(label, sizeof label, "%s", name);
    if (label[0] >= 'a' && label[0] <= 'z') {
        label[0] = (char)(label[0] - 'a' + 'A');
    }
    (void)chip(app, cv, fnt, x + 2.0f * h + 0.5f * text_w(fnt, label) + S(HEM_UI_SK_GLYPH_PAD),
               y + 2.0f * h, label, HEM_COL_TITLE);
}

/* ------------------------------------------------------------------ committing a tool */

static cJSON *xy(double x, double y) {
    const double v[2] = {x == 0.0 ? 0.0 : x, y == 0.0 ? 0.0 : y};
    return cJSON_CreateDoubleArray(v, 2);
}

static void constrain(App *app, const char *sketch, const char *kind, const char *a,
                      const char *b) {
    if (!a || !a[0] || (b && !b[0])) {
        return;
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "sketch", sketch);
    cJSON_AddStringToObject(p, "kind", kind);
    cJSON *of = cJSON_AddArrayToObject(p, "of");
    cJSON_AddItemToArray(of, cJSON_CreateString(a));
    if (b) {
        cJSON_AddItemToArray(of, cJSON_CreateString(b));
    }
    (void)hem_design_op(app, "sketch.constrain", p, NULL);
}

/* The constraints the snap of click i implies for the new point `pid` (on `line`, the new
 * line from it when there is one). */
static void implied(App *app, const char *sketch, int i, const char *pid, const char *line,
                    const char *line_other) {
    const HemDesignUi *d = &app->design;
    const char *on = d->click_on[i], *ref = d->click_ref[i];
    switch ((HemSnapKind)d->click_snap[i]) {
    case HEM_SNAP_ENDPOINT:
        constrain(app, sketch, "coincident", pid, on);
        break;
    case HEM_SNAP_MIDPOINT:
        constrain(app, sketch, "midpoint", pid, on);
        break;
    case HEM_SNAP_NEAREST:
    case HEM_SNAP_EXTENSION:
    case HEM_SNAP_QUADRANT:
    case HEM_SNAP_TANGENT:
    case HEM_SNAP_PERPENDICULAR:
        constrain(app, sketch, "point_on", pid, on);
        break;
    case HEM_SNAP_INTERSECTION:
        constrain(app, sketch, "point_on", pid, on);
        constrain(app, sketch, "point_on", pid, ref);
        break;
    case HEM_SNAP_ALIGNED: {
        const char *kind = d->click_axis[i] == 0 ? "horizontal" : "vertical";
        if (ref[0] == '#') {
            /* level with the tool's previous click: the line between them */
            if (line && line_other && (int)strtol(ref + 1, NULL, 10) == i - 1) {
                constrain(app, sketch, kind, line, NULL);
            }
        } else {
            constrain(app, sketch, kind, pid, ref);
        }
        break;
    }
    default:
        break;
    }
}

static const char *made_id(const cJSON *res, const char *key, int i) {
    return sget(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(res, key), i), "id");
}

static void commit_tool(App *app, const Frame *f) {
    HemDesignUi *d = &app->design;
    const char *sk = sget(f->sk, "id");
    const int n = d->n_clicks;
    if (!sk || n < 1) {
        return;
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "sketch", sk);
    if (d->construction) {
        cJSON_AddBoolToObject(p, "construction", 1);
    }
    const char *op = "sketch.add_entity";
    cJSON *pts = NULL;
    switch (d->draw_tool) {
    case HEM_SKT_POINT:
        cJSON_AddStringToObject(p, "kind", "point");
        cJSON_AddItemToObject(p, "at", xy(d->clicks[0][0], d->clicks[0][1]));
        break;
    case HEM_SKT_LINE:
    case HEM_SKT_ARC:
    case HEM_SKT_SPLINE:
        cJSON_AddStringToObject(p, "kind",
                                d->draw_tool == HEM_SKT_LINE  ? "line"
                                : d->draw_tool == HEM_SKT_ARC ? "arc"
                                                              : "spline");
        pts = cJSON_AddArrayToObject(p, "points");
        for (int i = 0; i < n; ++i) {
            double x = d->clicks[i][0], y = d->clicks[i][1];
            if (d->draw_tool == HEM_SKT_ARC &&
                i == 2) { /* the end on the circle through the start */
                const double r =
                    hypot(d->clicks[1][0] - d->clicks[0][0], d->clicks[1][1] - d->clicks[0][1]);
                const double a = atan2(y - d->clicks[0][1], x - d->clicks[0][0]);
                x = d->clicks[0][0] + r * cos(a);
                y = d->clicks[0][1] + r * sin(a);
            }
            cJSON_AddItemToArray(pts, xy(x, y));
        }
        if (d->draw_tool == HEM_SKT_SPLINE) {
            cJSON_AddNumberToObject(p, "degree", n - 1 < 3 ? n - 1 : 3);
        }
        break;
    case HEM_SKT_CIRCLE:
    case HEM_SKT_ELLIPSE: {
        const int circle = d->draw_tool == HEM_SKT_CIRCLE;
        cJSON_AddStringToObject(p, "kind", circle ? "circle" : "ellipse");
        pts = cJSON_AddArrayToObject(p, "points");
        cJSON_AddItemToArray(pts, xy(d->clicks[0][0], d->clicks[0][1]));
        double r;
        if (circle) {
            r = hypot(d->clicks[1][0] - d->clicks[0][0], d->clicks[1][1] - d->clicks[0][1]);
        } else {
            cJSON_AddItemToArray(pts, xy(d->clicks[1][0], d->clicks[1][1]));
            const double ax = d->clicks[1][0] - d->clicks[0][0],
                         ay = d->clicks[1][1] - d->clicks[0][1];
            const double l = hypot(ax, ay);
            r = l > 0.0 ? fabs(((d->clicks[2][0] - d->clicks[0][0]) * ay -
                                (d->clicks[2][1] - d->clicks[0][1]) * ax) /
                               l)
                        : 0.0;
        }
        if (!(r > 0.0)) {
            cJSON_Delete(p);
            return;
        }
        cJSON_AddNumberToObject(p, "radius", r);
        break;
    }
    case HEM_SKT_POLYLINE: {
        op = "sketch.add_polyline";
        int m = n;
        const int closed = n >= 3 && d->click_snap[n - 1] == HEM_SNAP_ENDPOINT &&
                           hypot(d->clicks[n - 1][0] - d->clicks[0][0],
                                 d->clicks[n - 1][1] - d->clicks[0][1]) < 1e-12;
        if (closed) {
            m = n - 1;
            cJSON_AddBoolToObject(p, "closed", 1);
        }
        pts = cJSON_AddArrayToObject(p, "points");
        for (int i = 0; i < m; ++i) {
            cJSON_AddItemToArray(pts, xy(d->clicks[i][0], d->clicks[i][1]));
        }
        break;
    }
    case HEM_SKT_RECTANGLE:
        op = "sketch.add_rectangle";
        cJSON_AddItemToObject(p, "corner", xy(d->clicks[0][0], d->clicks[0][1]));
        cJSON_AddItemToObject(p, "opposite", xy(d->clicks[1][0], d->clicks[1][1]));
        break;
    default:
        cJSON_Delete(p);
        return;
    }
    cJSON *res = NULL;
    d->made[0][0] = d->made[1][0] = 0;
    if (hem_design_op(app, op, p, &res) != 0) {
        d->n_clicks = 0;
        return;
    }
    {
        const cJSON *lines = cJSON_GetObjectItemCaseSensitive(res, "lines");
        const int nl = cJSON_GetArraySize(lines);
        const char *m0 = d->draw_tool == HEM_SKT_RECTANGLE ? made_id(res, "lines", 0)
                         : nl > 0                          ? made_id(res, "lines", nl - 1)
                                                           : sget(res, "id");
        const char *m1 = d->draw_tool == HEM_SKT_RECTANGLE ? made_id(res, "lines", 1) : NULL;
        snprintf(d->made[0], sizeof d->made[0], "%s", m0 ? m0 : "");
        snprintf(d->made[1], sizeof d->made[1], "%s", m1 ? m1 : "");
    }
    /* the constraints the snaps imply, on the new points */
    if (d->draw_tool == HEM_SKT_POINT) {
        implied(app, sk, 0, sget(res, "id"), NULL, NULL);
    } else if (d->draw_tool == HEM_SKT_RECTANGLE) {
        implied(app, sk, 0, made_id(res, "points", 0), NULL, NULL);
        implied(app, sk, 1, made_id(res, "points", 2), NULL, NULL);
    } else if (d->draw_tool == HEM_SKT_POLYLINE) {
        const int m = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(res, "points"));
        for (int i = 0; i < m && i < n; ++i) {
            implied(app, sk, i, made_id(res, "points", i),
                    i > 0 ? made_id(res, "lines", i - 1) : NULL,
                    i > 0 ? made_id(res, "points", i - 1) : NULL);
        }
    } else {
        /* the curve's own points in order: line start, end; arc centre, start, end; ... */
        const int m = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(res, "points"));
        for (int i = 0; i < m && i < n; ++i) {
            implied(app, sk, i, made_id(res, "points", i),
                    d->draw_tool == HEM_SKT_LINE ? sget(res, "id") : NULL,
                    d->draw_tool == HEM_SKT_LINE && i == 1 ? made_id(res, "points", 0) : NULL);
        }
    }
    cJSON_Delete(res);
    d->n_clicks = 0;
}

/* ------------------------------------------------------------------ picking */

/* The entity under the pointer (points first), or -1. */
static int hit(App *app, const Frame *f, float mx, float my) {
    const float reach = S(HEM_UI_SK_REACH);
    int best = -1;
    float bd = reach;
    for (int k = 0; k < f->np; ++k) {
        float x, y;
        to_screen(f, f->pts[2 * k], f->pts[2 * k + 1], &x, &y);
        const float dd = hypotf(x - mx, y - my);
        if (dd <= bd) {
            bd = dd;
            best = f->pt_ent[k];
        }
    }
    if (best >= 0) {
        return best;
    }
    bd = reach;
    for (int k = 0; k < f->nc; ++k) {
        double u, v, t;
        to_plane(f, mx, my, &u, &v);
        const double q[2] = {u, v};
        const double dd = hem_curve2_closest(&f->curves[k], q, &t) * f->ppm;
        if (dd <= bd) {
            bd = (float)dd;
            best = f->curve_ent[k];
        }
    }
    return best;
}

static void pick(App *app, const char *id, int add) {
    HemDesignUi *d = &app->design;
    if (!add) {
        d->n_picks = 0;
    }
    for (int i = 0; i < d->n_picks; ++i) {
        if (strcmp(d->picks[i], id) == 0) { /* picked again: out */
            memmove(d->picks[i], d->picks[i + 1],
                    (size_t)(d->n_picks - i - 1) * sizeof d->picks[0]);
            --d->n_picks;
            return;
        }
    }
    if (d->n_picks < HEM_DESIGN_MAX_PICKS) {
        snprintf(d->picks[d->n_picks++], sizeof d->picks[0], "%s", id);
    }
    d->constraint[0] = 0;
}

/* ------------------------------------------------------------------ the view */

static void describe(const Frame *f, char *buf, size_t size) {
    const char *st = sget(f->solve, "status");
    const cJSON *dof = cJSON_GetObjectItemCaseSensitive(f->solve, "dof");
    char state[64];
    if (!st) {
        snprintf(state, sizeof state, "not solved");
    } else if (strcmp(st, "well") == 0) {
        snprintf(state, sizeof state, "fully defined");
    } else if (strcmp(st, "under") == 0) {
        snprintf(state, sizeof state, "%d degrees of freedom",
                 cJSON_IsNumber(dof) ? dof->valueint : 0);
    } else if (strcmp(st, "over_redundant") == 0) {
        snprintf(state, sizeof state, "over-defined: a constraint is redundant");
    } else if (strcmp(st, "over_conflicting") == 0) {
        snprintf(state, sizeof state, "over-defined: constraints conflict");
    } else {
        snprintf(state, sizeof state, "not solved");
    }
    snprintf(buf, size, "%s on %s: %d entities, %d constraints; %s",
             sget(f->sk, "name") ? sget(f->sk, "name") : "Sketch",
             sget(f->sk, "plane") ? sget(f->sk, "plane") : "XY", cJSON_GetArraySize(f->ents),
             cJSON_GetArraySize(f->cons), state);
}

double hem_sketch_zoom_clamp(double ppm) {
    return isfinite(ppm) ? fmin(fmax(ppm, 1e-3), 1e12) : 1.0;
}

/* ------------------------------------------------------------------ no sketch open */

/* `text` wrapped at spaces into lines `w` wide from (x, y) (drawn when cv is not NULL); the
 * height it takes. */
static float wrap_text(struct nk_command_buffer *cv, const struct nk_user_font *f, float x, float y,
                       float w, const char *text, unsigned color) {
    const float lh = f->height * HEM_UI_SK_LEADING;
    float h = 0.0f;
    const char *p = text;
    while (*p) {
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

static float text_width(const struct nk_user_font *f, const char *s) {
    return f->width(f->userdata, f->height, s, (int)strlen(s));
}

/* A control drawn here (a plane tile, the tree's New sketch): hover and press, the focus ring
 * and its Tab place, a button for screen readers and agents. 1 when chosen. */
static int control(App *app, struct nk_rect b, const char *name, const char *desc, int *hover,
                   int *down) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_input *in = &ctx->input;
    *hover = nk_input_is_mouse_hovering_rect(in, b) && !app->w->menu_open && !app->sheet;
    *down = *hover && nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    int chosen = *hover && hem_ui_clicked(ctx, b);
    chosen |=
        hem_ui_focus_widget(ctx, b, hem_theme_radius(HEM_UI_R_SM) * app->w->scale, app->w->scale);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_BUTTON, name, b);
    if (ak) {
        snprintf(ak->description, sizeof ak->description, "%s", desc ? desc : "");
        ak->actions |= HEM_A11Y_ACT_CLICK;
        chosen |= hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
    }
    return chosen;
}

/* A sketch's state in a few words, with the colour of its dot (never the only sign). */
static void state_words(const cJSON *sk, char *buf, size_t size, unsigned *color) {
    const cJSON *solve = cJSON_GetObjectItemCaseSensitive(sk, "solve");
    const char *st = sget(solve, "status");
    const cJSON *dof = cJSON_GetObjectItemCaseSensitive(solve, "dof");
    *color = HEM_COL_TEXT_DIM;
    if (!st) {
        snprintf(buf, size, "not solved yet");
    } else if (strcmp(st, "well") == 0) {
        snprintf(buf, size, "fully defined");
        *color = HEM_COL_TEXT; /* as the view draws defined geometry; free is the accent */
    } else if (strcmp(st, "under") == 0) {
        snprintf(buf, size, "%d left to define", cJSON_IsNumber(dof) ? dof->valueint : 0);
        *color = HEM_COL_ACCENT;
    } else if (strcmp(st, "over_redundant") == 0) {
        snprintf(buf, size, "a constraint repeats");
        *color = HEM_COL_WARN;
    } else {
        snprintf(buf, size, "%s",
                 strcmp(st, "over_conflicting") == 0 ? "constraints conflict" : "no solution");
        *color = HEM_COL_ALERT;
    }
}

/* The three planes to start on: the icon is the plane in its normal's axis colour (DESIGN.md
 * "Sketcher": the owner's Start mockup), outlines in HEM_UI_SK_PLANE_ICON_W x _H units. */
static const struct {
    const char *label, *hint, *name, *plane;
    unsigned color;
    int n;
    float pts[12];
} k_planes[3] = {
    {"XY plane",
     "top, normal to z",
     "New sketch on the XY plane",
     "XY",
     HEM_COL_AXIS_Z,
     4,
     {14, 6, 52, 6, 42, 34, 4, 34}},
    {"YZ plane",
     "side, normal to x",
     "New sketch on the YZ plane",
     "YZ",
     HEM_COL_AXIS_X,
     4,
     {10, 10, 30, 4, 30, 34, 10, 40}},
    {"XZ plane",
     "front, normal to y",
     "New sketch on the XZ plane",
     "ZX",
     HEM_COL_AXIS_Y,
     6,
     {8, 8, 42, 8, 48, 12, 48, 38, 14, 38, 8, 34}},
};

static void plane_tile(App *app, struct nk_rect b, int k) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float sc = app->w->scale;
    const struct nk_user_font *bf = ctx->style.font;
    const struct nk_user_font *sf = hem_theme_font_small() ? hem_theme_font_small() : bf;
    int hover, down;
    const int chosen = control(app, b, k_planes[k].name, k_planes[k].hint, &hover, &down);
    const float rr = hem_theme_radius(HEM_UI_R_SM) * sc;
    nk_fill_rect(cv, b, rr,
                 hem_nk(down    ? HEM_COL_PRESSED
                        : hover ? HEM_COL_HOVER
                                : HEM_COL_RAISED,
                        255));
    nk_stroke_rect(cv, b, rr, S(HEM_UI_SK_STROKE_GRID), hem_nk(HEM_COL_TEXT, HEM_A_SK_EDGE));
    const float iw = S(HEM_UI_SK_PLANE_ICON_W), ih = S(HEM_UI_SK_PLANE_ICON_H);
    const float total = ih + S(HEM_UI_S2) + bf->height + S(HEM_UI_S1) + sf->height;
    const float y0 = b.y + 0.5f * (b.h - total), cx = b.x + 0.5f * b.w;
    float pts[12];
    for (int i = 0; i < k_planes[k].n; ++i) {
        pts[2 * i] = cx - 0.5f * iw + k_planes[k].pts[2 * i] * sc;
        pts[2 * i + 1] = y0 + k_planes[k].pts[2 * i + 1] * sc;
    }
    hem_vec_fill_polygon(cv, pts, k_planes[k].n, hem_nk(k_planes[k].color, HEM_A_SK_PLANE));
    hem_vec_stroke_polygon(cv, pts, k_planes[k].n, S(HEM_UI_STROKE_EMPH),
                           hem_nk(k_planes[k].color, 255));
    const float ly = y0 + ih + S(HEM_UI_S2);
    const float lw = text_width(bf, k_planes[k].label), hw = text_width(sf, k_planes[k].hint);
    nk_draw_text(cv, nk_rect(cx - 0.5f * lw, ly, lw + 1.0f, bf->height), k_planes[k].label,
                 (int)strlen(k_planes[k].label), bf, hem_nk(HEM_COL_NONE, 0),
                 hem_nk(HEM_COL_TITLE, 255));
    nk_draw_text(cv, nk_rect(cx - 0.5f * hw, ly + bf->height + S(HEM_UI_S1), hw + 1.0f, sf->height),
                 k_planes[k].hint, (int)strlen(k_planes[k].hint), sf, hem_nk(HEM_COL_NONE, 0),
                 hem_nk(HEM_COL_TEXT_DIM, 255));
    if (chosen) {
        (void)hem_sketch_new(app, k_planes[k].plane);
    }
}

/* A widget's place at `r` (window coordinates) in the layout space; its rectangle, or 0 when
 * it is not drawn. */
static int place(struct nk_context *ctx, struct nk_rect r, struct nk_rect *b) {
    nk_layout_space_push(ctx, nk_layout_space_rect_to_local(ctx, r));
    return nk_widget(b, ctx) != NK_WIDGET_INVALID;
}

/* The view with no sketch open (DESIGN.md "Sketcher", "Empty, loading and error states"; the
 * owner's Start mockup): a glass card in the middle of the view with "Start a sketch", the
 * three planes to start on (sketch.create, then the sketch opens here), the sketches with
 * their state and Edit, and where else New sketch is. */
static void empty_view(App *app, struct nk_rect area) {
    struct nk_context *ctx = app->w->nk;
    const float sc = app->w->scale;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *bf = ctx->style.font;
    const struct nk_user_font *tf = hem_theme_font_title() ? hem_theme_font_title() : bf;
    const struct nk_user_font *sf = hem_theme_font_small() ? hem_theme_font_small() : bf;
    const float top = nk_widget_bounds(ctx).y;
    const float room_h = area.y + area.h - top;
    if (room_h <= 0.0f) {
        return;
    }
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, "sketches");
    const int n = cJSON_GetArraySize(list);
    nk_layout_space_begin(ctx, NK_STATIC, room_h, INT_MAX);
    const struct nk_rect sp = nk_layout_space_bounds(ctx);
    const float pad = S(HEM_UI_SK_START_PAD), gap = S(HEM_UI_SK_START_GAP);
    const float rgap = S(HEM_UI_S2), row_h = S(HEM_UI_SK_ROW_H), tile_h = S(HEM_UI_SK_TILE_H);
    const float cw = fminf(sp.w - 2.0f * S(HEM_UI_INSET), S(HEM_UI_SK_START_W));
    const float iw = cw - 2.0f * pad;
    static const char hint[] = "Pick the plane to draw on. You can change it later in Properties.";
    static const char foot[] = "New sketch is also in the Insert menu and the Tools tab. This tab "
                               "shows while Modelling is on (File \xe2\x80\xba Capabilities).";
    const float hint_h = wrap_text(NULL, bf, 0.0f, 0.0f, iw, hint, 0);
    const float foot_h = wrap_text(NULL, sf, 0.0f, 0.0f, iw, foot, 0);
    /* the card's height with `k` sketch rows; as many rows as the view has room for */
    int shown = n;
    float ch = 0.0f;
    for (;; --shown) {
        ch = pad + tf->height + S(HEM_UI_S1) + hint_h + gap + tile_h +
             (shown > 0 ? gap + sf->height + rgap + (float)shown * (row_h + rgap) - rgap : 0.0f) +
             gap + foot_h + pad;
        if (shown == 0 || ch <= sp.h - 2.0f * S(HEM_UI_INSET_Y)) {
            break;
        }
    }
    const float cy0 = sp.y + fmaxf(S(HEM_UI_INSET_Y), 0.5f * (sp.h - ch));
    const struct nk_rect card = nk_rect(sp.x + 0.5f * (sp.w - cw), cy0, cw, ch);
    if (cw > 0.0f) {
        hem_ui_glass(cv, card, hem_theme_radius(HEM_UI_R_LG) * sc, HEM_GLASS_SHADOW);
    }
    const float x0 = card.x + pad;
    float y = card.y + pad;
    hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, "Start a sketch", nk_rect(x0, y, iw, tf->height));
    nk_draw_text(cv, nk_rect(x0, y, iw, tf->height), "Start a sketch", 14, tf,
                 hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
    y += tf->height + S(HEM_UI_S1);
    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, hint, nk_rect(x0, y, iw, hint_h));
    wrap_text(cv, bf, x0, y, iw, hint, HEM_COL_TEXT_DIM);
    y += hint_h + gap;
    /* the planes, side by side */
    const float tgap = S(HEM_UI_S3), tw = (iw - 2.0f * tgap) / 3.0f;
    for (int k = 0; k < 3; ++k) {
        struct nk_rect b;
        if (place(ctx, nk_rect(x0 + (float)k * (tw + tgap), y, tw, tile_h), &b)) {
            plane_tile(app, b, k);
        }
    }
    y += tile_h + gap;
    if (shown > 0) {
        char cap[96];
        if (shown < n) {
            snprintf(cap, sizeof cap,
                     "OR KEEP WORKING ON ONE  \xc2\xb7  %d MORE IN THE DESIGN GROUP", n - shown);
        } else {
            snprintf(cap, sizeof cap, "OR KEEP WORKING ON ONE");
        }
        hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, "Or keep working on one",
                        nk_rect(x0, y, iw, sf->height));
        nk_draw_text(cv, nk_rect(x0, y, iw, sf->height), cap, (int)strlen(cap), sf,
                     hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TEXT_DIM, 255));
        y += sf->height + rgap;
    }
    const float bw = S(HEM_UI_SK_EDIT_W), bh = S(HEM_UI_S8), rin = S(HEM_UI_S3);
    const float dot = S(HEM_UI_SK_DOT), rr = hem_theme_radius(HEM_UI_R_SM) * sc;
    int i = 0;
    const cJSON *sk;
    cJSON_ArrayForEach(sk, list) {
        if (i++ >= shown) {
            break;
        }
        const char *name = sget(sk, "name") ? sget(sk, "name") : "";
        const char *plane = sget(sk, "plane") ? sget(sk, "plane") : "XY";
        char words[64], right[96], named[160], whole[224];
        unsigned dcol;
        state_words(sk, words, sizeof words, &dcol);
        snprintf(right, sizeof right, "%s  \xc2\xb7  %s", strcmp(plane, "ZX") == 0 ? "XZ" : plane,
                 words);
        snprintf(named, sizeof named, "Edit %s", name);
        snprintf(whole, sizeof whole, "%s  \xc2\xb7  %s", name, right);
        const struct nk_rect row = nk_rect(x0, y, iw, row_h);
        nk_fill_rect(cv, row, rr, hem_nk(HEM_COL_RAISED, 255));
        nk_stroke_rect(cv, row, rr, S(HEM_UI_SK_STROKE_GRID), hem_nk(HEM_COL_TEXT, HEM_A_SK_EDGE));
        hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, whole, row);
        const float cy = y + 0.5f * row_h;
        hem_vec_fill_circle(cv, nk_rect(x0 + rin, cy - dot, 2.0f * dot, 2.0f * dot),
                            hem_nk(dcol, 255));
        const struct nk_rect eb = nk_rect(x0 + iw - rin - bw, cy - 0.5f * bh, bw, bh);
        const float rw = text_width(sf, right);
        const float rx = eb.x - rin - rw;
        const float nx = x0 + rin + 2.0f * dot + rin;
        char shown_name[96];
        snprintf(shown_name, sizeof shown_name, "%s", name);
        hem_ui_fit_text(bf, shown_name, sizeof shown_name, rx - rin - nx);
        nk_draw_text(cv, nk_rect(nx, cy - 0.5f * bf->height, rx - nx, bf->height), shown_name,
                     (int)strlen(shown_name), bf, hem_nk(HEM_COL_NONE, 0),
                     hem_nk(HEM_COL_TEXT, 255));
        nk_draw_text(cv, nk_rect(rx, cy - 0.5f * sf->height, rw + 1.0f, sf->height), right,
                     (int)strlen(right), sf, hem_nk(HEM_COL_NONE, 0),
                     hem_nk(HEM_COL_TEXT_DIM, 255));
        nk_layout_space_push(ctx, nk_layout_space_rect_to_local(ctx, eb));
        if (hem_ui_button_named(ctx, "Edit", named, HEM_BTN_PRIMARY, sc) && sget(sk, "id")) {
            (void)hem_sketch_edit(app, sget(sk, "id"));
        }
        y += row_h + rgap;
    }
    if (shown > 0) {
        y += gap - rgap;
    }
    /* where else New sketch is, under a hairline */
    hem_vec_stroke_line(cv, x0, y - 0.5f * gap, x0 + iw, y - 0.5f * gap, S(HEM_UI_SK_STROKE_GRID),
                        hem_nk(HEM_COL_TEXT, HEM_A_SK_EDGE));
    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, foot, nk_rect(x0, y, iw, foot_h));
    wrap_text(cv, sf, x0, y, iw, foot, HEM_COL_TEXT_DIM);
    nk_layout_space_end(ctx);
    cJSON_Delete(doc);
}

int hem_sketch_new_row(App *app) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const float sc = app->w->scale;
    const float indent = S(HEM_UI_TREE_TEXT_X) + S(HEM_UI_S6);
    const float isz = S(HEM_UI_ICON_SM), pad = S(HEM_UI_S3);
    const float w = pad + isz + S(HEM_UI_S2) + text_width(f, "New sketch") + pad;
    nk_layout_row_begin(ctx, NK_STATIC, S(HEM_UI_SK_NEW_ROW_H), 2);
    nk_layout_row_push(ctx, indent);
    nk_spacing(ctx, 1);
    nk_layout_row_push(ctx, w);
    struct nk_rect b;
    int hover, down;
    const int shown = nk_widget(&b, ctx) != NK_WIDGET_INVALID;
    /* scrolled out of view too: its Tab place, and a button screen readers and agents find */
    const int chosen =
        control(app, b, "New sketch", "A sketch on XY, opened in the Sketch view", &hover, &down);
    if (shown) {
        if (hover) {
            nk_fill_rect(cv, b, hem_theme_radius(HEM_UI_R_SM) * sc,
                         hem_nk(down ? HEM_COL_PRESSED : HEM_COL_HOVER, 255));
        }
        /* a dashed outline: something to add, not something there */
        const float p[10] = {b.x,       b.y, b.x + b.w, b.y, b.x + b.w,
                             b.y + b.h, b.x, b.y + b.h, b.x, b.y};
        dashed(app, cv, p, 5, S(HEM_UI_SK_STROKE_GRID), hem_nk(HEM_COL_TEXT, HEM_A_SK_DASH_EDGE),
               nk_rect(b.x - 1.0f, b.y - 1.0f, b.w + 2.0f, b.h + 2.0f));
        const float cx = b.x + pad + 0.5f * isz, cy = b.y + 0.5f * b.h, h = 0.5f * isz;
        const struct nk_color c = hem_nk(HEM_COL_TEXT, 255);
        hem_vec_stroke_line(cv, cx - h, cy, cx + h, cy, S(HEM_UI_STROKE_EMPH), c);
        hem_vec_stroke_line(cv, cx, cy - h, cx, cy + h, S(HEM_UI_STROKE_EMPH), c);
        nk_draw_text(cv, nk_rect(cx + h + S(HEM_UI_S2), cy - 0.5f * f->height, w, f->height),
                     "New sketch", 10, f, hem_nk(HEM_COL_NONE, 0), c);
    }
    nk_layout_row_end(ctx);
    if (chosen) {
        (void)hem_sketch_new(app, "XY");
    }
    return chosen;
}

/* ------------------------------------------------------------------ the editing tools */

/* The Edit menu (the owner's mockup): the clicking tools (trim, extend, split) and the
 * operators on the selection, with the values they ask for. Each is a document operator
 * (sketch_ops.c), so agents call the same ones. */
typedef struct EditTool {
    const char *op, *title, *key, *help, *needs;
    HemSkIcon icon;
    int tool;             /* HEM_SKT_* for the clicking tools, -1 for the others */
    const char *field[2]; /* the values it asks for (NULL: none) */
    const char *def[2];   /* ... what Enter takes when nothing is typed */
} EditTool;

static const EditTool k_edits[] = {
    {"sketch.trim", "Trim", "T", "", "", HEM_SKI_TRIM, HEM_SKT_TRIM, {NULL, NULL}, {NULL, NULL}},
    {"sketch.extend",
     "Extend",
     "",
     "",
     "",
     HEM_SKI_EXTEND,
     HEM_SKT_EXTEND,
     {NULL, NULL},
     {NULL, NULL}},
    {"sketch.split", "Split", "", "", "", HEM_SKI_SPLIT, HEM_SKT_SPLIT, {NULL, NULL}, {NULL, NULL}},
    {"sketch.offset",
     "Offset",
     "O",
     "Copy the selected chain of lines and arcs, or a circle, at a distance: type it, then "
     "Enter (negative: the other side).",
     "Select a chain of lines and arcs, or a circle, first.",
     HEM_SKI_OFFSET,
     -1,
     {"Distance", NULL},
     {"1 mm", NULL}},
    {"sketch.mirror",
     "Mirror",
     "M",
     "Mirror the selected geometry about the line selected last.",
     "Select the geometry, then the line to mirror about, last.",
     HEM_SKI_MIRROR,
     -1,
     {NULL, NULL},
     {NULL, NULL}},
    {"sketch.fillet",
     "Fillet",
     "",
     "Round the corner where the two selected curves meet: type the radius, then Enter.",
     "Select two lines or arcs that meet at a corner first.",
     HEM_SKI_FILLET,
     -1,
     {"Radius", NULL},
     {"2 mm", NULL}},
    {"sketch.chamfer",
     "Chamfer",
     "",
     "Cut the corner where the two selected lines meet: type how far back, then Enter.",
     "Select two lines that meet at a corner first.",
     HEM_SKI_CHAMFER,
     -1,
     {"Distance", NULL},
     {"2 mm", NULL}},
    {"sketch.pattern",
     "Pattern",
     "",
     "Repeat the selection in a row: type how many in all, Tab, the step along x, then Enter.",
     "Select the geometry to repeat first.",
     HEM_SKI_PATTERN,
     -1,
     {"Count", "Step"},
     {"3", "10 mm"}},
};
#define N_EDITS ((int)(sizeof k_edits / sizeof k_edits[0]))

static int edit_index(const char *op) {
    for (int i = 0; op && i < N_EDITS; ++i) {
        if (strcmp(k_edits[i].op, op) == 0) {
            return i;
        }
    }
    return -1;
}

/* The picks as document paths (the operators' relevance rules read them). */
static int pick_paths(const App *app, char paths[][96], const char **ptrs) {
    const HemDesignUi *d = &app->design;
    int n = 0;
    for (; n < d->n_picks; ++n) {
        snprintf(paths[n], 96, "sketches/%s/entities/%s", d->editing, d->picks[n]);
        ptrs[n] = paths[n];
    }
    return n;
}

/* Does the editing tool take the selection? The clicking tools need none. */
static int edit_fits(App *app, int i, const cJSON *doc) {
    if (k_edits[i].tool >= 0) {
        return 1;
    }
    char paths[HEM_DESIGN_MAX_PICKS][96];
    const char *ptrs[HEM_DESIGN_MAX_PICKS];
    const HemSelection sel = {ptrs, pick_paths(app, paths, ptrs)};
    const HemOperator *op = hem_operator_find(k_edits[i].op);
    return sel.count > 0 && op && hem_operator_relevant(op, &sel, doc);
}

static void edit_choose(App *app, int i, const cJSON *doc) {
    HemDesignUi *d = &app->design;
    d->menu = HEM_SKM_NONE;
    if (k_edits[i].tool >= 0) {
        hem_sketch_set_tool(app, k_edits[i].tool);
        return;
    }
    if (!edit_fits(app, i, doc)) {
        snprintf(d->message, sizeof d->message, "%s: %s", k_edits[i].title, k_edits[i].needs);
        return;
    }
    hem_sketch_set_tool(app, HEM_SKT_SELECT);
    entry_close(d);
    d->entry = HEM_SKE_VALUE;
    snprintf(d->entry_target, sizeof d->entry_target, "%s", k_edits[i].op);
    d->entry_commit = k_edits[i].field[0] == NULL; /* nothing to ask: run on the next frame */
}

/* Typed text as an expression with a unit: a bare number takes `unit`. */
static void with_unit(const char *text, const char *unit, char *out, size_t size) {
    char *end = NULL;
    (void)strtod(text, &end);
    int bare = end && end != text;
    while (bare && *end == ' ') {
        ++end;
    }
    snprintf(out, size, "%s%s%s", text, bare && !*end ? " " : "", bare && !*end ? unit : "");
}

/* Run the editing operator waiting for its values. 0, or -1 (the reason in the message). */
static int edit_run(App *app, const Frame *f) {
    HemDesignUi *d = &app->design;
    const int i = edit_index(d->entry_target);
    if (i < 0) {
        return -1;
    }
    const EditTool *t = &k_edits[i];
    char v[2][96];
    for (int k = 0; k < 2; ++k) {
        const char *src = d->entry_text[k][0] ? d->entry_text[k] : (t->def[k] ? t->def[k] : "");
        with_unit(src, k == 0 && strcmp(t->op, "sketch.pattern") == 0 ? "" : "mm", v[k],
                  sizeof v[k]);
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "sketch", d->editing);
    cJSON *ents = cJSON_AddArrayToObject(p, "entity");
    int axis = -1;
    if (strcmp(t->op, "sketch.mirror") == 0) { /* the line picked last is the axis */
        for (int k = d->n_picks - 1; k >= 0 && axis < 0; --k) {
            const int e = hem_design_index(f->ents, d->picks[k]);
            axis = e >= 0 && e < f->s.n_ent && f->s.ent[e].kind == HEM_SK_LINE ? k : -1;
        }
        if (axis < 0 || d->n_picks < 2) {
            cJSON_Delete(p);
            snprintf(d->message, sizeof d->message, "Mirror: %s", t->needs);
            return -1;
        }
        cJSON_AddStringToObject(p, "axis", d->picks[axis]);
    }
    for (int k = 0; k < d->n_picks; ++k) {
        if (k != axis) {
            cJSON_AddItemToArray(ents, cJSON_CreateString(d->picks[k]));
        }
    }
    if (strcmp(t->op, "sketch.offset") == 0 || strcmp(t->op, "sketch.chamfer") == 0) {
        cJSON_AddStringToObject(p, "distance", v[0]);
    } else if (strcmp(t->op, "sketch.fillet") == 0) {
        cJSON_AddStringToObject(p, "radius", v[0]);
    } else if (strcmp(t->op, "sketch.pattern") == 0) {
        double count = 0.0, step = 0.0;
        char msg[256];
        if (hem_design_eval(&f->vars, v[0], HEM_QTY_NUMBER, &count, msg, sizeof msg) != 0 ||
            hem_design_eval(&f->vars, v[1], HEM_QTY_LENGTH, &step, msg, sizeof msg) != 0) {
            cJSON_Delete(p);
            snprintf(d->message, sizeof d->message, "Pattern: %.200s", msg);
            return -1;
        }
        cJSON_AddNumberToObject(p, "count", floor(count + 0.5));
        cJSON_AddItemToObject(p, "step", xy(step, 0.0));
    }
    const int rc = hem_design_op(app, t->op, p, NULL);
    if (rc == 0) {
        d->n_picks = 0;
        entry_close(d);
    }
    return rc;
}

/* ------------------------------------------------------------------ dimensions */

/* Open the value of dimension `id` for editing in place at (x, y). */
static void dim_edit(App *app, const Frame *f, const char *id, float x, float y) {
    HemDesignUi *d = &app->design;
    entry_close(d);
    d->entry = HEM_SKE_DIM;
    snprintf(d->entry_target, sizeof d->entry_target, "%s", id);
    const char *v = sget(hem_design_find(f->cons, id), "value");
    snprintf(d->entry_text[0], sizeof d->entry_text[0], "%s", v ? v : "");
    d->entry_x = x;
    d->entry_y = y;
}

/* A dimension on the picks that fits them (a line's length, a circle's diameter, an arc's
 * radius, two points' distance, a point to a line, the angle of two lines); then its value
 * opens for typing. 0, or -1 when the picks take none. */
static int dimension_picks(App *app, const Frame *f) {
    HemDesignUi *d = &app->design;
    int idx[2] = {-1, -1};
    for (int k = 0; k < d->n_picks && k < 2; ++k) {
        idx[k] = hem_design_index(f->ents, d->picks[k]);
    }
    if (d->n_picks < 1 || d->n_picks > 2 || idx[0] < 0 || (d->n_picks == 2 && idx[1] < 0)) {
        return -1;
    }
    const HemSkKind a = f->s.ent[idx[0]].kind;
    const HemSkKind b = d->n_picks == 2 ? f->s.ent[idx[1]].kind : HEM_SK_POINT;
    const char *kind = NULL;
    if (d->n_picks == 1) {
        kind = a == HEM_SK_LINE     ? "length"
               : a == HEM_SK_CIRCLE ? "diameter"
               : a == HEM_SK_ARC    ? "radius"
                                    : NULL;
    } else if (a == HEM_SK_POINT || b == HEM_SK_POINT) {
        kind = (a == HEM_SK_POINT || a == HEM_SK_LINE) && (b == HEM_SK_POINT || b == HEM_SK_LINE)
                   ? "distance"
                   : NULL;
    } else if (a == HEM_SK_LINE && b == HEM_SK_LINE) {
        const HemSkEntity *la = &f->s.ent[idx[0]], *lb = &f->s.ent[idx[1]];
        const double ax = f->s.ent[la->p[1]].at[0] - f->s.ent[la->p[0]].at[0];
        const double ay = f->s.ent[la->p[1]].at[1] - f->s.ent[la->p[0]].at[1];
        const double bx = f->s.ent[lb->p[1]].at[0] - f->s.ent[lb->p[0]].at[0];
        const double by = f->s.ent[lb->p[1]].at[1] - f->s.ent[lb->p[0]].at[1];
        const double cross = ax * by - ay * bx, nn = hypot(ax, ay) * hypot(bx, by);
        kind = nn > 0.0 && fabs(cross) < 1e-9 * nn ? "distance" : "angle";
    }
    if (!kind) {
        snprintf(d->message, sizeof d->message,
                 "Dimension: pick a line, a circle or an arc, or two points, a point and a line, "
                 "or two lines");
        return -1;
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "sketch", d->editing);
    cJSON_AddStringToObject(p, "kind", kind);
    cJSON *of = cJSON_AddArrayToObject(p, "of");
    for (int k = 0; k < d->n_picks; ++k) {
        cJSON_AddItemToArray(of, cJSON_CreateString(d->picks[k]));
    }
    cJSON *res = NULL;
    const int rc = hem_design_op(app, "sketch.constrain", p, &res);
    if (rc == 0 && sget(res, "id")) {
        char id[17];
        snprintf(id, sizeof id, "%s", sget(res, "id"));
        d->n_picks = 0;
        /* its value opens where the pointer is; the next frame draws it by the dimension */
        cJSON *doc = hem_inspect_doc(&app->sim.scene);
        const cJSON *k = hem_design_find(
            cJSON_GetObjectItemCaseSensitive(
                hem_design_find(cJSON_GetObjectItemCaseSensitive(doc, "sketches"), d->editing),
                "constraints"),
            id);
        entry_close(d);
        d->entry = HEM_SKE_DIM;
        snprintf(d->entry_target, sizeof d->entry_target, "%s", id);
        snprintf(d->entry_text[0], sizeof d->entry_text[0], "%s",
                 sget(k, "value") ? sget(k, "value") : "");
        d->entry_x = d->entry_y = -1.0f; /* placed by its chip */
        cJSON_Delete(doc);
    }
    cJSON_Delete(res);
    return rc;
}

static int dim_commit(App *app) {
    HemDesignUi *d = &app->design;
    char v[96];
    with_unit(d->entry_text[0], "mm", v, sizeof v);
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "sketch", d->editing);
    cJSON_AddStringToObject(p, "constraint", d->entry_target);
    cJSON_AddStringToObject(p, "value", v);
    const int rc = hem_design_op(app, "sketch.set_dimension", p, NULL);
    if (rc == 0) {
        entry_close(d);
    }
    return rc;
}

/* ------------------------------------------------------------------ exact values while drawing */

/* The values a drawing tool takes by keyboard now: their names; how many (0: none). */
static int draw_fields(const HemDesignUi *d, const char **name) {
    const int t = d->draw_tool, n = d->n_clicks;
    name[0] = name[1] = NULL;
    if ((t == HEM_SKT_LINE && n == 1) || (t == HEM_SKT_POLYLINE && n >= 1)) {
        name[0] = "Length";
        name[1] = "Angle";
        return 2;
    }
    if (t == HEM_SKT_RECTANGLE && n == 1) {
        name[0] = "Width";
        name[1] = "Height";
        return 2;
    }
    if ((t == HEM_SKT_CIRCLE || t == HEM_SKT_ARC) && n == 1) {
        name[0] = "Radius";
        return 1;
    }
    return 0;
}

/* The live values of the fields, from the last click to the pointer, as text. */
static void draw_live(const HemDesignUi *d, char out[2][64]) {
    const double *c = d->clicks[d->n_clicks > 0 ? d->n_clicks - 1 : 0];
    const double dx = d->live_u - c[0], dy = d->live_v - c[1];
    out[0][0] = out[1][0] = 0;
    if (d->draw_tool == HEM_SKT_RECTANGLE) {
        hem_design_format(fabs(dx), HEM_QTY_LENGTH, out[0], 64);
        hem_design_format(fabs(dy), HEM_QTY_LENGTH, out[1], 64);
    } else {
        hem_design_format(hypot(dx, dy), HEM_QTY_LENGTH, out[0], 64);
        hem_design_format(atan2(dy, dx), HEM_QTY_ANGLE, out[1], 64);
    }
}

static int eval_typed(const Frame *f, const char *text, HemDesignQty q, double *v) {
    char e[96], msg[256];
    with_unit(text, q == HEM_QTY_ANGLE ? "deg" : "mm", e, sizeof e);
    return hem_design_eval(&f->vars, e, q, v, msg, sizeof msg);
}

static int tool_click(App *app, Frame *f, double u, double v, const Snap *sn);

/* Enter with typed values: the next point where they put it, then the dimensions they ask for
 * (a typed length is kept as a length dimension, a level angle as horizontal or vertical). */
static void draw_commit(App *app, Frame *f) {
    HemDesignUi *d = &app->design;
    const char *names[2];
    const int nf = draw_fields(d, names);
    if (nf == 0) {
        entry_close(d);
        return;
    }
    const int tool = d->draw_tool;
    const double c0 = d->clicks[d->n_clicks - 1][0], c1 = d->clicks[d->n_clicks - 1][1];
    double du = d->live_u - c0, dv = d->live_v - c1;
    if (!(hypot(du, dv) > 0.0)) {
        du = 1.0;
        dv = 0.0;
    }
    double a = atan2(dv, du), len = hypot(du, dv), b = 0.0;
    const int has0 = d->entry_text[0][0] != 0, has1 = nf > 1 && d->entry_text[1][0] != 0;
    if (tool == HEM_SKT_RECTANGLE) {
        double w = fabs(du), h = fabs(dv);
        if ((has0 && eval_typed(f, d->entry_text[0], HEM_QTY_LENGTH, &w) != 0) ||
            (has1 && eval_typed(f, d->entry_text[1], HEM_QTY_LENGTH, &h) != 0)) {
            snprintf(d->message, sizeof d->message, "Not a length: %s",
                     d->entry_text[has0 ? 0 : 1]);
            return;
        }
        len = w;
        b = h;
        du = (du < 0.0 ? -1.0 : 1.0) * w;
        dv = (dv < 0.0 ? -1.0 : 1.0) * (h > 0.0 ? h : 1e-3);
    } else {
        if ((has0 && eval_typed(f, d->entry_text[0], HEM_QTY_LENGTH, &len) != 0) ||
            (has1 && eval_typed(f, d->entry_text[1], HEM_QTY_ANGLE, &a) != 0)) {
            snprintf(d->message, sizeof d->message, "Not a value: %s", d->entry_text[has0 ? 0 : 1]);
            return;
        }
        du = len * cos(a);
        dv = len * sin(a);
    }
    if (!(len > 0.0) || !isfinite(len) || !isfinite(b)) {
        snprintf(d->message, sizeof d->message, "The value must be more than zero");
        return;
    }
    char typed[2][96];
    with_unit(d->entry_text[0], "mm", typed[0], sizeof typed[0]);
    with_unit(d->entry_text[1], tool == HEM_SKT_RECTANGLE ? "mm" : "deg", typed[1],
              sizeof typed[1]);
    entry_close(d);
    Snap none;
    memset(&none, 0, sizeof none);
    const int committed = tool_click(app, f, c0 + du, c1 + dv, &none);
    const char *sk = d->editing;
    if (committed && has0 && d->made[0][0]) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "sketch", sk);
        cJSON_AddStringToObject(p, "kind", tool == HEM_SKT_CIRCLE ? "radius" : "length");
        cJSON_AddItemToArray(cJSON_AddArrayToObject(p, "of"), cJSON_CreateString(d->made[0]));
        cJSON_AddStringToObject(p, "value", typed[0]);
        (void)hem_design_op(app, "sketch.constrain", p, NULL);
    }
    if (committed && has1 && tool == HEM_SKT_RECTANGLE && d->made[1][0]) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "sketch", sk);
        cJSON_AddStringToObject(p, "kind", "length");
        cJSON_AddItemToArray(cJSON_AddArrayToObject(p, "of"), cJSON_CreateString(d->made[1]));
        cJSON_AddStringToObject(p, "value", typed[1]);
        (void)hem_design_op(app, "sketch.constrain", p, NULL);
    } else if (committed && has1 && tool == HEM_SKT_LINE && d->made[0][0]) {
        const double deg = fmod(fmod(a * 180.0 / 3.14159265358979323846, 180.0) + 180.0, 180.0);
        const char *kind = fabs(deg) < 1e-9 || fabs(deg - 180.0) < 1e-9 ? "horizontal"
                           : fabs(deg - 90.0) < 1e-9                    ? "vertical"
                                                                        : NULL;
        if (kind) {
            constrain(app, sk, kind, d->made[0], NULL);
        }
    }
}

/* ------------------------------------------------------------------ the pointer's tools */

/* A click of a drawing tool at (u, v) in the plane, snapped as `sn` says: 1 when it finished
 * the tool's shape (added to the sketch). */
static int tool_click(App *app, Frame *f, double u, double v, const Snap *sn) {
    HemDesignUi *d = &app->design;
    if (!draws(d->draw_tool) || d->n_clicks >= 64) {
        return 0;
    }
    const int i = d->n_clicks++;
    d->clicks[i][0] = u;
    d->clicks[i][1] = v;
    d->click_snap[i] = sn->r.kind;
    d->click_axis[i] = sn->r.axis;
    snprintf(d->click_on[i], sizeof d->click_on[i], "%s", sn->on);
    snprintf(d->click_ref[i], sizeof d->click_ref[i], "%s", sn->ref);
    const int need = k_tools[d->draw_tool].clicks;
    const int closes = d->draw_tool == HEM_SKT_POLYLINE && i >= 3 &&
                       sn->r.kind == HEM_SNAP_ENDPOINT &&
                       hypot(u - d->clicks[0][0], v - d->clicks[0][1]) < 1e-12;
    if ((need > 0 && d->n_clicks >= need) || closes) {
        commit_tool(app, f);
        return 1;
    }
    return 0;
}

/* A click of the dimension, trim, extend or split tool on the entity under the pointer. */
static void entity_click(App *app, Frame *f, float mx, float my, double u, double v) {
    HemDesignUi *d = &app->design;
    const int e = hit(app, f, mx, my);
    const char *id = e >= 0 ? ent_id(f, e) : NULL;
    if (!id) {
        return;
    }
    if (d->draw_tool == HEM_SKT_DIMENSION) {
        const int point = f->s.ent[e].kind == HEM_SK_POINT;
        const int first_point =
            d->n_picks == 1 && hem_design_index(f->ents, d->picks[0]) >= 0 &&
            f->s.ent[hem_design_index(f->ents, d->picks[0])].kind == HEM_SK_POINT;
        pick(app, id, first_point && strcmp(d->picks[0], id) != 0);
        if (!point || first_point) {
            (void)dimension_picks(app, f);
        }
        return;
    }
    if (f->s.ent[e].kind == HEM_SK_POINT) {
        return;
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "sketch", d->editing);
    cJSON_AddStringToObject(p, "entity", id);
    cJSON_AddItemToObject(p, "at", xy(u, v));
    (void)hem_design_op(app,
                        d->draw_tool == HEM_SKT_TRIM     ? "sketch.trim"
                        : d->draw_tool == HEM_SKT_EXTEND ? "sketch.extend"
                                                         : "sketch.split",
                        p, NULL);
}

/* ------------------------------------------------------------------ direct manipulation */

static int inside(struct nk_rect r, float x, float y) {
    return r.w > 0.0f && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}


/* A drag's solve gets this much of a frame; a slower one lets frames pass (the last good shape
 * stays, the hint says "Solving") rather than hold the frame (token-lint: ok: a time). */
#define SOLVE_BUDGET_MS 8.0

/* Drag what is held (a point, or a curve by where it was grabbed) towards (u, v): the solver
 * moves it as far as its remaining freedom allows (sketch.drag). */
static void drag_to(App *app, double u, double v) {
    HemDesignUi *d = &app->design;
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "sketch", d->editing);
    if (d->drag_curve) {
        cJSON_AddStringToObject(p, "entity", d->drag);
        cJSON_AddItemToObject(p, "from", xy(d->grab_u, d->grab_v));
    } else {
        cJSON_AddStringToObject(p, "point", d->drag);
    }
    cJSON_AddItemToObject(p, "to", xy(u, v));
    const double t0 = glfwGetTime();
    const int rc = hem_design_op(app, "sketch.drag", p, NULL);
    d->solve_ms = (glfwGetTime() - t0) * 1e3;
    if (rc == 0 && d->drag_curve) {
        d->grab_u = u;
        d->grab_v = v;
    }
    const double over = d->solve_ms / SOLVE_BUDGET_MS;
    d->solve_skip = over > 1.0 ? (over > 30.0 ? 30 : (int)over) : 0;
    d->solving = d->solve_skip > 0;
}

/* Add an entity to the picks (no toggling). */
static void add_pick(HemDesignUi *d, const char *id) {
    for (int i = 0; i < d->n_picks; ++i) {
        if (strcmp(d->picks[i], id) == 0) {
            return;
        }
    }
    if (d->n_picks < HEM_DESIGN_MAX_PICKS) {
        snprintf(d->picks[d->n_picks++], sizeof d->picks[0], "%s", id);
    }
}

/* A box from (x0, y0) to (x1, y1) on screen: from left to right it takes what lies wholly
 * inside, from right to left what it touches. */
static void box_select(App *app, const Frame *f, float x0, float y0, float x1, float y1, int add) {
    HemDesignUi *d = &app->design;
    const int window = x1 >= x0;
    const struct nk_rect r = nk_rect(fminf(x0, x1), fminf(y0, y1), fabsf(x1 - x0), fabsf(y1 - y0));
    if (!add) {
        d->n_picks = 0;
    }
    d->constraint[0] = 0;
    snprintf(d->sketch, sizeof d->sketch, "%s", d->editing);
    for (int k = 0; k < f->np; ++k) {
        float x, y;
        to_screen(f, f->pts[2 * k], f->pts[2 * k + 1], &x, &y);
        if (inside(r, x, y) && ent_id(f, f->pt_ent[k])) {
            add_pick(d, ent_id(f, f->pt_ent[k]));
        }
    }
    for (int k = 0; k < f->nc; ++k) {
        float *p = NULL;
        const int n = curve_poly(f, k, &p);
        int all = n > 0, any = 0;
        for (int i = 0; i < n; ++i) {
            const int in = inside(r, p[2 * i], p[2 * i + 1]);
            all &= in;
            any |= in;
            double t0, t1;
            if (!any && i + 1 < n &&
                clip_segment(r, p[2 * i], p[2 * i + 1], p[2 * i + 2], p[2 * i + 3], &t0, &t1)) {
                any = 1;
            }
        }
        free(p);
        if ((window ? all : any) && ent_id(f, f->curve_ent[k])) {
            add_pick(d, ent_id(f, f->curve_ent[k]));
        }
    }
}

/* The right-click menu at (mx, my): what is under the pointer is picked first (a constraint's
 * badge or value, else geometry not yet picked), on nothing the picks go and the menu has
 * the view's own rows. */
static void context_open(App *app, Frame *f, const Chip *chips, int nchips, float mx, float my) {
    HemDesignUi *d = &app->design;
    d->menu_x = mx;
    d->menu_y = my;
    to_plane(f, mx, my, &d->menu_u, &d->menu_v);
    int on_chip = -1;
    for (int i = 0; i < nchips; ++i) {
        if (inside(chips[i].r, mx, my)) {
            on_chip = chips[i].con;
        }
    }
    const int e = on_chip >= 0 ? -1 : hit(app, f, mx, my);
    if (on_chip >= 0) {
        const char *kid = sget(cJSON_GetArrayItem(f->cons, on_chip), "id");
        snprintf(d->constraint, sizeof d->constraint, "%s", kid ? kid : "");
        d->n_picks = 0;
    } else if (e >= 0 && ent_id(f, e)) {
        if (!is_picked(app, ent_id(f, e))) {
            pick(app, ent_id(f, e), 0);
        }
    } else {
        d->n_picks = 0;
        d->constraint[0] = 0;
    }
    if (d->draw_tool != HEM_SKT_SELECT) {
        hem_sketch_set_tool(app, HEM_SKT_SELECT);
    }
    d->menu = HEM_SKM_CONTEXT;
}

static void delete_picks(App *app) {
    HemDesignUi *d = &app->design;
    if (d->n_picks > 0) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "sketch", d->editing);
        cJSON *e = cJSON_AddArrayToObject(p, "entity");
        for (int i = 0; i < d->n_picks; ++i) {
            cJSON_AddItemToArray(e, cJSON_CreateString(d->picks[i]));
        }
        if (hem_design_op(app, "sketch.remove_entity", p, NULL) == 0) {
            d->n_picks = 0;
        }
    } else if (d->constraint[0]) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "sketch", d->editing);
        cJSON_AddStringToObject(p, "constraint", d->constraint);
        if (hem_design_op(app, "sketch.remove_constraint", p, NULL) == 0) {
            d->constraint[0] = 0;
        }
    }
}

static void construction_picks(App *app) {
    HemDesignUi *d = &app->design;
    if (d->n_picks > 0) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "sketch", d->editing);
        cJSON *e = cJSON_AddArrayToObject(p, "entity");
        for (int i = 0; i < d->n_picks; ++i) {
            cJSON_AddItemToArray(e, cJSON_CreateString(d->picks[i]));
        }
        (void)hem_design_op(app, "sketch.set_construction", p, NULL);
    } else {
        d->construction = !d->construction;
    }
}

int hem_sketch_edit_count(void) {
    return N_EDITS;
}
const char *hem_sketch_edit_title(int i) {
    return i >= 0 && i < N_EDITS ? k_edits[i].title : "";
}
const char *hem_sketch_edit_key(int i) {
    return i >= 0 && i < N_EDITS ? k_edits[i].key : "";
}
int hem_sketch_edit_fits(App *app, int i) {
    if (i < 0 || i >= N_EDITS) {
        return 0;
    }
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    const int ok = edit_fits(app, i, doc);
    cJSON_Delete(doc);
    return ok;
}
void hem_sketch_edit_pick(App *app, int i) {
    if (i >= 0 && i < N_EDITS) {
        cJSON *doc = hem_inspect_doc(&app->sim.scene);
        edit_choose(app, i, doc);
        cJSON_Delete(doc);
    }
}

void hem_sketch_agent_box(App *app, const double uv[4], int add) {
    memcpy(app->design.agent_box_uv, uv, sizeof app->design.agent_box_uv);
    app->design.agent_box = add ? 2 : 1;
}

void hem_sketch_agent_context(App *app, double u, double v) {
    app->design.menu_u = u;
    app->design.menu_v = v;
    app->design.agent_context = 1;
}

/* ------------------------------------------------------------------ the hint line */

typedef struct Hint {
    const char *title;
    char step[96];
    const char *keys[4][2]; /* {key, what}: shown while there is room */
    int n_keys;
} Hint;

static void hint_key(Hint *h, const char *key, const char *what) {
    if (h->n_keys < 4) {
        h->keys[h->n_keys][0] = key;
        h->keys[h->n_keys++][1] = what;
    }
}

static void make_hint(const App *app, Hint *h) {
    const HemDesignUi *d = &app->design;
    memset(h, 0, sizeof *h);
    const int t = d->draw_tool, n = d->n_clicks;
    h->title = k_tools[t].name;
    if (d->entry == HEM_SKE_DIM) {
        h->title = "Dimension";
        snprintf(h->step, sizeof h->step, "Type a value or an expression (\"w / 2\")");
        hint_key(h, "Enter", "set");
        hint_key(h, "Esc", "cancel");
        return;
    }
    if (d->entry == HEM_SKE_VALUE) {
        const int i = edit_index(d->entry_target);
        h->title = i >= 0 ? k_edits[i].title : "";
        snprintf(h->step, sizeof h->step, "Type the %s",
                 i >= 0 && k_edits[i].field[0] ? k_edits[i].field[0] : "value");
        if (i >= 0 && k_edits[i].field[1]) {
            hint_key(h, "Tab", k_edits[i].field[1]);
        }
        hint_key(h, "Enter", "apply");
        hint_key(h, "Esc", "cancel");
        return;
    }
    static const char *const first[HEM_SKT_COUNT] = {"Click, or drag a box, to select; drag to move",
                                                     "Click to place a point",
                                                     "Click the start point",
                                                     "Click the first corner",
                                                     "Click the centre",
                                                     "Click the centre",
                                                     "Click the centre",
                                                     "Click the first control point",
                                                     "Click a corner",
                                                     "Click a line, circle or arc, or two points",
                                                     "Click the piece to cut away",
                                                     "Click near the end to extend",
                                                     "Click where to split"};
    const char *step = first[t];
    if (n > 0) {
        switch (t) {
        case HEM_SKT_LINE:
            step = "Click the end point";
            break;
        case HEM_SKT_POLYLINE:
            step = "Click the next corner";
            break;
        case HEM_SKT_ARC:
            step = n == 1 ? "Click the start" : "Click the end";
            break;
        case HEM_SKT_CIRCLE:
            step = "Click a point on the circle";
            break;
        case HEM_SKT_ELLIPSE:
            step = n == 1 ? "Click the end of the long axis" : "Click a point on the ellipse";
            break;
        case HEM_SKT_SPLINE:
            step = "Click the next control point";
            break;
        case HEM_SKT_RECTANGLE:
            step = "Click the opposite corner";
            break;
        default:
            break;
        }
    }
    if (t == HEM_SKT_DIMENSION && d->n_picks == 1) {
        step = "Click a second point or a line";
    }
    if (d->solving) {
        step = "Solving\xe2\x80\xa6 the last good shape stays until it is done";
    }
    snprintf(h->step, sizeof h->step, "%s", step);
    const char *names[2];
    const int nf = draw_fields(d, names);
    if (nf > 0) {
        static char typ[2][48];
        snprintf(typ[0], sizeof typ[0], "%s", names[0]);
        typ[0][0] = (char)(typ[0][0] - 'A' + 'a');
        hint_key(h, "0-9", typ[0]);
        if (nf > 1) {
            snprintf(typ[1], sizeof typ[1], "%s", names[1]);
            typ[1][0] = (char)(typ[1][0] - 'A' + 'a');
            hint_key(h, "Tab", typ[1]);
        }
    }
    if (t == HEM_SKT_POLYLINE || t == HEM_SKT_SPLINE) {
        if (n >= 2) {
            hint_key(h, "Enter", "finish");
        }
    }
    if (t == HEM_SKT_SELECT) {
        hint_key(h, "Delete", "remove");
        hint_key(h, "F", "fit");
    } else {
        hint_key(h, "Esc", n > 0 ? "end" : "Select");
    }
    hint_key(h, "?", "keys");
}

/* ------------------------------------------------------------------ the chrome over the view */

/* What sits over the view, laid out before the view takes the pointer, so a press on a bar
 * never reaches the sketch under it. */
typedef struct Chrome {
    struct nk_rect bar, rail, hint, legend, card, menu, help, value, tip_anchor, first;
    int collapse;  /* 0 all in the bar; 1 constraints in a menu; 2 undo and redo too; 3 Finish
                      as an icon */
    int rail_cols; /* the rail's columns */
    int has_card, has_menu;
    int tip; /* the tooltip to draw: 0 none, else 1 + its item */
    const char *tip_title, *tip_key;
    char tip_help[200];
} Chrome;

static const int k_bar_cons[8] = {
    HEM_SKC_COINCIDENT,    HEM_SKC_HORIZONTAL, HEM_SKC_VERTICAL, HEM_SKC_PARALLEL,
    HEM_SKC_PERPENDICULAR, HEM_SKC_EQUAL,      HEM_SKC_TANGENT,  HEM_SKC_FIX};
static const int k_rail[9] = {HEM_SKT_SELECT,    HEM_SKT_LINE,   HEM_SKT_POLYLINE,
                              HEM_SKT_RECTANGLE, HEM_SKT_CIRCLE, HEM_SKT_ARC,
                              HEM_SKT_ELLIPSE,   HEM_SKT_SPLINE, HEM_SKT_POINT};

static const char *const k_con_help[HEM_SKC_COUNT] = {
    "Makes two points one. Select two points.",
    "Keeps a point on a curve. Select a point and a curve.",
    "Keeps a line level, or two points level with each other.",
    "Keeps a line upright, or two points one above the other.",
    "Keeps two lines parallel.",
    "Keeps two lines at right angles.",
    "Keeps two lines on one line.",
    "Keeps two curves touching smoothly where they meet.",
    "Keeps the curvature continuous where two curves meet.",
    "Keeps circles and arcs on one centre.",
    "Keeps two lines the same length, or two circles or arcs the same size.",
    "Keeps two points mirrored about a line.",
    "Keeps a point at the middle of a line.",
    "Holds a point where it is.",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    ""};

static const char *const k_con_needs[HEM_SKC_COUNT] = {
    "Select two points first.",
    "Select a point and a curve first.",
    "Select a line, or two points, first.",
    "Select a line, or two points, first.",
    "Select two lines first.",
    "Select two lines first.",
    "Select two lines first.",
    "Select two curves that meet first.",
    "Select two curves that meet first.",
    "Select two circles or arcs first.",
    "Select two lines, or two circles or arcs, first.",
    "Select two points and a line first.",
    "Select a point and a line first.",
    "Select a point first.",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    ""};

static float bar_width(App *app, int collapse) {
    const struct nk_user_font *fnt = app->w->nk->style.font;
    const float btn = S(HEM_UI_SK_BTN), sep = S(HEM_UI_SK_BAR_PAD * 2.0f) + 1.0f;
    float w = S(HEM_UI_SK_BAR_PAD * 2.0f);
    w += collapse >= 1 ? hem_sk_button_w(fnt, "Constrain", app->w->scale) + btn
                       : 9.0f * btn; /* eight constraints and Dimension */
    w += sep + hem_sk_button_w(fnt, "Edit", app->w->scale) + sep;
    w += collapse >= 2 ? btn : 2.0f * btn;
    w += sep + (collapse >= 3 ? btn : hem_sk_button_w(fnt, "Finish sketch", app->w->scale));
    return w;
}

static const char k_first_tip[] =
    "Pick a tool on the left, or press its key: L line, R rectangle, C circle. The line at the "
    "bottom says what to do next; type a number for an exact size. Press ? for every key.";

static void layout_chrome(App *app, const Frame *f, struct nk_rect area, float top, Chrome *c) {
    HemDesignUi *d = &app->design;
    memset(c, 0, sizeof *c);
    const float in = S(HEM_UI_S4), btn = S(HEM_UI_SK_BTN), pad = S(HEM_UI_SK_BAR_PAD);
    const float avail = area.w - 2.0f * in;
    for (c->collapse = 0; c->collapse < 3 && bar_width(app, c->collapse) > avail; ++c->collapse) {
    }
    c->bar = nk_rect(area.x + in, top + S(HEM_UI_S2), fminf(bar_width(app, c->collapse), avail),
                     btn + 2.0f * pad);
    /* the hint line along the bottom */
    const float hh = S(HEM_UI_SK_HINT_H);
    c->hint = nk_rect(area.x + in, area.y + area.h - in - hh, area.w - 2.0f * in, hh);
    /* the rail down the left, in two columns when the view is short */
    const float rail_top = c->bar.y + c->bar.h + S(HEM_UI_S3);
    const float room = c->hint.y - S(HEM_UI_S3) - rail_top;
    const float one = 11.0f * btn + 2.0f * pad + S(HEM_UI_SK_BAR_PAD * 2.0f) + 1.0f;
    c->rail_cols = one <= room ? 1 : 2;
    const int rows = c->rail_cols == 1 ? 11 : 6;
    c->rail = nk_rect(area.x + in, rail_top, (float)c->rail_cols * btn + 2.0f * pad,
                      (float)rows * btn + 2.0f * pad +
                          (c->rail_cols == 1 ? S(HEM_UI_SK_BAR_PAD * 2.0f) + 1.0f : 0.0f));
    /* the legend above the hint line at the right */
    const struct nk_user_font *fnt = app->w->nk->style.font;
    const float lw = S(HEM_UI_SK_LEGEND_W),
                lh = 5.0f * fnt->height * HEM_UI_SK_LEADING + S(HEM_UI_S3 * 2.0f + HEM_UI_S2);
    c->legend = nk_rect(area.x + area.w - in - lw, c->hint.y - S(HEM_UI_S3) - lh, lw, lh);
    /* the conflict card at the right under the bar */
    const cJSON *conf = cJSON_GetObjectItemCaseSensitive(f->solve, "conflicting");
    const int nconf = cJSON_GetArraySize(conf);
    c->has_card = nconf > 0;
    if (c->has_card) {
        const float cw = S(HEM_UI_SK_CARD_W), shown = (float)(nconf < 5 ? nconf : 5);
        const float ch = S(HEM_UI_S3 * 2.0f) + 4.0f * fnt->height * HEM_UI_SK_LEADING +
                         shown * (S(HEM_UI_SK_CARD_ROW) + S(HEM_UI_S2)) + S(HEM_UI_S2);
        c->card = nk_rect(area.x + area.w - in - cw, rail_top, cw, ch);
    }
    /* the shortcut sheet in the middle */
    if (d->help) {
        const float w = fminf(S(HEM_UI_SK_HELP_W), area.w - 2.0f * in);
        const float h = fminf(area.h - 2.0f * in, S(HEM_UI_SK_HELP_ROW) * 16.0f);
        c->help = nk_rect(area.x + 0.5f * (area.w - w), area.y + 0.5f * (area.h - h), w, h);
    }
    if (d->entry == HEM_SKE_VALUE) {
        const float w = S(HEM_UI_SK_FIELD_W * 2.0f + HEM_UI_S3 * 3.0f) +
                        fnt->width(fnt->userdata, fnt->height, "Chamfer", 7);
        c->value = nk_rect(area.x + 0.5f * (area.w - w),
                           c->hint.y - S(HEM_UI_S3) - S(HEM_UI_SK_FIELD_H + HEM_UI_S2 * 2.0f), w,
                           S(HEM_UI_SK_FIELD_H + HEM_UI_S2 * 2.0f));
    }
    c->has_menu = d->menu != HEM_SKM_NONE;
    /* the first-use tip, right of the rail, until it is dismissed */
    if (!app->prefs.sketch_tip_done) {
        const float tw2 = fminf(S(HEM_UI_SK_TIP_CARD_W), area.x + area.w - in - (c->rail.x +
                                                                                 c->rail.w + in));
        const float th2 = hem_sk_wrap(NULL, fnt, 0, 0, tw2 - S(HEM_UI_S3 * 2.0f), k_first_tip, 0) +
                          fnt->height + S(HEM_UI_SK_BTN + HEM_UI_S3 * 3.0f);
        c->first = nk_rect(c->rail.x + c->rail.w + S(HEM_UI_S3), c->rail.y, tw2, th2);
    }
}


/* The pointer is on something drawn over the view. */
static int on_chrome(const App *app, const Chrome *c, float x, float y) {
    return inside(c->bar, x, y) || inside(c->rail, x, y) || inside(c->legend, x, y) ||
           (c->has_card && inside(c->card, x, y)) || (c->has_menu && inside(c->menu, x, y)) ||
           app->design.help || inside(c->value, x, y) || inside(c->first, x, y);
}

static void tip(Chrome *c, struct nk_rect r, const char *title, const char *key, const char *help) {
    c->tip = 1;
    c->tip_anchor = r;
    c->tip_title = title;
    c->tip_key = key;
    snprintf(c->tip_help, sizeof c->tip_help, "%s", help);
}

static void bar_sep(App *app, struct nk_command_buffer *cv, float x, struct nk_rect bar, int vert) {
    const float in = S(HEM_UI_SK_SEP_INSET);
    if (vert) {
        hem_vec_stroke_line(cv, bar.x + in, x, bar.x + bar.w - in, x, S(HEM_UI_SK_STROKE_GRID),
                            hem_nk(HEM_COL_TITLE, HEM_A_SK_SEP));
    } else {
        hem_vec_stroke_line(cv, x, bar.y + in, x, bar.y + bar.h - in, S(HEM_UI_SK_STROKE_GRID),
                            hem_nk(HEM_COL_TITLE, HEM_A_SK_SEP));
    }
}

static const char *undo_key(void) {
#ifdef __APPLE__
    return "Cmd+Z";
#else
    return "Ctrl+Z";
#endif
}

static const char *redo_key(void) {
#ifdef __APPLE__
    return "Shift+Cmd+Z";
#else
    return "Ctrl+Shift+Z";
#endif
}

/* A constraint button (the bar, or the Constrain menu): 1 when used. */
static int con_button(App *app, Chrome *c, struct nk_rect r, int kind) {
    const int fits = hem_design_con_fits(app, kind);
    char desc[200];
    snprintf(desc, sizeof desc, "%s %s", k_con_help[kind], fits ? "" : k_con_needs[kind]);
    int hv = 0;
    const int used =
        hem_sk_button(app->w->nk, r, hem_sk_con_icon(kind), NULL, hem_design_con_title(kind), desc,
                      fits ? 0u : (unsigned)HEM_SKB_DISABLED, app->w->scale, &hv);
    if (hv) {
        tip(c, r, hem_design_con_title(kind), hem_design_con_key(kind),
            fits ? k_con_help[kind] : k_con_needs[kind]);
    }
    return used;
}

static void menu_open(App *app, int which) {
    HemDesignUi *d = &app->design;
    d->menu = d->menu == which ? HEM_SKM_NONE : which;
}

/* The rows of the menus over the view: what each does when chosen. */
enum {
    MA_CON = 0,       /* a constraint on the picks (arg: HemSkCon) */
    MA_DIM,           /* Dimension */
    MA_EDIT,          /* an editing tool (arg: its index) */
    MA_EDIT_HERE,     /* trim, extend or split the picked curve where the menu opened */
    MA_UNDO,
    MA_REDO,
    MA_CONSTRUCTION,  /* the picks become construction geometry, or normal again */
    MA_DELETE,        /* the picks, or the picked constraint */
    MA_VALUE,         /* the picked dimension's value, edited in place */
    MA_FIT,
    MA_GRID,
    MA_HELP,
    MA_SEP            /* a separator */
};

typedef struct MenuItem {
    int act, arg, disabled;
    HemSkIcon icon;
    const char *label, *key, *help;
} MenuItem;

static int add_item(MenuItem *m, int n, int act, int arg, HemSkIcon icon, const char *label,
                    const char *key, const char *help, int disabled) {
    if (n < 24) {
        m[n].act = act;
        m[n].arg = arg;
        m[n].icon = icon;
        m[n].label = label;
        m[n].key = key ? key : "";
        m[n].help = help ? help : "";
        m[n].disabled = disabled;
        ++n;
    }
    return n;
}

/* The picked entity is a curve of this kind (the only one picked), else -1. */
static int one_curve_kind(const App *app, const Frame *f) {
    const HemDesignUi *d = &app->design;
    const int e = d->n_picks == 1 ? hem_design_index(f->ents, d->picks[0]) : -1;
    return e >= 0 && e < f->s.n_ent && f->s.ent[e].kind != HEM_SK_POINT ? (int)f->s.ent[e].kind
                                                                         : -1;
}

/* The rows of the menu open now. */
static int build_menu(App *app, const Frame *f, const cJSON *doc, MenuItem *m) {
    HemDesignUi *d = &app->design;
    int n = 0;
    if (d->menu == HEM_SKM_EDIT) {
        for (int i = 0; i < N_EDITS; ++i) {
            const int fits = edit_fits(app, i, doc);
            n = add_item(m, n, MA_EDIT, i, k_edits[i].icon, k_edits[i].title, k_edits[i].key,
                         k_edits[i].tool >= 0 ? k_tools[k_edits[i].tool].help
                         : fits               ? k_edits[i].help
                                              : k_edits[i].needs,
                         !fits);
        }
    } else if (d->menu == HEM_SKM_CONSTRAIN) {
        for (int i = 0; i < 8; ++i) {
            const int k = k_bar_cons[i], fits = hem_design_con_fits(app, k);
            n = add_item(m, n, MA_CON, k, hem_sk_con_icon(k), hem_design_con_title(k),
                         hem_design_con_key(k), fits ? k_con_help[k] : k_con_needs[k], !fits);
        }
        n = add_item(m, n, MA_DIM, 0, HEM_SKI_DIMENSION, "Dimension", "D",
                     k_tools[HEM_SKT_DIMENSION].help, 0);
    } else if (d->menu == HEM_SKM_MORE) {
        n = add_item(m, n, MA_UNDO, 0, HEM_SKI_UNDO, "Undo", undo_key(), "", 0);
        n = add_item(m, n, MA_REDO, 0, HEM_SKI_REDO, "Redo", redo_key(), "", 0);
    } else if (d->menu == HEM_SKM_CONTEXT) {
        if (d->n_picks > 0) {
            /* what fits the picks: the constraints, Dimension, the editing tools, then
             * construction and Delete */
            int shown = 0;
            for (int k = 0; k <= HEM_SKC_FIX && shown < 5; ++k) {
                if (hem_design_con_fits(app, k)) {
                    n = add_item(m, n, MA_CON, k, hem_sk_con_icon(k), hem_design_con_title(k),
                                 hem_design_con_key(k), k_con_help[k], 0);
                    ++shown;
                }
            }
            n = add_item(m, n, MA_DIM, 0, HEM_SKI_DIMENSION, "Dimension", "D",
                         "The dimension that fits the selection; then type its value.", 0);
            n = add_item(m, n, MA_SEP, 0, HEM_SKI_NONE, "", "", "", 0);
            int construction = 1;
            for (int i = 0; i < d->n_picks; ++i) {
                const int e = hem_design_index(f->ents, d->picks[i]);
                construction &= e >= 0 && e < f->s.n_ent && f->s.ent[e].construction;
            }
            n = add_item(m, n, MA_CONSTRUCTION, 0, HEM_SKI_CONSTRUCTION,
                         construction ? "Make normal geometry" : "Make construction", "X",
                         "Construction geometry is dashed: constraints use it, features do not.",
                         0);
            const int kind = one_curve_kind(app, f);
            for (int i = 0; i < N_EDITS; ++i) {
                const int t = k_edits[i].tool;
                if (t >= 0) {
                    const int ok = kind >= 0 && (t != HEM_SKT_EXTEND || kind == HEM_SK_LINE ||
                                                 kind == HEM_SK_ARC);
                    if (ok && (t != HEM_SKT_SPLIT || kind != HEM_SK_CIRCLE)) {
                        n = add_item(m, n, MA_EDIT_HERE, i, k_edits[i].icon, k_edits[i].title,
                                     k_edits[i].key, "Where the menu was opened.", 0);
                    }
                } else if (edit_fits(app, i, doc)) {
                    n = add_item(m, n, MA_EDIT, i, k_edits[i].icon, k_edits[i].title,
                                 k_edits[i].key, k_edits[i].help, 0);
                }
            }
            n = add_item(m, n, MA_SEP, 0, HEM_SKI_NONE, "", "", "", 0);
            n = add_item(m, n, MA_DELETE, 0, HEM_SKI_DELETE, "Delete", "Delete",
                         "Remove the selection and what depends on it.", 0);
        } else if (d->constraint[0]) {
            const int ci = con_index(f, d->constraint);
            if (ci >= 0 && hem_design_con_is_dimension(f->s.con[ci].kind)) {
                n = add_item(m, n, MA_VALUE, 0, HEM_SKI_DIMENSION, "Change value", "",
                             "Type a value or an expression; Enter sets it.", 0);
            }
            n = add_item(m, n, MA_DELETE, 0, HEM_SKI_DELETE, "Delete constraint", "Delete",
                         "Remove this constraint.", 0);
        } else {
            n = add_item(m, n, MA_FIT, 0, HEM_SKI_SELECT, "Zoom to fit", "F", "", 0);
            n = add_item(m, n, MA_GRID, 0, HEM_SKI_PATTERN, d->grid_off ? "Show grid" : "Hide grid",
                         "G", "", 0);
            n = add_item(m, n, MA_SEP, 0, HEM_SKI_NONE, "", "", "", 0);
            n = add_item(m, n, MA_UNDO, 0, HEM_SKI_UNDO, "Undo", undo_key(), "", 0);
            n = add_item(m, n, MA_REDO, 0, HEM_SKI_REDO, "Redo", redo_key(), "", 0);
            n = add_item(m, n, MA_HELP, 0, HEM_SKI_INFO, "Shortcuts", "?", "", 0);
        }
    }
    return n;
}

static void delete_picks(App *app);
static void construction_picks(App *app);

/* An editing tool on the picked curve at (u, v): trim, extend or split there. */
static void edit_here(App *app, int i, double u, double v) {
    HemDesignUi *d = &app->design;
    if (d->n_picks != 1) {
        return;
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "sketch", d->editing);
    cJSON_AddStringToObject(p, "entity", d->picks[0]);
    cJSON_AddItemToObject(p, "at", xy(u, v));
    if (hem_design_op(app, k_edits[i].op, p, NULL) == 0) {
        d->n_picks = 0;
    }
}

static void menu_do(App *app, Frame *f, const MenuItem *it, const cJSON *doc) {
    HemDesignUi *d = &app->design;
    d->menu = HEM_SKM_NONE;
    switch (it->act) {
    case MA_CON:
        (void)hem_design_constrain(app, it->arg);
        break;
    case MA_DIM:
        if (d->n_picks == 0 || dimension_picks(app, f) != 0) {
            hem_sketch_set_tool(app, HEM_SKT_DIMENSION);
        }
        break;
    case MA_EDIT:
        edit_choose(app, it->arg, doc);
        break;
    case MA_EDIT_HERE:
        edit_here(app, it->arg, d->menu_u, d->menu_v);
        break;
    case MA_UNDO:
        app->request_undo = 1;
        break;
    case MA_REDO:
        app->request_redo = 1;
        break;
    case MA_CONSTRUCTION:
        construction_picks(app);
        break;
    case MA_DELETE:
        delete_picks(app);
        break;
    case MA_VALUE:
        dim_edit(app, f, d->constraint, -1.0f, -1.0f);
        break;
    case MA_FIT:
        d->ppm = 0.0;
        break;
    case MA_GRID:
        d->grid_off = !d->grid_off;
        break;
    case MA_HELP:
        d->help = 1;
        break;
    default:
        break;
    }
}

/* The menu over the view: under `anchor` (a bar's button), or where the right button was
 * clicked. */
static void draw_menu(App *app, Frame *f, Chrome *c, struct nk_rect anchor) {
    HemDesignUi *d = &app->design;
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float row = S(HEM_UI_SK_MENU_ROW), pad = S(HEM_UI_S1 + HEM_UI_S1 * 0.5f);
    const float sep = S(HEM_UI_S2);
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    MenuItem m[24];
    const int n = build_menu(app, f, doc, m);
    float h = 2.0f * pad;
    for (int i = 0; i < n; ++i) {
        h += m[i].act == MA_SEP ? sep : row;
    }
    const float w = S(HEM_UI_SK_MENU_W);
    float x = anchor.x, y = anchor.y + anchor.h + S(HEM_UI_S1);
    if (d->menu == HEM_SKM_CONTEXT) {
        x = d->menu_x;
        y = d->menu_y;
        if (y + h > f->area.y + f->area.h) {
            y = fmaxf(f->area.y, y - h); /* no room below: it opens upwards */
        }
    }
    x = fmaxf(f->area.x, fminf(x, f->area.x + f->area.w - w - S(HEM_UI_S2)));
    c->menu = nk_rect(x, y, w, h);
    hem_ui_glass(cv, c->menu, hem_theme_radius(HEM_UI_R_MD) * app->w->scale, HEM_GLASS_SHADOW);
    char title[64];
    if (d->menu == HEM_SKM_CONTEXT && d->n_picks == 1) {
        const char *nm = sget(hem_design_find(f->ents, d->picks[0]), "name");
        snprintf(title, sizeof title, "%s", nm ? nm : "Selection");
    } else {
        snprintf(title, sizeof title, "%s",
                 d->menu == HEM_SKM_EDIT        ? "Edit"
                 : d->menu == HEM_SKM_CONSTRAIN ? "Constrain"
                 : d->menu == HEM_SKM_MORE      ? "More"
                 : d->n_picks > 0               ? "Selection"
                                                : "Sketch");
    }
    hem_a11y_ui_open(ctx, HEM_A11Y_MENU, title, c->menu);
    float yy = y + pad;
    int chosen = -1;
    for (int i = 0; i < n; ++i) {
        if (m[i].act == MA_SEP) {
            hem_vec_stroke_line(cv, x + pad, yy + 0.5f * sep, x + w - pad, yy + 0.5f * sep,
                                S(HEM_UI_SK_STROKE_GRID), hem_nk(HEM_COL_TITLE, HEM_A_SK_SEP));
            yy += sep;
            continue;
        }
        const struct nk_rect r = nk_rect(x + pad, yy, w - 2.0f * pad, row);
        if (hem_sk_menu_row(ctx, r, m[i].icon, m[i].label, m[i].key, m[i].disabled,
                            app->w->scale)) {
            chosen = i;
        }
        if (m[i].help[0] && nk_input_is_mouse_hovering_rect(&ctx->input, r)) {
            tip(c, r, m[i].label, m[i].key, m[i].help);
        }
        yy += row;
    }
    hem_a11y_ui_close();
    if (chosen >= 0) {
        menu_do(app, f, &m[chosen], doc);
    }
    cJSON_Delete(doc);
    /* a press elsewhere closes it */
    const struct nk_input *in = &ctx->input;
    if (d->menu != HEM_SKM_NONE &&
        (nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT) ||
         nk_input_is_mouse_pressed(in, NK_BUTTON_RIGHT)) &&
        !inside(c->menu, in->mouse.pos.x, in->mouse.pos.y) &&
        !inside(anchor, in->mouse.pos.x, in->mouse.pos.y)) {
        d->menu = HEM_SKM_NONE;
    }
}

/* The bar along the top: constrain, Edit, undo and redo, Finish sketch. */
static void draw_bar(App *app, Frame *f, Chrome *c) {
    HemDesignUi *d = &app->design;
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float sc = app->w->scale, btn = S(HEM_UI_SK_BTN), pad = S(HEM_UI_SK_BAR_PAD);
    const struct nk_user_font *fnt = ctx->style.font;
    hem_ui_glass(cv, c->bar, hem_theme_radius(HEM_UI_R_MD) * sc, HEM_GLASS_SHADOW);
    hem_a11y_ui_open(ctx, HEM_A11Y_PANE, "Constrain and edit", c->bar);
    float x = c->bar.x + pad;
    const float y = c->bar.y + pad;
    struct nk_rect menu_anchor = nk_rect(0, 0, 0, 0);
    int hv = 0;
    if (c->collapse >= 1) {
        const float w = hem_sk_button_w(fnt, "Constrain", sc);
        const struct nk_rect r = nk_rect(x, y, w, btn);
        if (hem_sk_button(ctx, r, HEM_SKI_CHEVRON, "Constrain", "Constrain",
                          "The constraints that fit the selection, and Dimension",
                          HEM_SKB_MENU | (d->menu == HEM_SKM_CONSTRAIN ? HEM_SKB_ON : 0u), sc,
                          &hv)) {
            menu_open(app, HEM_SKM_CONSTRAIN);
        }
        if (d->menu == HEM_SKM_CONSTRAIN) {
            menu_anchor = r;
        }
        x += w;
        /* Dimension stays on the bar: it needs no selection */
    } else {
        for (int i = 0; i < 8; ++i) {
            if (con_button(app, c, nk_rect(x, y, btn, btn), k_bar_cons[i])) {
                (void)hem_design_constrain(app, k_bar_cons[i]);
            }
            x += btn;
        }
    }
    {
        const struct nk_rect r = nk_rect(x, y, btn, btn);
        const int on = d->draw_tool == HEM_SKT_DIMENSION;
        if (hem_sk_button(ctx, r, HEM_SKI_DIMENSION, NULL, "Dimension",
                          "Dimension the selection, or click geometry to dimension it",
                          on ? (unsigned)HEM_SKB_ON : 0u, sc, &hv)) {
            if (d->n_picks == 0 || dimension_picks(app, f) != 0) {
                hem_sketch_set_tool(app, on ? HEM_SKT_SELECT : HEM_SKT_DIMENSION);
            }
        }
        if (hv) {
            tip(c, r, "Dimension", "D", k_tools[HEM_SKT_DIMENSION].help);
        }
        x += btn;
    }
    bar_sep(app, cv, x + pad, c->bar, 0);
    x += 2.0f * pad + 1.0f;
    {
        const float w = hem_sk_button_w(fnt, "Edit", sc);
        const struct nk_rect r = nk_rect(x, y, w, btn);
        if (hem_sk_button(ctx, r, HEM_SKI_CHEVRON, "Edit", "Edit",
                          "Trim, extend, split, offset, mirror, fillet, chamfer, pattern",
                          HEM_SKB_MENU | (d->menu == HEM_SKM_EDIT ? HEM_SKB_ON : 0u), sc, &hv)) {
            menu_open(app, HEM_SKM_EDIT);
        }
        if (d->menu == HEM_SKM_EDIT) {
            menu_anchor = r;
        }
        x += w;
    }
    bar_sep(app, cv, x + pad, c->bar, 0);
    x += 2.0f * pad + 1.0f;
    if (c->collapse >= 2) {
        const struct nk_rect r = nk_rect(x, y, btn, btn);
        if (hem_sk_button(ctx, r, HEM_SKI_MORE, NULL, "More", "Undo and redo",
                          HEM_SKB_MENU | (d->menu == HEM_SKM_MORE ? HEM_SKB_ON : 0u), sc, &hv)) {
            menu_open(app, HEM_SKM_MORE);
        }
        if (hv) {
            tip(c, r, "More", "", "Undo and redo.");
        }
        if (d->menu == HEM_SKM_MORE) {
            menu_anchor = r;
        }
        x += btn;
    } else {
        for (int i = 0; i < 2; ++i) {
            const struct nk_rect r = nk_rect(x, y, btn, btn);
            if (hem_sk_button(ctx, r, i == 0 ? HEM_SKI_UNDO : HEM_SKI_REDO, NULL,
                              i == 0 ? "Undo" : "Redo",
                              i == 0 ? "Take back the last change" : "Do it again", 0u, sc, &hv)) {
                *(i == 0 ? &app->request_undo : &app->request_redo) = 1;
            }
            if (hv) {
                tip(c, r, i == 0 ? "Undo" : "Redo", i == 0 ? undo_key() : redo_key(),
                    i == 0 ? "Take back the last change." : "Do the change again.");
            }
            x += btn;
        }
    }
    bar_sep(app, cv, x + pad, c->bar, 0);
    x += 2.0f * pad + 1.0f;
    {
        const char *label = c->collapse >= 3 ? NULL : "Finish sketch";
        const float w = c->collapse >= 3 ? btn : hem_sk_button_w(fnt, label, sc);
        const struct nk_rect r = nk_rect(x, y, w, btn);
        if (hem_sk_button(ctx, r, HEM_SKI_CHECK, label, "Finish sketch",
                          "Close the sketch and go back to the view before", HEM_SKB_ON, sc, &hv)) {
            hem_sketch_finish(app);
        }
        if (hv) {
            tip(c, r, "Finish sketch", "Esc", "Close the sketch and go back to the view before.");
        }
    }
    hem_a11y_ui_close();
    if (d->menu != HEM_SKM_NONE && menu_anchor.w > 0.0f && hem_sketch_editing(app)) {
        draw_menu(app, f, c, menu_anchor);
    }
}

/* The rail down the left: the drawing tools and construction geometry. */
static void draw_rail(App *app, Chrome *c) {
    HemDesignUi *d = &app->design;
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float sc = app->w->scale, btn = S(HEM_UI_SK_BTN), pad = S(HEM_UI_SK_BAR_PAD);
    hem_ui_glass(cv, c->rail, hem_theme_radius(HEM_UI_R_MD) * sc, HEM_GLASS_SHADOW);
    hem_a11y_ui_open(ctx, HEM_A11Y_PANE, "Draw", c->rail);
    const int rows = c->rail_cols == 1 ? 11 : 6;
    int hv = 0;
    for (int i = 0; i < 11; ++i) {
        const int col = i / rows, rw = i % rows;
        float y = c->rail.y + pad + (float)rw * btn;
        if (i >= 9 && c->rail_cols == 1) {
            y += 2.0f * pad + 1.0f;
        }
        if (i == 9 && c->rail_cols == 1) {
            bar_sep(app, cv, y - pad - 1.0f, c->rail, 1);
        }
        const struct nk_rect r = nk_rect(c->rail.x + pad + (float)col * btn, y, btn, btn);
        if (i < 9) {
            const int t = k_rail[i];
            char name[64];
            snprintf(name, sizeof name, "%s%s%s%s", k_tools[t].name, k_tools[t].key[0] ? " (" : "",
                     k_tools[t].key, k_tools[t].key[0] ? ")" : "");
            if (hem_sk_button(ctx, r, k_tools[t].icon, NULL, name, k_tools[t].help,
                              d->draw_tool == t ? (unsigned)HEM_SKB_ON : 0u, sc, &hv)) {
                hem_sketch_set_tool(app, t);
            }
            if (hv) {
                tip(c, r, k_tools[t].name, k_tools[t].key, k_tools[t].help);
            }
        } else if (i == 10) {
            if (hem_sk_button(ctx, r, HEM_SKI_GRID, NULL, "Grid (G)",
                              "Show or hide the grid; snapping to it stays",
                              HEM_SKB_TOGGLE | (d->grid_off ? 0u : HEM_SKB_ON), sc, &hv)) {
                d->grid_off = !d->grid_off;
            }
            if (hv) {
                tip(c, r, d->grid_off ? "Grid: hidden" : "Grid", "G",
                    "Show or hide the grid. Snapping to it stays.");
            }
        } else {
            if (hem_sk_button(ctx, r, HEM_SKI_CONSTRUCTION, NULL, "Construction geometry (X)",
                              "New geometry, or the selection, becomes construction geometry: "
                              "used by constraints, not by features",
                              HEM_SKB_TOGGLE | (d->construction ? HEM_SKB_ON : 0u), sc, &hv)) {
                (void)hem_sketch_view_key(app, 'X', 0);
            }
            if (hv) {
                tip(c, r, d->construction ? "Construction geometry: on" : "Construction geometry",
                    "X",
                    "New geometry is dashed construction geometry, used by constraints but not "
                    "by features. With geometry selected, it switches that.");
            }
        }
    }
    hem_a11y_ui_close();
}

/* The hint line: the tool, the step, the keys that help now. */
static void draw_hint(App *app, Chrome *c) {
    HemDesignUi *d = &app->design;
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *sf = hem_theme_font_small() ? hem_theme_font_small() : f;
    const float sc = app->w->scale, gap = S(HEM_UI_S3), pad = S(HEM_UI_S4);
    Hint h;
    make_hint(app, &h);
    /* as many key hints as there is room for: never a cut label */
    int nk = h.n_keys;
    float w = 0.0f;
    for (;; --nk) {
        w = 2.0f * pad + text_w(f, h.title) + gap + text_w(f, h.step);
        for (int i = 0; i < nk; ++i) {
            w += (i == 0 ? 2.0f * gap + 1.0f : gap) + hem_sk_kbd(NULL, sf, 0, 0, h.keys[i][0], sc) +
                 S(HEM_UI_S1 + HEM_UI_S1 * 0.5f) + text_w(f, h.keys[i][1]);
        }
        if (nk == 0 || w <= c->hint.w) {
            break;
        }
    }
    /* still too wide: the tool's name goes, then the step is all there is */
    if (w > c->hint.w) {
        w = fminf(w - text_w(f, h.title) - gap, c->hint.w);
    }
    const struct nk_rect r = nk_rect(c->hint.x + 0.5f * (c->hint.w - w), c->hint.y, w, c->hint.h);
    c->hint = r;
    hem_ui_glass(cv, r, hem_theme_radius(HEM_UI_R_MD) * sc, HEM_GLASS_SHADOW);
    char all[200];
    snprintf(all, sizeof all, "%s: %s", h.title, h.step);
    float x = r.x + pad;
    const float cy = r.y + 0.5f * r.h;
    if (text_w(f, h.title) + gap + text_w(f, h.step) + 2.0f * pad <= r.w) {
        nk_draw_text(cv, nk_rect(x, cy - 0.5f * f->height, text_w(f, h.title) + 1.0f, f->height),
                     h.title, (int)strlen(h.title), f, hem_nk(HEM_COL_NONE, 0),
                     hem_nk(HEM_COL_TITLE, 255));
        x += text_w(f, h.title) + gap;
    }
    nk_draw_text(cv, nk_rect(x, cy - 0.5f * f->height, text_w(f, h.step) + 1.0f, f->height), h.step,
                 (int)strlen(h.step), f, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TEXT, 255));
    x += text_w(f, h.step);
    for (int i = 0; i < nk; ++i) {
        if (i == 0) {
            x += gap;
            hem_vec_stroke_line(cv, x, cy - S(HEM_UI_S5 * 0.5f), x, cy + S(HEM_UI_S5 * 0.5f),
                                S(HEM_UI_SK_STROKE_GRID), hem_nk(HEM_COL_TITLE, HEM_A_SK_SEP));
            x += 1.0f;
        }
        x += gap;
        x += hem_sk_kbd(cv, sf, x, cy, h.keys[i][0], sc) + S(HEM_UI_S1 + HEM_UI_S1 * 0.5f);
        nk_draw_text(cv,
                     nk_rect(x, cy - 0.5f * f->height, text_w(f, h.keys[i][1]) + 1.0f, f->height),
                     h.keys[i][1], (int)strlen(h.keys[i][1]), f, hem_nk(HEM_COL_NONE, 0),
                     hem_nk(HEM_COL_TEXT, 255));
        x += text_w(f, h.keys[i][1]);
    }
    /* for agents and screen readers: the whole hint, every key in it */
    int len = snprintf(d->hint, sizeof d->hint, "%s", all);
    for (int i = 0; i < h.n_keys && len > 0 && len < (int)sizeof d->hint; ++i) {
        len += snprintf(d->hint + len, sizeof d->hint - (size_t)len, "%s%s %s",
                        i == 0 ? " \xc2\xb7 " : ", ", h.keys[i][0], h.keys[i][1]);
    }
    HemA11yNode *n = hem_a11y_ui_add(ctx, HEM_A11Y_STATUS, d->hint, r);
    if (n) {
        n->live = HEM_A11Y_LIVE_POLITE;
    }
}

/* The sketch-state legend, with how many degrees of freedom are left. */
static void draw_legend(App *app, const Frame *f, Chrome *c) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *fnt = ctx->style.font;
    const float sc = app->w->scale, pad = S(HEM_UI_S3);
    const float lh = fnt->height * HEM_UI_SK_LEADING;
    const struct nk_rect r = c->legend;
    hem_ui_glass(cv, r, hem_theme_radius(HEM_UI_R_MD) * sc, HEM_GLASS_SHADOW);
    float x = r.x + pad, y = r.y + pad;
    nk_draw_text(cv, nk_rect(x, y, r.w - 2.0f * pad, fnt->height), "Sketch state", 12, fnt,
                 hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
    static const char *const names[3] = {"Under-defined", "Fully defined", "Conflict"};
    static const unsigned cols[3] = {HEM_COL_SK_UNDER, HEM_COL_SK_DEFINED, HEM_COL_SK_CONFLICT};
    const float sw = S(HEM_UI_SK_SWATCH_W);
    for (int i = 0; i < 3; ++i) {
        y += lh;
        const float cy = y + 0.5f * fnt->height;
        if (i == 2) { /* dashed, as the view draws it */
            const float q[4] = {x, cy, x + sw, cy};
            dashed(app, cv, q, 2, S(HEM_UI_SK_SWATCH_H), hem_nk(cols[i], 255),
                   nk_rect(x - 1.0f, cy - sw, sw + 2.0f, 2.0f * sw));
        } else {
            hem_vec_stroke_line(cv, x, cy, x + sw, cy, S(HEM_UI_SK_SWATCH_H), hem_nk(cols[i], 255));
        }
        nk_draw_text(cv, nk_rect(x + sw + S(HEM_UI_S2), y, r.w, fnt->height), names[i],
                     (int)strlen(names[i]), fnt, hem_nk(HEM_COL_NONE, 0),
                     hem_nk(HEM_COL_TEXT, 255));
    }
    y += lh + S(HEM_UI_S1);
    hem_vec_stroke_line(cv, x, y, r.x + r.w - pad, y, S(HEM_UI_SK_STROKE_GRID),
                        hem_nk(HEM_COL_TITLE, HEM_A_SK_SEP));
    y += S(HEM_UI_S2);
    const char *st = sget(f->solve, "status");
    const cJSON *dof = cJSON_GetObjectItemCaseSensitive(f->solve, "dof");
    const int nconf = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(f->solve, "conflicting"));
    char line[96];
    if (st && strcmp(st, "well") == 0) {
        snprintf(line, sizeof line, "Fully defined");
    } else if (st && strcmp(st, "under") == 0) {
        snprintf(line, sizeof line, "%d left to define", cJSON_IsNumber(dof) ? dof->valueint : 0);
    } else if (nconf > 0) {
        snprintf(line, sizeof line, "%d constraints clash", nconf);
    } else if (st && strcmp(st, "over_redundant") == 0) {
        snprintf(line, sizeof line, "A constraint repeats");
    } else {
        snprintf(line, sizeof line, "Not solved");
    }
    nk_draw_text(cv, nk_rect(x, y, r.w - 2.0f * pad, fnt->height), line, (int)strlen(line), fnt,
                 hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
    char all[160];
    snprintf(all, sizeof all, "Sketch state: %s", line);
    hem_a11y_ui_add(ctx, HEM_A11Y_STATUS, all, r);
}

/* A constraint in a few words: "Length 30 mm · D1", "Vertical · L2". */
static void con_words(const Frame *f, int ci, char *buf, size_t size) {
    const cJSON *k = cJSON_GetArrayItem(f->cons, ci);
    const HemSkConstraint *c = &f->s.con[ci];
    const char *name = sget(k, "name") ? sget(k, "name") : "";
    if (hem_design_con_is_dimension(c->kind)) {
        char v[64];
        const char *expr = sget(k, "value");
        if (expr) {
            snprintf(v, sizeof v, "%s", expr);
        } else {
            hem_design_format(c->value, hem_design_con_qty(c->kind), v, sizeof v);
        }
        snprintf(buf, size, "%s %s \xc2\xb7 %s", hem_design_con_title(c->kind), v, name);
    } else {
        const char *on = c->a >= 0 ? sget(cJSON_GetArrayItem(f->ents, c->a), "name") : NULL;
        snprintf(buf, size, "%s \xc2\xb7 %s", hem_design_con_title(c->kind), on ? on : name);
    }
}

/* The conflict card: the constraints that cannot all hold, each with Remove. */
static void draw_card(App *app, const Frame *f, Chrome *c) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *fnt = ctx->style.font;
    const struct nk_user_font *sf = hem_theme_font_small() ? hem_theme_font_small() : fnt;
    const float sc = app->w->scale, pad = S(HEM_UI_S3);
    const cJSON *conf = cJSON_GetObjectItemCaseSensitive(f->solve, "conflicting");
    const int n = cJSON_GetArraySize(conf);
    const struct nk_rect r = c->card;
    hem_ui_glass(cv, r, hem_theme_radius(HEM_UI_R_MD) * sc, HEM_GLASS_SHADOW);
    nk_stroke_rect(cv, r, hem_theme_radius(HEM_UI_R_MD) * sc, S(HEM_UI_SK_STROKE_GRID),
                   hem_nk(HEM_COL_SK_CONFLICT, 255));
    char title[96];
    if (n == 2) {
        snprintf(title, sizeof title, "These two can\xe2\x80\x99t both hold");
    } else {
        snprintf(title, sizeof title, "These %d can\xe2\x80\x99t all hold", n);
    }
    hem_a11y_ui_open(ctx, HEM_A11Y_DIALOG, "Constraints clash", r);
    const float isz = S(HEM_UI_SK_BADGE_ICON);
    float y = r.y + pad;
    hem_sk_icon(cv, HEM_SKI_WARN, r.x + pad + 0.5f * isz, y + 0.5f * fnt->height, isz,
                hem_nk(HEM_COL_SK_CONFLICT, 255), sc);
    nk_draw_text(cv, nk_rect(r.x + pad + isz + S(HEM_UI_S2), y, r.w, fnt->height), title,
                 (int)strlen(title), fnt, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
    hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, title, nk_rect(r.x, y, r.w, fnt->height));
    y += fnt->height * HEM_UI_SK_LEADING;
    static const char body[] = "The sketch has no shape that keeps them all. Remove one:";
    y += hem_sk_wrap(cv, sf, r.x + pad, y, r.w - 2.0f * pad, body, HEM_COL_TEXT) + S(HEM_UI_S2);
    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, body, nk_rect(r.x, y, r.w, sf->height));
    int i = 0;
    const cJSON *x;
    cJSON_ArrayForEach(x, conf) {
        if (i++ >= 5 || !cJSON_IsString(x)) {
            break;
        }
        const int ci = con_index(f, x->valuestring);
        if (ci < 0) {
            continue;
        }
        char words[160], name[200];
        con_words(f, ci, words, sizeof words);
        snprintf(name, sizeof name, "Remove %s", words);
        const struct nk_rect b = nk_rect(r.x + pad, y, r.w - 2.0f * pad, S(HEM_UI_SK_CARD_ROW));
        const int hv = nk_input_is_mouse_hovering_rect(&ctx->input, b);
        const float rr = hem_theme_radius(HEM_UI_R_SM) * sc;
        nk_fill_rect(cv, b, rr, hem_nk(hv ? HEM_COL_HOVER : HEM_COL_RAISED, 255));
        nk_stroke_rect(
            cv, b, rr, S(HEM_UI_SK_STROKE_GRID),
            hem_nk(i == 1 ? HEM_COL_SK_CONFLICT : HEM_COL_TEXT, i == 1 ? 255 : HEM_A_SK_EDGE));
        const struct nk_user_font *mf = hem_theme_font_mono() ? hem_theme_font_mono() : fnt;
        const float rw = text_w(sf, "Remove");
        char shown[160];
        snprintf(shown, sizeof shown, "%s", words);
        hem_ui_fit_text(mf, shown, sizeof shown, b.w - rw - 3.0f * pad);
        nk_draw_text(cv, nk_rect(b.x + pad, b.y + 0.5f * (b.h - mf->height), b.w, mf->height),
                     shown, (int)strlen(shown), mf, hem_nk(HEM_COL_NONE, 0),
                     hem_nk(HEM_COL_TITLE, 255));
        nk_draw_text(
            cv,
            nk_rect(b.x + b.w - pad - rw, b.y + 0.5f * (b.h - sf->height), rw + 1.0f, sf->height),
            "Remove", 6, sf, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TEXT, 255));
        int chosen = hv && hem_ui_clicked(ctx, b);
        chosen |= hem_ui_focus_widget(ctx, b, rr, sc);
        HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_BUTTON, name, b);
        if (ak) {
            ak->actions |= HEM_A11Y_ACT_CLICK;
            chosen |= hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
        }
        if (chosen) {
            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "sketch", app->design.editing);
            cJSON_AddStringToObject(p, "constraint", x->valuestring);
            (void)hem_design_op(app, "sketch.remove_constraint", p, NULL);
        }
        y += b.h + S(HEM_UI_S2);
    }
    char foot[96];
    snprintf(foot, sizeof foot, "Or press %s to undo the last change.", undo_key());
    nk_draw_text(cv, nk_rect(r.x + pad, y, r.w - 2.0f * pad, sf->height), foot, (int)strlen(foot),
                 sf, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TEXT, 255));
    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, foot, nk_rect(r.x, y, r.w, sf->height));
    hem_a11y_ui_close();
}

/* A typed-value field: its name and what is typed (or the live value, dimmer), ringed when it
 * has the keys. A text field for screen readers and agents: setting its value types it. */
static void value_field(App *app, struct nk_rect r, const char *label, const char *typed,
                        const char *live, int active, int field) {
    HemDesignUi *d = &app->design;
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *sf =
        hem_theme_font_small() ? hem_theme_font_small() : ctx->style.font;
    const struct nk_user_font *mf = hem_theme_font_mono() ? hem_theme_font_mono() : ctx->style.font;
    const float rr = hem_theme_radius(HEM_UI_R_SM) * app->w->scale, pad = S(HEM_UI_S2);
    nk_fill_rect(cv, r, rr, hem_nk(HEM_COL_RAISED, 255));
    nk_stroke_rect(cv, r, rr, S(active ? HEM_UI_SK_STROKE : HEM_UI_SK_STROKE_GRID),
                   active ? hem_nk(HEM_COL_SK_UNDER, 255) : hem_nk(HEM_COL_TEXT, HEM_A_SK_EDGE));
    const float lw = text_w(sf, label);
    nk_draw_text(cv, nk_rect(r.x + pad, r.y + 0.5f * (r.h - sf->height), lw + 1.0f, sf->height),
                 label, (int)strlen(label), sf, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TEXT, 255));
    char shown[80];
    snprintf(shown, sizeof shown, "%s%s", typed[0] ? typed : live, active && typed[0] ? "|" : "");
    const float vx = r.x + 2.0f * pad + lw;
    hem_ui_fit_text(mf, shown, sizeof shown, r.x + r.w - pad - vx);
    nk_draw_text(cv, nk_rect(vx, r.y + 0.5f * (r.h - mf->height), r.x + r.w - vx, mf->height),
                 shown, (int)strlen(shown), mf, hem_nk(HEM_COL_NONE, 0),
                 hem_nk(typed[0] ? HEM_COL_TITLE : HEM_COL_TEXT, 255));
    HemA11yNode *n = hem_a11y_ui_add(ctx, HEM_A11Y_TEXT_INPUT, label, r);
    if (n) {
        snprintf(n->value, sizeof n->value, "%s", typed[0] ? typed : live);
        n->actions |= HEM_A11Y_ACT_SET_VALUE;
        HemA11yAction a;
        if (hem_a11y_ui_take(n, HEM_A11Y_ACT_SET_VALUE, &a)) {
            if (d->entry == HEM_SKE_NONE) {
                d->entry = HEM_SKE_DRAW;
            }
            snprintf(d->entry_text[field], sizeof d->entry_text[field], "%.63s", a.value);
            d->entry_field = field;
        }
    }
}

/* The shortcut sheet (the owner's Shortcuts mockup). */
static void draw_help(App *app, Chrome *c) {
    HemDesignUi *d = &app->design;
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *tf = hem_theme_font_title() ? hem_theme_font_title() : f;
    const struct nk_user_font *sf = hem_theme_font_small() ? hem_theme_font_small() : f;
    const float sc = app->w->scale, pad = S(HEM_UI_S6), row = S(HEM_UI_SK_HELP_ROW);
    const struct nk_rect r = c->help;
    hem_ui_glass(cv, r, hem_theme_radius(HEM_UI_R_LG) * sc, HEM_GLASS_SHADOW);
    hem_a11y_ui_open(ctx, HEM_A11Y_DIALOG, "Sketch shortcuts", r);
    nk_draw_text(cv, nk_rect(r.x + pad, r.y + pad, r.w, tf->height), "Sketch shortcuts", 16, tf,
                 hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
    hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, "Sketch shortcuts",
                    nk_rect(r.x + pad, r.y + pad, r.w, tf->height));
    const float cb = S(HEM_UI_SK_BTN);
    if (hem_sk_button(ctx, nk_rect(r.x + r.w - pad - cb, r.y + pad * 0.5f, cb, cb), HEM_SKI_CLOSE,
                      NULL, "Close", "Close the shortcut sheet", 0u, sc, NULL)) {
        d->help = 0;
    }
    static const char *const rows[2][12][2] = {
        {{"#Draw", NULL},
         {"Line", "L"},
         {"Polyline", "P"},
         {"Rectangle", "R"},
         {"Circle", "C"},
         {"Arc", "A"},
         {"Ellipse \xc2\xb7 Spline \xc2\xb7 Point", "E \xc2\xb7 S \xc2\xb7 ."},
         {"#Constrain and edit", NULL},
         {"Dimension", "D"},
         {"Trim", "T"},
         {"Offset", "O"},
         {"Mirror", "M"}},
        {{"#While drawing", NULL},
         {"Type an exact value", "0-9"},
         {"Next value (length, angle)", "Tab"},
         {"End the tool", "Esc"},
         {"Back to Select", "Esc Esc"},
         {"Close a polyline or spline", "Enter"},
         {"#Anywhere in the sketch", NULL},
         {"Zoom to fit", "F"},
         {"Delete the selection", "Delete"},
         {"Undo \xc2\xb7 Redo", NULL},
         {"This sheet", "?"},
         {NULL, NULL}}};
    const float colw = 0.5f * (r.w - 3.0f * pad);
    for (int col = 0; col < 2; ++col) {
        const float x = r.x + pad + (float)col * (colw + pad);
        float y = r.y + pad + tf->height + S(HEM_UI_S4);
        for (int i = 0; i < 12 && rows[col][i][0]; ++i) {
            const char *name = rows[col][i][0], *key = rows[col][i][1];
            char undo[48];
            if (!key && name[0] != '#') {
                snprintf(undo, sizeof undo, "%s \xc2\xb7 %s", undo_key(), redo_key());
                key = undo;
            }
            if (y + row > r.y + r.h - pad - sf->height) {
                break; /* a short window: the rest is in DESIGN.md and F1 */
            }
            if (name[0] == '#') {
                nk_draw_text(cv, nk_rect(x, y + row - sf->height - S(HEM_UI_S1), colw, sf->height),
                             name + 1, (int)strlen(name + 1), sf, hem_nk(HEM_COL_NONE, 0),
                             hem_nk(HEM_COL_TEXT, 255));
                hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, name + 1, nk_rect(x, y, colw, row));
            } else {
                nk_draw_text(cv, nk_rect(x, y + 0.5f * (row - f->height), colw, f->height), name,
                             (int)strlen(name), f, hem_nk(HEM_COL_NONE, 0),
                             hem_nk(HEM_COL_TITLE, 255));
                const float kw = hem_sk_kbd(NULL, sf, 0, 0, key, sc);
                hem_sk_kbd(cv, sf, x + colw - kw, y + 0.5f * row, key, sc);
                hem_vec_stroke_line(cv, x, y + row, x + colw, y + row, S(HEM_UI_SK_STROKE_GRID),
                                    hem_nk(HEM_COL_TITLE, HEM_A_SK_SEP));
                char all[160];
                snprintf(all, sizeof all, "%s: %s", name, key);
                hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, all, nk_rect(x, y, colw, row));
            }
            y += row;
        }
    }
    static const char foot[] = "These keys work only in the Sketch view. Elsewhere, "
                               "HEM\xe2\x80\x99s usual shortcuts apply.";
    nk_draw_text(cv, nk_rect(r.x + pad, r.y + r.h - pad - sf->height, r.w - 2.0f * pad, sf->height),
                 foot, (int)strlen(foot), sf, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TEXT, 255));
    hem_a11y_ui_close();
}

/* The first-use tip (shown once; Got it keeps it away, in the preferences). */
static void draw_first_tip(App *app, Chrome *c) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *tf = hem_theme_font_title() ? hem_theme_font_title() : f;
    const float sc = app->w->scale, pad = S(HEM_UI_S3);
    const struct nk_rect r = c->first;
    hem_ui_glass(cv, r, hem_theme_radius(HEM_UI_R_MD) * sc, HEM_GLASS_SHADOW);
    hem_a11y_ui_open(ctx, HEM_A11Y_DIALOG, "Sketching tip", r);
    float y = r.y + pad;
    nk_draw_text(cv, nk_rect(r.x + pad, y, r.w - 2.0f * pad, tf->height), "Sketching", 9, tf,
                 hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
    hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, "Sketching", nk_rect(r.x, y, r.w, tf->height));
    y += tf->height + S(HEM_UI_S1);
    const float th = hem_sk_wrap(cv, f, r.x + pad, y, r.w - 2.0f * pad, k_first_tip, HEM_COL_TEXT);
    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, k_first_tip, nk_rect(r.x, y, r.w, th));
    y += th + pad;
    const float bw = hem_sk_button_w(f, "Got it", sc);
    if (hem_sk_button(ctx, nk_rect(r.x + r.w - pad - bw, y, bw, S(HEM_UI_SK_BTN)), HEM_SKI_CHECK,
                      "Got it", "Got it", "Close the tip; it does not come back", 0u, sc, NULL)) {
        app->prefs.sketch_tip_done = 1;
        hem_prefs_save(&app->prefs);
    }
    hem_a11y_ui_close();
}

/* The fields an editing tool asks for, over the hint line. */
static void draw_value(App *app, Chrome *c) {
    HemDesignUi *d = &app->design;
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const int i = edit_index(d->entry_target);
    if (i < 0 || !k_edits[i].field[0]) {
        return;
    }
    const float sc = app->w->scale, pad = S(HEM_UI_S2);
    const struct nk_rect r = c->value;
    hem_ui_glass(cv, r, hem_theme_radius(HEM_UI_R_MD) * sc, HEM_GLASS_SHADOW);
    float x = r.x + S(HEM_UI_S3);
    nk_draw_text(cv, nk_rect(x, r.y + 0.5f * (r.h - f->height), r.w, f->height), k_edits[i].title,
                 (int)strlen(k_edits[i].title), f, hem_nk(HEM_COL_NONE, 0),
                 hem_nk(HEM_COL_TITLE, 255));
    x += text_w(f, "Chamfer") + S(HEM_UI_S3);
    for (int k = 0; k < 2 && k_edits[i].field[k]; ++k) {
        value_field(app, nk_rect(x, r.y + pad, S(HEM_UI_SK_FIELD_W), S(HEM_UI_SK_FIELD_H)),
                    k_edits[i].field[k], d->entry_text[k], k_edits[i].def[k], d->entry_field == k,
                    k);
        x += S(HEM_UI_SK_FIELD_W + HEM_UI_S3);
    }
}

/* The view (DESIGN.md "Sketcher"; the owner's Main and Conflict mockups). */
void hem_sketch_view_draw(App *app, struct nk_rect area) {
    struct nk_context *ctx = app->w->nk;
    HemDesignUi *d = &app->design;
    Frame f;
    if (d->editing[0] && frame_load(app, &f) != 0) {
        d->editing[0] = 0; /* the sketch is gone (deleted, or its creation undone) */
        hem_sketch_set_tool(app, HEM_SKT_SELECT);
    }
    if (!d->editing[0]) {
        empty_view(app, area);
        return;
    }
    /* the bars start under the view's tabs (the title row is covered by the sketch) */
    const HemRect tabs = hem_results_tabs_rect(app);
    const float top = fmaxf(area.y, tabs.y + tabs.h);
    f.area = area;
    Chrome ch;
    layout_chrome(app, &f, area, top, &ch);
    if (!(d->ppm > 0.0)) {
        /* fitted between the rail and the right edge, under the bar, over the hint line */
        const float x0 = ch.rail.x + ch.rail.w, y0 = ch.bar.y + ch.bar.h;
        fit(app, &f, nk_rect(x0, y0, area.x + area.w - x0, ch.hint.y - y0));
    }
    f.cx = d->cx;
    f.cy = d->cy;
    f.ppm = d->ppm;
    /* what the keys asked for on the last frame, now that the sketch is at hand */
    if (d->entry_commit && f.built) {
        d->entry_commit = 0;
        if (d->entry == HEM_SKE_DRAW) {
            draw_commit(app, &f);
        } else if (d->entry == HEM_SKE_DIM) {
            (void)dim_commit(app);
        } else if (d->entry == HEM_SKE_VALUE) {
            (void)edit_run(app, &f);
        }
        frame_free(&f);
        if (frame_load(app, &f) != 0) {
            d->editing[0] = 0;
            return;
        }
        f.area = area;
        f.cx = d->cx;
        f.cy = d->cy;
        f.ppm = d->ppm;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_rect old_clip = cv->clip;
    nk_fill_rect(cv, area, 0, hem_nk(HEM_COL_PLOT_WELL, 255));
    nk_push_scissor(cv, area);
    grid(app, &f, cv);
    if (f.built) {
        draw_geometry(app, &f, cv);
    }
    Chip chips[512];
    const int nchips = f.built ? draw_constraints(app, &f, cv, chips, 512) : 0;
    /* the pointer: the mouse, or the self test's scripted one */
    const struct nk_input *in = &ctx->input;
    const float mx = d->fake ? (float)d->fake_x : in->mouse.pos.x;
    const float my = d->fake ? (float)d->fake_y : in->mouse.pos.y;
    const int over = mx >= area.x && mx < area.x + area.w && my >= area.y && my < area.y + area.h &&
                     !app->w->menu_open && !app->sheet &&
                     (d->fake || !on_chrome(app, &ch, mx, my)) && d->menu == HEM_SKM_NONE;
    const int down = d->fake ? d->fake_down : nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    const int pressed = down && !d->pressed && over;
    const int released = !down && d->pressed;
    double u, v;
    to_plane(&f, mx, my, &u, &v);
    Snap sn;
    memset(&sn, 0, sizeof sn);
    if (f.built && over && draws(d->draw_tool)) {
        sn = snap_at(app, &f, u, v);
        if (sn.r.kind != HEM_SNAP_NONE) {
            u = sn.r.at[0];
            v = sn.r.at[1];
        }
    }
    if (over) {
        d->live_u = u;
        d->live_v = v;
    }
    /* the constraint under the pointer: named on a card, its curves lit */
    int hover_chip = -1;
    for (int i = 0; over && i < nchips; ++i) {
        if (inside(chips[i].r, mx, my)) {
            hover_chip = i;
        }
    }
    {
        const char *kid =
            hover_chip >= 0 ? sget(cJSON_GetArrayItem(f.cons, chips[hover_chip].con), "id") : NULL;
        snprintf(d->hover_con, sizeof d->hover_con, "%s", kid ? kid : "");
    }
    /* pan with the right or middle button, zoom with the wheel about the pointer; a right
     * click that does not move opens the menu of what fits the selection */
    static float r_x, r_y;
    static int r_down, r_moved;
    if (!d->fake && over && nk_input_is_mouse_pressed(in, NK_BUTTON_RIGHT)) {
        r_down = 1;
        r_moved = 0;
        r_x = mx;
        r_y = my;
    }
    if (!d->fake && over &&
        (nk_input_is_mouse_down(in, NK_BUTTON_RIGHT) ||
         nk_input_is_mouse_down(in, NK_BUTTON_MIDDLE))) {
        d->cx -= in->mouse.delta.x / d->ppm;
        d->cy += in->mouse.delta.y / d->ppm;
        r_moved |= hypotf(mx - r_x, my - r_y) > S(HEM_UI_SK_DRAG_SLOP);
    }
    if (r_down && !nk_input_is_mouse_down(in, NK_BUTTON_RIGHT)) {
        r_down = 0;
        if (!r_moved && over && f.built) {
            context_open(app, &f, chips, nchips, mx, my);
        }
    }
    if (d->agent_context && f.built) {
        d->agent_context = 0;
        float sx, sy;
        to_screen(&f, d->menu_u, d->menu_v, &sx, &sy);
        context_open(app, &f, chips, nchips, sx, sy);
    }
    if (d->agent_box && f.built) {
        const int add = d->agent_box > 1;
        d->agent_box = 0;
        float x0, y0, x1, y1;
        to_screen(&f, d->agent_box_uv[0], d->agent_box_uv[1], &x0, &y0);
        to_screen(&f, d->agent_box_uv[2], d->agent_box_uv[3], &x1, &y1);
        box_select(app, &f, x0, y0, x1, y1, add);
    }
    if (!d->fake && over && in->mouse.scroll_delta.y != 0.0f) {
        const double k = pow(1.15, in->mouse.scroll_delta.y);
        const double nppm = hem_sketch_zoom_clamp(d->ppm * k);
        double pu, pv;
        to_plane(&f, mx, my, &pu, &pv);
        d->cx = pu - (pu - d->cx) * d->ppm / nppm;
        d->cy = pv - (pv - d->cy) * d->ppm / nppm;
        d->ppm = nppm;
    }
    /* an agent's click (app_control): where it says, snapped as a pointer there would be */
    if (d->click_pending && f.built) {
        d->click_pending = 0;
        float sx, sy;
        to_screen(&f, d->click_u, d->click_v, &sx, &sy);
        double cu = d->click_u, cv2 = d->click_v;
        Snap cs;
        memset(&cs, 0, sizeof cs);
        if (draws(d->draw_tool)) {
            cs = snap_at(app, &f, cu, cv2);
            if (cs.r.kind != HEM_SNAP_NONE) {
                cu = cs.r.at[0];
                cv2 = cs.r.at[1];
            }
            d->live_u = cu;
            d->live_v = cv2;
            (void)tool_click(app, &f, cu, cv2, &cs);
        } else if (d->draw_tool != HEM_SKT_SELECT) {
            entity_click(app, &f, sx, sy, cu, cv2);
        } else {
            const int e = hit(app, &f, sx, sy);
            if (e >= 0 && ent_id(&f, e)) {
                pick(app, ent_id(&f, e), 1);
            }
        }
    }
    if (pressed) {
        d->pressed = 1;
        d->press_x = d->last_x = mx;
        d->press_y = d->last_y = my;
        d->drag[0] = 0;
        if (d->entry == HEM_SKE_DIM || d->entry == HEM_SKE_VALUE) {
            entry_close(d); /* a click elsewhere leaves the value as it was */
        }
        d->box = 0;
        d->drag_curve = 0;
        d->solve_skip = 0;
        d->solving = 0;
        if (d->draw_tool == HEM_SKT_SELECT && f.built) {
            /* on a point or a curve: drag it within its freedom; on nothing: a selection box */
            const int e = hit(app, &f, mx, my);
            int on_chip = 0;
            for (int i = 0; i < nchips; ++i) {
                on_chip |= inside(chips[i].r, mx, my);
            }
            if (e >= 0 && ent_id(&f, e) && !on_chip) {
                snprintf(d->drag, sizeof d->drag, "%s", ent_id(&f, e));
                d->drag_curve = f.s.ent[e].kind != HEM_SK_POINT;
                d->grab_u = u;
                d->grab_v = v;
            } else if (e < 0 && !on_chip) {
                d->box = 1;
            }
        } else if (draws(d->draw_tool)) {
            if (d->entry == HEM_SKE_DRAW) {
                entry_close(d); /* the click wins over what was typed */
            }
            (void)tool_click(app, &f, u, v, &sn);
        } else if (f.built) {
            entity_click(app, &f, mx, my, u, v);
        }
    }
    if (d->pressed && down && d->drag[0] &&
        hypot(mx - d->press_x, my - d->press_y) > S(HEM_UI_SK_DRAG_SLOP) &&
        (mx != d->last_x || my != d->last_y)) {
        if (d->solve_skip > 0) {
            --d->solve_skip; /* the last solve was slow: this frame keeps the last good shape */
        } else {
            drag_to(app, u, v);
            d->last_x = mx;
            d->last_y = my;
        }
    }
    if (released) {
        const int click = hypot(mx - d->press_x, my - d->press_y) <= S(HEM_UI_SK_DRAG_SLOP);
        if (d->drag[0] && !click && d->solving) {
            d->solve_skip = 0;
            drag_to(app, u, v); /* where the pointer let go */
        }
        d->solving = 0;
        if (d->box && !click && f.built) {
            const int add = !d->fake && (nk_input_is_key_down(in, NK_KEY_SHIFT) ||
                                         nk_input_is_key_down(in, NK_KEY_CTRL));
            box_select(app, &f, (float)d->press_x, (float)d->press_y, mx, my, add);
        }
        d->box = 0;
        if (click && d->draw_tool == HEM_SKT_SELECT && f.built) {
            const int add = !d->fake && (nk_input_is_key_down(in, NK_KEY_SHIFT) ||
                                         nk_input_is_key_down(in, NK_KEY_CTRL));
            int on_chip = -1;
            struct nk_rect chip_r = nk_rect(0, 0, 0, 0);
            for (int i = 0; i < nchips; ++i) {
                if (inside(chips[i].r, mx, my)) {
                    on_chip = chips[i].con;
                    chip_r = chips[i].r;
                }
            }
            const int e = hit(app, &f, mx, my);
            if (on_chip >= 0) {
                const char *kid = sget(cJSON_GetArrayItem(f.cons, on_chip), "id");
                snprintf(d->constraint, sizeof d->constraint, "%s", kid ? kid : "");
                d->n_picks = 0;
                /* a double click on a dimension's value edits it in place */
                const double now = glfwGetTime();
                if (kid && hem_design_con_is_dimension(f.s.con[on_chip].kind) &&
                    strcmp(d->chip_con, kid) == 0 && now - d->chip_time < 0.5) {
                    dim_edit(app, &f, kid, chip_r.x + 0.5f * chip_r.w, chip_r.y + 0.5f * chip_r.h);
                }
                d->chip_time = now;
                snprintf(d->chip_con, sizeof d->chip_con, "%s", kid ? kid : "");
            } else if (e >= 0 && ent_id(&f, e)) {
                pick(app, ent_id(&f, e), add);
            } else if (!add) {
                d->n_picks = 0;
                d->constraint[0] = 0;
            }
        }
        d->pressed = 0;
        d->drag[0] = 0;
    }
    /* the selection box: solid from left to right (takes what is inside), dashed from right
     * to left (takes what it crosses) */
    if (d->box && d->pressed && hypot(mx - d->press_x, my - d->press_y) > S(HEM_UI_SK_DRAG_SLOP)) {
        const float x0 = (float)fmin(d->press_x, mx), y0 = (float)fmin(d->press_y, my);
        const struct nk_rect r = nk_rect(x0, y0, fabsf(mx - (float)d->press_x),
                                         fabsf(my - (float)d->press_y));
        nk_fill_rect(cv, r, 0, hem_nk(HEM_COL_SK_INFO, HEM_A_SK_BOX));
        const float q[10] = {r.x, r.y, r.x + r.w, r.y, r.x + r.w, r.y + r.h, r.x, r.y + r.h,
                             r.x, r.y};
        if (mx >= d->press_x) {
            hem_vec_stroke_polyline(cv, q, 5, S(HEM_UI_SK_STROKE_GRID), hem_nk(HEM_COL_SK_INFO, 255));
        } else {
            dashed(app, cv, q, 5, S(HEM_UI_SK_STROKE_GRID), hem_nk(HEM_COL_SK_INFO, 255), area);
        }
    }
    /* what the tool will add: from its clicks to the pointer */
    if (draws(d->draw_tool) && d->n_clicks > 0) {
        const struct nk_color pc = hem_nk(HEM_COL_SK_UNDER, HEM_A_SK_PREVIEW);
        float px, py;
        to_screen(&f, d->live_u, d->live_v, &px, &py);
        if (d->draw_tool == HEM_SKT_RECTANGLE) {
            float ax, ay;
            to_screen(&f, d->clicks[0][0], d->clicks[0][1], &ax, &ay);
            const float r[10] = {ax, ay, px, ay, px, py, ax, py, ax, ay};
            hem_vec_stroke_polyline(cv, r, 5, S(HEM_UI_SK_STROKE), pc);
        } else if (d->draw_tool == HEM_SKT_CIRCLE || d->draw_tool == HEM_SKT_ARC) {
            float ax, ay;
            to_screen(&f, d->clicks[0][0], d->clicks[0][1], &ax, &ay);
            const float rr = hypotf(px - ax, py - ay);
            if (d->draw_tool == HEM_SKT_CIRCLE || d->n_clicks == 1) {
                hem_vec_stroke_line(cv, ax, ay, px, py, S(HEM_UI_SK_STROKE_GRID), pc);
            }
            if (d->draw_tool == HEM_SKT_CIRCLE) {
                hem_vec_stroke_circle(cv, nk_rect(ax - rr, ay - rr, 2 * rr, 2 * rr),
                                      S(HEM_UI_SK_STROKE), pc);
            }
        }
        for (int i = 0; i < d->n_clicks; ++i) {
            float ax, ay, bx = px, by = py;
            to_screen(&f, d->clicks[i][0], d->clicks[i][1], &ax, &ay);
            if (i + 1 < d->n_clicks) {
                to_screen(&f, d->clicks[i + 1][0], d->clicks[i + 1][1], &bx, &by);
            }
            if (d->draw_tool == HEM_SKT_LINE || d->draw_tool == HEM_SKT_POLYLINE ||
                d->draw_tool == HEM_SKT_SPLINE || d->draw_tool == HEM_SKT_ELLIPSE) {
                hem_vec_stroke_line(cv, ax, ay, bx, by, S(HEM_UI_SK_STROKE), pc);
            }
            const float r = S(HEM_UI_SK_POINT);
            hem_vec_fill_circle(cv, nk_rect(ax - r, ay - r, 2 * r, 2 * r), pc);
        }
    }
    draw_snap(app, &f, cv, &sn);
    /* the typed-value fields beside the pointer (the owner's mockup: Length and Angle) */
    {
        const char *names[2];
        const int nf = draws(d->draw_tool) ? draw_fields(d, names) : 0;
        if (nf > 0) {
            char live[2][64];
            draw_live(d, live);
            float px, py;
            to_screen(&f, d->live_u, d->live_v, &px, &py);
            const float fw = S(HEM_UI_SK_FIELD_W), fh = S(HEM_UI_SK_FIELD_H), g = S(HEM_UI_S2);
            float x = px + S(HEM_UI_S2), y = py - fh - S(HEM_UI_S6) - S(HEM_UI_S5);
            x = fminf(x, area.x + area.w - (float)nf * (fw + g));
            y = fmaxf(y, ch.bar.y + ch.bar.h + g);
            for (int k = 0; k < nf; ++k) {
                value_field(app, nk_rect(x + (float)k * (fw + g), y, fw, fh), names[k],
                            d->entry == HEM_SKE_DRAW ? d->entry_text[k] : "", live[k],
                            d->entry == HEM_SKE_DRAW && d->entry_field == k, k);
            }
        }
    }
    /* a dimension's value edited in place */
    if (d->entry == HEM_SKE_DIM) {
        const int ci = con_index(&f, d->entry_target);
        for (int i = 0; i < nchips; ++i) {
            if (chips[i].con == ci) {
                d->entry_x = chips[i].r.x + 0.5f * chips[i].r.w;
                d->entry_y = chips[i].r.y + 0.5f * chips[i].r.h;
            }
        }
        if (ci < 0) {
            entry_close(d);
        } else {
            const float fw = S(HEM_UI_SK_FIELD_W * 1.5f), fh = S(HEM_UI_SK_FIELD_H);
            const float ex = d->entry_x >= 0.0f ? d->entry_x : mx;
            const float ey = d->entry_y >= 0.0f ? d->entry_y : my;
            value_field(app, nk_rect(ex - 0.5f * fw, ey - 0.5f * fh, fw, fh), "Value",
                        d->entry_text[0], "", 1, 0);
        }
    }
    nk_push_scissor(cv, old_clip);
    nk_push_scissor(cv, area);
    /* the chrome, over the sketch: bars, hint, legend, conflict card, cards and sheets */
    hem_ui_glass_text(1);
    draw_rail(app, &ch);
    draw_bar(app, &f, &ch);
    /* the canvas comes next in the Tab order (toolbar, canvas, then Properties): for screen
     * readers and agents the view in words (WCAG 2.2 SC 1.1.1), and with the focus on it the
     * view's keys draw and edit */
    {
        char desc[320];
        describe(&f, desc, sizeof desc);
        (void)hem_ui_focus_widget(ctx, area, 0.0f, app->w->scale);
        HemA11yNode *n = hem_a11y_ui_control(ctx, HEM_A11Y_IMAGE, "Sketch view", area);
        if (n) {
            snprintf(n->description, sizeof n->description, "%s", desc);
        }
    }
    draw_hint(app, &ch);
    draw_legend(app, &f, &ch);
    if (ch.has_card) {
        draw_card(app, &f, &ch);
    }
    if (d->entry == HEM_SKE_VALUE) {
        draw_value(app, &ch);
    }
    if (ch.first.w > 0.0f) {
        draw_first_tip(app, &ch);
    }
    if (d->menu == HEM_SKM_CONTEXT) {
        draw_menu(app, &f, &ch, nk_rect(d->menu_x, d->menu_y, 0, 0));
    }
    if (hover_chip >= 0 && !ch.tip) {
        const int ci = chips[hover_chip].con;
        char title[160], help[200];
        con_words(&f, ci, title, sizeof title);
        const HemSkCon kind = f.s.con[ci].kind;
        snprintf(help, sizeof help, "%s Click to select it; Delete removes it.%s",
                 hem_design_con_is_dimension(kind) ? "Sets a size." : k_con_help[kind],
                 hem_design_con_is_dimension(kind) ? " Double-click to change the value." : "");
        tip(&ch, chips[hover_chip].r, title, "", help);
    }
    if (d->help) {
        draw_help(app, &ch);
    }
    if (ch.tip) {
        hem_sk_tooltip(ctx, ch.tip_anchor, area, ch.tip_title, ch.tip_key, ch.tip_help,
                       app->w->scale);
    }
    hem_ui_glass_text(0);
    nk_push_scissor(cv, old_clip);
    frame_free(&f);
}

/* ------------------------------------------------------------------ keys */

#define KEY_SPACE     32 /* GLFW key codes (token-lint: ok: key codes, not sizes) */
#define KEY_SLASH     47
#define KEY_ESCAPE    256
#define KEY_ENTER     257
#define KEY_TAB       258
#define KEY_BACKSPACE 259
#define KEY_DELETE    261
#define KEY_KP_0      320
#define KEY_KP_9      329
#define KEY_KP_DEC    330
#define KEY_KP_DIV    331
#define KEY_KP_MUL    332
#define KEY_KP_SUB    333
#define KEY_KP_ADD    334
#define KEY_KP_ENTER  335
#define MOD_SHIFT     1
#define MOD_CTRL      2
#define MOD_SUPER     8

/* The character a key types into a value field, or 0. */
static char key_char(int key, int shift) {
    if (key >= '0' && key <= '9') {
        static const char sh[10] = {')', 0, 0, 0, 0, 0, 0, 0, '*', '('};
        return shift ? sh[key - '0'] : (char)key;
    }
    if (key >= KEY_KP_0 && key <= KEY_KP_9) {
        return (char)('0' + key - KEY_KP_0);
    }
    if (key >= 'A' && key <= 'Z') {
        return (char)(key - 'A' + 'a');
    }
    switch (key) {
    case '.':
    case KEY_KP_DEC:
        return '.';
    case '-':
    case KEY_KP_SUB:
        return '-';
    case '=':
        return shift ? '+' : 0;
    case KEY_KP_ADD:
        return '+';
    case KEY_SLASH:
    case KEY_KP_DIV:
        return shift ? 0 : '/';
    case KEY_KP_MUL:
        return '*';
    case KEY_SPACE:
        return ' ';
    default:
        return 0;
    }
}

int hem_sketch_view_entry_key(App *app, int key, int mods) {
    HemDesignUi *d = &app->design;
    if (app->w->view_mode != HEM_VIEW_SKETCH || !d->editing[0] || d->help ||
        (mods & (MOD_CTRL | MOD_SUPER))) {
        return 0;
    }
    const char *names[2];
    const int nf =
        d->entry == HEM_SKE_DRAW || d->entry == HEM_SKE_NONE ? draw_fields(d, names)
        : d->entry == HEM_SKE_VALUE
            ? (edit_index(d->entry_target) >= 0 && k_edits[edit_index(d->entry_target)].field[1]
                   ? 2
                   : 1)
            : 1;
    if (d->entry == HEM_SKE_NONE && (nf == 0 || !draws(d->draw_tool))) {
        return 0;
    }
    const int shift = (mods & MOD_SHIFT) != 0;
    if (key == KEY_ESCAPE) {
        if (d->entry == HEM_SKE_NONE) {
            return 0;
        }
        entry_close(d);
        return 1;
    }
    if (key == KEY_ENTER || key == KEY_KP_ENTER) {
        if (d->entry == HEM_SKE_NONE) {
            return 0;
        }
        d->entry_commit = 1;
        return 1;
    }
    if (key == KEY_TAB) {
        if (nf < 2) {
            return d->entry != HEM_SKE_NONE; /* one field: Tab stays in it */
        }
        if (d->entry == HEM_SKE_NONE) {
            d->entry = HEM_SKE_DRAW;
            d->entry_field = 1;
        } else {
            d->entry_field = 1 - d->entry_field; /* two fields: Tab and Shift+Tab alike */
        }
        return 1;
    }
    if (key == KEY_BACKSPACE) {
        if (d->entry == HEM_SKE_NONE) {
            return 0;
        }
        char *t = d->entry_text[d->entry_field];
        const size_t n = strlen(t);
        if (n > 0) {
            t[n - 1] = 0;
        }
        return 1;
    }
    const char c = key_char(key, shift);
    if (!c) {
        return 0;
    }
    if (d->entry == HEM_SKE_NONE) {
        /* typing starts with a number: letters stay the tools' keys */
        if (!((c >= '0' && c <= '9') || c == '.' || c == '-')) {
            return 0;
        }
        d->entry = HEM_SKE_DRAW;
        d->entry_field = 0;
    }
    char *t = d->entry_text[d->entry_field];
    const size_t n = strlen(t);
    if (n + 1 < sizeof d->entry_text[0]) {
        t[n] = c;
        t[n + 1] = 0;
    }
    return 1;
}

int hem_sketch_view_key(App *app, int key, int mods) {
    HemDesignUi *d = &app->design;
    if (app->w->view_mode != HEM_VIEW_SKETCH || !d->editing[0]) {
        return 0;
    }
    const int shift = (mods & MOD_SHIFT) != 0;
    if (key == KEY_SLASH && shift) { /* ? */
        d->help = !d->help;
        d->menu = HEM_SKM_NONE;
        return 1;
    }
    if (d->help) {
        if (key == KEY_ESCAPE) {
            d->help = 0;
        }
        return 1; /* the sheet is in front: its keys only */
    }
    if (d->menu != HEM_SKM_NONE && key == KEY_ESCAPE) {
        d->menu = HEM_SKM_NONE;
        return 1;
    }
    if (key == KEY_ESCAPE) {
        if (d->entry != HEM_SKE_NONE) {
            entry_close(d);
        } else if (d->n_clicks > 0) {
            Frame f;
            if (d->draw_tool == HEM_SKT_POLYLINE && d->n_clicks >= 2 && frame_load(app, &f) == 0) {
                commit_tool(app, &f); /* Esc ends a polyline with what it has */
                frame_free(&f);
            }
            d->n_clicks = 0;
        } else if (d->draw_tool != HEM_SKT_SELECT) {
            hem_sketch_set_tool(app, HEM_SKT_SELECT);
        } else if (d->n_picks > 0 || d->constraint[0]) {
            d->n_picks = 0;
            d->constraint[0] = 0;
        } else {
            hem_sketch_finish(app);
        }
        return 1;
    }
    if (key == KEY_ENTER || key == KEY_KP_ENTER) {
        Frame f;
        if (d->entry != HEM_SKE_NONE) {
            d->entry_commit = 1;
        } else if ((d->draw_tool == HEM_SKT_POLYLINE || d->draw_tool == HEM_SKT_SPLINE) &&
                   d->n_clicks >= 2 && frame_load(app, &f) == 0) {
            commit_tool(app, &f);
            frame_free(&f);
        }
        return 1;
    }
    if (key == KEY_DELETE || key == KEY_BACKSPACE) {
        delete_picks(app);
        return 1;
    }
    /* Dimension (D) acts on the picks when they take one, else it is a tool */
    if (key == 'D' && !shift) {
        Frame f;
        int done = 0;
        if (d->n_picks > 0 && frame_load(app, &f) == 0) {
            done = dimension_picks(app, &f) == 0;
            frame_free(&f);
        }
        if (!done) {
            hem_sketch_set_tool(app, HEM_SKT_DIMENSION);
        }
        return 1;
    }
    /* a tool's key */
    for (int t = 1; t < HEM_SKT_COUNT; ++t) {
        const char *k = k_tools[t].key;
        const int ks = strncmp(k, "Shift+", 6) == 0;
        const char c = ks ? k[6] : k[0];
        if (k[0] && (ks ? k[7] == 0 : k[1] == 0) && key == c && ks == shift) {
            hem_sketch_set_tool(app, t);
            return 1;
        }
    }
    /* the editing tools' keys (O offset, M mirror) */
    for (int i = 0; i < N_EDITS; ++i) {
        if (!shift && k_edits[i].key[0] && !k_edits[i].key[1] && key == k_edits[i].key[0] &&
            k_edits[i].tool < 0) {
            cJSON *doc = hem_inspect_doc(&app->sim.scene);
            edit_choose(app, i, doc);
            cJSON_Delete(doc);
            return 1;
        }
    }
    if (key == 'F' && !shift) {
        d->ppm = 0.0;
        return 1;
    }
    if (key == 'X' && !shift) {
        construction_picks(app);
        return 1;
    }
    if (key == 'G' && !shift) {
        d->grid_off = !d->grid_off;
        return 1;
    }
    /* the constraint tools' keys act on the picks */
    return hem_design_constraint_key(app, key, shift);
}

/* ------------------------------------------------------------------ agents */

int hem_sketch_tool_by_name(App *app, const char *name) {
    for (int t = 0; name && t < HEM_SKT_COUNT; ++t) {
        char low[32];
        snprintf(low, sizeof low, "%s", k_tools[t].name);
        for (char *c = low; *c; ++c) {
            *c = (char)(*c >= 'A' && *c <= 'Z' ? *c - 'A' + 'a' : *c);
        }
        if (strcmp(low, name) == 0) {
            hem_sketch_set_tool(app, t);
            return 0;
        }
    }
    return -1;
}

void hem_sketch_agent_click(App *app, double u, double v) {
    app->design.click_pending = 1;
    app->design.click_u = u;
    app->design.click_v = v;
}

int hem_sketch_agent_key(App *app, const char *name) {
    static const struct {
        const char *name;
        int key, mods;
    } k[] = {{"Escape", KEY_ESCAPE, 0},       {"Esc", KEY_ESCAPE, 0},     {"Enter", KEY_ENTER, 0},
             {"Return", KEY_ENTER, 0},        {"Tab", KEY_TAB, 0},        {"Delete", KEY_DELETE, 0},
             {"Backspace", KEY_BACKSPACE, 0}, {"?", KEY_SLASH, MOD_SHIFT}};
    if (!name || !name[0]) {
        return -1;
    }
    for (size_t i = 0; i < sizeof k / sizeof k[0]; ++i) {
        if (strcmp(k[i].name, name) == 0) {
            if (!hem_sketch_view_entry_key(app, k[i].key, k[i].mods)) {
                (void)hem_sketch_view_key(app, k[i].key, k[i].mods);
            }
            return 0;
        }
    }
    int shift = 0;
    const char *c = name;
    if (strncmp(c, "Shift+", 6) == 0) {
        shift = 1;
        c += 6;
    }
    if (!c[0] || c[1]) {
        return -1;
    }
    const int key = c[0] >= 'a' && c[0] <= 'z' ? c[0] - 'a' + 'A' : c[0];
    if (!hem_sketch_view_entry_key(app, key, shift ? MOD_SHIFT : 0)) {
        (void)hem_sketch_view_key(app, key, shift ? MOD_SHIFT : 0);
    }
    return 0;
}

void hem_sketch_agent_type(App *app, const char *text) {
    for (const char *c = text; c && *c; ++c) {
        int key = (unsigned char)*c, shift = 0;
        if (key >= 'a' && key <= 'z') {
            key = key - 'a' + 'A';
        } else if (key == '*') {
            key = KEY_KP_MUL;
        } else if (key == '+') {
            key = KEY_KP_ADD;
        } else if (key == '(' || key == ')') {
            shift = 1;
            key = key == '(' ? '9' : '0';
        }
        (void)hem_sketch_view_entry_key(app, key, shift ? MOD_SHIFT : 0);
    }
}

void hem_sketch_view_state(const App *app, cJSON *out) {
    const HemDesignUi *d = &app->design;
    cJSON *o = cJSON_AddObjectToObject(out, "sketch_view");
    cJSON_AddStringToObject(o, "tool", hem_sketch_tool_name(d->draw_tool));
    cJSON_AddNumberToObject(o, "clicks", d->n_clicks);
    cJSON_AddStringToObject(o, "hint", d->hint);
    cJSON_AddBoolToObject(o, "construction", d->construction);
    cJSON *picks = cJSON_AddArrayToObject(o, "selection");
    for (int i = 0; i < d->n_picks; ++i) {
        cJSON_AddItemToArray(picks, cJSON_CreateString(d->picks[i]));
    }
    cJSON_AddStringToObject(o, "constraint", d->constraint);
    cJSON_AddStringToObject(o, "hovered_constraint", d->hover_con);
    static const char *const kinds[4] = {"none", "draw", "dimension", "value"};
    cJSON *e = cJSON_AddObjectToObject(o, "entry");
    cJSON_AddStringToObject(e, "kind", kinds[d->entry >= 0 && d->entry < 4 ? d->entry : 0]);
    cJSON_AddNumberToObject(e, "field", d->entry_field);
    cJSON *txt = cJSON_AddArrayToObject(e, "text");
    cJSON_AddItemToArray(txt, cJSON_CreateString(d->entry_text[0]));
    cJSON_AddItemToArray(txt, cJSON_CreateString(d->entry_text[1]));
    cJSON_AddStringToObject(e, "target", d->entry_target);
    static const char *const menus[5] = {"none", "edit", "constrain", "more", "context"};
    cJSON_AddStringToObject(o, "menu", menus[d->menu >= 0 && d->menu < 5 ? d->menu : 0]);
    cJSON_AddBoolToObject(o, "shortcuts_open", d->help);
    cJSON_AddBoolToObject(o, "run_slowed", hem_sketch_slows_run(app));
    cJSON_AddBoolToObject(o, "grid", !d->grid_off);
    cJSON_AddBoolToObject(o, "tip_shown", d->editing[0] && !app->prefs.sketch_tip_done);
    cJSON_AddBoolToObject(o, "solving", d->solving);
    cJSON_AddNumberToObject(o, "solve_ms", d->solve_ms);
    cJSON_AddStringToObject(o, "message", d->message);
    /* the sketch's state, as the legend and the conflict card show it */
    if (d->editing[0]) {
        cJSON *doc = hem_inspect_doc(&app->sim.scene);
        const cJSON *sk =
            hem_design_find(cJSON_GetObjectItemCaseSensitive(doc, "sketches"), d->editing);
        const cJSON *solve = cJSON_GetObjectItemCaseSensitive(sk, "solve");
        const char *st = sget(solve, "status");
        cJSON_AddStringToObject(o, "status", st ? st : "");
        const cJSON *dof = cJSON_GetObjectItemCaseSensitive(solve, "dof");
        cJSON_AddNumberToObject(o, "dof", cJSON_IsNumber(dof) ? dof->valueint : 0);
        cJSON *conf = cJSON_AddArrayToObject(o, "conflicting");
        const cJSON *x;
        cJSON_ArrayForEach(x, cJSON_GetObjectItemCaseSensitive(solve, "conflicting")) {
            const cJSON *k =
                cJSON_IsString(x)
                    ? hem_design_find(cJSON_GetObjectItemCaseSensitive(sk, "constraints"),
                                      x->valuestring)
                    : NULL;
            cJSON *r = cJSON_CreateObject();
            cJSON_AddStringToObject(r, "id", cJSON_IsString(x) ? x->valuestring : "");
            cJSON_AddStringToObject(r, "name", sget(k, "name") ? sget(k, "name") : "");
            cJSON_AddStringToObject(r, "kind", sget(k, "kind") ? sget(k, "kind") : "");
            cJSON_AddItemToArray(conf, r);
        }
        cJSON_Delete(doc);
    }
}

/* ------------------------------------------------------------------ the 3D view */

void hem_sketch_marks_3d(App *app) {
    if (!app->sim.has_scene) {
        return;
    }
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, "sketches");
    if (cJSON_GetArraySize(list) == 0) {
        cJSON_Delete(doc);
        return;
    }
    HemCam3d cam;
    hem_view3d_camera(&app->w->v3d, &cam);
    const double tol = hem_cam3d_px_size(&cam) * 0.5;
    const HemRect v = app->w->r_view;
    const cJSON *sk;
    cJSON_ArrayForEach(sk, list) {
        cJSON *cur = hem_design_sketch_curves(doc, sk, tol > 0.0 ? tol : 1e-4);
        const int editing = sget(sk, "id") && strcmp(sget(sk, "id"), app->design.editing) == 0;
        const cJSON *c;
        cJSON_ArrayForEach(c, cJSON_GetObjectItemCaseSensitive(cur, "curves")) {
            const cJSON *w = cJSON_GetObjectItemCaseSensitive(c, "world");
            const int n = cJSON_GetArraySize(w) / 3;
            const int dash = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(c, "construction"));
            double px0 = 0.0, py0 = 0.0;
            int have = 0;
            const cJSON *it = w ? w->child : NULL;
            for (int i = 0; i < n && it && it->next && it->next->next; ++i) {
                const double p[3] = {it->valuedouble, it->next->valuedouble,
                                     it->next->next->valuedouble};
                it = it->next->next->next;
                double px, py;
                if (!hem_cam3d_project(&cam, p, &px, &py)) {
                    have = 0;
                    continue;
                }
                px += v.x;
                py += v.y;
                if (have && (!dash || i % 2 == 1)) {
                    hem_view3d_mark_line(&app->w->v3d, (float)px0, (float)py0, (float)px, (float)py,
                                         S(editing ? HEM_UI_SK_STROKE_PICK : HEM_UI_SK_STROKE),
                                         HEM_COL_TEXT, 1.0f);
                }
                px0 = px;
                py0 = py;
                have = 1;
            }
        }
        cJSON_Delete(cur);
    }
    cJSON_Delete(doc);
}

/* ------------------------------------------------------------------ the self test */

int hem_sketch_self_test(App *app, long frame) {
    static int fails, done, phase;
    HemDesignUi *d = &app->design;
    if (done || frame < 20) {
        return 0;
    }
    const long k = frame - 20;
    if (k == 0) {
        char err[256] = "";
        if (hem_app_set_capability(app, "modelling", 1, err, sizeof err) != 0) {
            HEM_FAIL("sketch test: Modelling not turned on (%s)", err);
            done = 1;
            return 1;
        }
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", "Plate");
        if (hem_design_op(app, "sketch.create", p, NULL) != 0 ||
            hem_sketch_edit(app, "Plate") != 0) {
            HEM_FAIL("sketch test: no sketch to edit (%s)", d->message);
            done = 1;
            return 1;
        }
        return 0;
    }
    const HemRect r = app->w->r_view;
    if (k < 4 || r.w <= 0.0f) {
        return 0; /* the view fits the empty sketch first */
    }
    /* the rectangle tool: two clicks, a fifth and three fifths across the view */
    const double x0 = r.x + 0.3 * r.w, y0 = r.y + 0.7 * r.h, x1 = r.x + 0.6 * r.w,
                 y1 = r.y + 0.4 * r.h;
    if (k == 4) {
        hem_sketch_set_tool(app, HEM_SKT_RECTANGLE);
        d->fake = 1;
        d->fake_x = x0;
        d->fake_y = y0;
        d->fake_down = 0;
    } else if (k == 5) {
        d->fake_down = 1;
    } else if (k == 6) {
        d->fake_down = 0;
        d->fake_x = x1;
        d->fake_y = y1;
    } else if (k == 7) {
        d->fake_down = 1;
    } else if (k == 8) {
        d->fake_down = 0;
    } else if (k == 10) {
        d->fake = 0;
        hem_sketch_set_tool(app, HEM_SKT_SELECT);
        cJSON *doc = hem_inspect_doc(&app->sim.scene);
        const cJSON *sk =
            hem_design_find(cJSON_GetObjectItemCaseSensitive(doc, "sketches"), "Plate");
        const int ne = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(sk, "entities"));
        const cJSON *dof = hem_doc_get(sk, "solve/dof");
        if (ne != 8 || !cJSON_IsNumber(dof) || dof->valueint != 4) {
            HEM_FAIL("sketch test: the rectangle drawn has %d entities and %d degrees of freedom, "
                     "not 8 and 4",
                     ne, cJSON_IsNumber(dof) ? dof->valueint : -1);
            ++fails;
        }
        cJSON_Delete(doc);
        /* fix a corner and size two sides: fully defined */
        static const char *const calls[3][2] = {{"fix", "P1"}, {"length", "L1"}, {"length", "L2"}};
        for (int i = 0; i < 3; ++i) {
            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "sketch", "Plate");
            cJSON_AddStringToObject(p, "kind", calls[i][0]);
            cJSON *of = cJSON_AddArrayToObject(p, "of");
            cJSON_AddItemToArray(of, cJSON_CreateString(calls[i][1]));
            if (i > 0) {
                cJSON_AddStringToObject(p, "value", i == 1 ? "30 mm" : "20 mm");
            }
            if (hem_design_op(app, "sketch.constrain", p, NULL) != 0) {
                HEM_FAIL("sketch test: %s on %s refused: %s", calls[i][0], calls[i][1], d->message);
                ++fails;
            }
        }
    } else if (k == 14) {
        cJSON *doc = hem_inspect_doc(&app->sim.scene);
        const cJSON *st = hem_doc_get(doc, "sketches/Plate/solve/status");
        if (!cJSON_IsString(st) || strcmp(st->valuestring, "well") != 0) {
            HEM_FAIL("sketch test: not fully defined after fix and two lengths (%s)",
                     cJSON_IsString(st) ? st->valuestring : "?");
            ++fails;
        }
        cJSON_Delete(doc);
        /* a wrong third length: conflicting, shown and kept */
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "sketch", "Plate");
        cJSON_AddStringToObject(p, "kind", "length");
        cJSON *of = cJSON_AddArrayToObject(p, "of");
        cJSON_AddItemToArray(of, cJSON_CreateString("L3"));
        cJSON_AddStringToObject(p, "value", "25 mm");
        hem_history_track(&app->hist, &app->sim.scene); /* the steps so far, then this one */
        (void)hem_design_op(app, "sketch.constrain", p, NULL);
        phase = 1;
    } else if (k == 18 && phase == 1) {
        cJSON *doc = hem_inspect_doc(&app->sim.scene);
        const cJSON *st = hem_doc_get(doc, "sketches/Plate/solve/status");
        if (!cJSON_IsString(st) || strcmp(st->valuestring, "over_conflicting") != 0) {
            HEM_FAIL("sketch test: a wrong third length did not conflict (%s)",
                     cJSON_IsString(st) ? st->valuestring : "?");
            ++fails;
        }
        cJSON_Delete(doc);
        phase = 2;
    } else if (k == 22 && phase == 2) {
        /* Edit > Undo takes the conflicting length away: fully defined again */
        hem_history_track(&app->hist, &app->sim.scene);
        if (hem_history_undo(&app->hist, &app->sim.scene) != 0) {
            HEM_FAIL("sketch test: nothing to undo");
            ++fails;
        }
        phase = 3;
    } else if (k == 26 && phase == 3) {
        cJSON *doc = hem_inspect_doc(&app->sim.scene);
        const cJSON *st = hem_doc_get(doc, "sketches/Plate/solve/status");
        const int nc = cJSON_GetArraySize(hem_doc_get(doc, "sketches/Plate/constraints"));
        if (!cJSON_IsString(st) || strcmp(st->valuestring, "well") != 0 || nc != 7) {
            HEM_FAIL("sketch test: after undo the sketch is %s with %d constraints, not fully "
                     "defined with 7",
                     cJSON_IsString(st) ? st->valuestring : "?", nc);
            ++fails;
        }
        cJSON_Delete(doc);
        phase = 4;
    } else if (k >= 40) {
        done = 1;
        HEM_INFO("sketch test: a rectangle drawn with the pointer, fully defined, a conflict "
                 "shown and undone: %d problem(s)",
                 fails);
        return fails;
    }
    return 0;
}
