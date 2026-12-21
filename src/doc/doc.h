/*
 * Documents, operators and undo (internal). A document is a JSON object (today: a scene in the
 * scene format). Every change to it is an operator: a named action with typed parameters
 * (described by an option set, schema/options.h), a precondition, and an execution that changes
 * the document. The history keeps each step as a pair of JSON merge patches (redo, undo), so the
 * app, scripts and MCP share one set of operators and one undo stack, and a group of steps can
 * be applied as one transaction that is kept or dropped whole.
 */
#ifndef HEM_DOC_DOC_H
#define HEM_DOC_DOC_H

#include "schema/options.h"

#include <cJSON.h>
#include <stddef.h>
#include <stdint.h>

/* ------------------------------------------------------------------ JSON helpers */

/* RFC 7386 merge patch: objects merge key by key, other values replace, null removes. Consumes
 * target and returns the result. */
cJSON *hem_json_merge(cJSON *target, const cJSON *patch);
/* The merge patch that turns a into b (NULL when they are equal; caller deletes). Arrays are
 * replaced whole. */
cJSON *hem_json_diff(const cJSON *a, const cJSON *b);

/* Property paths: segments separated by '/'; in a list a segment is an index or the "name" of
 * an item: "materials/copper/thermal/conductivity", "regions/0/cell", "world/end_time". */
const cJSON *hem_doc_get(const cJSON *doc, const char *path);
/* Set (a copy of) value at path, creating objects on the way. 0, or -1 with a message. */
int hem_doc_set(cJSON *doc, const char *path, const cJSON *value, char *err, size_t err_size);
int hem_doc_unset(cJSON *doc, const char *path, char *err, size_t err_size);
/* The option describing a path of a scene document, or NULL (unknown or not described). */
const HemOption *hem_doc_option(const cJSON *doc, const char *path, const HemOptionSet **set);
/* Keys of a scene document that the loader ignores because their option does not apply where
 * they are (an output's "axis" when it is not a slice): an array of messages, one per key,
 * "outputs/0/axis: 'axis' applies only when kind is slice, not volume; it is ignored" (the
 * same words property.set refuses it with). Empty when there are none; caller deletes. */
cJSON *hem_doc_warnings(const cJSON *doc);

/* ------------------------------------------------------------------ stable ids */

/* Design items, sketch entities and constraints have an immutable id beside their name
 * (docs/suite/cad.md, "Identity"): 16 lower-case hex digits, unique in the document, never
 * reused. The document's "ids" object holds the site's random seed and the next counter value;
 * a path segment may name a list item by its id as well as by its name or index. */
#define HEM_DOC_ID_LEN 16

int hem_doc_is_id(const char *s);
void hem_doc_id_text(uint64_t id, char out[HEM_DOC_ID_LEN + 1]);
/* Give the document an "ids" object with this seed when it has none. 0 or -1. */
int hem_doc_ids_init(cJSON *doc, uint64_t seed);
/* A new id from the document's seed and counter (created with fallback_seed when absent);
 * the counter advances, so the change is part of the operator's undo step. 0 or -1. */
int hem_doc_mint_id(cJSON *doc, uint64_t fallback_seed, char out[HEM_DOC_ID_LEN + 1]);
/* A seed for a new document: from the clock and the process (not for security). */
uint64_t hem_doc_new_seed(void);

/* ------------------------------------------------------------------ operators */

/* What is selected, as the property paths every editor and MCP use ("objects/plate",
 * "sketches/Sketch1/entities/L3"). */
typedef struct HemSelection {
    const char *const *paths;
    int count;
} HemSelection;

/* Operator flags */
enum {
    HEM_OPF_INTERNAL = 1, /* not listed for people (the Tools tab, menus, search) */
    HEM_OPF_MODAL = 2,    /* an interactive tool in the app that ends in one call */
    HEM_OPF_NO_UNDO = 4   /* reads only: no undo step */
};

typedef struct HemOperator {
    const char *name; /* "scene.patch", "item.add", "property.set", ... */
    const char *title;
    const char *description; /* one line: the Tools tab, search, op_list */
    const char *params;      /* option set id describing the parameters */
    /* precondition: 0 when the operator can run on doc with params, else -1 with a message */
    int (*poll)(const cJSON *doc, const cJSON *params, char *err, size_t err_size);
    /* change doc in place; may add to *result (an object) what the caller should know */
    int (*exec)(cJSON *doc, const cJSON *params, cJSON *result, char *err, size_t err_size);
} HemOperator;

