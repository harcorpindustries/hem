/*
 * The accessibility tree as JSON for agents (src/app/a11y_json.c; MCP app_ui_tree, docs/mcp.md
 * "The UI tree"):
 *
 *   - ids are text, round-trip, and stay the same from one frame to the next;
 *   - filters: visible leaves out what is outside its panel, all keeps it (marked offscreen),
 *     focused is the path to the focus, interactive lists what takes an action;
 *   - caps: max_depth and max_nodes cut the tree breadth first (a cut node says how many
 *     children are left out), lists page with a cursor, and no answer goes past the hard caps;
 *   - changed_since: only the nodes changed after a revision, and the ids removed;
 *   - roots by id and by name; a stale id is refused;
 *   - privacy and size: a secret is never returned, a password-like field's value is left
 *     out, a long description is cut on a character boundary unless include_text;
 *   - bounds in logical pixels.
 */
#include "hem_test.h"

#include "app/a11y_json.h"
#include "app/a11y_tree.h"

#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int k_ring = 0;

/* A frame: a top bar (status, token label), a Simulation panel (Run, a switch, a value field,
 * a heading with two nested levels, a control scrolled out of the panel), and optionally a
 * Settings dialog in front with a password field and a Close button. */
static void frame(HemA11yTree *t, const char *status, int with_dialog, int with_extra) {
    hem_a11y_tree_begin(t, "HEM", 1600.0f, 900.0f);
    hem_a11y_tree_open(t, HEM_A11Y_PANE, "Top bar", 0, 0, 1600, 44);
    HemA11yNode *st = hem_a11y_tree_add(t, HEM_A11Y_STATUS, "Status", 8, 8, 120, 28);
    snprintf(st->value, sizeof st->value, "%s", status);
    st->live = HEM_A11Y_LIVE_POLITE;
    hem_a11y_tree_add(t, HEM_A11Y_LABEL, "0123456789abcdef0123", 140, 8, 200, 28);
    hem_a11y_tree_close(t);
    hem_a11y_tree_open(t, HEM_A11Y_PANE, "Simulation", 1300, 52, 300, 600);
    HemA11yNode *run = hem_a11y_tree_add(t, HEM_A11Y_BUTTON, "Run", 1316, 60, 100, 24);
    run->ring = &k_ring;
    run->ring_index = 1;
    run->actions = HEM_A11Y_ACT_FOCUS | HEM_A11Y_ACT_CLICK;
    HemA11yNode *sw = hem_a11y_tree_add(t, HEM_A11Y_SWITCH, "Log", 1316, 92, 100, 24);
    sw->ring = &k_ring;
    sw->ring_index = 2;
    sw->toggled = 0;
    sw->focused = 1;
    sw->actions = HEM_A11Y_ACT_FOCUS | HEM_A11Y_ACT_CLICK;
    HemA11yNode *q = hem_a11y_tree_add(t, HEM_A11Y_TEXT_INPUT, "Range", 1316, 124, 200, 24);
    q->ring = &k_ring;
    q->ring_index = 3;
    q->has_num = 1;
    q->num = 60.0;
    q->num_min = 10.0;
    q->num_max = 120.0;
    snprintf(q->value, sizeof q->value, "60 dB");
    q->actions = HEM_A11Y_ACT_FOCUS | HEM_A11Y_ACT_SET_VALUE | HEM_A11Y_ACT_INCREMENT |
                 HEM_A11Y_ACT_DECREMENT;
    /* a long description: 200 bytes, with a two-byte character across the 120-byte cut */
    char d[256];
    memset(d, 'x', 119);
    memcpy(d + 119, "\xc3\xa9", 2); /* e acute: bytes 119 and 120 */
    memset(d + 121, 'y', 79);
    d[200] = '\0';
    HemA11yNode *img = hem_a11y_tree_open(t, HEM_A11Y_IMAGE, "Probe signals", 1316, 160, 260, 120);
    snprintf(img->description, sizeof img->description, "%s", d);
    HemA11yNode *tab = hem_a11y_tree_open(t, HEM_A11Y_TABLE, "Data", 1316, 160, 260, 120);
    (void)tab;
    for (int r = 0; r < 3; ++r) {
        char nm[16];
        snprintf(nm, sizeof nm, "row %d", r);
        hem_a11y_tree_open(t, HEM_A11Y_ROW, nm, 1316, 160, 260, 120);
        hem_a11y_tree_add(t, HEM_A11Y_CELL, "1", 1316, 160, 260, 120);
        hem_a11y_tree_close(t);
    }
    hem_a11y_tree_close(t);
    hem_a11y_tree_close(t);
    /* below the panel's visible area */
    HemA11yNode *off = hem_a11y_tree_add(t, HEM_A11Y_BUTTON, "Hidden", 1316, 800, 100, 24);
    off->actions = HEM_A11Y_ACT_CLICK;
    if (with_extra) {
        hem_a11y_tree_add(t, HEM_A11Y_LABEL, "Extra", 1316, 300, 100, 24);
    }
    hem_a11y_tree_close(t);
    if (with_dialog) {
        HemA11yNode *dlg = hem_a11y_tree_open(t, HEM_A11Y_DIALOG, "Settings", 400, 200, 800, 500);
        dlg->modal = 1;
        HemA11yNode *pw = hem_a11y_tree_add(t, HEM_A11Y_TEXT_INPUT, "Password", 420, 260, 300, 24);
        snprintf(pw->value, sizeof pw->value, "hunter2");
        pw->actions = HEM_A11Y_ACT_SET_VALUE;
        HemA11yNode *cl = hem_a11y_tree_add(t, HEM_A11Y_BUTTON, "Close", 1080, 640, 100, 32);
        cl->actions = HEM_A11Y_ACT_CLICK;
        hem_a11y_tree_close(t);
    }
    hem_a11y_tree_end(t);
}

