/*
 * Scene tools: open, create, inspect, edit, check and save scenes. Every edit goes through the
 * scene JSON format and its loader, so the agent can use every feature of the format and gets
 * the loader's error messages; the stored scene is the normalised JSON the writer produces.
 */
#include "mcp/internal.h"
#include "project/project.h"

#include "doc/doc.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "scene/checks.h"
#include "scene/mesh_gate.h"

/* ------------------------------------------------------------------ store */

static McpScene *find_scene(McpServer *srv, const char *id) {
    if (!id || !id[0]) {
        return srv->n_scenes ? &srv->scenes[srv->n_scenes - 1] : NULL;
    }
    for (int i = 0; i < srv->n_scenes; ++i) {
        if (strcmp(srv->scenes[i].id, id) == 0) {
            return &srv->scenes[i];
        }
    }
    return NULL;
}

static int is_host(McpServer *srv, const char *id) {
    return srv->has_host && ((!id || !id[0]) || strcmp(id, srv->host.id) == 0);
}

int mcp_scene_is_host(McpServer *srv, const char *id) {
    return is_host(srv, id);
}

void mcp_scene_free(McpScene *sc) {
    free(sc->json);
    sc->json = NULL;
    free(sc->project_settings);
    sc->project_settings = NULL;
    free(sc->project_layout);
    sc->project_layout = NULL;
    hem_doc_history_free(sc->hist);
    sc->hist = NULL;
}

char *mcp_scene_json(McpServer *srv, const char *id, char resolved[64], McpResult *r) {
    if (is_host(srv, id)) {
        char path[MCP_PATH_MAX];
        char *json = srv->host.get_json(srv->host.user, path, sizeof path);
        if (!json) {
            mcp_fail(r, "the app has no scene open");
            return NULL;
        }
        snprintf(resolved, 64, "%s", srv->host.id);
        return json;
    }
    hem_mutex_lock(&srv->lock);
    McpScene *s = find_scene(srv, id);
    char *json = NULL;
    if (s) {
        const size_t n = strlen(s->json) + 1;
        json = (char *)malloc(n);
        if (json) {
            memcpy(json, s->json, n);
        }
        snprintf(resolved, 64, "%s", s->id);
    }
    hem_mutex_unlock(&srv->lock);
    if (!s) {
        if (id && id[0]) {
            mcp_fail(r, "no scene '%s' (scene_list shows the open scenes)", id);
        } else {
            mcp_fail(r, "no scene is open: use scene_open or scene_new first");
        }
    }
    return json;
}

int mcp_scene_read(McpServer *srv, const char *id, HemScene *out, char resolved[64], McpResult *r) {
    char *json = mcp_scene_json(srv, id, resolved, r);
    if (!json) {
        return -1;
    }
    char err[1024];
    const int rc = hem_scene_parse_json(json, out, err, sizeof err);
    free(json);
    if (rc != 0) {
        return mcp_fail(r, "stored scene does not load: %s", err);
    }
    return 0;
}

/* Resolve relative mesh file paths and check them against --root. */
static int resolve_meshes(McpServer *srv, cJSON *doc, McpResult *r) {
    cJSON *objs = cJSON_GetObjectItemCaseSensitive(doc, "objects");
    for (cJSON *o = objs ? objs->child : NULL; o; o = o->next) {
        cJSON *file = cJSON_GetObjectItemCaseSensitive(o, "file");
        if (cJSON_IsString(file)) {
            char abs[MCP_PATH_MAX];
            if (mcp_path(srv, file->valuestring, abs, sizeof abs, r) != 0) {
                return -1;
            }
            cJSON_SetValuestring(file, abs);
        }
    }
    return 0;
}

/* With --root: the mesh files a scene file names must lie inside the allowed folder too, and
 * are checked before the loader reads them. */
static int check_scene_meshes(McpServer *srv, const char *scene_path, McpResult *r) {
    if (!srv->root[0]) {
        return 0;
    }
    size_t size = 0;
    char *text = mcp_read_file(scene_path, &size, srv->limits.max_file);
    cJSON *doc = text ? cJSON_Parse(text) : NULL;
    free(text);
    if (!doc) {
        return 0; /* the loader reports what is wrong with the file */
    }
    char dir[MCP_PATH_MAX];
    snprintf(dir, sizeof dir, "%s", scene_path);
    char *slash = NULL;
    for (char *p = dir; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            slash = p;
        }
    }
    if (slash) {
        *slash = '\0';
    }
    int rc = 0;
    const cJSON *objs = cJSON_GetObjectItemCaseSensitive(doc, "objects");
    for (const cJSON *o = cJSON_IsArray(objs) ? objs->child : NULL; o && rc == 0; o = o->next) {
        const char *file = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, "file"));
        if (!file || !file[0]) {
            continue;
        }
        char full[MCP_PATH_MAX], abs[MCP_PATH_MAX];
        const int absolute = file[0] == '/' || file[0] == '\\' || (file[0] && file[1] == ':');
        if ((size_t)snprintf(full, sizeof full, "%s%s%s", absolute ? "" : dir, absolute ? "" : "/",
                             file) >= sizeof full) {
            rc = mcp_fail(r, "mesh path too long");
        } else {
            rc = mcp_path(srv, full, abs, sizeof abs, r);
        }
    }
    cJSON_Delete(doc);
    return rc;
}

void mcp_scene_upgrade(cJSON *doc) {
    static const char *const top[] = {"world",   "regions", "physics",    "couplings",
                                      "outputs", "frames",  "environment"};
    static const char *const groups[] = {"thermal",  "fluid",        "mechanical",
                                         "acoustic", "phase_change", "library"};
    const cJSON *ver = cJSON_GetObjectItemCaseSensitive(doc, "schema_version");
    if (!cJSON_IsNumber(ver) || ver->valuedouble != 1.0) {
        return;
    }
    int v2 = 0;
    for (size_t i = 0; i < sizeof top / sizeof top[0]; ++i) {
        v2 |= cJSON_GetObjectItemCaseSensitive(doc, top[i]) != NULL;
    }
    const cJSON *m;
    cJSON_ArrayForEach(m, cJSON_GetObjectItemCaseSensitive(doc, "materials")) {
        for (size_t i = 0; i < sizeof groups / sizeof groups[0]; ++i) {
            v2 |= cJSON_GetObjectItemCaseSensitive(m, groups[i]) != NULL;
        }
    }
    cJSON_ArrayForEach(m, cJSON_GetObjectItemCaseSensitive(doc, "objects")) {
        v2 |= cJSON_GetObjectItemCaseSensitive(m, "frame") != NULL;
    }
    if (v2) {
        cJSON_ReplaceItemInObjectCaseSensitive(doc, "schema_version",
                                               cJSON_CreateNumber(HEM_SCENE_SCHEMA_WORLD));
    }
}

static int edit_scene(McpCall *c, const cJSON *args, McpResult *r, McpEditFn edit,
                      const char *list);

int mcp_scene_edit(McpCall *c, const cJSON *args, McpResult *r, McpEditFn edit, const char *list) {
    return edit_scene(c, args, r, edit, list);
}

/* Load `doc` with the scene loader and store the normalised result under `id` (a new scene
 * when `create`). Returns the stored scene as a cJSON object (caller deletes) or NULL. */
