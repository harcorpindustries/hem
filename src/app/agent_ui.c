/*
 * The UI tree for agents (MCP tools app_ui_tree and app_ui_act, resource hem://ui/tree;
 * docs/mcp.md "The UI tree"). The tree is the one each window builds for screen readers
 * (a11y_ui.c): it is built while an agent reads it even when screen-reader support is off,
 * and not at all while nobody does. An action goes into the same queue a screen reader's do
 * (hem_a11y_hub_push) and is carried out by the widget on the next frame, so every control
 * that works with a screen reader works for the agent, and nothing else does.
 *
 * Runs on the main thread (hem_agent_frame). A request may need frames to pass (a tree to be
 * built, an action to land), so it answers "not yet" and is called again on the next frame.
 */
#include "app/agent.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/a11y_json.h"
#include "app/a11y_ui.h"
#include "app/app.h"
#include "app/windows.h"

#define UI_TIMEOUT_S 10.0 /* frames the app must draw for a request, at most this long */

/* The request in progress (one at a time: agent.c serialises them). */
static struct {
    int stage; /* 0 new, 1 waiting for a fresh tree, 2 waiting for the action to land */
    long build;
    double t0;
    uint64_t target;
    char action[24];
} g_req;

typedef struct UiArgs {
    const char *op;
    int window; /* -1 the main window */
    const char *root;
    int filter;
    int max_depth, max_nodes;
    long long cursor;
    double since;
    int include_text;
    const char *id;
    const char *action;
    const cJSON *value;
} UiArgs;

static int fail(char *err, size_t n, const char *msg) {
    snprintf(err, n, "%s", msg);
    return -1;
}

/* An optional whole number in [lo, hi]: 0 when absent or valid, -1 with a message. */
static int int_arg(const cJSON *req, const char *key, int lo, int hi, int *out, char *err,
                   size_t n) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, key);
    if (!v || cJSON_IsNull(v)) {
        return 0;
    }
    if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble) || v->valuedouble != floor(v->valuedouble) ||
        v->valuedouble < lo || v->valuedouble > hi) {
        snprintf(err, n, "%s must be a whole number from %d to %d", key, lo, hi);
        return -1;
    }
    *out = (int)v->valuedouble;
    return 0;
}

static int parse_args(const cJSON *req, UiArgs *a, char *err, size_t n) {
    memset(a, 0, sizeof *a);
    a->window = -1;
    if (!cJSON_IsObject(req)) {
        return fail(err, n, "the request must be a JSON object");
    }
    a->op = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "op"));
    if (!a->op || (strcmp(a->op, "tree") != 0 && strcmp(a->op, "act") != 0)) {
        return fail(err, n, "op must be tree or act");
    }
    const cJSON *win = cJSON_GetObjectItemCaseSensitive(req, "window");
    if (cJSON_IsString(win) && strcmp(win->valuestring, "main") == 0) {
        a->window = -1;
    } else if (int_arg(req, "window", -1, HEM_MAX_WINS - 1, &a->window, err, n) != 0) {
        return -1;
    }
    const cJSON *root = cJSON_GetObjectItemCaseSensitive(req, "root");
    if (root && !cJSON_IsNull(root)) {
        if (!cJSON_IsString(root) || strlen(root->valuestring) > 95) {
            return fail(err, n, "root must be a node id or a name (at most 95 bytes)");
        }
        a->root = root->valuestring;
    }
    const cJSON *filter = cJSON_GetObjectItemCaseSensitive(req, "filter");
    a->filter = HEM_A11Y_FILTER_VISIBLE;
    if (filter && !cJSON_IsNull(filter)) {
        a->filter = cJSON_IsString(filter) ? hem_a11y_json_filter(filter->valuestring) : -1;
        if (a->filter < 0) {
            return fail(err, n,
                        "filter must be visible, all, focused, interactive or changed_since");
        }
    }
    if (int_arg(req, "max_depth", 1, HEM_A11Y_JSON_DEPTH_MAX, &a->max_depth, err, n) != 0 ||
        int_arg(req, "max_nodes", 1, HEM_A11Y_JSON_NODES_MAX, &a->max_nodes, err, n) != 0) {
        return -1;
    }
    const cJSON *since = cJSON_GetObjectItemCaseSensitive(req, "since");
    if (since && !cJSON_IsNull(since)) {
        if (!cJSON_IsNumber(since) || !(since->valuedouble >= 0.0) ||
            since->valuedouble > 9007199254740992.0) {
            return fail(err, n, "since must be a revision number from an earlier answer");
        }
        a->since = floor(since->valuedouble);
    } else if (a->filter == HEM_A11Y_FILTER_CHANGED) {
        return fail(err, n, "filter changed_since needs since (the revision of an earlier answer)");
    }
    const cJSON *cur = cJSON_GetObjectItemCaseSensitive(req, "cursor");
    if (cur && !cJSON_IsNull(cur)) {
        char *end = NULL;
        const double v = cJSON_IsString(cur)   ? strtod(cur->valuestring, &end)
                         : cJSON_IsNumber(cur) ? cur->valuedouble
                                               : -1.0;
        if (!(v >= 0.0) || v > (double)HEM_A11Y_MAX_NODES || (end && *end)) {
            return fail(err, n, "cursor must be the next_cursor of an earlier answer");
        }
        a->cursor = (long long)v;
    }
    a->include_text = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "include_text"));
    if (strcmp(a->op, "act") == 0) {
        a->id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "id"));
        a->action = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "action"));
        a->value = cJSON_GetObjectItemCaseSensitive(req, "value");
        if (!a->id || !hem_a11y_json_parse_id(a->id)) {
            return fail(err, n, "id must be a node id from app_ui_tree (\"n\" and hex digits)");
        }
        if (!a->action || !hem_a11y_json_action(a->action)) {
            return fail(err, n,
                        "action must be click, focus, set_value, increment, decrement, expand, "
                        "collapse or scroll_into_view");
        }
    }
    return 0;
}

