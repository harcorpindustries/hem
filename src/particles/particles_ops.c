/*
 * Document operators of the particle module (src/doc): one undoable step that gives a region or
 * an object (a duct, a room, a hopper) a particle module with its options, and couples another
 * module's velocity and density (a flow's) into it for tracers and droplets, and the droplets'
 * drag back into the flow.
 */
#include "particles/particles_ops.h"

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

/* Couple `from` into `to`, replacing the coupling that fed `to` (by_from 0: an input of the
 * module) or that sent `from` (by_from 1: an output of the module) before. */
static void couple(cJSON *doc, const char *from, const char *to, const char *transfer,
                   int by_from) {
    cJSON *cps = list_of(doc, "couplings");
    for (int i = cJSON_GetArraySize(cps) - 1; i >= 0; --i) {
        const char *t = sget(cJSON_GetArrayItem(cps, i), by_from ? "from" : "to");
        if (t && strcmp(t, by_from ? from : to) == 0) {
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
    const char *name = sget(p, "name") && sget(p, "name")[0] ? sget(p, "name") : "particles";
    const cJSON *cell = cJSON_GetObjectItemCaseSensitive(p, "cell");
    const cJSON *opts = cJSON_GetObjectItemCaseSensitive(p, "options");
    if (opts && !cJSON_IsObject(opts)) {
        return oerr(err, n, "options must be an object of module.lagrangian options");
    }
    if ((!ent || !ent[0]) && (!reg || !reg[0])) {
        return oerr(err, n,
                    "give the object ('entity') or the region ('region') the particles "
                    "live in");
    }
    const char *rname = region_for(doc, ent, reg, cell, err, n);
    if (!rname) {
        return -1;
    }
    cJSON *phys = list_of(doc, "physics");
    cJSON *m = named(phys, name);
    if (m) {
        const char *kind = sget(m, "kind");
        if (!kind || strcmp(kind, "lagrangian") != 0) {
            return oerr(err, n, "physics '%s' exists and is not a particle module", name);
        }
    } else {
        m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "name", name);
        cJSON_AddStringToObject(m, "kind", "lagrangian");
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
    const char *from = sget(p, "carrier_from");
    if (from && from[0]) {
        char to[160];
        snprintf(to, sizeof to, "%s.carrier_velocity", name);
        /* a velocity is a state: interpolated */
        couple(doc, from, to, "trilinear", 0);
        cJSON_AddStringToObject(result, "coupling", to);
    }
    const char *dfrom = sget(p, "density_from");
    if (dfrom && dfrom[0]) {
        char to[160];
        snprintf(to, sizeof to, "%s.carrier_density", name);
        couple(doc, dfrom, to, "trilinear", 0);
        cJSON_AddStringToObject(result, "density_coupling", to);
    }
    const char *fto = sget(p, "force_to");
    if (fto && fto[0]) {
        char fr[160];
        snprintf(fr, sizeof fr, "%s.force_density", name);
        /* a force density is per volume: its integral (the force) is kept */
        couple(doc, fr, fto, "conservative", 1);
        cJSON_AddStringToObject(result, "force_coupling", fto);
    }
    cJSON_ReplaceItemInObjectCaseSensitive(doc, "schema_version", cJSON_CreateNumber(2));
    cJSON_AddStringToObject(result, "module", name);
    cJSON_AddStringToObject(result, "region", rname);
    return 0;
}

static const HemOperator k_ops[] = {
    {"lagrangian.setup", "Particles",
     "Give an object (a region that follows its bounds, created with 'cell' when new) or an "
     "existing region a particle module, set its options (module.lagrangian: species, sources, "
     "boundaries, gravity, time_step, seed, device, ...; null removes one) and, with "
     "carrier_from, couple another module's velocity (fluid.u) into it for tracers to follow "
     "and droplets to be dragged by; density_from couples a density (fluid.rho) for the "
     "droplets' drag and buoyancy, force_to sends their drag back to a fluid "
     "(fluid.force_density). Creates the module or updates the one of that name.",
     "op.lagrangian.setup", NULL, exec_setup},
};

const HemOperator *hem_lagrangian_operators(int *count) {
    *count = (int)(sizeof k_ops / sizeof k_ops[0]);
    return k_ops;
}
