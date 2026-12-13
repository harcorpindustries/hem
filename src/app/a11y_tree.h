/*
 * The accessibility tree of the app's window: what a screen reader is told about the
 * interface the app draws itself. Every frame the widgets add a node for what they draw
 * (role, name, value, state, place, the actions it takes and where it sits in the Tab order;
 * src/app/a11y_ui.c), the finished tree is published, and the platform adapter hands it to
 * the system's accessibility interface through AccessKit (src/app/a11y_ak.c). Actions a
 * screen reader asks for (press, focus, set a value, step it, open or close) come back
 * through a queue and are carried out by the same widgets on the next frame.
 *
 * This file is plain data with no drawing or platform code, so it is tested on its own
 * (tests/unit/test_a11y_tree.c). It follows WCAG 2.2 SC 4.1.2 Name, Role, Value: every
 * control has a role, a name and its state and value; DESIGN.md ("Screen readers") maps the
 * rest.
 */
#ifndef HEM_APP_A11Y_TREE_H
#define HEM_APP_A11Y_TREE_H

#include <stddef.h>
#include <stdint.h>

#define HEM_A11Y_MAX_NODES 2048
#define HEM_A11Y_MAX_DEPTH 16
#define HEM_A11Y_ROOT_ID   1u /* the window */

typedef enum HemA11yRole {
    HEM_A11Y_WINDOW = 0,
    HEM_A11Y_PANE,   /* a panel or an area of the window */
    HEM_A11Y_DIALOG, /* a sheet or a question in front of the panels */
    HEM_A11Y_BUTTON,
    HEM_A11Y_SWITCH,
    HEM_A11Y_RADIO_GROUP, /* a segmented control */
    HEM_A11Y_RADIO,
    HEM_A11Y_TEXT_INPUT,
    HEM_A11Y_COMBO,
    HEM_A11Y_TREE_ITEM,
    HEM_A11Y_LINK,
    HEM_A11Y_LABEL,
    HEM_A11Y_STATUS, /* a state that changes on its own (run status, notices) */
    HEM_A11Y_HEADING,
    HEM_A11Y_IMAGE, /* a field view or plot, described in words */
    HEM_A11Y_SLIDER,
    HEM_A11Y_MENU_BAR,
    HEM_A11Y_MENU,
    HEM_A11Y_MENU_ITEM,
    HEM_A11Y_MENU_ITEM_CHECK, /* a menu item that is on or off */
    HEM_A11Y_MENU_ITEM_RADIO, /* one of a set of menu items */
    HEM_A11Y_TAB,             /* a category or page picker (Settings) */
    HEM_A11Y_TABLE,           /* a plot's data as a table */
    HEM_A11Y_ROW,
    HEM_A11Y_CELL,
    HEM_A11Y_COLUMN_HEADER,
    HEM_A11Y_ROLE_COUNT
} HemA11yRole;

/* actions a node takes from a screen reader */
enum {
    HEM_A11Y_ACT_FOCUS = 1u << 0,
    HEM_A11Y_ACT_CLICK = 1u << 1,
    HEM_A11Y_ACT_SET_VALUE = 1u << 2,
    HEM_A11Y_ACT_INCREMENT = 1u << 3,
    HEM_A11Y_ACT_DECREMENT = 1u << 4,
    HEM_A11Y_ACT_EXPAND = 1u << 5,
    HEM_A11Y_ACT_COLLAPSE = 1u << 6
};

enum { HEM_A11Y_LIVE_OFF = 0, HEM_A11Y_LIVE_POLITE = 1, HEM_A11Y_LIVE_ASSERTIVE = 2 };

typedef struct HemA11yNode {
    uint64_t id, parent;
    HemA11yRole role;
    char name[96];
    char value[160];
    char description[320];
    double num, num_min, num_max, num_step; /* a numeric value (has_num) */
    int has_num;
    signed char toggled;  /* -1 none, 0 off, 1 on */
    signed char expanded; /* -1 none, 0 closed, 1 open */
    unsigned char selected, disabled, modal, live;
    float x, y, w, h;                 /* in the window's pixels */
    unsigned actions;                 /* HEM_A11Y_ACT_* */
    const void *ring;                 /* the focus ring the control is on, NULL for none */
    int ring_index;                   /* its place in that ring's Tab order (1-based), 0 for none */
    int focused;                      /* it has the keyboard focus now */
    int caret, anchor, has_selection; /* text fields: caret and selection, in characters */
} HemA11yNode;

