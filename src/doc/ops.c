/*
 * The built-in operators on scene documents (doc/doc.h). Each changes the document in place; the
 * caller (the MCP tools, scripts, the app) checks the result with the scene loader, stores it and
 * records the step in the scene's history.
 */
#include "doc/doc.h"
#include "doc/feature.h"

#include "acoustics/acoustics_ops.h"
#include "cad/design.h"
#include "cad/sketch_ops.h"
#include "fluid/fluid_ops.h"
#include "heat/heat_ops.h"
#include "particles/particles_ops.h"
#include "struct/struct_ops.h"

#include "schema/options.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int oerr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static const char *pstr(const cJSON *p, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(p, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

/* ------------------------------------------------------------------ scene.patch */

static int exec_patch(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const cJSON *patch = cJSON_GetObjectItemCaseSensitive(p, "patch");
    if (!cJSON_IsObject(patch)) {
        return oerr(err, n, "patch must be an object");
    }
    cJSON *res = hem_json_merge(cJSON_Duplicate(doc, 1), patch);
    while (doc->child) {
        cJSON_Delete(cJSON_DetachItemViaPointer(doc, doc->child));
    }
    while (res->child) {
        cJSON *it = res->child;
        cJSON_DetachItemViaPointer(res, it);
        cJSON_AddItemToObject(doc, it->string, it);
    }
    cJSON_Delete(res);
    (void)result;
    return 0;
}

/* ------------------------------------------------------------------ list entries */

static int find_entry(const cJSON *arr, const cJSON *p, char *err, size_t n) {
    const int count = cJSON_GetArraySize(arr);
    const cJSON *idx = cJSON_GetObjectItemCaseSensitive(p, "index");
    if (cJSON_IsNumber(idx)) {
        if (idx->valuedouble < 0 || idx->valuedouble >= count ||
            idx->valuedouble != floor(idx->valuedouble)) {
            return oerr(err, n, "index %g is outside 0..%d", idx->valuedouble, count - 1);
        }
        return (int)idx->valuedouble;
    }
    const char *name = pstr(p, "name");
    if (!name) {
        return oerr(err, n, "give the entry's name or index");
    }
    for (int i = 0; i < count; ++i) {
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(arr, i), "name");
        if (cJSON_IsString(nm) && strcmp(nm->valuestring, name) == 0) {
            return i;
        }
    }
    return oerr(err, n, "no entry named '%s'", name);
}

static cJSON *list_of(cJSON *doc, const cJSON *p, int create) {
    const char *list = pstr(p, "list");
    cJSON *arr = list ? cJSON_GetObjectItemCaseSensitive(doc, list) : NULL;
    if (!arr && create && list) {
        arr = cJSON_AddArrayToObject(doc, list);
    }
    return cJSON_IsArray(arr) ? arr : NULL;
}

static int exec_add(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(p, "item");
    if (!cJSON_IsObject(item)) {
        return oerr(err, n, "item must be an object in the scene format");
    }
    cJSON *arr = list_of(doc, p, 1);
    if (!arr) {
        return oerr(err, n, "'%s' is not a list", pstr(p, "list") ? pstr(p, "list") : "");
    }
    cJSON_AddNumberToObject(result, "index", cJSON_GetArraySize(arr));
    cJSON_AddItemToArray(arr, cJSON_Duplicate(item, 1));
    return 0;
}

static int exec_update(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const cJSON *patch = cJSON_GetObjectItemCaseSensitive(p, "patch");
    if (!cJSON_IsObject(patch)) {
        return oerr(err, n, "patch must be an object");
    }
    cJSON *arr = list_of(doc, p, 0);
    const int i = arr ? find_entry(arr, p, err, n) : oerr(err, n, "the list is empty");
    if (i < 0) {
        return -1;
    }
    cJSON *cur = cJSON_DetachItemFromArray(arr, i);
    cJSON_InsertItemInArray(arr, i, hem_json_merge(cur, patch));
    cJSON_AddNumberToObject(result, "index", i);
    return 0;
}

static int exec_remove(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *arr = list_of(doc, p, 0);
    const int i = arr ? find_entry(arr, p, err, n) : oerr(err, n, "the list is empty");
    if (i < 0) {
        return -1;
    }
    cJSON_DeleteItemFromArray(arr, i);
    cJSON_AddNumberToObject(result, "removed", i);
    return 0;
}

