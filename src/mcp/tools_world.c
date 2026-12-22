/*
 * World tools: the option schemas, material physics and the material library, and worlds built
 * from a scene's version 2 world block (step, run, status, fields, field reads, checkpoints).
 * Scene editing of regions, physics, couplings and outputs goes through item_add / item_update
 * / item_remove (tools_scene.c), and world settings through scene_patch.
 */
#include "mcp/internal.h"
#include "platform/activity.h"
#include "project/project.h"

#include "doc/doc.h"
#include "heat/heat.h"
#include "thermo/thermo.h"
#include "world/modules.h"
#include "schema/options.h"
#include "world/transfer.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ schemas */

static int t_world_schema(McpCall *c, const cJSON *args, McpResult *r) {
    (void)c;
    const char *id = mcp_arg_str(args, "id");
    if (id) {
        const HemOptionSet *set = hem_option_set_find(id);
        if (!set) {
            return mcp_fail(r, "no option set '%s' (world_schema without id lists them)", id);
        }
        cJSON_AddItemToObject(r->data, "set", hem_option_set_json(set));
        cJSON_AddItemToObject(r->data, "json_schema", hem_option_set_json_schema(set));
        return 0;
    }
    cJSON *sets = cJSON_AddArrayToObject(r->data, "sets");
    for (int i = 0; i < hem_option_set_count(); ++i) {
        const HemOptionSet *s = hem_option_set_at(i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", s->id);
        cJSON_AddStringToObject(o, "title", s->title);
        cJSON_AddStringToObject(o, "location", s->location);
        cJSON_AddNumberToObject(o, "options", s->count);
        cJSON_AddStringToObject(o, "description", s->description);
        cJSON_AddItemToArray(sets, o);
    }
    cJSON *kinds = cJSON_AddArrayToObject(r->data, "module_kinds");
    for (int i = 0; i < hem_module_kind_count(); ++i) {
        const HemModuleKind *k = hem_module_kind_at(i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "kind", k->kind);
        cJSON_AddBoolToObject(o, "runs_in_world", k->cls != NULL);
        cJSON_AddStringToObject(o, "options", k->option_set);
        cJSON_AddItemToArray(kinds, o);
    }
    return 0;
}

/* ------------------------------------------------------------------ material physics */

static const char *const k_groups[] = {"thermal", "fluid", "mechanical", "acoustic",
                                       "phase_change"};

static const HemOptionSet *group_set(const char *group) {
    char id[64];
    snprintf(id, sizeof id, "material.%s", group ? group : "");
    return hem_option_set_find(id);
}

static cJSON *find_named(cJSON *arr, const char *name) {
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
        if (cJSON_IsString(nm) && strcmp(nm->valuestring, name) == 0) {
            return it;
        }
    }
    return NULL;
}

static int edit_physics(cJSON *doc, const cJSON *args, McpResult *r, cJSON **where) {
    cJSON *res = cJSON_CreateObject();
    char err[1024] = "";
    if (hem_operator_run(hem_operator_find("material.physics"), doc, args, res, err, sizeof err) !=
        0) {
        cJSON_Delete(res);
        return mcp_fail(r, "%s", err);
    }
    const cJSON *idx = cJSON_GetObjectItemCaseSensitive(res, "index");
    *where = cJSON_CreateNumber(cJSON_IsNumber(idx) ? idx->valuedouble : 0);
    cJSON_Delete(res);
    return 0;
}

static int t_material_physics(McpCall *c, const cJSON *args, McpResult *r) {
    const char *mat = mcp_arg_str(args, "material");
    if (!mat) {
        return mcp_fail(r, "give the material's name");
    }
    if (cJSON_GetObjectItemCaseSensitive(args, "set") ||
        cJSON_GetObjectItemCaseSensitive(args, "remove_group")) {
        if (mcp_scene_edit(c, args, r, edit_physics, "materials") != 0) {
            return -1;
        }
    }
    /* read back from the stored scene: groups as stored, and values at a temperature */
    HemScene s;
    char id[64];
    if (mcp_scene_read(c->srv, mcp_arg_str(args, "scene"), &s, id, r) != 0) {
        return -1;
    }
    const HemMaterialPhysics *p = hem_scene_material_physics(&s, mat);
    if (hem_scene_find_material(&s, mat) < 0) {
        hem_scene_free(&s);
        return mcp_fail(r, "no material '%s' in the scene", mat);
    }
    cJSON_AddStringToObject(r->data, "material", mat);
    cJSON *groups = cJSON_AddObjectToObject(r->data, "groups");
    char id2[64];
    char *json = mcp_scene_json(c->srv, id, id2, r);
    cJSON *doc = json ? cJSON_Parse(json) : NULL;
    free(json);
    const cJSON *entry =
        doc ? find_named(cJSON_GetObjectItemCaseSensitive(doc, "materials"), mat) : NULL;
    for (size_t i = 0; entry && i < sizeof k_groups / sizeof k_groups[0]; ++i) {
        const cJSON *g = cJSON_GetObjectItemCaseSensitive(entry, k_groups[i]);
        if (g) {
            cJSON_AddItemToObject(groups, k_groups[i], cJSON_Duplicate(g, 1));
        }
    }
    cJSON_Delete(doc);
    double T = 0.0;
    const int has_t = mcp_arg_num(args, "temperature", &T, r);
    if (has_t < 0) {
        hem_scene_free(&s);
        return -1;
    }
    if (has_t && p) {
        cJSON *at = cJSON_AddObjectToObject(r->data, "at_temperature");
        cJSON_AddNumberToObject(at, "T", T);
        for (size_t i = 0; i < sizeof k_groups / sizeof k_groups[0]; ++i) {
            const HemOptionSet *os = group_set(k_groups[i]);
            for (int k = 0; os && k < os->count; ++k) {
                const HemOption *o = &os->options[k];
                if (o->type == HEM_OPT_PROPERTY) {
                    const HemProperty *pr = (const HemProperty *)((const char *)p + o->offset);
                    if (pr->n > 0 && !cJSON_GetObjectItemCaseSensitive(at, o->key)) {
                        cJSON_AddNumberToObject(at, o->key, hem_property_eval(pr, T));
                    }
                }
            }
        }
    }
    hem_scene_free(&s);
    return 0;
}

/* ------------------------------------------------------------------ material library */

/* Check a material entry by loading it in a tiny version 2 scene. */
static int check_material(const cJSON *entry, McpResult *r) {
    cJSON *doc = cJSON_Parse("{\"schema_version\":2,\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
                             "\"time\":{\"steps\":1}}");
    if (!doc) {
        return mcp_fail(r, "out of memory");
    }
    cJSON_AddItemToArray(cJSON_AddArrayToObject(doc, "materials"), cJSON_Duplicate(entry, 1));
    char *text = cJSON_PrintUnformatted(doc);
    cJSON_Delete(doc);
    HemScene s;
    char err[1024] = "";
    const int rc = text ? hem_scene_parse_json(text, &s, err, sizeof err) : -1;
    free(text);
    if (rc != 0) {
        return mcp_fail(r, "material: %s", err[0] ? err : "out of memory");
    }
    hem_scene_free(&s);
    return 0;
}

static int builtin_index(const char *name) {
    for (int i = 0; name && i < hem_material_library_count(); ++i) {
        if (strcmp(hem_material_library_name(i), name) == 0) {
            return i;
        }
    }
    return -1;
}

static int edit_use(cJSON *doc, const cJSON *args, McpResult *r, cJSON **where) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(args, "_item");
    cJSON *arr = cJSON_GetObjectItemCaseSensitive(doc, "materials");
    if (!arr) {
        arr = cJSON_AddArrayToObject(doc, "materials");
    }
    const cJSON *nm = cJSON_GetObjectItemCaseSensitive(item, "name");
    if (cJSON_IsString(nm) && find_named(arr, nm->valuestring)) {
        return mcp_fail(r, "the scene already has a material '%s' (give another 'as')",
                        nm->valuestring);
    }
    *where = cJSON_CreateNumber(cJSON_GetArraySize(arr));
    cJSON_AddItemToArray(arr, cJSON_Duplicate(item, 1));
    cJSON_ReplaceItemInObjectCaseSensitive(doc, "schema_version",
                                           cJSON_CreateNumber(HEM_SCENE_SCHEMA_WORLD));
    return 0;
}

