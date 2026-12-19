/*
 * The option schema registry (see options.h): one list of every option set, joined from the
 * scene item tables (sets_items.c) and the world model's tables (sets_world.c), and everything
 * done with a set: JSON and JSON Schema for agents, checking JSON against it, labels for
 * people, and access to bound structs. All of it is constant: no state, no allocation outside
 * what the caller is handed.
 */
#include "schema/options.h"

#include "acoustics/acoustics_options.h"
#include "cad/sketch_ops.h"
#include "fluid/fluid_options.h"
#include "heat/heat_options.h"
#include "rigid/rigid_options.h"
#include "struct/struct_options.h"
#include "world/module_em.h"
#include "world/module_particles.h"
#include "hem/scene.h"
#include "project/project.h"
#include "schema/sets.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ranges at or beyond this mean "no limit" */
#define UNBOUNDED 1e299

/* ------------------------------------------------------------------ the registry */

/* The tables, in order: scene items, the world model, the sets physics modules keep with their
 * code (src/world/module_em.c, src/heat, src/acoustics, src/fluid, src/struct, src/rigid), then
 * projects (src/project). */
typedef const HemOptionSet *(*SetTable)(int *count);
static const SetTable k_tables[] = {hem_schema_item_sets,      hem_schema_world_sets,
                                    hem_em_option_sets,        hem_heat_option_sets,
                                    hem_acoustics_option_sets, hem_fluid_option_sets,
                                    hem_struct_option_sets,    hem_particles_option_sets,
                                    hem_rigid_option_sets,     hem_design_option_sets,
                                    hem_project_option_sets};
#define N_TABLES ((int)(sizeof k_tables / sizeof k_tables[0]))

int hem_option_set_count(void) {
    int total = 0;
    for (int t = 0; t < N_TABLES; ++t) {
        int n = 0;
        k_tables[t](&n);
        total += n;
    }
    return total;
}

const HemOptionSet *hem_option_set_at(int index) {
    if (index < 0) {
        return NULL;
    }
    for (int t = 0; t < N_TABLES; ++t) {
        int n = 0;
        const HemOptionSet *sets = k_tables[t](&n);
        if (index < n) {
            return &sets[index];
        }
        index -= n;
    }
    return NULL;
}

const HemOptionSet *hem_option_set_find(const char *id) {
    const int n = hem_option_set_count();
    for (int i = 0; id && i < n; ++i) {
        const HemOptionSet *s = hem_option_set_at(i);
        if (strcmp(s->id, id) == 0) {
            return s;
        }
    }
    return NULL;
}

const HemOption *hem_option_find(const HemOptionSet *set, const char *key) {
    for (int i = 0; set && key && i < set->count; ++i) {
        if (strcmp(set->options[i].key, key) == 0) {
            return &set->options[i];
        }
    }
    return NULL;
}

const HemOptionSet *hem_option_subset(const HemOption *o) {
    if (!o || o->type != HEM_OPT_OBJECT) {
        return NULL;
    }
    return o->sub ? o->sub : hem_option_set_find(o->choices);
}

int hem_option_set_is_operator(const HemOptionSet *set) {
    return set && set->location && strcmp(set->location, "operator") == 0;
}

int hem_option_set_is_project(const HemOptionSet *set) {
    return set && set->location && strncmp(set->location, "project:", 8) == 0;
}

/* ------------------------------------------------------------------ for people */

const char *hem_option_label(const HemOption *o, char *buf, size_t size) {
    if (o->label) {
        return o->label;
    }
    if (!buf || size == 0) {
        return o->key;
    }
    snprintf(buf, size, "%s", o->key);
    for (char *p = buf; *p; ++p) {
        if (*p == '_') {
            *p = ' ';
        }
    }
    if (buf[0] >= 'a' && buf[0] <= 'z') {
        buf[0] = (char)(buf[0] - 'a' + 'A');
    }
    return buf;
}

int hem_option_choice_count(const HemOption *o) {
    if (o->n_items > 0) {
        return o->n_items;
    }
    if (!o->choices || !o->choices[0] || o->type == HEM_OPT_OBJECT) {
        return 0;
    }
    int n = 1;
    for (const char *s = o->choices; *s; ++s) {
        n += *s == '|';
    }
    return n;
}

