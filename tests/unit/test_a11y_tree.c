/*
 * The accessibility tree (src/app/a11y_tree.c) that screen readers are given (WCAG 2.2 SC 4.1.2
 * Name, Role, Value; DESIGN.md "Screen readers"):
 *
 *   - roles, names, values and states land on the nodes, under the right container;
 *   - ids stay the same from one frame to the next (a screen reader keeps its place), also
 *     for two controls with the same name;
 *   - the focus order follows the focus ring, and the tree's focus is the focused control;
 *   - live updates: the run status and the time read-out keep their nodes while their values
 *     change, the change shows in the tree's hash, the status is a polite live region and the
 *     time read-out is not live (it would talk over everything while a run goes);
 *   - actions queue across threads and come back in order;
 *   - with AccessKit built in, the tree becomes an AccessKit update with every node.
 */
#include "hem_test.h"

#include "app/a11y_ak.h"
#include "app/a11y_ak_api.h"
#include "app/a11y_tree.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int k_ring = 0; /* any address stands for a focus ring */

/* One frame of a small window: a top bar with the run status and the time, a panel with a
 * Run button, a switch and two "Edit" buttons, and the focus on control `focus`. */
static void frame(HemA11yTree *t, const char *status, const char *time, int focus) {
    hem_a11y_tree_begin(t, "HEM", 1600.0f, 900.0f);
    hem_a11y_tree_open(t, HEM_A11Y_PANE, "Top bar", 0, 0, 1600, 44);
    HemA11yNode *st = hem_a11y_tree_add(t, HEM_A11Y_STATUS, "Status", 8, 8, 120, 28);
    snprintf(st->value, sizeof st->value, "%s", status);
    st->live = HEM_A11Y_LIVE_POLITE;
    HemA11yNode *tm = hem_a11y_tree_add(t, HEM_A11Y_LABEL, "Time", 140, 8, 160, 28);
    snprintf(tm->value, sizeof tm->value, "%s", time);
    hem_a11y_tree_close(t);
    hem_a11y_tree_open(t, HEM_A11Y_PANE, "Simulation", 1300, 52, 300, 600);
    const char *names[4] = {"Run", "Smooth field", "Edit", "Edit"};
    const HemA11yRole roles[4] = {HEM_A11Y_BUTTON, HEM_A11Y_SWITCH, HEM_A11Y_BUTTON,
                                  HEM_A11Y_BUTTON};
    for (int i = 0; i < 4; ++i) {
        HemA11yNode *n =
            hem_a11y_tree_add(t, roles[i], names[i], 1316, 60.0f + 32.0f * (float)i, 200, 24);
        n->ring = &k_ring;
        n->ring_index = i + 1;
        n->focused = focus == i + 1;
        n->actions = HEM_A11Y_ACT_FOCUS | HEM_A11Y_ACT_CLICK;
        if (roles[i] == HEM_A11Y_SWITCH) {
            n->toggled = 1;
        }
    }
    hem_a11y_tree_close(t);
    hem_a11y_tree_end(t);
}

static const HemA11yNode *by_name(const HemA11yTree *t, const char *name, int k) {
    for (int i = 0; i < t->n; ++i) {
        if (strcmp(t->nodes[i].name, name) == 0 && k-- == 0) {
            return &t->nodes[i];
        }
    }
    return NULL;
}

static void test_roles_and_names(void) {
    HemA11yTree *t = (HemA11yTree *)calloc(1, sizeof *t);
    frame(t, "Ready", "0 s", 0);
    CHECK(t->n == 9); /* window, 2 panes, 2 in the top bar, 4 controls */
    CHECK(t->nodes[0].role == HEM_A11Y_WINDOW && t->nodes[0].id == HEM_A11Y_ROOT_ID);
    const HemA11yNode *pane = by_name(t, "Simulation", 0);
    const HemA11yNode *run = by_name(t, "Run", 0);
    const HemA11yNode *sw = by_name(t, "Smooth field", 0);
    CHECK(pane && run && sw);
    if (!pane || !run || !sw) {
        free(t);
        return;
    }
    CHECK(pane->role == HEM_A11Y_PANE && pane->parent == HEM_A11Y_ROOT_ID);
    CHECK(run->role == HEM_A11Y_BUTTON && run->parent == pane->id);
    CHECK(sw->role == HEM_A11Y_SWITCH && sw->toggled == 1);
    CHECK(strcmp(hem_a11y_role_name(HEM_A11Y_SWITCH), "switch") == 0);
    /* every node has a name; ids are unique */
    for (int i = 0; i < t->n; ++i) {
        CHECK(t->nodes[i].name[0] != '\0');
        for (int j = i + 1; j < t->n; ++j) {
            CHECK(t->nodes[i].id != t->nodes[j].id);
        }
        CHECK(hem_a11y_tree_find(t, t->nodes[i].id) == &t->nodes[i]);
    }
    free(t);
}

