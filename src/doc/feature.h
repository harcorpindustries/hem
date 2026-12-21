/*
 * Custom features: operators a document defines (docs/suite/cad.md, "Operators (C0.1)",
 * Registries; PLAN.md C0.6). The `feature_types` section defines operator types: a `name`, a
 * `title` and `description`, an option set written in JSON in the same schema language
 * options_schema describes the built-in sets with (so hem_option_check validates a call and
 * op_list describes it), and a `body`: a node graph (doc/graph.h) whose `parameter` nodes are
 * bound to the call's parameters, whose `read` nodes read numbers or vectors of the document,
 * and whose `outputs` write values into the document. A call is stored in the `features`
 * list as {type, params} and is evaluated again, in dependency order, whenever an operator
 * changes the document, so its outputs follow its inputs.
 *
 * Bodies are node graphs only: a script language for bodies is a later decision, taken with
 * a licence check (docs/suite/cad.md).
 */
#ifndef HEM_DOC_FEATURE_H
#define HEM_DOC_FEATURE_H

#include "doc/doc.h"
#include "schema/options.h"

#include <cJSON.h>
#include <stddef.h>

/** An option set from its JSON description: [{key, type, label, description, unit, min, max,
 *  min_exclusive, required, default, choices}], the keys options_schema writes. Types: number,
 *  integer, boolean, string, enum, vec3, name. `id` and `title` name the set. Strict: unknown
 *  parameters are refused. NULL with a message; free with hem_option_set_free. */
HemOptionSet *hem_option_set_from_json(const cJSON *options, const char *id, const char *title,
                                       char *err, size_t err_size);
void hem_option_set_free(HemOptionSet *set);

/** The feature type `name` of the document, or NULL. */
const cJSON *hem_feature_type_find(const cJSON *doc, const char *name);
/** Check a feature type: its name, its option set and its body (node kinds, links and their
 *  socket types, parameters and outputs). 0, or -1 with a message. */
int hem_feature_type_check(const cJSON *type, char *err, size_t err_size);
/** The option set of a feature type ("feature.<name>"); NULL with a message. Free with
 *  hem_option_set_free. */
HemOptionSet *hem_feature_type_options(const cJSON *type, char *err, size_t err_size);

/** The operator of feature type `name` in the document, written into *buf (its strings point
 *  into doc, so it lives as long as doc is unchanged): exec and poll are NULL, which marks a
 *  custom feature for hem_operator_run. NULL when doc has no such type. */
const HemOperator *hem_feature_operator(const cJSON *doc, const char *name, HemOperator *buf);
/** hem_operator_find, then the document's feature types. */
const HemOperator *hem_operator_find_doc(const cJSON *doc, const char *name, HemOperator *buf);
/** 1 when op is a custom feature's (hem_feature_operator). */
int hem_operator_is_feature(const HemOperator *op);

/** Run a custom feature: check params against its option set, add the call {type, params} to
 *  `features` (result: its index) and evaluate the features. 0, or -1 with a message. */
int hem_feature_call(cJSON *doc, const char *type, const cJSON *params, cJSON *result, char *err,
                     size_t err_size);
/** Evaluate every call in `features` in dependency order (a call that reads what another
 *  writes comes after it) and write its outputs. Refuses a cycle, naming it, and a call whose
 *  parameters do not pass its type's option set. The number of values written that changed,
 *  or -1 with a message. */
int hem_features_regenerate(cJSON *doc, char *err, size_t err_size);

#endif