/* An operator's metadata (docs/suite/cad.md, "Operators"), kept beside the operator tables so
 * they stay as they are: a domain registers a table of these by operator name. Anything left
 * NULL or 0 takes the default the accessors below give. */
typedef struct HemOperatorInfo {
    const char *name;       /* the operator it describes */
    const char *capability; /* the project capability it belongs to (hem_capability_*) */
    const char *category;   /* grouping in the Tools tab, menus and search */
    const char *shortcut;   /* default key, "Cmd+Shift+L" style */
    const char *label;      /* undo label (NULL: the title) */
    unsigned flags;         /* HEM_OPF_* */
    /* Is it relevant to what is selected (the Tools tab lists and ranks by it)? */
    int (*relevant)(const HemSelection *sel, const cJSON *doc);
    /* The selection kinds it applies to (doc/tools.h), space-separated: "none" (nothing
     * selected), "any" (anything selected), registered kinds ("object region"). Used when
     * `relevant` is NULL; NULL: the default rule. Fields are only ever appended below. */
    const char *kinds;
} HemOperatorInfo;

/* The metadata registered for an operator, or NULL (defaults apply). */
const HemOperatorInfo *hem_operator_info(const HemOperator *op);
/* Every metadata row of every domain's table (tests check each names an operator). */
int hem_operator_info_count(void);
const HemOperatorInfo *hem_operator_info_at(int index);

/* ------------------------------------------------------------------ capabilities (capability.c) */

/* A project capability: Modelling, Electronics, Drawings, Project management, each physics,
 * World, Generate, Content, and "core" for what every project has. Operators, panels, menus,
 * library sections and tools are registered under one; a capability that is off leaves no trace
 * in the interface, while search still finds its operators. */
typedef struct HemCapability {
    const char *id;    /* "core", "modelling", "physics.heat", ... */
    const char *title; /* "Modelling" */
    const char *description;
} HemCapability;

int hem_capability_count(void);
const HemCapability *hem_capability_at(int index);
const HemCapability *hem_capability_find(const char *id);

/* The operator's capability, category, undo label and shortcut, with defaults: the capability
 * and category follow the name's first part ("heat.setup" -> physics.heat, heat). */
const char *hem_operator_capability(const HemOperator *op);
const char *hem_operator_category(const HemOperator *op);
const char *hem_operator_label(const HemOperator *op);
const char *hem_operator_shortcut(const HemOperator *op);
unsigned hem_operator_flags(const HemOperator *op);
/* 1 when the operator belongs with the selection: its own rule, else the selection kinds it
 * names (doc/tools.h), or by default an operator that takes an "entity" or "path" parameter is
 * relevant when something is selected and the others when nothing is. */
int hem_operator_relevant(const HemOperator *op, const HemSelection *sel, const cJSON *doc);

/* How a caller runs operators: which capabilities are on (NULL: all), and a hook told of every
 * operator that ran (usage counts for Recent tools; NULL: none). */
typedef struct HemOpContext {
    int (*capability_on)(const char *capability, void *user);
    void (*used)(const char *op_name, void *user);
    void *user;
} HemOpContext;

/* A document's capabilities (docs/scene-format.md, "capabilities"): which are on, by registry
 * index. A document either names its set (`chosen`: the "capabilities" key, set by the person,
 * a template or an agent through project.capability.set) or has none, and then the set
 * follows what it holds (hem_capabilities_used: a scene with sources has Electromagnetics, one
 * with a heat module Heat, ...), so a document made before capabilities shows everything it
 * uses. Core is always on. */
#define HEM_CAPABILITY_MAX 32
typedef struct HemCapabilitySet {
    unsigned char on[HEM_CAPABILITY_MAX];
    int chosen; /* the document names its set */
} HemCapabilitySet;

/* The registry index of a capability, or -1. */
int hem_capability_index(const char *id);
/* The capability of a world physics module's kind ("heat" -> "physics.heat"), or NULL (the
 * reference modules belong to core). */
