/*
 * The design in the app (design_ui.h): the scene tree's Design group, the Properties pages of
 * variables, datums, sketches, their entities and constraints, and the design tools. All edits
 * are document operators (hem_design_op -> hem_inspect_op), the same calls MCP makes.
 */
#include "app/design_ui.h"

#include "app/a11y_ui.h"
#include "app/app.h"
#include "app/inspect.h"
#include "app/sketch_view.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "cad/design.h"
#include "cad/sketch_ops.h"
#include "doc/doc.h"
#include "schema/options.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(x) ((x) * app->w->scale)

static const char *const k_lists[3] = {"variables", "datums", "sketches"};
static const char *const k_titles[3] = {"Variables", "Datums", "Sketches"};
static const char *const k_nouns[3] = {"variable", "datum", "sketch"};

static const char *sget(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static const char *sname(const cJSON *o) {
    const char *n = sget(o, "name");
    return n ? n : "?";
}

/* ------------------------------------------------------------------ running operators */

int hem_design_op(App *app, const char *op, cJSON *params, cJSON **result) {
    char err[512] = "";
    const int rc = hem_inspect_op(&app->sim.scene, op, params, result, err, sizeof err);
    cJSON_Delete(params);
    if (rc == 0) {
        app->design.message[0] = 0;
        app->checks_frame = -1;
    } else {
        snprintf(app->design.message, sizeof app->design.message, "%s", err);
    }
    return rc;
}

static cJSON *params1(const char *k1, const char *v1) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, k1, v1);
    return p;
}

static cJSON *params2(const char *k1, const char *v1, const char *k2, const char *v2) {
    cJSON *p = params1(k1, v1);
    cJSON_AddStringToObject(p, k2, v2);
    return p;
}

/* ------------------------------------------------------------------ small editors */

static float label_w(App *app) {
    return nk_window_get_content_region(app->w->nk).w * 0.40f;
}

static void row_label_field(App *app) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_static(ctx, label_w(app) - S(HEM_UI_GAP));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
}

static void label(App *app, const char *text, const char *help) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_rect b = nk_widget_bounds(ctx);
    hem_ui_label_fit(ctx, text, HEM_COL_TEXT_DIM, app->w->scale);
    if (help && help[0] && !app->w->menu_open && nk_input_is_mouse_hovering_rect(&ctx->input, b)) {
        nk_tooltip(ctx, help);
    }
}

static void note(App *app, const char *text, unsigned color) {
    struct nk_context *ctx = app->w->nk;
    const float w = nk_window_get_content_region(ctx).w;
    nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, text, w, app->w->scale), 1);
    hem_ui_note(ctx, text, color, app->w->scale);
}

static void caption(App *app, const char *title) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_dynamic(ctx, S(HEM_UI_SUBSECTION_H), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) != NK_WIDGET_INVALID) {
        hem_ui_text_bottom(nk_window_get_canvas(ctx), ctx->style.font, b.x,
                           b.y + b.h - S(HEM_UI_S1), title, HEM_COL_TEXT);
    }
    /* scrolled out of view too: screen readers and agents find the group by its caption */
    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, title, b);
}

static void kv(App *app, const char *k, const char *v) {
    nk_layout_row_dynamic(app->w->nk, S(HEM_UI_ROW_KV), 1);
    hem_ui_kv(app->w->nk, k, v, HEM_COL_TEXT);
}

/* A text field that keeps what is typed until Enter or leaving it: 1 then, with the text in
 * out. `key` tells fields apart. */
static int text_field(App *app, const char *lbl, const char *help, const char *key,
                      const char *value, char *out, size_t size) {
    struct nk_context *ctx = app->w->nk;
    HemDesignUi *d = &app->design;
    row_label_field(app);
    label(app, lbl, help);
    char buf[512];
    const int mine = strcmp(d->edit_key, key) == 0;
    snprintf(buf, sizeof buf, "%s", mine ? d->edit_buf : (value ? value : ""));
    hem_ui_focus_edit(ctx);
    const nk_flags f = hem_ui_edit(ctx, (nk_flags)NK_EDIT_FIELD | (nk_flags)NK_EDIT_SIG_ENTER, buf,
                                   (int)sizeof buf, lbl, 1);
    int done = 0;
    if (f & NK_EDIT_ACTIVE) {
        snprintf(d->edit_key, sizeof d->edit_key, "%s", key);
        snprintf(d->edit_buf, sizeof d->edit_buf, "%s", buf);
    }
    if ((f & (NK_EDIT_COMMITED | NK_EDIT_DEACTIVATED)) && (mine || (f & NK_EDIT_COMMITED))) {
        d->edit_key[0] = 0;
        if (strcmp(buf, value ? value : "") != 0) {
            snprintf(out, size, "%s", buf);
            done = 1;
        }
    }
    return done;
}

static int combo(App *app, const char *lbl, const char *help, const char *const *items, int n,
                 int cur) {
    struct nk_context *ctx = app->w->nk;
    row_label_field(app);
    label(app, lbl, help);
    const float w = nk_widget_width(ctx);
    hem_a11y_ui_name_next(ctx, lbl);
    return hem_ui_combo(ctx, items, n, cur, (int)S(HEM_UI_ROW),
                        nk_vec2(w, S(HEM_UI_LIST_ROW) * (float)(n < 8 ? n : 8) + S(HEM_UI_S3)));
}

static int button(App *app, const char *text, HemButtonKind kind) {
    return hem_ui_button(app->w->nk, text, HEM_ICON_NONE, kind, HEM_COL_ACCENT, app->w->scale);
}

/* A number field (metres, or a plain number with unit ""). 1 when changed. */
static int number(App *app, const char *lbl, const char *key, double *v, const char *unit,
                  double lo, double hi) {
    row_label_field(app);
    label(app, lbl, NULL);
    return hem_ui_quantity(app->w->nk, key, v, unit, lo, hi);
}

/* ------------------------------------------------------------------ status in words */

/* The sketch's solve status as people read it: "Fully defined", "2 degrees of freedom",
 * "Over-defined: D3 conflicts with K7". */
static void status_text(const cJSON *sk, char *buf, size_t size, unsigned *color) {
    const cJSON *solve = cJSON_GetObjectItemCaseSensitive(sk, "solve");
    const char *st = sget(solve, "status");
    const cJSON *cons = cJSON_GetObjectItemCaseSensitive(sk, "constraints");
    const cJSON *dof = cJSON_GetObjectItemCaseSensitive(solve, "dof");
    const int n = cJSON_IsNumber(dof) ? dof->valueint : 0;
    *color = HEM_COL_TEXT;
    if (!st) {
        snprintf(buf, size, "Not solved yet");
        return;
    }
    if (strcmp(st, "well") == 0) {
        snprintf(buf, size, "Fully defined");
    } else if (strcmp(st, "under") == 0) {
        snprintf(buf, size, "%d degree%s of freedom", n, n == 1 ? "" : "s");
    } else if (strcmp(st, "over_redundant") == 0) {
        const cJSON *r =
            cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(solve, "redundant"), 0);
        snprintf(buf, size, "Over-defined: %s repeats another constraint",
                 cJSON_IsString(r) ? sname(hem_design_find(cons, r->valuestring)) : "a constraint");
        *color = HEM_COL_WARN;
    } else if (strcmp(st, "over_conflicting") == 0) {
        const cJSON *c = cJSON_GetObjectItemCaseSensitive(solve, "conflicting");
        const int k = cJSON_GetArraySize(c);
        char names[160] = "";
        for (int i = 1; i < k && i < 4; ++i) {
            const cJSON *x = cJSON_GetArrayItem(c, i);
            const size_t l = strlen(names);
            snprintf(names + l, sizeof names - l, "%s%s", i > 1 ? ", " : "",
                     cJSON_IsString(x) ? sname(hem_design_find(cons, x->valuestring)) : "?");
        }
        const cJSON *first = cJSON_GetArrayItem(c, 0);
        snprintf(buf, size, "Over-defined: %s conflicts with %s",
                 cJSON_IsString(first) ? sname(hem_design_find(cons, first->valuestring)) : "?",
                 names[0] ? names : "the others");
        *color = HEM_COL_ALERT;
    } else {
        snprintf(buf, size, "Not solved: the solver found no solution");
        *color = HEM_COL_ALERT;
    }
}

