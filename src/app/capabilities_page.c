/*
 * The Capabilities page of the project home (DESIGN.md "One tool, not a bundle", rule A.3,
 * A.4 and A.7; mock-up **Capabilities**; PLAN.md Phase 12g item 12g.4): every capability in its
 * group with a switch and one line, what the project uses, Apply a template, and the
 * suggestions with Turn on and Not now. A page over the working area, like the welcome page;
 * Back to design (or Esc) returns. Every change goes through the document's operators: one
 * undo step each, the same as MCP.
 */
#include "app/a11y_ui.h"
#include "app/app.h"
#include "app/inspect.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define S(x) ((x) * app->w->scale)

/* Run a project operator from the page: one undo step (as hem_app_set_capability). */
static void page_op(App *app, const char *op, cJSON *params) {
    char err[256] = "";
    if (!app->sim.has_scene) {
        cJSON_Delete(params);
        return;
    }
    hem_history_track(&app->hist, &app->sim.scene);
    if (hem_inspect_op(&app->sim.scene, op, params, NULL, err, sizeof err) != 0) {
        hem_app_notice(app, HEM_COL_WARN, "%s", err);
    } else {
        hem_history_track(&app->hist, &app->sim.scene);
        app->checks_frame = -1;
        hem_app_caps_refresh(app);
    }
    cJSON_Delete(params);
}

static void heading(App *app, const char *text, int big) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_user_font *f =
        big && hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
    nk_layout_row_dynamic(ctx, S(big ? HEM_UI_ROW_TITLE : HEM_UI_ROW), 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, text, b);
    hem_ui_text_bottom(nk_window_get_canvas(ctx), f, b.x, b.y + b.h - S(HEM_UI_S1), text,
                       big ? HEM_COL_TITLE : HEM_COL_TEXT_DIM);
}

static void line(App *app, const char *text, unsigned color) {
    struct nk_context *ctx = app->w->nk;
    const float w = nk_window_get_content_region(ctx).w;
    nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, text, w, app->w->scale), 1);
    hem_ui_note(ctx, text, color, app->w->scale);
}