static int exec_duplicate(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *arr = list_of(doc, p, 0);
    const int i = arr ? find_entry(arr, p, err, n) : oerr(err, n, "the list is empty");
    if (i < 0) {
        return -1;
    }
    cJSON *copy = cJSON_Duplicate(cJSON_GetArrayItem(arr, i), 1);
    const char *want = pstr(p, "new_name");
    char name[64];
    const cJSON *old = cJSON_GetObjectItemCaseSensitive(copy, "name");
    if (want) {
        snprintf(name, sizeof name, "%s", want);
    } else {
        /* "box" -> "box2", "box2" -> "box3", ... until unused */
        char stem[64];
        snprintf(stem, sizeof stem, "%s", cJSON_IsString(old) ? old->valuestring : "item");
        size_t len = strlen(stem);
        while (len > 0 && stem[len - 1] >= '0' && stem[len - 1] <= '9') {
            stem[--len] = '\0';
        }
        for (int k = 2; k < 100000; ++k) {
            snprintf(name, sizeof name, "%.38s%d", stem, k);
            int used = 0;
            for (const cJSON *it = arr->child; it; it = it->next) {
                const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
                used |= cJSON_IsString(nm) && strcmp(nm->valuestring, name) == 0;
            }
            if (!used) {
                break;
            }
        }
    }
    cJSON_DeleteItemFromObjectCaseSensitive(copy, "name");
    cJSON_AddStringToObject(copy, "name", name);
    const cJSON *patch = cJSON_GetObjectItemCaseSensitive(p, "patch");
    if (cJSON_IsObject(patch)) {
        copy = hem_json_merge(copy, patch);
    }
    cJSON_AddNumberToObject(result, "index", cJSON_GetArraySize(arr));
    cJSON_AddItemToArray(arr, copy);
    return 0;
}

/* ------------------------------------------------------------------ properties */

/* A shared option (HEM_OPTF_SHARED) at .../<owner>/<group>/<key>: set `value` (or remove it,
 * value NULL) in every group of the owner whose set has the key, so the groups never disagree.
 * The number of groups that held it before, or -1 with a message. */
static int shared_apply(cJSON *doc, const char *path, const HemOption *o, const cJSON *value,
                        char *err, size_t n) {
    char owner[512];
    snprintf(owner, sizeof owner, "%s", path);
    char *key = strrchr(owner, '/');
    char *group = NULL;
    if (key) {
        *key = 0;
        group = strrchr(owner, '/');
    }
    if (!group) {
        return 0;
    }
    *group = 0;
    cJSON *ow = (cJSON *)hem_doc_get(doc, owner);
    int held = 0;
    cJSON *g;
    cJSON_ArrayForEach(g, ow) {
        if (!cJSON_IsObject(g) || !g->string) {
            continue;
        }
        char gp[640];
        const int len = snprintf(gp, sizeof gp, "%s/%s/%s", owner, g->string, o->key);
        const HemOptionSet *gs = NULL;
        if (len <= 0 || len >= (int)sizeof gp || !hem_doc_option(doc, gp, &gs)) {
            continue;
        }
        held += cJSON_GetObjectItemCaseSensitive(g, o->key) != NULL;
        if (value) {
            if (hem_doc_set(doc, gp, value, err, n) != 0) {
                return -1;
            }
        } else {
            cJSON_DeleteItemFromObjectCaseSensitive(g, o->key);
        }
    }
    return held;
}

