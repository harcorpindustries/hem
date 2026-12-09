/*
 * Declarative option schemas: the one description of every setting of the world model — material
 * physics groups, regions, physics modules, couplings, outputs and each module kind's own
 * options — that the scene loader, the MCP tools and the app's editors all read, so what can be
 * set, its unit, range, default and meaning are written down once.
 *
 * An option set describes one JSON object of the scene format (its `location` says where it
 * sits). Sets for material groups also give, per option, where the value lives in
 * HemMaterialPhysics, and the loader parses and checks those groups from the set itself.
 */
#ifndef HEM_WORLD_OPTIONS_H
#define HEM_WORLD_OPTIONS_H

#include <cJSON.h>
#include <stddef.h>

typedef enum HemOptType {
    HEM_OPT_NUMBER = 0, /* finite number in [min, max] */
    HEM_OPT_INTEGER,    /* whole number in [min, max] */
    HEM_OPT_BOOL,
    HEM_OPT_STRING,   /* free text (up to max characters when max > 0) */
    HEM_OPT_ENUM,     /* one of `choices` ("a|b|c") */
    HEM_OPT_VEC3,     /* 3 numbers, or one for all three */
    HEM_OPT_PROPERTY, /* number, {"value"}, or a table {"T": [K], "value": [...]} */
    HEM_OPT_NAME,     /* letters, digits, _ and - (an item's name, a region or module name) */
    HEM_OPT_FIELD,    /* "module.field" */
    HEM_OPT_PATH,     /* a relative path inside the output folder */
    HEM_OPT_OBJECT,   /* a nested object described by the set named in `choices` */
    HEM_OPT_MAP       /* an object of names to numbers in [min, max] (up to 16 entries) */
} HemOptType;

typedef struct HemOption {
    const char *key;
    HemOptType type;
    const char *unit; /* SI unit string ("" for none) */
    double min, max;  /* range of numbers and property values (min_open: min itself excluded) */
    int min_open;
    int required;
    double def;          /* default of numbers (when not required) */
    const char *def_str; /* default of strings and enums (NULL: none) */
    const char *choices; /* enums: "a|b|c" */
    const char *description;
    long offset; /* material groups: byte offset in HemMaterialPhysics, else -1 */
} HemOption;

typedef struct HemOptionSet {
    const char *id;       /* "material.thermal", "region", "module.source", ... */
    const char *title;    /* short human name */
    const char *location; /* where it sits in a scene: "materials[].thermal", "regions[]" ... */
    const char *description;
    const HemOption *options;
    int count;
    int strict; /* unknown keys are errors (otherwise ignored, as in the rest of the format) */
} HemOptionSet;

int hem_option_set_count(void);
const HemOptionSet *hem_option_set_at(int index);
const HemOptionSet *hem_option_set_find(const char *id);
const HemOption *hem_option_find(const HemOptionSet *set, const char *key);

/* The set as JSON: {id, title, location, description, strict, options: [{key, type, unit,
 * min, max, min_exclusive, required, default, choices, description}]} (caller deletes). */
cJSON *hem_option_set_json(const HemOptionSet *set);
/* A JSON Schema of the object the set describes (caller deletes), for tool input schemas. */
cJSON *hem_option_set_json_schema(const HemOptionSet *set);

/* Check one JSON object against a set: types, ranges, choices, required keys and (strict sets)
 * unknown keys. `where` prefixes messages. 0, or -1 with a message. */
int hem_option_check(const HemOptionSet *set, const cJSON *obj, const char *where, char *err,
                     size_t err_size);
/* Check one value of an option. */
int hem_option_check_value(const HemOption *o, const cJSON *v, const char *where, char *err,
                           size_t err_size);

/* A number option's value from obj, or its default when absent. */
double hem_option_number(const HemOptionSet *set, const cJSON *obj, const char *key);
/* A string or enum option's value, or its default (may be NULL). */
const char *hem_option_string(const HemOptionSet *set, const cJSON *obj, const char *key);

#endif
