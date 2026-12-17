/*
 * The option schema: one description of every setting HEM has (scene items, materials and
 * their physical groups, the world model, frames, the environment, physics modules, couplings,
 * outputs and the operators' parameters) that every part of the program reads. The scene
 * loader validates with it, the app draws its editors from it, the MCP server describes and
 * checks it for agents, and the docs list it, so what can be set, its unit, range, default and
 * meaning are written down once.
 *
 * An option set describes one JSON object of the scene format; `location` says where it sits
 * ("plane_wave", "ports[]", "materials[].thermal", "regions[]"). Each option names its JSON key,
 * a label and a one-line help for people (also the description agents read), its type, SI unit,
 * range and default, and flags (animatable, read-only, advanced).
 *
 * Bound sets (`bound`) describe a C struct as well: each option says where its value lives
 * (offset), and the app's editors change the struct directly. The other sets are edited as
 * JSON through the document (src/doc), checked by hem_option_check.
 */
#ifndef HEM_SCHEMA_OPTIONS_H
#define HEM_SCHEMA_OPTIONS_H

#include <cJSON.h>
#include <stddef.h>

#define HEM_OPT_ARRAY_MAX 65536
/* offset of an option that is not bound to a struct */
#define HEM_NO_OFFSET ((size_t) - 1)

/* Option flags */
enum {
    HEM_OPTF_ANIMATABLE = 1, /* may change over time (keyframes, drivers) */
    HEM_OPTF_READONLY = 2,   /* computed or set by the program, shown but not edited */
    HEM_OPTF_ADVANCED = 4,   /* folded away by default in the editors */
    HEM_OPTF_SHARED = 8      /* one value shared by every sibling group that has the key (a
                                material's density): setting it in one sets it in all */
};

typedef enum HemOptType {
    HEM_OPT_NUMBER = 0, /* finite number in [min, max] (bound: double) */
    HEM_OPT_INTEGER,    /* whole number in [min, max] (bound: int) */
    HEM_OPT_BOOL,       /* (bound: int, 0 or 1) */
    HEM_OPT_STRING,     /* free text, up to max characters when max > 0 (bound: char[max_count]) */
    HEM_OPT_ENUM,       /* one of `choices` ("a|b|c"), or bound: an int holding one of `values`
                           with `items` as labels and `json_items` as the file writes them */
    HEM_OPT_VEC3,       /* 3 numbers, or one for all three (bound: double[3]) */
    HEM_OPT_PROPERTY,   /* number, {"value"}, or a table {"T": [K], "value": [...]} */
    HEM_OPT_NAME,       /* letters, digits, _ and - (an item's name, a region or module name) */
    HEM_OPT_FIELD,      /* "module.field" */
    HEM_OPT_PATH,       /* a relative path inside the output folder */
    HEM_OPT_OBJECT,     /* a nested object of the set `sub`, or of the set named in `choices` */
    HEM_OPT_MAP,        /* an object of names to numbers in [min, max] (up to 16 entries) */
    HEM_OPT_ARRAY,      /* a list: of objects of the set named in `ref`, else of numbers in
                           [min, max]; at most HEM_OPT_ARRAY_MAX items */
    HEM_OPT_REF,        /* the name of another entity of the kind named in `ref` ("frame",
                           "region", "object", ...); "" means the default */
    HEM_OPT_ANY,        /* any JSON value (an operator's patch or item; checked where it lands) */
    HEM_OPT_UINT,       /* whole number >= 0 (bound: unsigned int) */
    HEM_OPT_FREQS,      /* frequencies: bound double[max_count] with its int count at
                           count_offset; a list of numbers in the file */
    HEM_OPT_RECT        /* bound float[4]: u min, u max, v min, v max */
} HemOptType;

#define HEM_OPT_TYPE_COUNT ((int)HEM_OPT_RECT + 1)

struct HemOptionSet;

