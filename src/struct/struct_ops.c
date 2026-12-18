/*
 * Document operators of the structures module (src/doc): one undoable step that gives a region
 * or an object (a bracket, a beam, a block of ground) a structures module with its options, and
 * couples another module's temperature into it for thermal stress.
 */
#include "struct/struct_ops.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int oerr(char *err, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
    return -1;
}

static const char *sget(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static cJSON *named(const cJSON *arr, const char *name) {
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        const char *nm = sget(it, "name");
        if (nm && name && strcmp(nm, name) == 0) {
            return it;
        }
    }
    return NULL;
}

static cJSON *list_of(cJSON *doc, const char *key) {
    cJSON *a = cJSON_GetObjectItemCaseSensitive(doc, key);
    if (!cJSON_IsArray(a)) {
        cJSON_DeleteItemFromObjectCaseSensitive(doc, key);
        a = cJSON_AddArrayToObject(doc, key);
    }
    return a;
}

static void set(cJSON *o, const char *key, cJSON *v) {
    cJSON_DeleteItemFromObjectCaseSensitive(o, key);
    cJSON_AddItemToObject(o, key, v);
}

/* The region the module runs on: an object's (created with `cell` when new) or an existing
 * one; its name, or NULL with err filled. */
static const char *region_for(cJSON *doc, const char *ent, const char *reg, const cJSON *cell,
                              char *err, size_t n) {
    cJSON *regions = list_of(doc, "regions");
    const char *rname = reg && reg[0] ? reg : ent;
    if (ent && ent[0]) {
        if (!named(cJSON_GetObjectItemCaseSensitive(doc, "objects"), ent)) {
            oerr(err, n, "no object '%s' in the scene", ent);
            return NULL;
        }
        cJSON *r = named(regions, rname);
        if (r) {
            const char *re = sget(r, "entity");
            if (!re || strcmp(re, ent) != 0) {
                oerr(err, n, "region '%s' exists and is not attached to '%s'", rname, ent);
                return NULL;
            }
        } else {
            if (!cell) {
                oerr(err, n, "a new region for '%s' needs a 'cell' size", ent);
                return NULL;
            }
            r = cJSON_CreateObject();
            cJSON_AddStringToObject(r, "name", rname);
            cJSON_AddStringToObject(r, "entity", ent);
            cJSON_AddItemToArray(regions, r);
        }
        if (cell) {
            set(r, "cell", cJSON_Duplicate(cell, 1));
        }
    } else if (strcmp(rname, "domain") != 0) {
        cJSON *r = named(regions, rname);
        if (!r) {
            oerr(err, n, "no region '%s' in the scene", rname);
            return NULL;
        }
        if (cell) {
            set(r, "cell", cJSON_Duplicate(cell, 1));
        }
    }
    return rname;
}

static int exec_setup(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *ent = sget(p, "entity");
    const char *reg = sget(p, "region");
    const char *name = sget(p, "name") && sget(p, "name")[0] ? sget(p, "name") : "struct";
    const cJSON *cell = cJSON_GetObjectItemCaseSensitive(p, "cell");
    const cJSON *opts = cJSON_GetObjectItemCaseSensitive(p, "options");
    if (opts && !cJSON_IsObject(opts)) {
        return oerr(err, n, "options must be an object of module.struct options");
    }
    if ((!ent || !ent[0]) && (!reg || !reg[0])) {
        return oerr(err, n,
                    "give the object ('entity') or the region ('region') to give structures");
    }
    const char *rname = region_for(doc, ent, reg, cell, err, n);
    if (!rname) {
        return -1;
    }
    cJSON *phys = list_of(doc, "physics");
    cJSON *m = named(phys, name);
    if (m) {
        const char *kind = sget(m, "kind");
        if (!kind || strcmp(kind, "struct") != 0) {
            return oerr(err, n, "physics '%s' exists and is not a structures module", name);
        }
    } else {
        m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "name", name);
        cJSON_AddStringToObject(m, "kind", "struct");
        cJSON_AddItemToArray(phys, m);
    }
    set(m, "region", cJSON_CreateString(rname));
    const cJSON *o;
    cJSON_ArrayForEach(o, opts) {
        if (strcmp(o->string, "name") == 0 || strcmp(o->string, "kind") == 0 ||
            strcmp(o->string, "region") == 0) {
            continue;
        }
        if (cJSON_IsNull(o)) {
            cJSON_DeleteItemFromObjectCaseSensitive(m, o->string);
        } else {
            set(m, o->string, cJSON_Duplicate(o, 1));
        }
    }
    const char *from = sget(p, "temperature_from");
    if (from && from[0]) {
        char to[160];
        snprintf(to, sizeof to, "%s.temperature", name);
        cJSON *cps = list_of(doc, "couplings");
        for (int i = cJSON_GetArraySize(cps) - 1; i >= 0; --i) {
            const char *t = sget(cJSON_GetArrayItem(cps, i), "to");
            if (t && strcmp(t, to) == 0) {
                cJSON_DeleteItemFromArray(cps, i);
            }
        }
        /* temperatures are states: interpolated */
        cJSON *c = cJSON_CreateObject();
        cJSON_AddStringToObject(c, "from", from);
        cJSON_AddStringToObject(c, "to", to);
        cJSON_AddStringToObject(c, "kind", "direct");
        cJSON_AddStringToObject(c, "transfer", "trilinear");
        cJSON_AddItemToArray(cps, c);
        /* thermal stress is a static analysis that takes the coupled temperature */
        const char *an = sget(m, "analysis");
        if (!an) {
            set(m, "analysis", cJSON_CreateString("static"));
        }
        const char *ts = sget(m, "temperature_source");
        if (!ts || strcmp(ts, "none") == 0 || strcmp(ts, "fixed") == 0) {
            set(m, "temperature_source", cJSON_CreateString("coupling"));
        }
        cJSON_AddStringToObject(result, "coupling", to);
    }
    cJSON_ReplaceItemInObjectCaseSensitive(doc, "schema_version", cJSON_CreateNumber(2));
    cJSON_AddStringToObject(result, "module", name);
    cJSON_AddStringToObject(result, "region", rname);
    return 0;
}

static const HemOperator k_ops[] = {
    {"struct.setup", "Structures",
     "Give an object (a region that follows its bounds, created with 'cell' when new) or an "
     "existing region a structures module, set its options (module.struct: analysis "
     "dynamic|static|modal, background, boundaries, supports, loads, gravity, sources, probes, "
     "modes, device, ...; null removes one) and, with temperature_from, couple another "
     "module's temperature (heat.T) into it for thermal stress (a static analysis taking its "
     "temperature from the coupling). Creates the module or updates the one of that name.",
     "op.struct.setup", NULL, exec_setup},
};

const HemOperator *hem_struct_operators(int *count) {
    *count = (int)(sizeof k_ops / sizeof k_ops[0]);
    return k_ops;
}