static const HemA11yNode *by_name(const HemA11yTree *t, const char *name) {
    for (int i = 0; i < t->n; ++i) {
        if (strcmp(t->nodes[i].name, name) == 0) {
            return &t->nodes[i];
        }
    }
    return NULL;
}

static const cJSON *get(const cJSON *o, const char *k) {
    return cJSON_GetObjectItemCaseSensitive(o, k);
}

static double num(const cJSON *o, const char *k) {
    const cJSON *v = get(o, k);
    return cJSON_IsNumber(v) ? v->valuedouble : -1.0;
}

static const char *str(const cJSON *o, const char *k) {
    const cJSON *v = get(o, k);
    return cJSON_IsString(v) ? v->valuestring : "";
}

/* the node with this name anywhere under `o` (a tree answer), or NULL */
static const cJSON *find(const cJSON *o, const char *name) {
    if (!o) {
        return NULL;
    }
    if (strcmp(str(o, "name"), name) == 0) {
        return o;
    }
    for (const cJSON *k = get(o, "children") ? get(o, "children")->child : NULL; k; k = k->next) {
        const cJSON *f = find(k, name);
        if (f) {
            return f;
        }
    }
    return NULL;
}

static int count_nodes(const cJSON *o) {
    int n = 1;
    for (const cJSON *k = get(o, "children") ? get(o, "children")->child : NULL; k; k = k->next) {
        n += count_nodes(k);
    }
    return n;
}

static int has_state(const cJSON *node, const char *state) {
    for (const cJSON *s = get(node, "states") ? get(node, "states")->child : NULL; s; s = s->next) {
        if (cJSON_IsString(s) && strcmp(s->valuestring, state) == 0) {
            return 1;
        }
    }
    return 0;
}

static int has_action(const cJSON *node, const char *action) {
    for (const cJSON *s = get(node, "actions") ? get(node, "actions")->child : NULL; s;
         s = s->next) {
        if (cJSON_IsString(s) && strcmp(s->valuestring, action) == 0) {
            return 1;
        }
    }
    return 0;
}

static cJSON *answer(const HemA11yTree *t, const HemA11yRevs *rv, const HemA11yJsonOpts *o) {
    char err[256] = "";
    cJSON *a = hem_a11y_tree_json(t, rv, o, err, sizeof err);
    if (!a) {
        fprintf(stderr, "tree_json: %s\n", err);
    }
    return a;
}