static void test_stable_ids(void) {
    HemA11yTree *a = (HemA11yTree *)calloc(1, sizeof *a);
    HemA11yTree *b = (HemA11yTree *)calloc(1, sizeof *b);
    frame(a, "Ready", "0 s", 0);
    frame(b, "Running", "1.2 ns", 2);
    for (int i = 0; i < a->n; ++i) {
        CHECK(a->nodes[i].id == b->nodes[i].id); /* the same controls keep their ids */
    }
    /* two buttons called "Edit" are two nodes */
    const HemA11yNode *e0 = by_name(a, "Edit", 0), *e1 = by_name(a, "Edit", 1);
    CHECK(e0 && e1 && e0->id != e1->id);
    free(a);
    free(b);
}

static void test_focus(void) {
    HemA11yTree *t = (HemA11yTree *)calloc(1, sizeof *t);
    frame(t, "Ready", "0 s", 0);
    CHECK(t->focus == HEM_A11Y_ROOT_ID); /* nothing focused: the window */
    uint64_t ids[8];
    const int n = hem_a11y_tree_focus_order(t, &k_ring, ids, 8);
    CHECK(n == 4);
    CHECK(n == 4 && ids[0] == by_name(t, "Run", 0)->id);
    CHECK(n == 4 && ids[1] == by_name(t, "Smooth field", 0)->id);
    CHECK(n == 4 && ids[3] == by_name(t, "Edit", 1)->id);
    frame(t, "Ready", "0 s", 2);
    CHECK(t->focus == by_name(t, "Smooth field", 0)->id);
    free(t);
}

static void test_live_updates(void) {
    HemA11yTree *a = (HemA11yTree *)calloc(1, sizeof *a);
    HemA11yTree *b = (HemA11yTree *)calloc(1, sizeof *b);
    frame(a, "Ready", "0 s", 0);
    frame(b, "Ready", "0 s", 0);
    CHECK(hem_a11y_tree_hash(a) == hem_a11y_tree_hash(b)); /* nothing changed: no update */
    frame(b, "Running", "0 s", 0);
    CHECK(hem_a11y_tree_hash(a) != hem_a11y_tree_hash(b)); /* the status changed */
    const HemA11yNode *sa = by_name(a, "Status", 0), *sb = by_name(b, "Status", 0);
    CHECK(sa->id == sb->id && strcmp(sb->value, "Running") == 0);
    CHECK(sb->role == HEM_A11Y_STATUS && sb->live == HEM_A11Y_LIVE_POLITE);
    const uint64_t before = hem_a11y_tree_hash(b);
    frame(b, "Running", "12.5 ps", 0);
    CHECK(hem_a11y_tree_hash(b) != before); /* the time read-out changed */
    const HemA11yNode *ta = by_name(a, "Time", 0), *tb = by_name(b, "Time", 0);
    CHECK(ta->id == tb->id && strcmp(tb->value, "12.5 ps") == 0);
    CHECK(tb->live == HEM_A11Y_LIVE_OFF); /* read on demand, not announced at every step */
    free(a);
    free(b);
}

