/*
 * Document operators of the acoustics module (src/doc): one undoable step that gives a region
 * or an object (a room, an enclosure, a duct) acoustics, with its options, and couples another
 * module's temperature into it so the speed of sound follows c(T).
 */
#include "acoustics/acoustics_ops.h"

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

static int exec_setup(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *ent = sget(p, "entity");
    const char *reg = sget(p, "region");
    const char *name = sget(p, "name") && sget(p, "name")[0] ? sget(p, "name") : "acoustics";
    const cJSON *cell = cJSON_GetObjectItemCaseSensitive(p, "cell");
    const cJSON *opts = cJSON_GetObjectItemCaseSensitive(p, "options");
    if (opts && !cJSON_IsObject(opts)) {
        return oerr(err, n, "options must be an object of module.acoustics options");
    }
    if ((!ent || !ent[0]) && (!reg || !reg[0])) {
        return oerr(err, n,
                    "give the object ('entity') or the region ('region') to fill with sound");
    }
    cJSON *regions = list_of(doc, "regions");
    const char *rname = reg && reg[0] ? reg : ent;
    if (ent && ent[0]) {
        if (!named(cJSON_GetObjectItemCaseSensitive(doc, "objects"), ent)) {
            return oerr(err, n, "no object '%s' in the scene", ent);
        }
        cJSON *r = named(regions, rname);
        if (r) {
            const char *re = sget(r, "entity");
            if (!re || strcmp(re, ent) != 0) {
                return oerr(err, n, "region '%s' exists and is not attached to '%s'", rname, ent);
            }
        } else {
            if (!cell) {
                return oerr(err, n, "a new region for '%s' needs a 'cell' size", ent);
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
            return oerr(err, n, "no region '%s' in the scene", rname);
        }
        if (cell) {
            set(r, "cell", cJSON_Duplicate(cell, 1));
        }
    }
    cJSON *phys = list_of(doc, "physics");
    cJSON *m = named(phys, name);
    if (m) {
        const char *kind = sget(m, "kind");
        if (!kind || strcmp(kind, "acoustics") != 0) {
            return oerr(err, n, "physics '%s' exists and is not an acoustics module", name);
        }
    } else {
        m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "name", name);
        cJSON_AddStringToObject(m, "kind", "acoustics");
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
        /* temperatures are states: interpolated; outside the source the module's own
         * temperature (fill 0 means "not given") */
        cJSON *c = cJSON_CreateObject();
        cJSON_AddStringToObject(c, "from", from);
        cJSON_AddStringToObject(c, "to", to);
        cJSON_AddStringToObject(c, "kind", "direct");
        cJSON_AddStringToObject(c, "transfer", "trilinear");
        cJSON_AddItemToArray(cps, c);
        cJSON_AddStringToObject(result, "coupling", to);
    }
    cJSON_ReplaceItemInObjectCaseSensitive(doc, "schema_version", cJSON_CreateNumber(2));
    cJSON_AddStringToObject(result, "module", name);
    cJSON_AddStringToObject(result, "region", rname);
    return 0;
}

static const HemOperator k_ops[] = {
    {"acoustics.setup", "Acoustics",
     "Give an object (a region that follows its bounds, created with 'cell' when new) or an "
     "existing region an acoustics module, set its options (module.acoustics: background, "
     "boundaries, sources, probes, monitors, air absorption, ...; null removes one) and, with "
     "temperature_from, couple another module's temperature (heat.T) into it so the speed of "
     "sound follows c(T). Creates the module or updates the one of that name.",
     "op.acoustics.setup", NULL, exec_setup},
};

const HemOperator *hem_acoustics_operators(int *count) {
    *count = (int)(sizeof k_ops / sizeof k_ops[0]);
    return k_ops;
}
