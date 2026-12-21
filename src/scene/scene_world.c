/*
 * Schema version 2: material physics groups, the built-in material library and the world block.
 * docs/scene-format.md describes the format; data/materials/library.json is the library.
 */
#include "scene/scene_world.h"

#include "embed/library_json.h"
#include "embed/library_names.h"
#include "io/text_safe.h"
#include "schema/options.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_CONFIG_BYTES (1u << 20)

static int ferr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static int name_ok(const char *s, size_t max) {
    if (!s || !*s || strlen(s) >= max) {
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

/* "module.field" with both parts valid names. */
static int field_ok(const char *s) {
    if (!s || strlen(s) >= HEM_FIELD_NAME_MAX) {
        return 0;
    }
    const char *dot = strchr(s, '.');
    if (!dot || strchr(dot + 1, '.')) {
        return 0;
    }
    char mod[HEM_FIELD_NAME_MAX];
    memcpy(mod, s, (size_t)(dot - s));
    mod[dot - s] = 0;
    return name_ok(mod, HEM_NAME_MAX) && name_ok(dot + 1, HEM_NAME_MAX);
}

int hem_scene_number_or_value(const cJSON *obj, const char *key, double *out) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!it) {
        return 1;
    }
    if (cJSON_IsObject(it)) {
        it = cJSON_GetObjectItemCaseSensitive(it, "value");
    }
    if (!cJSON_IsNumber(it) || !isfinite(it->valuedouble)) {
        return -1;
    }
    *out = it->valuedouble;
    return 0;
}

/* ------------------------------------------------------------------ properties */

static int parse_property(const cJSON *it, HemProperty *p, const char *where, const char *key,
                          char *err, size_t n) {
    memset(p, 0, sizeof *p);
    if (cJSON_IsNumber(it)) {
        if (!isfinite(it->valuedouble)) {
            return ferr(err, n, "%s: '%s' must be finite", where, key);
        }
        p->n = 1;
        p->v[0] = it->valuedouble;
        return 0;
    }
    if (!cJSON_IsObject(it)) {
        return ferr(err, n, "%s: '%s' must be a number or an object", where, key);
    }
    const cJSON *T = cJSON_GetObjectItemCaseSensitive(it, "T");
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(it, "value");
    if (!T) {
        if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble)) {
            return ferr(err, n, "%s: '%s' needs a finite 'value'", where, key);
        }
        p->n = 1;
        p->v[0] = v->valuedouble;
        return 0;
    }
    if (!cJSON_IsArray(T) || !cJSON_IsArray(v) || cJSON_GetArraySize(T) != cJSON_GetArraySize(v) ||
        cJSON_GetArraySize(T) < 2 || cJSON_GetArraySize(T) > HEM_PROP_POINTS) {
        return ferr(err, n,
                    "%s: '%s' table needs arrays 'T' and 'value' of the same length, 2 to %d",
                    where, key, HEM_PROP_POINTS);
    }
    const int m = cJSON_GetArraySize(T);
    for (int i = 0; i < m; ++i) {
        const cJSON *ti = cJSON_GetArrayItem(T, i), *vi = cJSON_GetArrayItem(v, i);
        if (!cJSON_IsNumber(ti) || !cJSON_IsNumber(vi) || !isfinite(ti->valuedouble) ||
            !isfinite(vi->valuedouble)) {
            return ferr(err, n, "%s: '%s' table entries must be finite numbers", where, key);
        }
        p->T[i] = ti->valuedouble;
        p->v[i] = vi->valuedouble;
        if (p->T[i] < 0.0 || (i > 0 && !(p->T[i] > p->T[i - 1]))) {
            return ferr(err, n, "%s: '%s' temperatures must be >= 0 K and increasing", where, key);
        }
    }
    p->n = m;
    return 0;
}

double hem_property_eval(const HemProperty *p, double T) {
    if (!p || p->n <= 0) {
        return 0.0;
    }
    if (p->n == 1 || T <= p->T[0]) {
        return p->v[0];
    }
    const int last = p->n > HEM_PROP_POINTS ? HEM_PROP_POINTS - 1 : p->n - 1;
    if (T >= p->T[last]) {
        return p->v[last];
    }
    for (int i = 1; i <= last; ++i) {
        if (T <= p->T[i]) {
            const double w = (T - p->T[i - 1]) / (p->T[i] - p->T[i - 1]);
            return p->v[i - 1] + w * (p->v[i] - p->v[i - 1]);
        }
    }
    return p->v[last];
}

/* ------------------------------------------------------------------ material physics */

/* The groups and their keys come from the option sets (schema/options.c): the same description
 * the MCP tools and the app's editors use. */
