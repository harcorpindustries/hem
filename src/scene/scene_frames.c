/*
 * Scene format version 2: reference frames, the environment, and placing regions and objects in
 * frames. Checked against the option sets of schema/sets_world.c ("frame", "environment" and its
 * sub-sets, "object", "region"), so the format, the MCP tools and the editors agree.
 */
#include "scene/scene_world.h"

#include "io/text_safe.h"
#include "schema/options.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ferr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static const char *str_of(const cJSON *o, const char *key, const char *def) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(it) ? it->valuestring : def;
}

static double num_of(const cJSON *o, const char *key, double def) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(it) ? it->valuedouble : def;
}

/* vec3 already checked by the option set: a number or 3 numbers */
static void vec_of(const cJSON *o, const char *key, double out[3], double d0, double d1,
                   double d2) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(o, key);
    if (cJSON_IsNumber(it)) {
        out[0] = out[1] = out[2] = it->valuedouble;
    } else if (cJSON_IsArray(it) && cJSON_GetArraySize(it) == 3) {
        for (int a = 0; a < 3; ++a) {
            out[a] = cJSON_GetArrayItem(it, a)->valuedouble;
        }
    } else {
        out[0] = d0;
        out[1] = d1;
        out[2] = d2;
    }
}

static int choice(const char *v, const char *const *names, int count) {
    for (int i = 0; v && i < count; ++i) {
        if (strcmp(v, names[i]) == 0) {
            return i;
        }
    }
    return 0;
}

static const char *const k_frame_kinds[] = {"fixed", "rotating", "moving", "enu"};
static const char *const k_gravity[] = {"none", "uniform", "point_mass"};
static const char *const k_magnetic[] = {"none", "uniform", "dipole"};

static double def_of(const char *set, const char *key) {
    const HemOption *o = hem_option_find(hem_option_set_find(set), key);
    return o ? o->def : 0.0;
}

/* ------------------------------------------------------------------ parsing */