static int t_material_library(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    const char *action = mcp_arg_str(args, "action");
    const char *name = mcp_arg_str(args, "name");
    if (!action || strcmp(action, "list") == 0) {
        cJSON *arr = cJSON_AddArrayToObject(r->data, "materials");
        for (int i = 0; i < hem_material_library_count(); ++i) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", hem_material_library_name(i));
            cJSON_AddBoolToObject(o, "builtin", 1);
            cJSON_AddItemToArray(arr, o);
        }
        hem_mutex_lock(&srv->lock);
        const cJSON *it;
        cJSON_ArrayForEach(it, srv->library) {
            cJSON *o = cJSON_CreateObject();
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
            cJSON_AddStringToObject(o, "name", cJSON_IsString(nm) ? nm->valuestring : "");
            cJSON_AddBoolToObject(o, "builtin", 0);
            cJSON_AddItemToArray(arr, o);
        }
        hem_mutex_unlock(&srv->lock);
        return 0;
    }
    if (strcmp(action, "get") == 0 || strcmp(action, "use") == 0) {
        if (!name) {
            return mcp_fail(r, "give the library material's name");
        }
        cJSON *entry = NULL;
        if (builtin_index(name) >= 0) {
            HemMaterial em;
            HemMaterialPhysics ph;
            char err[256];
            if (hem_material_library_get(name, &em, &ph, err, sizeof err) != 0) {
                return mcp_fail(r, "%s", err);
            }
            /* the values as a scene material: build it through the scene writer */
            HemScene s;
            hem_scene_init(&s);
            s.domain_max[0] = s.domain_max[1] = s.domain_max[2] = 1.0;
            s.cell[0] = s.cell[1] = s.cell[2] = 0.5;
            s.steps = 1;
            hem_scene_add_material(&s, &em);
            hem_scene_set_material_physics(&s, &ph);
            char *text = hem_scene_to_json(&s);
            hem_scene_free(&s);
            cJSON *doc = text ? cJSON_Parse(text) : NULL;
            free(text);
            entry =
                doc ? cJSON_Duplicate(
                          cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, "materials"), 0),
                          1)
                    : NULL;
            cJSON_Delete(doc);
            if (entry) {
                cJSON_AddStringToObject(r->data, "sources",
                                        "data/materials/library.json in the HEM sources names the "
                                        "source of every value");
            }
        } else {
            hem_mutex_lock(&srv->lock);
            const cJSON *e = find_named(srv->library, name);
            entry = e ? cJSON_Duplicate(e, 1) : NULL;
            hem_mutex_unlock(&srv->lock);
        }
        if (!entry) {
            return mcp_fail(r, "no library material '%s'", name);
        }
        if (strcmp(action, "get") == 0) {
            cJSON_AddItemToObject(r->data, "material", entry);
            cJSON_AddBoolToObject(r->data, "builtin", builtin_index(name) >= 0);
            return 0;
        }
        const char *as = mcp_arg_str(args, "as");
        cJSON_DeleteItemFromObjectCaseSensitive(entry, "name");
        cJSON_AddStringToObject(entry, "name", as ? as : name);
        cJSON *a = cJSON_Duplicate(args, 1);
        cJSON_AddItemToObject(a, "_item", entry);
        const int rc = mcp_scene_edit(c, a, r, edit_use, "materials");
        cJSON_Delete(a);
        return rc;
    }
    if (strcmp(action, "put") == 0) {
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(args, "material");
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(m, "name");
        if (!cJSON_IsObject(m) || !cJSON_IsString(nm) || !nm->valuestring[0]) {
            return mcp_fail(r, "material must be an object with a 'name', in the scene format");
        }
        if (builtin_index(nm->valuestring) >= 0) {
            return mcp_fail(r, "'%s' is a built-in material: put it under another name",
                            nm->valuestring);
        }
        if (cJSON_GetObjectItemCaseSensitive(m, "library")) {
            return mcp_fail(r, "a library material cannot refer to another ('library' key)");
        }
        if (check_material(m, r) != 0) {
            return -1;
        }
        hem_mutex_lock(&srv->lock);
        if (!srv->library) {
            srv->library = cJSON_CreateArray();
        }
        cJSON *old = find_named(srv->library, nm->valuestring);
        int rc = 0;
        if (old) {
            cJSON_ReplaceItemViaPointer(srv->library, old, cJSON_Duplicate(m, 1));
        } else if (cJSON_GetArraySize(srv->library) >= srv->limits.max_library) {
            rc = -1;
        } else {
            cJSON_AddItemToArray(srv->library, cJSON_Duplicate(m, 1));
        }
        hem_mutex_unlock(&srv->lock);
        if (rc) {
            return mcp_fail(r, "the session library holds at most %d materials",
                            srv->limits.max_library);
        }
        cJSON_AddStringToObject(r->data, "stored", nm->valuestring);
        cJSON_AddBoolToObject(r->data, "replaced", old != NULL);
        return 0;
    }
    if (strcmp(action, "remove") == 0) {
        if (builtin_index(name) >= 0) {
            return mcp_fail(r, "built-in materials cannot be removed");
        }
        hem_mutex_lock(&srv->lock);
        cJSON *e = name ? find_named(srv->library, name) : NULL;
        if (e) {
            cJSON_Delete(cJSON_DetachItemViaPointer(srv->library, e));
        }
        hem_mutex_unlock(&srv->lock);
        if (!e) {
            return mcp_fail(r, "no session library material '%s'", name ? name : "");
        }
        cJSON_AddStringToObject(r->data, "removed", name);
        return 0;
    }
    if (strcmp(action, "save") == 0) {
        char path[MCP_PATH_MAX];
        if (mcp_out_path(srv, mcp_arg_str(args, "path"), "materials.json", path, sizeof path, r) !=
            0) {
            return -1;
        }
        cJSON *doc = cJSON_CreateObject();
        cJSON_AddStringToObject(doc, "format", "hem-material-library");
        cJSON_AddNumberToObject(doc, "version", 1);
        hem_mutex_lock(&srv->lock);
        cJSON_AddItemToObject(doc, "materials",
                              srv->library ? cJSON_Duplicate(srv->library, 1)
                                           : cJSON_CreateArray());
        hem_mutex_unlock(&srv->lock);
        char *text = cJSON_Print(doc);
        cJSON_Delete(doc);
        FILE *f = text ? fopen(path, "wb") : NULL;
        const int ok = f && fputs(text, f) >= 0;
        if (f && fclose(f) != 0) {
            free(text);
            return mcp_fail(r, "writing %s failed", path);
        }
        free(text);
        if (!ok) {
            return mcp_fail(r, "cannot write %s", path);
        }
        cJSON_AddStringToObject(r->data, "path", path);
        mcp_add_file_link(r, path, "application/json", "session material library");
        return 0;
    }
    if (strcmp(action, "load") == 0) {
        char path[MCP_PATH_MAX];
        const char *p = mcp_arg_str(args, "path");
        if (!p || mcp_path(srv, p, path, sizeof path, r) != 0) {
            return p ? -1 : mcp_fail(r, "give the library file's path");
        }
        size_t size = 0;
        char *text = mcp_read_file(path, &size, srv->limits.max_file);
        cJSON *doc = text ? cJSON_Parse(text) : NULL;
        free(text);
        const cJSON *mats = cJSON_GetObjectItemCaseSensitive(doc, "materials");
        if (!cJSON_IsArray(mats) || cJSON_GetArraySize(mats) > srv->limits.max_library) {
            cJSON_Delete(doc);
            return mcp_fail(r, "%s is not a material library of at most %d materials", path,
                            srv->limits.max_library);
        }
        const cJSON *m;
        cJSON_ArrayForEach(m, mats) {
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive(m, "name");
            if (!cJSON_IsString(nm) || builtin_index(nm->valuestring) >= 0 ||
                cJSON_GetObjectItemCaseSensitive(m, "library") || check_material(m, r) != 0) {
                cJSON_Delete(doc);
                return r->is_error ? -1
                                   : mcp_fail(r, "library entries need a name that is not a "
                                                 "built-in material, and no 'library' key");
            }
        }
        hem_mutex_lock(&srv->lock);
        cJSON_Delete(srv->library);
        srv->library = cJSON_Duplicate(mats, 1);
        hem_mutex_unlock(&srv->lock);
        cJSON_AddNumberToObject(r->data, "loaded", cJSON_GetArraySize(mats));
        cJSON_Delete(doc);
        return 0;
    }
    return mcp_fail(r, "action must be list, get, put, remove, use, save or load");
}

/* ------------------------------------------------------------------ worlds */

typedef struct McpWorld {
    int id;
    char scene_id[64];
    char *scene_json; /* the scene it was built from (a project of it saves this one) */
    HemWorld *w;
    double window, end_time, stored0;
    HemMutex lock;
    int users;   /* calls holding it (srv->lock) */
    int closing; /* removed from the list (srv->lock) */
} McpWorld;

static void world_free(McpWorld *mw) {
    hem_world_destroy(mw->w);
    free(mw->scene_json);
    hem_mutex_destroy(&mw->lock);
    free(mw);
}

void mcp_worlds_free(McpServer *srv) {
    for (int i = 0; i < srv->n_worlds; ++i) {
        world_free(srv->worlds[i]);
    }
    free(srv->worlds);
    srv->worlds = NULL;
    srv->n_worlds = 0;
    cJSON_Delete(srv->library);
    srv->library = NULL;
}