static HemWindow *window_at(App *app, int index) {
    if (index < 0) {
        return &app->main_w;
    }
    return index < app->n_wins && app->wins[index] ? &app->wins[index]->st : NULL;
}

static void options(App *app, const HemWindow *w, const UiArgs *a, HemA11yJsonOpts *o) {
    hem_a11y_json_defaults(o);
    o->filter = a->filter;
    o->max_depth = a->max_depth;
    o->max_nodes = a->max_nodes;
    o->cursor = a->cursor;
    o->since = (uint64_t)a->since;
    o->include_text = a->include_text;
    o->scale = w->scale > 0.0f ? w->scale : 1.0f;
    o->window = a->window;
    o->secrets[0] = hem_agent_token(app); /* the link's own token is never repeated */
}

static char *print(cJSON *doc) {
    char *s = doc ? cJSON_PrintUnformatted(doc) : NULL;
    cJSON_Delete(doc);
    return s;
}

static int answer_tree(App *app, HemWindow *w, const UiArgs *a, char **out, char *err,
                       size_t n) {
    const HemA11yTree *t = hem_a11y_ui_tree(w->a11y_ui);
    HemA11yRevs *revs = hem_a11y_ui_revs(w->a11y_ui);
    if (!t) {
        return fail(err, n, "the window has no accessibility tree yet");
    }
    HemA11yJsonOpts o;
    options(app, w, a, &o);
    o.root = hem_a11y_json_root(t, a->root);
    if (!o.root) {
        snprintf(err, n,
                 "no node or panel named '%.95s' in the tree now (ids change only when a "
                 "control's panel, role or name does: read the tree again)",
                 a->root);
        return -1;
    }
    cJSON *doc = hem_a11y_tree_json(t, revs, &o, err, n);
    if (!doc) {
        return -1;
    }
    cJSON_AddNumberToObject(doc, "view_windows", app->n_wins);
    *out = print(doc);
    return *out ? 0 : fail(err, n, "out of memory");
}

/* Check the action against the node as it is now and queue it; 1 when queued. */
static int queue_action(App *app, HemWindow *w, const UiArgs *a, char *err, size_t n) {
    if (app->confirm_open) {
        /* the same lock as app_control: the user is answering a question about the scene */
        snprintf(err, n,
                 "the app is waiting for the user to answer a dialog (%s); try again shortly",
                 app->confirm_kind == HEM_CONFIRM_RESET ? "discard the run?" : "save changes?");
        return -1;
    }
    const HemA11yTree *t = hem_a11y_ui_tree(w->a11y_ui);
    const uint64_t id = hem_a11y_json_parse_id(a->id);
    const HemA11yNode *node = t ? hem_a11y_tree_find(t, id) : NULL;
    if (!node) {
        snprintf(err, n,
                 "no node %.40s in the tree now (a stale id: the control went away or was "
                 "renamed); read the tree again with app_ui_tree",
                 a->id);
        return -1;
    }
    char role[32];
    snprintf(role, sizeof role, "%s", hem_a11y_role_name(node->role));
    if (node->disabled) {
        snprintf(err, n, "the %s '%.80s' is disabled%s%.200s", role, node->name,
                 node->description[0] ? ": " : "", node->description);
        return -1;
    }
    const HemA11yNode *modal = hem_a11y_json_modal(t);
    if (modal && !hem_a11y_json_under(t, id, modal->id)) {
        snprintf(err, n,
                 "the dialog '%.80s' is open in front of the %s '%.80s': act inside it "
                 "(root \"sheet\") or close it first",
                 modal->name, role, node->name);
        return -1;
    }
    const unsigned kind = hem_a11y_json_action(a->action);
    const int scroll = strcmp(a->action, "scroll_into_view") == 0;
    if (!(node->actions & kind) || (scroll && (!node->ring || node->ring_index <= 0))) {
        snprintf(err, n, "the %s '%.80s' does not take %s (see its actions in app_ui_tree)",
                 role, node->name, a->action);
        return -1;
    }
    HemA11yAction act;
    memset(&act, 0, sizeof act);
    act.target = id;
    act.kind = kind;
    if (kind == HEM_A11Y_ACT_SET_VALUE) {
        const cJSON *v = a->value;
        if (cJSON_IsString(v)) {
            if (strlen(v->valuestring) >= sizeof act.value) {
                snprintf(err, n, "value is too long (at most %d bytes)",
                         (int)sizeof act.value - 1);
                return -1;
            }
            snprintf(act.value, sizeof act.value, "%s", v->valuestring);
        } else if (cJSON_IsNumber(v) && isfinite(v->valuedouble)) {
            act.num = v->valuedouble;
            act.has_num = node->has_num;
            /* the same number as text, for a field that reads text: machine-readable */
            snprintf(act.value, sizeof act.value, "%.17g", act.num); /* units-lint: ok */
        } else {
            return fail(err, n, "set_value needs value: a string, or a finite number");
        }
    } else if (a->value && !cJSON_IsNull(a->value)) {
        return fail(err, n, "value goes only with set_value");
    }
    if (hem_a11y_hub_push(hem_a11y_ui_hub(w->a11y_ui), &act) != 0) {
        return fail(err, n, "too many actions are waiting; try again shortly");
    }
    g_req.target = id;
    snprintf(g_req.action, sizeof g_req.action, "%s", a->action);
    return 1;
}