static cJSON *store_step(McpServer *srv, const char *id, cJSON *doc, const char *path, int create,
                         const char *step, char resolved[64], McpResult *r) {
    if (!cJSON_IsObject(doc)) {
        mcp_fail(r, "a scene must be a JSON object");
        return NULL;
    }
    if (!cJSON_GetObjectItemCaseSensitive(doc, "schema_version")) {
        cJSON_AddNumberToObject(doc, "schema_version", HEM_SCENE_SCHEMA);
    }
    mcp_scene_upgrade(doc);
    if (resolve_meshes(srv, doc, r) != 0) {
        return NULL;
    }
    /* keys the loader ignores where they are: kept permissive, but said */
    cJSON *warnings = hem_doc_warnings(doc);
    if (cJSON_GetArraySize(warnings) > 0 && r && r->data) {
        cJSON_DeleteItemFromObjectCaseSensitive(r->data, "warnings");
        cJSON_AddItemToObject(r->data, "warnings", warnings);
    } else {
        cJSON_Delete(warnings);
    }
    char *text = cJSON_PrintUnformatted(doc);
    if (!text) {
        mcp_fail(r, "out of memory");
        return NULL;
    }
    HemScene s;
    char err[1024];
    const int rc = hem_scene_parse_json(text, &s, err, sizeof err);
    free(text);
    if (rc != 0) {
        mcp_fail(r, "scene rejected: %s", err);
        return NULL;
    }
    char *norm = hem_scene_to_json(&s);
    hem_scene_free(&s);
    if (!norm) {
        mcp_fail(r, "out of memory");
        return NULL;
    }
    if (!create && is_host(srv, id)) {
        /* the app records the step (its Edit > Undo names it when `step` says what it is) */
        const int set = step && srv->host.set_step
                            ? srv->host.set_step(srv->host.user, norm, step, err, sizeof err)
                            : srv->host.set_json(srv->host.user, norm, err, sizeof err);
        if (set != 0) {
            free(norm);
            mcp_fail(r, "the app did not take the scene: %s", err);
            return NULL;
        }
        snprintf(resolved, 64, "%s", srv->host.id);
    } else {
        hem_mutex_lock(&srv->lock);
        McpScene *sc = create ? NULL : find_scene(srv, id);
        if (!create && !sc) {
            hem_mutex_unlock(&srv->lock);
            free(norm);
            mcp_fail(r, "no scene '%s'", id ? id : "");
            return NULL;
        }
        if (create) {
            if (id && id[0] && find_scene(srv, id)) {
                hem_mutex_unlock(&srv->lock);
                free(norm);
                mcp_fail(r, "a scene '%s' is already open; pick another id or scene_close it", id);
                return NULL;
            }
            if (srv->n_scenes == srv->cap_scenes) {
                const int cap = srv->cap_scenes ? srv->cap_scenes * 2 : 8;
                McpScene *p = (McpScene *)realloc(srv->scenes, (size_t)cap * sizeof *p);
                if (!p) {
                    hem_mutex_unlock(&srv->lock);
                    free(norm);
                    mcp_fail(r, "out of memory");
                    return NULL;
                }
                srv->scenes = p;
                srv->cap_scenes = cap;
            }
            sc = &srv->scenes[srv->n_scenes++];
            memset(sc, 0, sizeof *sc);
            if (id && id[0]) {
                snprintf(sc->id, sizeof sc->id, "%s", id);
            } else {
                snprintf(sc->id, sizeof sc->id, "s%d", srv->next_scene++);
            }
            snprintf(sc->path, sizeof sc->path, "%s", path ? path : "");
            sc->dirty = path ? 0 : 1;
        } else {
            free(sc->json);
            sc->dirty = 1;
        }
        sc->json = norm;
        norm = NULL;
        snprintf(resolved, 64, "%s", sc->id);
        cJSON *out = cJSON_Parse(sc->json);
        hem_mutex_unlock(&srv->lock);
        char uri[96];
        snprintf(uri, sizeof uri, "hem://scene/%s", resolved);
        mcp_notify_updated(srv, uri); /* subscribers learn of the change */
        return out;
    }
    cJSON *out = cJSON_Parse(norm);
    free(norm);
    return out;
}

static cJSON *store(McpServer *srv, const char *id, cJSON *doc, const char *path, int create,
                    char resolved[64], McpResult *r) {
    return store_step(srv, id, doc, path, create, NULL, resolved, r);
}

cJSON *mcp_scene_add(McpServer *srv, const char *id, cJSON *doc, const char *path,
                     char resolved[64], McpResult *r) {
    return store(srv, id, doc, path, 1, resolved, r);
}

void mcp_scene_set_project(McpServer *srv, const char *id, const char *settings, const char *layout,
                           const char *created) {
    hem_mutex_lock(&srv->lock);
    McpScene *sc = find_scene(srv, id);
    if (sc) {
        char **dst[2] = {&sc->project_settings, &sc->project_layout};
        const char *src[2] = {settings, layout};
        for (int k = 0; k < 2; ++k) {
            free(*dst[k]);
            *dst[k] = NULL;
            if (src[k]) {
                const size_t n = strlen(src[k]) + 1;
                *dst[k] = (char *)malloc(n);
                if (*dst[k]) {
                    memcpy(*dst[k], src[k], n);
                }
            }
        }
        if (created) {
            snprintf(sc->project_created, sizeof sc->project_created, "%s", created);
        }
    }
    hem_mutex_unlock(&srv->lock);
}

int mcp_scene_get_project(McpServer *srv, const char *id, char **settings, char **layout,
                          char created[32], char path[MCP_PATH_MAX]) {
    *settings = *layout = NULL;
    created[0] = path[0] = '\0';
    hem_mutex_lock(&srv->lock);
    McpScene *sc = find_scene(srv, id);
    if (sc) {
        char **dst[2] = {settings, layout};
        const char *src[2] = {sc->project_settings, sc->project_layout};
        for (int k = 0; k < 2; ++k) {
            if (src[k]) {
                const size_t n = strlen(src[k]) + 1;
                *dst[k] = (char *)malloc(n);
                if (*dst[k]) {
                    memcpy(*dst[k], src[k], n);
                }
            }
        }
        snprintf(created, 32, "%s", sc->project_created);
        snprintf(path, MCP_PATH_MAX, "%s", sc->path);
    }
    hem_mutex_unlock(&srv->lock);
    return sc ? 0 : -1;
}

void mcp_scene_saved(McpServer *srv, const char *id, const char *path) {
    hem_mutex_lock(&srv->lock);
    McpScene *sc = find_scene(srv, id);
    if (sc) {
        snprintf(sc->path, sizeof sc->path, "%s", path);
        sc->dirty = 0;
    }
    hem_mutex_unlock(&srv->lock);
}

/* Short summary of a scene for tool results. */
static void summarise(cJSON *res, const char *id, const cJSON *doc) {
    cJSON_AddStringToObject(res, "scene", id);
    HemScene s;
    char err[512];
    char *text = cJSON_PrintUnformatted(doc);
    if (!text || hem_scene_parse_json(text, &s, err, sizeof err) != 0) {
        free(text);
        return;
    }
    free(text);
    cJSON_AddStringToObject(res, "name", s.name);
    int nodes[3];
    hem_scene_grid_nodes(&s, nodes);
    cJSON *g = cJSON_AddObjectToObject(res, "grid");
    cJSON_AddItemToObject(g, "nodes", cJSON_CreateIntArray(nodes, 3));
    cJSON_AddItemToObject(g, "cell_m", cJSON_CreateDoubleArray(s.cell, 3));
    cJSON_AddNumberToObject(g, "steps", (double)hem_scene_step_count(&s));
    cJSON_AddNumberToObject(g, "dt_s", hem_scene_dt(&s));
    cJSON *c = cJSON_AddObjectToObject(res, "counts");
    cJSON_AddNumberToObject(c, "materials", s.n_materials);
    cJSON_AddNumberToObject(c, "objects", s.n_shapes);
    cJSON_AddNumberToObject(c, "sources", s.n_sources);
    cJSON_AddNumberToObject(c, "probes", s.n_probes);
    cJSON_AddNumberToObject(c, "monitors", s.n_monitors);
    cJSON_AddNumberToObject(c, "ports", s.n_ports);
    cJSON_AddBoolToObject(c, "plane_wave", s.plane_wave.enabled);
    cJSON_AddBoolToObject(c, "far_field", s.far_field.enabled);
    cJSON_AddNumberToObject(c, "species", s.particles ? s.particles->n_species : 0);
    cJSON_AddNumberToObject(c, "particle_sources", s.particles ? s.particles->n_sources : 0);
    hem_scene_free(&s);
}

/* ------------------------------------------------------------------ examples */

typedef struct Example {
    const char *name, *title, *about;
} Example;

static const Example k_examples[] = {
    {"demo_tactical", "Guided demo", "A dipole, a ceramic sphere and metal plates in one scene."},
    {"dipole_freespace", "Dipole in free space",
     "A short dipole radiating into open space through the absorbing boundary."},
    {"thin_wire_dipole", "Half-wave wire dipole",
     "A thin wire fed by a lumped port; an S-parameter sweep shows where it is matched."},
    {"plane_wave_sphere", "Dielectric sphere",
     "A plane wave hits a ceramic sphere; the far-field box gives its radar cross-section."},
    {"pec_sphere_conformal", "Metal sphere",
     "Plane-wave scattering from a metal sphere with conformal cells."},
    {"dielectric_sphere", "Dipole and dielectric sphere",
     "A dipole next to a dielectric sphere, with probes."},
    {"stl_corner_reflector", "Corner reflector (STL)",
     "A trihedral reflector imported from an STL mesh."},
    {"parallel_plate_ports", "Two-port line",
     "A line between two lumped ports; sweep it for S11 and S21."},
    {"absorber_layer", "Absorber on metal",
     "A lossy layer on a metal plate; the reflection dips near 7.5 GHz (quarter wave)."},
    {"fresnel_halfspace", "Dielectric half-space",
     "Plane-wave reflection from a dielectric half-space (Fresnel)."},
    {"pec_cavity", "Metal cavity",
     "A closed 200 x 150 x 100 mm box; the probe spectra show its resonant modes."},
    {"double_slit", "Double slit (photons)",
     "A wave through two slits onto a photon detector; photons tool shows the fringes build "
     "up photon by photon."},
    {"electron_beam_cavity", "Electron beam and cavity",
     "A bunched 20 keV electron beam (charged particles) crosses a metal cavity and rings it."},
    {"plasma_slab", "Plasma slab",
     "A dipole pulse meets a slab of warm electron plasma (charged particles)."},
};

