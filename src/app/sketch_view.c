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
} k_tools[HEM_SKT_COUNT] = {
    {"Select", "Esc", "Pick geometry (Shift adds), drag points, pick a glyph for its constraint.",
     0},
    {"Point", "P", "Click to place a point.", 1},
    {"Line", "L", "Click its start and its end.", 2},
    {"Polyline", "Shift+L",
     "Click each corner; Enter or Esc ends it, a click on the first corner closes it.", 0},
    {"Arc", "A", "Click its centre, its start, then its end (counter-clockwise).", 3},
    {"Circle", "C", "Click its centre, then a point on it.", 2},
    {"Ellipse", "E", "Click its centre, the end of its major semi-axis, then a point on it.", 3},
    {"Spline", "S", "Click each control point; Enter ends it.", 0},
    {"Rectangle", "R", "Click two opposite corners.", 2},
};

const char *hem_sketch_tool_name(int tool) {
    return tool >= 0 && tool < HEM_SKT_COUNT ? k_tools[tool].name : "";
}
const char *hem_sketch_tool_key(int tool) {
    return tool >= 0 && tool < HEM_SKT_COUNT ? k_tools[tool].key : "";
}
const char *hem_sketch_tool_help(int tool) {
    return tool >= 0 && tool < HEM_SKT_COUNT ? k_tools[tool].help : "";
}