typedef struct HemA11yTree {
    HemA11yNode nodes[HEM_A11Y_MAX_NODES];
    int n;
    int dropped;    /* nodes that did not fit */
    uint64_t focus; /* the node with the keyboard focus (HEM_A11Y_ROOT_ID: the window) */
    uint64_t stack[HEM_A11Y_MAX_DEPTH];
    int depth;
    /* lookups in constant time: id -> node index + 1, and (parent, role, name) -> count */
    uint64_t idx_key[2 * HEM_A11Y_MAX_NODES];
    int idx_val[2 * HEM_A11Y_MAX_NODES];
    uint64_t occ_key[2 * HEM_A11Y_MAX_NODES];
    int occ_val[2 * HEM_A11Y_MAX_NODES];
} HemA11yTree;

/** Start a tree with its window node (`title`, w x h pixels). */
void hem_a11y_tree_begin(HemA11yTree *t, const char *title, float w, float h);

/** Add a node under the container open now; its id is stable from frame to frame (made
 *  from the container, the role, the name and how many such nodes came before it). NULL
 *  when the tree is full. */
HemA11yNode *hem_a11y_tree_add(HemA11yTree *t, HemA11yRole role, const char *name, float x, float y,
                               float w, float h);

/** Add a container (a panel, a dialog, a radio group) and make it the parent of the nodes
 *  added next, until hem_a11y_tree_close(). */
HemA11yNode *hem_a11y_tree_open(HemA11yTree *t, HemA11yRole role, const char *name, float x,
                                float y, float w, float h);
void hem_a11y_tree_close(HemA11yTree *t);
/** The container open now (HEM_A11Y_ROOT_ID at the top). */
uint64_t hem_a11y_tree_parent(const HemA11yTree *t);

/** Finish: the focus is the node marked focused, or the window. */
void hem_a11y_tree_end(HemA11yTree *t);

const HemA11yNode *hem_a11y_tree_find(const HemA11yTree *t, uint64_t id);
HemA11yNode *hem_a11y_tree_find_mut(HemA11yTree *t, uint64_t id);

/** Ids of the nodes in the Tab order of `ring`, in that order; returns how many. */
int hem_a11y_tree_focus_order(const HemA11yTree *t, const void *ring, uint64_t *ids, int max);

/** A hash of everything a screen reader is told, to tell a changed tree from the same one. */
uint64_t hem_a11y_tree_hash(const HemA11yTree *t);

/** The role's name for reports ("button", "switch", ...). */
const char *hem_a11y_role_name(HemA11yRole role);

/* ------------------------------------------------------------------ actions */

typedef struct HemA11yAction {
    uint64_t target;
    unsigned kind; /* one HEM_A11Y_ACT_* */
    char value[160];
    double num;
    int has_num;
} HemA11yAction;

#define HEM_A11Y_MAX_ACTIONS 32

/** The tree and the actions of one OS window, shared with its adapter's thread. */
typedef struct HemA11yHub HemA11yHub;
/** The main window's hub (always there), and a hub for a view window. */
HemA11yHub *hem_a11y_main_hub(void);
HemA11yHub *hem_a11y_hub_new(void);
void hem_a11y_hub_free(HemA11yHub *h);
/** The functions below on a given hub (NULL: the main window's). */
int hem_a11y_hub_push(HemA11yHub *h, const HemA11yAction *a);
int hem_a11y_hub_take(HemA11yHub *h, HemA11yAction *out, int max);
void hem_a11y_hub_publish(HemA11yHub *h, const HemA11yTree *t);
void *hem_a11y_hub_with(HemA11yHub *h, void *(*fn)(const HemA11yTree *t, void *arg), void *arg);

/** Queue an action from a screen reader (any thread). 0 when it was queued. */
int hem_a11y_actions_push(const HemA11yAction *a);
/** Take the queued actions (the UI thread, once a frame); returns how many. */
int hem_a11y_actions_take(HemA11yAction *out, int max);

/* ------------------------------------------------------------------ the published tree */

/** Make `t` the tree the platform adapter reads (a copy; any thread may read it). */
void hem_a11y_publish(const HemA11yTree *t);
/** Run `fn` on the published tree while it is locked; returns what fn returns, or NULL
 *  before anything was published. */
void *hem_a11y_with_published(void *(*fn)(const HemA11yTree *t, void *arg), void *arg);

#endif