static int example_path(McpServer *srv, const char *name, char *out, size_t size) {
    if (!srv->examples_dir[0]) {
        return -1;
    }
    /* a bare name: no folders, so an example cannot point outside the examples folder */
    if (!name[0] || strchr(name, '/') || strchr(name, '\\') || strstr(name, "..") ||
        strchr(name, ':')) {
        return -1;
    }
    const size_t n = strlen(name);
    const int has_ext = n > 5 && strcmp(name + n - 5, ".json") == 0;
    if ((size_t)snprintf(out, size, "%s/%s%s", srv->examples_dir, name, has_ext ? "" : ".json") >=
        size) {
        return -1;
    }
    FILE *f = fopen(out, "rb");
    if (!f) {
        return -1;
    }
    (void)fclose(f); /* only opened to see that it exists */
    return 0;
}

static int t_examples(McpCall *c, const cJSON *args, McpResult *r) {
    (void)args;
    cJSON *arr = cJSON_AddArrayToObject(r->data, "examples");
    for (size_t i = 0; i < sizeof k_examples / sizeof k_examples[0]; ++i) {
        char path[MCP_PATH_MAX];
        if (example_path(c->srv, k_examples[i].name, path, sizeof path) != 0) {
            continue;
        }
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", k_examples[i].name);
        cJSON_AddStringToObject(o, "title", k_examples[i].title);
        cJSON_AddStringToObject(o, "description", k_examples[i].about);
        cJSON_AddStringToObject(o, "file", path);
        cJSON_AddItemToArray(arr, o);
    }
    if (cJSON_GetArraySize(arr) == 0) {
        cJSON_AddStringToObject(r->data, "note", "no example folder was found next to hem-mcp");
    }
    return 0;
}

/* ------------------------------------------------------------------ scene tools */

static const char *scene_arg(const cJSON *args) {
    return mcp_arg_str(args, "scene");
}

static int t_scene_new(McpCall *c, const cJSON *args, McpResult *r) {
    double size[3] = {0.1, 0.1, 0.1}, cell[3] = {0, 0, 0}, center[3] = {0, 0, 0};
    double steps = 1000.0;
    if (mcp_arg_vec3(args, "size", size, r) < 0 || mcp_arg_vec3(args, "cell", cell, r) < 0 ||
        mcp_arg_vec3(args, "center", center, r) < 0 || mcp_arg_num(args, "steps", &steps, r) < 0) {
        return -1;
    }
    if (cell[0] <= 0.0) {
        const double m = fmax(size[0], fmax(size[1], size[2]));
        cell[0] = cell[1] = cell[2] = m / 50.0;
    }
    double lo[3], hi[3];
    for (int i = 0; i < 3; ++i) {
        lo[i] = center[i] - 0.5 * size[i];
        hi[i] = center[i] + 0.5 * size[i];
    }
    cJSON *doc = cJSON_CreateObject();
    cJSON_AddNumberToObject(doc, "schema_version", HEM_SCENE_SCHEMA);
    const char *name = mcp_arg_str(args, "name");
    cJSON_AddStringToObject(doc, "name", name ? name : "untitled");
    cJSON *d = cJSON_AddObjectToObject(doc, "domain");
    cJSON_AddItemToObject(d, "min", cJSON_CreateDoubleArray(lo, 3));
    cJSON_AddItemToObject(d, "max", cJSON_CreateDoubleArray(hi, 3));
    cJSON_AddItemToObject(d, "cell", cJSON_CreateDoubleArray(cell, 3));
    cJSON_AddNumberToObject(cJSON_AddObjectToObject(doc, "time"), "steps", floor(steps));
    cJSON_AddStringToObject(doc, "boundaries", "cpml");
    char id[64];
    cJSON *out = store(c->srv, mcp_arg_str(args, "id"), doc, NULL, 1, id, r);
    cJSON_Delete(doc);
    if (!out) {
        return -1;
    }
    summarise(r->data, id, out);
    cJSON_AddItemToObject(r->data, "json", out);
    return 0;
}

static int t_scene_open(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    const char *path = mcp_arg_str(args, "path");
    const char *example = mcp_arg_str(args, "example");
    const cJSON *json = cJSON_GetObjectItemCaseSensitive(args, "json");
    char abs[MCP_PATH_MAX] = "";
    cJSON *doc = NULL;
    if ((path != NULL) + (example != NULL) + (json != NULL) != 1) {
        return mcp_fail(r, "give exactly one of path, example or json");
    }
    if (example) {
        if (example_path(srv, example, abs, sizeof abs) != 0) {
            return mcp_fail(r, "no example '%s' (examples lists them)", example);
        }
    } else if (path) {
        if (mcp_path(srv, path, abs, sizeof abs, r) != 0) {
            return -1;
        }
        if (hem_project_is_file(abs)) {
            /* a project: its scene, with its settings and layout kept (project_open) */
            return mcp_project_open_into(c, abs, mcp_arg_str(args, "id"), args, r);
        }
    }
    if (abs[0]) {
        /* load with the file loader so relative mesh paths resolve against the scene folder */
        if (path && check_scene_meshes(srv, abs, r) != 0) {
            return -1;
        }
        /* the file's mesh paths stay in its folder unless allow_outside_meshes is given (for
         * this open only; mesh_gate.h); --root bounds them either way */
        HemScene s;
        char err[2048];
        HemMeshGate gate;
        memset(&gate, 0, sizeof gate);
        gate.policy =
            mcp_arg_bool(args, "allow_outside_meshes", 0) ? HEM_MESH_ALLOW : HEM_MESH_REFUSE;
        if (hem_scene_load_json_gated(abs, &s, &gate, err, sizeof err) != 0) {
            return mcp_fail(r, "%s", err);
        }
        char *text = hem_scene_to_json(&s);
        hem_scene_free(&s);
        doc = text ? cJSON_Parse(text) : NULL;
        free(text);
    } else if (cJSON_IsString(json)) {
        doc = cJSON_Parse(json->valuestring);
        if (!doc) {
            return mcp_fail(r, "json is not valid JSON");
        }
    } else {
        doc = cJSON_Duplicate(json, 1);
    }
    if (!doc) {
        return mcp_fail(r, "out of memory");
    }
    char id[64];
    cJSON *out =
        store(srv, mcp_arg_str(args, "id"), doc, example ? NULL : (abs[0] ? abs : NULL), 1, id, r);
    cJSON_Delete(doc);
    if (!out) {
        return -1;
    }
    summarise(r->data, id, out);
    if (abs[0]) {
        cJSON_AddStringToObject(r->data, "file", abs);
    }
    if (mcp_arg_bool(args, "include_json", 0)) {
        cJSON_AddItemToObject(r->data, "json", out);
    } else {
        cJSON_Delete(out);
    }
    return 0;
}

static int t_scene_list(McpCall *c, const cJSON *args, McpResult *r) {
    (void)args;
    McpServer *srv = c->srv;
    cJSON *arr = cJSON_AddArrayToObject(r->data, "scenes");
    if (srv->has_host) {
        char path[MCP_PATH_MAX] = "";
        char *json = srv->host.get_json(srv->host.user, path, sizeof path);
        if (json) {
            cJSON *doc = cJSON_Parse(json);
            cJSON *o = cJSON_CreateObject();
            summarise(o, srv->host.id, doc);
            cJSON_AddStringToObject(o, "file", path);
            cJSON_AddBoolToObject(o, "app", 1);
            cJSON_AddItemToArray(arr, o);
            cJSON_Delete(doc);
            free(json);
        }
    }
    hem_mutex_lock(&srv->lock);
    for (int i = 0; i < srv->n_scenes; ++i) {
        cJSON *doc = cJSON_Parse(srv->scenes[i].json);
        cJSON *o = cJSON_CreateObject();
        summarise(o, srv->scenes[i].id, doc);
        cJSON_AddStringToObject(o, "file", srv->scenes[i].path);
        cJSON_AddBoolToObject(o, "unsaved_changes", srv->scenes[i].dirty);
        cJSON_AddItemToArray(arr, o);
        cJSON_Delete(doc);
    }
    hem_mutex_unlock(&srv->lock);
    return 0;
}

static int t_scene_get(McpCall *c, const cJSON *args, McpResult *r) {
    char id[64];
    char *json = mcp_scene_json(c->srv, scene_arg(args), id, r);
    if (!json) {
        return -1;
    }
    cJSON *doc = cJSON_Parse(json);
    free(json);
    cJSON_AddStringToObject(r->data, "scene", id);
    cJSON_AddItemToObject(r->data, "json", doc ? doc : cJSON_CreateNull());
    return 0;
}

static int t_scene_set(McpCall *c, const cJSON *args, McpResult *r) {
    const cJSON *json = cJSON_GetObjectItemCaseSensitive(args, "json");
    cJSON *doc = cJSON_IsString(json) ? cJSON_Parse(json->valuestring) : cJSON_Duplicate(json, 1);
    if (!doc) {
        return mcp_fail(r, "json must be a scene object");
    }
    char id[64], cur[64];
    char *old = mcp_scene_json(c->srv, scene_arg(args), cur, r); /* must exist */
    if (!old) {
        cJSON_Delete(doc);
        return -1;
    }
    cJSON *before = cJSON_Parse(old);
    free(old);
    cJSON *out = mcp_scene_commit(c->srv, cur, doc, before, "Replace scene", NULL, id, r);
    cJSON_Delete(before);
    cJSON_Delete(doc);
    if (!out) {
        return -1;
    }
    summarise(r->data, id, out);
    cJSON_Delete(out);
    return 0;
}