static McpWorld *world_acquire(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    double id = 0.0;
    if (mcp_arg_num(args, "world", &id, r) < 0) {
        return NULL;
    }
    hem_mutex_lock(&srv->lock);
    McpWorld *mw = NULL;
    for (int i = 0; i < srv->n_worlds; ++i) {
        if (id <= 0.0 ? (!mw || srv->worlds[i]->id > mw->id) : srv->worlds[i]->id == (int)id) {
            mw = srv->worlds[i];
        }
    }
    if (mw) {
        ++mw->users;
    }
    hem_mutex_unlock(&srv->lock);
    if (!mw) {
        if (id > 0.0) {
            mcp_fail(r, "no world %g (world_list shows them)", id);
        } else {
            mcp_fail(r, "no world yet: build one with world_open");
        }
        return NULL;
    }
    hem_mutex_lock(&mw->lock);
    return mw;
}

static void world_release(McpServer *srv, McpWorld *mw) {
    hem_mutex_unlock(&mw->lock);
    hem_mutex_lock(&srv->lock);
    const int last = --mw->users == 0 && mw->closing;
    hem_mutex_unlock(&srv->lock);
    if (last) {
        world_free(mw);
    }
}

HemWorld *mcp_world_lock(McpCall *c, const cJSON *args, McpResult *r, void **handle) {
    McpWorld *mw = world_acquire(c, args, r);
    *handle = mw;
    return mw ? mw->w : NULL;
}

void mcp_world_unlock(McpServer *srv, void *handle) {
    if (handle) {
        world_release(srv, (McpWorld *)handle);
    }
}

int mcp_world_id(const void *handle) {
    return handle ? ((const McpWorld *)handle)->id : 0;
}

const char *mcp_world_scene(const void *handle) {
    return handle ? ((const McpWorld *)handle)->scene_id : NULL;
}

static double total_stored(HemWorld *w) {
    double s = 0.0;
    for (int m = 0; m < HEM_WORLD_MAX_MODULES; ++m) {
        HemModuleStats st;
        if (hem_world_module_stats(w, m, &st) != 0) {
            break;
        }
        s += st.energy_stored;
    }
    return s;
}

static void add_fields(cJSON *arr, HemWorld *w, int with_stats) {
    for (int f = 0; f < hem_world_field_count(w); ++f) {
        HemFieldInfo fi;
        hem_world_field_info(w, f, &fi);
        static const char *const locs[4] = {"cell", "node", "edge", "face"};
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", fi.name);
        cJSON_AddStringToObject(o, "unit", fi.unit);
        cJSON_AddStringToObject(o, "quantity", hem_world_field_quantity(w, f));
        cJSON_AddStringToObject(o, "location", locs[fi.location & 3]);
        cJSON_AddNumberToObject(o, "components", fi.components);
        const HemGridSpec *g = hem_world_region_grid(w, fi.region);
        cJSON_AddNumberToObject(o, "region", fi.region);
        if (g) {
            cJSON_AddItemToObject(
                o, "cells",
                cJSON_CreateIntArray((const int[]){(int)g->n[0], (int)g->n[1], (int)g->n[2]}, 3));
        }
        cJSON_AddBoolToObject(o, "provided", fi.provided);
        cJSON_AddNumberToObject(o, "values", (double)fi.values);
        if (with_stats) {
            const float *d = hem_world_field_data(w, f);
            double lo = INFINITY, hi = -INFINITY, sum = 0.0;
            for (size_t i = 0; d && i < fi.values; ++i) {
                lo = fmin(lo, d[i]);
                hi = fmax(hi, d[i]);
                sum += d[i];
            }
            if (fi.values) { /* in SI */
                const double k = hem_world_field_si_factor(w, f);
                cJSON_AddNumberToObject(o, "min", lo * k);
                cJSON_AddNumberToObject(o, "max", hi * k);
                cJSON_AddNumberToObject(o, "mean", sum / (double)fi.values * k);
            }
        }
        cJSON_AddItemToArray(arr, o);
    }
}

/* Build a world from scene `scene_id` and open it (world_open); *out the new world, held by
 * the server's list. */
static int world_open_scene(McpCall *c, const char *scene_id, McpResult *r, McpWorld **out);

static int t_world_open(McpCall *c, const cJSON *args, McpResult *r) {
    McpWorld *mw = NULL;
    return world_open_scene(c, mcp_arg_str(args, "scene"), r, &mw);
}

static int world_open_scene(McpCall *c, const char *scene_id, McpResult *r, McpWorld **out) {
    McpServer *srv = c->srv;
    HemScene s;
    char sid[64];
    *out = NULL;
    if (mcp_scene_read(srv, scene_id, &s, sid, r) != 0) {
        return -1;
    }
    /* files a module reads (recordings) are taken from the server's folder, like every path */
    if (mcp_acoustics_files(srv, &s, r) != 0) {
        hem_scene_free(&s);
        return -1;
    }
    char err[1024] = "";
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    const double window = s.world ? s.world->window : 0.0;
    const double end_time = s.world ? s.world->end_time : 0.0;
    char *scene_json = hem_scene_to_json(&s);
    hem_scene_free(&s);
    if (!w) {
        free(scene_json);
        return mcp_fail(r, "%s", err);
    }
    McpWorld *mw = (McpWorld *)calloc(1, sizeof *mw);
    if (!mw) {
        free(scene_json);
        hem_world_destroy(w);
        return mcp_fail(r, "out of memory");
    }
    mw->w = w;
    mw->scene_json = scene_json;
    mw->window = window;
    mw->end_time = end_time;
    mw->stored0 = total_stored(w);
    snprintf(mw->scene_id, sizeof mw->scene_id, "%s", sid);
    hem_mutex_init(&mw->lock);
    hem_mutex_lock(&srv->lock);
    int rc = 0;
    if (srv->n_worlds >= srv->limits.max_worlds) {
        rc = -1;
    } else {
        McpWorld **a =
            (McpWorld **)realloc(srv->worlds, (size_t)(srv->n_worlds + 1) * sizeof *srv->worlds);
        if (!a) {
            rc = -2;
        } else {
            srv->worlds = a;
            mw->id = ++srv->next_world;
            srv->worlds[srv->n_worlds++] = mw;
        }
    }
    hem_mutex_unlock(&srv->lock);
    if (rc) {
        world_free(mw);
        return rc == -1 ? mcp_fail(r, "at most %d worlds at once: close one with world_close",
                                   srv->limits.max_worlds)
                        : mcp_fail(r, "out of memory");
    }
    cJSON_AddNumberToObject(r->data, "world", mw->id);
    cJSON_AddStringToObject(r->data, "scene", sid);
    cJSON_AddNumberToObject(r->data, "window", window);
    cJSON_AddNumberToObject(r->data, "end_time", end_time);
    add_fields(cJSON_AddArrayToObject(r->data, "fields"), w, 0);
    *out = mw;
    /* mw is owned by srv->worlds now (world_close / mcp_worlds_free release it) */
    // cppcheck-suppress memleak
    return 0;
}

/* ------------------------------------------------------------------ projects */

int mcp_world_save_state(McpCall *c, const cJSON *args, HemFileWriter *w, cJSON *info,
                         char **scene_json, double *time, double *end_time, McpResult *r) {
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    char err[1024] = "";
    int rc = mw->scene_json ? 0 : -1;
    if (rc == 0 && w) {
        rc = hem_project_put_world(w, info, mw->w, err, sizeof err);
    }
    if (scene_json) {
        const size_t n = mw->scene_json ? strlen(mw->scene_json) + 1 : 1;
        *scene_json = (char *)malloc(n);
        if (*scene_json) {
            memcpy(*scene_json, mw->scene_json ? mw->scene_json : "", n);
        }
    }
    *time = hem_world_time(mw->w);
    *end_time = mw->end_time;
    world_release(c->srv, mw);
    return rc == 0 ? 0 : mcp_fail(r, "%s", err[0] ? err : "out of memory");
}

int mcp_world_resume(McpCall *c, const char *scene_id, HemFile *f, const cJSON *info,
                     McpResult *r) {
    McpWorld *mw = NULL;
    cJSON *inner = cJSON_CreateObject(); /* world_open's answer, kept apart */
    McpResult r2 = *r;
    r2.data = inner;
    const int made = inner != NULL;
    if (!made || world_open_scene(c, scene_id, &r2, &mw) != 0) {
        cJSON_Delete(inner);
        return mcp_fail(r, "%s", made ? r2.error : "out of memory");
    }
    cJSON_Delete(inner);
    char err[1024] = "";
    hem_mutex_lock(&mw->lock);
    const int got = hem_project_get_world(f, info, mw->w, err, sizeof err);
    const double t = hem_world_time(mw->w);
    hem_mutex_unlock(&mw->lock);
    if (got != 0) {
        return mcp_fail(r, "the world cannot resume: %s",
                        got == 1 ? "the project holds no world run" : err);
    }
    cJSON_AddNumberToObject(r->data, "world", mw->id);
    cJSON_AddNumberToObject(r->data, "world_time", t);
    return 0;
}

static int window_of(const McpWorld *mw, const cJSON *args, double *dt, McpResult *r) {
    *dt = mw->window;
    if (mcp_arg_num(args, "dt", dt, r) < 0) {
        return -1;
    }
    if (!(*dt > 0.0) || !isfinite(*dt)) {
        return mcp_fail(r, "give the window length 'dt' in seconds (the scene's world.window is "
                           "not set)");
    }
    return 0;
}