const char *hem_capability_of_module(const char *kind);
/* What the document's contents use (core always). */
void hem_capabilities_used(const cJSON *doc, HemCapabilitySet *out);
/* The document's set: the one it names, else what it uses. */
void hem_capabilities_get(const cJSON *doc, HemCapabilitySet *out);
/* 1 when capability `id` is on in the set (core: always; an unknown id: never). */
int hem_capabilities_on(const HemCapabilitySet *set, const char *id);
/* Turn one capability on or off in the document. The "capabilities" key is written only while
 * the set differs from what the contents use, so turning one off and on again gives the
 * document back byte for byte. Core cannot be turned off. 0, or -1 with a message. */
int hem_capabilities_set(cJSON *doc, const char *id, int on, char *err, size_t err_size);
/* A suggestion to turn a capability on (DESIGN.md "One tool, not a bundle", rule A.4): what
 * the design holds that it would help with, in one sentence. Never acted on by itself; the
 * person turns it on or dismisses it ("Not now"), and a dismissal is kept in the document by its
 * `key`, which names the reason, so it comes back only when the reason changes. */
typedef struct HemCapabilitySuggestion {
    const char *capability; /* "physics.heat" */
    char reason[192];       /* "Copper and FR-4 have thermal properties: ..." */
    char key[96];           /* the reason as a key: "physics.heat:thermal:copper,fr4" */
} HemCapabilitySuggestion;

/* The suggestions for a document: one per capability that is off and that a detector finds a
 * reason for, leaving out those dismissed for the same reason. Returns how many (only `max` are
 * written). */
int hem_capabilities_suggest(const cJSON *doc, HemCapabilitySuggestion *out, int max);
/* Keep a dismissal (capabilities.dismissed). 0, or -1 with a message. */
int hem_capabilities_dismiss(cJSON *doc, const char *key, char *err, size_t err_size);

/* A project template: a kind of project and the capabilities it turns on (File > New project's
 * "What are you making?", the Capabilities page's Apply a template, MCP). */
typedef struct HemProjectTemplate {
    const char *id;    /* "antenna" */
    const char *title; /* "Antenna or RF part" */
    const char *description;
    const char *capabilities; /* space-separated ids */
} HemProjectTemplate;
int hem_project_template_count(void);
const HemProjectTemplate *hem_project_template_at(int index);
const HemProjectTemplate *hem_project_template_find(const char *id);
/* Set the document's capabilities to exactly the template's (core always). 0, or -1. */
int hem_project_template_apply(cJSON *doc, const char *id, char *err, size_t err_size);

/* The operator context of a document: an operator is refused when its capability is off in a
 * document that names its set (one that does not, takes every operator, as before). `set`
 * must outlive the context. */
HemOpContext hem_capabilities_context(const HemCapabilitySet *set);

/* ------------------------------------------------------------------ entities (entity.c) */

/* An object of the scene with all its aspects (shape, material and its physical groups,
 * placement, physics regions and modules, couplings), joined from wherever the scene format
 * keeps them. NULL when there is no such object; the caller deletes the result. */
cJSON *hem_doc_entity(const cJSON *doc, const char *name);
/* The entity operators (entity.physics.attach / detach, entity.rename, entity.remove). */
const HemOperator *hem_entity_operators(int *count);

int hem_operator_count(void);
const HemOperator *hem_operator_at(int index);
const HemOperator *hem_operator_find(const char *name);

/* Check params against the operator's option set and its precondition, then execute on doc.
 * On failure doc is unchanged. */
int hem_operator_run(const HemOperator *op, cJSON *doc, const cJSON *params, cJSON *result,
                     char *err, size_t err_size);
/* The same with a context: an operator of a capability that is off is refused ("Modelling is
 * turned off in this project: turn it on to use ..."), and the usage hook hears of each run. */
int hem_operator_run_ctx(const HemOperator *op, cJSON *doc, const cJSON *params, cJSON *result,
                         const HemOpContext *ctx, char *err, size_t err_size);

/* ------------------------------------------------------------------ history (history.c) */

/* One history for the app and hem-mcp (docs/suite/cad.md, "History"). Each step keeps what made
 * it (label, operator calls, site, time), the id of the step it follows, and the RFC 7386 merge
 * patches that redo and undo it. Its memory is counted in bytes: past the budget the oldest
 * steps are folded into a base snapshot, so the history never holds more than the budget. */
