/*
 * The inspector's model (inspect.h): pages, the sets the app shows, and edits of JSON-kept
 * settings through the document operators.
 */
#include "app/inspect.h"

#include "doc/doc.h"
#include "doc/feature.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ierr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const HemWorldPageInfo k_pages[HEM_PAGE_COUNT] = {
    {"World", "world", "world", 0, NULL},
    {"Environment", "environment", "environment", 0, NULL},
    {"Frames", "frame", "frames", 1, "frame"},
    {"Regions", "region", "regions", 1, "region"},
    {"Physics", "physics", "physics", 1, "physics module"},
    {"Couplings", "coupling", "couplings", 1, "coupling"},
    {"Outputs", "output", "outputs", 1, "output"},
    {"Feature types", "feature_type", "feature_types", 1, "feature type"},
    {"Features", "feature", "features", 1, "feature"},
};

const HemWorldPageInfo *hem_world_page(int page) {
    return page >= 0 && page < HEM_PAGE_COUNT ? &k_pages[page] : NULL;
}

/* the sets the Properties panel opens on scene structs (panels.c: edit_options) */
static const char *const k_bound[] = {"waveform",  "source",     "probe",      "plane_wave",
                                      "port",      "sparams",    "monitor",    "photon_detector",
                                      "far_field", "boundaries", "pml",        "material",
                                      "pole",      "solver",     "collisions", "collision_set"};
/* and the sets it opens as JSON inside an item's editor (panels.c: material and object) */
static const char *const k_json[] = {"material.thermal",
                                     "material.fluid",
                                     "material.mechanical",
                                     "material.acoustic",
                                     "material.phase_change",
                                     "object",
                                     "variable",
                                     "datum",
                                     "sketch"};

int hem_inspect_bound_set_count(void) {
    return COUNT(k_bound);
}
const char *hem_inspect_bound_set(int i) {
    return i >= 0 && i < COUNT(k_bound) ? k_bound[i] : NULL;
}
int hem_inspect_json_set_count(void) {
    return COUNT(k_json);
}
const char *hem_inspect_json_set(int i) {
    return i >= 0 && i < COUNT(k_json) ? k_json[i] : NULL;
}

/* A set the inspector opens directly: one of the lists above, a page, or a module kind (the
 * physics page's kind picker lists every module.<kind> set of the registry). */
static int is_root(const HemOptionSet *set) {
    for (int i = 0; i < COUNT(k_bound); ++i) {
        if (strcmp(set->id, k_bound[i]) == 0) {
            return 1;
        }
    }
    for (int i = 0; i < COUNT(k_json); ++i) {
        if (strcmp(set->id, k_json[i]) == 0) {
            return 1;
        }
    }
    for (int i = 0; i < HEM_PAGE_COUNT; ++i) {
        if (strcmp(set->id, k_pages[i].set) == 0) {
            return 1;
        }
    }
    return strncmp(set->id, "module.", 7) == 0;
}

/* Is `target` reached from `from` through nested objects and lists of objects? */
static int nests(const HemOptionSet *from, const HemOptionSet *target, int depth) {
    if (from == target) {
        return 1;
    }
    if (depth > 6) {
        return 0;
    }
    for (int i = 0; i < from->count; ++i) {
        const HemOption *o = &from->options[i];
        const HemOptionSet *sub = hem_option_subset(o);
        if (!sub && o->type == HEM_OPT_ARRAY && o->ref) {
            sub = hem_option_set_find(o->ref);
        }
        if (sub && nests(sub, target, depth + 1)) {
            return 1;
        }
    }
    return 0;
}

int hem_inspect_reaches(const HemOptionSet *set) {
    if (!set || hem_option_set_is_operator(set)) {
        return 0;
    }
    for (int i = 0; i < hem_option_set_count(); ++i) {
        const HemOptionSet *root = hem_option_set_at(i);
        if (is_root(root) && nests(root, set, 0)) {
            return 1;
        }
    }
    return 0;
}