static void test_ids(void) {
    HemA11yTree *a = (HemA11yTree *)calloc(1, sizeof *a);
    HemA11yTree *b = (HemA11yTree *)calloc(1, sizeof *b);
    frame(a, "Ready", 0, 0);
    frame(b, "Running", 1, 1); /* other values, a dialog and a node more */
    const char *names[] = {"Run", "Log", "Range", "Probe signals", "Hidden", "Status"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        const HemA11yNode *x = by_name(a, names[i]), *y = by_name(b, names[i]);
        CHECK(x && y && x->id == y->id);
    }
    char buf[32];
    const HemA11yNode *run = by_name(a, "Run");
    hem_a11y_json_id(run->id, buf, sizeof buf);
    CHECK(buf[0] == 'n' && hem_a11y_json_parse_id(buf) == run->id);
    hem_a11y_json_id(HEM_A11Y_ROOT_ID, buf, sizeof buf);
    CHECK(strcmp(buf, "n1") == 0);
    CHECK(hem_a11y_json_parse_id("") == 0 && hem_a11y_json_parse_id("n") == 0);
    CHECK(hem_a11y_json_parse_id("1f") == 0 && hem_a11y_json_parse_id("nxyz") == 0);
    CHECK(hem_a11y_json_parse_id("n12345678901234567") == 0); /* 17 digits: too long */
    CHECK(hem_a11y_json_parse_id("nFF") == 255);
    /* names of filters and actions */
    CHECK(hem_a11y_json_filter("visible") == HEM_A11Y_FILTER_VISIBLE);
    CHECK(hem_a11y_json_filter("changed_since") == HEM_A11Y_FILTER_CHANGED);
    CHECK(hem_a11y_json_filter("everything") == -1 && hem_a11y_json_filter(NULL) == -1);
    CHECK(hem_a11y_json_action("click") == HEM_A11Y_ACT_CLICK);
    CHECK(hem_a11y_json_action("scroll_into_view") == HEM_A11Y_ACT_FOCUS);
    CHECK(hem_a11y_json_action("delete") == 0);
    free(a);
    free(b);
}

static void test_filters(void) {
    HemA11yTree *t = (HemA11yTree *)calloc(1, sizeof *t);
    frame(t, "Ready", 0, 0);
    HemA11yRevs *rv = hem_a11y_revs_new();
    CHECK(rv != NULL);
    hem_a11y_revs_update(rv, t);
    HemA11yJsonOpts o;
    hem_a11y_json_defaults(&o);
    o.max_depth = 16;
    cJSON *a = answer(t, rv, &o);
    CHECK(a != NULL);
    const cJSON *tree = get(a, "tree");
    CHECK(strcmp(str(a, "filter"), "visible") == 0 && num(a, "revision") == 1.0);
    CHECK(strcmp(str(tree, "role"), "window") == 0 && strcmp(str(tree, "id"), "n1") == 0);
    CHECK(find(tree, "Run") != NULL && find(tree, "Hidden") == NULL); /* outside its panel */
    const cJSON *sw = find(tree, "Log");
    CHECK(sw && strcmp(str(sw, "role"), "switch") == 0 && has_state(sw, "unchecked") &&
          has_state(sw, "focused") && has_action(sw, "click") &&
          has_action(sw, "scroll_into_view"));
    const cJSON *q = find(tree, "Range");
    CHECK(q && num(get(q, "number"), "value") == 60.0 && num(get(q, "number"), "max") == 120.0 &&
          strcmp(str(q, "value"), "60 dB") == 0 && has_action(q, "set_value"));
    CHECK(num(a, "shown") == num(a, "total") && !cJSON_IsTrue(get(a, "truncated")));
    CHECK(strcmp(str(a, "focus"), str(sw, "id")) == 0);
    cJSON_Delete(a);

    /* all: the hidden button too, marked offscreen */
    o.filter = HEM_A11Y_FILTER_ALL;
    a = answer(t, rv, &o);
    const cJSON *hid = find(get(a, "tree"), "Hidden");
    CHECK(hid && has_state(hid, "offscreen") && num(a, "total") == t->n);
    cJSON_Delete(a);

    /* focused: the path from the window to the switch */
    o.filter = HEM_A11Y_FILTER_FOCUSED;
    a = answer(t, rv, &o);
    const cJSON *nodes = get(a, "nodes");
    CHECK(cJSON_GetArraySize(nodes) == 3);
    CHECK(strcmp(str(cJSON_GetArrayItem(nodes, 0), "role"), "window") == 0);
    CHECK(strcmp(str(cJSON_GetArrayItem(nodes, 2), "name"), "Log") == 0);
    CHECK(strcmp(str(cJSON_GetArrayItem(nodes, 2), "path"), "Simulation") == 0);
    cJSON_Delete(a);

    /* interactive: Run, Log, Range and Hidden, paged two at a time */
    o.filter = HEM_A11Y_FILTER_INTERACTIVE;
    o.max_nodes = 2;
    a = answer(t, rv, &o);
    CHECK(num(a, "total") == 4 && num(a, "shown") == 2 && cJSON_IsTrue(get(a, "truncated")));
    CHECK(strcmp(str(a, "next_cursor"), "2") == 0);
    CHECK(strcmp(str(cJSON_GetArrayItem(get(a, "nodes"), 0), "name"), "Run") == 0);
    cJSON_Delete(a);
    o.cursor = 2;
    a = answer(t, rv, &o);
    CHECK(num(a, "shown") == 2 && !cJSON_IsTrue(get(a, "truncated")) && !get(a, "next_cursor"));
    CHECK(strcmp(str(cJSON_GetArrayItem(get(a, "nodes"), 1), "name"), "Hidden") == 0);
    cJSON_Delete(a);
    hem_a11y_revs_free(rv);
    free(t);
}