typedef struct HemDocHistory HemDocHistory;

#define HEM_DOC_HISTORY_BUDGET ((size_t)256 << 20) /* bytes: 256 MiB */

/* What made a step: its label ("Add line"), the operator calls ([{op, params}]; NULL when the
 * step was picked up from a direct edit) and the site that made it ("app", "mcp"). */
typedef struct HemDocStepInfo {
    const char *label;
    const cJSON *calls;
    const char *site;
} HemDocStepInfo;

/* A history kept within budget_bytes (0: HEM_DOC_HISTORY_BUDGET). */
HemDocHistory *hem_doc_history_new(size_t budget_bytes);
void hem_doc_history_free(HemDocHistory *h);
void hem_doc_history_clear(HemDocHistory *h);
/* Change the budget, folding at once what no longer fits (0: the default). */
void hem_doc_history_set_budget(HemDocHistory *h, size_t budget_bytes);
size_t hem_doc_history_budget(const HemDocHistory *h);
/* Bytes held: every step's patches, calls and record, and the base snapshot. */
size_t hem_doc_history_bytes(const HemDocHistory *h);
/* Steps folded into the base since the history began. */
int hem_doc_history_folded(const HemDocHistory *h);
/* The document before the oldest step kept, as compact JSON (NULL when it is not known). */
const char *hem_doc_history_base(const HemDocHistory *h);
/* Pin the site number in the high half of every step id (tests; otherwise random). */
void hem_doc_history_set_seed(HemDocHistory *h, unsigned seed);
/* Record a step from the document before and after (nothing when they are equal). Later
 * (undone) steps are dropped. 0, or -1 when out of memory. */
int hem_doc_history_record_step(HemDocHistory *h, const HemDocStepInfo *info, const cJSON *before,
                                const cJSON *after);
int hem_doc_history_record(HemDocHistory *h, const char *label, const cJSON *before,
                           const cJSON *after);
int hem_doc_history_can_undo(const HemDocHistory *h);
int hem_doc_history_can_redo(const HemDocHistory *h);
/* The label of the step Undo (undo 1) or Redo (undo 0) would take, or NULL. */
const char *hem_doc_history_label(const HemDocHistory *h, int undo);
/* The patch that undoes / redoes the current step (owned by the history, valid until the next
 * call), and its label; the caller applies it and then calls hem_doc_history_moved. NULL when
 * there is nothing. */
const cJSON *hem_doc_history_undo_patch(const HemDocHistory *h, const char **label);
const cJSON *hem_doc_history_redo_patch(const HemDocHistory *h, const char **label);
void hem_doc_history_moved(HemDocHistory *h, int undo);
/* Steps as JSON [{label, done, id, parent, time, site, ops, bytes}], oldest first (caller
 * deletes). */
cJSON *hem_doc_history_json(const HemDocHistory *h);
/* {steps, position, can_undo, can_redo, undo_label, redo_label, bytes, budget_bytes, folded}:
 * what MCP `history` and app_control answer (caller deletes). */
cJSON *hem_doc_history_summary(const HemDocHistory *h);
int hem_doc_history_position(const HemDocHistory *h);
int hem_doc_history_count(const HemDocHistory *h);
/* The history as the .hem chunk history.json keeps it (docs/hem-format.md): every step with its
 * patches and calls, and the position (caller deletes). With max_bytes (0: no limit) the
 * oldest steps are left out until it fits. */
cJSON *hem_doc_history_save(const HemDocHistory *h, size_t max_bytes);
/* Replace h's steps with a saved history whose current document is doc. The steps must lead
 * to exactly doc (undo back to the base, redo forward again), else it is refused and h is
 * unchanged. 0, or -1 with the reason. */
int hem_doc_history_load(HemDocHistory *h, const cJSON *saved, const cJSON *doc, char *err,
                         size_t err_size);
/* A label for a change picked up from a direct edit, from what changed: "Add object plate",
 * "Set world end time", "Rename plate to lid", "Edit materials". */
void hem_doc_change_label(const cJSON *before, const cJSON *after, char *out, size_t out_size);

#endif