static void status_into(cJSON *o, McpWorld *mw) {
    HemWorld *w = mw->w;
    cJSON_AddNumberToObject(o, "world", mw->id);
    cJSON_AddNumberToObject(o, "time", hem_world_time(w));
    cJSON *mods = cJSON_AddArrayToObject(o, "modules");
    double stored = 0, in = 0, out = 0, lost = 0;
    for (int m = 0; m < HEM_WORLD_MAX_MODULES; ++m) {
        HemModuleStats st;
        if (hem_world_module_stats(w, m, &st) != 0) {
            break;
        }
        cJSON *j = cJSON_CreateObject();
        cJSON_AddNumberToObject(j, "index", m);
        cJSON_AddNumberToObject(j, "energy_stored", st.energy_stored);
        cJSON_AddNumberToObject(j, "energy_in", st.energy_in);
        cJSON_AddNumberToObject(j, "energy_out", st.energy_out);
        cJSON_AddNumberToObject(j, "energy_lost", st.energy_lost);
        HemModuleEnergy me;
        if (hem_world_module_energy(w, m, &me) == 0) {
            cJSON_AddStringToObject(j, "name", hem_world_module_name(w, m));
            cJSON_AddNumberToObject(j, "stored_change", me.stored_change);
            cJSON_AddNumberToObject(j, "received_from_couplings", me.received);
            cJSON_AddNumberToObject(j, "sent_to_couplings", me.sent);
            cJSON_AddNumberToObject(j, "taken_by_couplings", me.taken);
        }
        cJSON_AddNumberToObject(j, "steps", (double)st.steps);
        cJSON_AddItemToArray(mods, j);
        stored += st.energy_stored;
        in += st.energy_in;
        out += st.energy_out;
        lost += st.energy_lost;
    }
    cJSON *cps = cJSON_AddArrayToObject(o, "couplings");
    double sent = 0, received = 0;
    for (int k = 0; k < HEM_WORLD_MAX_COUPLES; ++k) {
        HemCouplingStats cs;
        if (hem_world_coupling_stats(w, k, &cs) != 0) {
            break;
        }
        cJSON *j = cJSON_CreateObject();
        cJSON_AddNumberToObject(j, "index", k);
        cJSON_AddNumberToObject(j, "energy_sent", cs.energy_sent);
        cJSON_AddNumberToObject(j, "energy_received", cs.energy_received);
        cJSON_AddNumberToObject(j, "exchanges", (double)cs.exchanges);
        cJSON_AddNumberToObject(j, "iterations", (double)cs.iterations);
        cJSON_AddNumberToObject(j, "last_change", cs.last_change);
        HemCouplingEnergy ce;
        if (hem_world_coupling_energy(w, k, &ce) == 0) {
            cJSON_AddStringToObject(j, "from", ce.from);
            cJSON_AddStringToObject(j, "to", ce.to);
            cJSON_AddStringToObject(j, "quantity", ce.quantity);
            cJSON_AddStringToObject(j, "carries",
                                    ce.carries_energy ? "energy"
                                    : ce.environment  ? "environment"
                                                      : "state");
            cJSON_AddNumberToObject(j, "energy_uncovered", ce.uncovered);
            cJSON_AddNumberToObject(j, "energy_pending", ce.pending);
            cJSON_AddNumberToObject(j, "energy_startup", ce.startup);
        }
        cJSON_AddItemToArray(cps, j);
        sent += cs.energy_sent;
        received += cs.energy_received;
    }
    cJSON *e = cJSON_AddObjectToObject(o, "energy");
    cJSON_AddNumberToObject(e, "stored", stored);
    cJSON_AddNumberToObject(e, "stored_at_open", mw->stored0);
    cJSON_AddNumberToObject(e, "emitted", out);
    cJSON_AddNumberToObject(e, "received", in);
    cJSON_AddNumberToObject(e, "lost", lost);
    cJSON_AddNumberToObject(e, "coupling_sent", sent);
    cJSON_AddNumberToObject(e, "coupling_received", received);
    /* what the modules took in either stayed or was lost */
    cJSON_AddNumberToObject(e, "balance", in - lost - (stored - mw->stored0));
    HemWorldEnergy we;
    if (hem_world_energy(w, &we) == 0) {
        /* emitted but carried by no coupling, or delivered but not taken in */
        cJSON_AddNumberToObject(e, "unaccounted", we.unaccounted);
        cJSON_AddNumberToObject(e, "coupling_uncovered", we.uncovered);
        cJSON_AddNumberToObject(e, "coupling_pending", we.pending);
        cJSON_AddNumberToObject(e, "energy_couplings", we.energy_couplings);
    }
}

cJSON *mcp_world_resource(McpServer *srv, int id) {
    hem_mutex_lock(&srv->lock);
    McpWorld *mw = NULL;
    for (int i = 0; i < srv->n_worlds; ++i) {
        if (srv->worlds[i]->id == id) {
            mw = srv->worlds[i];
            ++mw->users;
        }
    }
    hem_mutex_unlock(&srv->lock);
    if (!mw) {
        return NULL;
    }
    hem_mutex_lock(&mw->lock);
    cJSON *o = cJSON_CreateObject();
    status_into(o, mw);
    world_release(srv, mw);
    return o;
}

/* Subscribers of hem://world/{id} learn that it moved on. */
static void world_changed(McpServer *srv, int id) {
    char uri[64];
    snprintf(uri, sizeof uri, "hem://world/%d", id);
    mcp_notify_updated(srv, uri);
}

static int t_world_step(McpCall *c, const cJSON *args, McpResult *r) {
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    double dt = 0.0, nw = 1.0;
    int rc = window_of(mw, args, &dt, r);
    if (rc == 0 && mcp_arg_num(args, "windows", &nw, r) < 0) {
        rc = -1;
    }
    if (rc == 0 && (!(nw >= 1.0) || nw > (double)c->srv->limits.max_windows || nw != floor(nw))) {
        rc = mcp_fail(r, "windows must be a whole number 1 .. %lld", c->srv->limits.max_windows);
    }
    long done = 0;
    hem_activity_begin(); /* no App Nap or idle sleep while the world runs */
    for (long i = 0; rc == 0 && i < (long)nw; ++i) {
        if (c->cancelled) {
            rc = mcp_fail(r, "cancelled after %ld windows", done);
            break;
        }
        if (hem_world_step(mw->w, dt) != 0) {
            rc = mcp_fail(r, "%s", hem_world_error(mw->w));
            break;
        }
        ++done;
    }
    hem_activity_end();
    if (rc == 0) {
        cJSON_AddNumberToObject(r->data, "windows", (double)done);
        status_into(r->data, mw);
    }
    const int wid = mw->id;
    world_release(c->srv, mw);
    if (rc == 0) {
        world_changed(c->srv, wid);
    }
    return rc;
}

static int t_world_run(McpCall *c, const cJSON *args, McpResult *r) {
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    double dt = 0.0, until = mw->end_time;
    int rc = window_of(mw, args, &dt, r);
    if (rc == 0 && mcp_arg_num(args, "until", &until, r) < 0) {
        rc = -1;
    }
    const double t0 = hem_world_time(mw->w);
    if (rc == 0 && (!(until > t0) || !isfinite(until))) {
        rc = mcp_fail(r,
                      "'until' (default: the scene's world.end_time) must be later than the "
                      "world's time %g s",
                      t0);
    }
    double windows = rc == 0 ? ceil((until - t0) / dt - 1e-9) : 0.0;
    if (rc == 0 && windows > (double)c->srv->limits.max_windows) {
        rc = mcp_fail(r, "that is %.3g windows; at most %lld per call (use a longer dt)", windows,
                      c->srv->limits.max_windows);
    }
    const long n = (long)windows;
    long last_report = -1;
    hem_activity_begin(); /* no App Nap or idle sleep while the world runs */
    for (long i = 0; rc == 0 && i < n; ++i) {
        if (c->cancelled) {
            rc = mcp_fail(r, "cancelled at t = %g s", hem_world_time(mw->w));
            break;
        }
        const double step = i + 1 == n ? until - hem_world_time(mw->w) : dt;
        if (hem_world_step(mw->w, step > 0.0 ? step : dt) != 0) {
            rc = mcp_fail(r, "%s", hem_world_error(mw->w));
            break;
        }
        const long pct = (i + 1) * 100 / n;
        if (pct != last_report) {
            mcp_progress(c, (double)(i + 1), (double)n, "running the world");
            last_report = pct;
        }
    }
    hem_activity_end();
    if (rc == 0) {
        cJSON_AddNumberToObject(r->data, "windows", (double)n);
        status_into(r->data, mw);
    }
    const int wid = mw->id;
    world_release(c->srv, mw);
    if (rc == 0) {
        world_changed(c->srv, wid);
    }
    return rc;
}