static int answer_act(App *app, HemWindow *w, const UiArgs *a, char **out, char *err, size_t n) {
    if (hem_a11y_ui_dropped(w->a11y_ui, g_req.target, g_req.build + 1)) {
        snprintf(err, n,
                 "no control took the %s action on %.40s (it went away, or ignores that action "
                 "now); read the tree again",
                 g_req.action, a->id);
        return -1;
    }
    const HemA11yTree *t = hem_a11y_ui_tree(w->a11y_ui);
    HemA11yRevs *revs = hem_a11y_ui_revs(w->a11y_ui);
    HemA11yJsonOpts o;
    options(app, w, a, &o);
    o.include_text = 1;
    const HemA11yNode *node = t ? hem_a11y_tree_find(t, g_req.target) : NULL;
    cJSON *doc = cJSON_CreateObject();
    cJSON_AddBoolToObject(doc, "done", 1);
    cJSON_AddStringToObject(doc, "action", g_req.action);
    cJSON_AddStringToObject(doc, "id", a->id);
    cJSON_AddNumberToObject(doc, "revision", (double)hem_a11y_revs_revision(revs));
    if (node) {
        cJSON_AddItemToObject(doc, "node", hem_a11y_node_json(t, node, revs, &o));
    } else {
        /* a close button, a menu item: the control went away with what it closed */
        cJSON_AddNullToObject(doc, "node");
        cJSON_AddBoolToObject(doc, "gone", 1);
    }
    if (t) {
        char buf[32];
        hem_a11y_json_id(t->focus, buf, sizeof buf);
        cJSON_AddStringToObject(doc, "focus", buf);
        const HemA11yNode *m = hem_a11y_json_modal(t);
        if (m) {
            hem_a11y_json_id(m->id, buf, sizeof buf);
            cJSON_AddStringToObject(doc, "dialog", buf);
        }
    }
    *out = print(doc);
    return *out ? 0 : fail(err, n, "out of memory");
}

int hem_app_agent_ui(App *app, const char *request, int first, char **out, char *err,
                     size_t err_size) {
    *out = NULL;
    if (first) {
        memset(&g_req, 0, sizeof g_req);
        g_req.t0 = hem_clock_seconds();
    }
    cJSON *req = cJSON_Parse(request ? request : "{}");
    UiArgs a;
    int rc = parse_args(req, &a, err, err_size);
    HemWindow *w = rc == 0 ? window_at(app, a.window) : NULL;
    if (rc == 0 && !w) {
        snprintf(err, err_size, "no view window %d (window_list lists them)", a.window);
        rc = -1;
    } else if (rc == 0 && !w->a11y_ui) {
        rc = fail(err, err_size, "this window has no accessibility tree");
    } else if (rc == 0 && hem_clock_seconds() - g_req.t0 > UI_TIMEOUT_S) {
        rc = fail(err, err_size, "the app drew no new frame in time (is its window minimised?)");
    }
    if (rc == 0) {
        const long builds = hem_a11y_ui_builds(w->a11y_ui);
        switch (g_req.stage) {
        case 0: /* a tree built from now on (an agent wants it), and fresh */
            g_req.build = builds;
            g_req.stage = 1;
            rc = 1;
            break;
        case 1:
            if (builds <= g_req.build) {
                rc = 1;
            } else if (strcmp(a.op, "tree") == 0) {
                rc = answer_tree(app, w, &a, out, err, err_size);
            } else {
                rc = queue_action(app, w, &a, err, err_size);
                if (rc == 1) {
                    g_req.build = builds;
                    g_req.stage = 2;
                }
            }
            break;
        default: /* taken in the next tree, its effect shows in the one after */
            rc = builds < g_req.build + 2 ? 1 : answer_act(app, w, &a, out, err, err_size);
            break;
        }
    }
    cJSON_Delete(req);
    return rc;
}