static const struct {
    const char *group, *set;
    size_t flag; /* offset of the has_ flag */
} k_groups[] = {
    {"thermal", "material.thermal", offsetof(HemMaterialPhysics, has_thermal)},
    {"fluid", "material.fluid", offsetof(HemMaterialPhysics, has_fluid)},
    {"mechanical", "material.mechanical", offsetof(HemMaterialPhysics, has_mechanical)},
    {"acoustic", "material.acoustic", offsetof(HemMaterialPhysics, has_acoustic)},
    {"phase_change", "material.phase_change", offsetof(HemMaterialPhysics, has_phase_change)},
};

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* One group object: values into p; only keys present change anything. */
static int parse_group(const cJSON *g, const char *mat, const char *group, const HemOptionSet *set,
                       HemMaterialPhysics *p, char *err, size_t n) {
    char where[128];
    snprintf(where, sizeof where, "material '%s' %s", mat, group);
    if (!cJSON_IsObject(g)) {
        return ferr(err, n, "%s: must be an object", where);
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, g) {
        const char *key = it->string;
        if (!key) {
            continue;
        }
        const HemOption *o = hem_option_find(set, key);
        if (!o) {
            return ferr(err, n, "%s: unknown key '%s'", where, key);
        }
        if (o->type == HEM_OPT_PROPERTY) {
            if (parse_property(it, (HemProperty *)((char *)p + o->offset), where, key, err, n) !=
                0) {
                return -1;
            }
        } else if (o->type == HEM_OPT_NUMBER) {
            double v = 0.0;
            if (hem_scene_number_or_value(g, key, &v) != 0) {
                return ferr(err, n, "%s: '%s' must be a finite number", where, key);
            }
            memcpy((char *)p + o->offset, &v, sizeof v);
        } else if (o->type == HEM_OPT_ARRAY && !o->ref && o->offset != HEM_NO_OFFSET) {
            /* a short list of numbers kept in a double[max_count], zero after the last */
            const int cnt = cJSON_GetArraySize(it);
            if (!cJSON_IsArray(it) || cnt > o->max_count) {
                return ferr(err, n, "%s: '%s' must be a list of at most %d numbers", where, key,
                            o->max_count);
            }
            double vals[HEM_ACOUSTIC_POLES] = {0};
            for (int i = 0; i < cnt && i < HEM_ACOUSTIC_POLES; ++i) {
                const cJSON *e = cJSON_GetArrayItem(it, i);
                if (!cJSON_IsNumber(e) || !isfinite(e->valuedouble) || e->valuedouble < o->min ||
                    e->valuedouble > o->max || (o->min_open && e->valuedouble <= o->min)) {
                    return ferr(err, n, "%s: '%s'[%d] must be a number %g .. %g", where, key, i,
                                o->min, o->max);
                }
                vals[i] = e->valuedouble;
            }
            memcpy((char *)p + o->offset, vals, (size_t)o->max_count * sizeof(double));
        } else if (strcmp(key, "eos") == 0) {
            if (!cJSON_IsString(it)) {
                return ferr(err, n, "%s: 'eos' must be a string", where);
            }
            if (strcmp(it->valuestring, "incompressible") == 0) {
                p->eos = HEM_EOS_INCOMPRESSIBLE;
            } else if (strcmp(it->valuestring, "ideal_gas") == 0) {
                p->eos = HEM_EOS_IDEAL_GAS;
            } else {
                return ferr(err, n, "%s: unknown eos '%s' (incompressible, ideal_gas)", where,
                            it->valuestring);
            }
        }
    }
    return 0;
}

/* Every physics group of a material entry into p (which may hold library values to override).
 * 1 when any group was present, 0 when none, -1 on error. */
static int parse_physics_groups(const cJSON *m, const char *name, HemMaterialPhysics *p, char *err,
                                size_t n) {
    int any = 0;
    for (size_t i = 0; i < COUNT(k_groups); ++i) {
        const cJSON *g = cJSON_GetObjectItemCaseSensitive(m, k_groups[i].group);
        if (!g) {
            continue;
        }
        const HemOptionSet *set = hem_option_set_find(k_groups[i].set);
        if (!set || parse_group(g, name, k_groups[i].group, set, p, err, n) != 0) {
            return -1;
        }
        *(int *)((char *)p + k_groups[i].flag) = 1;
        any = 1;
    }
    return any;
}

/* ------------------------------------------------------------------ library */

static int library_find(const char *name, cJSON **root_out, const cJSON **entry) {
    cJSON *root = cJSON_Parse(hem_embed_library_json);
    *root_out = root;
    *entry = NULL;
    const cJSON *arr = root ? cJSON_GetObjectItemCaseSensitive(root, "materials") : NULL;
    const cJSON *it;
    int i = 0;
    cJSON_ArrayForEach(it, arr) {
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
        if (cJSON_IsString(nm) && name && strcmp(nm->valuestring, name) == 0) {
            *entry = it;
            return i;
        }
        ++i;
    }
    return -1;
}

/* The names come from a table generated from the library at build time
 * (cmake/LibraryNames.cmake): constant, so they live as long as the program without anything
 * filled at run time. */
int hem_material_library_count(void) {
    return hem_library_name_count;
}

const char *hem_material_library_name(int index) {
    return index >= 0 && index < hem_library_name_count ? hem_library_names[index] : NULL;
}

int hem_material_library_get(const char *name, HemMaterial *em, HemMaterialPhysics *phys, char *err,
                             size_t err_size) {
    cJSON *root = NULL;
    const cJSON *e = NULL;
    if (library_find(name, &root, &e) < 0) {
        cJSON_Delete(root);
        return ferr(err, err_size, "material library: no material '%s'", name ? name : "");
    }
    int rc = 0;
    if (em) {
        memset(em, 0, sizeof *em);
        snprintf(em->name, sizeof em->name, "%s", name);
        em->eps_r = 1.0;
        em->mu_r = 1.0;
        if (hem_scene_number_or_value(e, "eps_r", &em->eps_r) < 0 ||
            hem_scene_number_or_value(e, "mu_r", &em->mu_r) < 0 ||
            hem_scene_number_or_value(e, "sigma", &em->sigma) < 0) {
            rc = ferr(err, err_size, "material library: '%s' has a bad number", name);
        }
    }
    if (rc == 0 && phys) {
        memset(phys, 0, sizeof *phys);
        snprintf(phys->name, sizeof phys->name, "%s", name);
        if (parse_physics_groups(e, name, phys, err, err_size) < 0) {
            rc = -1;
        }
    }
    cJSON_Delete(root);
    return rc;
}

/* ------------------------------------------------------------------ scene access */

HemWorldScene *hem_scene_world(HemScene *s) {
    if (!s) {
        return NULL;
    }
    if (!s->world) {
        s->world = (HemWorldScene *)calloc(1, sizeof *s->world);
    }
    return s->world;
}

int hem_scene_has_world(const HemScene *s) {
    if (!s || !s->world) {
        return 0;
    }
    const HemWorldScene *w = s->world;
    if (w->n_regions || w->n_physics || w->n_couplings || w->n_outputs || w->end_time > 0.0 ||
        w->window > 0.0 || (w->playback_rate > 0.0 && w->playback_rate != 1.0) ||
        w->time_offset != 0.0 || w->auto_couplings || w->n_dismissed || hem_scene_frames_used(s)) {
        return 1;
    }
    for (int i = 0; i < w->n_materials; ++i) { /* physics of a material still in the scene */
        if (hem_scene_find_material(s, w->materials[i].name) >= 0) {
            return 1;
        }
    }
    return 0;
}