static int exec_prop_set(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *path = pstr(p, "path");
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(p, "value");
    if (!path || !value) {
        return oerr(err, n, "property.set needs a path and a value");
    }
    const HemOptionSet *set = NULL;
    const HemOption *o = hem_doc_option(doc, path, &set);
    if (o && hem_option_check_value(o, value, path, err, n) != 0) {
        return -1;
    }
    if (o && (o->flags & HEM_OPTF_READONLY)) {
        return oerr(err, n, "%s is read only", path);
    }
    if (o && o->when) {
        /* the object it would land in: the path without its last segment */
        char parent[512];
        snprintf(parent, sizeof parent, "%s", path);
        char *slash = strrchr(parent, '/');
        if (slash) {
            *slash = 0;
        }
        char why[160];
        if (slash && !hem_option_applies(set, o, hem_doc_get(doc, parent), why, sizeof why)) {
            return oerr(err, n, "%s: %s; set that first", path, why);
        }
    }
    if (o) {
        cJSON_AddStringToObject(result, "option_set", set->id);
    }
    if (o && (o->flags & HEM_OPTF_SHARED) && shared_apply(doc, path, o, value, err, n) < 0) {
        return -1;
    }
    return hem_doc_set(doc, path, value, err, n);
}

static int exec_prop_unset(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    (void)result;
    const char *path = pstr(p, "path");
    if (!path) {
        return oerr(err, n, "property.unset needs a path");
    }
    const HemOptionSet *set = NULL;
    const HemOption *o = hem_doc_option(doc, path, &set);
    if (o && (o->flags & HEM_OPTF_SHARED)) {
        /* removed from one group, removed from all: one step */
        const int held = shared_apply(doc, path, o, NULL, err, n);
        return held < 0 ? -1 : held > 0 ? 0 : oerr(err, n, "path '%s' is not set", path);
    }
    return hem_doc_unset(doc, path, err, n);
}

/* ------------------------------------------------------------------ material physics */

static int exec_physics(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *mat = pstr(p, "material");
    cJSON *arr = cJSON_GetObjectItemCaseSensitive(doc, "materials");
    cJSON *m = NULL;
    int index = -1, i = 0;
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
        if (cJSON_IsString(nm) && mat && strcmp(nm->valuestring, mat) == 0) {
            m = it;
            index = i;
        }
        ++i;
    }
    if (!m) {
        return oerr(err, n,
                    "no material '%s' in the scene (built-in vacuum and pec have no physics "
                    "groups)",
                    mat ? mat : "");
    }
    cJSON_AddNumberToObject(result, "index", index);
    const char *drop = pstr(p, "remove_group");
    if (drop) {
        cJSON_DeleteItemFromObjectCaseSensitive(m, drop);
    }
    const cJSON *set = cJSON_GetObjectItemCaseSensitive(p, "set");
    if (set && !cJSON_IsObject(set)) {
        return oerr(err, n, "set must be an object {group: {key: value}}");
    }
    const cJSON *g;
    cJSON_ArrayForEach(g, set) {
        char id[64];
        snprintf(id, sizeof id, "material.%s", g->string ? g->string : "");
        const HemOptionSet *os = hem_option_set_find(id);
        if (!os || !cJSON_IsObject(g)) {
            return oerr(err, n,
                        "set: '%s' is not a group (thermal, fluid, mechanical, acoustic, "
                        "phase_change) with an object of values",
                        g->string ? g->string : "");
        }
        cJSON *dst = cJSON_GetObjectItemCaseSensitive(m, g->string);
        if (!dst) {
            dst = cJSON_AddObjectToObject(m, g->string);
        }
        const cJSON *kv;
        cJSON_ArrayForEach(kv, g) {
            const HemOption *o = hem_option_find(os, kv->string);
            if (!o) {
                return oerr(err, n, "%s: unknown key '%s' (world_schema id %s lists them)",
                            g->string, kv->string, os->id);
            }
            cJSON_DeleteItemFromObjectCaseSensitive(dst, kv->string);
            if (cJSON_IsNull(kv)) {
                if (o->flags & HEM_OPTF_SHARED) { /* removed from one group, removed from all */
                    cJSON *other;
                    cJSON_ArrayForEach(other, m) {
                        char sid[64];
                        snprintf(sid, sizeof sid, "material.%s",
                                 other->string ? other->string : "");
                        if (cJSON_IsObject(other) &&
                            hem_option_find(hem_option_set_find(sid), kv->string)) {
                            cJSON_DeleteItemFromObjectCaseSensitive(other, kv->string);
                        }
                    }
                }
                continue;
            }
            if (hem_option_check_value(o, kv, g->string, err, n) != 0) {
                return -1;
            }
            cJSON_AddItemToObject(dst, kv->string, cJSON_Duplicate(kv, 1));
            if (o->flags & HEM_OPTF_SHARED) {
                /* one value for the material: every other group that has the key gets it */
                cJSON *other;
                cJSON_ArrayForEach(other, m) {
                    char sid[64];
                    snprintf(sid, sizeof sid, "material.%s", other->string ? other->string : "");
                    if (other != dst && cJSON_IsObject(other) &&
                        hem_option_find(hem_option_set_find(sid), kv->string)) {
                        cJSON_DeleteItemFromObjectCaseSensitive(other, kv->string);
                        cJSON_AddItemToObject(other, kv->string, cJSON_Duplicate(kv, 1));
                    }
                }
            }
        }
    }
    cJSON_ReplaceItemInObjectCaseSensitive(doc, "schema_version", cJSON_CreateNumber(2));
    return 0;
}