static int t_world_status(McpCall *c, const cJSON *args, McpResult *r) {
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    status_into(r->data, mw);
    cJSON_AddStringToObject(r->data, "scene", mw->scene_id);
    world_release(c->srv, mw);
    return 0;
}

static int t_world_fields(McpCall *c, const cJSON *args, McpResult *r) {
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    add_fields(cJSON_AddArrayToObject(r->data, "fields"), mw->w, 1);
    world_release(c->srv, mw);
    return 0;
}

static int t_world_field_read(McpCall *c, const cJSON *args, McpResult *r) {
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    HemWorld *w = mw->w;
    const char *name = mcp_arg_str(args, "field");
    const int f = hem_world_find_field(w, name);
    int rc = 0;
    HemFieldInfo fi;
    memset(&fi, 0, sizeof fi);
    if (f < 0 || hem_world_field_info(w, f, &fi) != 0) {
        rc = mcp_fail(r, "no field '%s' (world_fields lists them)", name ? name : "");
    }
    double comp = 0.0, maxv = 0.0, limit = (double)c->srv->limits.page_size;
    double at[3];
    int has_at = 0, has_max = 0;
    long long cursor = 0;
    if (rc == 0 &&
        (mcp_arg_num(args, "component", &comp, r) < 0 ||
         (has_max = mcp_arg_num(args, "max_values", &maxv, r)) < 0 ||
         mcp_arg_num(args, "limit", &limit, r) < 0 || mcp_cursor(args, "cursor", &cursor, r) != 0 ||
         (has_at = mcp_arg_vec3(args, "at", at, r)) < 0)) {
        rc = -1;
    }
    if (rc == 0 && (comp < 0 || comp >= fi.components || comp != floor(comp))) {
        rc = mcp_fail(r, "component must be 0 .. %d", fi.components - 1);
    }
    if (rc == 0) {
        const HemGridSpec *g = hem_world_region_grid(w, fi.region);
        const int ci = (int)comp;
        const int cs = fi.location >= HEM_LOC_EDGE ? ci : 0;
        size_t off = 0;
        for (int k = 0; k < ci; ++k) {
            const HemSamples sk = hem_samples(g, fi.location, fi.location >= HEM_LOC_EDGE ? k : 0);
            off += hem_samples_total(&sk);
        }
        const HemSamples sm = hem_samples(g, fi.location, cs);
        const float *d = hem_world_field_data(w, f) + off;
        /* values come back in SI whatever units the module works in */
        const double si_factor = hem_world_field_si_factor(w, f);
        cJSON_AddNumberToObject(r->data, "module_unit_factor", si_factor);
        const size_t n = hem_samples_total(&sm);
        cJSON_AddStringToObject(r->data, "field", fi.name);
        cJSON_AddStringToObject(r->data, "unit", fi.unit);
        cJSON_AddNumberToObject(r->data, "time", hem_world_time(w));
        cJSON_AddItemToObject(
            r->data, "samples",
            cJSON_CreateIntArray(
                (const int[]){(int)sm.count[0], (int)sm.count[1], (int)sm.count[2]}, 3));
        if (has_at) {
            size_t idx[3];
            for (int a = 0; a < 3; ++a) {
                double q = floor((at[a] - sm.origin[a]) / sm.cell[a] - sm.off[a] + 0.5);
                q = q < 0 ? 0 : (q > (double)(sm.count[a] - 1) ? (double)(sm.count[a] - 1) : q);
                idx[a] = (size_t)q;
            }
            const size_t q = idx[0] + sm.count[0] * (idx[1] + sm.count[1] * idx[2]);
            cJSON_AddNumberToObject(r->data, "value", d[q] * si_factor);
            double pos[3];
            for (int a = 0; a < 3; ++a) {
                pos[a] = sm.origin[a] + ((double)idx[a] + sm.off[a]) * sm.cell[a];
            }
            cJSON_AddItemToObject(r->data, "sample_position", cJSON_CreateDoubleArray(pos, 3));
        } else if (has_max) {
            /* an overview: every n-th value, at most max_values of them */
            const double page = (double)c->srv->limits.page_size;
            maxv = maxv < 1.0 ? 1.0 : (maxv > page ? page : maxv);
            float *si = si_factor != 1.0 ? (float *)malloc((n ? n : 1) * sizeof(float)) : NULL;
            for (size_t i = 0; si && i < n; ++i) {
                si[i] = (float)(d[i] * si_factor);
            }
            const size_t stride =
                mcp_add_series(r->data, "values", si ? si : d, n, 1, (size_t)maxv);
            free(si);
            cJSON_AddNumberToObject(r->data, "stride", (double)stride);
            cJSON_AddStringToObject(r->data, "order", "x fastest, then y, then z");
        } else {
            /* every value, a page at a time: nothing is left out */
            const double page = (double)c->srv->limits.page_size;
            limit = limit < 1.0 ? 1.0 : (limit > page ? page : limit);
            const long long total = (long long)n;
            const long long from = cursor < total ? cursor : total;
            long long to = from + (long long)limit;
            to = to < total ? to : total;
            cJSON *vals = cJSON_AddArrayToObject(r->data, "values");
            for (long long i = from; i < to; ++i) {
                cJSON_AddItemToArray(vals, cJSON_CreateNumber((double)d[i] * si_factor));
            }
            cJSON_AddNumberToObject(r->data, "offset", (double)from);
            cJSON_AddNumberToObject(r->data, "total", (double)total);
            mcp_next_cursor(r->data, "next_cursor", to, total);
            cJSON_AddStringToObject(r->data, "order", "x fastest, then y, then z");
        }
    }
    world_release(c->srv, mw);
    return rc;
}

static int frame_arg(HemWorld *w, const cJSON *args, const char *key, McpResult *r) {
    const char *name = mcp_arg_str(args, key);
    if (!name || !name[0]) {
        return 0;
    }
    const int f = hem_world_find_frame(w, name);
    if (f < 0) {
        mcp_fail(r, "no frame '%s' (world_frames lists them)", name);
    }
    return f;
}

static int t_world_frames(McpCall *c, const cJSON *args, McpResult *r) {
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    HemWorld *w = mw->w;
    static const char *const kinds[4] = {"fixed", "rotating", "moving", "enu"};
    cJSON *arr = cJSON_AddArrayToObject(r->data, "frames");
    for (int i = 0; i < hem_world_frame_count(w); ++i) {
        HemFrameDef d;
        hem_world_frame_info(w, i, &d);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", d.name);
        HemFrameDef p;
        cJSON_AddStringToObject(o, "parent",
                                i > 0 && hem_world_frame_info(w, d.parent, &p) == 0 ? p.name : "");
        cJSON_AddStringToObject(o, "kind", kinds[d.kind & 3]);
        cJSON_AddItemToArray(arr, o);
    }
    int rc = 0;
    double t = hem_world_time(w), v[3];
    const int from = frame_arg(w, args, "from", r), to = frame_arg(w, args, "to", r);
    if (from < 0 || to < 0 || mcp_arg_num(args, "time", &t, r) < 0) {
        rc = -1;
    }
    for (int k = 0; rc == 0 && k < 2; ++k) {
        const char *key = k ? "vector" : "point";
        const int has = mcp_arg_vec3(args, key, v, r);
        if (has < 0) {
            rc = -1;
        } else if (has) {
            double out[3];
            if ((k ? hem_world_frame_vector(w, from, to, t, v, out)
                   : hem_world_frame_point(w, from, to, t, v, out)) != 0) {
                rc = mcp_fail(r, "frame transform failed");
            } else {
                cJSON_AddItemToObject(r->data, key, cJSON_CreateDoubleArray(out, 3));
            }
        }
    }
    if (rc == 0) {
        cJSON_AddNumberToObject(r->data, "time", t);
    }
    world_release(c->srv, mw);
    return rc;
}

static int t_world_environment(McpCall *c, const cJSON *args, McpResult *r) {
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    HemWorld *w = mw->w;
    static const char *const qs[] = {"gravity",     "magnetic_field", "pressure",
                                     "temperature", "density",        "irradiance"};
    double t = hem_world_time(w), p[3] = {0, 0, 0};
    const int frame = frame_arg(w, args, "frame", r);
    int rc = frame < 0 || mcp_arg_num(args, "time", &t, r) < 0 || mcp_arg_vec3(args, "at", p, r) < 0
                 ? -1
                 : 0;
    if (rc == 0) {
        const HemEnvironment *e = hem_world_environment(w);
        cJSON_AddBoolToObject(r->data, "set", e != NULL);
        cJSON *vals = cJSON_AddObjectToObject(r->data, "values");
        for (size_t i = 0; i < sizeof qs / sizeof qs[0]; ++i) {
            double out[3];
            const int nc = hem_world_environment_at(w, qs[i], frame, t, p, out);
            if (nc == 3) {
                cJSON_AddItemToObject(vals, qs[i], cJSON_CreateDoubleArray(out, 3));
            } else if (nc == 1) {
                cJSON_AddNumberToObject(vals, qs[i], out[0]);
            }
        }
        if (e && e->n_species) {
            cJSON *comp = cJSON_AddObjectToObject(r->data, "composition");
            for (int k = 0; k < e->n_species; ++k) {
                cJSON_AddNumberToObject(comp, e->species[k], e->fraction[k]);
            }
        }
        cJSON_AddNumberToObject(r->data, "time", t);
    }
    world_release(c->srv, mw);
    return rc;
}

