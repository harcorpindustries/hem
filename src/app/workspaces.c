/*
 * Layout presets and the person's own layouts in the app (app/layouts.h; DESIGN.md "One tool,
 * not a bundle", rule C.1): Layout in the top bar applies one. A layout arranges the panels,
 * the left panel's tab and the view; it never touches the document.
 */
#include "app/app.h"
#include "app/layouts.h"

#include <stdio.h>
#include <string.h>

static void set_states(App *app, int left, int right, int log) {
    if (app->focus) {
        hem_app_toggle_focus(app); /* a layout shows its panels: leave the focus mode */
    }
    HemLayout *L = app->w->layout;
    L->left = left;
    L->right = right;
    L->log = log;
}

int hem_app_layout_use(App *app, const char *name, char *err, size_t n) {
    hem_app_caps_refresh(app);
    const HemLayoutPreset *p = hem_layout_preset_find(name);
    if (p) {
        if (!hem_layout_preset_offered(p, &app->caps)) {
            snprintf(err, n, "the %s layout needs a capability this project has off", name);
            return -1;
        }
        set_states(app, p->left, p->right, p->log);
        app->prefs.side_tab = p->side_tab;
        app->w->view_mode = hem_app_view_allowed(app, hem_layout_preset_view(p, &app->caps));
    } else {
        int found = -1;
        for (int i = 0; name && i < app->prefs.n_layouts; ++i) {
            if (strcmp(app->prefs.layouts[i].name, name) == 0) {
                found = i;
            }
        }
        if (found < 0) {
            snprintf(err, n, "no layout '%s'", name ? name : "");
            return -1;
        }
        if (app->focus) {
            hem_app_toggle_focus(app);
        }
        *app->w->layout = app->prefs.layouts[found].layout; /* sizes too */
        app->prefs.side_tab = app->prefs.layouts[found].side_tab;
        app->w->view_mode = hem_app_view_allowed(app, app->prefs.layouts[found].view_mode);
    }
    snprintf(app->layout_current, sizeof app->layout_current, "%s", name);
    hem_prefs_save(&app->prefs);
    return 0;
}

int hem_app_layout_save(App *app, const char *name, char *err, size_t n) {
    HemPrefs *p = &app->prefs;
    char auto_name[HEM_LAYOUT_NAME];
    if (!name || !name[0]) { /* Layout > Save current layout: the next free "My layout N" */
        for (int k = 1; k < 100; ++k) {
            snprintf(auto_name, sizeof auto_name, "My layout %d", k);
            int used = 0;
            for (int i = 0; i < p->n_layouts; ++i) {
                used |= strcmp(p->layouts[i].name, auto_name) == 0;
            }
            if (!used) {
                break;
            }
        }
        name = auto_name;
    }
    const size_t len = strlen(name);
    if (len >= HEM_LAYOUT_NAME || strpbrk(name, ",\r\n") || hem_layout_preset_find(name)) {
        snprintf(err, n, "a layout's name has 1 to %d characters, no comma, and is not a preset's",
                 HEM_LAYOUT_NAME - 1);
        return -1;
    }
    int at = -1;
    for (int i = 0; i < p->n_layouts; ++i) {
        if (strcmp(p->layouts[i].name, name) == 0) {
            at = i; /* the same name: replaced */
        }
    }
    if (at < 0) {
        if (p->n_layouts >= HEM_USER_LAYOUTS) {
            snprintf(err, n, "%d layouts are kept at most: remove one first", HEM_USER_LAYOUTS);
            return -1;
        }
        at = p->n_layouts++;
    }
    snprintf(p->layouts[at].name, sizeof p->layouts[at].name, "%s", name);
    p->layouts[at].layout = app->focus ? app->focus_saved : *app->w->layout;
    p->layouts[at].side_tab = p->side_tab;
    p->layouts[at].view_mode = app->w->view_mode;
    snprintf(app->layout_current, sizeof app->layout_current, "%s", name);
    hem_prefs_save(p);
    return 0;
}

int hem_app_layout_remove(App *app, const char *name, char *err, size_t n) {
    HemPrefs *p = &app->prefs;
    for (int i = 0; name && i < p->n_layouts; ++i) {
        if (strcmp(p->layouts[i].name, name) == 0) {
            memmove(&p->layouts[i], &p->layouts[i + 1],
                    (size_t)(p->n_layouts - i - 1) * sizeof p->layouts[0]);
            --p->n_layouts;
            if (strcmp(app->layout_current, name) == 0) {
                app->layout_current[0] = '\0';
            }
            hem_prefs_save(p);
            return 0;
        }
    }
    snprintf(err, n, "no layout '%s' of yours", name ? name : "");
    return -1;
}