const char *hem_option_choice(const HemOption *o, int i, char *buf, size_t size) {
    if (i < 0 || i >= hem_option_choice_count(o)) {
        return NULL;
    }
    if (o->n_items > 0) {
        return o->json_items ? o->json_items[i] : o->items[i];
    }
    const char *s = o->choices;
    for (int k = 0; k < i; ++k) {
        s = strchr(s, '|') + 1;
    }
    const char *e = strchr(s, '|');
    const size_t len = e ? (size_t)(e - s) : strlen(s);
    snprintf(buf, size, "%.*s", (int)len, s);
    return buf;
}

/* ------------------------------------------------------------------ bound sets */

void *hem_option_ptr(const HemOption *o, void *owner) {
    return (char *)owner + o->offset;
}

int hem_option_visible(const HemOption *o, const void *owner) {
    return !o->visible || o->visible(owner);
}

int hem_option_enum_index(const HemOption *o, const void *owner) {
    const int v = *(const int *)((const char *)owner + o->offset);
    for (int i = 0; i < o->n_items; ++i) {
        if (o->values[i] == v) {
            return i;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ JSON */

/* in the order of HemOptType */
static const char *type_name(HemOptType t) {
    static const char *const names[HEM_OPT_TYPE_COUNT] = {
        "number",   "integer",   "boolean", "string",   "enum",        "vec3",
        "property", "name",      "field",   "path",     "object",      "map",
        "array",    "reference", "any",     "unsigned", "frequencies", "rect"};
    return (int)t >= 0 && (int)t < HEM_OPT_TYPE_COUNT ? names[t] : "any";
}

static int is_number_type(HemOptType t) {
    return t == HEM_OPT_NUMBER || t == HEM_OPT_INTEGER || t == HEM_OPT_UINT ||
           t == HEM_OPT_PROPERTY || t == HEM_OPT_VEC3 || t == HEM_OPT_FREQS;
}

cJSON *hem_option_set_json(const HemOptionSet *set) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", set->id);
    cJSON_AddStringToObject(o, "title", set->title);
    cJSON_AddStringToObject(o, "location", set->location ? set->location : "");
    cJSON_AddStringToObject(o, "description", set->description ? set->description : "");
    cJSON_AddBoolToObject(o, "strict", set->strict);
    cJSON_AddBoolToObject(o, "bound", set->bound);
    cJSON *arr = cJSON_AddArrayToObject(o, "options");
    for (int i = 0; i < set->count; ++i) {
        const HemOption *p = &set->options[i];
        cJSON *j = cJSON_CreateObject();
        char lb[64];
        cJSON_AddStringToObject(j, "key", p->key);
        cJSON_AddStringToObject(j, "label", hem_option_label(p, lb, sizeof lb));
        cJSON_AddStringToObject(j, "type", type_name(p->type));
        if (p->unit && p->unit[0]) {
            cJSON_AddStringToObject(j, "unit", p->unit);
        }
        if (is_number_type(p->type)) {
            if (p->min > -UNBOUNDED) {
                cJSON_AddNumberToObject(j, "min", p->min);
            }
            if (p->max < UNBOUNDED) {
                cJSON_AddNumberToObject(j, "max", p->max);
            }
            if (p->min_open) {
                cJSON_AddBoolToObject(j, "min_exclusive", 1);
            }
        }
        cJSON_AddBoolToObject(j, "required", p->required);
        if (p->flags & HEM_OPTF_ANIMATABLE) {
            cJSON_AddBoolToObject(j, "animatable", 1);
        }
        if (p->flags & HEM_OPTF_READONLY) {
            cJSON_AddBoolToObject(j, "readonly", 1);
        }
        if (p->flags & HEM_OPTF_ADVANCED) {
            cJSON_AddBoolToObject(j, "advanced", 1);
        }
        if (p->flags & HEM_OPTF_SHARED) {
            cJSON_AddBoolToObject(j, "shared", 1);
        }
        if (p->type == HEM_OPT_REF && p->ref) {
            cJSON_AddStringToObject(j, "references", p->ref);
        }
        if (p->type == HEM_OPT_ARRAY) {
            cJSON_AddStringToObject(j, "items", p->ref ? p->ref : "number");
        }
        if (!p->required && !set->bound) {
            if (p->def_str) {
                cJSON_AddStringToObject(j, "default", p->def_str);
            } else if (p->type == HEM_OPT_NUMBER || p->type == HEM_OPT_INTEGER) {
                cJSON_AddNumberToObject(j, "default", p->def);
            }
        }
        if (p->type == HEM_OPT_OBJECT) {
            const HemOptionSet *sub = hem_option_subset(p);
            cJSON_AddStringToObject(j, "set", sub ? sub->id : "");
        } else {
            const int nc = hem_option_choice_count(p);
            if (nc > 0) {
                cJSON *ch = cJSON_AddArrayToObject(j, "choices");
                for (int k = 0; k < nc; ++k) {
                    char buf[64];
                    cJSON_AddItemToArray(
                        ch, cJSON_CreateString(hem_option_choice(p, k, buf, sizeof buf)));
                }
            }
        }
        if (p->when) {
            cJSON_AddStringToObject(j, "applies_when", p->when);
        }
        cJSON_AddStringToObject(j, "description", p->help ? p->help : "");
        cJSON_AddItemToArray(arr, j);
    }
    return o;
}

static cJSON *set_schema(const HemOptionSet *set, int depth);

static void add_number_range(cJSON *j, const HemOption *p) {
    if (p->min > -UNBOUNDED) {
        cJSON_AddNumberToObject(j, p->min_open ? "exclusiveMinimum" : "minimum", p->min);
    }
    if (p->max < UNBOUNDED) {
        cJSON_AddNumberToObject(j, "maximum", p->max);
    }
}

static cJSON *number_items(void) {
    cJSON *it = cJSON_CreateObject();
    cJSON_AddStringToObject(it, "type", "number");
    return it;
}

static cJSON *option_schema(const HemOptionSet *set, const HemOption *p, int depth) {
    const HemOptionSet *sub = hem_option_subset(p);
    if (sub && depth < 4) {
        return set_schema(sub, depth + 1);
    }
    cJSON *j = cJSON_CreateObject();
    char desc[640], lb[64];
    snprintf(desc, sizeof desc, "%s: %s%s%s%s%s%s%s", hem_option_label(p, lb, sizeof lb),
             p->help ? p->help : "", p->unit && p->unit[0] ? " [" : "", p->unit ? p->unit : "",
             p->unit && p->unit[0] ? "]" : "", p->when ? " (only when " : "",
             p->when ? p->when : "", p->when ? ")" : "");
    cJSON_AddStringToObject(j, "description", desc);
    switch (p->type) {
    case HEM_OPT_NUMBER:
    case HEM_OPT_INTEGER:
        cJSON_AddStringToObject(j, "type", p->type == HEM_OPT_NUMBER ? "number" : "integer");
        add_number_range(j, p);
        break;
    case HEM_OPT_UINT:
        cJSON_AddStringToObject(j, "type", "integer");
        cJSON_AddNumberToObject(j, "minimum", p->min > 0.0 ? p->min : 0.0);
        if (p->max > 0.0 && p->max < UNBOUNDED) {
            cJSON_AddNumberToObject(j, "maximum", p->max);
        }
        break;
    case HEM_OPT_BOOL:
        cJSON_AddStringToObject(j, "type", "boolean");
        break;
    case HEM_OPT_ENUM: {
        cJSON_AddStringToObject(j, "type", "string");
        cJSON *e = cJSON_AddArrayToObject(j, "enum");
        for (int k = 0; k < hem_option_choice_count(p); ++k) {
            char buf[64];
            cJSON_AddItemToArray(e, cJSON_CreateString(hem_option_choice(p, k, buf, sizeof buf)));
        }
        break;
    }
    case HEM_OPT_STRING:
        cJSON_AddStringToObject(j, "type", "string");
        if (set->bound && p->max_count > 1) {
            cJSON_AddNumberToObject(j, "maxLength", p->max_count - 1);
        } else if (p->max > 0.0) {
            cJSON_AddNumberToObject(j, "maxLength", p->max);
        }
        break;
    case HEM_OPT_NAME:
    case HEM_OPT_FIELD:
    case HEM_OPT_PATH:
    case HEM_OPT_REF:
        cJSON_AddStringToObject(j, "type", "string");
        break;
    case HEM_OPT_VEC3:
        if (set->bound) {
            cJSON_AddStringToObject(j, "type", "array");
            cJSON_AddNumberToObject(j, "minItems", 3);
            cJSON_AddNumberToObject(j, "maxItems", 3);
            cJSON_AddItemToObject(j, "items", number_items());
        }
        break; /* JSON sets: a number or 3 numbers, described in words */
    case HEM_OPT_OBJECT:
    case HEM_OPT_MAP:
        cJSON_AddStringToObject(j, "type", "object");
        break;
    case HEM_OPT_ARRAY: {
        cJSON_AddStringToObject(j, "type", "array");
        const HemOptionSet *items = p->ref ? hem_option_set_find(p->ref) : NULL;
        if (items && depth < 4) {
            cJSON_AddItemToObject(j, "items", set_schema(items, depth + 1));
        } else if (!p->ref) {
            cJSON_AddItemToObject(j, "items", number_items());
        }
        break;
    }
    case HEM_OPT_FREQS:
        cJSON_AddStringToObject(j, "type", "array");
        cJSON_AddNumberToObject(j, "minItems", 1);
        if (p->max_count > 0) {
            cJSON_AddNumberToObject(j, "maxItems", p->max_count);
        }
        cJSON_AddItemToObject(j, "items", number_items());
        break;
    case HEM_OPT_RECT:
        cJSON_AddStringToObject(j, "type", "array");
        cJSON_AddNumberToObject(j, "minItems", 4);
        cJSON_AddNumberToObject(j, "maxItems", 4);
        cJSON_AddItemToObject(j, "items", number_items());
        break;
    case HEM_OPT_PROPERTY:
    case HEM_OPT_ANY:
        break; /* number or object: described in words */
    }
    return j;
}

static cJSON *set_schema(const HemOptionSet *set, int depth) {
    cJSON *s = cJSON_CreateObject();
    cJSON_AddStringToObject(s, "type", "object");
    cJSON_AddStringToObject(s, "title", set->title);
    if (set->description && strcmp(set->description, set->title) != 0) {
        cJSON_AddStringToObject(s, "description", set->description);
    }
    cJSON *props = cJSON_AddObjectToObject(s, "properties");
    cJSON *req = cJSON_CreateArray();
    for (int i = 0; i < set->count; ++i) {
        const HemOption *p = &set->options[i];
        cJSON *prev = cJSON_GetObjectItemCaseSensitive(props, p->key);
        cJSON *j = option_schema(set, p, depth);
        if (!prev) {
            cJSON_AddItemToObject(props, p->key, j);
        } else {
            /* several options share one key ("direction" = axis and sign; "box" = min and
             * max): describe the key once, with every part's label and help */
            const cJSON *d = cJSON_GetObjectItemCaseSensitive(j, "description");
            const cJSON *pd = cJSON_GetObjectItemCaseSensitive(prev, "description");
            if (cJSON_IsString(d) && cJSON_IsString(pd)) {
                char buf[1400];
                snprintf(buf, sizeof buf, "%s; %s", pd->valuestring, d->valuestring);
                cJSON_ReplaceItemInObjectCaseSensitive(prev, "description",
                                                       cJSON_CreateString(buf));
            }
            cJSON_DeleteItemFromObjectCaseSensitive(prev, "enum");
            cJSON_DeleteItemFromObjectCaseSensitive(prev, "type");
            cJSON_Delete(j);
        }
        /* a key shared by several options is listed once (JSON Schema 2020-12 wants the
         * names in required to be unique) */
        int listed = 0;
        for (const cJSON *r = req->child; r && !listed; r = r->next) {
            listed = strcmp(r->valuestring, p->key) == 0;
        }
        if (p->required && !listed) {
            cJSON_AddItemToArray(req, cJSON_CreateString(p->key));
        }
    }
    if (cJSON_GetArraySize(req) > 0) {
        cJSON_AddItemToObject(s, "required", req);
    } else {
        cJSON_Delete(req);
    }
    return s;
}

cJSON *hem_option_set_json_schema(const HemOptionSet *set) {
    return set ? set_schema(set, 0) : NULL;
}

/* ------------------------------------------------------------------ checking */

static int oerr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static int in_range(const HemOption *o, double v) {
    if (!isfinite(v)) {
        return 0;
    }
    if (o->min_open ? !(v > o->min) : !(v >= o->min)) {
        return 0;
    }
    return v <= o->max;
}

static int name_ok(const char *s, size_t max) {
    if (!s || !*s || strlen(s) > max) {
        return 0;
    }
    for (const char *p = s; *p; ++p) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-')) {
            return 0;
        }
    }
    return 1;
}

