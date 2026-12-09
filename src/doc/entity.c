/*
 * Entities and their aspects (docs/architecture.md). An entity is a scene object; its aspects
 * live where the scene format keeps them and are joined here by reference:
 *
 *   shape      the object's geometry keys          objects[i]
 *   material   the object's material, with its physical property groups   materials[]
 *   placement  the frame it is placed in           objects[i].frame
 *   physics    regions attached to it (regions[].entity) and the modules on those regions
 *   couplings  couplings and outputs that read or write those modules' fields
 *
 * The references are the dependency graph: renaming or removing an entity follows them, so the
 * document never holds a dangling reference. Everything here is a pure function of the JSON
 * document; the operators below change it in place and are run through hem_operator_run, so
 * they are atomic, undoable and reachable from MCP like every other operator.
 */
#include "doc/doc.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int eerr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static const char *sget(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static int is(const cJSON *o, const char *key, const char *value) {
    const char *s = sget(o, key);
    return s && value && strcmp(s, value) == 0;
}

static cJSON *named(const cJSON *arr, const char *name) {
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        if (is(it, "name", name)) {
            return it;
        }
    }
    return NULL;
}

static cJSON *list(const cJSON *doc, const char *key) {
    cJSON *a = cJSON_GetObjectItemCaseSensitive(doc, key);
    return cJSON_IsArray(a) ? a : NULL;
}

/* The module part of a "module.field" reference. */
static int field_of(const char *field, const char *module) {
    const size_t len = strlen(module);
    return field && strncmp(field, module, len) == 0 && field[len] == '.';
}

/* Does the region carry the entity's physics? */
static int region_of(const cJSON *region, const char *entity) {
    return is(region, "entity", entity);
}

/* Is the physics module on one of the entity's regions? */
static int module_of(const cJSON *doc, const cJSON *module, const char *entity) {
    const char *r = sget(module, "region");
    return r && region_of(named(list(doc, "regions"), r), entity);
}