/* Read-modify-store of a scene document. `edit` returns 0 or fails r. */
typedef McpEditFn EditFn;

/* The history of scene id (srv->lock held), made on first use; NULL for an unknown scene and
 * for the app's scene, whose history the app keeps (one history: Edit > Undo and MCP undo
 * take the same steps). */
static HemDocHistory *history_locked(McpServer *srv, const char *id) {
    if (is_host(srv, id)) {
        return NULL;
    }
    McpScene *sc = find_scene(srv, id);
    if (sc && !sc->hist) {
        sc->hist = hem_doc_history_new((size_t)srv->limits.max_history);
    }
    return sc ? sc->hist : NULL;
}

/* A step's record: {label, calls} as text (caller frees). */
static char *step_text(const char *label, const cJSON *calls) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "label", label ? label : "");
    if (cJSON_IsArray(calls)) {
        cJSON_AddItemToObject(o, "calls", cJSON_Duplicate(calls, 1));
    }
    char *t = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return t;
}

cJSON *mcp_scene_commit(McpServer *srv, const char *id, cJSON *doc, const cJSON *before,
                        const char *label, const cJSON *calls, char resolved[64], McpResult *r) {
    char named[96];
    if (!label && before) { /* named by what changed: "Add material copper" */
        hem_doc_change_label(before, doc, named, sizeof named);
        label = named;
    }
    if (is_host(srv, id)) {
        char *step = before ? step_text(label, calls) : NULL;
        cJSON *out = store_step(srv, id, doc, NULL, 0, step, resolved, r);
        free(step);
        return out;
    }
    cJSON *out = store(srv, id, doc, NULL, 0, resolved, r);
    if (out && before) {
        hem_mutex_lock(&srv->lock);
        HemDocHistory *h = history_locked(srv, resolved);
        const HemDocStepInfo info = {label, calls, "mcp"};
        if (h) {
            hem_doc_history_record_step(h, &info, before, out);
        }
        hem_mutex_unlock(&srv->lock);
    }
    return out;
}

/* Undo or redo in the app (its own history), through app_control's history action. */
static int host_undo(McpCall *c, int undo, int steps, McpResult *r) {
    McpServer *srv = c->srv;
    if (!srv->host.control) {
        return mcp_fail(r, "the app does not take undo requests");
    }
    char req[96], err[512] = "";
    snprintf(req, sizeof req, "{\"action\":\"history\",\"%s\":%d}", undo ? "undo" : "redo", steps);
    char *ans = srv->host.control(srv->host.user, req, err, sizeof err);
    cJSON *a = ans ? cJSON_Parse(ans) : NULL;
    free(ans);
    if (!a) {
        return mcp_fail(r, "%s", err[0] ? err : "the app did not answer");
    }
    const char *key = undo ? "undone" : "redone";
    cJSON *done = cJSON_DetachItemFromObjectCaseSensitive(a, key);
    if (cJSON_GetArraySize(done) == 0) {
        cJSON_Delete(done);
        cJSON_Delete(a);
        return mcp_fail(r, "nothing to %s", undo ? "undo" : "redo");
    }
    cJSON_AddItemToObject(r->data, key, done);
    cJSON_AddStringToObject(r->data, "scene", srv->host.id);
    cJSON *hist = cJSON_DetachItemFromObjectCaseSensitive(a, "history");
    if (hist) {
        cJSON_AddItemToObject(r->data, "history", hist);
    }
    cJSON_Delete(a);
    return 0;
}

int mcp_scene_undo(McpCall *c, const char *scene, int undo, int steps, McpResult *r) {
    McpServer *srv = c->srv;
    char cur[64], id[64];
    char *json = mcp_scene_json(srv, scene, cur, r);
    if (!json) {
        return -1;
    }
    free(json);
    if (is_host(srv, cur)) {
        return host_undo(c, undo, steps, r);
    }
    cJSON *labels = cJSON_AddArrayToObject(r->data, undo ? "undone" : "redone");
    for (int k = 0; k < steps; ++k) {
        hem_mutex_lock(&srv->lock);
        HemDocHistory *h = history_locked(srv, cur);
        const char *label = NULL;
        const cJSON *patch = h ? (undo ? hem_doc_history_undo_patch(h, &label)
                                       : hem_doc_history_redo_patch(h, &label))
                               : NULL;
        cJSON *pc = patch ? cJSON_Duplicate(patch, 1) : NULL;
        char lab[96];
        snprintf(lab, sizeof lab, "%s", label ? label : "");
        hem_mutex_unlock(&srv->lock);
        if (!pc) {
            if (k == 0) {
                return mcp_fail(r, "nothing to %s", undo ? "undo" : "redo");
            }
            break;
        }
        json = mcp_scene_json(srv, cur, cur, r);
        cJSON *doc = json ? cJSON_Parse(json) : NULL;
        free(json);
        doc = doc ? hem_json_merge(doc, pc) : NULL;
        cJSON_Delete(pc);
        cJSON *out = doc ? store(srv, cur, doc, NULL, 0, id, r) : NULL;
        cJSON_Delete(doc);
        if (!out) {
            return r->is_error ? -1 : mcp_fail(r, "the scene could not be restored");
        }
        cJSON_Delete(out);
        hem_mutex_lock(&srv->lock);
        h = history_locked(srv, cur);
        if (h) {
            hem_doc_history_moved(h, undo);
        }
        hem_mutex_unlock(&srv->lock);
        cJSON_AddItemToArray(labels, cJSON_CreateString(lab));
    }
    cJSON_AddStringToObject(r->data, "scene", cur);
    cJSON *hist = mcp_scene_history(srv, cur);
    if (hist) {
        cJSON_AddItemToObject(r->data, "history", hist);
    }
    return 0;
}

cJSON *mcp_scene_history(McpServer *srv, const char *id) {
    if (is_host(srv, id)) {
        /* the app's history (app_control history) */
        if (!srv->host.control) {
            return NULL;
        }
        char err[256];
        char *ans = srv->host.control(srv->host.user, "{\"action\":\"history\"}", err, sizeof err);
        cJSON *a = ans ? cJSON_Parse(ans) : NULL;
        free(ans);
        cJSON *h = cJSON_DetachItemFromObjectCaseSensitive(a, "history");
        cJSON_Delete(a);
        return h;
    }
    hem_mutex_lock(&srv->lock);
    HemDocHistory *h = history_locked(srv, id);
    cJSON *o = h ? hem_doc_history_summary(h) : NULL;
    hem_mutex_unlock(&srv->lock);
    return o;
}

cJSON *mcp_scene_history_save(McpServer *srv, const char *id) {
    hem_mutex_lock(&srv->lock);
    HemDocHistory *h = history_locked(srv, id);
    cJSON *o = h ? hem_doc_history_save(h, HEM_FILE_MAX_JSON_CHUNK) : NULL;
    hem_mutex_unlock(&srv->lock);
    return o;
}

int mcp_scene_history_load(McpServer *srv, const char *id, const cJSON *saved, char *err,
                           size_t err_size) {
    char cur[64];
    McpResult tmp;
    memset(&tmp, 0, sizeof tmp);
    char *json = mcp_scene_json(srv, id, cur, &tmp);
    cJSON *doc = json ? cJSON_Parse(json) : NULL;
    free(json);
    int rc = -1;
    hem_mutex_lock(&srv->lock);
    HemDocHistory *h = doc ? history_locked(srv, cur) : NULL;
    if (h) {
        rc = hem_doc_history_load(h, saved, doc, err, err_size);
    } else {
        snprintf(err, err_size, "no scene '%s'", id ? id : "");
    }
    hem_mutex_unlock(&srv->lock);
    cJSON_Delete(doc);
    return rc;
}

void mcp_scene_history_free(McpServer *srv) {
    for (int i = 0; i < srv->n_scenes; ++i) {
        hem_doc_history_free(srv->scenes[i].hist);
        srv->scenes[i].hist = NULL;
    }
}

/* One operator on the document: the edit every list and patch tool makes. */
static int op_edit(const char *name, cJSON *doc, const cJSON *args, McpResult *r, cJSON **where) {
    cJSON *res = cJSON_CreateObject();
    char err[1024] = "";
    if (hem_operator_run(hem_operator_find(name), doc, args, res, err, sizeof err) != 0) {
        cJSON_Delete(res);
        return mcp_fail(r, "%s", err);
    }
    const cJSON *idx = cJSON_GetObjectItemCaseSensitive(res, "index");
    if (cJSON_IsNumber(idx) && where) {
        *where = cJSON_CreateNumber(idx->valuedouble);
    }
    cJSON_Delete(res);
    return 0;
}

