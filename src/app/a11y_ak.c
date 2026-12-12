/*
 * The accessibility tree as AccessKit nodes (see a11y_ak.h). Every node gets its role, name,
 * value, state, bounds and actions; a text field gets a text run with its characters so the
 * caret and the selection can be told.
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* readlink */
#endif

#include "app/a11y_ak.h"

#if defined(HEM_HAVE_ACCESSKIT)

#include "app/a11y_ak_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

/* ------------------------------------------------------------------ loading the library */

HemAkApi hem_ak;
static int g_load_state; /* 0 not tried, 1 loaded, -1 failed */
static char g_load_err[1400];

#if defined(_WIN32)
typedef HMODULE LibHandle;

static LibHandle open_lib(char *where, size_t n) {
    /* the app's own folder for the library, the system folder for what it needs; never the
     * current or the PATH folders */
    HMODULE h = LoadLibraryExW(L"accesskit.dll", NULL,
                               LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    snprintf(where, n, "accesskit.dll next to the app (error %lu)",
             h ? 0ul : (unsigned long)GetLastError());
    return h;
}

static int find(LibHandle h, const char *name, void *slot) {
    FARPROC f = GetProcAddress(h, name);
    if (!f) {
        return -1;
    }
    memcpy(slot, &f, sizeof f);
    return 0;
}
#else
typedef void *LibHandle;

static LibHandle open_lib(char *where, size_t n) {
#if defined(__APPLE__)
    /* the app's rpaths: @executable_path (a build) and @executable_path/../Frameworks (HEM.app) */
    static const char *const names[] = {"@rpath/libaccesskit.dylib",
                                        "@executable_path/../Frameworks/libaccesskit.dylib",
                                        "@executable_path/libaccesskit.dylib"};
#else
    /* the app's $ORIGIN rpath, then its folder by name */
    static const char *const names[] = {"libaccesskit.so"};
#endif
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        void *h = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
        if (h) {
            snprintf(where, n, "%s", names[i]);
            return h;
        }
    }
#if !defined(__APPLE__)
    char exe[1024];
    const ssize_t k = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (k > 0) {
        exe[k] = '\0';
        char *slash = strrchr(exe, '/');
        if (slash) {
            snprintf(slash + 1, sizeof exe - (size_t)(slash + 1 - exe), "libaccesskit.so");
            void *h = dlopen(exe, RTLD_NOW | RTLD_LOCAL);
            if (h) {
                snprintf(where, n, "%s", exe);
                return h;
            }
        }
    }
#endif
    const char *e = dlerror();
    snprintf(where, n, "%s", e ? e : "not found");
    return NULL;
}

static int find(LibHandle h, const char *name, void *slot) {
    void *p = dlsym(h, name);
    if (!p) {
        return -1;
    }
    memcpy(slot, &p, sizeof p);
    return 0;
}
#endif