static int choice_ok(const HemOption *o, const char *v) {
    const int nc = hem_option_choice_count(o);
    for (int i = 0; i < nc; ++i) {
        char buf[64];
        const char *c = hem_option_choice(o, i, buf, sizeof buf);
        if (c && strcmp(c, v) == 0) {
            return 1;
        }
    }
    return 0;
}

static int path_ok(const char *f) {
    if (!f || !*f || strlen(f) >= 256 || f[0] == '/' || f[0] == '\\' || strchr(f, ':')) {
        return 0;
    }
    const char *p = f;
    while (*p) {
        const char *e = p;
        while (*e && *e != '/' && *e != '\\') {
            ++e;
        }
        if (e - p == 2 && p[0] == '.' && p[1] == '.') {
            return 0;
        }
        p = *e ? e + 1 : e;
    }
    return 1;
}

static int field_ok(const char *s) {
    const char *dot = s ? strchr(s, '.') : NULL;
    if (!dot || strchr(dot + 1, '.') || dot == s || strlen(s) >= 96) {
        return 0;
    }
    char mod[96];
    memcpy(mod, s, (size_t)(dot - s));
    mod[dot - s] = 0;
    return name_ok(mod, 47) && name_ok(dot + 1, 47);
}

static int numbers_ok(const HemOption *o, const cJSON *v, int lo_count, int hi_count) {
    const int m = cJSON_GetArraySize(v);
    if (!cJSON_IsArray(v) || m < lo_count || m > hi_count) {
        return 0;
    }
    for (const cJSON *x = v->child; x; x = x->next) {
        if (!cJSON_IsNumber(x) || (o->max > o->min && !in_range(o, x->valuedouble))) {
            return 0;
        }
    }
    return 1;
}