static int edit_scene(McpCall *c, const cJSON *args, McpResult *r, EditFn edit, const char *list) {
    char cur[64], id[64];
    char *json = mcp_scene_json(c->srv, scene_arg(args), cur, r);
    if (!json) {
        return -1;
    }
    cJSON *doc = cJSON_Parse(json);
    free(json);
    if (!doc) {
        return mcp_fail(r, "stored scene is not valid JSON");
    }
    cJSON *where = NULL; /* identifies the edited item for the reply */
    cJSON *before = cJSON_Duplicate(doc, 1);
    if (edit(doc, args, r, &where) != 0) {
        cJSON_Delete(doc);
        cJSON_Delete(before);
        cJSON_Delete(where);
        return -1;
    }
    /* one undo step, named after the tool */
    cJSON *out = mcp_scene_commit(c->srv, cur, doc, before, NULL, NULL, id, r);
    cJSON_Delete(before);
    cJSON_Delete(doc);
    if (!out) {
        cJSON_Delete(where);
        return -1;
    }
    summarise(r->data, id, out);
    if (list && where) {
        /* the item as stored (normalised): unknown keys are gone, defaults filled in */
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(out, list);
        const cJSON *stored = NULL;
        if (cJSON_IsNumber(where)) {
            stored = cJSON_GetArrayItem(arr, where->valueint);
        }
        if (stored) {
            cJSON_AddItemToObject(r->data, "item", cJSON_Duplicate(stored, 1));
            cJSON_AddNumberToObject(r->data, "index", where->valueint);
        }
    } else if (!list) {
        cJSON_AddItemToObject(r->data, "json", cJSON_Duplicate(out, 1));
    }
    cJSON_Delete(where);
    cJSON_Delete(out);
    return 0;
}

static const char *list_arg(const cJSON *args, McpResult *r);

static int edit_patch(cJSON *doc, const cJSON *args, McpResult *r, cJSON **where) {
    return op_edit("scene.patch", doc, args, r, where);
}

static int edit_add(cJSON *doc, const cJSON *args, McpResult *r, cJSON **where) {
    return list_arg(args, r) ? op_edit("item.add", doc, args, r, where) : -1;
}

static int edit_update(cJSON *doc, const cJSON *args, McpResult *r, cJSON **where) {
    return list_arg(args, r) ? op_edit("item.update", doc, args, r, where) : -1;
}

static int edit_remove(cJSON *doc, const cJSON *args, McpResult *r, cJSON **where) {
    (void)where;
    return list_arg(args, r) ? op_edit("item.remove", doc, args, r, NULL) : -1;
}

static int edit_duplicate(cJSON *doc, const cJSON *args, McpResult *r, cJSON **where) {
    return list_arg(args, r) ? op_edit("item.duplicate", doc, args, r, where) : -1;
}

static int t_scene_patch(McpCall *c, const cJSON *args, McpResult *r) {
    return edit_scene(c, args, r, edit_patch, NULL);
}

static const char *const k_lists[] = {"materials", "objects",       "sources",   "probes",
                                      "monitors",  "ports",         "species",   "particle_sources",
                                      "regions",   "physics",       "couplings", "outputs",
                                      "frames",    "feature_types", "features"};

static const char *list_arg(const cJSON *args, McpResult *r) {
    const char *l = mcp_arg_str(args, "list");
    for (size_t i = 0; l && i < sizeof k_lists / sizeof k_lists[0]; ++i) {
        if (strcmp(l, k_lists[i]) == 0) {
            return k_lists[i];
        }
    }
    mcp_fail(r, "list must be one of materials, objects, sources, probes, monitors, ports, "
                "species, particle_sources, regions, physics, couplings, outputs, frames, "
                "feature_types, features");
    return NULL;
}

static int t_item_duplicate(McpCall *c, const cJSON *args, McpResult *r) {
    return edit_scene(c, args, r, edit_duplicate, mcp_arg_str(args, "list"));
}

/* ------------------------------------------------------------------ physics helpers */

/* Parse a stand-alone item (waveform or material object) by wrapping it in a tiny scene. */
static int parse_wrapped(const char *list_key, const cJSON *item, HemScene *s, McpResult *r) {
    cJSON *doc = cJSON_Parse("{\"schema_version\":1,\"domain\":{\"min\":[0,0,0],"
                             "\"max\":[1,1,1],\"cell\":0.1},\"time\":{\"steps\":10}}");
    if (!doc) {
        return mcp_fail(r, "out of memory");
    }
    if (strcmp(list_key, "waveform") == 0) {
        cJSON *src = cJSON_CreateObject();
        cJSON_AddStringToObject(src, "name", "w");
        cJSON_AddStringToObject(src, "component", "Ez");
        cJSON_AddItemToObject(src, "position",
                              cJSON_CreateDoubleArray((const double[]){0.5, 0.5, 0.5}, 3));
        cJSON_AddItemToObject(src, "waveform", cJSON_Duplicate(item, 1));
        cJSON_AddItemToArray(cJSON_AddArrayToObject(doc, "sources"), src);
    } else {
        cJSON_AddItemToArray(cJSON_AddArrayToObject(doc, "materials"), cJSON_Duplicate(item, 1));
    }
    char *text = cJSON_PrintUnformatted(doc);
    cJSON_Delete(doc);
    char err[1024];
    const int rc = text ? hem_scene_parse_json(text, s, err, sizeof err) : -1;
    free(text);
    if (rc != 0) {
        return mcp_fail(r, "%s", text ? err : "out of memory");
    }
    return 0;
}

static int t_waveform(McpCall *c, const cJSON *args, McpResult *r) {
    HemScene s;
    memset(&s, 0, sizeof s);
    HemWaveform w;
    memset(&w, 0, sizeof w);
    char id[64] = "";
    double t_end = 0.0, pts = 500.0;
    if (mcp_arg_num(args, "t_end", &t_end, r) < 0 || mcp_arg_num(args, "points", &pts, r) < 0) {
        return -1;
    }
    const cJSON *inline_w = cJSON_GetObjectItemCaseSensitive(args, "waveform");
    const char *src = mcp_arg_str(args, "source");
    const char *port = mcp_arg_str(args, "port");
    if (cJSON_IsObject(inline_w)) {
        if (parse_wrapped("waveform", inline_w, &s, r) != 0) {
            return -1;
        }
        w = s.sources[0].wave;
    } else {
        if (mcp_scene_read(c->srv, mcp_arg_str(args, "scene"), &s, id, r) != 0) {
            return -1;
        }
        int found = 0;
        for (int i = 0; src && i < s.n_sources; ++i) {
            if (strcmp(s.sources[i].name, src) == 0) {
                w = s.sources[i].wave;
                found = 1;
            }
        }
        for (int i = 0; port && i < s.n_ports; ++i) {
            if (strcmp(s.ports[i].name, port) == 0) {
                w = s.ports[i].wave;
                found = 1;
            }
        }
        if (!src && !port && s.plane_wave.enabled) {
            w = s.plane_wave.wave;
            found = 1;
        } else if (!src && !port && s.n_sources > 0) {
            w = s.sources[0].wave;
            found = 1;
        }
        if (!found) {
            hem_scene_free(&s);
            return mcp_fail(r, "no such source or port (or give waveform: {...})");
        }
        if (t_end <= 0.0) {
            t_end = hem_scene_dt(&s) * (double)hem_scene_step_count(&s);
        }
    }
    const double t0 = hem_waveform_delay(&w);
    if (t_end <= 0.0) {
        t_end = 4.0 * t0 > 0.0 ? 4.0 * t0 : 1e-9;
    }
    const int n = pts < 2.0 ? 2 : (int)(pts > 1e6 ? 1e6 : pts);
    float *v = (float *)malloc((size_t)n * sizeof(float));
    double peak = 0.0;
    for (int i = 0; v && i < n; ++i) {
        v[i] = (float)hem_waveform_eval(&w, t_end * (double)i / (double)(n - 1));
        peak = fmax(peak, fabs((double)v[i]));
    }
    static const char *const types[] = {"gaussian", "modulated_gaussian", "ricker", "sine"};
    cJSON_AddStringToObject(r->data, "type", types[(int)w.type & 3]);
    cJSON_AddNumberToObject(r->data, "delay_s", t0);
    cJSON_AddNumberToObject(r->data, "t_end_s", t_end);
    cJSON_AddNumberToObject(r->data, "dt_s", t_end / (double)(n - 1));
    cJSON_AddNumberToObject(r->data, "peak", peak);
    if (v) {
        mcp_add_series(r->data, "samples", v, (size_t)n, 1, 0);
    }
    /* spectrum on a fine time grid: where it falls 20 dB below its peak */
    const int nt = 4096, nf = 256;
    const double f_top = w.type == HEM_WAVE_GAUSSIAN       ? 2.0 * w.f_max
                         : w.type == HEM_WAVE_MOD_GAUSSIAN ? w.f0 + w.bandwidth
                                                           : 4.0 * w.f0;
    const double tt = fmax(t_end, 2.0 * t0 + 6.0 / fmax(f_top, 1.0));
    double mag[256], best = 0.0;
    for (int k = 0; k < nf; ++k) {
        const double f = f_top * (double)k / (double)(nf - 1);
        double re = 0.0, im = 0.0;
        for (int i = 0; i < nt; ++i) {
            const double t = tt * (double)i / (double)nt;
            const double x = hem_waveform_eval(&w, t);
            re += x * cos(2.0 * 3.14159265358979323846 * f * t);
            im -= x * sin(2.0 * 3.14159265358979323846 * f * t);
        }
        mag[k] = sqrt(re * re + im * im);
        best = fmax(best, mag[k]);
    }
    double lo = -1.0, hi = -1.0, f_peak = 0.0;
    for (int k = 0; k < nf; ++k) {
        const double f = f_top * (double)k / (double)(nf - 1);
        if (mag[k] == best) {
            f_peak = f;
        }
        if (best > 0.0 && mag[k] >= 0.1 * best) {
            if (lo < 0.0) {
                lo = f;
            }
            hi = f;
        }
    }
    cJSON *sp = cJSON_AddObjectToObject(r->data, "spectrum");
    cJSON_AddNumberToObject(sp, "peak_hz", f_peak);
    cJSON_AddNumberToObject(sp, "band_low_hz_20db", lo);
    cJSON_AddNumberToObject(sp, "band_high_hz_20db", hi);
    if (w.type == HEM_WAVE_SINE) {
        cJSON_AddStringToObject(sp, "note", "continuous wave: a single frequency");
    }
    free(v);
    hem_scene_free(&s);
    return 0;
}