void hem_capabilities_page(App *app) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_rect R =
        nk_rect(app->w->r_left.x, app->w->r_left.y,
                app->w->r_right.x + app->w->r_right.w - app->w->r_left.x, app->w->r_left.h);
    const float colw = fminf(R.w - 2 * S(HEM_UI_START_MARGIN), S(HEM_UI_START_MAX_W));
    const float padx = fmaxf(S(HEM_UI_START_MARGIN), (R.w - colw) * 0.5f);
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(padx, S(HEM_UI_S6)));
    if (!nk_begin(ctx, "capabilities", R, NK_WINDOW_BORDER)) {
        nk_end(ctx);
        nk_style_pop_vec2(ctx);
        return;
    }
    hem_a11y_ui_pane(ctx, HEM_A11Y_PANE, "Capabilities");
    hem_app_caps_refresh(app);
    cJSON *doc = app->sim.has_scene ? hem_inspect_doc(&app->sim.scene) : NULL;
    HemCapabilitySet used;
    hem_capabilities_used(doc, &used);

    /* the title, and Back to design */
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW_TITLE));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, S(HEM_UI_HOME_BACK_W));
    nk_layout_row_template_end(ctx);
    {
        struct nk_rect b;
        const struct nk_user_font *f =
            hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
        if (nk_widget(&b, ctx) != NK_WIDGET_INVALID) {
            char title[160];
            snprintf(title, sizeof title, "%s \xc2\xb7 Capabilities",
                     app->sim.has_scene ? app->sim.scene.name : "Project");
            hem_ui_fit_text(f, title, sizeof title, b.w);
            hem_a11y_ui_add(ctx, HEM_A11Y_HEADING, title, b);
            hem_ui_text_bottom(nk_window_get_canvas(ctx), f, b.x, b.y + b.h - S(HEM_UI_S1), title,
                               HEM_COL_TITLE);
        }
        if (hem_ui_button(ctx, "Back to design", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->w->scale)) {
            app->caps_page_open = 0;
        }
    }
    line(app,
         "Only what is on appears in HEM: panels, tools, menus and views. Turning something off "
         "hides it; nothing is deleted. The command search still finds everything, with "
         "\"Turn on ... to use this\".",
         HEM_COL_TEXT_DIM);

    /* Apply a template */
    {
        const char *items[16];
        int n = 0;
        items[n++] = "Apply a template\xe2\x80\xa6";
        for (int i = 0; i < hem_project_template_count() && n < 16; ++i) {
            items[n++] = hem_project_template_at(i)->title;
        }
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
        hem_a11y_ui_name_next(ctx, "Apply a template");
        const int pick = hem_ui_combo(ctx, items, n, 0, (int)S(HEM_UI_ROW),
                                      nk_vec2(nk_widget_width(ctx), S(HEM_UI_ROW) * (float)n));
        if (pick > 0 && app->sim.has_scene) {
            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "template", hem_project_template_at(pick - 1)->id);
            page_op(app, "project.template.apply", p);
        }
    }

    /* the suggestions: one sentence each, Turn on X and Not now; never acted on by itself */
    HemCapabilitySuggestion sg[8];
    const int ns = doc ? hem_capabilities_suggest(doc, sg, 8) : 0;
    if (ns > 0) {
        heading(app, "Suggested from what is in the design", 0);
    }
    for (int i = 0; i < ns && i < 8; ++i) {
        const HemCapability *c = hem_capability_find(sg[i].capability);
        line(app, sg[i].reason, HEM_COL_TEXT);
        char on[96];
        snprintf(on, sizeof on, "Turn on %s", c ? c->title : sg[i].capability);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 2);
        const int yes =
            hem_ui_button(ctx, on, HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT, app->w->scale);
        hem_a11y_ui_name_next(ctx, "Not now");
        const int no = hem_ui_button(ctx, "Not now", HEM_ICON_NONE, HEM_BTN_SECONDARY,
                                     HEM_COL_ACCENT, app->w->scale);
        if (yes) {
            char err[256];
            if (hem_app_set_capability(app, sg[i].capability, 1, err, sizeof err) != 0) {
                hem_app_notice(app, HEM_COL_WARN, "%s", err);
            }
            break;
        }
        if (no) {
            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "key", sg[i].key);
            page_op(app, "project.capability.dismiss", p);
            break;
        }
    }

    /* every capability in its group: a switch named by it, and its one line */
    static const char *const heads[3] = {"Design", "Simulation, one physics at a time", "Further"};
    for (int g = 0; g < 3; ++g) {
        heading(app, heads[g], 0);
        for (int i = 1; i < hem_capability_count(); ++i) {
            const HemCapability *c = hem_capability_at(i);
            const int sim_cap = strncmp(c->id, "physics.", 8) == 0;
            const int design = strcmp(c->id, "modelling") == 0 ||
                               strcmp(c->id, "electronics") == 0 || strcmp(c->id, "drawings") == 0;
            if (!((g == 0 && design) || (g == 1 && sim_cap) || (g == 2 && !design && !sim_cap))) {
                continue;
            }
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
            int on = hem_app_cap_on(app, c->id);
            if (hem_ui_toggle(ctx, c->title, &on, app->w->scale) && app->sim.has_scene) {
                char err[256];
                if (hem_app_set_capability(app, c->id, on, err, sizeof err) != 0) {
                    hem_app_notice(app, HEM_COL_WARN, "%s", err);
                }
            }
            char desc[256];
            snprintf(desc, sizeof desc, "%s%s", c->description,
                     hem_capabilities_on(&used, c->id) ? " Used by this project." : "");
            line(app, desc, HEM_COL_TEXT_DIM);
        }
    }
    cJSON_Delete(doc);
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
}
