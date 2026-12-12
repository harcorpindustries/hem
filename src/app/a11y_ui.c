#include "app/a11y_ui.h"

#include "app/ui_widgets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Two trees: the one being built and the last finished one (which the actions found their
 * targets in). Large: kept off the stack. */
static HemA11yTree *g_build, *g_done;
static int g_on, g_paused;
static uint64_t g_last_hash;
static const struct nk_window *g_win; /* the panel whose pane is open */
static char g_pending[96];            /* the label drawn last in that panel */

#define MAX_HELD 32
static HemA11yAction g_held[MAX_HELD]; /* actions waiting for their widget this frame */
static int g_n_held;

/* Friendly names of the panels (nk window names). */
static const char *pane_name(const char *win) {
    static const char *const map[][2] = {
        {"status", "Top bar"},         {"scene", "Scene"},
        {"properties", "Properties"},  {"control", "Simulation"},
        {"probes", "Probes"},          {"log", "Log"},
        {"log_strip", "Log"},          {"viewport", "Working area"},
        {"view3dbar", "3D view"},      {"view3dlegend", "3D view legend"},
        {"results", "Results"},        {"viewtabs", "Views"},
        {"viewfocus", "Working area"}, {"timeline", "Timeline"},
        {"notice", "Notice"},          {"agent", "Agent link"},
        {"caption", "Tour"},           {"sheet", "Dialog"},
        {"confirm", "Question"},       {"start", "Welcome"},
        {"scene_strip", "Scene"},      {"control_strip", "Simulation"},
        {"menu_drop", "Menu"},         {"menu_sub", "Submenu"},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; ++i) {
        if (strcmp(win, map[i][0]) == 0) {
            return map[i][1];
        }
    }
    return win;
}

void hem_a11y_ui_begin(int on, const char *title, float w, float h) {
    g_on = on;
    g_paused = 0;
    g_win = NULL;
    g_pending[0] = '\0';
    g_n_held = 0;
    if (!on) {
        return;
    }
    if (!g_build) {
        g_build = (HemA11yTree *)calloc(1, sizeof *g_build);
        g_done = (HemA11yTree *)calloc(1, sizeof *g_done);
        if (!g_build || !g_done) {
            free(g_build);
            free(g_done);
            g_build = g_done = NULL;
            g_on = 0;
            return;
        }
    }
    /* actions from a screen reader: focus moves now; the rest wait for their widget */
    HemA11yAction acts[HEM_A11Y_MAX_ACTIONS];
    const int n = hem_a11y_actions_take(acts, HEM_A11Y_MAX_ACTIONS);
    for (int i = 0; i < n; ++i) {
        const HemA11yNode *t = hem_a11y_tree_find(g_done, acts[i].target);
        if (!t) {
            continue;
        }
        if (acts[i].kind == HEM_A11Y_ACT_FOCUS) {
            if (t->ring && t->ring_index > 0) {
                hem_ui_focus_set((HemUiFocus *)t->ring, t->ring_index);
            }
        } else if (g_n_held < MAX_HELD) {
            g_held[g_n_held++] = acts[i];
        }
    }
    hem_a11y_tree_begin(g_build, title, w, h);
}

int hem_a11y_ui_end(void) {
    if (!g_on || !g_build) {
        return 0;
    }
    hem_a11y_tree_end(g_build);
    HemA11yTree *t = g_done;
    g_done = g_build;
    g_build = t;
    g_on = 0;
    const uint64_t h = hem_a11y_tree_hash(g_done);
    if (h == g_last_hash) {
        return 0;
    }
    g_last_hash = h;
    hem_a11y_publish(g_done);
    return 1;
}

int hem_a11y_ui_on(void) {
    return g_on && !g_paused && g_build;
}

const HemA11yTree *hem_a11y_ui_tree(void) {
    return g_done;
}

void hem_a11y_ui_pause(int paused) {
    g_paused = paused;
}