static int t_material_eps(McpCall *c, const cJSON *args, McpResult *r) {
    HemScene s;
    memset(&s, 0, sizeof s);
    const cJSON *inline_m = cJSON_GetObjectItemCaseSensitive(args, "material");
    int mi = -1;
    char id[64] = "";
    if (cJSON_IsObject(inline_m)) {
        if (parse_wrapped("materials", inline_m, &s, r) != 0) {
            return -1;
        }
        mi = s.n_materials - 1;
    } else {
        if (mcp_scene_read(c->srv, mcp_arg_str(args, "scene"), &s, id, r) != 0) {
            return -1;
        }
        const char *name = cJSON_IsString(inline_m) ? inline_m->valuestring : NULL;
        mi = name ? hem_scene_find_material(&s, name) : -1;
        if (mi < 0) {
            hem_scene_free(&s);
            return mcp_fail(r, "give material: a name in the scene or a material object");
        }
    }
    const HemMaterial *m = &s.materials[mi];
    double f_min = 1e9, f_max = 10e9, pts = 10.0;
    if (mcp_arg_num(args, "f_min", &f_min, r) < 0 || mcp_arg_num(args, "f_max", &f_max, r) < 0 ||
        mcp_arg_num(args, "points", &pts, r) < 0) {
        hem_scene_free(&s);
        return -1;
    }
    const cJSON *fl = cJSON_GetObjectItemCaseSensitive(args, "frequencies");
    const int n =
        cJSON_IsArray(fl) ? cJSON_GetArraySize(fl) : (pts < 1.0 ? 1 : (int)(pts > 1e5 ? 1e5 : pts));
    cJSON_AddStringToObject(r->data, "material", m->name);
    cJSON_AddBoolToObject(r->data, "pec", m->pec);
    cJSON_AddNumberToObject(r->data, "mu_r", m->mu_r);
    cJSON_AddStringToObject(r->data, "convention", "eps = eps_real + j eps_imag with e^{jwt}");
    cJSON *arr = cJSON_AddArrayToObject(r->data, "points");
    for (int k = 0; !m->pec && k < n; ++k) {
        double f;
        if (cJSON_IsArray(fl)) {
            const cJSON *it = cJSON_GetArrayItem(fl, k);
            f = cJSON_IsNumber(it) ? it->valuedouble : 0.0;
        } else {
            f = n == 1 ? f_min : f_min + (f_max - f_min) * (double)k / (double)(n - 1);
        }
        double re = 0.0, im = 0.0;
        hem_material_eps(m, f, &re, &im);
        /* complex refractive index sqrt(eps mu) and plane-wave attenuation */
        const double mag = sqrt(re * re + im * im);
        const double nr = sqrt(0.5 * (mag + re) * m->mu_r), ni = sqrt(0.5 * (mag - re) * m->mu_r);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "f_hz", f);
        cJSON_AddNumberToObject(o, "eps_real", re);
        cJSON_AddNumberToObject(o, "eps_imag", im);
        cJSON_AddNumberToObject(o, "loss_tangent", re != 0.0 ? fabs(im) / fabs(re) : 0.0);
        cJSON_AddNumberToObject(o, "n", nr);
        cJSON_AddNumberToObject(o, "k", ni);
        cJSON_AddNumberToObject(o, "wavelength_m", f > 0.0 && nr > 0.0 ? HEM_C0 / (f * nr) : 0.0);
        cJSON_AddNumberToObject(
            o, "attenuation_db_per_m",
            f > 0.0 ? 8.685889638 * 2.0 * 3.14159265358979323846 * f * ni / HEM_C0 : 0.0);
        cJSON_AddItemToArray(arr, o);
    }
    hem_scene_free(&s);
    return 0;
}

static int t_geometry_at(McpCall *c, const cJSON *args, McpResult *r) {
    const cJSON *pts = cJSON_GetObjectItemCaseSensitive(args, "points");
    if (!cJSON_IsArray(pts)) {
        return mcp_fail(r, "points must be [[x, y, z], ...]");
    }
    HemScene s;
    char id[64];
    if (mcp_scene_read(c->srv, mcp_arg_str(args, "scene"), &s, id, r) != 0) {
        return -1;
    }
    cJSON_AddStringToObject(r->data, "scene", id);
    cJSON *arr = cJSON_AddArrayToObject(r->data, "points");
    for (const cJSON *p = pts->child; p; p = p->next) {
        double x[3] = {0, 0, 0};
        for (int a = 0; a < 3; ++a) {
            const cJSON *v = cJSON_GetArrayItem(p, a);
            x[a] = cJSON_IsNumber(v) ? v->valuedouble : 0.0;
        }
        cJSON *o = cJSON_CreateObject();
        cJSON_AddItemToObject(o, "point", cJSON_CreateDoubleArray(x, 3));
        int inside = 1;
        for (int a = 0; a < 3; ++a) {
            inside &= x[a] >= s.domain_min[a] && x[a] <= s.domain_max[a];
        }
        cJSON_AddBoolToObject(o, "in_domain", inside);
        cJSON *objs = cJSON_AddArrayToObject(o, "objects");
        int mat = HEM_MATERIAL_VACUUM;
        for (int i = 0; i < s.n_shapes; ++i) {
            if (hem_shape_contains(&s.shapes[i], x)) {
                cJSON_AddItemToArray(objs, cJSON_CreateString(s.shapes[i].name));
                if (s.shapes[i].type != HEM_SHAPE_WIRE && s.shapes[i].type != HEM_SHAPE_SHEET) {
                    mat = s.shapes[i].material; /* later objects win */
                }
            }
        }
        cJSON_AddStringToObject(o, "material", s.materials[mat].name);
        cJSON_AddItemToArray(arr, o);
    }
    cJSON_AddStringToObject(r->data, "note",
                            "volume objects paint in order, later wins; wires and sheets act on "
                            "grid edges. material_slice on a job shows the discretised grid.");
    hem_scene_free(&s);
    return 0;
}

static int t_item_add(McpCall *c, const cJSON *args, McpResult *r) {
    return edit_scene(c, args, r, edit_add, mcp_arg_str(args, "list"));
}
static int t_item_update(McpCall *c, const cJSON *args, McpResult *r) {
    return edit_scene(c, args, r, edit_update, mcp_arg_str(args, "list"));
}
static int t_item_remove(McpCall *c, const cJSON *args, McpResult *r) {
    return edit_scene(c, args, r, edit_remove, "");
}

static int t_scene_save(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    const char *sid = scene_arg(args);
    const char *path = mcp_arg_str(args, "path");
    char abs[MCP_PATH_MAX] = "";
    char err[1024];
    if (path && mcp_out_path(srv, path, NULL, abs, sizeof abs, r) != 0) {
        return -1;
    }
    if (is_host(srv, sid)) {
        if (srv->host.save(srv->host.user, abs[0] ? abs : NULL, err, sizeof err) != 0) {
            return mcp_fail(r, "%s", err);
        }
        cJSON_AddStringToObject(r->data, "scene", srv->host.id);
        cJSON_AddStringToObject(r->data, "file", abs[0] ? abs : "(the app's file)");
        return 0;
    }
    HemScene s;
    char id[64];
    if (mcp_scene_read(srv, sid, &s, id, r) != 0) {
        return -1;
    }
    if (!abs[0]) {
        hem_mutex_lock(&srv->lock);
        McpScene *sc = find_scene(srv, id);
        if (sc && sc->path[0]) {
            snprintf(abs, sizeof abs, "%s", sc->path);
        }
        hem_mutex_unlock(&srv->lock);
        if (!abs[0]) {
            char name[96];
            snprintf(name, sizeof name, "%s.json", id);
            if (mcp_out_path(srv, NULL, name, abs, sizeof abs, r) != 0) {
                hem_scene_free(&s);
                return -1;
            }
        } else if (mcp_path(srv, abs, abs, sizeof abs, r) != 0) {
            hem_scene_free(&s);
            return -1;
        }
    }
    const int rc = hem_scene_save_json(&s, abs, err, sizeof err);
    hem_scene_free(&s);
    if (rc != 0) {
        return mcp_fail(r, "%s", err);
    }
    hem_mutex_lock(&srv->lock);
    McpScene *sc = find_scene(srv, id);
    if (sc) {
        snprintf(sc->path, sizeof sc->path, "%s", abs);
        sc->dirty = 0;
    }
    hem_mutex_unlock(&srv->lock);
    cJSON_AddStringToObject(r->data, "scene", id);
    cJSON_AddStringToObject(r->data, "file", abs);
    mcp_add_file_link(r, abs, "application/json", "saved scene");
    return 0;
}