/* ------------------------------------------------------------------ the scene tree */

void hem_design_tree(App *app) {
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    if (!doc) {
        return;
    }
    int total = 0;
    for (int l = 0; l < 3; ++l) {
        total += cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(doc, k_lists[l]));
    }
    if (hem_panels_tree_group(app, HEM_TREE_GROUP_DESIGN, "Design", total)) {
        for (int l = 0; l < 3; ++l) {
            const cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, k_lists[l]);
            char buf[200];
            snprintf(buf, sizeof buf, "%s  \xc2\xb7  %d", k_titles[l], cJSON_GetArraySize(list));
            hem_panels_tree_row(app, HEM_SEL_DESIGN, hem_design_sel(l, -1), buf, 0);
            int i = 0;
            const cJSON *it;
            cJSON_ArrayForEach(it, list) {
                if (l == 0) {
                    snprintf(buf, sizeof buf, "    %s = %s", sname(it),
                             sget(it, "expression") ? sget(it, "expression") : "");
                } else if (l == 1) {
                    snprintf(buf, sizeof buf, "    %s  \xc2\xb7  %s", sname(it),
                             sget(it, "kind") ? sget(it, "kind") : "?");
                } else {
                    char st[160];
                    unsigned col;
                    status_text(it, st, sizeof st, &col);
                    snprintf(buf, sizeof buf, "    %s  \xc2\xb7  %s", sname(it), st);
                }
                const int was =
                    app->sel_kind == HEM_SEL_DESIGN && app->sel_index == hem_design_sel(l, i);
                const int how =
                    hem_panels_tree_row(app, HEM_SEL_DESIGN, hem_design_sel(l, i), buf, 0);
                if (l == 2 && how) {
                    /* Edit sketch: a double click, or Enter on the selected row */
                    static double last_t;
                    static int last_i = -1;
                    const double now = glfwGetTime();
                    if ((how == 2 && was) || (how == 1 && last_i == i && now - last_t < 0.4)) {
                        hem_sketch_edit(app, sget(it, "id"));
                    }
                    last_t = now;
                    last_i = i;
                }
                ++i;
            }
            if (l == 2 && hem_app_cap_on(app, "modelling")) {
                (void)hem_sketch_new_row(app); /* New sketch, right under the sketches */
            }
        }
    }
    cJSON_Delete(doc);
}

const char *hem_design_selection_name(const App *app, char *buf, size_t size) {
    const int l = hem_design_sel_list(app->sel_index), i = hem_design_sel_item(app->sel_index);
    if (i < 0) {
        snprintf(buf, size, "%s", k_titles[l]);
        return buf;
    }
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    const cJSON *it = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, k_lists[l]), i);
    snprintf(buf, size, "%s", it ? sname(it) : "");
    cJSON_Delete(doc);
    return buf;
}

int hem_design_selection_paths(const App *app, char paths[][96], int max) {
    if (app->sel_kind != HEM_SEL_DESIGN || max <= 0) {
        return 0;
    }
    const int l = hem_design_sel_list(app->sel_index), i = hem_design_sel_item(app->sel_index);
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    const cJSON *it = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, k_lists[l]), i);
    int n = 0;
    if (i < 0) {
        snprintf(paths[n++], 96, "%s", k_lists[l]);
    } else if (it && l == 2 && app->design.n_picks > 0 && sget(it, "id") &&
               strcmp(app->design.sketch, sget(it, "id")) == 0) {
        for (int k = 0; k < app->design.n_picks && n < max; ++k) {
            const char *sid = sget(it, "id");
            snprintf(paths[n++], 96, "sketches/%s/entities/%s", sid ? sid : "",
                     app->design.picks[k]);
        }
    } else if (it && l == 2 && app->design.constraint[0]) {
        snprintf(paths[n++], 96, "sketches/%s/constraints/%s", sget(it, "id"),
                 app->design.constraint);
    } else if (it) {
        snprintf(paths[n++], 96, "%s/%s", k_lists[l], sget(it, "id") ? sget(it, "id") : "");
    }
    cJSON_Delete(doc);
    return n;
}

/* ------------------------------------------------------------------ pages */

static void select_item(App *app, int list, const char *name) {
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    const int i = hem_design_index(cJSON_GetObjectItemCaseSensitive(doc, k_lists[list]), name);
    app->sel_kind = HEM_SEL_DESIGN;
    app->sel_index = hem_design_sel(list, i);
    cJSON_Delete(doc);
}

static void list_page(App *app, int l, const cJSON *doc) {
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, k_lists[l]);
    char buf[160];
    const int n = cJSON_GetArraySize(list);
    snprintf(buf, sizeof buf, "%d %s%s", n, l == 2 ? "sketch" : k_nouns[l],
             n == 1 ? "" : (l == 2 ? "es" : "s"));
    note(app, buf, HEM_COL_TEXT_DIM);
    struct nk_context *ctx = app->w->nk;
    cJSON *res = NULL;
    if (l == 0) {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        if (button(app, "Add variable", HEM_BTN_SECONDARY)) {
            char nm[64];
            hem_design_unique_name(list, "v", nm, sizeof nm);
            if (hem_design_op(app, "variable.set", params2("name", nm, "expression", "10 mm"),
                              NULL) == 0) {
                select_item(app, 0, nm);
            }
        }
    } else if (l == 1) {
        static const char *const kinds[4] = {"plane", "axis", "point", "csys"};
        static const char *const labels[4] = {"Add plane", "Add axis", "Add point",
                                              "Add coordinate system"};
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
        for (int k = 0; k < 4; ++k) {
            if (button(app, labels[k], HEM_BTN_SECONDARY) &&
                hem_design_op(app, "datum.add", params1("kind", kinds[k]), &res) == 0) {
                select_item(app, 1, sget(res, "id"));
            }
            cJSON_Delete(res);
            res = NULL;
        }
    } else {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        if (button(app, "New sketch", HEM_BTN_SECONDARY) &&
            hem_design_op(app, "sketch.create", params1("plane", "XY"), &res) == 0) {
            select_item(app, 2, sget(res, "id"));
        }
        cJSON_Delete(res);
    }
}

