/*
 * Document operators of the fluid module (src/doc): one undoable step that gives a region or an
 * object (a room, a duct, a wind tunnel) a fluid module with its options, and, for conjugate
 * heat transfer, couples it both ways with a heat module: the solid's temperature into the
 * flow's walls, the heat the flow draws back into the solid.
 */
#include "fluid/fluid_ops.h"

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

/* Replace any coupling into `to` by one from `from`. */
static void couple(cJSON *doc, const char *from, const char *to, const char *transfer) {
    cJSON *cps = list_of(doc, "couplings");
    for (int i = cJSON_GetArraySize(cps) - 1; i >= 0; --i) {
        const char *t = sget(cJSON_GetArrayItem(cps, i), "to");
        if (t && strcmp(t, to) == 0) {
            cJSON_DeleteItemFromArray(cps, i);
        }
    }
    cJSON *c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "from", from);
    cJSON_AddStringToObject(c, "to", to);
    cJSON_AddStringToObject(c, "kind", "direct");
    cJSON_AddStringToObject(c, "transfer", transfer);
    cJSON_AddItemToArray(cps, c);
}

static int exec_setup(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *ent = sget(p, "entity");
    const char *reg = sget(p, "region");
    const char *name = sget(p, "name") && sget(p, "name")[0] ? sget(p, "name") : "flow";
    const cJSON *cell = cJSON_GetObjectItemCaseSensitive(p, "cell");
    const cJSON *opts = cJSON_GetObjectItemCaseSensitive(p, "options");
    const char *heat = sget(p, "conjugate_with");
    if (opts && !cJSON_IsObject(opts)) {
        return oerr(err, n, "options must be an object of module.fluid options");
    }
    if ((!ent || !ent[0]) && (!reg || !reg[0])) {
        return oerr(err, n,
                    "give the object ('entity') or the region ('region') to fill with flow");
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
        if (!kind || strcmp(kind, "fluid") != 0) {
            return oerr(err, n, "physics '%s' exists and is not a fluid module", name);
        }
    } else {
        m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "name", name);
        cJSON_AddStringToObject(m, "kind", "fluid");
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
    if (heat && heat[0]) {
        cJSON *hm = named(phys, heat);
        const char *hk = hm ? sget(hm, "kind") : NULL;
        if (!hk || strcmp(hk, "heat") != 0) {
            return oerr(err, n, "conjugate_with: no heat module '%s' in the scene", heat);
        }
        /* heat on, and the bodies' surfaces take the solid's temperature (unless a surface
         * condition says otherwise already) */
        const char *th = sget(m, "thermal");
        if (!th || strcmp(th, "none") == 0) {
            set(m, "thermal", cJSON_CreateString("boussinesq"));
        }
        cJSON *bcs = cJSON_GetObjectItemCaseSensitive(m, "boundaries");
        if (!cJSON_IsArray(bcs)) {
            cJSON_DeleteItemFromObjectCaseSensitive(m, "boundaries");
            bcs = cJSON_AddArrayToObject(m, "boundaries");
        }
        int has_surface = 0;
        cJSON *b;
        cJSON_ArrayForEach(b, bcs) {
            const char *wh = sget(b, "where");
            has_surface |= wh && (strcmp(wh, "surface") == 0 || strcmp(wh, "all") == 0) &&
                           sget(b, "thermal") != NULL;
        }
        if (!has_surface) {
            cJSON *sb = cJSON_CreateObject();
            cJSON_AddStringToObject(sb, "where", "surface");
            cJSON_AddStringToObject(sb, "type", "wall");
            cJSON_AddStringToObject(sb, "thermal", "coupled");
            cJSON_AddItemToArray(bcs, sb);
        }
        char from[160], to[160];
        snprintf(from, sizeof from, "%s.T", heat);
        snprintf(to, sizeof to, "%s.wall_temperature", name);
        couple(doc, from, to, "trilinear");
        snprintf(from, sizeof from, "%s.wall_heat", name);
        snprintf(to, sizeof to, "%s.source", heat);
        couple(doc, from, to, "conservative");
        cJSON_AddStringToObject(result, "conjugate_with", heat);
    }
    cJSON_ReplaceItemInObjectCaseSensitive(doc, "schema_version", cJSON_CreateNumber(2));
    cJSON_AddStringToObject(result, "module", name);
    cJSON_AddStringToObject(result, "region", rname);
    return 0;
}

static const HemOperator k_ops[] = {
    {"fluid.setup", "Fluid flow",
     "Give an object (a region that follows its bounds, created with 'cell' when new) or an "
     "existing region a fluid module, set its options (module.fluid: background, lattice, "
     "collision, turbulence, thermal, boundaries, forces, probes, planes, scalars, sources, "
     "initial, ...; null removes one) and, with conjugate_with, couple it both ways with a heat "
     "module (the solid's temperature into the flow's walls, the heat the flow draws back into "
     "the solid) with heat on and the bodies' surfaces coupled. Creates the module or updates "
     "the one of that name.",
     "op.fluid.setup", NULL, exec_setup},
};

const HemOperator *hem_fluid_operators(int *count) {
    *count = (int)(sizeof k_ops / sizeof k_ops[0]);
    return k_ops;
}