const HemMaterialPhysics *hem_scene_material_physics(const HemScene *s, const char *material) {
    if (!s || !s->world || !material) {
        return NULL;
    }
    for (int i = 0; i < s->world->n_materials; ++i) {
        if (strcmp(s->world->materials[i].name, material) == 0) {
            return &s->world->materials[i];
        }
    }
    return NULL;
}

int hem_scene_set_material_physics(HemScene *s, const HemMaterialPhysics *p) {
    if (!s || !p || !p->name[0]) {
        return -1;
    }
    HemWorldScene *w = hem_scene_world(s);
    if (!w) {
        return -1;
    }
    for (int i = 0; i < w->n_materials; ++i) {
        if (strcmp(w->materials[i].name, p->name) == 0) {
            w->materials[i] = *p;
            return 0;
        }
    }
    if (w->n_materials >= HEM_MAX_MATERIALS) {
        return -1;
    }
    HemMaterialPhysics *a = (HemMaterialPhysics *)realloc(
        w->materials, (size_t)(w->n_materials + 1) * sizeof *w->materials);
    if (!a) {
        return -1;
    }
    w->materials = a;
    w->materials[w->n_materials++] = *p;
    return 0;
}

void hem_scene_world_free(HemWorldScene *w) {
    if (!w) {
        return;
    }
    for (int i = 0; i < w->n_physics; ++i) {
        free(w->physics[i].config);
    }
    free(w->regions);
    free(w->physics);
    free(w->couplings);
    free(w->outputs);
    free(w->materials);
    free(w->dismissed);
    hem_scene_frames_free(w);
    free(w);
}

/* ------------------------------------------------------------------ parsing */

static const cJSON *array_of(const cJSON *root, const char *key, int max, char *err, size_t n,
                             int *bad) {
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(root, key);
    *bad = 0;
    if (!a) {
        return NULL;
    }
    if (!cJSON_IsArray(a)) {
        *bad = 1;
        ferr(err, n, "'%s' must be an array", key);
        return NULL;
    }
    if (cJSON_GetArraySize(a) > max) {
        *bad = 1;
        ferr(err, n, "'%s': at most %d entries", key, max);
        return NULL;
    }
    return a;
}

static int vec3_of(const cJSON *o, const char *key, double out[3], int required, const char *where,
                   char *err, size_t n) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!it) {
        return required ? ferr(err, n, "%s: missing '%s'", where, key) : 1;
    }
    if (cJSON_IsNumber(it) && isfinite(it->valuedouble)) {
        out[0] = out[1] = out[2] = it->valuedouble;
        return 0;
    }
    if (!cJSON_IsArray(it) || cJSON_GetArraySize(it) != 3) {
        return ferr(err, n, "%s: '%s' must be a number or 3 numbers", where, key);
    }
    for (int a = 0; a < 3; ++a) {
        const cJSON *v = cJSON_GetArrayItem(it, a);
        if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble)) {
            return ferr(err, n, "%s: '%s' must be 3 finite numbers", where, key);
        }
        out[a] = v->valuedouble;
    }
    return 0;
}

static int num_of(const cJSON *o, const char *key, double *out, const char *where, char *err,
                  size_t n) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!it) {
        return 1;
    }
    if (!cJSON_IsNumber(it) || !isfinite(it->valuedouble)) {
        return ferr(err, n, "%s: '%s' must be a finite number", where, key);
    }
    *out = it->valuedouble;
    return 0;
}

static const char *str_of(const cJSON *o, const char *key) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(it) ? it->valuestring : NULL;
}

static int wrong_type(const cJSON *o, const char *key) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(o, key);
    return it && !cJSON_IsString(it);
}

static int parse_regions(const cJSON *root, HemWorldScene *w, char *err, size_t n) {
    int bad = 0;
    const cJSON *a = array_of(root, "regions", HEM_MAX_REGIONS, err, n, &bad);
    if (bad) {
        return -1;
    }
    if (!a || cJSON_GetArraySize(a) == 0) {
        return 0;
    }
    w->regions = (HemRegionSpec *)calloc((size_t)cJSON_GetArraySize(a), sizeof *w->regions);
    if (!w->regions) {
        return ferr(err, n, "out of memory");
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, a) {
        HemRegionSpec *r = &w->regions[w->n_regions];
        const char *name = str_of(it, "name");
        if (!name_ok(name, HEM_NAME_MAX) || wrong_type(it, "name")) {
            return ferr(err, n, "region: 'name' must be letters, digits, _ or - (up to %d)",
                        HEM_NAME_MAX - 1);
        }
        snprintf(r->name, sizeof r->name, "%s", name);
        /* a region attached to an object takes the object's bounds (min / max then optional) */
        const char *ent = str_of(it, "entity");
        if (wrong_type(it, "entity") || (ent && ent[0] && !name_ok(ent, HEM_NAME_MAX))) {
            return ferr(err, n, "region '%s': 'entity' must name an object", name);
        }
        snprintf(r->entity, sizeof r->entity, "%s", ent ? ent : "");
        const int need = r->entity[0] ? 0 : 1;
        if (vec3_of(it, "min", r->min, need, name, err, n) < 0 ||
            vec3_of(it, "max", r->max, need, name, err, n) < 0 ||
            vec3_of(it, "cell", r->cell, 1, name, err, n) != 0) {
            return -1;
        }
        ++w->n_regions;
    }
    return 0;
}