typedef struct HemOption {
    const char *key; /* JSON key in the owner's object */
    HemOptType type;
    const char *unit; /* SI unit ("m", "Hz", "W/(m K)") or "" */
    double min, max;  /* range (min_open: min itself excluded); STRING / NAME: max length */
    int min_open;
    int required;
    double def;          /* default of numbers (when not required) */
    const char *def_str; /* default of strings and enums (NULL: none) */
    const char *choices; /* ENUM and NAME: "a|b|c"; OBJECT: id of the nested set */
    const char *help;    /* one line: tooltip in the app, description for agents */
    size_t offset;       /* bound sets and material groups: where the value lives; else
                            HEM_NO_OFFSET */
    unsigned flags;      /* HEM_OPTF_* */
    const char *ref;     /* REF: the entity kind; ARRAY: the element set (NULL: numbers) */
    /* for people and for bound sets */
    const char *label; /* sentence case, as the editors show it (NULL: made from the key) */
    int n_items;       /* bound ENUM: the choices, their labels and stored values */
    const char *const *items;
    const char *const *json_items;
    const int *values;
    size_t count_offset;               /* FREQS: offset of the int count */
    int max_count;                     /* FREQS: array length; bound STRING: buffer size */
    const struct HemOptionSet *sub;    /* OBJECT of a bound set */
    int (*visible)(const void *owner); /* bound: shown only when this says so (NULL: always) */
    /* JSON sets: the option applies only when a sibling key has one of some values,
     * "kind=slice" or "model=point_mass|uniform" (the sibling's default counts when it is
     * absent). Elsewhere it is ignored, so the editors hide it and property.set refuses it. */
    const char *when;
} HemOption;

typedef struct HemOptionSet {
    const char *id;       /* "plane_wave", "material.thermal", "region", "module.source", ... */
    const char *title;    /* short human name */
    const char *location; /* where it sits in a scene: "plane_wave", "materials[].thermal" ... */
    const char *description;
    const HemOption *options;
    int count;
    int strict; /* unknown keys are errors (otherwise ignored, as in the rest of the format) */
    int bound;  /* the options describe a C struct too (offset); see the file comment */
} HemOptionSet;

/* ------------------------------------------------------------------ the registry */

/** Every option set: scene items and settings, materials, the world model and the operators'
 *  parameters. Constant for the life of the program. */
int hem_option_set_count(void);
const HemOptionSet *hem_option_set_at(int index);
const HemOptionSet *hem_option_set_find(const char *id);
const HemOption *hem_option_find(const HemOptionSet *set, const char *key);
/** The set an OBJECT option holds (its `sub`, or the set named in `choices`). */
const HemOptionSet *hem_option_subset(const HemOption *o);
/** Operator parameters rather than part of a scene ("operator" location). */
int hem_option_set_is_operator(const HemOptionSet *set);
/** Settings a project file keeps beside its scene ("project:" locations: settings.json,
 *  layout.json), not part of the scene. */
int hem_option_set_is_project(const HemOptionSet *set);

/* ------------------------------------------------------------------ for people */

/** The option's label, or one made from its key ("max_step" -> "Max step"). */
const char *hem_option_label(const HemOption *o, char *buf, size_t size);
/** Number of an ENUM's choices, and choice i as the file writes it (into buf when it comes
 *  from `choices`). */
int hem_option_choice_count(const HemOption *o);
const char *hem_option_choice(const HemOption *o, int i, char *buf, size_t size);

/* ------------------------------------------------------------------ bound sets */

/** Pointer to an option's value inside `owner` (bound sets). */
void *hem_option_ptr(const HemOption *o, void *owner);
/** The option is shown for this owner (its `visible` test, if any). */
int hem_option_visible(const HemOption *o, const void *owner);
/** Index of a bound ENUM's current value among its items (0 when unknown). */
int hem_option_enum_index(const HemOption *o, const void *owner);

/* ------------------------------------------------------------------ JSON */

/** The set as JSON: {id, title, location, description, strict, bound, options: [{key, label,
 *  type, unit, min, max, min_exclusive, required, default, choices, set, references, items,
 *  animatable, readonly, advanced, description}]} (caller deletes). */
cJSON *hem_option_set_json(const HemOptionSet *set);
/** A JSON Schema of the object the set describes, nested sets included (caller deletes). */
cJSON *hem_option_set_json_schema(const HemOptionSet *set);

/** Check one JSON object against a set: types, ranges, choices, required keys and (strict
 *  sets) unknown keys. `where` prefixes messages. 0, or -1 with a message. */
int hem_option_check(const HemOptionSet *set, const cJSON *obj, const char *where, char *err,
                     size_t err_size);
/** Check one value of an option. */
int hem_option_check_value(const HemOption *o, const cJSON *v, const char *where, char *err,
                           size_t err_size);

/** A number option's value from obj, or its default when absent. */
double hem_option_number(const HemOptionSet *set, const cJSON *obj, const char *key);
/** A string or enum option's value, or its default (may be NULL). */
const char *hem_option_string(const HemOptionSet *set, const cJSON *obj, const char *key);

/** Does the option apply to `obj`, the object of `set` it would be set in (its `when` rule)?
 *  1 when it has no rule. When it does not, `why` says so ("applies only when kind is slice,
 *  not volume"). */
int hem_option_applies(const HemOptionSet *set, const HemOption *o, const cJSON *obj, char *why,
                       size_t why_size);

#endif