static void variable_page(App *app, const cJSON *doc, const cJSON *v) {
    char out[512], key[160];
    const char *id = sget(v, "id") ? sget(v, "id") : "";
    snprintf(key, sizeof key, "var.%s.name", id);
    if (text_field(app, "Name", "The name expressions use: letters, digits and _.", key, sname(v),
                   out, sizeof out)) {
        cJSON *p = params2("name", id, "new_name", out);
        hem_design_op(app, "variable.set", p, NULL);
    }
    snprintf(key, sizeof key, "var.%s.expr", id);
    if (text_field(app, "Expression", "A value with units over other variables: 25 mm, width / 2",
                   key, sget(v, "expression"), out, sizeof out)) {
        hem_design_op(app, "variable.set", params2("name", id, "expression", out), NULL);
    }
    snprintf(key, sizeof key, "var.%s.desc", id);
    if (text_field(app, "Description", "What the variable is for.", key, sget(v, "description"),
                   out, sizeof out)) {
        hem_design_op(app, "variable.set", params2("name", id, "description", out), NULL);
    }
    HemDesignVars vars;
    char err[256] = "";
    if (hem_design_vars(doc, &vars, err, sizeof err) == 0) {
        for (int i = 0; i < vars.n; ++i) {
            if (strcmp(vars.ids[i], id) == 0) {
                char text[256];
                const HemQuantity *q = &vars.v[i].value;
                const int len = q->dim[0] == 1 && q->dim[1] == 0;
                const int ang = q->dim[0] == 0 && q->dim[1] == 1;
                if (!vars.v[i].ok) {
                    snprintf(text, sizeof text, "Error: %.240s", vars.v[i].error);
                } else if (len || ang || (q->dim[0] == 0 && q->dim[1] == 0)) {
                    hem_design_format(q->value,
                                      len   ? HEM_QTY_LENGTH
                                      : ang ? HEM_QTY_ANGLE
                                            : HEM_QTY_NUMBER,
                                      text, sizeof text);
                } else {
                    hem_quantity_format(q, text, sizeof text);
                }
                kv(app, "Value", text);
            }
        }
        hem_design_vars_free(&vars);
    }
    cJSON *users = hem_design_variable_users(doc, sname(v));
    if (cJSON_GetArraySize(users) > 0) {
        char buf[400] = "Used by ";
        const cJSON *u;
        int k = 0;
        cJSON_ArrayForEach(u, users) {
            const size_t l = strlen(buf);
            snprintf(buf + l, sizeof buf - l, "%s%s", k++ ? ", " : "", u->valuestring);
        }
        note(app, buf, HEM_COL_TEXT_DIM);
    }
    cJSON_Delete(users);
    nk_layout_row_dynamic(app->w->nk, S(HEM_UI_ROW), 1);
    if (button(app, "Delete variable", HEM_BTN_DANGER) &&
        hem_design_op(app, "variable.remove", params1("variable", id), NULL) == 0) {
        app->sel_index = hem_design_sel(0, -1);
    }
}

/* The planes a sketch or an offset plane can sit on: XY, YZ, ZX and the plane-like datums. */
static int plane_choices(const cJSON *doc, const char *except, const char **names, const char **ids,
                         int max) {
    static const char *const builtin[3] = {"XY", "YZ", "ZX"};
    int n = 0;
    for (int i = 0; i < 3 && n < max; ++i, ++n) {
        names[n] = ids[n] = builtin[i];
    }
    const cJSON *d;
    cJSON_ArrayForEach(d, cJSON_GetObjectItemCaseSensitive(doc, "datums")) {
        const char *kind = sget(d, "kind");
        if (n < max && kind && (strcmp(kind, "plane") == 0 || strcmp(kind, "csys") == 0) &&
            (!except || strcmp(except, sget(d, "id") ? sget(d, "id") : "") != 0)) {
            names[n] = sname(d);
            ids[n++] = sget(d, "id") ? sget(d, "id") : "";
        }
    }
    return n;
}

static void datum_vec(App *app, const char *id, const cJSON *d, const char *key, const char *lbl,
                      const char *unit, const double def[3]) {
    struct nk_context *ctx = app->w->nk;
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(d, key);
    double x[3];
    for (int i = 0; i < 3; ++i) {
        const cJSON *e = cJSON_IsArray(v) ? cJSON_GetArrayItem(v, i) : v;
        x[i] = cJSON_IsNumber(e) ? e->valuedouble : def[i];
    }
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
    label(app, lbl, NULL);
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 3);
    int changed = 0;
    static const char ax[3] = {'x', 'y', 'z'};
    for (int i = 0; i < 3; ++i) {
        char k[96];
        snprintf(k, sizeof k, "datum.%s.%s.%c", id, key, ax[i]);
        changed |= hem_ui_quantity(ctx, k, &x[i], unit, -1e12, 1e12);
    }
    if (changed) {
        cJSON *p = params1("datum", id);
        cJSON_AddItemToObject(p, key, cJSON_CreateDoubleArray(x, 3));
        hem_design_op(app, "datum.update", p, NULL);
    }
}

static void datum_page(App *app, const cJSON *doc, const cJSON *d) {
    const char *id = sget(d, "id") ? sget(d, "id") : "";
    char out[512], key[160];
    snprintf(key, sizeof key, "datum.%s.name", id);
    if (text_field(app, "Name", NULL, key, sname(d), out, sizeof out)) {
        hem_design_op(app, "datum.update", params2("datum", id, "name", out), NULL);
    }
    static const char *const kinds[4] = {"plane", "axis", "point", "csys"};
    const char *kind = sget(d, "kind") ? sget(d, "kind") : "plane";
    int ki = 0;
    for (int i = 0; i < 4; ++i) {
        ki = strcmp(kinds[i], kind) == 0 ? i : ki;
    }
    const int nk =
        combo(app, "Kind", "A plane, an axis, a point or a coordinate system.", kinds, 4, ki);
    if (nk != ki) {
        cJSON *p = params2("datum", id, "kind", kinds[nk]);
        cJSON_AddStringToObject(p, "method", "fixed");
        hem_design_op(app, "datum.update", p, NULL);
    }
    static const char *const m_plane[3] = {"fixed", "offset", "three_points"};
    static const char *const m_axis[2] = {"fixed", "two_points"};
    const char *const *ms = ki == 0 ? m_plane : (ki == 1 ? m_axis : m_plane);
    const int nm = ki == 0 ? 3 : (ki == 1 ? 2 : 1);
    const char *method = sget(d, "method") ? sget(d, "method") : "fixed";
    int mi = 0;
    for (int i = 0; i < nm; ++i) {
        mi = strcmp(ms[i], method) == 0 ? i : mi;
    }
    if (nm > 1) {
        const int nmi =
            combo(app, "Placed by", "Fixed, offset from a plane, or through points.", ms, nm, mi);
        if (nmi != mi) {
            hem_design_op(app, "datum.update", params2("datum", id, "method", ms[nmi]), NULL);
        }
    }
    static const double zero[3] = {0, 0, 0}, ez[3] = {0, 0, 1}, ex[3] = {1, 0, 0},
                        ey[3] = {0, 1, 0};
    if (strcmp(method, "fixed") == 0) {
        datum_vec(app, id, d, "origin", ki == 2 ? "Position" : "Origin", "m", zero);
        if (ki == 0 || ki == 3) {
            datum_vec(app, id, d, "normal", ki == 3 ? "Z axis" : "Normal", "", ez);
            datum_vec(app, id, d, "x_axis", "X axis", "", ex);
        } else if (ki == 1) {
            datum_vec(app, id, d, "direction", "Direction", "", ez);
        }
    } else if (strcmp(method, "offset") == 0) {
        const char *names[64], *ids[64];
        const int n = plane_choices(doc, id, names, ids, 64);
        const char *base = sget(d, "base") ? sget(d, "base") : "XY";
        int bi = 0;
        for (int i = 0; i < n; ++i) {
            bi = strcmp(ids[i], base) == 0 ? i : bi;
        }
        const int nb = combo(app, "Base plane", "The plane it is offset from.", names, n, bi);
        if (nb != bi) {
            hem_design_op(app, "datum.update", params2("datum", id, "base", ids[nb]), NULL);
        }
        snprintf(key, sizeof key, "datum.%s.offset", id);
        if (text_field(app, "Offset", "Along the base's normal: 10 mm, width / 4", key,
                       sget(d, "offset"), out, sizeof out)) {
            hem_design_op(app, "datum.update", params2("datum", id, "offset", out), NULL);
        }
    } else {
        datum_vec(app, id, d, "p1", "Point 1", "m", zero);
        datum_vec(app, id, d, "p2", "Point 2", "m", strcmp(method, "two_points") == 0 ? ez : ex);
        if (strcmp(method, "three_points") == 0) {
            datum_vec(app, id, d, "p3", "Point 3", "m", ey);
        }
    }
    /* the world frame it is placed in */
    const char *names[HEM_MAX_REGIONS + 2];
    names[0] = "World";
    const int n = 1 + hem_inspect_names(doc, "frame", names + 1, HEM_MAX_REGIONS);
    const char *frame = sget(d, "frame") ? sget(d, "frame") : "";
    int fi = 0;
    for (int i = 1; i < n; ++i) {
        fi = strcmp(names[i], frame) == 0 ? i : fi;
    }
    const int nf = combo(app, "Frame", "The world frame it is placed in.", names, n, fi);
    if (nf != fi) {
        hem_design_op(app, "datum.update", params2("datum", id, "frame", nf ? names[nf] : ""),
                      NULL);
    }
    snprintf(key, sizeof key, "datum.%s.desc", id);
    if (text_field(app, "Description", NULL, key, sget(d, "description"), out, sizeof out)) {
        hem_design_op(app, "datum.update", params2("datum", id, "description", out), NULL);
    }
    nk_layout_row_dynamic(app->w->nk, S(HEM_UI_ROW), 1);
    if (button(app, "Delete datum", HEM_BTN_DANGER) &&
        hem_design_op(app, "datum.remove", params1("datum", id), NULL) == 0) {
        app->sel_index = hem_design_sel(1, -1);
    }
}