static int t_world_checkpoint(McpCall *c, const cJSON *args, McpResult *r) {
    const char *action = mcp_arg_str(args, "action");
    const char *p = mcp_arg_str(args, "path");
    if (!action || (strcmp(action, "save") != 0 && strcmp(action, "load") != 0)) {
        return mcp_fail(r, "action must be save or load");
    }
    const int save = strcmp(action, "save") == 0;
    char path[MCP_PATH_MAX];
    if (save ? mcp_out_path(c->srv, p, "world.hwc", path, sizeof path, r) != 0
             : (!p ? mcp_fail(r, "give the checkpoint's path")
                   : mcp_path(c->srv, p, path, sizeof path, r)) != 0) {
        return -1;
    }
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    const int rc = save ? hem_world_save(mw->w, path) : hem_world_load(mw->w, path);
    if (rc != 0) {
        mcp_fail(r, "%s", hem_world_error(mw->w));
    } else {
        cJSON_AddStringToObject(r->data, "path", path);
        cJSON_AddNumberToObject(r->data, "time", hem_world_time(mw->w));
        if (save) {
            mcp_add_file_link(r, path, "application/octet-stream", "world checkpoint");
        }
    }
    world_release(c->srv, mw);
    return rc == 0 ? 0 : -1;
}

static int t_world_list(McpCall *c, const cJSON *args, McpResult *r) {
    (void)args;
    McpServer *srv = c->srv;
    cJSON *arr = cJSON_AddArrayToObject(r->data, "worlds");
    hem_mutex_lock(&srv->lock);
    for (int i = 0; i < srv->n_worlds; ++i) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "world", srv->worlds[i]->id);
        cJSON_AddStringToObject(o, "scene", srv->worlds[i]->scene_id);
        cJSON_AddItemToArray(arr, o);
    }
    hem_mutex_unlock(&srv->lock);
    return 0;
}

static int t_world_close(McpCall *c, const cJSON *args, McpResult *r) {
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    McpServer *srv = c->srv;
    hem_mutex_lock(&srv->lock);
    for (int i = 0; i < srv->n_worlds; ++i) {
        if (srv->worlds[i] == mw) {
            srv->worlds[i] = srv->worlds[--srv->n_worlds];
            break;
        }
    }
    mw->closing = 1;
    hem_mutex_unlock(&srv->lock);
    cJSON_AddNumberToObject(r->data, "closed", mw->id);
    world_release(srv, mw); /* frees it when no other call holds it */
    return 0;
}

/* ------------------------------------------------------------------ heat */

static int t_heat_setup(McpCall *c, const cJSON *args, McpResult *r) {
    cJSON *params = cJSON_Duplicate(args, 1);
    cJSON_DeleteItemFromObjectCaseSensitive(params, "scene");
    cJSON *calls = cJSON_CreateArray();
    cJSON *one = cJSON_CreateObject();
    cJSON_AddStringToObject(one, "op", "heat.setup");
    cJSON_AddItemToObject(one, "params", params);
    cJSON_AddItemToArray(calls, one);
    const int rc = mcp_run_ops(c, mcp_arg_str(args, "scene"), calls, "heat physics", r);
    cJSON_Delete(calls);
    return rc;
}

/* The heat modules of a world, or the one named by args.module. */
static int heat_modules(HemWorld *w, const cJSON *args, int *idx, int max, McpResult *r) {
    const char *want = mcp_arg_str(args, "module");
    int n = 0;
    for (int m = 0; m < HEM_WORLD_MAX_MODULES && n < max; ++m) {
        const char *name = NULL;
        if (heat_world_module(w, m, &name) && (!want || strcmp(want, name) == 0)) {
            idx[n++] = m;
        }
    }
    if (n == 0) {
        return want ? mcp_fail(r, "no heat module '%s' in this world", want)
                    : mcp_fail(r, "this world has no heat module (heat_setup adds one)");
    }
    return n;
}

static int t_heat_report(McpCall *c, const cJSON *args, McpResult *r) {
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    int idx[HEM_WORLD_MAX_MODULES];
    const int n = heat_modules(mw->w, args, idx, HEM_WORLD_MAX_MODULES, r);
    cJSON_AddNumberToObject(r->data, "world", mw->id);
    cJSON_AddNumberToObject(r->data, "time", hem_world_time(mw->w));
    cJSON *arr = n > 0 ? cJSON_AddArrayToObject(r->data, "modules") : NULL;
    for (int i = 0; i < n; ++i) {
        const char *name = NULL;
        void *st = heat_world_module(mw->w, idx[i], &name);
        HeatReport rep;
        if (heat_module_report(st, &rep) != 0) {
            continue;
        }
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", name);
        cJSON_AddStringToObject(o, "device", rep.on_gpu ? "gpu" : "cpu");
        cJSON_AddNumberToObject(o, "cells", rep.active);
        cJSON_AddNumberToObject(o, "steps", (double)rep.steps);
        cJSON *t = cJSON_AddObjectToObject(o, "temperature");
        cJSON_AddNumberToObject(t, "min", rep.t_min);
        cJSON_AddNumberToObject(t, "max", rep.t_max);
        cJSON_AddNumberToObject(t, "mean", rep.t_mean);
        cJSON *p = cJSON_AddObjectToObject(o, "power");
        cJSON_AddNumberToObject(p, "sources", rep.power_source);
        cJSON_AddNumberToObject(p, "boundary_in", rep.power_boundary);
        cJSON_AddNumberToObject(p, "net", rep.power_source + rep.power_boundary);
        cJSON *e = cJSON_AddObjectToObject(o, "energy");
        cJSON_AddNumberToObject(e, "stored", rep.energy_stored);
        cJSON_AddNumberToObject(e, "sources", rep.energy_source);
        cJSON_AddNumberToObject(e, "boundary_in", rep.energy_boundary);
        cJSON_AddNumberToObject(e, "balance",
                                rep.energy_source + rep.energy_boundary - rep.energy_stored);
        cJSON *s = cJSON_AddObjectToObject(o, "last_step");
        cJSON_AddNumberToObject(s, "solver_iterations", rep.last.iterations);
        cJSON_AddNumberToObject(s, "relative_residual", rep.last.rel_residual);
        cJSON_AddNumberToObject(s, "newton_iterations", rep.last.newton);
        cJSON_AddNumberToObject(s, "explicit_substeps", rep.last.substeps);
        cJSON_AddBoolToObject(s, "converged", rep.last.converged);
        if (isfinite(rep.stable_dt)) {
            cJSON_AddNumberToObject(o, "explicit_stable_dt", rep.stable_dt);
        }
        if (isfinite(rep.liquid_fraction)) {
            cJSON_AddNumberToObject(o, "liquid_fraction", rep.liquid_fraction);
        }
        cJSON_AddItemToArray(arr, o);
    }
    world_release(c->srv, mw);
    return n > 0 ? 0 : -1;
}

static int t_heat_probe(McpCall *c, const cJSON *args, McpResult *r) {
    McpWorld *mw = world_acquire(c, args, r);
    if (!mw) {
        return -1;
    }
    int idx[1];
    int rc = heat_modules(mw->w, args, idx, 1, r) > 0 ? 0 : -1;
    const cJSON *pts = cJSON_GetObjectItemCaseSensitive(args, "points");
    double at[3];
    const int has_at = rc == 0 ? mcp_arg_vec3(args, "at", at, r) : 0;
    long long cursor = 0;
    double limit = (double)c->srv->limits.page_size;
    if (rc == 0 && (has_at < 0 || mcp_cursor(args, "cursor", &cursor, r) != 0 ||
                    mcp_arg_num(args, "limit", &limit, r) < 0)) {
        rc = -1;
    }
    if (rc == 0 && !has_at && !cJSON_IsArray(pts)) {
        rc = mcp_fail(r, "give 'at' [x, y, z] or 'points' [[x, y, z], ...] in m");
    }
    if (rc == 0) {
        const char *name = NULL;
        void *st = heat_world_module(mw->w, idx[0], &name);
        cJSON_AddStringToObject(r->data, "module", name);
        cJSON_AddNumberToObject(r->data, "time", hem_world_time(mw->w));
        cJSON_AddStringToObject(r->data, "unit", "K");
        cJSON *vals = cJSON_AddArrayToObject(r->data, "values");
        if (has_at) {
            const double t = heat_module_probe(st, at);
            cJSON_AddItemToArray(vals, isfinite(t) ? cJSON_CreateNumber(t) : cJSON_CreateNull());
        } else {
            const double page = (double)c->srv->limits.page_size;
            limit = limit < 1.0 ? 1.0 : (limit > page ? page : limit);
            const long long total = cJSON_GetArraySize(pts);
            const long long from = cursor < total ? cursor : total;
            long long to = from + (long long)limit;
            to = to < total ? to : total;
            for (long long i = from; i < to && rc == 0; ++i) {
                const cJSON *pt = cJSON_GetArrayItem(pts, (int)i);
                double p[3] = {0.0, 0.0, 0.0};
                for (int a = 0; a < 3; ++a) {
                    const cJSON *v = cJSON_GetArrayItem(pt, a);
                    if (!cJSON_IsNumber(v) || cJSON_GetArraySize(pt) != 3) {
                        rc = mcp_fail(r, "points[%lld] must be [x, y, z] numbers", i);
                        break;
                    }
                    p[a] = v->valuedouble;
                }
                if (rc == 0) {
                    const double t = heat_module_probe(st, p);
                    cJSON_AddItemToArray(vals,
                                         isfinite(t) ? cJSON_CreateNumber(t) : cJSON_CreateNull());
                }
            }
            cJSON_AddNumberToObject(r->data, "offset", (double)from);
            cJSON_AddNumberToObject(r->data, "total", (double)total);
            mcp_next_cursor(r->data, "next_cursor", to, total);
        }
    }
    world_release(c->srv, mw);
    return rc;
}

