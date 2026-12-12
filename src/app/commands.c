/*
 * Commands that act at a place: rename an item, hide or isolate objects in the 3D view, add a
 * probe or turn the slice where the pointer is, copy values and log lines, clear the log,
 * collapse a panel. The menus, the context menus, the keys and the agent link (app_control)
 * all call these, so each does the same wherever it is started from.
 */
#include "app/app.h"
#include "app/theme.h"
#include "hem/hem.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ names */

/* The name of item `index` of selection kind `sel_kind`, or NULL for none. */
static char *raw_name(HemScene *s, int sel_kind, int index) {
    if (index < 0) {
        return NULL;
    }
    switch (sel_kind) {
    case HEM_SEL_MATERIAL:
        return index < s->n_materials ? s->materials[index].name : NULL;
    case HEM_SEL_OBJECT:
        return index < s->n_shapes ? s->shapes[index].name : NULL;
    case HEM_SEL_SOURCE:
        return index < s->n_sources ? s->sources[index].name : NULL;
    case HEM_SEL_PROBE:
        return index < s->n_probes ? s->probes[index].name : NULL;
    case HEM_SEL_SPECIES:
        return s->particles && index < s->particles->n_species ? s->particles->species[index].name
                                                               : NULL;
    case HEM_SEL_PSOURCE:
        return s->particles && index < s->particles->n_sources ? s->particles->sources[index].name
                                                               : NULL;
    default:
        return NULL;
    }
}

/* The same, NULL for the built-in materials too (they keep their names). */
static char *item_name(HemScene *s, int sel_kind, int index) {
    return sel_kind == HEM_SEL_MATERIAL && index < 2 ? NULL : raw_name(s, sel_kind, index);
}

int hem_app_can_rename(const App *app) {
    App *a = (App *)app; /* item_name does not change the scene */
    return app->sim.has_scene && !app->sim.sweep_active &&
           item_name(&a->sim.scene, app->sel_kind, app->sel_index) != NULL;
}

void hem_app_rename_start(App *app) {
    const char *name = item_name(&app->sim.scene, app->sel_kind, app->sel_index);
    if (!app->sim.has_scene || app->sim.sweep_active || !name) {
        return;
    }
    app->rename_kind = app->sel_kind;
    app->rename_index = app->sel_index;
    snprintf(app->rename_buf, sizeof app->rename_buf, "%s", name);
    app->rename_focus = 1;
    app->start_open = 0;
    if (app->focus) {
        hem_app_toggle_focus(app); /* the Properties panel shows the field */
    }
    if (app->w->layout->left != HEM_PANEL_OPEN) {
        hem_app_set_panel(app, 0, HEM_PANEL_OPEN);
    }
}

int hem_app_rename(App *app, int sel_kind, int index, const char *name, char *err,
                   size_t err_size) {
    HemScene *s = &app->sim.scene;
    char *cur = app->sim.has_scene ? item_name(s, sel_kind, index) : NULL;
    if (!cur) {
        snprintf(err, err_size, "no such item to rename");
        return -1;
    }
    if (!name || !name[0] || strlen(name) >= HEM_NAME_MAX) {
        snprintf(err, err_size, "a name needs 1 to %d characters", HEM_NAME_MAX - 1);
        return -1;
    }
    if (strcmp(cur, name) == 0) {
        return 0;
    }
    const char *other;
    for (int i = 0; (other = raw_name(s, sel_kind, i)) != NULL; ++i) {
        if (i != index && strcmp(other, name) == 0) {
            snprintf(err, err_size, "the name '%.60s' is taken", name);
            return -1;
        }
    }
    if (sel_kind == HEM_SEL_OBJECT) { /* hidden by name: the new name stays hidden */
        HemPrefs *p = &app->prefs;
        for (int i = 0; i < p->n_hidden; ++i) {
            if (strcmp(p->hidden[i], cur) == 0) {
                snprintf(p->hidden[i], sizeof p->hidden[i], "%s", name);
                hem_prefs_save(p);
            }
        }
    }
    snprintf(cur, HEM_NAME_MAX, "%s", name);
    app->scene_dirty = 1;
    return 0;
}