int hem_option_check_value(const HemOption *o, const cJSON *v, const char *where, char *err,
                           size_t n) {
    switch (o->type) {
    case HEM_OPT_NUMBER:
    case HEM_OPT_INTEGER:
        if (!cJSON_IsNumber(v) || !in_range(o, v->valuedouble) ||
            (o->type == HEM_OPT_INTEGER && v->valuedouble != floor(v->valuedouble))) {
            return oerr(err, n, "%s: '%s' must be a%s number %s%g .. %g", where, o->key,
                        o->type == HEM_OPT_INTEGER ? " whole" : "", o->min_open ? "above " : "",
                        o->min, o->max);
        }
        return 0;
    case HEM_OPT_UINT:
        if (!cJSON_IsNumber(v) || v->valuedouble < 0.0 || v->valuedouble > 4294967295.0 ||
            v->valuedouble != floor(v->valuedouble) ||
            (o->max > o->min && !in_range(o, v->valuedouble))) {
            return oerr(err, n, "%s: '%s' must be a whole number >= 0", where, o->key);
        }
        return 0;
    case HEM_OPT_BOOL:
        return cJSON_IsBool(v) ? 0 : oerr(err, n, "%s: '%s' must be true or false", where, o->key);
    case HEM_OPT_STRING: {
        const size_t max = o->max_count > 1 ? (size_t)(o->max_count - 1)
                           : o->max > 0.0   ? (size_t)o->max
                                            : 0;
        if (!cJSON_IsString(v) || (max > 0 && strlen(v->valuestring) > max)) {
            return oerr(err, n, "%s: '%s' must be a string", where, o->key);
        }
        return 0;
    }
    case HEM_OPT_ENUM:
        if (!cJSON_IsString(v) || !choice_ok(o, v->valuestring)) {
            return oerr(err, n, "%s: '%s' must be one of %s", where, o->key,
                        o->choices ? o->choices : "its choices");
        }
        return 0;
    case HEM_OPT_NAME:
        if (!cJSON_IsString(v) || !name_ok(v->valuestring, o->max > 0 ? (size_t)o->max : 47) ||
            (o->choices && !choice_ok(o, v->valuestring))) {
            return oerr(err, n, "%s: '%s' must be a name of letters, digits, _ or -%s%s", where,
                        o->key, o->choices ? " and one of " : "", o->choices ? o->choices : "");
        }
        return 0;
    case HEM_OPT_FIELD:
        if (!cJSON_IsString(v) || !field_ok(v->valuestring)) {
            return oerr(err, n, "%s: '%s' must be a field \"module.field\"", where, o->key);
        }
        return 0;
    case HEM_OPT_PATH:
        if (!cJSON_IsString(v) || !path_ok(v->valuestring)) {
            return oerr(err, n, "%s: '%s' must be a relative path (no '..', root or drive)", where,
                        o->key);
        }
        return 0;
    case HEM_OPT_VEC3:
        if (cJSON_IsNumber(v)) {
            return in_range(o, v->valuedouble)
                       ? 0
                       : oerr(err, n, "%s: '%s' is out of range", where, o->key);
        }
        if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) != 3) {
            return oerr(err, n, "%s: '%s' must be a number or 3 numbers", where, o->key);
        }
        for (int a = 0; a < 3; ++a) {
            const cJSON *x = cJSON_GetArrayItem(v, a);
            if (!cJSON_IsNumber(x) || !in_range(o, x->valuedouble)) {
                return oerr(err, n, "%s: '%s' must be 3 numbers in range", where, o->key);
            }
        }
        return 0;
    case HEM_OPT_PROPERTY: {
        if (cJSON_IsNumber(v)) {
            return in_range(o, v->valuedouble) ? 0
                                               : oerr(err, n, "%s: '%s' = %g is out of range",
                                                      where, o->key, v->valuedouble);
        }
        const cJSON *T = cJSON_GetObjectItemCaseSensitive(v, "T");
        const cJSON *val = cJSON_GetObjectItemCaseSensitive(v, "value");
        if (!cJSON_IsObject(v) || !val) {
            return oerr(err, n, "%s: '%s' must be a number, {value} or {T, value}", where, o->key);
        }
        if (!T) {
            return cJSON_IsNumber(val) && in_range(o, val->valuedouble)
                       ? 0
                       : oerr(err, n, "%s: '%s' value is out of range", where, o->key);
        }
        const int m = cJSON_GetArraySize(T);
        if (!cJSON_IsArray(T) || !cJSON_IsArray(val) || m != cJSON_GetArraySize(val) || m < 2 ||
            m > HEM_PROP_POINTS) {
            return oerr(err, n,
                        "%s: '%s' table needs arrays 'T' and 'value' of the same length, 2 to %d",
                        where, o->key, HEM_PROP_POINTS);
        }
        double prev = -1.0;
        for (int i = 0; i < m; ++i) {
            const cJSON *t = cJSON_GetArrayItem(T, i), *x = cJSON_GetArrayItem(val, i);
            if (!cJSON_IsNumber(t) || !isfinite(t->valuedouble) || t->valuedouble < 0.0 ||
                !(t->valuedouble > prev)) {
                return oerr(err, n, "%s: '%s' temperatures must be >= 0 K and increasing", where,
                            o->key);
            }
            prev = t->valuedouble;
            if (!cJSON_IsNumber(x) || !in_range(o, x->valuedouble)) {
                return oerr(err, n, "%s: '%s' table value is out of range", where, o->key);
            }
        }
        return 0;
    }
    case HEM_OPT_OBJECT: {
        const HemOptionSet *sub = hem_option_subset(o);
        char w2[128];
        snprintf(w2, sizeof w2, "%s.%s", where, o->key);
        return sub ? hem_option_check(sub, v, w2, err, n)
                   : oerr(err, n, "%s: '%s' has no option set", where, o->key);
    }
    case HEM_OPT_ANY:
        return v ? 0 : oerr(err, n, "%s: '%s' is missing", where, o->key);
    case HEM_OPT_REF:
        if (!cJSON_IsString(v) ||
            (v->valuestring[0] && !name_ok(v->valuestring, o->max > 0 ? (size_t)o->max : 47))) {
            return oerr(err, n, "%s: '%s' must name a %s (letters, digits, _ or -)", where, o->key,
                        o->ref ? o->ref : "entity");
        }
        return 0;
    case HEM_OPT_ARRAY: {
        if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) > HEM_OPT_ARRAY_MAX) {
            return oerr(err, n, "%s: '%s' must be a list of at most %d items", where, o->key,
                        HEM_OPT_ARRAY_MAX);
        }
        const HemOptionSet *items = o->ref ? hem_option_set_find(o->ref) : NULL;
        int i = 0;
        for (const cJSON *it = v->child; it; it = it->next, ++i) {
            char w2[128];
            snprintf(w2, sizeof w2, "%s.%s[%d]", where, o->key, i);
            if (items) {
                if (hem_option_check(items, it, w2, err, n) != 0) {
                    return -1;
                }
            } else if (!cJSON_IsNumber(it) || !in_range(o, it->valuedouble)) {
                return oerr(err, n, "%s: must be a number %g .. %g", w2, o->min, o->max);
            }
        }
        return 0;
    }
    case HEM_OPT_MAP: {
        if (!cJSON_IsObject(v) || cJSON_GetArraySize(v) > 16) {
            return oerr(err, n, "%s: '%s' must be an object of up to 16 names and numbers", where,
                        o->key);
        }
        for (const cJSON *it = v->child; it; it = it->next) {
            if (!it->string || !it->string[0] || strlen(it->string) > 15 || !cJSON_IsNumber(it) ||
                !in_range(o, it->valuedouble)) {
                return oerr(err, n, "%s: '%s' entries must be short names with numbers %g .. %g",
                            where, o->key, o->min, o->max);
            }
        }
        return 0;
    }
    case HEM_OPT_FREQS:
        return numbers_ok(o, v, 1, o->max_count > 0 ? o->max_count : HEM_OPT_ARRAY_MAX)
                   ? 0
                   : oerr(err, n, "%s: '%s' must be a list of frequencies in range", where, o->key);
    case HEM_OPT_RECT:
        return numbers_ok(o, v, 4, 4) ? 0
                                      : oerr(err, n, "%s: '%s' must be 4 numbers", where, o->key);
    }
    return oerr(err, n, "%s: '%s' has an unknown type", where, o->key);
}