int hem_scene_frames_parse(const cJSON *root, HemScene *s, char *err, size_t n) {
    HemWorldScene *w = hem_scene_world(s);
    if (!w) {
        return ferr(err, n, "out of memory");
    }
    /* frames */
    const cJSON *fa = cJSON_GetObjectItemCaseSensitive(root, "frames");
    if (fa) {
        if (!cJSON_IsArray(fa) || cJSON_GetArraySize(fa) > HEM_MAX_FRAMES) {
            return ferr(err, n, "'frames' must be an array of at most %d frames", HEM_MAX_FRAMES);
        }
        const HemOptionSet *set = hem_option_set_find("frame");
        w->frames = (HemFrameSpec *)calloc((size_t)cJSON_GetArraySize(fa) + 1, sizeof *w->frames);
        if (!w->frames) {
            return ferr(err, n, "out of memory");
        }
        const cJSON *it;
        cJSON_ArrayForEach(it, fa) {
            if (hem_option_check(set, it, "frame", err, n) != 0) {
                return -1;
            }
            HemFrameSpec *f = &w->frames[w->n_frames];
            hem_utf8_copy(f->name, sizeof f->name, str_of(it, "name", ""));
            hem_utf8_copy(f->parent, sizeof f->parent, str_of(it, "parent", ""));
            f->kind = choice(str_of(it, "kind", "fixed"), k_frame_kinds, 4);
            vec_of(it, "origin", f->origin, 0, 0, 0);
            vec_of(it, "rotation_axis", f->rotation_axis, 0, 0, 1);
            f->rotation_angle = num_of(it, "rotation_angle", 0.0);
            vec_of(it, "axis", f->axis, 0, 0, 1);
            f->rate = num_of(it, "rate", 0.0);
            vec_of(it, "velocity", f->velocity, 0, 0, 0);
            f->epoch = num_of(it, "epoch", 0.0);
            f->lat = num_of(it, "lat", 0.0);
            f->lon = num_of(it, "lon", 0.0);
            f->height = num_of(it, "height", 0.0);
            f->equatorial_radius =
                num_of(it, "equatorial_radius", def_of("frame", "equatorial_radius"));
            f->flattening = num_of(it, "flattening", def_of("frame", "flattening"));
            ++w->n_frames;
        }
    }
    /* the environment */
    const cJSON *env = cJSON_GetObjectItemCaseSensitive(root, "environment");
    if (env) {
        if (hem_option_check(hem_option_set_find("environment"), env, "environment", err, n) != 0) {
            return -1;
        }
        HemEnvironmentSpec *e = &w->environment;
        memset(e, 0, sizeof *e);
        e->present = 1;
        snprintf(e->frame, sizeof e->frame, "%s", str_of(env, "frame", ""));
        const cJSON *g = cJSON_GetObjectItemCaseSensitive(env, "gravity");
        e->gravity_model = choice(str_of(g, "model", "none"), k_gravity, 3);
        vec_of(g, "vector", e->gravity, 0, 0, 0);
        e->mu = num_of(g, "mu", 0.0);
        vec_of(g, "center", e->center, 0, 0, 0);
        e->radius = num_of(g, "radius", 0.0);
        e->j2 = num_of(g, "j2", 0.0);
        const cJSON *a = cJSON_GetObjectItemCaseSensitive(env, "ambient");
        e->pressure = num_of(a, "pressure", 0.0);
        e->temperature = num_of(a, "temperature", 0.0);
        e->density = num_of(a, "density", 0.0);
        const cJSON *comp = cJSON_GetObjectItemCaseSensitive(a, "composition");
        for (const cJSON *it = comp ? comp->child : NULL; it && e->n_species < 16; it = it->next) {
            snprintf(e->species[e->n_species], sizeof e->species[0], "%s", it->string);
            e->fraction[e->n_species++] = it->valuedouble;
        }
        const cJSON *rad = cJSON_GetObjectItemCaseSensitive(env, "radiation");
        e->irradiance = num_of(rad, "irradiance", 0.0);
        vec_of(rad, "direction", e->direction, 0, 0, 0);
        e->background_temperature = num_of(rad, "background_temperature", 0.0);
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(env, "magnetic_field");
        e->magnetic_model = choice(str_of(m, "model", "none"), k_magnetic, 3);
        vec_of(m, "vector", e->magnetic, 0, 0, 0);
        vec_of(m, "moment", e->moment, 0, 0, 0);
        vec_of(m, "center", e->dipole_center, 0, 0, 0);
    }
    /* regions placed in frames */
    const cJSON *ra = cJSON_GetObjectItemCaseSensitive(root, "regions");
    const cJSON *it;
    int i = 0;
    cJSON_ArrayForEach(it, ra) {
        const cJSON *fr = cJSON_GetObjectItemCaseSensitive(it, "frame");
        if (fr && hem_option_check_value(hem_option_find(hem_option_set_find("region"), "frame"),
                                         fr, "region", err, n) != 0) {
            return -1;
        }
        if (i < w->n_regions && cJSON_IsString(fr)) {
            snprintf(w->regions[i].frame, sizeof w->regions[i].frame, "%s", fr->valuestring);
        }
        ++i;
    }
    /* objects placed in frames */
    const cJSON *oa = cJSON_GetObjectItemCaseSensitive(root, "objects");
    cJSON_ArrayForEach(it, oa) {
        const cJSON *fr = cJSON_GetObjectItemCaseSensitive(it, "frame");
        const char *name = str_of(it, "name", NULL);
        if (!fr || !name) {
            continue;
        }
        if (hem_option_check_value(hem_option_find(hem_option_set_find("object"), "frame"), fr,
                                   name, err, n) != 0) {
            return -1;
        }
        HemObjectFrame *a2 = (HemObjectFrame *)realloc(
            w->object_frames, (size_t)(w->n_object_frames + 1) * sizeof *w->object_frames);
        if (!a2) {
            return ferr(err, n, "out of memory");
        }
        w->object_frames = a2;
        HemObjectFrame *of = &w->object_frames[w->n_object_frames++];
        snprintf(of->object, sizeof of->object, "%s", name);
        snprintf(of->frame, sizeof of->frame, "%s", fr->valuestring);
    }
    return 0;
}

/* ------------------------------------------------------------------ validation */

static int frame_known(const HemWorldScene *w, const char *name, int before) {
    if (!name[0]) {
        return 1;
    }
    for (int i = 0; i < before; ++i) {
        if (strcmp(w->frames[i].name, name) == 0) {
            return 1;
        }
    }
    return 0;
}