/* A row of a list in Properties that selects on click: 1 when it was chosen. */
static int pick_row(App *app, const char *text, int selected, unsigned color) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        /* scrolled out of view: it keeps its place in the Tab order, and screen readers and
         * agents still find it (marked off screen) and can choose it */
        int keyed = hem_ui_focus_widget(ctx, b, hem_theme_radius(HEM_UI_R_SM) * app->w->scale,
                                        app->w->scale);
        HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_TREE_ITEM, text, b);
        if (ak) {
            ak->selected = (unsigned char)selected;
            ak->actions |= HEM_A11Y_ACT_CLICK;
            keyed |= hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
        }
        return keyed;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const int hover = nk_input_is_mouse_hovering_rect(&ctx->input, b);
    if (selected || hover) {
        nk_fill_rect(cv, b, hem_theme_radius(HEM_UI_R_SM) * app->w->scale,
                     hem_nk(selected ? HEM_COL_PRIMARY : HEM_COL_HOVER, 255));
    }
    char buf[256];
    snprintf(buf, sizeof buf, "%s", text);
    hem_ui_fit_text(ctx->style.font, buf, sizeof buf, b.w - S(HEM_UI_S2) * 2);
    hem_ui_text_bottom(cv, ctx->style.font, b.x + S(HEM_UI_S2),
                       b.y + (b.h + ctx->style.font->height) * 0.5f, buf,
                       selected ? HEM_COL_ON_PRIMARY : color);
    int keyed =
        hem_ui_focus_widget(ctx, b, hem_theme_radius(HEM_UI_R_SM) * app->w->scale, app->w->scale);
    HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_TREE_ITEM, text, b);
    if (ak) {
        ak->selected = (unsigned char)selected;
        ak->actions |= HEM_A11Y_ACT_CLICK;
        keyed |= hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
    }
    return hem_ui_clicked(ctx, b) || keyed;
}

static int picked(const HemDesignUi *d, const char *id) {
    for (int i = 0; id && i < d->n_picks; ++i) {
        if (strcmp(d->picks[i], id) == 0) {
            return 1;
        }
    }
    return 0;
}

static int in_ids(const cJSON *arr, const char *id) {
    const cJSON *x;
    cJSON_ArrayForEach(x, arr) {
        if (cJSON_IsString(x) && id && strcmp(x->valuestring, id) == 0) {
            return 1;
        }
    }
    return 0;
}

static void entity_editor(App *app, const cJSON *sk, const cJSON *e) {
    const char *sid = sget(sk, "id"), *eid = sget(e, "id");
    if (!sid || !eid) {
        return;
    }
    char path[160], out[512], key[160];
    const char *kind = sget(e, "kind") ? sget(e, "kind") : "";
    snprintf(key, sizeof key, "ent.%s.name", eid);
    if (text_field(app, "Name", NULL, key, sname(e), out, sizeof out)) {
        cJSON *p = cJSON_CreateObject();
        snprintf(path, sizeof path, "sketches/%s/entities/%s/name", sid, eid);
        cJSON_AddStringToObject(p, "path", path);
        cJSON_AddStringToObject(p, "value", out);
        hem_design_op(app, "property.set", p, NULL);
    }
    kv(app, "Kind", kind);
    nk_layout_row_dynamic(app->w->nk, S(HEM_UI_ROW), 1);
    int cons = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "construction"));
    if (hem_ui_toggle(app->w->nk, "Construction geometry", &cons, app->w->scale)) {
        cJSON *p = params2("sketch", sid, "entity", eid);
        cJSON_AddBoolToObject(p, "construction", cons);
        hem_design_op(app, "sketch.set_construction", p, NULL);
    }
    if (strcmp(kind, "point") == 0) {
        const cJSON *at = cJSON_GetObjectItemCaseSensitive(e, "at");
        double xy[2] = {cJSON_GetArrayItem(at, 0) ? cJSON_GetArrayItem(at, 0)->valuedouble : 0.0,
                        cJSON_GetArrayItem(at, 1) ? cJSON_GetArrayItem(at, 1)->valuedouble : 0.0};
        snprintf(key, sizeof key, "ent.%s.x", eid);
        int ch = number(app, "X", key, &xy[0], "m", -1e12, 1e12);
        snprintf(key, sizeof key, "ent.%s.y", eid);
        ch |= number(app, "Y", key, &xy[1], "m", -1e12, 1e12);
        if (ch) {
            cJSON *p = params2("sketch", sid, "point", eid);
            cJSON_AddItemToObject(p, "to", cJSON_CreateDoubleArray(xy, 2));
            hem_design_op(app, "sketch.move_point", p, NULL);
        }
    } else if (strcmp(kind, "circle") == 0 || strcmp(kind, "ellipse") == 0) {
        const cJSON *r = cJSON_GetObjectItemCaseSensitive(e, "radius");
        double v = cJSON_IsNumber(r) ? r->valuedouble : 0.0;
        snprintf(key, sizeof key, "ent.%s.r", eid);
        if (number(app, strcmp(kind, "circle") == 0 ? "Radius" : "Minor semi-axis", key, &v, "m",
                   1e-12, 1e12)) {
            cJSON *p = cJSON_CreateObject();
            snprintf(path, sizeof path, "sketches/%s/entities/%s/radius", sid, eid);
            cJSON_AddStringToObject(p, "path", path);
            cJSON_AddNumberToObject(p, "value", v);
            hem_design_op(app, "property.set", p, NULL);
        }
    } else if (strcmp(kind, "spline") == 0) {
        const cJSON *dg = cJSON_GetObjectItemCaseSensitive(e, "degree");
        double v = cJSON_IsNumber(dg) ? dg->valuedouble : 3.0;
        snprintf(key, sizeof key, "ent.%s.deg", eid);
        if (number(app, "Degree", key, &v, "", 1, 15)) {
            cJSON *p = cJSON_CreateObject();
            snprintf(path, sizeof path, "sketches/%s/entities/%s/degree", sid, eid);
            cJSON_AddStringToObject(p, "path", path);
            cJSON_AddNumberToObject(p, "value", floor(v + 0.5));
            hem_design_op(app, "property.set", p, NULL);
        }
    }
    if (strcmp(kind, "point") != 0) {
        char buf[300] = "Points: ";
        const cJSON *q;
        int k = 0;
        cJSON_ArrayForEach(q, cJSON_GetObjectItemCaseSensitive(e, "points")) {
            const size_t l = strlen(buf);
            snprintf(buf + l, sizeof buf - l, "%s%s", k++ ? ", " : "",
                     cJSON_IsString(q)
                         ? sname(hem_design_find(cJSON_GetObjectItemCaseSensitive(sk, "entities"),
                                                 q->valuestring))
                         : "?");
        }
        note(app, buf, HEM_COL_TEXT_DIM);
    }
    nk_layout_row_dynamic(app->w->nk, S(HEM_UI_ROW), 1);
    if (button(app, "Delete geometry", HEM_BTN_DANGER) &&
        hem_design_op(app, "sketch.remove_entity", params2("sketch", sid, "entity", eid), NULL) ==
            0) {
        app->design.n_picks = 0;
    }
}