cJSON *hem_inspect_doc(const HemScene *s) {
    char *text = hem_scene_to_json(s);
    cJSON *doc = text ? cJSON_Parse(text) : NULL;
    free(text);
    return doc;
}

const HemOptionSet *hem_inspect_entry_set(int page, const cJSON *entry) {
    const HemWorldPageInfo *pg = hem_world_page(page);
    if (!pg) {
        return NULL;
    }
    if (page == HEM_PAGE_PHYSICS) {
        const cJSON *kind = cJSON_GetObjectItemCaseSensitive(entry, "kind");
        if (cJSON_IsString(kind)) {
            char id[64];
            snprintf(id, sizeof id, "module.%s", kind->valuestring);
            const HemOptionSet *m = hem_option_set_find(id);
            if (m) {
                return m;
            }
        }
    }
    return hem_option_set_find(pg->set);
}

HemOptionSet *hem_inspect_feature_params(const cJSON *doc, const cJSON *entry) {
    const cJSON *t = hem_feature_type_find(
        doc, cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "type")));
    char err[256];
    return t ? hem_feature_type_options(t, err, sizeof err) : NULL;
}

int hem_inspect_names(const cJSON *doc, const char *ref_kind, const char **names, int max) {
    static const char *const lists[][2] = {{"frame", "frames"},
                                           {"region", "regions"},
                                           {"object", "objects"},
                                           {"material", "materials"},
                                           {"physics", "physics"}};
    const char *list = NULL;
    for (int i = 0; i < COUNT(lists) && ref_kind; ++i) {
        if (strcmp(lists[i][0], ref_kind) == 0) {
            list = lists[i][1];
        }
    }
    int n = 0;
    if (ref_kind && strcmp(ref_kind, "region") == 0 && n < max) {
        names[n++] = "domain";
    }
    const cJSON *entries = list ? cJSON_GetObjectItemCaseSensitive(doc, list) : NULL;
    const cJSON *it;
    cJSON_ArrayForEach(it, entries) {
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
        if (cJSON_IsString(nm) && n < max) {
            names[n++] = nm->valuestring;
        }
    }
    return n;
}

/* Load the document into *s when the loader accepts it. */
static int commit(HemScene *s, cJSON *doc, char *err, size_t n) {
    /* world-model keys are read from scene format version 2 on */
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(doc, "schema_version");
    if (!cJSON_IsNumber(v) || v->valuedouble < 2) {
        cJSON_DeleteItemFromObjectCaseSensitive(doc, "schema_version");
        cJSON_AddNumberToObject(doc, "schema_version", 2);
    }
    char *text = cJSON_PrintUnformatted(doc);
    if (!text) {
        return ierr(err, n, "out of memory");
    }
    HemScene t;
    const int rc = hem_scene_parse_json(text, &t, err, n);
    cJSON_free(text);
    if (rc != 0) {
        return -1; /* the parser left a message and freed what it made */
    }
    hem_scene_free(s);
    *s = t;
    return 0;
}

static int run_op(cJSON *doc, const char *name, cJSON *params, cJSON **result, char *err,
                  size_t n) {
    cJSON *res = cJSON_CreateObject();
    const int rc = hem_operator_run(hem_operator_find(name), doc, params, res, err, n);
    cJSON_Delete(params);
    if (result && rc == 0) {
        *result = res;
    } else {
        cJSON_Delete(res);
    }
    return rc;
}