int hem_ak_load(char *err, size_t n) {
    if (g_load_state == 0) {
        char where[1200];
        LibHandle h = open_lib(where, sizeof where);
        g_load_state = 1;
        if (!h) {
            snprintf(g_load_err, sizeof g_load_err, "the AccessKit library could not be loaded: %s",
                     where);
            g_load_state = -1;
        }
#define HEM_AK_FN(ret, name, args)                                                                 \
    if (g_load_state == 1 && find(h, #name, &hem_ak.name) != 0) {                                  \
        snprintf(g_load_err, sizeof g_load_err, "the AccessKit library has no %s", #name);         \
        g_load_state = -1;                                                                         \
    }
#include "app/a11y_ak_fns.h"
#undef HEM_AK_FN
        if (g_load_state < 0) {
            memset(&hem_ak, 0, sizeof hem_ak);
        }
    }
    if (g_load_state < 0) {
        snprintf(err, n, "%s", g_load_err);
        return -1;
    }
    return 0;
}

static accesskit_role role_of(HemA11yRole r) {
    switch (r) {
    case HEM_A11Y_WINDOW:
        return ACCESSKIT_ROLE_WINDOW;
    case HEM_A11Y_PANE:
        return ACCESSKIT_ROLE_PANE;
    case HEM_A11Y_DIALOG:
        return ACCESSKIT_ROLE_DIALOG;
    case HEM_A11Y_BUTTON:
        return ACCESSKIT_ROLE_BUTTON;
    case HEM_A11Y_SWITCH:
        return ACCESSKIT_ROLE_SWITCH;
    case HEM_A11Y_RADIO_GROUP:
        return ACCESSKIT_ROLE_RADIO_GROUP;
    case HEM_A11Y_RADIO:
        return ACCESSKIT_ROLE_RADIO_BUTTON;
    case HEM_A11Y_TEXT_INPUT:
        return ACCESSKIT_ROLE_TEXT_INPUT;
    case HEM_A11Y_COMBO:
        return ACCESSKIT_ROLE_COMBO_BOX;
    case HEM_A11Y_TREE_ITEM:
        return ACCESSKIT_ROLE_TREE_ITEM;
    case HEM_A11Y_LINK:
        return ACCESSKIT_ROLE_LINK;
    case HEM_A11Y_LABEL:
        return ACCESSKIT_ROLE_LABEL;
    case HEM_A11Y_STATUS:
        return ACCESSKIT_ROLE_STATUS;
    case HEM_A11Y_HEADING:
        return ACCESSKIT_ROLE_HEADING;
    case HEM_A11Y_IMAGE:
        return ACCESSKIT_ROLE_IMAGE;
    case HEM_A11Y_SLIDER:
        return ACCESSKIT_ROLE_SLIDER;
    case HEM_A11Y_MENU_BAR:
        return ACCESSKIT_ROLE_MENU_BAR;
    case HEM_A11Y_MENU:
        return ACCESSKIT_ROLE_MENU;
    case HEM_A11Y_MENU_ITEM:
        return ACCESSKIT_ROLE_MENU_ITEM;
    case HEM_A11Y_MENU_ITEM_CHECK:
        return ACCESSKIT_ROLE_MENU_ITEM_CHECK_BOX;
    case HEM_A11Y_MENU_ITEM_RADIO:
        return ACCESSKIT_ROLE_MENU_ITEM_RADIO;
    case HEM_A11Y_TAB:
        return ACCESSKIT_ROLE_TAB;
    case HEM_A11Y_TABLE:
        return ACCESSKIT_ROLE_TABLE;
    case HEM_A11Y_ROW:
        return ACCESSKIT_ROLE_ROW;
    case HEM_A11Y_CELL:
        return ACCESSKIT_ROLE_CELL;
    case HEM_A11Y_COLUMN_HEADER:
        return ACCESSKIT_ROLE_COLUMN_HEADER;
    case HEM_A11Y_ROLE_COUNT:
        break;
    }
    return ACCESSKIT_ROLE_GENERIC_CONTAINER;
}

/* the id of a text field's text run: a fixed mix of the field's id */
static accesskit_node_id run_id(uint64_t field) {
    uint64_t id = field ^ 0x9E3779B97F4A7C15ull;
    return id <= HEM_A11Y_ROOT_ID ? id + 2 : id;
}

/* UTF-8 length of each character of `s` (at most `max`); returns how many characters */
static size_t char_lengths(const char *s, uint8_t *out, size_t max) {
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && n < max;) {
        const uint8_t len = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : 4;
        uint8_t k = 0;
        while (k < len && p[k]) {
            ++k;
        }
        out[n++] = k;
        p += k;
    }
    return n;
}

static void set_actions(accesskit_node *an, unsigned acts) {
    static const struct {
        unsigned ours;
        accesskit_action theirs;
    } map[] = {
        {HEM_A11Y_ACT_FOCUS, ACCESSKIT_ACTION_FOCUS},
        {HEM_A11Y_ACT_CLICK, ACCESSKIT_ACTION_CLICK},
        {HEM_A11Y_ACT_SET_VALUE, ACCESSKIT_ACTION_SET_VALUE},
        {HEM_A11Y_ACT_INCREMENT, ACCESSKIT_ACTION_INCREMENT},
        {HEM_A11Y_ACT_DECREMENT, ACCESSKIT_ACTION_DECREMENT},
        {HEM_A11Y_ACT_EXPAND, ACCESSKIT_ACTION_EXPAND},
        {HEM_A11Y_ACT_COLLAPSE, ACCESSKIT_ACTION_COLLAPSE},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; ++i) {
        if (acts & map[i].ours) {
            hem_ak.accesskit_node_add_action(an, map[i].theirs);
        }
    }
}

struct accesskit_tree_update *hem_a11y_ak_build(const HemA11yTree *t) {
    if (!hem_ak.accesskit_node_new) { /* the library is not loaded */
        return NULL;
    }
    /* children lists: each node's index, in the order the nodes were added */
    int *first = (int *)malloc(sizeof(int) * (size_t)(t->n > 0 ? t->n : 1));
    int *next = (int *)malloc(sizeof(int) * (size_t)(t->n > 0 ? t->n : 1));
    int *last = (int *)malloc(sizeof(int) * (size_t)(t->n > 0 ? t->n : 1));
    accesskit_tree_update *u =
        hem_ak.accesskit_tree_update_with_capacity_and_focus((size_t)t->n * 2u + 1u, t->focus);
    if (!first || !next || !last) {
        free(first);
        free(next);
        free(last);
        return u;
    }
    for (int i = 0; i < t->n; ++i) {
        first[i] = next[i] = last[i] = -1;
    }
    for (int i = 1; i < t->n; ++i) {
        const HemA11yNode *c = &t->nodes[i];
        const HemA11yNode *p = hem_a11y_tree_find(t, c->parent);
        const int pi = p ? (int)(p - t->nodes) : 0;
        if (first[pi] < 0) {
            first[pi] = i;
        } else {
            next[last[pi]] = i;
        }
        last[pi] = i;
    }
    for (int i = 0; i < t->n; ++i) {
        const HemA11yNode *o = &t->nodes[i];
        accesskit_node *an = hem_ak.accesskit_node_new(role_of(o->role));
        if (o->name[0]) {
            hem_ak.accesskit_node_set_label(an, o->name);
        }
        if (o->value[0]) {
            hem_ak.accesskit_node_set_value(an, o->value);
        }
        if (o->description[0]) {
            hem_ak.accesskit_node_set_description(an, o->description);
        }
        const accesskit_rect r = {
            .x0 = o->x, .y0 = o->y, .x1 = (double)o->x + o->w, .y1 = (double)o->y + o->h};
        hem_ak.accesskit_node_set_bounds(an, r);
        set_actions(an, o->actions);
        if (o->toggled >= 0) {
            hem_ak.accesskit_node_set_toggled(an, o->toggled ? ACCESSKIT_TOGGLED_TRUE
                                                             : ACCESSKIT_TOGGLED_FALSE);
        }
        if (o->expanded >= 0) {
            hem_ak.accesskit_node_set_expanded(an, o->expanded != 0);
        }
        if (o->role == HEM_A11Y_TREE_ITEM || o->role == HEM_A11Y_RADIO ||
            o->role == HEM_A11Y_MENU_ITEM || o->role == HEM_A11Y_TAB) {
            hem_ak.accesskit_node_set_selected(an, o->selected != 0);
        }
        if (o->disabled) {
            hem_ak.accesskit_node_set_disabled(an);
        }
        if (o->modal) {
            hem_ak.accesskit_node_set_modal(an);
        }
        if (o->live) {
            hem_ak.accesskit_node_set_live(an, o->live == HEM_A11Y_LIVE_ASSERTIVE
                                                   ? ACCESSKIT_LIVE_ASSERTIVE
                                                   : ACCESSKIT_LIVE_POLITE);
        }
        if (o->has_num) {
            hem_ak.accesskit_node_set_numeric_value(an, o->num);
            if (o->num_max > o->num_min) {
                hem_ak.accesskit_node_set_min_numeric_value(an, o->num_min);
                hem_ak.accesskit_node_set_max_numeric_value(an, o->num_max);
            }
            if (o->num_step > 0.0) {
                hem_ak.accesskit_node_set_numeric_value_step(an, o->num_step);
            }
        }
        for (int c = first[i]; c >= 0; c = next[c]) {
            hem_ak.accesskit_node_push_child(an, t->nodes[c].id);
        }
        accesskit_node *run = NULL;
        if (o->role == HEM_A11Y_TEXT_INPUT) {
            /* the text as one run of characters, so the caret and selection have a place */
            const accesskit_node_id rid = run_id(o->id);
            uint8_t lens[sizeof o->value];
            const size_t nc = char_lengths(o->value, lens, sizeof lens);
            run = hem_ak.accesskit_node_new(ACCESSKIT_ROLE_TEXT_RUN);
            hem_ak.accesskit_node_set_value(run, o->value);
            hem_ak.accesskit_node_set_character_lengths(run, nc, lens);
            hem_ak.accesskit_node_set_bounds(run, r);
            hem_ak.accesskit_node_push_child(an, rid);
            if (o->has_selection) {
                const size_t caret = (size_t)(o->caret < 0 ? 0 : o->caret);
                const size_t anchor = (size_t)(o->anchor < 0 ? 0 : o->anchor);
                const accesskit_text_selection sel = {
                    .anchor = {.node = rid, .character_index = anchor < nc ? anchor : nc},
                    .focus = {.node = rid, .character_index = caret < nc ? caret : nc}};
                hem_ak.accesskit_node_set_text_selection(an, sel);
            }
        }
        hem_ak.accesskit_tree_update_push_node(u, o->id, an);
        if (run) {
            hem_ak.accesskit_tree_update_push_node(u, run_id(o->id), run);
        }
    }
    accesskit_tree_info *info = hem_ak.accesskit_tree_info_new(HEM_A11Y_ROOT_ID);
    hem_ak.accesskit_tree_info_set_toolkit_name(info, "HEM");
    hem_ak.accesskit_tree_update_set_tree_info(u, info);
    free(first);
    free(next);
    free(last);
    return u;
}

/* ------------------------------------------------------------------ callbacks */

static int g_activations;
static void (*g_wake)(void);

static void *build_published(const HemA11yTree *t, void *arg) {
    (void)arg;
    return hem_a11y_ak_build(t);
}

struct accesskit_tree_update *hem_a11y_ak_factory(void *userdata) {
    (void)userdata;
    g_activations++;
    accesskit_tree_update *u =
        (accesskit_tree_update *)hem_a11y_with_published(build_published, NULL);
    if (!u) { /* nothing published yet: the window alone */
        HemA11yTree *t = (HemA11yTree *)calloc(1, sizeof *t);
        if (t) {
            hem_a11y_tree_begin(t, "HEM", 0.0f, 0.0f);
            hem_a11y_tree_end(t);
            u = hem_a11y_ak_build(t);
            free(t);
        }
    }
    return u;
}

void hem_a11y_ak_action(struct accesskit_action_request *request, void *userdata) {
    (void)userdata;
    HemA11yAction a;
    memset(&a, 0, sizeof a);
    a.target = request->target_node;
    switch (request->action) {
    case ACCESSKIT_ACTION_FOCUS:
        a.kind = HEM_A11Y_ACT_FOCUS;
        break;
    case ACCESSKIT_ACTION_CLICK:
        a.kind = HEM_A11Y_ACT_CLICK;
        break;
    case ACCESSKIT_ACTION_SET_VALUE:
        a.kind = HEM_A11Y_ACT_SET_VALUE;
        break;
    case ACCESSKIT_ACTION_INCREMENT:
        a.kind = HEM_A11Y_ACT_INCREMENT;
        break;
    case ACCESSKIT_ACTION_DECREMENT:
        a.kind = HEM_A11Y_ACT_DECREMENT;
        break;
    case ACCESSKIT_ACTION_EXPAND:
        a.kind = HEM_A11Y_ACT_EXPAND;
        break;
    case ACCESSKIT_ACTION_COLLAPSE:
        a.kind = HEM_A11Y_ACT_COLLAPSE;
        break;
    default:
        break;
    }
    if (request->data.has_value) {
        const accesskit_action_data *d = &request->data.value;
        if (d->tag == ACCESSKIT_ACTION_DATA_VALUE && d->value) {
            snprintf(a.value, sizeof a.value, "%s", d->value);
        } else if (d->tag == ACCESSKIT_ACTION_DATA_NUMERIC_VALUE) {
            a.num = d->numeric_value;
            a.has_num = 1;
        }
    }
    hem_ak.accesskit_action_request_free(request);
    if (a.kind && hem_a11y_actions_push(&a) == 0 && g_wake) {
        g_wake();
    }
}

void hem_a11y_ak_deactivate(void *userdata) {
    (void)userdata;
}

int hem_a11y_ak_activations(void) {
    return g_activations;
}

void hem_a11y_ak_set_wake(void (*wake)(void)) {
    g_wake = wake;
}

#else
typedef int hem_a11y_ak_unused; /* built without AccessKit: nothing here */
#endif