static void constraint_editor(App *app, const cJSON *sk, const cJSON *k) {
    const char *sid = sget(sk, "id"), *kid = sget(k, "id");
    if (!sid || !kid) {
        return;
    }
    const int kind = hem_sketch_con_from_name(sget(k, "kind"));
    char out[512], key[160];
    if (kind >= 0 && hem_design_con_is_dimension((HemSkCon)kind)) {
        snprintf(key, sizeof key, "con.%s.value", kid);
        if (text_field(app, "Value", "An expression with units: 25 mm, width / 2, 30 deg", key,
                       sget(k, "value"), out, sizeof out)) {
            cJSON *p = params2("sketch", sid, "constraint", kid);
            cJSON_AddStringToObject(p, "value", out);
            hem_design_op(app, "sketch.set_dimension", p, NULL);
        }
        nk_layout_row_dynamic(app->w->nk, S(HEM_UI_ROW), 1);
        int driving = !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(k, "driving"));
        if (hem_ui_toggle(app->w->nk, "Driving (off: it only measures)", &driving, app->w->scale)) {
            cJSON *p = params2("sketch", sid, "constraint", kid);
            cJSON_AddBoolToObject(p, "driving", driving);
            hem_design_op(app, "sketch.set_dimension", p, NULL);
        }
    }
    nk_layout_row_dynamic(app->w->nk, S(HEM_UI_ROW), 1);
    if (button(app, "Delete constraint", HEM_BTN_DANGER) &&
        hem_design_op(app, "sketch.remove_constraint", params2("sketch", sid, "constraint", kid),
                      NULL) == 0) {
        app->design.constraint[0] = 0;
    }
}

static void sketch_page(App *app, const cJSON *doc, const cJSON *sk) {
    struct nk_context *ctx = app->w->nk;
    HemDesignUi *d = &app->design;
    const char *id = sget(sk, "id") ? sget(sk, "id") : "";
    if (strcmp(d->sketch, id) != 0) { /* another sketch: its own picks */
        snprintf(d->sketch, sizeof d->sketch, "%s", id);
        d->n_picks = 0;
        d->constraint[0] = 0;
    }
    char out[512], key[160], buf[256];
    {
        const int open = strcmp(d->editing, id) == 0;
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        if (button(app, open ? "Finish sketch" : "Edit sketch",
                   open ? HEM_BTN_SECONDARY : HEM_BTN_PRIMARY)) {
            if (open) {
                hem_sketch_finish(app);
            } else {
                hem_sketch_edit(app, id);
            }
        }
    }
    snprintf(key, sizeof key, "sk.%s.name", id);
    if (text_field(app, "Name", NULL, key, sname(sk), out, sizeof out)) {
        hem_design_op(app, "sketch.rename", params2("sketch", id, "name", out), NULL);
    }
    const char *names[64], *ids[64];
    const int n = plane_choices(doc, NULL, names, ids, 64);
    const char *plane = sget(sk, "plane") ? sget(sk, "plane") : "XY";
    int pi = 0;
    for (int i = 0; i < n; ++i) {
        pi = strcmp(ids[i], plane) == 0 ? i : pi;
    }
    const int np = combo(app, "Plane", "XY, YZ, ZX or a plane datum.", names, n, pi);
    if (np != pi) {
        hem_design_op(app, "sketch.set_plane", params2("sketch", id, "plane", ids[np]), NULL);
    }
    /* status in words and the state behind it (never colour alone) */
    unsigned col;
    status_text(sk, buf, sizeof buf, &col);
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
    hem_ui_tag(ctx, buf, col, 0, app->w->scale);
    const cJSON *solve = cJSON_GetObjectItemCaseSensitive(sk, "solve");
    const cJSON *ents = cJSON_GetObjectItemCaseSensitive(sk, "entities");
    const cJSON *cons = cJSON_GetObjectItemCaseSensitive(sk, "constraints");
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
    hem_ui_toggle(ctx, "Show free points", &d->show_free, app->w->scale);
    if (d->show_free) {
        char fr[400] = "";
        const cJSON *f;
        cJSON_ArrayForEach(f, cJSON_GetObjectItemCaseSensitive(solve, "free")) {
            const size_t l = strlen(fr);
            const cJSON *dof = cJSON_GetObjectItemCaseSensitive(f, "dof");
            snprintf(fr + l, sizeof fr - l, "%s%s (%d)",
                     l ? ", " : "Free: ", sname(hem_design_find(ents, sget(f, "entity"))),
                     cJSON_IsNumber(dof) ? dof->valueint : 0);
        }
        note(app, fr[0] ? fr : "No free geometry", HEM_COL_TEXT_DIM);
    }
    /* constraints and dimensions */
    snprintf(buf, sizeof buf, "Constraints and dimensions  \xc2\xb7  %d", cJSON_GetArraySize(cons));
    caption(app, buf);
    const cJSON *k;
    cJSON_ArrayForEach(k, cons) {
        const char *kid = sget(k, "id") ? sget(k, "id") : "";
        const int conflict = in_ids(cJSON_GetObjectItemCaseSensitive(solve, "conflicting"), kid);
        const int redundant = in_ids(cJSON_GetObjectItemCaseSensitive(solve, "redundant"), kid);
        char of[160] = "";
        const cJSON *r;
        cJSON_ArrayForEach(r, cJSON_GetObjectItemCaseSensitive(k, "of")) {
            const size_t l = strlen(of);
            snprintf(of + l, sizeof of - l, "%s%s", l ? ", " : "",
                     cJSON_IsString(r) ? sname(hem_design_find(ents, r->valuestring)) : "?");
        }
        const int kind = hem_sketch_con_from_name(sget(k, "kind"));
        char val[96] = "";
        if (kind >= 0 && hem_design_con_is_dimension((HemSkCon)kind)) {
            const cJSON *m = cJSON_GetObjectItemCaseSensitive(k, "measured");
            char mt[48] = "";
            if (cJSON_IsNumber(m)) {
                hem_design_format(m->valuedouble, hem_design_con_qty((HemSkCon)kind), mt,
                                  sizeof mt);
            }
            const int driven = cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(k, "driving"));
            snprintf(val, sizeof val, " = %s%s",
                     driven || !sget(k, "value") ? mt : sget(k, "value"),
                     driven ? " (driven)" : "");
        }
        snprintf(buf, sizeof buf, "%s  \xc2\xb7  %s %s%s%s", sname(k), sget(k, "kind"), of, val,
                 conflict ? "  \xc2\xb7  Conflicting" : (redundant ? "  \xc2\xb7  Redundant" : ""));
        if (pick_row(app, buf, strcmp(d->constraint, kid) == 0,
                     conflict ? HEM_COL_ALERT : (redundant ? HEM_COL_WARN : HEM_COL_TEXT))) {
            snprintf(d->constraint, sizeof d->constraint, "%s",
                     strcmp(d->constraint, kid) == 0 ? "" : kid);
            d->n_picks = 0;
        }
        if (strcmp(d->constraint, kid) == 0) {
            constraint_editor(app, sk, k);
        }
    }
    /* geometry */
    snprintf(buf, sizeof buf, "Geometry  \xc2\xb7  %d", cJSON_GetArraySize(ents));
    caption(app, buf);
    const cJSON *e;
    cJSON_ArrayForEach(e, ents) {
        const char *eid = sget(e, "id") ? sget(e, "id") : "";
        int free_dof = 0;
        const cJSON *f;
        cJSON_ArrayForEach(f, cJSON_GetObjectItemCaseSensitive(solve, "free")) {
            const char *fe = sget(f, "entity");
            const cJSON *dof = cJSON_GetObjectItemCaseSensitive(f, "dof");
            if (fe && strcmp(fe, eid) == 0 && cJSON_IsNumber(dof)) {
                free_dof = dof->valueint;
            }
        }
        snprintf(buf, sizeof buf, "%s  \xc2\xb7  %s%s%s", sname(e), sget(e, "kind"),
                 cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "construction"))
                     ? ", construction"
                     : "",
                 free_dof ? ", free" : "");
        const int sel = picked(d, eid);
        if (pick_row(app, buf, sel, HEM_COL_TEXT)) {
            if (sel) {
                for (int i = 0; i < d->n_picks; ++i) {
                    if (strcmp(d->picks[i], eid) == 0) {
                        memmove(d->picks[i], d->picks[i + 1],
                                (size_t)(d->n_picks - i - 1) * sizeof d->picks[0]);
                        --d->n_picks;
                        break;
                    }
                }
            } else if (d->n_picks < HEM_DESIGN_MAX_PICKS) {
                /* Shift or Cmd/Ctrl adds to the picks, as in lists everywhere */
                const int add = nk_input_is_key_down(&ctx->input, NK_KEY_SHIFT) ||
                                nk_input_is_key_down(&ctx->input, NK_KEY_CTRL);
                if (!add) {
                    d->n_picks = 0;
                }
                snprintf(d->picks[d->n_picks++], sizeof d->picks[0], "%s", eid);
            }
            d->constraint[0] = 0;
        }
        if (d->n_picks == 1 && strcmp(d->picks[0], eid) == 0) {
            entity_editor(app, sk, e);
        }
    }
    if (d->n_picks > 1) {
        snprintf(buf, sizeof buf, "%d entities picked: the design tools list what takes them",
                 d->n_picks);
        note(app, buf, HEM_COL_TEXT_DIM);
    }
    snprintf(key, sizeof key, "sk.%s.desc", id);
    if (text_field(app, "Description", NULL, key, sget(sk, "description"), out, sizeof out)) {
        cJSON *p = cJSON_CreateObject();
        char path[96];
        snprintf(path, sizeof path, "sketches/%s/description", id);
        cJSON_AddStringToObject(p, "path", path);
        cJSON_AddStringToObject(p, "value", out);
        hem_design_op(app, "property.set", p, NULL);
    }
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
    if (button(app, "Solve again", HEM_BTN_SECONDARY)) {
        hem_design_op(app, "sketch.solve", params1("sketch", id), NULL);
    }
    if (button(app, "Delete sketch", HEM_BTN_DANGER) &&
        hem_design_op(app, "sketch.remove", params1("sketch", id), NULL) == 0) {
        app->sel_index = hem_design_sel(2, -1);
        d->sketch[0] = 0;
    }
}