void hem_sketch_set_tool(App *app, int tool) {
    HemDesignUi *d = &app->design;
    d->draw_tool = tool >= 0 && tool < HEM_SKT_COUNT ? tool : HEM_SKT_SELECT;
    d->n_clicks = 0;
    d->drag[0] = 0;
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

static void fit(App *app, Frame *f) {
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
    const double margin = S(HEM_UI_SK_FIT_MARGIN);
    const double w = fmax(f->area.w - 2.0 * margin, 1.0), h = fmax(f->area.h - 2.0 * margin, 1.0);
    if (lo[0] > hi[0]) { /* nothing yet: 0.1 m across, the origin in the middle */
        app->design.ppm = fmin(f->area.w, f->area.h) / 0.1;
        app->design.cx = app->design.cy = 0.0;
        return;
    }
    const double ex = fmax(hi[0] - lo[0], 1e-6), ey = fmax(hi[1] - lo[1], 1e-6);
    app->design.ppm = fmin(w / ex, h / ey);
    app->design.cx = 0.5 * (lo[0] + hi[0]);
    app->design.cy = 0.5 * (lo[1] + hi[1]);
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
        const unsigned char a =
            i == 0 ? 0 : (i % 5 == 0 ? HEM_A_SK_GRID_MAJOR : HEM_A_SK_GRID_MINOR);
        if (a) {
            hem_vec_stroke_line(cv, x, f->area.y, x, f->area.y + f->area.h, th,
                                hem_nk(HEM_COL_SK_GRID, a));
        }
    }
    for (long j = j0; j <= j1; ++j) {
        float x, y;
        to_screen(f, 0.0, (double)j * sp, &x, &y);
        const unsigned char a =
            j == 0 ? 0 : (j % 5 == 0 ? HEM_A_SK_GRID_MAJOR : HEM_A_SK_GRID_MINOR);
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

static void draw_geometry(App *app, const Frame *f, struct nk_command_buffer *cv) {
    for (int k = 0; k < f->nc; ++k) {
        const int e = f->curve_ent[k];
        const char *id = ent_id(f, e);
        float *p = NULL;
        const int n = curve_poly(f, k, &p);
        if (n < 2) {
            free(p);
            continue;
        }
        const int picked = is_picked(app, id);
        const unsigned col =
            picked ? HEM_COL_PRIMARY : (is_free(f, e) ? HEM_COL_ACCENT : HEM_COL_TEXT);
        if (picked) {
            hem_vec_stroke_polyline(cv, p, n, S(HEM_UI_SK_STROKE_PICK + HEM_UI_STROKE_HALO * 2.0f),
                                    hem_nk(HEM_COL_GIZMO_INK, 255));
        }
        const float th = S(picked ? HEM_UI_SK_STROKE_PICK : HEM_UI_SK_STROKE);
        if (f->s.ent[e].construction) {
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
        if (picked) {
            hem_vec_fill_circle(cv, nk_rect(x - 2 * r, y - 2 * r, 4 * r, 4 * r),
                                hem_nk(HEM_COL_PRIMARY, 255));
        }
        if (fr && app->design.show_free) { /* Show free points: a ring round each */
            hem_vec_stroke_circle(cv, nk_rect(x - 3 * r, y - 3 * r, 6 * r, 6 * r),
                                  S(HEM_UI_SK_STROKE), hem_nk(HEM_COL_ACCENT, 255));
        }
        if (fr) { /* free: a ring; defined: filled */
            hem_vec_fill_circle(cv, nk_rect(x - r, y - r, 2 * r, 2 * r),
                                hem_nk(HEM_COL_GIZMO_INK, 255));
            hem_vec_stroke_circle(cv, nk_rect(x - r, y - r, 2 * r, 2 * r), S(HEM_UI_SK_STROKE),
                                  hem_nk(HEM_COL_ACCENT, 255));
        } else {
            hem_vec_fill_circle(
                cv, nk_rect(x - r, y - r, 2 * r, 2 * r),
                hem_nk(f->s.ent[e].construction ? HEM_COL_TEXT_DIM : HEM_COL_TEXT, 255));
        }
    }
}

/* ------------------------------------------------------------------ glyphs and dimensions */

static const char *glyph_text(HemSkCon k) {
    static const char *const t[HEM_SKC_COUNT] = {"o",  "on",  "H", "V",  "//", "_|_", "--", "T",
                                                 "G2", "( )", "=", "<>", "M",  "F",   "",   "",
                                                 "",   "",    "",  "",   "",   ""};
    return (int)k >= 0 && (int)k < HEM_SKC_COUNT ? t[k] : "?";
}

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
        snprintf(core, sizeof core, "%s", glyph_text(c->kind));
    }
    snprintf(buf, size, "%s%s%s%s", *conflict ? "!" : "", *redundant ? "[" : "", core,
             *redundant ? "]" : "");
}

static int draw_constraints(App *app, const Frame *f, struct nk_command_buffer *cv, Chip *chips,
                            int max) {
    const struct nk_user_font *fnt =
        hem_theme_font_small() ? hem_theme_font_small() : app->w->nk->style.font;
    int stack[4096] = {0}; /* glyphs placed on each entity so far */
    int n = 0, ci = 0;
    const float off = S(HEM_UI_SK_DIM_OFFSET), step = S(HEM_UI_SK_GLYPH + HEM_UI_SK_GLYPH_PAD);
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
        const unsigned col =
            conflict    ? HEM_COL_ALERT
            : redundant ? HEM_COL_WARN
            : strcmp(app->design.constraint, sget(k, "id") ? sget(k, "id") : "") == 0
                ? HEM_COL_TITLE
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
            chips[n].r =
                chip(app, cv, fnt, x + off * 0.6f, y - off * 0.6f - (float)at * step, text, col);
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
    if (hem_design_op(app, op, p, &res) != 0) {
        d->n_clicks = 0;
        return;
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
    const int chosen = control(app, b, "New sketch", "A sketch on XY, opened in the Sketch view",
                               &hover, &down);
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
    f.area = area;
    if (!(d->ppm > 0.0)) {
        fit(app, &f);
    }
    f.cx = d->cx;
    f.cy = d->cy;
    f.ppm = d->ppm;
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
                     !app->w->menu_open && !app->sheet;
    const int down = d->fake ? d->fake_down : nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    const int pressed = down && !d->pressed && over;
    const int released = !down && d->pressed;
    double u, v;
    to_plane(&f, mx, my, &u, &v);
    Snap sn;
    memset(&sn, 0, sizeof sn);
    if (f.built && over && d->draw_tool != HEM_SKT_SELECT) {
        sn = snap_at(app, &f, u, v);
        if (sn.r.kind != HEM_SNAP_NONE) {
            u = sn.r.at[0];
            v = sn.r.at[1];
        }
    }
    /* pan with the right or middle button, zoom with the wheel about the pointer */
    if (!d->fake && over &&
        (nk_input_is_mouse_down(in, NK_BUTTON_RIGHT) ||
         nk_input_is_mouse_down(in, NK_BUTTON_MIDDLE))) {
        d->cx -= in->mouse.delta.x / d->ppm;
        d->cy += in->mouse.delta.y / d->ppm;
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
    if (pressed) {
        d->pressed = 1;
        d->press_x = d->last_x = mx;
        d->press_y = d->last_y = my;
        d->drag[0] = 0;
        if (d->draw_tool == HEM_SKT_SELECT && f.built) {
            const int e = hit(app, &f, mx, my);
            if (e >= 0 && f.s.ent[e].kind == HEM_SK_POINT && ent_id(&f, e)) {
                snprintf(d->drag, sizeof d->drag, "%s", ent_id(&f, e));
            }
        } else if (d->draw_tool != HEM_SKT_SELECT && d->n_clicks < 64) {
            const int i = d->n_clicks++;
            d->clicks[i][0] = u;
            d->clicks[i][1] = v;
            d->click_snap[i] = sn.r.kind;
            d->click_axis[i] = sn.r.axis;
            snprintf(d->click_on[i], sizeof d->click_on[i], "%s", sn.on);
            snprintf(d->click_ref[i], sizeof d->click_ref[i], "%s", sn.ref);
            const int need = k_tools[d->draw_tool].clicks;
            const int closes = d->draw_tool == HEM_SKT_POLYLINE && i >= 3 &&
                               sn.r.kind == HEM_SNAP_ENDPOINT &&
                               hypot(u - d->clicks[0][0], v - d->clicks[0][1]) < 1e-12;
            if ((need > 0 && d->n_clicks >= need) || closes) {
                commit_tool(app, &f);
            }
        }
    }
    if (d->pressed && down && d->drag[0] &&
        hypot(mx - d->press_x, my - d->press_y) > S(HEM_UI_SK_DRAG_SLOP) &&
        (mx != d->last_x || my != d->last_y)) {
        /* drag the point: the solver holds it at the pointer as far as it can */
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "sketch", d->editing);
        cJSON_AddStringToObject(p, "point", d->drag);
        cJSON_AddItemToObject(p, "to", xy(u, v));
        (void)hem_design_op(app, "sketch.drag", p, NULL);
        d->last_x = mx;
        d->last_y = my;
    }
    if (released) {
        const int click = hypot(mx - d->press_x, my - d->press_y) <= S(HEM_UI_SK_DRAG_SLOP);
        if (click && d->draw_tool == HEM_SKT_SELECT && f.built) {
            const int add = !d->fake && (nk_input_is_key_down(in, NK_KEY_SHIFT) ||
                                         nk_input_is_key_down(in, NK_KEY_CTRL));
            int on_chip = -1;
            for (int i = 0; i < nchips; ++i) {
                if (mx >= chips[i].r.x && mx < chips[i].r.x + chips[i].r.w && my >= chips[i].r.y &&
                    my < chips[i].r.y + chips[i].r.h) {
                    on_chip = chips[i].con;
                }
            }
            const int e = hit(app, &f, mx, my);
            if (on_chip >= 0) {
                const char *kid = sget(cJSON_GetArrayItem(f.cons, on_chip), "id");
                snprintf(d->constraint, sizeof d->constraint, "%s", kid ? kid : "");
                d->n_picks = 0;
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
    /* what the tool will add: from its clicks to the pointer */
    if (d->draw_tool != HEM_SKT_SELECT && d->n_clicks > 0 && over) {
        const struct nk_color pc = hem_nk(HEM_COL_TITLE, HEM_A_SK_PREVIEW);
        float px, py;
        to_screen(&f, u, v, &px, &py);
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
    nk_push_scissor(cv, old_clip);
    /* for screen readers and agents: the view in words (WCAG 2.2 SC 1.1.1) */
    char desc[320];
    describe(&f, desc, sizeof desc);
    hem_a11y_ui_image(ctx, area, "Sketch view", desc);
    frame_free(&f);
}

/* ------------------------------------------------------------------ keys */

#define KEY_ESCAPE    256 /* GLFW key codes (token-lint: ok: key codes, not sizes) */
#define KEY_ENTER     257
#define KEY_BACKSPACE 259
#define KEY_DELETE    261
#define KEY_KP_ENTER  335
#define MOD_SHIFT     1

int hem_sketch_view_key(App *app, int key, int mods) {
    HemDesignUi *d = &app->design;
    if (app->w->view_mode != HEM_VIEW_SKETCH || !d->editing[0]) {
        return 0;
    }
    const int shift = (mods & MOD_SHIFT) != 0;
    if (key == KEY_ESCAPE) {
        if (d->n_clicks > 0) {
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
        if ((d->draw_tool == HEM_SKT_POLYLINE || d->draw_tool == HEM_SKT_SPLINE) &&
            d->n_clicks >= 2 && frame_load(app, &f) == 0) {
            commit_tool(app, &f);
            frame_free(&f);
        }
        return 1;
    }
    if (key == KEY_DELETE || key == KEY_BACKSPACE) {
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
        return 1;
    }
    /* a tool's key, then Fit (F) and Construction (X) */
    for (int t = 1; t < HEM_SKT_COUNT; ++t) {
        const char *k = k_tools[t].key;
        const int ks = strncmp(k, "Shift+", 6) == 0;
        const char c = ks ? k[6] : k[0];
        if (k[0] && (ks ? k[7] == 0 : k[1] == 0) && key == c && ks == shift) {
            hem_sketch_set_tool(app, t);
            return 1;
        }
    }
    if (key == 'F' && !shift) {
        d->ppm = 0.0;
        return 1;
    }
    if (key == 'X' && !shift) {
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
        return 1;
    }
    /* the constraint tools' keys act on the picks */
    return hem_design_constraint_key(app, key, shift);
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
