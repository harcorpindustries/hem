/*
 * The project's capabilities in the app (DESIGN.md "One tool, not a bundle", rule A; PLAN.md
 * Phase 12g items 12g.1 to 12g.3). The set lives in the document (doc/doc.h,
 * hem_capabilities_*); the app works it out from the scene as last tracked, so an edit, an undo
 * or an agent's change shows in the frame it happens in, and changes it only through the
 * operator project.capability.set, as MCP does.
 */
#include "app/app.h"
#include "app/inspect.h"
#include "app/layouts.h"
#include "app/windows.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void hem_app_caps_refresh(App *app) {
    const char *cur = app->sim.has_scene ? app->hist.cur : NULL;
    if (app->caps_ready &&
        ((!cur && !app->caps_src) || (cur && app->caps_src && strcmp(cur, app->caps_src) == 0))) {
        return;
    }
    cJSON *doc = NULL;
    if (cur) {
        doc = cJSON_Parse(cur);
    } else if (app->sim.has_scene) {
        doc = hem_inspect_doc(&app->sim.scene); /* not tracked yet */
    }
    hem_capabilities_get(doc, &app->caps);
    cJSON_Delete(doc);
    free(app->caps_src);
    app->caps_src = NULL;
    if (cur) {
        const size_t n = strlen(cur) + 1;
        app->caps_src = (char *)malloc(n);
        if (app->caps_src) {
            memcpy(app->caps_src, cur, n);
        }
    }
    /* untracked scenes are worked out again next time */
    app->caps_ready = cur != NULL || !app->sim.has_scene;
    /* Modelling turned on (the app, an undo or an agent's project.capability.set): the Design
     * group opens, so its Sketches are in view; turned off: no sketch stays open (only on the
     * change: a sketch just made is open before the tracked scene says Modelling is on) */
    const int modelling = app->sim.has_scene && hem_capabilities_on(&app->caps, "modelling");
    if (modelling && !app->modelling_seen) {
        app->tree_closed &= ~(1u << HEM_TREE_GROUP_DESIGN);
    }
    if (!modelling && app->modelling_seen) {
        app->design.editing[0] = 0;
    }
    app->modelling_seen = modelling;
}

int hem_app_cap_on(const App *app, const char *id) {
    return !id || hem_capabilities_on(&app->caps, id);
}

const char *hem_view_mode_capability(int mode) {
    return hem_layout_view_capability(mode);
}

const char *hem_add_kind_capability(int kind) {
    switch (kind) {
    case HEM_ADD_SOURCE:
    case HEM_ADD_PROBE:
    case HEM_ADD_WIRE:
    case HEM_ADD_PLANE_WAVE:
    case HEM_ADD_PORT:
    case HEM_ADD_MONITOR:
    case HEM_ADD_FAR_FIELD:
        return "physics.em";
    case HEM_ADD_SPECIES:
    case HEM_ADD_BEAM:
    case HEM_ADD_PLASMA:
    case HEM_ADD_EMISSION:
    case HEM_ADD_PHOTON_DETECTOR:
        return "physics.particles";
    default:
        return "core"; /* shapes, sheets, meshes and materials */
    }
}

int hem_app_view_allowed(const App *app, int mode) {
    return hem_app_cap_on(app, hem_view_mode_capability(mode)) ? mode : 0;
}

/* Every window's view of a capability that is off goes back to the Slice. */
static void views_follow(App *app) {
    if (app->main_w.view_mode != hem_app_view_allowed(app, app->main_w.view_mode)) {
        app->main_w.view_mode = 0;
    }
    for (int i = 0; i < app->n_wins; ++i) {
        if (app->wins[i] &&
            app->wins[i]->st.view_mode != hem_app_view_allowed(app, app->wins[i]->st.view_mode)) {
            app->wins[i]->st.view_mode = 0;
        }
    }
}

int hem_app_set_capability(App *app, const char *id, int on, char *err, size_t n) {
    if (!app->sim.has_scene) {
        snprintf(err, n, "open a scene or project first");
        return -1;
    }
    if (app->sim.sweep_active) {
        snprintf(err, n, "wait for the S-parameter sweep to finish");
        return -1;
    }
    /* edits made so far are a step of their own; the change is the next one */
    hem_history_track(&app->hist, &app->sim.scene);
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "capability", id ? id : "");
    cJSON_AddBoolToObject(p, "on", on);
    const int rc = hem_inspect_op(&app->sim.scene, "project.capability.set", p, NULL, err, n);
    cJSON_Delete(p);
    if (rc != 0) {
        return -1;
    }
    hem_history_track(&app->hist, &app->sim.scene);
    app->checks_frame = -1;
    hem_app_caps_refresh(app);
    views_follow(app);
    return 0;
}