void hem_design_properties(App *app) {
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    if (!doc) {
        return;
    }
    const int l = hem_design_sel_list(app->sel_index), i = hem_design_sel_item(app->sel_index);
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, k_lists[l]);
    const cJSON *it = i >= 0 ? cJSON_GetArrayItem(list, i) : NULL;
    if (i < 0 || !it) {
        list_page(app, l, doc);
    } else if (l == 0) {
        variable_page(app, doc, it);
    } else if (l == 1) {
        datum_page(app, doc, it);
    } else {
        sketch_page(app, doc, it);
    }
    if (app->design.message[0]) {
        char msg[300];
        snprintf(msg, sizeof msg, "Not changed: %s", app->design.message);
        note(app, msg, HEM_COL_ALERT);
    }
    cJSON_Delete(doc);
    hem_design_tools(app);
}

/* ------------------------------------------------------------------ the design tools */

typedef struct Tool {
    const HemOperator *op;
    int con; /* sketch.constrain: the constraint kind it adds, else -1 */
    int relevant;
} Tool;

static const char *const k_con_titles[HEM_SKC_COUNT] = {"Coincident",
                                                        "Point on curve",
                                                        "Horizontal",
                                                        "Vertical",
                                                        "Parallel",
                                                        "Perpendicular",
                                                        "Collinear",
                                                        "Tangent",
                                                        "Curvature",
                                                        "Concentric",
                                                        "Equal",
                                                        "Symmetric",
                                                        "Midpoint",
                                                        "Fix",
                                                        "Distance",
                                                        "Horizontal distance",
                                                        "Vertical distance",
                                                        "Length",
                                                        "Radius",
                                                        "Diameter",
                                                        "Angle",
                                                        "Arc length"};

/* Default keys of the constraint tools (in the Sketch view and the Tools list). */
static const char *const k_con_keys[HEM_SKC_COUNT] = {
    "Shift+C", "Shift+O", "H",       "V",       "Shift+P", "Shift+N", "", "Shift+T",
    "",        "Shift+M", "=",       "Shift+S", "",        "Shift+F", "", "",
    "",        "Shift+D", "Shift+R", "",        "Shift+A", ""};

static void open_tool(App *app, const HemOperator *op, const cJSON *doc) {
    HemDesignUi *d = &app->design;
    snprintf(d->tool, sizeof d->tool, "%s", op->name);
    memset(d->form, 0, sizeof d->form);
    memset(d->form_on, 0, sizeof d->form_on);
    const HemOptionSet *set = hem_option_set_find(op->params);
    const int l = hem_design_sel_list(app->sel_index), i = hem_design_sel_item(app->sel_index);
    const cJSON *it =
        i >= 0 ? cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, k_lists[l]), i) : NULL;
    for (int k = 0; set && k < set->count && k < HEM_DESIGN_FORM_MAX; ++k) {
        const HemOption *o = &set->options[k];
        if (o->def_str) {
            snprintf(d->form[k], sizeof d->form[k], "%s", o->def_str);
        }
        if (strcmp(o->key, "sketch") == 0 && it && l == 2) {
            snprintf(d->form[k], sizeof d->form[k], "%s", sname(it));
        } else if ((strcmp(o->key, "of") == 0 || strcmp(o->key, "entity") == 0) && d->n_picks) {
            cJSON *arr = cJSON_CreateArray();
            const cJSON *ents = it ? cJSON_GetObjectItemCaseSensitive(it, "entities") : NULL;
            for (int p = 0; p < d->n_picks; ++p) {
                cJSON_AddItemToArray(arr,
                                     cJSON_CreateString(sname(hem_design_find(ents, d->picks[p]))));
            }
            char *t = cJSON_PrintUnformatted(arr);
            snprintf(d->form[k], sizeof d->form[k], "%s", t ? t : "");
            cJSON_free(t);
            cJSON_Delete(arr);
        } else if (strcmp(o->key, "constraint") == 0 && d->constraint[0] && it) {
            snprintf(d->form[k], sizeof d->form[k], "%s",
                     sname(hem_design_find(cJSON_GetObjectItemCaseSensitive(it, "constraints"),
                                           d->constraint)));
        } else if (strcmp(o->key, "variable") == 0 && it && l == 0) {
            snprintf(d->form[k], sizeof d->form[k], "%s", sname(it));
        } else if (strcmp(o->key, "name") == 0 && it && l == 0 &&
                   strcmp(op->name, "variable.set") == 0) {
            snprintf(d->form[k], sizeof d->form[k], "%s", sname(it));
        } else if (strcmp(o->key, "datum") == 0 && it && l == 1) {
            snprintf(d->form[k], sizeof d->form[k], "%s", sname(it));
        } else if (strcmp(o->key, "point") == 0 && d->n_picks == 1 && it) {
            snprintf(d->form[k], sizeof d->form[k], "%s",
                     sname(hem_design_find(cJSON_GetObjectItemCaseSensitive(it, "entities"),
                                           d->picks[0])));
        }
    }
}