static void test_caps(void) {
    HemA11yTree *t = (HemA11yTree *)calloc(1, sizeof *t);
    frame(t, "Ready", 0, 0);
    HemA11yJsonOpts o;
    hem_a11y_json_defaults(&o);
    /* depth 2: the window, its panels and their children; the image's table is cut */
    o.max_depth = 2;
    cJSON *a = answer(t, NULL, &o);
    const cJSON *img = find(get(a, "tree"), "Probe signals");
    CHECK(img && !get(img, "children") && num(img, "more") == 1);
    CHECK(cJSON_IsTrue(get(a, "truncated")) &&
          strncmp(str(a, "hint"), "Cut at max_depth.", 17) == 0);
    CHECK(num(a, "shown") == count_nodes(get(a, "tree")));
    cJSON_Delete(a);
    /* four nodes: breadth first, so the window and both panels come before any control */
    o.max_depth = 16;
    o.max_nodes = 4;
    a = answer(t, NULL, &o);
    CHECK(num(a, "shown") == 4 && count_nodes(get(a, "tree")) == 4);
    CHECK(find(get(a, "tree"), "Top bar") && find(get(a, "tree"), "Simulation"));
    CHECK(strncmp(str(a, "hint"), "Cut at max_nodes.", 17) == 0);
    cJSON_Delete(a);
    /* over the caps: clamped, not refused */
    o.max_depth = 1000;
    o.max_nodes = 1000000;
    a = answer(t, NULL, &o);
    CHECK(a && num(a, "shown") == num(a, "total"));
    cJSON_Delete(a);
    /* a root by name and by id; a stale id is refused */
    CHECK(hem_a11y_json_root(t, "simulation") == by_name(t, "Simulation")->id);
    CHECK(hem_a11y_json_root(t, "window") == HEM_A11Y_ROOT_ID);
    CHECK(hem_a11y_json_root(t, NULL) == HEM_A11Y_ROOT_ID);
    CHECK(hem_a11y_json_root(t, "top") == by_name(t, "Top bar")->id);
    CHECK(hem_a11y_json_root(t, "probe SIGNALS") == by_name(t, "Probe signals")->id);
    CHECK(hem_a11y_json_root(t, "sheet") == 0); /* no dialog open */
    CHECK(hem_a11y_json_root(t, "nowhere") == 0);
    char id[32];
    hem_a11y_json_id(by_name(t, "Simulation")->id, id, sizeof id);
    CHECK(hem_a11y_json_root(t, id) == by_name(t, "Simulation")->id);
    o.root = 0x1234567ull;
    char err[200] = "";
    CHECK(hem_a11y_tree_json(t, NULL, &o, err, sizeof err) == NULL && strstr(err, "stale"));
    free(t);
}