/* ------------------------------------------------------------------ thermodynamics */

static void state_into(cJSON *o, const HemThermoState *s) {
    static const char *const phases[] = {"gas", "liquid", "supercritical", "saturated"};
    cJSON_AddNumberToObject(o, "temperature", s->T);
    cJSON_AddNumberToObject(o, "pressure", s->p);
    cJSON_AddNumberToObject(o, "density", s->rho);
    cJSON_AddNumberToObject(o, "specific_volume", s->v);
    cJSON_AddNumberToObject(o, "enthalpy", s->h);
    cJSON_AddNumberToObject(o, "internal_energy", s->u);
    cJSON_AddNumberToObject(o, "entropy", s->s);
    cJSON_AddNumberToObject(o, "cp", s->cp);
    cJSON_AddNumberToObject(o, "cv", s->cv);
    if (isfinite(s->w)) {
        cJSON_AddNumberToObject(o, "speed_of_sound", s->w);
    }
    cJSON_AddNumberToObject(o, "compressibility", s->z);
    cJSON_AddStringToObject(o, "phase", phases[s->phase & 3]);
}

static int t_thermo_state(McpCall *c, const cJSON *args, McpResult *r) {
    (void)c;
    const char *name = mcp_arg_str(args, "fluid");
    const char *eos = mcp_arg_str(args, "eos");
    HemFluid f;
    if (hem_fluid_preset(name ? name : "custom", eos ? eos : "", &f) != 0) {
        if (name && strcmp(name, "custom") != 0) {
            return mcp_fail(r,
                            "no fluid '%s' with equation of state '%s' (fluids: air, nitrogen, "
                            "oxygen, argon, carbon_dioxide, methane, hydrogen, helium, "
                            "water_vapour (ideal_gas, peng_robinson), water (IAPWS-IF97), "
                            "water_liquid (incompressible), or custom)",
                            name, eos ? eos : "");
        }
        /* a custom fluid from its parameters */
        memset(&f, 0, sizeof f);
        f.t_ref = 298.15;
        f.p_ref = 101325.0;
        const char *k = eos ? eos : "ideal_gas";
        f.kind = strcmp(k, "peng_robinson") == 0    ? HEM_EOS_KIND_PENG_ROBINSON
                 : strcmp(k, "incompressible") == 0 ? HEM_EOS_KIND_INCOMPRESSIBLE
                                                    : HEM_EOS_KIND_IDEAL_GAS;
        if (mcp_arg_num(args, "molar_mass", &f.molar_mass, r) < 0 ||
            mcp_arg_num(args, "gamma", &f.gamma, r) < 0 || mcp_arg_num(args, "tc", &f.tc, r) < 0 ||
            mcp_arg_num(args, "pc", &f.pc, r) < 0 ||
            mcp_arg_num(args, "acentric", &f.omega, r) < 0 ||
            mcp_arg_num(args, "density", &f.density, r) < 0 ||
            mcp_arg_num(args, "cp", &f.cp, r) < 0) {
            return -1;
        }
    }
    double T = 0.0, p = 101325.0;
    if (mcp_arg_num(args, "temperature", &T, r) < 0 || mcp_arg_num(args, "pressure", &p, r) < 0) {
        return -1;
    }
    HemThermoState s;
    char err[512] = "";
    if (hem_thermo_tp(&f, T, p, &s, err, sizeof err) != 0) {
        return mcp_fail(r, "%s", err);
    }
    cJSON_AddStringToObject(r->data, "fluid", name ? name : "custom");
    state_into(r->data, &s);
    if (f.kind == HEM_EOS_KIND_WATER) {
        const double ps = hem_water_psat(T), ts = hem_water_tsat(p);
        if (isfinite(ps)) {
            cJSON_AddNumberToObject(r->data, "saturation_pressure", ps);
        }
        if (isfinite(ts)) {
            cJSON_AddNumberToObject(r->data, "saturation_temperature", ts);
        }
    }
    cJSON_AddStringToObject(r->data, "units",
                            "K, Pa, kg/m^3, m^3/kg, J/kg, J/(kg K), m/s; h and s are 0 at "
                            "298.15 K and 1 atm (water: IAPWS-IF97's reference)");
    return 0;
}

static int t_psychrometrics(McpCall *c, const cJSON *args, McpResult *r) {
    (void)c;
    double T = 0.0, p = 101325.0, rh = -1.0, w = -1.0, dew = -1.0;
    if (mcp_arg_num(args, "temperature", &T, r) < 0 || mcp_arg_num(args, "pressure", &p, r) < 0 ||
        mcp_arg_num(args, "relative_humidity", &rh, r) < 0 ||
        mcp_arg_num(args, "humidity_ratio", &w, r) < 0 ||
        mcp_arg_num(args, "dew_point", &dew, r) < 0) {
        return -1;
    }
    HemMoistAir m;
    char err[512] = "";
    if (hem_moist_air(T, p, rh, w, dew, &m, err, sizeof err) != 0) {
        return mcp_fail(r, "%s", err);
    }
    cJSON_AddNumberToObject(r->data, "temperature", m.T);
    cJSON_AddNumberToObject(r->data, "pressure", m.p);
    cJSON_AddNumberToObject(r->data, "relative_humidity", m.rh);
    cJSON_AddNumberToObject(r->data, "humidity_ratio", m.humidity_ratio);
    cJSON_AddNumberToObject(r->data, "vapour_pressure", m.pv);
    cJSON_AddNumberToObject(r->data, "saturation_pressure", m.pws);
    cJSON_AddNumberToObject(r->data, "dew_point", m.dew_point);
    cJSON_AddNumberToObject(r->data, "wet_bulb", m.wet_bulb);
    cJSON_AddNumberToObject(r->data, "enthalpy", m.enthalpy);
    cJSON_AddNumberToObject(r->data, "density", m.density);
    cJSON_AddNumberToObject(r->data, "specific_volume", m.specific_volume);
    cJSON_AddStringToObject(r->data, "units",
                            "K, Pa, kg water per kg dry air, J per kg dry air, kg/m^3, m^3 per "
                            "kg dry air");
    return 0;
}

/* ------------------------------------------------------------------ table */

#define SCENE_P "'scene':{'type':'string','description':'Scene id (default: the most recent)'}"
#define WORLD_P "'world':{'type':'integer','description':'World id (default: the most recent)'}"