/* The form's parameters as JSON (caller deletes). */
static cJSON *form_params(const HemDesignUi *d, const HemOptionSet *set) {
    cJSON *p = cJSON_CreateObject();
    for (int k = 0; set && k < set->count && k < HEM_DESIGN_FORM_MAX; ++k) {
        const HemOption *o = &set->options[k];
        const char *t = d->form[k];
        if (o->type == HEM_OPT_BOOL) {
            if (d->form_on[k]) {
                cJSON_AddBoolToObject(p, o->key, d->form_on[k] == 1);
            }
            continue;
        }
        if (!t[0]) {
            continue;
        }
        switch (o->type) {
        case HEM_OPT_STRING:
        case HEM_OPT_ENUM:
        case HEM_OPT_NAME:
            cJSON_AddStringToObject(p, o->key, t);
            break;
        case HEM_OPT_NUMBER:
        case HEM_OPT_INTEGER:
            cJSON_AddNumberToObject(p, o->key, strtod(t, NULL));
            break;
        default: {
            cJSON *v = cJSON_Parse(t);
            cJSON_AddItemToObject(p, o->key, v ? v : cJSON_CreateString(t));
            break;
        }
        }
    }
    return p;
}

static void tool_form(App *app, const HemOperator *op) {
    HemDesignUi *d = &app->design;
    const HemOptionSet *set = hem_option_set_find(op->params);
    note(app, op->description, HEM_COL_TEXT_DIM);
    for (int k = 0; set && k < set->count && k < HEM_DESIGN_FORM_MAX; ++k) {
        const HemOption *o = &set->options[k];
        char lb[64];
        hem_option_label(o, lb, sizeof lb);
        if (o->type == HEM_OPT_ENUM) {
            const char *items[32];
            char bufs[32][64];
            const int nc = hem_option_choice_count(o);
            int ci = 0;
            for (int i = 0; i < nc && i < 32; ++i) {
                items[i] = hem_option_choice(o, i, bufs[i], sizeof bufs[i]);
                ci = strcmp(items[i], d->form[k]) == 0 ? i : ci;
            }
            const int ni = combo(app, lb, o->help, items, nc < 32 ? nc : 32, ci);
            if (nc > 0 && ni >= 0 && ni < nc && ni < 32) {
                snprintf(d->form[k], sizeof d->form[k], "%s", items[ni]);
            }
        } else if (o->type == HEM_OPT_BOOL) {
            static const char *const tri[3] = {"(default)", "Yes", "No"};
            const int ni = combo(app, lb, o->help, tri, 3, d->form_on[k]);
            d->form_on[k] = ni;
        } else {
            char key[96], out[256];
            snprintf(key, sizeof key, "tool.%s.%s", op->name, o->key);
            /* typed text is kept until Run; Enter also runs nothing on its own */
            const int mine = strcmp(d->edit_key, key) == 0;
            if (text_field(app, lb, o->help, key, d->form[k], out, sizeof out)) {
                snprintf(d->form[k], sizeof d->form[k], "%s", out);
            } else if (mine && d->edit_key[0]) {
                snprintf(d->form[k], sizeof d->form[k], "%.255s", d->edit_buf);
            }
        }
    }
    nk_layout_row_dynamic(app->w->nk, S(HEM_UI_ROW), 2);
    if (button(app, "Run", HEM_BTN_PRIMARY)) {
        d->edit_key[0] = 0;
        hem_design_op(app, op->name, form_params(d, set), NULL);
    }
    if (button(app, "Close", HEM_BTN_SECONDARY)) {
        d->tool[0] = 0;
    }
}

static int collect_tools(App *app, const cJSON *doc, Tool *out, int max) {
    char paths[HEM_DESIGN_MAX_PICKS][96];
    const char *ptrs[HEM_DESIGN_MAX_PICKS];
    const int np = hem_design_selection_paths(app, paths, HEM_DESIGN_MAX_PICKS);
    for (int i = 0; i < np; ++i) {
        ptrs[i] = paths[i];
    }
    const HemSelection sel = {ptrs, np};
    HemSkPick pick;
    const int npick = hem_sketch_selection_pick(&sel, doc, &pick, NULL, 0);
    int n = 0;
    for (int i = 0; i < hem_operator_count() && n < max; ++i) {
        const HemOperator *op = hem_operator_at(i);
        const char *cat = hem_operator_category(op);
        if (strcmp(cat, "sketch") != 0 && strcmp(cat, "datum") != 0 &&
            strcmp(cat, "variable") != 0) {
            continue;
        }
        if (hem_operator_flags(op) & HEM_OPF_INTERNAL) {
            continue;
        }
        if (strcmp(op->name, "sketch.constrain") == 0) {
            /* one tool per constraint kind that takes the picked geometry */
            for (int k = 0; k < HEM_SKC_COUNT && n < max; ++k) {
                if (npick > 0 && hem_sketch_con_accepts((HemSkCon)k, &pick)) {
                    out[n++] = (Tool){op, k, 1};
                }
            }
            if (n < max) {
                out[n++] = (Tool){op, -1, 0};
            }
            continue;
        }
        out[n++] = (Tool){op, -1, hem_operator_relevant(op, &sel, doc)};
    }
    return n;
}

static int key_matches(const char *k, int key, int shift) {
    const int ks = strncmp(k, "Shift+", 6) == 0;
    const char *c = ks ? k + 6 : k;
    return c[0] && !c[1] && key == (unsigned char)c[0] && ks == shift;
}

/* Run a constraint of `kind` on the picked geometry. 0, or -1 (the reason in the message). */
static int constrain_picks(App *app, int kind) {
    HemDesignUi *d = &app->design;
    cJSON *p = params2("sketch", d->sketch, "kind", hem_sketch_con_name((HemSkCon)kind));
    cJSON *of = cJSON_AddArrayToObject(p, "of");
    for (int k = 0; k < d->n_picks; ++k) {
        cJSON_AddItemToArray(of, cJSON_CreateString(d->picks[k]));
    }
    const int rc = hem_design_op(app, "sketch.constrain", p, NULL);
    if (rc == 0) {
        d->n_picks = 0;
    }
    return rc;
}