static int parse_physics(const cJSON *root, HemWorldScene *w, char *err, size_t n) {
    int bad = 0;
    const cJSON *a = array_of(root, "physics", HEM_MAX_PHYSICS, err, n, &bad);
    if (bad) {
        return -1;
    }
    if (!a || cJSON_GetArraySize(a) == 0) {
        return 0;
    }
    w->physics = (HemPhysicsSpec *)calloc((size_t)cJSON_GetArraySize(a), sizeof *w->physics);
    if (!w->physics) {
        return ferr(err, n, "out of memory");
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, a) {
        HemPhysicsSpec *p = &w->physics[w->n_physics];
        const char *name = str_of(it, "name"), *kind = str_of(it, "kind");
        const char *region = str_of(it, "region");
        if (!cJSON_IsObject(it) || !name_ok(name, HEM_NAME_MAX) || !name_ok(kind, sizeof p->kind) ||
            (region && !name_ok(region, HEM_NAME_MAX)) || wrong_type(it, "region")) {
            return ferr(err, n,
                        "physics: each entry needs a 'name' and a 'kind' (letters, digits, "
                        "_ or -) and an optional 'region'");
        }
        snprintf(p->name, sizeof p->name, "%s", name);
        snprintf(p->kind, sizeof p->kind, "%s", kind);
        snprintf(p->region, sizeof p->region, "%s", region ? region : "domain");
        char *text = cJSON_PrintUnformatted(it);
        if (!text) {
            return ferr(err, n, "out of memory");
        }
        const size_t len = strlen(text);
        if (len > MAX_CONFIG_BYTES) {
            cJSON_free(text);
            return ferr(err, n, "physics '%s': configuration larger than %u bytes", name,
                        MAX_CONFIG_BYTES);
        }
        p->config = (char *)malloc(len + 1);
        if (!p->config) {
            cJSON_free(text);
            return ferr(err, n, "out of memory");
        }
        memcpy(p->config, text, len + 1);
        cJSON_free(text);
        ++w->n_physics;
    }
    return 0;
}

static int parse_couplings(const cJSON *root, HemWorldScene *w, char *err, size_t n) {
    int bad = 0;
    const cJSON *a = array_of(root, "couplings", HEM_MAX_COUPLINGS, err, n, &bad);
    if (bad) {
        return -1;
    }
    if (!a || cJSON_GetArraySize(a) == 0) {
        return 0;
    }
    w->couplings = (HemCouplingSpec *)calloc((size_t)cJSON_GetArraySize(a), sizeof *w->couplings);
    if (!w->couplings) {
        return ferr(err, n, "out of memory");
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, a) {
        HemCouplingSpec *c = &w->couplings[w->n_couplings];
        const char *from = str_of(it, "from"), *to = str_of(it, "to");
        if (!field_ok(from) || !field_ok(to)) {
            return ferr(err, n, "coupling: 'from' and 'to' must be fields as \"module.field\"");
        }
        snprintf(c->from, sizeof c->from, "%s", from);
        snprintf(c->to, sizeof c->to, "%s", to);
        const char *kind = str_of(it, "kind"), *tr = str_of(it, "transfer");
        if (wrong_type(it, "kind") || wrong_type(it, "transfer")) {
            return ferr(err, n, "coupling %s -> %s: 'kind' and 'transfer' are strings", from, to);
        }
        if (!kind || strcmp(kind, "direct") == 0) {
            c->kind = 0;
        } else if (strcmp(kind, "time_averaged") == 0) {
            c->kind = 1;
        } else if (strcmp(kind, "picard") == 0) {
            c->kind = 2;
        } else {
            return ferr(err, n,
                        "coupling %s -> %s: unknown kind '%s' (direct, time_averaged, "
                        "picard)",
                        from, to, kind);
        }
        if (!tr || strcmp(tr, "trilinear") == 0) {
            c->transfer = 0;
        } else if (strcmp(tr, "conservative") == 0) {
            c->transfer = 1;
        } else {
            return ferr(err, n,
                        "coupling %s -> %s: unknown transfer '%s' (trilinear, "
                        "conservative)",
                        from, to, tr);
        }
        double it_max = 0.0;
        if (num_of(it, "fill", &c->fill, from, err, n) < 0 ||
            num_of(it, "max_iterations", &it_max, from, err, n) < 0 ||
            num_of(it, "tolerance", &c->tolerance, from, err, n) < 0 ||
            num_of(it, "theta", &c->theta, from, err, n) < 0) {
            return -1;
        }
        if (it_max < 0.0 || it_max > 1000.0 || it_max != floor(it_max)) {
            return ferr(err, n, "coupling %s -> %s: 'max_iterations' must be 0 .. 1000", from, to);
        }
        c->max_iterations = (int)it_max;
        ++w->n_couplings;
    }
    return 0;
}