/* ------------------------------------------------------------------ project.capability.set */

/* Turn a project capability on or off (doc.h, hem_capabilities_set): one undo step, the same
 * from the app, a template and MCP. Never refused by a capability, so it can always turn one
 * back on. */
static int exec_capability(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *id = pstr(p, "capability");
    const cJSON *on = cJSON_GetObjectItemCaseSensitive(p, "on");
    if (!id) {
        return oerr(err, n, "give the capability (op_list lists them)");
    }
    if (!cJSON_IsBool(on)) {
        return oerr(err, n, "give on: true or false");
    }
    if (hem_capabilities_set(doc, id, cJSON_IsTrue(on), err, n) != 0) {
        return -1;
    }
    HemCapabilitySet set;
    hem_capabilities_get(doc, &set);
    cJSON *list = cJSON_AddArrayToObject(result, "capabilities");
    for (int i = 0; i < hem_capability_count(); ++i) {
        if (hem_capabilities_on(&set, hem_capability_at(i)->id)) {
            cJSON_AddItemToArray(list, cJSON_CreateString(hem_capability_at(i)->id));
        }
    }
    return 0;
}

/* Not now: keep a suggestion's dismissal in the document (its key names the reason). */
static int exec_dismiss(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    (void)result;
    return hem_capabilities_dismiss(doc, pstr(p, "key"), err, n);
}

/* Set the capabilities a project template lists. */
static int exec_template(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    (void)result;
    return hem_project_template_apply(doc, pstr(p, "template"), err, n);
}

/* ------------------------------------------------------------------ registry */

static const HemOperator k_ops[] = {
    {"scene.patch", "Patch scene", "Change top-level parts of the scene with a JSON merge patch.",
     "op.scene.patch", NULL, exec_patch},
    {"item.add", "Add entry", "Append an entry to a list of the scene.", "op.item", NULL, exec_add},
    {"item.update", "Update entry", "Change one list entry, by name or index, with a merge patch.",
     "op.item", NULL, exec_update},
    {"item.remove", "Remove entry", "Remove one list entry, by name or index.", "op.item", NULL,
     exec_remove},
    {"item.duplicate", "Duplicate entry",
     "Copy a list entry under a new name, optionally changed by a merge patch.", "op.item", NULL,
     exec_duplicate},
    {"property.set", "Set property",
     "Set any property by its path; checked against the property's option when it has one.",
     "op.property", NULL, exec_prop_set},
    {"property.unset", "Unset property", "Remove a property (it takes its default).", "op.property",
     NULL, exec_prop_unset},
    {"material.physics", "Material physics",
     "Merge values into a material's property groups, or remove a group.", "op.material.physics",
     NULL, exec_physics},
    {"project.capability.set", "Turn a capability on or off",
     "Turn one of the project's capabilities on or off; what is off leaves no trace in the app, "
     "and nothing is deleted.",
     "op.project.capability", NULL, exec_capability},
    {"project.capability.dismiss", "Not now",
     "Dismiss a suggestion to turn a capability on; it stays dismissed until its reason changes.",
     "op.project.dismiss", NULL, exec_dismiss},
    {"project.template.apply", "Apply a template",
     "Set the project's capabilities to those of a kind of project (antenna, electronics "
     "cooling, flow, structure, room acoustics, particle beam, product design).",
     "op.project.template", NULL, exec_template},
};