/* Does a constraint of `kind` take the picked geometry? */
int hem_design_con_fits(App *app, int kind) {
    HemDesignUi *d = &app->design;
    if (d->n_picks == 0 || kind < 0 || kind >= HEM_SKC_COUNT) {
        return 0;
    }
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    char paths[HEM_DESIGN_MAX_PICKS][96];
    const char *ptrs[HEM_DESIGN_MAX_PICKS];
    int np = 0;
    for (; np < d->n_picks; ++np) {
        snprintf(paths[np], sizeof paths[np], "sketches/%s/entities/%s", d->sketch, d->picks[np]);
        ptrs[np] = paths[np];
    }
    const HemSelection sel = {ptrs, np};
    HemSkPick pick;
    const int ok = hem_sketch_selection_pick(&sel, doc, &pick, NULL, 0) > 0 &&
                   hem_sketch_con_accepts((HemSkCon)kind, &pick);
    cJSON_Delete(doc);
    return ok;
}

int hem_design_constrain(App *app, int kind) {
    if (!hem_design_con_fits(app, kind)) {
        snprintf(app->design.message, sizeof app->design.message,
                 "%s does not take the geometry picked", hem_design_con_title(kind));
        return -1;
    }
    return constrain_picks(app, kind);
}

const char *hem_design_con_title(int kind) {
    return kind >= 0 && kind < HEM_SKC_COUNT ? k_con_titles[kind] : "";
}

const char *hem_design_con_key(int kind) {
    return kind >= 0 && kind < HEM_SKC_COUNT ? k_con_keys[kind] : "";
}

int hem_design_constraint_key(App *app, int key, int shift) {
    HemDesignUi *d = &app->design;
    for (int k = 0; k < HEM_SKC_COUNT; ++k) {
        if (!key_matches(k_con_keys[k], key, shift)) {
            continue;
        }
        cJSON *doc = hem_inspect_doc(&app->sim.scene);
        char paths[HEM_DESIGN_MAX_PICKS][96];
        const char *ptrs[HEM_DESIGN_MAX_PICKS];
        int np = 0;
        for (; np < d->n_picks; ++np) {
            snprintf(paths[np], sizeof paths[np], "sketches/%s/entities/%s", d->sketch,
                     d->picks[np]);
            ptrs[np] = paths[np];
        }
        const HemSelection sel = {ptrs, np};
        HemSkPick pick;
        const int ok = hem_sketch_selection_pick(&sel, doc, &pick, NULL, 0) > 0 &&
                       hem_sketch_con_accepts((HemSkCon)k, &pick);
        cJSON_Delete(doc);
        if (ok) {
            (void)constrain_picks(app, k);
        } else {
            snprintf(d->message, sizeof d->message, "%s does not take the geometry picked",
                     k_con_titles[k]);
        }
        return 1;
    }
    return 0;
}

/* The Sketch view's tools, while a sketch is open in it, in the toolbar's groups (DESIGN.md
 * "Sketcher"): Draw; Constrain, the constraints that take the selection first; Edit, the
 * editing tools that take it first and the rest dimmed. */
void hem_design_sketch_groups(App *app) {
    HemDesignUi *d = &app->design;
    char row[160];
    caption(app, "Draw");
    static const int draw[9] = {HEM_SKT_SELECT,    HEM_SKT_LINE,   HEM_SKT_POLYLINE,
                                HEM_SKT_RECTANGLE, HEM_SKT_CIRCLE, HEM_SKT_ARC,
                                HEM_SKT_ELLIPSE,   HEM_SKT_SPLINE, HEM_SKT_POINT};
    for (int i = 0; i < 9; ++i) {
        const int t = draw[i];
        snprintf(row, sizeof row, "%s  \xc2\xb7  %s", hem_sketch_tool_name(t),
                 hem_sketch_tool_key(t));
        if (pick_row(app, row, d->draw_tool == t, HEM_COL_TEXT)) {
            hem_sketch_set_tool(app, t);
        }
        if (d->draw_tool == t && t != HEM_SKT_SELECT) {
            note(app, hem_sketch_tool_help(t), HEM_COL_TEXT_DIM);
        }
    }
    nk_layout_row_dynamic(app->w->nk, S(HEM_UI_ROW), 1);
    hem_ui_toggle(app->w->nk, "Construction geometry (X)", &d->construction, app->w->scale);
    caption(app, "Constrain");
    int fitting = 0;
    for (int k = 0; k < HEM_SKC_COUNT; ++k) {
        /* the dimensions are under Dimension */
        if (hem_design_con_is_dimension((HemSkCon)k) || !hem_design_con_fits(app, k)) {
            continue;
        }
        ++fitting;
        snprintf(row, sizeof row, "%s%s%s", k_con_titles[k], k_con_keys[k][0] ? "  \xc2\xb7  " : "",
                 k_con_keys[k]);
        if (pick_row(app, row, 0, HEM_COL_TEXT)) {
            (void)constrain_picks(app, k);
        }
    }
    if (!fitting) {
        note(app, "Select a curve or point to see the constraints that fit it.", HEM_COL_TEXT_DIM);
    }
    if (pick_row(app, "Dimension  \xc2\xb7  D", d->draw_tool == HEM_SKT_DIMENSION, HEM_COL_TEXT)) {
        (void)hem_sketch_view_key(app, 'D', 0);
    }
    caption(app, "Edit");
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < hem_sketch_edit_count(); ++i) {
            const int fits = hem_sketch_edit_fits(app, i);
            if (fits != (pass == 0)) {
                continue;
            }
            const char *key = hem_sketch_edit_key(i);
            snprintf(row, sizeof row, "%s%s%s%s", hem_sketch_edit_title(i),
                     key[0] ? "  \xc2\xb7  " : "", key,
                     fits ? "" : "  \xc2\xb7  needs a selection");
            if (pick_row(app, row, 0, fits ? HEM_COL_TEXT : HEM_COL_TEXT_DIM)) {
                hem_sketch_edit_pick(app, i);
            }
        }
    }
    nk_layout_row_dynamic(app->w->nk, S(HEM_UI_ROW), 1);
    if (button(app, "Finish sketch  \xc2\xb7  Esc", HEM_BTN_SECONDARY)) {
        hem_sketch_finish(app);
    }
}

void hem_design_tools(App *app) {
    struct nk_context *ctx = app->w->nk;
    HemDesignUi *d = &app->design;
    cJSON *doc = hem_inspect_doc(&app->sim.scene);
    if (!doc) {
        return;
    }
    Tool tools[96];
    const int n = collect_tools(app, doc, tools, 96);
    if (hem_sketch_editing(app)) {
        hem_design_sketch_groups(app);
    }
    caption(app, "Design tools");
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) {
            caption(app, "Other design tools");
        }
        for (int i = 0; i < n; ++i) {
            const Tool *t = &tools[i];
            if (t->relevant != (pass == 0)) {
                continue;
            }
            char row[200];
            const char *title = t->con >= 0 ? k_con_titles[t->con] : t->op->title;
            const char *key = t->con >= 0 ? k_con_keys[t->con] : hem_operator_shortcut(t->op);
            snprintf(row, sizeof row, "%s%s%s", title, key[0] ? "  \xc2\xb7  " : "", key);
            const int open = t->con < 0 && strcmp(d->tool, t->op->name) == 0;
            if (pick_row(app, row, open, pass == 0 ? HEM_COL_TEXT : HEM_COL_TEXT_DIM)) {
                if (t->con >= 0) {
                    (void)constrain_picks(app, t->con); /* on the picked geometry: one click */
                } else if (open) {
                    d->tool[0] = 0;
                } else {
                    open_tool(app, t->op, doc);
                }
            }
            if (open) {
                tool_form(app, t->op);
            }
        }
    }
    (void)ctx;
    cJSON_Delete(doc);
}
