/*
 * Coupling advice in the health list (couplings_ui.h).
 */
#include "app/couplings_ui.h"

#include "app/history.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "world/advisor.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define S(x) ((x) * app->w->scale)

/* the advice of the scene, worked out again whenever the checks are (every 15 frames, and at
 * once after an edit) */
static HemAdviceReport g_rep;
static long g_seen = -2;

static void run_calls(App *app, cJSON *calls) {
    if (!calls) {
        return;
    }
    char err[512] = "";
    /* the pending edits become a step of their own, then this one */
    hem_history_track(&app->hist, &app->sim.scene);
    if (hem_advice_run_calls(&app->sim.scene, calls, err, sizeof err) != 0) {
        hem_log(HEM_LOG_WARN, "coupling advice: %s", err);
    } else {
        hem_history_track(&app->hist, &app->sim.scene);
        app->scene_dirty = 1;
        app->checks_frame = -1;
        g_seen = -2;
    }
    cJSON_Delete(calls);
}

void hem_app_couplings_block(App *app) {
    struct nk_context *ctx = app->w->nk;
    if (!app->sim.has_scene) {
        return;
    }
    if (app->checks_frame != g_seen) {
        hem_advice_run(&app->sim.scene, &g_rep);
        g_seen = app->checks_frame;
    }
    const float w = nk_window_get_content_region(ctx).w;
    char buf[640];
    int act = -1, dismiss = -1;
    for (int i = 0; i < g_rep.n; ++i) {
        const HemAdvice *a = &g_rep.items[i];
        if (a->dismissed) {
            continue;
        }
        /* in words as well as colour (WCAG 2.2 1.4.1): what it is, then what HEM saw */
        const char *lead = a->cls == HEM_ADVICE_WIRED      ? "Coupled"
                           : a->cls == HEM_ADVICE_PROPOSED ? "Proposed coupling"
                                                           : "Suggestion";
        snprintf(buf, sizeof buf, "%s: %s. %s. %s", lead, a->title, a->estimate, a->reason);
        const unsigned col = a->cls == HEM_ADVICE_WIRED ? HEM_COL_TEXT_DIM : HEM_COL_TEXT;
        nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, buf, w, app->w->scale), 1);
        hem_ui_note(ctx, buf, col, app->w->scale);
        nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
        nk_layout_row_template_push_static(ctx, S(HEM_UI_S4));
        if (a->cls != HEM_ADVICE_WIRED) {
            nk_layout_row_template_push_static(ctx, S(HEM_UI_CHECK_FIX_W));
        }
        nk_layout_row_template_push_static(ctx, S(HEM_UI_CHECK_LABEL_W));
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_end(ctx);
        nk_spacing(ctx, 1);
        char name[256];
        if (a->cls != HEM_ADVICE_WIRED) {
            snprintf(name, sizeof name, "%s: %s", a->action, a->title);
            if (hem_ui_button_named(ctx, a->action, name, HEM_BTN_SECONDARY, app->w->scale)) {
                act = i;
            }
        }
        snprintf(name, sizeof name, "Not now: %s", a->title);
        if (hem_ui_button_named(ctx, "Not now", name, HEM_BTN_SECONDARY, app->w->scale)) {
            dismiss = i;
        }
        nk_spacing(ctx, 1);
    }
    if (act >= 0) {
        run_calls(app, hem_advice_apply_calls(&app->sim.scene, &g_rep.items[act]));
    } else if (dismiss >= 0) {
        run_calls(app, hem_advice_dismiss_calls(&app->sim.scene, &g_rep.items[dismiss]));
    }
}
