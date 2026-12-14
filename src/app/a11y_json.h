/*
 * The accessibility tree (a11y_tree.h) as JSON for an agent: what the MCP tool app_ui_tree and
 * the resource hem://ui/tree return (docs/mcp.md, "The UI tree"). The same nodes a screen
 * reader is given, with stable ids, so an agent can find a control and act on it with
 * app_ui_act through the screen reader's own action path.
 *
 *   - Ids are text ("n" and the node's 64-bit id in hex), stable from frame to frame.
 *   - Revisions: each time the tree changes, the revision goes up by one, and each node keeps
 *     the revision at which it last changed (HemA11yRevs), so `changed_since` lists only what
 *     changed and which nodes went away.
 *   - Size: a depth and a node count (defaults that fit a model's context, hard caps), taken
 *     breadth first so the top of the tree is always complete; a node whose children were cut
 *     says how many (`more`), and the answer says how to page.
 *   - Privacy: every string is bounded; the value of a password-like field and any string that
 *     contains a secret (the agent link's own token) are never returned.
 *
 * Plain data and cJSON, no drawing: tested on its own (tests/unit/test_a11y_json.c).
 */
#ifndef HEM_APP_A11Y_JSON_H
#define HEM_APP_A11Y_JSON_H

#include "app/a11y_tree.h"

#include <stddef.h>
#include <stdint.h>

struct cJSON;

/* ------------------------------------------------------------------ revisions */

/** How many removed nodes are remembered for `changed_since`. */
#define HEM_A11Y_REVS_REMOVED 512

/** The revision of a tree and of each of its nodes. */
typedef struct HemA11yRevs HemA11yRevs;
HemA11yRevs *hem_a11y_revs_new(void);
void hem_a11y_revs_free(HemA11yRevs *r);
/** Note the tree as it is now: new and changed nodes get the next revision, removed ones are
 *  remembered. Returns the tree's revision (unchanged when nothing changed). */
uint64_t hem_a11y_revs_update(HemA11yRevs *r, const HemA11yTree *t);
/** The tree's revision (0 before the first update). */
uint64_t hem_a11y_revs_revision(const HemA11yRevs *r);
/** The revision at which node `id` last changed (0: not known). */
uint64_t hem_a11y_revs_node(const HemA11yRevs *r, uint64_t id);

/* ------------------------------------------------------------------ JSON */

typedef enum HemA11yFilter {
    HEM_A11Y_FILTER_VISIBLE = 0, /* nodes on screen, as a tree (the default) */
    HEM_A11Y_FILTER_ALL,         /* every node, as a tree */
    HEM_A11Y_FILTER_FOCUSED,     /* the focused node and the nodes above it, as a list */
    HEM_A11Y_FILTER_INTERACTIVE, /* nodes that take an action, as a list */
    HEM_A11Y_FILTER_CHANGED      /* nodes changed after a revision, as a list */
} HemA11yFilter;

#define HEM_A11Y_JSON_DEPTH       4   /* default depth below the root */
#define HEM_A11Y_JSON_DEPTH_MAX   HEM_A11Y_MAX_DEPTH
#define HEM_A11Y_JSON_NODES       150 /* default nodes per answer */
#define HEM_A11Y_JSON_NODES_MAX   HEM_A11Y_MAX_NODES
#define HEM_A11Y_JSON_SHORT_TEXT  120 /* bytes of a description without include_text */
#define HEM_A11Y_JSON_PATH        200 /* bytes of a list entry's path */
#define HEM_A11Y_JSON_MAX_SECRETS 4

typedef struct HemA11yJsonOpts {
    uint64_t root;     /* the node to start from (0: the window) */
    int filter;        /* HemA11yFilter */
    int max_depth;     /* levels below the root (0: the default; capped) */
    int max_nodes;     /* nodes in the answer (0: the default; capped) */
    long long cursor;  /* the lists: entries to skip (a `next_cursor` from an earlier answer) */
    uint64_t since;    /* HEM_A11Y_FILTER_CHANGED: the revision to compare with */
    int include_text;  /* whole descriptions (else cut to HEM_A11Y_JSON_SHORT_TEXT bytes) */
    float scale;       /* window pixels per logical pixel (0: 1) */
    int window;        /* the window's index in the answer (-1: the main window) */
    const char *secrets[HEM_A11Y_JSON_MAX_SECRETS]; /* text never returned (NULL: none) */
} HemA11yJsonOpts;

/** Default options: the visible tree from the window, default depth and size. */
void hem_a11y_json_defaults(HemA11yJsonOpts *o);

/** The tree as JSON (caller deletes): the revision, the nodes as `o` asks, and how the answer
 *  was cut. NULL with a message in err when the root is not in the tree. */
struct cJSON *hem_a11y_tree_json(const HemA11yTree *t, const HemA11yRevs *revs,
                                 const HemA11yJsonOpts *o, char *err, size_t err_size);
/** One node as JSON, without its children (the answer of app_ui_act). */
struct cJSON *hem_a11y_node_json(const HemA11yTree *t, const HemA11yNode *n,
                                 const HemA11yRevs *revs, const HemA11yJsonOpts *o);

/** A node's id as text ("n" and hex digits; at least 18 bytes). */
void hem_a11y_json_id(uint64_t id, char *out, size_t size);
/** Text to a node id; 0 when it is not one. */
uint64_t hem_a11y_json_parse_id(const char *s);
/** A root given by id or by name: "window", a panel ("scene", "properties", "simulation",
 *  "probes", "log", "view", "timeline", "results", "top"), "menu", "sheet" (the dialog in
 *  front), or any node's name (containers first; letter case ignored). 0 when none. */
uint64_t hem_a11y_json_root(const HemA11yTree *t, const char *root);
/** A filter's name ("visible", "all", "focused", "interactive", "changed_since"); -1 when
 *  unknown. */
int hem_a11y_json_filter(const char *name);
/** An action's name ("focus", "click", "set_value", "increment", "decrement", "expand",
 *  "collapse") to its HEM_A11Y_ACT_* bit; 0 when unknown. "scroll_into_view" is the focus
 *  action (the focus ring scrolls its control into view). */
unsigned hem_a11y_json_action(const char *name);
/** 1 when the node is a password-like field: its value is never returned. */
int hem_a11y_json_secret(const HemA11yNode *n);
/** 1 when node `id` is `top` or under it. */
int hem_a11y_json_under(const HemA11yTree *t, uint64_t id, uint64_t top);
/** The modal dialog in front (the last one in the tree), or NULL. */
const HemA11yNode *hem_a11y_json_modal(const HemA11yTree *t);

#endif