static int path_ok(const char *f) {
    if (!f || !*f || strlen(f) >= 256 || f[0] == '/' || f[0] == '\\' || strchr(f, ':')) {
        return 0;
    }
    /* no ".." component */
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

static int parse_outputs(const cJSON *root, HemWorldScene *w, char *err, size_t n) {
    int bad = 0;
    const cJSON *a = array_of(root, "outputs", HEM_MAX_OUTPUTS, err, n, &bad);
    if (bad) {
        return -1;
    }
    if (!a || cJSON_GetArraySize(a) == 0) {
        return 0;
    }
    w->outputs = (HemOutputSpec *)calloc((size_t)cJSON_GetArraySize(a), sizeof *w->outputs);
    if (!w->outputs) {
        return ferr(err, n, "out of memory");
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, a) {
        HemOutputSpec *o = &w->outputs[w->n_outputs];
        const char *field = str_of(it, "field"), *kind = str_of(it, "kind");
        const char *file = str_of(it, "file");
        if (!field_ok(field)) {
            return ferr(err, n, "output: 'field' must be \"module.field\"");
        }
        snprintf(o->field, sizeof o->field, "%s", field);
        if (!kind || (strcmp(kind, "series") != 0 && strcmp(kind, "slice") != 0 &&
                      strcmp(kind, "volume") != 0)) {
            return ferr(err, n, "output %s: 'kind' must be series, slice or volume", field);
        }
        snprintf(o->kind, sizeof o->kind, "%s", kind);
        if (!path_ok(file)) {
            return ferr(err, n,
                        "output %s: 'file' must be a relative path inside the output "
                        "folder (no '..', no drive or root)",
                        field);
        }
        snprintf(o->file, sizeof o->file, "%s", file);
        if (num_of(it, "every", &o->every, field, err, n) < 0) {
            return -1;
        }
        if (strcmp(kind, "series") == 0 && vec3_of(it, "at", o->at, 1, field, err, n) != 0) {
            return -1;
        }
        if (strcmp(kind, "slice") == 0) {
            const char *axis = str_of(it, "axis");
            if (!axis || strlen(axis) != 1 || axis[0] < 'x' || axis[0] > 'z') {
                return ferr(err, n, "output %s: slice 'axis' must be x, y or z", field);
            }
            o->axis = axis[0] - 'x';
            if (num_of(it, "position", &o->position, field, err, n) != 0) {
                return ferr(err, n, "output %s: slice needs a 'position'", field);
            }
        }
        ++w->n_outputs;
    }
    return 0;
}

int hem_scene_region_bounds(const HemScene *s, const HemRegionSpec *r, double lo[3], double hi[3]) {
    if (!r->entity[0]) {
        memcpy(lo, r->min, sizeof r->min);
        memcpy(hi, r->max, sizeof r->max);
        return 0;
    }
    for (int k = 0; s && k < s->n_shapes; ++k) {
        if (strcmp(s->shapes[k].name, r->entity) == 0) {
            hem_shape_bounds(&s->shapes[k], lo, hi);
            return 0;
        }
    }
    return -1;
}

/* Regions attached to an object take its bounds (kept as a cache; the bounds are derived again
 * by hem_scene_region_bounds wherever they are used, so they follow later edits of the object). */
static int attach_regions(const HemScene *s, HemWorldScene *w, char *err, size_t n) {
    for (int i = 0; i < w->n_regions; ++i) {
        HemRegionSpec *r = &w->regions[i];
        double lo[3], hi[3];
        if (hem_scene_region_bounds(s, r, lo, hi) != 0) {
            return ferr(err, n, "region '%s': no object '%s' to attach to", r->name, r->entity);
        }
        memcpy(r->min, lo, sizeof lo);
        memcpy(r->max, hi, sizeof hi);
    }
    return 0;
}

double hem_world_playback_time(const HemWorldScene *w, double t) {
    const double rate = w && w->playback_rate > 0.0 ? w->playback_rate : 1.0;
    return (w ? w->time_offset : 0.0) + t / rate;
}

double hem_world_simulation_time(const HemWorldScene *w, double t) {
    const double rate = w && w->playback_rate > 0.0 ? w->playback_rate : 1.0;
    return (t - (w ? w->time_offset : 0.0)) * rate;
}

int hem_scene_world_parse(const cJSON *root, HemScene *s, char *err, size_t n) {
    HemWorldScene *w = hem_scene_world(s);
    if (!w) {
        return ferr(err, n, "out of memory");
    }
    const cJSON *wo = cJSON_GetObjectItemCaseSensitive(root, "world");
    if (wo) {
        if (!cJSON_IsObject(wo)) {
            return ferr(err, n, "'world' must be an object");
        }
        if (num_of(wo, "end_time", &w->end_time, "world", err, n) < 0 ||
            num_of(wo, "window", &w->window, "world", err, n) < 0 ||
            num_of(wo, "playback_rate", &w->playback_rate, "world", err, n) < 0 ||
            num_of(wo, "time_offset", &w->time_offset, "world", err, n) < 0) {
            return -1;
        }
        const cJSON *ac = cJSON_GetObjectItemCaseSensitive(wo, "auto_couplings");
        if (ac && !cJSON_IsBool(ac)) {
            return ferr(err, n, "world: 'auto_couplings' must be true or false");
        }
        w->auto_couplings = !ac ? 0 : cJSON_IsTrue(ac) ? 1 : 2;
        const cJSON *dl = cJSON_GetObjectItemCaseSensitive(wo, "dismissed");
        if (dl) {
            if (!cJSON_IsArray(dl) || cJSON_GetArraySize(dl) > HEM_MAX_DISMISSED) {
                return ferr(err, n, "world: 'dismissed' must be a list of at most %d entries",
                            HEM_MAX_DISMISSED);
            }
            free(w->dismissed);
            w->n_dismissed = 0;
            w->dismissed = (char(*)[HEM_DISMISSED_MAX])calloc(
                (size_t)(cJSON_GetArraySize(dl) > 0 ? cJSON_GetArraySize(dl) : 1),
                HEM_DISMISSED_MAX);
            if (!w->dismissed) {
                return ferr(err, n, "out of memory");
            }
            const cJSON *it;
            cJSON_ArrayForEach(it, dl) {
                const cJSON *id = cJSON_GetObjectItemCaseSensitive(it, "id");
                const cJSON *key = cJSON_GetObjectItemCaseSensitive(it, "key");
                if (!cJSON_IsString(id) || !id->valuestring[0] || strchr(id->valuestring, '|') ||
                    (key && !cJSON_IsString(key)) ||
                    strlen(id->valuestring) + 2 + (key ? strlen(key->valuestring) : 1) >
                        HEM_DISMISSED_MAX) {
                    return ferr(err, n,
                                "world: each 'dismissed' entry is {id, key} with an id of at most "
                                "%d characters and no '|'",
                                HEM_DISMISSED_MAX - 20);
                }
                snprintf(w->dismissed[w->n_dismissed++], HEM_DISMISSED_MAX, "%s|%s",
                         id->valuestring, key ? key->valuestring : "-");
            }
        }
    }
    if (parse_regions(root, w, err, n) != 0 || attach_regions(s, w, err, n) != 0 ||
        parse_physics(root, w, err, n) != 0 || parse_couplings(root, w, err, n) != 0 ||
        parse_outputs(root, w, err, n) != 0 || hem_scene_frames_parse(root, s, err, n) != 0) {
        return -1;
    }
    /* material physics groups (and the library's, for materials taken from it) */
    const cJSON *mats = cJSON_GetObjectItemCaseSensitive(root, "materials");
    const cJSON *m;
    cJSON_ArrayForEach(m, mats) {
        const char *name = str_of(m, "name");
        if (!name) {
            continue; /* the electromagnetic loader reports it */
        }
        HemMaterialPhysics p;
        memset(&p, 0, sizeof p);
        int have = 0;
        const char *lib = str_of(m, "library");
        if (lib) {
            if (hem_material_library_get(lib, NULL, &p, err, n) != 0) {
                return -1;
            }
            have = p.has_thermal || p.has_fluid || p.has_mechanical || p.has_acoustic ||
                   p.has_phase_change;
        }
        hem_utf8_copy(p.name, sizeof p.name, name); /* cut as the material name is */
        const int r = parse_physics_groups(m, name, &p, err, n);
        if (r < 0) {
            return -1;
        }
        if ((have || r > 0) && hem_scene_set_material_physics(s, &p) != 0) {
            return ferr(err, n, "material '%s': too many materials with physics", name);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ validation */

static int prop_check(const HemProperty *p, double lo, double hi, int lo_open, const char *mat,
                      const char *key, char *err, size_t n) {
    for (int i = 0; i < p->n && i < HEM_PROP_POINTS; ++i) {
        const double v = p->v[i];
        if (!isfinite(v) || (lo_open ? !(v > lo) : !(v >= lo)) || v > hi) {
            return ferr(err, n, "material '%s': %s = %g is out of range", mat, key, v);
        }
    }
    return 0;
}

static int region_ok(const HemScene *s, const HemRegionSpec *r, char *err, size_t n) {
    double lo[3], hi[3];
    if (hem_scene_region_bounds(s, r, lo, hi) != 0) {
        return ferr(err, n, "region '%s': no object '%s' to attach to", r->name, r->entity);
    }
    double total = 1.0;
    for (int a = 0; a < 3; ++a) {
        if (!(hi[a] > lo[a]) || !(r->cell[a] > 0.0)) {
            return ferr(err, n, "region '%s': max must exceed min and cells must be positive",
                        r->name);
        }
        const double cells = ceil((hi[a] - lo[a]) / r->cell[a] - 1e-9);
        if (cells > HEM_MAX_GRID_NODES - 1) {
            return ferr(err, n, "region '%s': more than %d cells along an axis", r->name,
                        HEM_MAX_GRID_NODES - 1);
        }
        total *= cells + 1.0;
    }
    if (total > HEM_MAX_GRID_TOTAL) {
        return ferr(err, n, "region '%s': more than %d nodes", r->name, HEM_MAX_GRID_TOTAL);
    }
    return 0;
}

static int find_physics(const HemWorldScene *w, const char *field) {
    const char *dot = strchr(field, '.');
    const size_t len = dot ? (size_t)(dot - field) : strlen(field);
    for (int i = 0; i < w->n_physics; ++i) {
        if (strlen(w->physics[i].name) == len && strncmp(w->physics[i].name, field, len) == 0) {
            return i;
        }
    }
    return -1;
}

int hem_scene_world_validate(const HemScene *s, char *err, size_t n) {
    const HemWorldScene *w = s->world;
    if (!w) {
        return 0;
    }
    if (!(w->playback_rate >= 0.0) || !isfinite(w->playback_rate) || !isfinite(w->time_offset)) {
        return ferr(err, n, "world: 'playback_rate' must be > 0 and 'time_offset' finite");
    }
    if (!(w->end_time >= 0.0) || !(w->window >= 0.0) || !isfinite(w->end_time) ||
        !isfinite(w->window)) {
        return ferr(err, n, "world: 'end_time' and 'window' must be >= 0");
    }
    if (w->n_regions > HEM_MAX_REGIONS || w->n_physics > HEM_MAX_PHYSICS ||
        w->n_couplings > HEM_MAX_COUPLINGS || w->n_outputs > HEM_MAX_OUTPUTS) {
        return ferr(err, n, "world: too many regions, physics, couplings or outputs");
    }
    for (int i = 0; i < w->n_regions; ++i) {
        if (strcmp(w->regions[i].name, "domain") == 0) {
            return ferr(err, n, "region 'domain' is the electromagnetic domain: pick another name");
        }
        if (region_ok(s, &w->regions[i], err, n) != 0) {
            return -1;
        }
        for (int j = 0; j < i; ++j) {
            if (strcmp(w->regions[i].name, w->regions[j].name) == 0) {
                return ferr(err, n, "region '%s' is defined twice", w->regions[i].name);
            }
        }
    }
    for (int i = 0; i < w->n_physics; ++i) {
        const HemPhysicsSpec *p = &w->physics[i];
        int found = strcmp(p->region, "domain") == 0;
        for (int r = 0; r < w->n_regions && !found; ++r) {
            found = strcmp(w->regions[r].name, p->region) == 0;
        }
        if (!found) {
            return ferr(err, n, "physics '%s': no region '%s'", p->name, p->region);
        }
        for (int j = 0; j < i; ++j) {
            if (strcmp(p->name, w->physics[j].name) == 0) {
                return ferr(err, n, "physics '%s' is defined twice", p->name);
            }
        }
        /* a known kind's options are checked against its option set */
        char sid[64];
        snprintf(sid, sizeof sid, "module.%s", p->kind);
        const HemOptionSet *ms = hem_option_set_find(sid);
        if (ms && p->config) {
            cJSON *cfg = cJSON_Parse(p->config);
            char where[96];
            snprintf(where, sizeof where, "physics '%s'", p->name);
            const int bad = !cfg || hem_option_check(ms, cfg, where, err, n) != 0;
            cJSON_Delete(cfg);
            if (bad) {
                return -1;
            }
        }
    }
    for (int i = 0; i < w->n_couplings; ++i) {
        const HemCouplingSpec *c = &w->couplings[i];
        if (find_physics(w, c->from) < 0 || find_physics(w, c->to) < 0) {
            return ferr(err, n, "coupling %s -> %s: both ends must name a physics module", c->from,
                        c->to);
        }
        if (find_physics(w, c->from) == find_physics(w, c->to)) {
            return ferr(err, n, "coupling %s -> %s: a module cannot feed itself", c->from, c->to);
        }
        if (c->kind < 0 || c->kind > 2 || c->transfer < 0 || c->transfer > 1 ||
            !isfinite(c->fill) || !(c->tolerance >= 0.0) || !(c->theta >= 0.0) || c->theta > 1.0 ||
            c->max_iterations < 0 || c->max_iterations > 1000) {
            return ferr(err, n,
                        "coupling %s -> %s: bad kind, transfer, fill, tolerance, theta "
                        "or iterations",
                        c->from, c->to);
        }
    }
    for (int i = 0; i < w->n_outputs; ++i) {
        const HemOutputSpec *o = &w->outputs[i];
        if (find_physics(w, o->field) < 0) {
            return ferr(err, n, "output %s: no physics module of that name", o->field);
        }
        if (!(o->every >= 0.0) || !isfinite(o->every) || !path_ok(o->file)) {
            return ferr(err, n, "output %s: bad 'every' or 'file'", o->field);
        }
    }
    for (int i = 0; i < w->n_materials; ++i) {
        const HemMaterialPhysics *p = &w->materials[i];
        const char *m = p->name;
        for (size_t gi = 0; gi < COUNT(k_groups); ++gi) {
            const HemOptionSet *set = hem_option_set_find(k_groups[gi].set);
            for (int k = 0; set && k < set->count; ++k) {
                const HemOption *o = &set->options[k];
                if (o->type == HEM_OPT_PROPERTY &&
                    prop_check((const HemProperty *)((const char *)p + o->offset), o->min, o->max,
                               o->min_open, m, o->key, err, n) != 0) {
                    return -1;
                }
                if (o->type == HEM_OPT_NUMBER) {
                    double v;
                    memcpy(&v, (const char *)p + o->offset, sizeof v);
                    if (!isfinite(v) || v < o->min || v > o->max) {
                        return ferr(err, n, "material '%s': %s = %g is out of range %g .. %g", m,
                                    o->key, v, o->min, o->max);
                    }
                }
            }
        }
        const double sc[4] = {p->melting_point, p->latent_fusion, p->boiling_point,
                              p->latent_vaporization};
        for (int k = 0; k < 4; ++k) {
            if (!(sc[k] >= 0.0) || !isfinite(sc[k])) {
                return ferr(err, n, "material '%s': phase change values must be >= 0", m);
            }
        }
        if (p->eos == HEM_EOS_IDEAL_GAS && (!(p->molar_mass > 0.0) || !(p->gamma > 1.0))) {
            return ferr(err, n, "material '%s': an ideal gas needs molar_mass > 0 and gamma > 1",
                        m);
        }
        if (!(p->surface_tension >= 0.0) || !isfinite(p->molar_mass) || !isfinite(p->gamma)) {
            return ferr(err, n, "material '%s': bad fluid values", m);
        }
    }
    return hem_scene_frames_validate(s, err, n);
}

/* ------------------------------------------------------------------ writing */

static void put_prop(cJSON *o, const char *key, const HemProperty *p) {
    if (p->n <= 0) {
        return;
    }
    if (p->n == 1) {
        cJSON_AddNumberToObject(o, key, p->v[0]);
        return;
    }
    const int m = p->n > HEM_PROP_POINTS ? HEM_PROP_POINTS : p->n;
    cJSON *t = cJSON_AddObjectToObject(o, key);
    cJSON_AddItemToObject(t, "T", cJSON_CreateDoubleArray(p->T, m));
    cJSON_AddItemToObject(t, "value", cJSON_CreateDoubleArray(p->v, m));
}

/* The values of one group, in the order of its option set. Density is shared: it is written
 * only where `with_density`. */
static void put_group(cJSON *g, const HemMaterialPhysics *p, const HemOptionSet *set,
                      int with_density) {
    for (int k = 0; set && k < set->count; ++k) {
        const HemOption *o = &set->options[k];
        if (strcmp(o->key, "density") == 0 && !with_density) {
            continue;
        }
        if (o->type == HEM_OPT_PROPERTY) {
            put_prop(g, o->key, (const HemProperty *)((const char *)p + o->offset));
        } else if (o->type == HEM_OPT_NUMBER) {
            double v;
            memcpy(&v, (const char *)p + o->offset, sizeof v);
            if (v != 0.0) {
                cJSON_AddNumberToObject(g, o->key, v);
            }
        } else if (o->type == HEM_OPT_ARRAY && !o->ref && o->offset != HEM_NO_OFFSET) {
            double vals[HEM_ACOUSTIC_POLES] = {0};
            memcpy(vals, (const char *)p + o->offset, (size_t)o->max_count * sizeof(double));
            int cnt = o->max_count;
            while (cnt > 0 && vals[cnt - 1] == 0.0) {
                --cnt;
            }
            if (cnt > 0) {
                cJSON_AddItemToObject(g, o->key, cJSON_CreateDoubleArray(vals, cnt));
            }
        } else if (strcmp(o->key, "eos") == 0 && p->eos != HEM_EOS_NONE) {
            cJSON_AddStringToObject(g, "eos",
                                    p->eos == HEM_EOS_IDEAL_GAS ? "ideal_gas" : "incompressible");
        }
    }
}

void hem_scene_material_write_physics(cJSON *mo, const HemScene *s, const char *name) {
    const HemMaterialPhysics *p = hem_scene_material_physics(s, name);
    if (!p) {
        return;
    }
    /* density is shared: written in every group present that has it (the loader reads any;
     * property.set keeps them equal), so it reads back in the group it was set in */
    for (size_t i = 0; i < COUNT(k_groups); ++i) {
        if (!*(const int *)((const char *)p + k_groups[i].flag)) {
            continue;
        }
        const HemOptionSet *set = hem_option_set_find(k_groups[i].set);
        put_group(cJSON_AddObjectToObject(mo, k_groups[i].group), p, set,
                  hem_option_find(set, "density") != NULL);
    }
}

void hem_scene_world_write(cJSON *root, const HemScene *s) {
    const HemWorldScene *w = s->world;
    if (!w || !hem_scene_has_world(s)) {
        return;
    }
    static const char *const kinds[3] = {"direct", "time_averaged", "picard"};
    static const char *const transfers[2] = {"trilinear", "conservative"};
    hem_scene_frames_write(root, s);
    if (w->end_time > 0.0 || w->window > 0.0 ||
        (w->playback_rate > 0.0 && w->playback_rate != 1.0) || w->time_offset != 0.0 ||
        w->auto_couplings || w->n_dismissed) {
        cJSON *o = cJSON_AddObjectToObject(root, "world");
        if (w->end_time > 0.0) {
            cJSON_AddNumberToObject(o, "end_time", w->end_time);
        }
        if (w->window > 0.0) {
            cJSON_AddNumberToObject(o, "window", w->window);
        }
        if (w->playback_rate > 0.0 && w->playback_rate != 1.0) {
            cJSON_AddNumberToObject(o, "playback_rate", w->playback_rate);
        }
        if (w->time_offset != 0.0) {
            cJSON_AddNumberToObject(o, "time_offset", w->time_offset);
        }
        if (w->auto_couplings) {
            cJSON_AddBoolToObject(o, "auto_couplings", w->auto_couplings == 1);
        }
        if (w->n_dismissed) {
            cJSON *a = cJSON_AddArrayToObject(o, "dismissed");
            for (int i = 0; i < w->n_dismissed; ++i) {
                const char *d = w->dismissed[i];
                const char *bar = strchr(d, '|');
                cJSON *e = cJSON_CreateObject();
                char id[HEM_DISMISSED_MAX];
                snprintf(id, sizeof id, "%.*s", (int)(bar ? bar - d : (long)strlen(d)), d);
                cJSON_AddStringToObject(e, "id", id);
                cJSON_AddStringToObject(e, "key", bar ? bar + 1 : "-");
                cJSON_AddItemToArray(a, e);
            }
        }
    }
    if (w->n_regions) {
        cJSON *a = cJSON_AddArrayToObject(root, "regions");
        for (int i = 0; i < w->n_regions; ++i) {
            const HemRegionSpec *r = &w->regions[i];
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", r->name);
            if (r->entity[0]) {
                cJSON_AddStringToObject(o, "entity", r->entity); /* bounds follow the object */
            } else {
                cJSON_AddItemToObject(o, "min", cJSON_CreateDoubleArray(r->min, 3));
                cJSON_AddItemToObject(o, "max", cJSON_CreateDoubleArray(r->max, 3));
            }
            cJSON_AddItemToObject(o, "cell", cJSON_CreateDoubleArray(r->cell, 3));
            if (r->frame[0]) {
                cJSON_AddStringToObject(o, "frame", r->frame);
            }
            cJSON_AddItemToArray(a, o);
        }
    }
    if (w->n_physics) {
        cJSON *a = cJSON_AddArrayToObject(root, "physics");
        for (int i = 0; i < w->n_physics; ++i) {
            cJSON *o = w->physics[i].config ? cJSON_Parse(w->physics[i].config) : NULL;
            if (!cJSON_IsObject(o)) {
                cJSON_Delete(o);
                o = cJSON_CreateObject();
            }
            /* the parsed fields win over whatever the stored text says; a key given twice
             * goes with every copy, or the one left would be read back instead */
            static const char *const k_own[] = {"name", "kind", "region"};
            for (size_t k = 0; k < sizeof k_own / sizeof k_own[0]; ++k) {
                while (cJSON_GetObjectItemCaseSensitive(o, k_own[k])) {
                    cJSON_DeleteItemFromObjectCaseSensitive(o, k_own[k]);
                }
            }
            cJSON_AddStringToObject(o, "name", w->physics[i].name);
            cJSON_AddStringToObject(o, "kind", w->physics[i].kind);
            cJSON_AddStringToObject(o, "region", w->physics[i].region);
            cJSON_AddItemToArray(a, o);
        }
    }
    if (w->n_couplings) {
        cJSON *a = cJSON_AddArrayToObject(root, "couplings");
        for (int i = 0; i < w->n_couplings; ++i) {
            const HemCouplingSpec *c = &w->couplings[i];
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "from", c->from);
            cJSON_AddStringToObject(o, "to", c->to);
            cJSON_AddStringToObject(o, "kind", kinds[c->kind >= 0 && c->kind < 3 ? c->kind : 0]);
            cJSON_AddStringToObject(
                o, "transfer", transfers[c->transfer >= 0 && c->transfer < 2 ? c->transfer : 0]);
            if (c->fill != 0.0) {
                cJSON_AddNumberToObject(o, "fill", c->fill);
            }
            if (c->max_iterations) {
                cJSON_AddNumberToObject(o, "max_iterations", c->max_iterations);
            }
            if (c->tolerance != 0.0) {
                cJSON_AddNumberToObject(o, "tolerance", c->tolerance);
            }
            if (c->theta != 0.0) {
                cJSON_AddNumberToObject(o, "theta", c->theta);
            }
            cJSON_AddItemToArray(a, o);
        }
    }
    if (w->n_outputs) {
        static const char *const axes[3] = {"x", "y", "z"};
        cJSON *a = cJSON_AddArrayToObject(root, "outputs");
        for (int i = 0; i < w->n_outputs; ++i) {
            const HemOutputSpec *o = &w->outputs[i];
            cJSON *j = cJSON_CreateObject();
            cJSON_AddStringToObject(j, "field", o->field);
            cJSON_AddStringToObject(j, "kind", o->kind);
            cJSON_AddStringToObject(j, "file", o->file);
            if (o->every != 0.0) {
                cJSON_AddNumberToObject(j, "every", o->every);
            }
            if (strcmp(o->kind, "series") == 0) {
                cJSON_AddItemToObject(j, "at", cJSON_CreateDoubleArray(o->at, 3));
            } else if (strcmp(o->kind, "slice") == 0) {
                cJSON_AddStringToObject(j, "axis", axes[o->axis >= 0 && o->axis < 3 ? o->axis : 0]);
                cJSON_AddNumberToObject(j, "position", o->position);
            }
            cJSON_AddItemToArray(a, j);
        }
    }
}