static int t_scene_close(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    const char *id = scene_arg(args);
    if (!id) {
        return mcp_fail(r, "give the scene id to close");
    }
    if (is_host(srv, id)) {
        return mcp_fail(r, "the app's scene cannot be closed from here");
    }
    hem_mutex_lock(&srv->lock);
    McpScene *sc = find_scene(srv, id);
    if (sc) {
        mcp_scene_free(sc);
        const int i = (int)(sc - srv->scenes);
        memmove(sc, sc + 1, (size_t)(srv->n_scenes - i - 1) * sizeof *sc);
        srv->n_scenes--;
    }
    hem_mutex_unlock(&srv->lock);
    if (!sc) {
        return mcp_fail(r, "no scene '%s'", id);
    }
    cJSON_AddStringToObject(r->data, "closed", id);
    return 0;
}

/* ------------------------------------------------------------------ checks */

static const char *const k_level[] = {"info", "warning", "error"};
static const char *const k_fix[] = {"none", "add_source", "add_probe", "cell", "domain", "steps"};

static int t_scene_check(McpCall *c, const cJSON *args, McpResult *r) {
    HemScene s;
    char id[64];
    if (mcp_scene_read(c->srv, scene_arg(args), &s, id, r) != 0) {
        return -1;
    }
    HemCheckReport rep;
    hem_checks_run(&s, &rep);
    cJSON_AddStringToObject(r->data, "scene", id);
    cJSON *arr = cJSON_AddArrayToObject(r->data, "checks");
    for (int i = 0; i < rep.n; ++i) {
        const HemCheck *k = &rep.items[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "index", i);
        cJSON_AddStringToObject(o, "level", k_level[k->level]);
        cJSON_AddStringToObject(o, "text", k->text);
        if (k->fix != HEM_FIX_NONE) {
            cJSON_AddStringToObject(o, "fix", k_fix[k->fix]);
            cJSON_AddStringToObject(o, "fix_label", k->fix_label);
        }
        cJSON_AddItemToArray(arr, o);
    }
    int nodes[3];
    hem_scene_grid_nodes(&s, nodes);
    cJSON *e = cJSON_AddObjectToObject(r->data, "estimate");
    cJSON_AddNumberToObject(e, "nodes_with_pml", rep.nodes);
    cJSON_AddItemToObject(e, "domain_nodes", cJSON_CreateIntArray(nodes, 3));
    /* six f32 field arrays plus material indices; CPML adds its own share near the faces */
    cJSON_AddNumberToObject(e, "gpu_memory_mb_approx", rep.nodes * 40.0 / 1048576.0);
    cJSON_AddNumberToObject(e, "highest_frequency_hz", rep.f_hi);
    cJSON_AddNumberToObject(e, "cells_per_wavelength", rep.cells_per_wl);
    cJSON_AddNumberToObject(e, "simulated_time_s", rep.t_end);
    cJSON_AddNumberToObject(e, "time_needed_s", rep.t_need);
    cJSON_AddNumberToObject(e, "steps", (double)hem_scene_step_count(&s));
    cJSON_AddBoolToObject(r->data, "ready", rep.n == 0 || rep.items[0].level != HEM_CHECK_ERROR);
    hem_scene_free(&s);
    return 0;
}

/* Default dipole source / probe, the same as the app's Add buttons. */
static void domain_centre(const HemScene *s, double c[3], double ext[3]) {
    for (int i = 0; i < 3; ++i) {
        c[i] = 0.5 * (s->domain_min[i] + s->domain_max[i]);
        ext[i] = s->domain_max[i] - s->domain_min[i];
    }
}

static int t_scene_fix(McpCall *c, const cJSON *args, McpResult *r) {
    HemScene s;
    char id[64];
    if (mcp_scene_read(c->srv, scene_arg(args), &s, id, r) != 0) {
        return -1;
    }
    HemCheckReport rep;
    hem_checks_run(&s, &rep);
    double idx = 0.0;
    if (mcp_arg_num(args, "index", &idx, r) < 0) {
        hem_scene_free(&s);
        return -1;
    }
    if (idx < 0 || idx >= rep.n || rep.items[(int)idx].fix == HEM_FIX_NONE) {
        hem_scene_free(&s);
        return mcp_fail(r, "check %g has no fix (scene_check lists the checks)", idx);
    }
    const HemCheck k = rep.items[(int)idx];
    double ctr[3], ext[3];
    domain_centre(&s, ctr, ext);
    int rc = 0;
    if (k.fix == HEM_FIX_ADD_SOURCE) {
        HemSource src;
        memset(&src, 0, sizeof src);
        hem_scene_unique_name(&s, HEM_ITEM_SOURCE, "dipole", src.name);
        src.component = HEM_EZ;
        memcpy(src.position, ctr, sizeof ctr);
        src.wave.type = HEM_WAVE_GAUSSIAN;
        src.wave.amplitude = 1.0;
        src.wave.f_max = HEM_C0 / (10.0 * fmax(s.cell[0], fmax(s.cell[1], s.cell[2])));
        rc = hem_scene_add_source(&s, &src) < 0 ? -1 : 0;
    } else if (k.fix == HEM_FIX_ADD_PROBE) {
        HemProbe p;
        memset(&p, 0, sizeof p);
        hem_scene_unique_name(&s, HEM_ITEM_PROBE, "probe", p.name);
        p.component = HEM_EZ;
        memcpy(p.position, ctr, sizeof ctr);
        p.position[0] += 0.25 * ext[0];
        rc = hem_scene_add_probe(&s, &p) < 0 ? -1 : 0;
    } else {
        rc = hem_checks_apply_fix(&s, &k);
    }
    char *json = rc == 0 ? hem_scene_to_json(&s) : NULL;
    hem_scene_free(&s);
    if (!json) {
        return mcp_fail(r, "the fix could not be applied");
    }
    cJSON *doc = cJSON_Parse(json);
    free(json);
    char id2[64];
    cJSON *out = store(c->srv, id, doc, NULL, 0, id2, r);
    cJSON_Delete(doc);
    if (!out) {
        return -1;
    }
    cJSON_AddStringToObject(r->data, "applied", k.fix_label);
    summarise(r->data, id2, out);
    cJSON_Delete(out);
    return 0;
}

/* ------------------------------------------------------------------ meshes */

static int t_mesh_info(McpCall *c, const cJSON *args, McpResult *r) {
    char abs[MCP_PATH_MAX];
    if (mcp_path(c->srv, mcp_arg_str(args, "path"), abs, sizeof abs, r) != 0) {
        return -1;
    }
    char err[512];
    HemMesh *m = hem_mesh_load_stl(abs, err, sizeof err);
    if (!m) {
        return mcp_fail(r, "%s", err);
    }
    double lo[3], hi[3], size[3];
    hem_mesh_raw_bounds(m, lo, hi);
    for (int i = 0; i < 3; ++i) {
        size[i] = hi[i] - lo[i];
    }
    cJSON_AddStringToObject(r->data, "file", abs);
    cJSON_AddNumberToObject(r->data, "triangles", hem_mesh_triangle_count(m));
    cJSON_AddItemToObject(r->data, "bounds_min", cJSON_CreateDoubleArray(lo, 3));
    cJSON_AddItemToObject(r->data, "bounds_max", cJSON_CreateDoubleArray(hi, 3));
    cJSON_AddItemToObject(r->data, "size", cJSON_CreateDoubleArray(size, 3));
    cJSON_AddStringToObject(r->data, "note",
                            "bounds are in file units; set the object's scale (e.g. 0.001 for "
                            "mm) and translate to place it in metres");
    hem_mesh_release(m);
    return 0;
}

/* ------------------------------------------------------------------ table */

#define SCENE_PROP                                                                                 \
    "'scene':{'type':'string','description':'Scene id (default: the most recent scene)'}"
#define LIST_PROP                                                                                  \
    "'list':{'type':'string','enum':['materials','objects','sources','probes','monitors','ports'," \
    "'species','particle_sources','regions','physics','couplings','outputs','frames',"             \
    "'feature_types','features']}"