void hem_app_rename_commit(App *app) {
    if (!app->rename_kind) {
        return;
    }
    char err[160] = "";
    if (hem_app_rename(app, app->rename_kind, app->rename_index, app->rename_buf, err,
                       sizeof err) != 0) {
        hem_app_notice(app, HEM_COL_WARN, "%s", err);
    }
    app->rename_kind = 0;
}

/* ------------------------------------------------------------------ visibility */

static int hidden_slot(const HemPrefs *p, const char *name) {
    for (int i = 0; i < p->n_hidden; ++i) {
        if (strcmp(p->hidden[i], name) == 0) {
            return i;
        }
    }
    return -1;
}

static void set_hidden(HemPrefs *p, const char *name, int hide) {
    const int at = hidden_slot(p, name);
    if (hide && at < 0) {
        if (p->n_hidden == HEM_HIDDEN_MAX) { /* full: the oldest is shown again */
            memmove(p->hidden[0], p->hidden[1], sizeof p->hidden[0] * (HEM_HIDDEN_MAX - 1));
            p->n_hidden--;
        }
        snprintf(p->hidden[p->n_hidden++], sizeof p->hidden[0], "%s", name);
    } else if (!hide && at >= 0) {
        memmove(p->hidden[at], p->hidden[at + 1],
                sizeof p->hidden[0] * (size_t)(p->n_hidden - at - 1));
        p->n_hidden--;
    }
}

int hem_app_object_hidden(const App *app, int i) {
    const HemScene *s = &app->sim.scene;
    return app->sim.has_scene && i >= 0 && i < s->n_shapes &&
           hidden_slot(&app->prefs, s->shapes[i].name) >= 0;
}

int hem_app_hidden_count(const App *app) {
    int n = 0;
    for (int i = 0; app->sim.has_scene && i < app->sim.scene.n_shapes; ++i) {
        n += hem_app_object_hidden(app, i);
    }
    return n;
}

int hem_app_visibility(App *app, HemVisibility op, int object) {
    HemScene *s = &app->sim.scene;
    HemPrefs *p = &app->prefs;
    if (op == HEM_VIS_SHOW_ALL) {
        for (int i = 0; app->sim.has_scene && i < s->n_shapes; ++i) {
            set_hidden(p, s->shapes[i].name, 0);
        }
    } else if (!app->sim.has_scene || object < 0 || object >= s->n_shapes) {
        return -1;
    } else if (op == HEM_VIS_ISOLATE) {
        for (int i = 0; i < s->n_shapes; ++i) {
            set_hidden(p, s->shapes[i].name, i != object);
        }
    } else {
        set_hidden(p, s->shapes[object].name, op == HEM_VIS_HIDE);
    }
    hem_prefs_save(p);
    hem_app_hidden_sync(app);
    return 0;
}

void hem_app_hidden_sync(App *app) {
    const int n = app->sim.has_scene ? app->sim.scene.n_shapes : 0;
    if (n > app->hidden_n || !app->hidden) {
        unsigned char *h = (unsigned char *)realloc(app->hidden, (size_t)(n > 0 ? n : 1));
        if (!h) {
            app->w->v3d.hidden = NULL;
            app->w->v3d.n_hidden = 0;
            return;
        }
        app->hidden = h;
    }
    app->hidden_n = n > app->hidden_n ? n : app->hidden_n;
    for (int i = 0; i < n; ++i) {
        app->hidden[i] = (unsigned char)hem_app_object_hidden(app, i);
    }
    app->w->v3d.hidden = app->hidden;
    app->w->v3d.n_hidden = n;
}

/* ------------------------------------------------------------------ probes and the slice */