static void test_actions(void) {
    HemA11yAction out[HEM_A11Y_MAX_ACTIONS];
    (void)hem_a11y_actions_take(out, HEM_A11Y_MAX_ACTIONS); /* empty the queue */
    HemA11yAction a = {.target = 42, .kind = HEM_A11Y_ACT_CLICK};
    CHECK(hem_a11y_actions_push(&a) == 0);
    a.target = 43;
    a.kind = HEM_A11Y_ACT_SET_VALUE;
    snprintf(a.value, sizeof a.value, "10 nm");
    CHECK(hem_a11y_actions_push(&a) == 0);
    const int n = hem_a11y_actions_take(out, HEM_A11Y_MAX_ACTIONS);
    CHECK(n == 2);
    CHECK(n == 2 && out[0].target == 42 && out[0].kind == HEM_A11Y_ACT_CLICK);
    CHECK(n == 2 && out[1].target == 43 && strcmp(out[1].value, "10 nm") == 0);
    CHECK(hem_a11y_actions_take(out, HEM_A11Y_MAX_ACTIONS) == 0);
    /* a full queue refuses more instead of growing */
    for (int i = 0; i < HEM_A11Y_MAX_ACTIONS; ++i) {
        CHECK(hem_a11y_actions_push(&a) == 0);
    }
    CHECK(hem_a11y_actions_push(&a) != 0);
    CHECK(hem_a11y_actions_take(out, HEM_A11Y_MAX_ACTIONS) == HEM_A11Y_MAX_ACTIONS);
}

/* Each window's hub keeps its own actions and tree (view windows have their own). */
static void test_hubs(void) {
    HemA11yHub *h = hem_a11y_hub_new();
    CHECK(h != NULL);
    if (!h) {
        return;
    }
    HemA11yAction out[4];
    (void)hem_a11y_actions_take(out, 4); /* the main window's queue, emptied */
    HemA11yAction a = {.target = 7, .kind = HEM_A11Y_ACT_CLICK};
    CHECK(hem_a11y_hub_push(h, &a) == 0);
    CHECK(hem_a11y_actions_take(out, 4) == 0); /* not in the main window's queue */
    CHECK(hem_a11y_hub_take(h, out, 4) == 1 && out[0].target == 7);
    HemA11yTree *t = (HemA11yTree *)calloc(1, sizeof *t);
    frame(t, "Ready", "0 s", 0);
    hem_a11y_hub_publish(h, t);
    free(t);
    hem_a11y_hub_free(h);
}

static void test_full_tree(void) {
    HemA11yTree *t = (HemA11yTree *)calloc(1, sizeof *t);
    hem_a11y_tree_begin(t, "HEM", 100, 100);
    int added = 0;
    for (int i = 0; i < HEM_A11Y_MAX_NODES + 10; ++i) {
        added += hem_a11y_tree_add(t, HEM_A11Y_LABEL, "x", 0, 0, 1, 1) != NULL;
    }
    CHECK(added == HEM_A11Y_MAX_NODES - 1 && t->dropped == 11);
    free(t);
}

#if defined(HEM_HAVE_ACCESSKIT)
static void test_accesskit_update(void) {
    /* the library next to the test, loaded at run time as the app loads it */
    char err[300];
    const int loaded = hem_ak_load(err, sizeof err);
    if (loaded != 0) {
        fprintf(stderr, "  %s\n", err);
    }
    CHECK(loaded == 0);
    if (loaded != 0) {
        return;
    }
    HemA11yTree *t = (HemA11yTree *)calloc(1, sizeof *t);
    frame(t, "Running", "1.2 ns", 1);
    struct accesskit_tree_update *u = hem_a11y_ak_build(t);
    CHECK(u != NULL);
    char *dbg = u ? hem_ak.accesskit_tree_update_debug(u) : NULL;
    CHECK(dbg != NULL);
    if (dbg) {
        /* the update names the controls and their roles */
        CHECK(strstr(dbg, "Run") != NULL);
        CHECK(strstr(dbg, "Smooth field") != NULL);
        CHECK(strstr(dbg, "Running") != NULL);
        CHECK(strstr(dbg, "Switch") != NULL || strstr(dbg, "switch") != NULL);
        hem_ak.accesskit_string_free(dbg);
    }
    if (u) {
        hem_ak.accesskit_tree_update_free(u);
    }
    free(t);
}
#endif

int main(void) {
    RUN_TEST(test_roles_and_names);
    RUN_TEST(test_stable_ids);
    RUN_TEST(test_focus);
    RUN_TEST(test_live_updates);
    RUN_TEST(test_actions);
    RUN_TEST(test_hubs);
    RUN_TEST(test_full_tree);
#if defined(HEM_HAVE_ACCESSKIT)
    RUN_TEST(test_accesskit_update);
#else
    printf("  built without AccessKit: the AccessKit update is not checked\n");
#endif
    return TEST_EXIT();
}