int hem_inspect_op(HemScene *s, const char *op, const cJSON *params, cJSON **result, char *err,
                   size_t n) {
    const HemOperator *o = hem_operator_find(op);
    if (!o) {
        return ierr(err, n, "no operator '%s'", op ? op : "");
    }
    cJSON *doc = hem_inspect_doc(s);
    if (!doc) {
        return ierr(err, n, "out of memory");
    }
    HemCapabilitySet caps;
    hem_capabilities_get(doc, &caps);
    const HemOpContext ctx = hem_capabilities_context(&caps);
    cJSON *res = cJSON_CreateObject();
    int rc = hem_operator_run_ctx(o, doc, params, res, &ctx, err, n);
    if (rc == 0) {
        rc = commit(s, doc, err, n);
    }
    if (rc == 0 && result) {
        *result = res;
    } else {
        cJSON_Delete(res);
    }
    cJSON_Delete(doc);
    return rc;
}

int hem_inspect_set(HemScene *s, const char *path, const cJSON *value, char *err, size_t n) {
    cJSON *doc = hem_inspect_doc(s);
    if (!doc) {
        return ierr(err, n, "out of memory");
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "path", path ? path : "");
    if (value) {
        cJSON_AddItemToObject(p, "value", cJSON_Duplicate(value, 1));
    }
    int rc = run_op(doc, value ? "property.set" : "property.unset", p, NULL, err, n);
    if (rc == 0) {
        rc = commit(s, doc, err, n);
    }
    cJSON_Delete(doc);
    return rc;
}

/* The first "<stem>N" (N = 1, 2, ...) no entry of `list` is called. */
static void unique_name(const cJSON *list, const char *stem, char *out, size_t size) {
    for (int k = 1; k < 100000; ++k) {
        snprintf(out, size, "%s%d", stem, k);
        int used = 0;
        const cJSON *it;
        cJSON_ArrayForEach(it, list) {
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
            used |= cJSON_IsString(nm) && strcmp(nm->valuestring, out) == 0;
        }
        if (!used) {
            return;
        }
    }
}

static const char *first_name(const cJSON *doc, const char *list) {
    const cJSON *e = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, list), 0);
    const cJSON *nm = cJSON_GetObjectItemCaseSensitive(e, "name");
    return cJSON_IsString(nm) ? nm->valuestring : NULL;
}

cJSON *hem_inspect_default_entry(int page, const cJSON *doc) {
    const HemWorldPageInfo *pg = hem_world_page(page);
    if (!pg || !pg->is_list) {
        return NULL;
    }
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, pg->key);
    const cJSON *domain = cJSON_GetObjectItemCaseSensitive(doc, "domain");
    char name[48];
    cJSON *e = cJSON_CreateObject();
    switch (page) {
    case HEM_PAGE_FRAMES:
        unique_name(list, "frame", name, sizeof name);
        cJSON_AddStringToObject(e, "name", name);
        break;
    case HEM_PAGE_REGIONS: {
        unique_name(list, "region", name, sizeof name);
        cJSON_AddStringToObject(e, "name", name);
        static const char *const keys[3] = {"min", "max", "cell"};
        for (int k = 0; k < 3; ++k) {
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(domain, keys[k]);
            cJSON_AddItemToObject(e, keys[k],
                                  v ? cJSON_Duplicate(v, 1) : cJSON_CreateNumber(k == 1 ? 1 : 0.1));
        }
        break;
    }
    case HEM_PAGE_PHYSICS: {
        unique_name(list, "module", name, sizeof name);
        cJSON_AddStringToObject(e, "name", name);
        cJSON_AddStringToObject(e, "kind", "source");
        const char *r = first_name(doc, "regions");
        cJSON_AddStringToObject(e, "region", r ? r : "domain");
        break;
    }
    case HEM_PAGE_COUPLINGS: {
        const cJSON *phys = cJSON_GetObjectItemCaseSensitive(doc, "physics");
        const int np = cJSON_GetArraySize(phys);
        const cJSON *a = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(phys, 0), "name");
        const cJSON *b = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(phys, np - 1), "name");
        char f[112];
        snprintf(f, sizeof f, "%s.q", cJSON_IsString(a) ? a->valuestring : "a");
        cJSON_AddStringToObject(e, "from", f);
        snprintf(f, sizeof f, "%s.source", cJSON_IsString(b) ? b->valuestring : "b");
        cJSON_AddStringToObject(e, "to", f);
        break;
    }
    case HEM_PAGE_FEATURE_TYPES: {
        /* an empty type: no parameters, a body that writes nothing yet (MCP or the file give
         * it options and a body) */
        unique_name(list, "feature", name, sizeof name);
        cJSON_AddStringToObject(e, "name", name);
        cJSON_AddStringToObject(e, "title", name);
        cJSON_AddItemToObject(e, "options", cJSON_CreateArray());
        cJSON *body = cJSON_AddObjectToObject(e, "body");
        cJSON_AddItemToObject(body, "nodes", cJSON_CreateArray());
        cJSON_AddItemToObject(body, "outputs", cJSON_CreateArray());
        break;
    }
    case HEM_PAGE_FEATURES: {
        /* a call of the first feature type, with its defaults */
        const char *t = first_name(doc, "feature_types");
        cJSON_AddStringToObject(e, "type", t ? t : "");
        cJSON_AddItemToObject(e, "params", cJSON_CreateObject());
        break;
    }
    case HEM_PAGE_OUTPUTS: {
        const char *m = first_name(doc, "physics");
        char f[112];
        snprintf(f, sizeof f, "%s.u", m ? m : "a");
        cJSON_AddStringToObject(e, "field", f);
        cJSON_AddStringToObject(e, "kind", "volume");
        snprintf(f, sizeof f, "output%d.vti", cJSON_GetArraySize(list) + 1);
        cJSON_AddStringToObject(e, "file", f);
        break;
    }
    default:
        break;
    }
    return e;
}