int hem_app_probe_at(App *app, const double pos[3]) {
    HemSim *sim = &app->sim;
    if (!sim->has_scene || sim->sweep_active) {
        return -1;
    }
    const int before = sim->scene.n_probes;
    hem_app_add_item(app, HEM_ADD_PROBE);
    if (sim->scene.n_probes != before + 1) {
        return -1;
    }
    HemProbe *pr = &sim->scene.probes[sim->scene.n_probes - 1];
    for (int a = 0; a < 3; ++a) {
        pr->position[a] = pos[a];
    }
    app->sel_kind = HEM_SEL_PROBE;
    app->sel_index = sim->scene.n_probes - 1;
    app->start_open = 0;
    return 0;
}

void hem_app_slice_set(App *app, int axis, double position) {
    HemSim *sim = &app->sim;
    if (axis < 0 || axis > 2) {
        return;
    }
    app->w->view.axis = axis;
    if (!sim->has_setup) {
        app->w->view.index = 0;
        return;
    }
    const double cell[3] = {sim->setup.dx, sim->setup.dy, sim->setup.dz};
    const uint32_t nmax[3] = {sim->setup.nx, sim->setup.ny, sim->setup.nz};
    const long idx = lround((position - sim->setup.origin[axis]) / cell[axis]);
    app->w->view.index =
        (int)(idx < 0 ? 0 : (idx >= (long)nmax[axis] ? (long)nmax[axis] - 1 : idx));
}

int hem_app_selection_centre(const App *app, double c[3]) {
    const HemScene *s = &app->sim.scene;
    const int i = app->sel_index;
    if (!app->sim.has_scene || i < 0) {
        return 0;
    }
    if (app->sel_kind == HEM_SEL_OBJECT && i < s->n_shapes) {
        const HemShape *sh = &s->shapes[i];
        double mn[3], mx[3];
        if (sh->type == HEM_SHAPE_SPHERE || sh->type == HEM_SHAPE_CYLINDER) {
            for (int a = 0; a < 3; ++a) {
                mn[a] = mx[a] = sh->center[a];
            }
            if (sh->type == HEM_SHAPE_CYLINDER) {
                mx[sh->axis] += sh->height;
            }
        } else if (sh->type == HEM_SHAPE_MESH) {
            hem_mesh_raw_bounds(sh->mesh, mn, mx);
            for (int a = 0; a < 3; ++a) {
                mn[a] = mn[a] * sh->scale + sh->translate[a];
                mx[a] = mx[a] * sh->scale + sh->translate[a];
            }
        } else {
            for (int a = 0; a < 3; ++a) {
                mn[a] = sh->min[a];
                mx[a] = sh->max[a];
            }
        }
        for (int a = 0; a < 3; ++a) {
            c[a] = 0.5 * (mn[a] + mx[a]);
        }
        return 1;
    }
    if (app->sel_kind == HEM_SEL_SOURCE && i < s->n_sources) {
        memcpy(c, s->sources[i].position, 3 * sizeof(double));
        return 1;
    }
    if (app->sel_kind == HEM_SEL_PROBE && i < s->n_probes) {
        memcpy(c, s->probes[i].position, 3 * sizeof(double));
        return 1;
    }
    return 0;
}

int hem_app_slice_through_selection(App *app) {
    double c[3];
    if (!hem_app_selection_centre(app, c)) {
        return -1;
    }
    hem_app_slice_set(app, app->w->view.axis, c[app->w->view.axis]);
    return 0;
}

void hem_app_slice_across(App *app, const double pos[3]) {
    const int ua = app->w->view.axis == 0 ? 1 : 0; /* the plane's horizontal axis */
    hem_app_slice_set(app, ua, pos[ua]);
    if (app->w->view_mode != 3) {
        app->w->view_mode = 0;
    }
}

/* ------------------------------------------------------------------ the clipboard */

static const char *unit_of(int component) {
    return component == 7 || (component >= 3 && component < 6) ? "A/m" : "V/m";
}

