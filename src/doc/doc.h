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

/* ------------------------------------------------------------------ operators */

typedef struct HemOperator {
    const char *name; /* "scene.patch", "item.add", "property.set", ... */
    const char *title;
    const char *description;
    const char *params; /* option set id describing the parameters */
    /* precondition: 0 when the operator can run on doc with params, else -1 with a message */
    int (*poll)(const cJSON *doc, const cJSON *params, char *err, size_t err_size);
    /* change doc in place; may add to *result (an object) what the caller should know */
    int (*exec)(cJSON *doc, const cJSON *params, cJSON *result, char *err, size_t err_size);
} HemOperator;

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

/* ------------------------------------------------------------------ history */

typedef struct HemDocHistory HemDocHistory;

HemDocHistory *hem_doc_history_new(int max_steps);
void hem_doc_history_free(HemDocHistory *h);
void hem_doc_history_clear(HemDocHistory *h);
/* Record a step from the document before and after (nothing when they are equal). Later
 * (undone) steps are dropped. */
int hem_doc_history_record(HemDocHistory *h, const char *label, const cJSON *before,
                           const cJSON *after);
int hem_doc_history_can_undo(const HemDocHistory *h);
int hem_doc_history_can_redo(const HemDocHistory *h);
/* The patch that undoes / redoes the current step (owned by the history), and its label; the
 * caller applies it and then calls hem_doc_history_moved. NULL when there is nothing. */
const cJSON *hem_doc_history_undo_patch(const HemDocHistory *h, const char **label);
const cJSON *hem_doc_history_redo_patch(const HemDocHistory *h, const char **label);
void hem_doc_history_moved(HemDocHistory *h, int undo);
/* Steps as JSON [{label, done}], oldest first (caller deletes). */
cJSON *hem_doc_history_json(const HemDocHistory *h);
int hem_doc_history_position(const HemDocHistory *h);

#endif