static void test_changes(void) {
    HemA11yTree *t = (HemA11yTree *)calloc(1, sizeof *t);
    HemA11yRevs *rv = hem_a11y_revs_new();
    frame(t, "Ready", 0, 1);
    CHECK(hem_a11y_revs_update(rv, t) == 1);
    frame(t, "Ready", 0, 1);
    CHECK(hem_a11y_revs_update(rv, t) == 1); /* the same tree: no new revision */
    frame(t, "Running", 0, 0);               /* the status changes, Extra goes */
    CHECK(hem_a11y_revs_update(rv, t) == 2);
    CHECK(hem_a11y_revs_node(rv, by_name(t, "Status")->id) == 2);
    CHECK(hem_a11y_revs_node(rv, by_name(t, "Run")->id) == 1);
    HemA11yJsonOpts o;
    hem_a11y_json_defaults(&o);
    o.filter = HEM_A11Y_FILTER_CHANGED;
    o.since = 1;
    cJSON *a = answer(t, rv, &o);
    const cJSON *nodes = get(a, "nodes");
    CHECK(cJSON_GetArraySize(nodes) == 1 &&
          strcmp(str(cJSON_GetArrayItem(nodes, 0), "name"), "Status") == 0 &&
          strcmp(str(cJSON_GetArrayItem(nodes, 0), "value"), "Running") == 0);
    CHECK(cJSON_GetArraySize(get(a, "removed")) == 1 && cJSON_IsTrue(get(a, "removed_complete")));
    CHECK(num(a, "revision") == 2 && num(a, "since") == 1);
    cJSON_Delete(a);
    o.since = 2; /* nothing after the current revision */
    a = answer(t, rv, &o);
    CHECK(cJSON_GetArraySize(get(a, "nodes")) == 0 && cJSON_GetArraySize(get(a, "removed")) == 0);
    cJSON_Delete(a);
    /* a dialog opens: its nodes are new, and "sheet" finds it */
    frame(t, "Running", 1, 0);
    CHECK(hem_a11y_revs_update(rv, t) == 3);
    o.since = 2;
    a = answer(t, rv, &o);
    CHECK(cJSON_GetArraySize(get(a, "nodes")) == 3); /* the dialog, its field, its button */
    CHECK(get(a, "dialog") != NULL);
    cJSON_Delete(a);
    CHECK(hem_a11y_json_root(t, "sheet") == by_name(t, "Settings")->id);
    CHECK(hem_a11y_json_modal(t) == by_name(t, "Settings"));
    CHECK(hem_a11y_json_under(t, by_name(t, "Close")->id, by_name(t, "Settings")->id));
    CHECK(!hem_a11y_json_under(t, by_name(t, "Run")->id, by_name(t, "Settings")->id));
    hem_a11y_revs_free(rv);
    free(t);
}

static void test_privacy_and_text(void) {
    HemA11yTree *t = (HemA11yTree *)calloc(1, sizeof *t);
    frame(t, "Ready", 1, 0);
    HemA11yJsonOpts o;
    hem_a11y_json_defaults(&o);
    o.filter = HEM_A11Y_FILTER_ALL;
    o.max_depth = 16;
    o.secrets[0] = "0123456789abcdef0123";
    cJSON *a = answer(t, NULL, &o);
    char *text = cJSON_PrintUnformatted(a);
    CHECK(text && !strstr(text, "0123456789abcdef0123") && !strstr(text, "hunter2"));
    free(text);
    const cJSON *pw = find(get(a, "tree"), "Password");
    CHECK(pw && cJSON_IsTrue(get(pw, "redacted")) && !get(pw, "value"));
    CHECK(hem_a11y_json_secret(by_name(t, "Password")) && !hem_a11y_json_secret(by_name(t, "Run")));
    /* the description: cut before the two-byte character, with an ellipsis */
    const cJSON *img = find(get(a, "tree"), "Probe signals");
    const char *d = str(img, "description");
    CHECK(strlen(d) == 119 + 3 && strcmp(d + 119, "\xe2\x80\xa6") == 0);
    CHECK(cJSON_IsTrue(get(img, "description_cut")));
    cJSON_Delete(a);
    o.include_text = 1;
    a = answer(t, NULL, &o);
    img = find(get(a, "tree"), "Probe signals");
    CHECK(strlen(str(img, "description")) == 200 && !get(img, "description_cut"));
    cJSON_Delete(a);
    /* bounds in logical pixels: the window at scale 2 */
    o.scale = 2.0f;
    a = answer(t, NULL, &o);
    const cJSON *run = find(get(a, "tree"), "Run");
    const cJSON *b = get(run, "bounds");
    CHECK(cJSON_GetArraySize(b) == 4 && cJSON_GetArrayItem(b, 0)->valuedouble == 658.0 &&
          cJSON_GetArrayItem(b, 2)->valuedouble == 50.0);
    CHECK(cJSON_GetArrayItem(get(a, "size"), 0)->valuedouble == 800.0);
    cJSON_Delete(a);
    /* one node, as app_ui_act returns it */
    cJSON *one = hem_a11y_node_json(t, by_name(t, "Log"), NULL, &o);
    CHECK(one && strcmp(str(one, "name"), "Log") == 0 &&
          strcmp(str(one, "path"), "Simulation") == 0 && !get(one, "children"));
    cJSON_Delete(one);
    free(t);
}

int main(void) {
    RUN_TEST(test_ids);
    RUN_TEST(test_filters);
    RUN_TEST(test_caps);
    RUN_TEST(test_changes);
    RUN_TEST(test_privacy_and_text);
    return TEST_EXIT();
}