/* Does the coupling / output touch one of the entity's modules? */
static int touches(const cJSON *doc, const cJSON *link, const char *entity) {
    const cJSON *m;
    cJSON_ArrayForEach(m, list(doc, "physics")) {
        const char *name = sget(m, "name");
        if (name && module_of(doc, m, entity) &&
            (field_of(sget(link, "from"), name) || field_of(sget(link, "to"), name) ||
             field_of(sget(link, "field"), name))) {
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ aspects (read) */

cJSON *hem_doc_entity(const cJSON *doc, const char *name) {
    const cJSON *obj = named(list(doc, "objects"), name);
    if (!obj) {
        return NULL;
    }
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "name", name);
    cJSON *shape = cJSON_AddObjectToObject(e, "shape");
    const cJSON *kv;
    cJSON_ArrayForEach(kv, obj) {
        if (strcmp(kv->string, "name") != 0 && strcmp(kv->string, "material") != 0 &&
            strcmp(kv->string, "frame") != 0) {
            cJSON_AddItemToObject(shape, kv->string, cJSON_Duplicate(kv, 1));
        }
    }
    const char *mat = sget(obj, "material");
    if (mat) {
        cJSON *m = cJSON_AddObjectToObject(e, "material");
        cJSON_AddStringToObject(m, "name", mat);
        cJSON *groups = cJSON_AddArrayToObject(m, "physics");
        static const char *const k_groups[] = {"thermal", "fluid", "mechanical", "acoustic",
                                               "phase_change"};
        const cJSON *md = named(list(doc, "materials"), mat);
        for (size_t g = 0; md && g < sizeof k_groups / sizeof k_groups[0]; ++g) {
            if (cJSON_GetObjectItemCaseSensitive(md, k_groups[g])) {
                cJSON_AddItemToArray(groups, cJSON_CreateString(k_groups[g]));
            }
        }
    }
    const char *frame = sget(obj, "frame");
    if (frame) {
        cJSON_AddStringToObject(cJSON_AddObjectToObject(e, "placement"), "frame", frame);
    }
    cJSON *phys = cJSON_AddArrayToObject(e, "physics");
    const cJSON *r;
    cJSON_ArrayForEach(r, list(doc, "regions")) {
        if (!region_of(r, name)) {
            continue;
        }
        cJSON *pr = cJSON_CreateObject();
        cJSON_AddStringToObject(pr, "region", sget(r, "name") ? sget(r, "name") : "");
        const cJSON *cell = cJSON_GetObjectItemCaseSensitive(r, "cell");
        if (cell) {
            cJSON_AddItemToObject(pr, "cell", cJSON_Duplicate(cell, 1));
        }
        cJSON *mods = cJSON_AddArrayToObject(pr, "modules");
        const cJSON *m;
        cJSON_ArrayForEach(m, list(doc, "physics")) {
            if (is(m, "region", sget(r, "name"))) {
                cJSON *mo = cJSON_CreateObject();
                cJSON_AddStringToObject(mo, "name", sget(m, "name") ? sget(m, "name") : "");
                cJSON_AddStringToObject(mo, "kind", sget(m, "kind") ? sget(m, "kind") : "");
                cJSON_AddItemToArray(mods, mo);
            }
        }
        cJSON_AddItemToArray(phys, pr);
    }
    cJSON *links = cJSON_AddArrayToObject(e, "couplings");
    const cJSON *c;
    cJSON_ArrayForEach(c, list(doc, "couplings")) {
        if (touches(doc, c, name)) {
            cJSON_AddItemToArray(links, cJSON_Duplicate(c, 1));
        }
    }
    return e;
}

/* ------------------------------------------------------------------ operators */

/* Remove the entries of a list for which drop() says so; the count removed. */
static int drop_where(cJSON *doc, const char *key, const char *entity,
                      int (*drop)(const cJSON *doc, const cJSON *it, const char *entity)) {
    cJSON *arr = list(doc, key);
    int removed = 0;
    for (int i = cJSON_GetArraySize(arr) - 1; i >= 0; --i) {
        if (drop(doc, cJSON_GetArrayItem(arr, i), entity)) {
            cJSON_DeleteItemFromArray(arr, i);
            ++removed;
        }
    }
    if (arr && cJSON_GetArraySize(arr) == 0) {
        cJSON_DeleteItemFromObjectCaseSensitive(doc, key);
    }
    return removed;
}

static int drop_region(const cJSON *doc, const cJSON *it, const char *entity) {
    (void)doc;
    return region_of(it, entity);
}

static int drop_module(const cJSON *doc, const cJSON *it, const char *entity) {
    return module_of(doc, it, entity);
}

static int drop_link(const cJSON *doc, const cJSON *it, const char *entity) {
    return touches(doc, it, entity);
}

/* Couplings and outputs first (they need the modules to be found), then modules, then regions. */
static void detach(cJSON *doc, const char *entity, cJSON *result) {
    const int nc = drop_where(doc, "couplings", entity, drop_link);
    const int no = drop_where(doc, "outputs", entity, drop_link);
    const int nm = drop_where(doc, "physics", entity, drop_module);
    const int nr = drop_where(doc, "regions", entity, drop_region);
    cJSON *rm = cJSON_AddObjectToObject(result, "removed");
    cJSON_AddNumberToObject(rm, "regions", nr);
    cJSON_AddNumberToObject(rm, "modules", nm);
    cJSON_AddNumberToObject(rm, "couplings", nc);
    cJSON_AddNumberToObject(rm, "outputs", no);
}

static int need_entity(const cJSON *doc, const cJSON *p, const char **name, char *err, size_t n) {
    *name = sget(p, "entity");
    if (!*name || !named(list(doc, "objects"), *name)) {
        return eerr(err, n, "no object '%s' in the scene", *name ? *name : "");
    }
    return 0;
}

static int exec_attach(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *ent;
    if (need_entity(doc, p, &ent, err, n) != 0) {
        return -1;
    }
    const char *rname = sget(p, "region") ? sget(p, "region") : ent;
    cJSON *regions = list(doc, "regions");
    if (!regions) {
        regions = cJSON_AddArrayToObject(doc, "regions");
    }
    cJSON *region = named(regions, rname);
    const cJSON *cell = cJSON_GetObjectItemCaseSensitive(p, "cell");
    if (region && !region_of(region, ent)) {
        return eerr(err, n, "region '%s' exists and is not attached to '%s'", rname, ent);
    }
    if (!region) {
        if (!cell) {
            return eerr(err, n, "a new region needs a 'cell'");
        }
        region = cJSON_CreateObject();
        cJSON_AddStringToObject(region, "name", rname);
        cJSON_AddStringToObject(region, "entity", ent);
        cJSON_AddItemToArray(regions, region);
    }
    if (cell) {
        cJSON_DeleteItemFromObjectCaseSensitive(region, "cell");
        cJSON_AddItemToObject(region, "cell", cJSON_Duplicate(cell, 1));
    }
    cJSON *phys = list(doc, "physics");
    const cJSON *mods = cJSON_GetObjectItemCaseSensitive(p, "modules");
    if (mods && !cJSON_IsArray(mods)) {
        return eerr(err, n, "modules must be a list of physics entries {name, kind, ...}");
    }
    const cJSON *m;
    cJSON_ArrayForEach(m, mods) {
        const char *mn = sget(m, "name");
        if (!cJSON_IsObject(m) || !mn || !sget(m, "kind")) {
            return eerr(err, n, "each module needs a 'name' and a 'kind'");
        }
        if (named(phys, mn)) {
            return eerr(err, n, "physics '%s' exists (change it with item.update)", mn);
        }
        if (!phys) {
            phys = cJSON_AddArrayToObject(doc, "physics");
        }
        cJSON *mo = cJSON_Duplicate(m, 1);
        cJSON_DeleteItemFromObjectCaseSensitive(mo, "region");
        cJSON_AddStringToObject(mo, "region", rname);
        cJSON_AddItemToArray(phys, mo);
    }
    cJSON_ReplaceItemInObjectCaseSensitive(doc, "schema_version", cJSON_CreateNumber(2));
    cJSON_AddStringToObject(result, "region", rname);
    return 0;
}

static int exec_detach(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *ent;
    if (need_entity(doc, p, &ent, err, n) != 0) {
        return -1;
    }
    detach(doc, ent, result);
    return 0;
}

static int exec_rename(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *ent;
    if (need_entity(doc, p, &ent, err, n) != 0) {
        return -1;
    }
    const char *to = sget(p, "new_name");
    if (!to || !to[0] || named(list(doc, "objects"), to)) {
        return eerr(err, n, "new_name must be a name no other object has");
    }
    char old[128];
    snprintf(old, sizeof old, "%s", ent); /* ent points into the entry renamed below */
    int refs = 0;
    cJSON *r;
    cJSON_ArrayForEach(r, list(doc, "regions")) {
        if (region_of(r, old)) {
            cJSON_ReplaceItemInObjectCaseSensitive(r, "entity", cJSON_CreateString(to));
            ++refs;
        }
    }
    cJSON_ReplaceItemInObjectCaseSensitive(named(list(doc, "objects"), old), "name",
                                           cJSON_CreateString(to));
    cJSON_AddNumberToObject(result, "references", refs);
    return 0;
}

static int exec_remove(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *ent;
    if (need_entity(doc, p, &ent, err, n) != 0) {
        return -1;
    }
    char name[128];
    snprintf(name, sizeof name, "%s", ent);
    detach(doc, name, result);
    cJSON *objs = list(doc, "objects");
    for (int i = 0; i < cJSON_GetArraySize(objs); ++i) {
        if (is(cJSON_GetArrayItem(objs, i), "name", name)) {
            cJSON_DeleteItemFromArray(objs, i);
            break;
        }
    }
    return 0;
}

static const HemOperator k_entity_ops[] = {
    {"entity.physics.attach", "Attach physics",
     "Give an object a physics aspect: a region that follows the object's bounds (created with "
     "'cell' when new) and physics modules on it.",
     "op.entity", NULL, exec_attach},
    {"entity.physics.detach", "Detach physics",
     "Remove an object's physics aspect: its regions, the modules on them and the couplings and "
     "outputs that use those modules.",
     "op.entity", NULL, exec_detach},
    {"entity.rename", "Rename object",
     "Rename an object and every reference to it (regions attached to it).", "op.entity", NULL,
     exec_rename},
    {"entity.remove", "Remove object",
     "Remove an object with all its aspects (physics, couplings, outputs), leaving no dangling "
     "reference.",
     "op.entity", NULL, exec_remove},
};

const HemOperator *hem_entity_operators(int *count) {
    *count = (int)(sizeof k_entity_ops / sizeof k_entity_ops[0]);
    return k_entity_ops;
}