/* The pane of the panel being drawn: opened when the panel changes. */
static void enter_window(struct nk_context *ctx) {
    const struct nk_window *w = ctx->current;
    if (w == g_win) {
        return;
    }
    while (g_build->depth > 1) {
        hem_a11y_tree_close(g_build);
    }
    g_win = w;
    g_pending[0] = '\0';
    if (w) {
        hem_a11y_tree_open(g_build, HEM_A11Y_PANE, pane_name(w->name_string), w->bounds.x,
                           w->bounds.y, w->bounds.w, w->bounds.h);
    }
}

HemA11yNode *hem_a11y_ui_add(struct nk_context *ctx, HemA11yRole role, const char *name,
                             struct nk_rect r) {
    if (!hem_a11y_ui_on()) {
        return NULL;
    }
    enter_window(ctx);
    return hem_a11y_tree_add(g_build, role, name, r.x, r.y, r.w, r.h);
}

HemA11yNode *hem_a11y_ui_control(struct nk_context *ctx, HemA11yRole role, const char *name,
                                 struct nk_rect r) {
    if (!hem_a11y_ui_on()) {
        return NULL;
    }
    enter_window(ctx);
    const char *nm = name && name[0] ? name : g_pending;
    HemA11yNode *n = hem_a11y_tree_add(g_build, role, nm, r.x, r.y, r.w, r.h);
    g_pending[0] = '\0';
    if (!n) {
        return NULL;
    }
    const HemUiFocus *ring = NULL;
    int index = 0, focused = 0;
    hem_ui_focus_last(&ring, &index, &focused);
    n->ring = ring;
    n->ring_index = index;
    n->focused = focused;
    n->actions |= HEM_A11Y_ACT_FOCUS;
    return n;
}

void hem_a11y_ui_label(struct nk_context *ctx, const char *text, struct nk_rect r) {
    if (!hem_a11y_ui_on() || !text || !text[0]) {
        return;
    }
    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, text, r);
    snprintf(g_pending, sizeof g_pending, "%s", text);
}

void hem_a11y_ui_name_next(struct nk_context *ctx, const char *name) {
    if (!hem_a11y_ui_on() || !name) {
        return;
    }
    enter_window(ctx);
    snprintf(g_pending, sizeof g_pending, "%s", name);
}

void hem_a11y_ui_pane(struct nk_context *ctx, HemA11yRole role, const char *name) {
    if (!hem_a11y_ui_on()) {
        return;
    }
    enter_window(ctx);
    if (g_build->depth < 2) {
        return;
    }
    HemA11yNode *p = hem_a11y_tree_find_mut(g_build, g_build->stack[1]);
    if (p) {
        p->role = role;
        p->modal = role == HEM_A11Y_DIALOG;
        if (name && name[0]) {
            snprintf(p->name, sizeof p->name, "%s", name);
        }
    }
}

HemA11yNode *hem_a11y_ui_open(struct nk_context *ctx, HemA11yRole role, const char *name,
                              struct nk_rect r) {
    if (!hem_a11y_ui_on()) {
        return NULL;
    }
    enter_window(ctx);
    return hem_a11y_tree_open(g_build, role, name, r.x, r.y, r.w, r.h);
}

void hem_a11y_ui_enter(const HemA11yNode *n) {
    if (hem_a11y_ui_on() && n && g_build->depth < HEM_A11Y_MAX_DEPTH) {
        g_build->stack[g_build->depth++] = n->id;
    }
}

void hem_a11y_ui_close(void) {
    if (hem_a11y_ui_on() && g_build->depth > 2) {
        hem_a11y_tree_close(g_build);
    }
}

int hem_a11y_ui_take(const HemA11yNode *n, unsigned kind, HemA11yAction *out) {
    if (!n) {
        return 0;
    }
    for (int i = 0; i < g_n_held; ++i) {
        if (g_held[i].target == n->id && (g_held[i].kind & kind)) {
            if (out) {
                *out = g_held[i];
            }
            g_held[i] = g_held[--g_n_held];
            return 1;
        }
    }
    return 0;
}