int hem_inspect_add(HemScene *s, int page, const cJSON *item, char *err, size_t n) {
    const HemWorldPageInfo *pg = hem_world_page(page);
    if (!pg || !pg->is_list) {
        return ierr(err, n, "that page has no list");
    }
    cJSON *doc = hem_inspect_doc(s);
    if (!doc) {
        return ierr(err, n, "out of memory");
    }
    if ((page == HEM_PAGE_COUPLINGS || page == HEM_PAGE_OUTPUTS) && !item &&
        cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(doc, "physics")) == 0) {
        cJSON_Delete(doc);
        return ierr(err, n, "add a physics module first");
    }
    if (page == HEM_PAGE_FEATURES && !item &&
        cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(doc, "feature_types")) == 0) {
        cJSON_Delete(doc);
        return ierr(err, n, "define a feature type first");
    }
    cJSON *entry = item ? cJSON_Duplicate(item, 1) : hem_inspect_default_entry(page, doc);
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "list", pg->key);
    cJSON_AddItemToObject(p, "item", entry);
    cJSON *res = NULL;
    int rc = run_op(doc, "item.add", p, &res, err, n);
    int index = -1;
    if (rc == 0) {
        const cJSON *ix = cJSON_GetObjectItemCaseSensitive(res, "index");
        index = cJSON_IsNumber(ix) ? (int)ix->valuedouble : 0;
        rc = commit(s, doc, err, n);
    }
    cJSON_Delete(res);
    cJSON_Delete(doc);
    return rc == 0 ? index : -1;
}

int hem_inspect_remove(HemScene *s, int page, int index, char *err, size_t n) {
    const HemWorldPageInfo *pg = hem_world_page(page);
    if (!pg || !pg->is_list) {
        return ierr(err, n, "that page has no list");
    }
    cJSON *doc = hem_inspect_doc(s);
    if (!doc) {
        return ierr(err, n, "out of memory");
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "list", pg->key);
    cJSON_AddNumberToObject(p, "index", index);
    int rc = run_op(doc, "item.remove", p, NULL, err, n);
    if (rc == 0) {
        rc = commit(s, doc, err, n);
    }
    cJSON_Delete(doc);
    return rc;
}