/* The registry: the generic operators above, then each domain's table (entities, heat, ...). */
#define N_GENERIC ((int)(sizeof k_ops / sizeof k_ops[0]))

typedef const HemOperator *(*OpTable)(int *count);
static const OpTable k_tables[] = {
    hem_entity_operators, hem_heat_operators,       hem_acoustics_operators, hem_fluid_operators,
    hem_struct_operators, hem_lagrangian_operators, hem_sketch_operators};
#define N_TABLES ((int)(sizeof k_tables / sizeof k_tables[0]))

int hem_operator_count(void) {
    int total = N_GENERIC;
    for (int t = 0; t < N_TABLES; ++t) {
        int n = 0;
        k_tables[t](&n);
        total += n;
    }
    return total;
}

const HemOperator *hem_operator_at(int index) {
    if (index < 0) {
        return NULL;
    }
    if (index < N_GENERIC) {
        return &k_ops[index];
    }
    index -= N_GENERIC;
    for (int t = 0; t < N_TABLES; ++t) {
        int n = 0;
        const HemOperator *ops = k_tables[t](&n);
        if (index < n) {
            return &ops[index];
        }
        index -= n;
    }
    return NULL;
}

const HemOperator *hem_operator_find(const char *name) {
    for (int i = 0; name && i < hem_operator_count(); ++i) {
        const HemOperator *op = hem_operator_at(i);
        if (strcmp(op->name, name) == 0) {
            return op;
        }
    }
    return NULL;
}

int hem_operator_run(const HemOperator *op, cJSON *doc, const cJSON *params, cJSON *result,
                     char *err, size_t n) {
    return hem_operator_run_ctx(op, doc, params, result, NULL, err, n);
}

int hem_operator_run_ctx(const HemOperator *op, cJSON *doc, const cJSON *params, cJSON *result,
                         const HemOpContext *ctx, char *err, size_t n) {
    if (!op || !cJSON_IsObject(doc)) {
        return oerr(err, n, "no operator or document");
    }
    const char *capability = hem_operator_capability(op);
    if (ctx && ctx->capability_on && !ctx->capability_on(capability, ctx->user)) {
        const HemCapability *cap = hem_capability_find(capability);
        const char *title = cap ? cap->title : capability;
        return oerr(err, n, "%s is turned off in this project: turn it on to use %s", title,
                    op->name);
    }
    const cJSON *p = params;
    cJSON *empty = NULL;
    if (!p) {
        empty = cJSON_CreateObject();
        p = empty;
    }
    const int custom = hem_operator_is_feature(op);
    const HemOptionSet *set = custom ? NULL : hem_option_set_find(op->params);
    int rc = set ? hem_option_check(set, p, op->name, err, n) : 0;
    if (rc == 0 && op->poll) {
        rc = op->poll(doc, p, err, n);
    }
    if (rc == 0) {
        /* on a copy: a failure part way leaves the document as it was */
        cJSON *work = cJSON_Duplicate(doc, 1);
        if (!work) {
            rc = oerr(err, n, "out of memory");
        } else if (custom) {
            /* a custom feature (doc/feature.h): its parameters are checked against its own set */
            rc = hem_feature_call(work, op->name, p, result, err, n);
        } else {
            rc = op->exec(work, p, result, err, n);
            /* the document's custom features follow what changed (docs/suite/cad.md, C0.6) */
            if (rc == 0 &&
                cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(work, "features")) > 0) {
                rc = hem_features_regenerate(work, err, n) < 0 ? -1 : 0;
            }
        }
        /* the design comes back solved: what the change touched is solved again
         * (docs/suite/cad.md, "The Sketcher's data") */
        if (rc == 0) {
            rc = hem_design_update(doc, work, NULL, result, err, n);
        }
        if (rc == 0) {
            while (doc->child) {
                cJSON_Delete(cJSON_DetachItemViaPointer(doc, doc->child));
            }
            while (work->child) {
                cJSON *it = work->child;
                cJSON_DetachItemViaPointer(work, it);
                cJSON_AddItemToObject(doc, it->string, it);
            }
        }
        cJSON_Delete(work);
    }
    cJSON_Delete(empty);
    if (rc == 0 && ctx && ctx->used) {
        ctx->used(op->name, ctx->user);
    }
    return rc;
}
