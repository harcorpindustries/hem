/*
 * Option schema: one description of every editable option of a scene item, shared by
 * everything that edits scenes. The app draws its property editors from it, the MCP server
 * can describe the same options to agents as JSON schema, the docs can list them, and a
 * unit test checks that each option reaches the scene file.
 *
 * An option set describes one C struct (the "owner"): each option names the JSON key that
 * carries the value in the scene format, a label and a one-line help text for people, the
 * value's type, SI unit and range, and where it lives in the struct (offsetof). New physics
 * modules add option sets here and get editors, agent schemas and docs from them.
 */
#ifndef HEM_SCHEMA_OPTIONS_H
#define HEM_SCHEMA_OPTIONS_H

#include <stddef.h>

typedef enum HemOptType {
    HEM_OPT_NUMBER = 0, /* double */
    HEM_OPT_INT,        /* int */
    HEM_OPT_UINT,       /* unsigned int */
    HEM_OPT_BOOL,       /* int, 0 or 1 */
    HEM_OPT_ENUM,       /* int holding one of `values` */
    HEM_OPT_VEC3,       /* double[3] */
    HEM_OPT_STRING,     /* char[max_count] */
    HEM_OPT_FREQS,      /* double[max_count] with its int count at count_offset */
    HEM_OPT_RECT,       /* float[4]: u min, u max, v min, v max */
    HEM_OPT_OBJECT      /* a nested struct described by `sub` */
} HemOptType;

/* flags */
#define HEM_OPT_ADVANCED 1u /* folded away by default in the editors */

struct HemOptionSet;

typedef struct HemOption {
    const char *key;   /* JSON key in the owner's object that carries the value */
    const char *label; /* sentence case, as the editors show it */
    const char *help;  /* one line: tooltip in the app, description for agents */
    HemOptType type;
    const char *unit; /* SI unit the editors parse and format ("m", "Hz", "s") or "" */
    double min, max;  /* valid range (numbers, integers, counts) */
    int n_items;      /* ENUM: the choices, their labels and stored values */
    const char *const *items;
    const char *const *json_items; /* ENUM: the values as the scene file writes them */
    const int *values;
    size_t offset;                     /* offsetof the value in the owner struct */
    size_t count_offset;               /* FREQS: offsetof the int count */
    int max_count;                     /* FREQS: array length; STRING: buffer size */
    const struct HemOptionSet *sub;    /* OBJECT */
    int (*visible)(const void *owner); /* NULL: always shown */
    unsigned flags;
} HemOption;

typedef struct HemOptionSet {
    const char *id;    /* "plane_wave", "port", "monitor", ... */
    const char *title; /* "Plane wave" */
    const char *json;  /* where the owner sits in the scene file: "plane_wave", "ports[]" */
    const HemOption *opts;
    int n;
} HemOptionSet;

/** Every option set (scene items and settings), and one by id (NULL when unknown). */
int hem_item_option_set_count(void);
const HemOptionSet *hem_item_option_set_at(int i);
const HemOptionSet *hem_item_option_set_find(const char *id);

/** Pointer to an option's value inside `owner`. */
void *hem_option_ptr(const HemOption *o, void *owner);
/** The option is shown for this owner (its `visible` test, if any). */
int hem_option_visible(const HemOption *o, const void *owner);
/** Index of the ENUM option's current value among its items (0 when unknown). */
int hem_option_enum_index(const HemOption *o, const void *owner);

/** JSON schema of an option set (an "object" with one property per JSON key, with type,
 *  unit and range in the description and minimum / maximum / enum where they apply) as
 *  text; free() it. NULL on failure. */
char *hem_item_option_set_json_schema(const HemOptionSet *set);

#endif