void hem_app_copy_value(App *app) {
    static const char *const comps[8] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz", "|E|", "|H|"};
    if (!app->w->point_valid || !app->w->point_value_valid) {
        hem_app_notice(app, HEM_COL_WARN, "No field value under the pointer");
        return;
    }
    char text[256];
    const int c = app->w->view.component & 7;
    /* units-lint: ok: clipboard text keeps full precision in a form spreadsheets read */
    snprintf(text, sizeof text, "%s = %.6e %s at x = %.6e m, y = %.6e m, z = %.6e m", comps[c],
             (double)app->w->point_value, unit_of(c), app->w->point[0], app->w->point[1],
             app->w->point[2]);
    glfwSetClipboardString(app->w->window, text);
    hem_app_notice(app, HEM_COL_ACCENT, "Field value copied");
}

void hem_app_copy_probes(App *app) {
    const HemSim *sim = &app->sim;
    const HemFdtdSetup *g = &sim->setup;
    if (!sim->has_setup || g->nprobe == 0 || sim->probe_upto == 0) {
        hem_app_notice(app, HEM_COL_WARN, "No probe values yet: run first");
        return;
    }
    const size_t cap = 96 + (size_t)g->nprobe * 128;
    char *text = (char *)malloc(cap);
    if (!text) {
        return;
    }
    const uint32_t step = sim->probe_upto - 1;
    size_t n = (size_t)snprintf(text, cap, "probe\tcomponent\tvalue at step %u\tunit\n", step);
    for (uint32_t p = 0; p < g->nprobe && n < cap; ++p) {
        const int comp = (int)g->probe_comp[p];
        const double v = (double)sim->probe_hist[(size_t)step * g->nprobe + p];
        /* units-lint: ok: tab-separated clipboard rows for spreadsheets */
        n += (size_t)snprintf(text + n, cap - n, "%s\t%s\t%.6e\t%s\n", g->probe_name[p],
                              hem_component_name(g->probe_comp[p]), v,
                              comp >= HEM_HX ? "A/m" : "V/m");
    }
    glfwSetClipboardString(app->w->window, text);
    free(text);
    hem_app_notice(app, HEM_COL_ACCENT, "Probe values copied");
}

static size_t log_line_text(const HemLogLine *l, char *out, size_t size) {
    const int minutes = (int)(l->t / 60.0);
    const int n = snprintf(out, size, "[T+%02d:%06.3f] %s %s\n", minutes, l->t - 60.0 * minutes,
                           hem_log_level_tag(l->level), l->text);
    return n < 0 ? 0 : ((size_t)n < size ? (size_t)n : size - 1);
}

void hem_app_copy_log(App *app, int line) {
    hem_logbuf_snapshot(&app->log, &app->log_view);
    const HemLogView *lb = &app->log_view;
    if (lb->count == 0) {
        return;
    }
    const unsigned first = line >= 0 && (unsigned)line < lb->count ? (unsigned)line : 0;
    const unsigned last = line >= 0 && (unsigned)line < lb->count ? (unsigned)line : lb->count - 1;
    const size_t cap = (size_t)(last - first + 1) * (HEM_LOGBUF_TEXT + 40) + 1;
    char *text = (char *)malloc(cap);
    if (!text) {
        return;
    }
    size_t n = 0;
    text[0] = '\0';
    for (unsigned i = first; i <= last; ++i) {
        n += log_line_text(&lb->lines[i], text + n, cap - n);
    }
    glfwSetClipboardString(app->w->window, text);
    free(text);
    hem_app_notice(app, HEM_COL_ACCENT, first == last ? "Log line copied" : "Log copied");
}

void hem_app_clear_log(App *app) {
    hem_logbuf_clear(&app->log);
    hem_logbuf_snapshot(&app->log, &app->log_view);
    app->log_seen = app->log_view.serial;
}

/* ------------------------------------------------------------------ panels */

void hem_app_toggle_collapsed(App *app, int which) {
    const HemLayout *L = app->w->layout;
    const int cur = which == 0 ? L->left : (which == 1 ? L->right : L->log);
    hem_app_set_panel(app, which,
                      cur == HEM_PANEL_COLLAPSED ? HEM_PANEL_OPEN : HEM_PANEL_COLLAPSED);
}