const McpTool mcp_tools_world[] = {
    {"world_schema", "World option schemas",
     "The declarative schema of every setting of the world model: material physics groups "
     "(material.thermal, .fluid, .mechanical, .acoustic, .phase_change), world, region, "
     "physics, coupling, output, and each module kind's options (module.<kind>): key, type, "
     "unit, range, default and meaning. Without id: the list of sets and module kinds.",
     "{'type':'object','properties':{'id':{'type':'string','description':'Option set id'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_world_schema},
    {"material_physics", "Material physics",
     "Read or change a scene material's non-electromagnetic properties. set: {group: {key: "
     "value}} merges values (a number, {value}, or a table {T:[K...], value:[...]}; null "
     "removes "
     "a key), checked against the option schema; remove_group drops a group; temperature "
     "returns every property evaluated there.",
     "{'type':'object','properties':{" SCENE_P ",'material':{'type':'string'},"
     "'set':{'type':'object'},'remove_group':{'type':'string','enum':['thermal','fluid',"
     "'mechanical','acoustic','phase_change']},'temperature':{'type':'number','description':"
     "'K'}},'required':['material']}",
     MCP_DESTRUCTIVE, t_material_physics},
    {"material_library", "Material library",
     "The built-in material library (every value with its source; read only) and a session "
     "library of your own. action list | get {name} | put {material} (add or replace a session "
     "material, in the scene format) | remove {name} | use {name, as} (copy into a scene's "
     "materials) | save {path} | load {path}.",
     "{'type':'object','properties':{" SCENE_P ",'action':{'type':'string','enum':['list','get',"
     "'put','remove','use','save','load']},'name':{'type':'string'},'as':{'type':'string'},"
     "'material':{'type':'object'},'path':{'type':'string'}},'required':['action']}",
     MCP_FILES, t_material_library},
    {"world_open", "Open world",
     "Build a world from a scene's version 2 world block (regions, physics, couplings) and set "
     "it "
     "up. Returns the world id and its field registry.",
     "{'type':'object','properties':{" SCENE_P "}}", 0, t_world_open},
    {"world_list", "List worlds", "The open worlds and the scenes they were built from.",
     "{'type':'object','properties':{}}", MCP_READ_ONLY | MCP_IDEMPOTENT, t_world_list},
    {"world_step", "Step world",
     "Advance a world by a number of synchronisation windows of dt seconds (default: the "
     "scene's "
     "world.window). Returns the status with the energy budget.",
     "{'type':'object','properties':{" WORLD_P ",'windows':{'type':'integer','minimum':1},"
     "'dt':{'type':'number','description':'Window length, s'}}}",
     0, t_world_step},
    {"world_run", "Run world",
     "Advance a world until a time (default: the scene's world.end_time), with progress and "
     "cancellation.",
     "{'type':'object','properties':{" WORLD_P ",'until':{'type':'number','description':'s'},"
     "'dt':{'type':'number','description':'Window length, s'}}}",
     0, t_world_run},
    {"world_status", "World status",
     "Time, every module's energy (stored, its change since the world was set up, received, "
     "emitted, lost, and the part of each that came from or went to couplings) and steps; every "
     "coupling (environment fills too) with what it carries (energy, a state or an environment "
     "quantity, and its catalogue quantity), its energy sent, received and not covered by the "
     "destination, and Picard iterations; and the balance, with the energy no coupling "
     "accounts for (unaccounted).",
     "{'type':'object','properties':{" WORLD_P "}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_world_status},
    {"world_fields", "World fields",
     "The field registry: every field's name, unit, catalogue quantity (field_catalogue), "
     "location, components, region and grid, whether a module publishes or needs it, and its "
     "minimum, maximum and mean.",
     "{'type':'object','properties':{" WORLD_P "}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_world_fields},
    {"world_field_read", "Read world field",
     "Values of one component of a field in SI: the value at the sample nearest a point (at), "
     "every value a page at a time (follow next_cursor), or an overview of every n-th value "
     "(max_values). x fastest.",
     "{'type':'object','properties':{" WORLD_P ",'field':{'type':'string','description':"
     "'module.field'},'component':{'type':'integer','minimum':0},'at':{'description':"
     "'[x,y,z] in m'},'max_values':{'type':'integer','minimum':1,'description':'An overview: "
     "every "
     "n-th "
     "value'},'cursor':{'type':'string','description':'next_cursor of the last page'},"
     "'limit':{'type':'integer','minimum':1,'description':'Values per page (default and most: "
     "the page_size limit)'}},'required':['field']}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_world_field_read},
    {"world_checkpoint", "World checkpoint",
     "Save the whole state of a world to a file, or load one saved from a world built the same "
     "way (refused, and nothing changed, if it does not match).",
     "{'type':'object','properties':{" WORLD_P ",'action':{'type':'string','enum':['save',"
     "'load']},'path':{'type':'string'}},'required':['action']}",
     MCP_FILES | MCP_DESTRUCTIVE, t_world_checkpoint},
    {"world_frames", "World frames",
     "The world's reference frames (name, parent, kind), and a point and / or vector carried "
     "from one frame to another at a time (default: the world's time).",
     "{'type':'object','properties':{" WORLD_P ",'from':{'type':'string','description':"
     "'Frame name (default: root)'},'to':{'type':'string'},'point':{'description':'[x,y,z] m'},"
     "'vector':{'description':'[x,y,z]'},'time':{'type':'number','description':'s'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_world_frames},
    {"world_environment", "World environment",
     "Gravity, magnetic field, pressure, temperature, density and irradiance of the world's "
     "environment at a point of a frame and a time, as the modules see them.",
     "{'type':'object','properties':{" WORLD_P ",'at':{'description':'[x,y,z] m'},'frame':{"
     "'type':'string'},'time':{'type':'number','description':'s'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_world_environment},
    {"world_close", "Close world", "Forget a world (its state is lost unless saved).",
     "{'type':'object','properties':{" WORLD_P "}}", MCP_DESTRUCTIVE, t_world_close},
    {"heat_setup", "Set up heat physics",
     "Give an object (its region follows its bounds; 'cell' when new) or an existing region "
     "a heat module in one undoable step: options (module.heat: scheme, initial_temperature, "
     "background, boundaries [{where, type, temperature, flux, h, ambient, emissivity, "
     "radiation_temperature}], sources [{entity|material, power|power_density}], contacts "
     "[{a, b, resistance}], anisotropy [{material, factors}], device, tolerances; null removes "
     "one), and with source_from a coupling of another module's power density (e.g. "
     "em.loss_density) into it. world_schema id module.heat has every key with units and "
     "ranges; world_open then runs it.",
     "{'type':'object','properties':{" SCENE_P ",'entity':{'type':'string','description':"
     "'Object to heat'},'region':{'type':'string','description':'Existing region (or the "
     "object region name)'},'name':{'type':'string','description':'Module name (default "
     "heat)'},'cell':{'description':'Cell size, m (number or [x,y,z])'},'options':{'type':"
     "'object','description':'module.heat options'},'source_from':{'type':'string',"
     "'description':'module.field (W/m^3)'},'coupling':{'type':'string','enum':['direct',"
     "'time_averaged','picard']}}}",
     MCP_DESTRUCTIVE, t_heat_setup},
    {"heat_report", "Heat report",
     "For each heat module of a world (or the one named): device, cells, temperature min / "
     "max / mean, source and boundary power now, the energy budget (stored relative to the "
     "initial temperature, from sources, in through the boundaries, and the balance), the "
     "last step's solver iterations, residual, Newton iterations and explicit sub-steps, and "
     "the explicit stability limit.",
     "{'type':'object','properties':{" WORLD_P ",'module':{'type':'string'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_heat_report},
    {"heat_probe", "Heat probes",
     "Temperatures (K) of a heat module at points of its region: one point (at), or any number "
     "of points a page at a time (points, follow next_cursor). Points outside the region or in "
     "cells that take no part give null.",
     "{'type':'object','properties':{" WORLD_P ",'module':{'type':'string'},'at':{"
     "'description':'[x,y,z] m'},'points':{'type':'array','items':{'type':'array'},"
     "'description':'[[x,y,z], ...] m'},'cursor':{'type':'string'},'limit':{'type':"
     "'integer','minimum':1}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_heat_probe},
    {"thermo_state", "Thermodynamic state",
     "Properties of a fluid at a temperature and pressure: density, specific volume, enthalpy, "
     "internal energy, entropy, cp, cv, speed of sound, compressibility and phase. fluid: air, "
     "nitrogen, oxygen, argon, carbon_dioxide, methane, hydrogen, helium, water_vapour (eos "
     "ideal_gas or peng_robinson), water (IAPWS-IF97 liquid and vapour, with saturation "
     "values), water_liquid (incompressible), or custom (give molar_mass, gamma, and tc, pc, "
     "acentric for peng_robinson, or density and cp for incompressible). SI units.",
     "{'type':'object','properties':{'fluid':{'type':'string'},'eos':{'type':'string','enum':"
     "['','ideal_gas','peng_robinson','incompressible','iapws_if97']},'temperature':{'type':"
     "'number','description':'K'},'pressure':{'type':'number','description':'Pa (default 1 "
     "atm)'},'molar_mass':{'type':'number','description':'kg/mol'},'gamma':{'type':'number'},"
     "'tc':{'type':'number','description':'K'},'pc':{'type':'number','description':'Pa'},"
     "'acentric':{'type':'number'},'density':{'type':'number','description':'kg/m^3'},'cp':{"
     "'type':'number','description':'J/(kg K)'}},'required':['temperature']}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_thermo_state},
    {"psychrometrics", "Moist air",
     "Moist air from the dry-bulb temperature, total pressure and one of relative humidity "
     "(0-1), humidity ratio (kg/kg dry air) or dew point (K): relative humidity, humidity "
     "ratio, vapour and saturation pressures, dew (frost) point, thermodynamic wet bulb, "
     "enthalpy, density and specific volume (ASHRAE; saturation over water from IAPWS-IF97, "
     "over ice from IAPWS 2011).",
     "{'type':'object','properties':{'temperature':{'type':'number','description':'K'},"
     "'pressure':{'type':'number','description':'Pa (default 1 atm)'},'relative_humidity':{"
     "'type':'number','minimum':0,'maximum':1},'humidity_ratio':{'type':'number','minimum':0},"
     "'dew_point':{'type':'number','description':'K'}},'required':['temperature']}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_psychrometrics},
};

const int mcp_tools_world_count = (int)(sizeof mcp_tools_world / sizeof mcp_tools_world[0]);
