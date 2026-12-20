/*
 * The tools registry: what the app's Tools tab, the command search and MCP list for a selection
 * (DESIGN.md "One tool, not a bundle", rule B; PLAN.md Phase 12g item 12g.6; docs/suite/cad.md
 * "Operators"). A tool is an operator (doc/doc.h) that is not internal. This file adds what the
 * operator metadata needs around it:
 *
 *   - selection kinds: what one selected path is ("object", "region", later "sketch",
 *     "sketch.line", "face", "net"), registered per domain as constant tables, so the Tools tab
 *     can title its first section ("1 face selected") and an operator can name the kinds it
 *     applies to (HemOperatorInfo.kinds);
 *   - the lists the Tools tab shows: the tools for the selection, every tool grouped by
 *     category, and the command search's matches with the ones of a capability that is off
 *     marked, so they are listed dimmed with "Turn on <capability> to use this";
 *   - the one keymap: shortcuts normalised, and clashes found within a context.
 *
 * Everything here is constant data and pure functions over it; which capabilities are on and
 * what was used recently is the caller's (HemOpContext).
 *
 * A domain (the Sketcher, a physics module) joins in with two constant tables:
 *   const HemOperatorInfo *hem_<domain>_operator_info(int *count);   (capability.c's list)
 *   const HemSelectionKind *hem_<domain>_selection_kinds(int *count); (tools.c's list)
 * beside its operator table (ops.c's list). Fields of these structs are only ever appended, so
 * positional initialisers stay valid.
 */
#ifndef HEM_DOC_TOOLS_H
#define HEM_DOC_TOOLS_H

#include "doc/doc.h"

#include <cJSON.h>
#include <stddef.h>

/* ------------------------------------------------------------------ selection kinds */

/* What one selected path is. Kinds are tried in registry order, so a domain lists its most
 * specific kinds first ("sketch.line" before "sketch"). */
typedef struct HemSelectionKind {
    const char *id;         /* "object", "region", "sketch.line", ... ("none" and "mixed" are
                               reserved for the selection as a whole) */
    const char *capability; /* the capability that shows things of this kind */
    const char *one;        /* "object": "1 object selected" */
    const char *many;       /* "objects": "3 objects selected" */
    /* 1 when path is of this kind; doc may be NULL (decide by the path alone then) */
    int (*match)(const char *path, const cJSON *doc);
} HemSelectionKind;

int hem_selection_kind_count(void);
const HemSelectionKind *hem_selection_kind_at(int index);
const HemSelectionKind *hem_selection_kind_find(const char *id);
/* The kind of one path, or NULL when no kind matches it. */
const HemSelectionKind *hem_selection_kind_of(const char *path, const cJSON *doc);
/* The selection's kind: "none" when nothing is selected, the kind every path has, or "mixed"
 * (paths of different kinds, or a path of no known kind). */
const char *hem_selection_kind_id(const HemSelection *sel, const cJSON *doc);
/* The title of the Tools tab's first section: "Nothing selected", "1 object selected",
 * "2 regions selected", "3 items selected". */
void hem_selection_title(const HemSelection *sel, const cJSON *doc, char *buf, size_t size);

/* 1 when the operator applies to selections of kind `kind_id` ("none", "mixed" or a
 * registered kind), by its HemOperatorInfo.kinds, or else by the default rule of
 * hem_operator_relevant. Internal operators apply to nothing. */
int hem_operator_applies(const HemOperator *op, const char *kind_id);

/* ------------------------------------------------------------------ tool lists */

/* 1 when the operator is listed for people (not HEM_OPF_INTERNAL). */
int hem_tool_listed(const HemOperator *op);
/* 1 when the operator's capability is on in ctx (NULL ctx or no capability_on: all on). */
int hem_tool_capability_on(const HemOperator *op, const HemOpContext *ctx);

/* The Tools tab's first section: the listed tools of capabilities that are on that are relevant
 * to the selection (hem_operator_relevant), in registry order. Returns how many there are
 * (only `max` are written). */
int hem_tools_for_selection(const HemSelection *sel, const cJSON *doc, const HemOpContext *ctx,
                            const HemOperator **out, int max);
/* All tools: every listed tool of the capabilities that are on, sorted by category title, then
 * by title. Returns how many there are (only `max` are written). */
int hem_tools_all(const HemOpContext *ctx, const HemOperator **out, int max);
/* A category's title for the All tools groups: "Sketch", "Objects", "Heat" ("other" and
 * unknown ids: the id with its first letter upper-case, into buf). */
const char *hem_tool_category_title(const char *category, char *buf, size_t size);

/* One match of the command search. */
typedef struct HemToolMatch {
    const HemOperator *op;
    int score;          /* higher is better */
    int capability_off; /* its capability is off: list it dimmed, "Turn on X to use this" */
} HemToolMatch;

/* The command search over tools: every listed operator whose title, name, description or
 * category contains each word of `query` (case-insensitive; an empty query matches all),
 * capabilities on or off, best first (title starts with the query, then title contains it,
 * then the rest; ties in registry order). Returns how many match (only `max` are written). */
int hem_tools_search(const char *query, const HemOpContext *ctx, HemToolMatch *out, int max);
/* The hint of a match whose capability is off: "Turn on Heat to use this". */
void hem_tool_off_hint(const HemOperator *op, char *buf, size_t size);

/* ------------------------------------------------------------------ the keymap */

/* A shortcut in the one form every list uses: modifiers in the order Ctrl, Alt, Shift, Cmd,
 * then the key ("Cmd+Shift+L", "Ctrl+E", "F", "F11", "Space"). "Mod" is Cmd on macOS and Ctrl
 * elsewhere; "Option" is Alt; case and spaces do not matter. 0, or -1 when it is not a
 * shortcut (empty, no key, an unknown modifier). */
int hem_key_normalise(const char *in, char *out, size_t size);

/* A shortcut that is not an operator's (the app's menu keys and view keys). */
typedef struct HemKeyBinding {
    const char *key;     /* as written in the menus */
    const char *context; /* a selection kind id, "none", or "global" (applies everywhere) */
    const char *what;    /* "View > Fit view" */
} HemKeyBinding;

/* Two bindings that share a key within a context. */
typedef struct HemKeyClash {
    char key[32];      /* normalised */
    char a[96], b[96]; /* what each is: an operator's name or a binding's `what` */
} HemKeyClash;

/* Every clash among the operators' shortcuts and `fixed`: two bindings clash when their keys
 * normalise alike and their contexts overlap ("global" overlaps everything; an operator's
 * contexts are the selection kinds it applies to, "none" included). Operators of capabilities
 * that are off in ctx are left out (NULL ctx: all). Returns how many clash (only `max` are
 * written). An invalid shortcut counts as a clash with itself, named in `a`. */
int hem_keymap_clashes(const HemKeyBinding *fixed, int n_fixed, const HemOpContext *ctx,
                       HemKeyClash *out, int max);

#endif
