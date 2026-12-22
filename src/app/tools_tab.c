/*
 * The Tools tab's model (DESIGN.md "One tool, not a bundle", rule B; PLAN.md Phase 12g item
 * 12g.6): what is selected as document paths, picking a tool, its settings, OK and Cancel,
 * Recent tools and Favourites. The lists come from the tools registry (doc/tools.h); the panel
 * is drawn by panels.c (hem_tools_tab). A domain with interactive tools (the Sketcher) adds a
 * table of HemAppTool hooks to k_app_tool_tables.
 */
#include "app/app.h"
#include "app/inspect.h"
#include "app/sketch_view.h"
#include "app/theme.h"
#include "doc/tools.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ hooks */

/* Every domain's tool hooks: the Sketcher's (New sketch opens what it made). */
typedef const HemAppTool *(*AppToolTable)(int *count);
static const AppToolTable k_app_tool_tables[] = {hem_sketch_app_tools};

const HemAppTool *hem_app_tool_find(const char *op) {
    for (size_t t = 0; op && t < sizeof k_app_tool_tables / sizeof k_app_tool_tables[0]; ++t) {
        int n = 0;
        const HemAppTool *rows = k_app_tool_tables[t] ? k_app_tool_tables[t](&n) : NULL;
        for (int i = 0; rows && i < n; ++i) {
            if (strcmp(rows[i].op, op) == 0) {
                return &rows[i];
            }
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ the selection */

int hem_app_selection_paths(const App *app, const char **paths, int max, char *buf, size_t size) {
    if (!app->sim.has_scene || max < 1 || !buf || size < 2) {
        return 0;
    }
    const HemScene *s = &app->sim.scene;
    const int i = app->sel_index;
    const char *list = NULL, *name = NULL;
    switch (app->sel_kind) {
    case HEM_SEL_OBJECT:
        list = "objects", name = i >= 0 && i < s->n_shapes ? s->shapes[i].name : NULL;
        break;
    case HEM_SEL_MATERIAL:
        list = "materials", name = i >= 0 && i < s->n_materials ? s->materials[i].name : NULL;
        break;
    case HEM_SEL_SOURCE:
        list = "sources", name = i >= 0 && i < s->n_sources ? s->sources[i].name : NULL;
        break;
    case HEM_SEL_PROBE:
        list = "probes", name = i >= 0 && i < s->n_probes ? s->probes[i].name : NULL;
        break;
    case HEM_SEL_PORT:
        list = "ports", name = i >= 0 && i < s->n_ports ? s->ports[i].name : NULL;
        break;
    case HEM_SEL_MONITOR:
        list = "monitors", name = i >= 0 && i < s->n_monitors ? s->monitors[i].name : NULL;
        break;
    case HEM_SEL_SPECIES:
        list = "species";
        name = s->particles && i >= 0 && i < s->particles->n_species ? s->particles->species[i].name
                                                                     : NULL;
        break;
    case HEM_SEL_PSOURCE:
        list = "particle_sources";
        name = s->particles && i >= 0 && i < s->particles->n_sources ? s->particles->sources[i].name
                                                                     : NULL;
        break;
    case HEM_SEL_DESIGN: {
        /* a design list or item ("sketches/<id>"): New sketch and the sketch's own tools */
        char dp[1][96];
        if (hem_design_selection_paths(app, dp, 1) != 1) {
            return 0;
        }
        snprintf(buf, size, "%s", dp[0]);
        paths[0] = buf;
        return 1;
    }
    case HEM_SEL_WORLD: {
        const HemWorldPageInfo *pg = hem_world_page(hem_world_sel_page(i));
        const int e = hem_world_sel_entry(i);
        if (pg && pg->is_list && e >= 0) {
            snprintf(buf, size, "%s/%d", pg->key, e);
            paths[0] = buf;
            return 1;
        }
        return 0;
    }
    default:
        return 0;
    }
    if (!name || !name[0]) {
        return 0;
    }
    snprintf(buf, size, "%s/%s", list, name);
    paths[0] = buf;
    return 1;
}

/* ------------------------------------------------------------------ picking and running */

/* Fill a tool's parameters from the selection: the object it acts on, the path, the list
 * entry. */
static cJSON *params_from_selection(const App *app, const HemOperator *op) {
    cJSON *p = cJSON_CreateObject();
    const HemOptionSet *set = hem_option_set_find(op->params);
    const char *paths[1];
    char buf[160];
    if (!set || hem_app_selection_paths(app, paths, 1, buf, sizeof buf) != 1) {
        return p;
    }
    const char *slash = strchr(paths[0], '/');
    if (hem_option_find(set, "sketch") && strncmp(paths[0], "sketches/", 9) == 0 &&
        paths[0][9]) {
        char id[64]; /* the sketch itself, also when its geometry is picked */
        snprintf(id, sizeof id, "%s", paths[0] + 9);
        char *cut = strchr(id, '/');
        if (cut) {
            *cut = 0;
        }
        cJSON_AddStringToObject(p, "sketch", id);
    } else if (hem_option_find(set, "entity") && strncmp(paths[0], "objects/", 8) == 0) {
        cJSON_AddStringToObject(p, "entity", paths[0] + 8);
    } else if (hem_option_find(set, "region") && strncmp(paths[0], "regions/", 8) == 0) {
        cJSON *doc = hem_inspect_doc(&app->sim.scene);
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(hem_doc_get(doc, paths[0]), "name");
        if (cJSON_IsString(nm)) {
            cJSON_AddStringToObject(p, "region", nm->valuestring);
        }
        cJSON_Delete(doc);
    } else if (hem_option_find(set, "material") && strncmp(paths[0], "materials/", 10) == 0) {
        cJSON_AddStringToObject(p, "material", paths[0] + 10);
    } else if (hem_option_find(set, "path")) {
        cJSON_AddStringToObject(p, "path", paths[0]);
    } else if (hem_option_find(set, "list") && slash) {
        char list[64];
        snprintf(list, sizeof list, "%.*s", (int)(slash - paths[0]), paths[0]);
        cJSON_AddStringToObject(p, "list", list);
        if (hem_option_find(set, "name")) {
            cJSON_AddStringToObject(p, "name", slash + 1);
        }
    }
    return p;
}

int hem_app_tool_pick(App *app, const char *name) {
    const HemOperator *op = hem_operator_find(name);
    if (!op || !hem_tool_listed(op)) {
        hem_app_notice(app, HEM_COL_WARN, "No tool '%s'", name ? name : "");
        return -1;
    }
    if (!hem_app_cap_on(app, hem_operator_capability(op))) {
        char hint[96];
        hem_tool_off_hint(op, hint, sizeof hint);
        hem_app_notice(app, HEM_COL_WARN, "%s", hint);
        return -1;
    }
    hem_app_tool_cancel(app); /* one tool at a time */
    const HemAppTool *hook = hem_app_tool_find(op->name);
    if (hook && hook->start) {
        if (hook->start(app, op) != 0) {
            return -1;
        }
        app->tool_op = op;
        app->tool_params = NULL;
        return 0;
    }
    app->tool_op = op;
    app->tool_params = params_from_selection(app, op);
    app->tool_error[0] = '\0';
    app->prefs.side_tab = 1; /* its settings show in the Tools tab */
    if (app->w->layout->left != HEM_PANEL_OPEN) {
        hem_app_set_panel(app, 0, HEM_PANEL_OPEN);
    }
    return 0;
}

static void remember(App *app, const char *name) {
    int at = app->n_tool_recent;
    for (int i = 0; i < app->n_tool_recent; ++i) {
        if (strcmp(app->tool_recent[i], name) == 0) {
            at = i;
        }
    }
    if (at == app->n_tool_recent && app->n_tool_recent < 8) {
        ++app->n_tool_recent;
    }
    if (at >= 8) {
        at = 7;
    }
    for (int i = at; i > 0; --i) {
        memcpy(app->tool_recent[i], app->tool_recent[i - 1], sizeof app->tool_recent[i]);
    }
    snprintf(app->tool_recent[0], sizeof app->tool_recent[0], "%s", name);
}

int hem_app_tool_run(App *app, const char *name, const cJSON *params, cJSON **result, char *err,
                     size_t n) {
    if (!app->sim.has_scene) {
        snprintf(err, n, "open a scene or project first");
        return -1;
    }
    if (app->sim.sweep_active) {
        snprintf(err, n, "wait for the S-parameter sweep to finish");
        return -1;
    }
    const HemOperator *op = hem_operator_find(name);
    if (!op) {
        snprintf(err, n, "no operator '%s'", name ? name : "");
        return -1;
    }
    hem_history_track(&app->hist, &app->sim.scene); /* edits so far: a step of their own */
    if (hem_inspect_op(&app->sim.scene, name, params, result, err, n) != 0) {
        return -1;
    }
    hem_history_track(&app->hist, &app->sim.scene);
    app->scene_dirty = 1; /* the grid follows on Apply, as every edit */
    app->checks_frame = -1;
    remember(app, name);
    hem_app_caps_refresh(app);
    return 0;
}

int hem_app_tool_ok(App *app) {
    if (!app->tool_op) {
        return -1;
    }
    char err[256] = "";
    cJSON *res = NULL;
    if (hem_app_tool_run(app, app->tool_op->name, app->tool_params, &res, err, sizeof err) != 0) {
        snprintf(app->tool_error, sizeof app->tool_error, "%s", err);
        cJSON_Delete(res);
        return -1;
    }
    hem_app_notice(app, HEM_COL_ACCENT, "%s", hem_operator_label(app->tool_op));
    const HemAppTool *hook = hem_app_tool_find(app->tool_op->name);
    if (hook && hook->done) {
        hook->done(app, res);
    }
    cJSON_Delete(res);
    cJSON_Delete(app->tool_params);
    app->tool_params = NULL;
    app->tool_op = NULL;
    app->tool_error[0] = '\0';
    return 0;
}

void hem_app_tool_cancel(App *app) {
    if (app->tool_op) {
        const HemAppTool *hook = hem_app_tool_find(app->tool_op->name);
        if (hook && hook->cancel) {
            hook->cancel(app);
        }
    }
    cJSON_Delete(app->tool_params);
    app->tool_params = NULL;
    app->tool_op = NULL;
    app->tool_error[0] = '\0';
}

/* ------------------------------------------------------------------ favourites */

int hem_app_tool_favourite(const App *app, const char *op) {
    for (int i = 0; op && i < app->prefs.n_fav; ++i) {
        if (strcmp(app->prefs.fav[i], op) == 0) {
            return 1;
        }
    }
    return 0;
}

void hem_app_tool_favourite_toggle(App *app, const char *op) {
    HemPrefs *p = &app->prefs;
    for (int i = 0; i < p->n_fav; ++i) {
        if (strcmp(p->fav[i], op) == 0) {
            memmove(p->fav[i], p->fav[i + 1], (size_t)(p->n_fav - i - 1) * sizeof p->fav[0]);
            --p->n_fav;
            hem_prefs_save(p);
            return;
        }
    }
    if (p->n_fav < HEM_FAV_MAX && strlen(op) < HEM_FAV_NAME) {
        snprintf(p->fav[p->n_fav++], HEM_FAV_NAME, "%s", op);
        hem_prefs_save(p);
    }
}