int hem_scene_frames_validate(const HemScene *s, char *err, size_t n) {
    const HemWorldScene *w = s->world;
    if (!w) {
        return 0;
    }
    if (w->n_frames > HEM_MAX_FRAMES) {
        return ferr(err, n, "at most %d frames", HEM_MAX_FRAMES);
    }
    for (int i = 0; i < w->n_frames; ++i) {
        const HemFrameSpec *f = &w->frames[i];
        if (frame_known(w, f->name, i) || strcmp(f->name, "root") == 0) {
            return ferr(err, n, "frame '%s' is defined twice (or is called 'root')", f->name);
        }
        if (!frame_known(w, f->parent, i)) {
            return ferr(err, n, "frame '%s': parent '%s' must be defined before it", f->name,
                        f->parent);
        }
        if (f->kind < 0 || f->kind > 3 || fabs(f->lat) > 90.0 || !(f->equatorial_radius > 0.0) ||
            !(f->flattening >= 0.0 && f->flattening < 1.0)) {
            return ferr(err, n, "frame '%s': bad kind, latitude or ellipsoid", f->name);
        }
    }
    for (int i = 0; i < w->n_regions; ++i) {
        if (!frame_known(w, w->regions[i].frame, w->n_frames)) {
            return ferr(err, n, "region '%s': no frame '%s'", w->regions[i].name,
                        w->regions[i].frame);
        }
    }
    for (int i = 0; i < w->n_object_frames; ++i) {
        const HemObjectFrame *of = &w->object_frames[i];
        int found = 0;
        for (int k = 0; k < s->n_shapes && !found; ++k) {
            found = strcmp(s->shapes[k].name, of->object) == 0;
        }
        if (found && !frame_known(w, of->frame, w->n_frames)) {
            return ferr(err, n, "object '%s': no frame '%s'", of->object, of->frame);
        }
    }
    const HemEnvironmentSpec *e = &w->environment;
    if (e->present) {
        if (!frame_known(w, e->frame, w->n_frames)) {
            return ferr(err, n, "environment: no frame '%s'", e->frame);
        }
        double sum = 0.0;
        for (int k = 0; k < e->n_species; ++k) {
            sum += e->fraction[k];
        }
        if (sum > 1.0 + 1e-6) {
            return ferr(err, n, "environment: mole fractions add up to %g (more than 1)", sum);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ writing */

static int nonzero3(const double v[3]) {
    return v[0] != 0.0 || v[1] != 0.0 || v[2] != 0.0;
}

static void put_vec(cJSON *o, const char *key, const double v[3]) {
    cJSON_AddItemToObject(o, key, cJSON_CreateDoubleArray(v, 3));
}

static void put_num(cJSON *o, const char *key, double v, double def) {
    if (v != def) {
        cJSON_AddNumberToObject(o, key, v);
    }
}

void hem_scene_frames_write(cJSON *root, const HemScene *s) {
    const HemWorldScene *w = s->world;
    if (!w) {
        return;
    }
    if (w->n_frames) {
        cJSON *arr = cJSON_AddArrayToObject(root, "frames");
        for (int i = 0; i < w->n_frames; ++i) {
            const HemFrameSpec *f = &w->frames[i];
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", f->name);
            if (f->parent[0]) {
                cJSON_AddStringToObject(o, "parent", f->parent);
            }
            cJSON_AddStringToObject(o, "kind", k_frame_kinds[f->kind & 3]);
            if (nonzero3(f->origin)) {
                put_vec(o, "origin", f->origin);
            }
            if (f->rotation_axis[0] != 0.0 || f->rotation_axis[1] != 0.0 ||
                f->rotation_axis[2] != 1.0) {
                put_vec(o, "rotation_axis", f->rotation_axis);
            }
            put_num(o, "rotation_angle", f->rotation_angle, 0.0);
            if (f->axis[0] != 0.0 || f->axis[1] != 0.0 || f->axis[2] != 1.0) {
                put_vec(o, "axis", f->axis);
            }
            put_num(o, "rate", f->rate, 0.0);
            if (nonzero3(f->velocity)) {
                put_vec(o, "velocity", f->velocity);
            }
            put_num(o, "epoch", f->epoch, 0.0);
            put_num(o, "lat", f->lat, 0.0);
            put_num(o, "lon", f->lon, 0.0);
            put_num(o, "height", f->height, 0.0);
            put_num(o, "equatorial_radius", f->equatorial_radius,
                    def_of("frame", "equatorial_radius"));
            put_num(o, "flattening", f->flattening, def_of("frame", "flattening"));
            cJSON_AddItemToArray(arr, o);
        }
    }
    const HemEnvironmentSpec *e = &w->environment;
    if (e->present) {
        cJSON *o = cJSON_AddObjectToObject(root, "environment");
        if (e->frame[0]) {
            cJSON_AddStringToObject(o, "frame", e->frame);
        }
        if (e->gravity_model || nonzero3(e->gravity) || e->mu != 0.0 || nonzero3(e->center) ||
            e->radius != 0.0 || e->j2 != 0.0) {
            cJSON *g = cJSON_AddObjectToObject(o, "gravity");
            cJSON_AddStringToObject(g, "model", k_gravity[e->gravity_model % 3]);
            if (nonzero3(e->gravity)) {
                put_vec(g, "vector", e->gravity);
            }
            put_num(g, "mu", e->mu, 0.0);
            if (nonzero3(e->center)) {
                put_vec(g, "center", e->center);
            }
            put_num(g, "radius", e->radius, 0.0);
            put_num(g, "j2", e->j2, 0.0);
        }
        if (e->pressure != 0.0 || e->temperature != 0.0 || e->density != 0.0 || e->n_species) {
            cJSON *a = cJSON_AddObjectToObject(o, "ambient");
            put_num(a, "pressure", e->pressure, 0.0);
            put_num(a, "temperature", e->temperature, 0.0);
            put_num(a, "density", e->density, 0.0);
            if (e->n_species) {
                cJSON *c = cJSON_AddObjectToObject(a, "composition");
                for (int k = 0; k < e->n_species; ++k) {
                    cJSON_AddNumberToObject(c, e->species[k], e->fraction[k]);
                }
            }
        }
        if (e->irradiance != 0.0 || nonzero3(e->direction) || e->background_temperature != 0.0) {
            cJSON *r = cJSON_AddObjectToObject(o, "radiation");
            put_num(r, "irradiance", e->irradiance, 0.0);
            if (nonzero3(e->direction)) {
                put_vec(r, "direction", e->direction);
            }
            put_num(r, "background_temperature", e->background_temperature, 0.0);
        }
        if (e->magnetic_model || nonzero3(e->magnetic) || nonzero3(e->moment) ||
            nonzero3(e->dipole_center)) {
            cJSON *m = cJSON_AddObjectToObject(o, "magnetic_field");
            cJSON_AddStringToObject(m, "model", k_magnetic[e->magnetic_model % 3]);
            if (nonzero3(e->magnetic)) {
                put_vec(m, "vector", e->magnetic);
            }
            if (nonzero3(e->moment)) {
                put_vec(m, "moment", e->moment);
            }
            if (nonzero3(e->dipole_center)) {
                put_vec(m, "center", e->dipole_center);
            }
        }
    }
}

void hem_scene_object_write_frame(cJSON *obj, const HemScene *s, const char *name) {
    const HemWorldScene *w = s->world;
    for (int i = 0; w && name && i < w->n_object_frames; ++i) {
        if (strcmp(w->object_frames[i].object, name) == 0 && w->object_frames[i].frame[0]) {
            cJSON_AddStringToObject(obj, "frame", w->object_frames[i].frame);
            return;
        }
    }
}

int hem_scene_frames_used(const HemScene *s) {
    const HemWorldScene *w = s->world;
    if (!w) {
        return 0;
    }
    if (w->n_frames || w->environment.present) {
        return 1;
    }
    for (int i = 0; i < w->n_object_frames; ++i) {
        for (int k = 0; k < s->n_shapes; ++k) {
            if (strcmp(s->shapes[k].name, w->object_frames[i].object) == 0) {
                return 1;
            }
        }
    }
    return 0;
}

void hem_scene_frames_free(HemWorldScene *w) {
    free(w->frames);
    free(w->object_frames);
}