const McpTool mcp_tools_scene[] = {
    {"examples", "List example scenes",
     "List the example scenes that ship with HEM, with a short description of each. Open one "
     "with scene_open {example: name}.",
     "{'type':'object','properties':{}}", MCP_READ_ONLY | MCP_IDEMPOTENT, t_examples},
    {"options_schema", "Option schema",
     "Everything HEM can set, from the one option schema the app's editors and the scene "
     "loader also read: scene items and settings, materials and their physical groups "
     "(material.thermal, ...), the world model (world, region, physics, module.<kind>, "
     "coupling, output, frame, environment...) and the operators' parameters (op.*). For each "
     "set: id, title, location in the scene file (e.g. plane_wave, ports[], regions[]), a JSON "
     "schema with one property per key (label, help, unit, range, choices; nested sets "
     "included) and the options with their flags (animatable, readonly, advanced). set picks "
     "one by id; without it every set is listed. With scene, the option sets of that scene's "
     "custom features (feature.<name>) are listed too.",
     "{'type':'object','properties':{'set':{'type':'string'},'scene':{'type':'string'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, mcp_tool_options_schema},
    {"scene_new", "New scene",
     "Create an empty scene: a box-shaped domain with absorbing (CPML) walls and no objects. "
     "Add materials, objects, sources and probes with item_add.",
     "{'type':'object','properties':{"
     "'id':{'type':'string','description':'Scene id to use (default s1, s2, ...)'},"
     "'name':{'type':'string'},"
     "'size':{'description':'Domain size in metres, [x,y,z] or one number (default 0.1)'},"
     "'center':{'description':'Domain centre [x,y,z] in metres (default origin)'},"
     "'cell':{'description':'Cell size in metres, [dx,dy,dz] or one number (default size/50)'},"
     "'steps':{'type':'number','description':'Time steps (default 1000)'}}}",
     0, t_scene_new},
    {"scene_open", "Open scene",
     "Open a scene from a JSON file, from a bundled example, or from JSON text or an object in "
     "the scene format (resource hem://docs/scene-format). Returns its id and a summary.",
     "{'type':'object','properties':{"
     "'path':{'type':'string','description':'Scene file (.json)'},"
     "'example':{'type':'string','description':'Example name, see the examples tool'},"
     "'json':{'description':'Scene as an object or as JSON text'},"
     "'id':{'type':'string','description':'Scene id to use'},"
     "'include_json':{'type':'boolean','description':'Also return the full scene JSON'},"
     "'allow_outside_meshes':{'type':'boolean','default':false,'description':'Also load mesh "
     "files the scene or project names outside its own folder, for this open only (default: "
     "refused, the error names each file)'}}}",
     MCP_FILES, t_scene_open},
    {"scene_list", "List open scenes", "List the open scenes with a summary of each.",
     "{'type':'object','properties':{}}", MCP_READ_ONLY | MCP_IDEMPOTENT, t_scene_list},
    {"scene_get", "Get scene JSON",
     "The full scene in the scene format, as stored (normalised: defaults filled in, absolute "
     "mesh paths).",
     "{'type':'object','properties':{" SCENE_PROP "}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_scene_get},
    {"scene_set", "Replace scene",
     "Replace a scene with a complete new scene document. Rejected with the loader's message if "
     "it is not valid; the old scene is kept then.",
     "{'type':'object','properties':{" SCENE_PROP ",'json':{'description':'Scene object or "
     "JSON text'}},'required':['json']}",
     MCP_DESTRUCTIVE, t_scene_set},
    {"scene_patch", "Patch scene",
     "Change top-level parts of a scene with a JSON merge patch (RFC 7386): objects are merged "
     "key by key, arrays and values are replaced, null removes a key. Use it for domain, time "
     "(steps, and dft_decimation: \"auto\" or 1 to 1024, how often DFT monitors, far-field "
     "faces and photon detectors accumulate; null for auto), boundaries, pml, plane_wave, "
     "far_field, sparams, particles (store size, seed, static fields) and name; use item_add / "
     "item_update / item_remove for list entries. Returns the scene as stored.",
     "{'type':'object','properties':{" SCENE_PROP ",'patch':{'type':'object'}},"
     "'required':['patch']}",
     MCP_DESTRUCTIVE, t_scene_patch},
    {"item_add", "Add scene item",
     "Append a material, object, source, probe, monitor or port, written as an entry of that "
     "list in the scene format (for example {type:'sphere', material:'ceramic', center:[0,0,0], "
     "radius:0.01}). Unknown keys are ignored: the reply shows the item as stored.",
     "{'type':'object','properties':{" SCENE_PROP "," LIST_PROP
     ",'item':{'type':'object'}},'required':['list','item']}",
     0, t_item_add},
    {"item_update", "Update scene item",
     "Change one list entry, found by name or index, with a JSON merge patch (null removes a "
     "key). The reply shows the item as stored.",
     "{'type':'object','properties':{" SCENE_PROP "," LIST_PROP
     ",'name':{'type':'string'},'index':{'type':'integer'},'patch':{'type':'object'}},"
     "'required':['list','patch']}",
     MCP_DESTRUCTIVE, t_item_update},
    {"item_remove", "Remove scene item",
     "Remove one list entry, found by name or index. Materials still used by an object cannot "
     "be removed.",
     "{'type':'object','properties':{" SCENE_PROP "," LIST_PROP
     ",'name':{'type':'string'},'index':{'type':'integer'}},'required':['list']}",
     MCP_DESTRUCTIVE, t_item_remove},
    {"item_duplicate", "Duplicate scene item",
     "Copy a list entry (found by name or index) under a new name (given, or the next free "
     "numbered name), optionally changed by a merge patch, and append it.",
     "{'type':'object','properties':{" SCENE_PROP "," LIST_PROP
     ",'name':{'type':'string'},'index':{'type':'integer'},'new_name':{'type':'string'},"
     "'patch':{'type':'object'}},'required':['list']}",
     0, t_item_duplicate},
    {"waveform", "Evaluate a waveform",
     "Samples of an excitation over time and its band (where the spectrum is within 20 dB of "
     "its peak): a source or port of a scene by name, the plane wave (default), or an inline "
     "waveform object in the scene format.",
     "{'type':'object','properties':{" SCENE_PROP ",'source':{'type':'string'},"
     "'port':{'type':'string'},'waveform':{'type':'object'},"
     "'t_end':{'type':'number','description':'Seconds (default: the scene run time)'},"
     "'points':{'type':'integer','description':'Samples (default 500)'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_waveform},
    {"material_eps", "Material permittivity",
     "Complex relative permittivity of a material over frequency (dispersion poles and "
     "conductivity included), with loss tangent, refractive index, wavelength in the material "
     "and plane-wave attenuation. The material is a name in the scene or an inline material "
     "object.",
     "{'type':'object','properties':{" SCENE_PROP ",'material':{'description':'Name or object'},"
     "'frequencies':{'type':'array','items':{'type':'number'}},'f_min':{'type':'number'},"
     "'f_max':{'type':'number'},'points':{'type':'integer'}},'required':['material']}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_material_eps},
    {"geometry_at", "Objects at points",
     "Which objects contain each point and the material that wins there (before "
     "discretisation), and whether the point is inside the domain.",
     "{'type':'object','properties':{" SCENE_PROP ",'points':{'type':'array','items':{'type':"
     "'array','items':{'type':'number'}}}},'required':['points']}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_geometry_at},
    {"scene_save", "Save scene",
     "Write a scene to a JSON file: the given path, else the file it came from, else "
     "<id>.json in the output folder. Relative paths are relative to the output folder.",
     "{'type':'object','properties':{" SCENE_PROP ",'path':{'type':'string'}}}",
     MCP_FILES | MCP_DESTRUCTIVE, t_scene_save},
    {"scene_close", "Close scene", "Forget an open scene (unsaved changes are lost).",
     "{'type':'object','properties':{" SCENE_PROP "},'required':['scene']}", MCP_DESTRUCTIVE,
     t_scene_close},
    {"scene_check", "Check scene",
     "Plain-language checks before a run (nothing excites the fields, cells too coarse for the "
     "frequencies, objects too close to the absorbing boundary, run too short) with an index "
     "for scene_fix, plus an estimate of grid size, memory and run length.",
     "{'type':'object','properties':{" SCENE_PROP "}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_scene_check},
    {"scene_fix", "Apply suggested fix",
     "Apply the fix of one check from scene_check (add a source or probe, refine the cells, "
     "grow the domain, lengthen the run).",
     "{'type':'object','properties':{" SCENE_PROP
     ",'index':{'type':'integer','description':'Check index from scene_check'}},"
     "'required':['index']}",
     0, t_scene_fix},
    {"mesh_info", "STL mesh info",
     "Triangle count and bounding box (file units) of an STL file, to choose scale and "
     "translate before adding it as a mesh object.",
     "{'type':'object','properties':{'path':{'type':'string'}},'required':['path']}",
     MCP_READ_ONLY | MCP_IDEMPOTENT | MCP_FILES, t_mesh_info},
};
const int mcp_tools_scene_count = (int)(sizeof mcp_tools_scene / sizeof mcp_tools_scene[0]);
