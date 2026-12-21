/*
 * The inspector's model: which option sets the app shows where, and how an edit of a setting
 * that is kept as JSON (the world model, the environment, frames, regions, physics modules,
 * couplings, outputs, material physics groups, object placement) reaches the scene. Pure: no
 * drawing, so the unit tests drive exactly what the panels do.
 *
 * Every JSON edit is a document operator (src/doc) on the scene's JSON: property.set for a
 * value (checked against its option), item.add / item.remove for list entries. The result is
 * loaded by the scene loader and replaces the scene only when it is valid, so the app, scripts
 * and agents (MCP) change scenes the same way, and the app's undo history records the step.
 */
#ifndef HEM_APP_INSPECT_H
#define HEM_APP_INSPECT_H

#include "hem/scene.h"
#include "schema/options.h"

#include <cJSON.h>
#include <stddef.h>

/* The world pages of the scene tree: one per group, in the order they are shown. */
typedef enum HemWorldPage {
    HEM_PAGE_WORLD = 0,   /* run length, window, time axis */
    HEM_PAGE_ENVIRONMENT, /* gravity, ambient medium, radiation, magnetic field */
    HEM_PAGE_FRAMES,
    HEM_PAGE_REGIONS,
    HEM_PAGE_PHYSICS,
    HEM_PAGE_COUPLINGS,
    HEM_PAGE_OUTPUTS,
    HEM_PAGE_FEATURE_TYPES, /* custom features (doc/feature.h): shown when a type exists */
    HEM_PAGE_FEATURES,
    HEM_PAGE_COUNT
} HemWorldPage;

typedef struct HemWorldPageInfo {
    const char *title; /* "Regions" */
    const char *set;   /* option set of the object or of each entry */
    const char *key;   /* the scene key: an object ("world") or a list ("regions") */
    int is_list;
    const char *noun; /* "region": for "Add region" */
} HemWorldPageInfo;

const HemWorldPageInfo *hem_world_page(int page);

/* The bound option sets the app's editors open on scene structs (materials, sources, ports...),
 * and the material physics groups and object placement it edits as JSON. */
int hem_inspect_bound_set_count(void);
const char *hem_inspect_bound_set(int i);
int hem_inspect_json_set_count(void);
const char *hem_inspect_json_set(int i);

/* Does the app show this option set somewhere (a page, an item's editor, or nested in one)? */
int hem_inspect_reaches(const HemOptionSet *set);

/* The scene as a document (caller deletes); NULL when out of memory. */
cJSON *hem_inspect_doc(const HemScene *s);
/* The set an entry of a page is shown with: a physics entry by its kind (module.source...). */
const HemOptionSet *hem_inspect_entry_set(int page, const cJSON *entry);
/* The parameters of feature call `entry` (its type's option set, from the document; free with
 * hem_option_set_free), or NULL when its type is unknown. */
HemOptionSet *hem_inspect_feature_params(const cJSON *doc, const cJSON *entry);
/* Names of the entries of a scene list ("frames", "regions", "objects", "materials"), for
 * reference pickers; "domain" leads the regions. Returns the count, at most max. */
int hem_inspect_names(const cJSON *doc, const char *ref_kind, const char **names, int max);

/* Set (value != NULL) or remove (value == NULL) the property at `path` (as prop_set paths:
 * "world/end_time", "regions/fine/cell", "materials/copper/thermal/conductivity") through the
 * property.set / property.unset operators, then load the result into *s. *s is unchanged when
 * the value or the scene is refused. 0, or -1 with a message. */
int hem_inspect_set(HemScene *s, const char *path, const cJSON *value, char *err, size_t n);
/* Run any operator (doc/doc.h) on the scene and load the result into *s, as hem_inspect_set
 * does: one edit, *s unchanged when it is refused. `result` (optional) gets what the operator
 * reports. The project's capabilities gate it: an operator of a capability that is off in a
 * scene that names its set is refused with the capability's name. 0, or -1 with a message. */
int hem_inspect_op(HemScene *s, const char *op, const cJSON *params, cJSON **result, char *err,
                   size_t n);
/* Add an entry to a page's list (a fresh default when item is NULL) or remove entry `index`.
 * Returns the index of the added entry, 0 after a removal, -1 with a message. */
int hem_inspect_add(HemScene *s, int page, const cJSON *item, char *err, size_t n);
int hem_inspect_remove(HemScene *s, int page, int index, char *err, size_t n);
/* A default entry for a page's list, valid in the scene `doc` (caller deletes). */
cJSON *hem_inspect_default_entry(int page, const cJSON *doc);

#endif