int hem_option_check(const HemOptionSet *set, const cJSON *obj, const char *where, char *err,
                     size_t n) {
    if (!cJSON_IsObject(obj)) {
        return oerr(err, n, "%s: must be an object", where);
    }
    for (int i = 0; i < set->count; ++i) {
        const HemOption *o = &set->options[i];
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, o->key);
        if (!v) {
            if (o->required) {
                return oerr(err, n, "%s: missing '%s'", where, o->key);
            }
            continue;
        }
        if (hem_option_check_value(o, v, where, err, n) != 0) {
            return -1;
        }
    }
    if (set->strict) {
        for (const cJSON *it = obj->child; it; it = it->next) {
            if (it->string && !hem_option_find(set, it->string)) {
                return oerr(err, n, "%s: unknown key '%s'", where, it->string);
            }
        }
    }
    return 0;
}

double hem_option_number(const HemOptionSet *set, const cJSON *obj, const char *key) {
    const HemOption *o = hem_option_find(set, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsNumber(v)) {
        return v->valuedouble;
    }
    return o ? o->def : 0.0;
}

int hem_option_applies(const HemOptionSet *set, const HemOption *o, const cJSON *obj, char *why,
                       size_t why_size) {
    if (!o || !o->when || !o->when[0]) {
        return 1;
    }
    const char *eq = strchr(o->when, '=');
    if (!eq) {
        return 1;
    }
    char key[64];
    snprintf(key, sizeof key, "%.*s", (int)(eq - o->when), o->when);
    const char *cur = hem_option_string(set, obj, key);
    const char *s = eq + 1;
    while (cur && *s) {
        const char *e = strchr(s, '|');
        const size_t len = e ? (size_t)(e - s) : strlen(s);
        if (strlen(cur) == len && strncmp(cur, s, len) == 0) {
            return 1;
        }
        s += len + (e ? 1 : 0);
    }
    if (why && why_size) {
        char vals[128];
        snprintf(vals, sizeof vals, "%s", eq + 1);
        for (char *p = vals; *p; ++p) {
            if (*p == '|') {
                *p = '/';
            }
        }
        snprintf(why, why_size, "'%s' applies only when %s is %s, not %s", o->key, key, vals,
                 cur ? cur : "unset");
    }
    return 0;
}

const char *hem_option_string(const HemOptionSet *set, const cJSON *obj, const char *key) {
    const HemOption *o = hem_option_find(set, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsString(v)) {
        return v->valuestring;
    }
    return o ? o->def_str : NULL;
}
