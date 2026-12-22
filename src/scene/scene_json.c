/*
 * JSON scene loader (schema_version 1, and 2: scene_world.c reads what version 2 adds).
 */
#include "hem/scene.h"

#include "scene/mesh_gate.h"
#include "scene/scene_design.h"
#include "scene/scene_json.h"
#include "scene/scene_world.h"

#include "io/text_safe.h"

#include <cJSON.h>

#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Ctx {
    char *err;
    size_t err_size;
    const char *base;  /* directory of the scene file, with trailing separator, or "" */
    int type_error;    /* a key had the wrong JSON type (its message is kept) */
    int schema;        /* schema_version of the document */
    HemMeshGate *gate; /* a document's mesh policy (mesh_gate.h), or NULL: text the caller
                          trusts, mesh paths as given */
} Ctx;

static int fail(Ctx *c, const char *fmt, ...) {
    if (c->err && c->err_size && !c->type_error) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(c->err, c->err_size, fmt, ap);
        va_end(ap);
        /* a message cut at the end of the buffer ends on a whole character */
        size_t bad = 0;
        if (!hem_utf8_valid(c->err, strlen(c->err), &bad)) {
            c->err[bad] = '\0';
        }
    }
    return -1;
}

static int get_number(Ctx *c, const cJSON *obj, const char *key, double *out, int required,
                      const char *where) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!it) {
        return required ? fail(c, "%s: missing '%s'", where, key) : 1;
    }
    if (!cJSON_IsNumber(it)) {
        return fail(c, "%s: '%s' must be a number", where, key);
    }
    if (!isfinite(it->valuedouble)) {
        return fail(c, "%s: '%s' must be a finite number", where, key);
    }
    *out = it->valuedouble;
    return 0;
}

static int get_vec3(Ctx *c, const cJSON *obj, const char *key, double out[3], int required,
                    const char *where) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!it) {
        return required ? fail(c, "%s: missing '%s'", where, key) : 1;
    }
    if (cJSON_IsNumber(it)) { /* scalar broadcast */
        if (!isfinite(it->valuedouble)) {
            return fail(c, "%s: '%s' must be finite", where, key);
        }
        out[0] = out[1] = out[2] = it->valuedouble;
        return 0;
    }
    if (!cJSON_IsArray(it) || cJSON_GetArraySize(it) != 3) {
        return fail(c, "%s: '%s' must be an array of 3 numbers", where, key);
    }
    for (int i = 0; i < 3; ++i) {
        const cJSON *v = cJSON_GetArrayItem(it, i);
        if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble)) {
            return fail(c, "%s: '%s' must be an array of 3 finite numbers", where, key);
        }
        out[i] = v->valuedouble;
    }
    return 0;
}

/* String value of `key`, or NULL when absent. A present key of another type is an error
 * (recorded in the context; the parse fails at the end). */
static const char *get_string(Ctx *c, const cJSON *obj, const char *key) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (it && !cJSON_IsString(it)) {
        fail(c, "'%s' must be a string", key);
        c->type_error = 1;
        return NULL;
    }
    return it ? it->valuestring : NULL;
}

/* Boolean `key` into *out (unchanged when absent). -1 if present with another type. */
static int get_bool(Ctx *c, const cJSON *obj, const char *key, int *out, const char *where) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!it) {
        return 1;
    }
    if (!cJSON_IsBool(it)) {
        return fail(c, "%s: '%s' must be true or false", where, key);
    }
    *out = cJSON_IsTrue(it);
    return 0;
}

static int parse_boundary_kind(Ctx *c, const char *v, HemBoundary *out) {
    if (!v) {
        return fail(c, "boundaries: expected a string");
    }
    if (strcmp(v, "pec") == 0) {
        *out = HEM_BC_PEC;
    } else if (strcmp(v, "cpml") == 0 || strcmp(v, "pml") == 0) {
        *out = HEM_BC_CPML;
    } else if (strcmp(v, "periodic") == 0) {
        *out = HEM_BC_PERIODIC;
    } else {
        return fail(c, "boundaries: unknown kind '%s' (pec, cpml, periodic)", v);
    }
    return 0;
}

static int parse_domain(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *d = cJSON_GetObjectItemCaseSensitive(root, "domain");
    if (!cJSON_IsObject(d)) {
        return fail(c, "missing 'domain' object");
    }
    if (get_vec3(c, d, "min", s->domain_min, 1, "domain") < 0 ||
        get_vec3(c, d, "max", s->domain_max, 1, "domain") < 0 ||
        get_vec3(c, d, "cell", s->cell, 1, "domain") < 0) {
        return -1;
    }
    return get_bool(c, d, "conformal", &s->conformal, "domain") < 0 ? -1 : 0;
}

static int parse_time(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(root, "time");
    if (!cJSON_IsObject(t)) {
        return fail(c, "missing 'time' object");
    }
    double steps = 0.0;
    int rs = get_number(c, t, "steps", &steps, 0, "time");
    int rd = get_number(c, t, "duration", &s->duration, 0, "time");
    if (rs < 0 || rd < 0) {
        return -1;
    }
    if (rs == 1 && rd == 1) {
        return fail(c, "time: need 'steps' or 'duration'");
    }
    if (rs == 0 && !(steps >= 0.0 && steps <= HEM_MAX_STEPS)) {
        return fail(c, "time: 'steps' must be between 0 and %.0f", (double)HEM_MAX_STEPS);
    }
    s->steps = rs == 0 ? (long)steps : 0;
    if (get_number(c, t, "courant", &s->courant, 0, "time") < 0) {
        return -1;
    }
    /* "dft_decimation": "auto" (default) or a whole number of steps */
    const cJSON *dd = cJSON_GetObjectItemCaseSensitive(t, "dft_decimation");
    if (dd) {
        if (cJSON_IsString(dd) && strcmp(dd->valuestring, "auto") == 0) {
            s->dft_decimation = 0;
        } else if (cJSON_IsNumber(dd) && dd->valuedouble >= 1.0 &&
                   dd->valuedouble <= HEM_MAX_DFT_DECIMATION &&
                   dd->valuedouble == floor(dd->valuedouble)) {
            s->dft_decimation = (int)dd->valuedouble;
        } else {
            return fail(c, "time: 'dft_decimation' must be \"auto\" or a whole number from 1 to %d",
                        HEM_MAX_DFT_DECIMATION);
        }
    }
    return 0;
}

static int parse_boundaries(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(root, "boundaries");
    if (!b) {
        return 0;
    }
    if (cJSON_IsString(b)) {
        HemBoundary k = HEM_BC_PEC;
        if (parse_boundary_kind(c, b->valuestring, &k) < 0) {
            return -1;
        }
        for (int i = 0; i < 6; ++i) {
            s->boundary[i] = k;
        }
        return 0;
    }
    if (!cJSON_IsObject(b)) {
        return fail(c, "boundaries: expected string or object");
    }
    static const char *const faces[6] = {"x-", "x+", "y-", "y+", "z-", "z+"};
    for (int i = 0; i < 6; ++i) {
        const char *v = get_string(c, b, faces[i]);
        if (v && parse_boundary_kind(c, v, &s->boundary[i]) < 0) {
            return -1;
        }
    }
    return 0;
}

static int parse_pml(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *p = cJSON_GetObjectItemCaseSensitive(root, "pml");
    if (!p) {
        return 0;
    }
    if (!cJSON_IsObject(p)) {
        return fail(c, "'pml' must be an object");
    }
    double cells = s->pml.cells;
    if (get_number(c, p, "cells", &cells, 0, "pml") < 0 ||
        get_number(c, p, "order", &s->pml.order, 0, "pml") < 0 ||
        get_number(c, p, "sigma_factor", &s->pml.sigma_factor, 0, "pml") < 0 ||
        get_number(c, p, "kappa_max", &s->pml.kappa_max, 0, "pml") < 0 ||
        get_number(c, p, "alpha_max", &s->pml.alpha_max, 0, "pml") < 0) {
        return -1;
    }
    if (!(cells >= 0.0 && cells <= 1000.0)) {
        return fail(c, "pml: 'cells' is out of range");
    }
    s->pml.cells = (int)cells;
    return 0;
}

/* "solver": {"precision": "full" | "preview"} */
static int parse_solver(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *o = cJSON_GetObjectItemCaseSensitive(root, "solver");
    if (!o) {
        return 0;
    }
    if (!cJSON_IsObject(o)) {
        return fail(c, "'solver' must be an object");
    }
    const cJSON *p = cJSON_GetObjectItemCaseSensitive(o, "precision");
    if (p) {
        if (cJSON_IsString(p) && strcmp(p->valuestring, "full") == 0) {
            s->field_precision = HEM_PRECISION_FULL;
        } else if (cJSON_IsString(p) && strcmp(p->valuestring, "preview") == 0) {
            s->field_precision = HEM_PRECISION_PREVIEW;
        } else {
            return fail(c, "solver: 'precision' must be \"full\" or \"preview\"");
        }
    }
    return 0;
}

static int parse_materials(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "materials");
    if (!arr) {
        return 0;
    }
    if (!cJSON_IsArray(arr)) {
        return fail(c, "'materials' must be an array");
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        const char *full = get_string(c, it, "name");
        if (!full || !full[0]) {
            return fail(c, "material: missing 'name'");
        }
        /* names are cut to HEM_NAME_MAX - 1 bytes between characters; two names that are the
         * same after the cut are duplicates (otherwise the written file would not load) */
        char name[HEM_NAME_MAX] = {0}; /* zeroed: the whole buffer is copied */
        hem_utf8_copy(name, sizeof name, full);
        if (hem_scene_find_material(s, name) >= 0) {
            return fail(c, "material '%s': duplicate name", name);
        }
        HemMaterial m;
        memset(&m, 0, sizeof m);
        m.eps_r = 1.0;
        m.mu_r = 1.0;
        /* schema 2: start from a material of the built-in library, then apply the keys given */
        const char *lib = c->schema >= 2 ? get_string(c, it, "library") : NULL;
        if (lib && hem_material_library_get(lib, &m, NULL, c->err, c->err_size) != 0) {
            return -1;
        }
        memcpy(m.name, name, sizeof m.name);
        if (get_number(c, it, "eps_r", &m.eps_r, 0, name) < 0 ||
            get_number(c, it, "mu_r", &m.mu_r, 0, name) < 0 ||
            get_number(c, it, "sigma", &m.sigma, 0, name) < 0 ||
            get_number(c, it, "sigma_m", &m.sigma_m, 0, name) < 0) {
            return -1;
        }
        if (get_bool(c, it, "pec", &m.pec, name) < 0) {
            return -1;
        }
        const cJSON *poles = cJSON_GetObjectItemCaseSensitive(it, "poles");
        if (poles) {
            if (!cJSON_IsArray(poles)) {
                return fail(c, "material '%s': 'poles' must be an array", name);
            }
            const cJSON *pj;
            cJSON_ArrayForEach(pj, poles) {
                if (m.npoles >= HEM_MAX_POLES) {
                    return fail(c, "material '%s': at most %d poles", name, HEM_MAX_POLES);
                }
                HemPole *q = &m.poles[m.npoles++];
                memset(q, 0, sizeof *q);
                const char *t = get_string(c, pj, "type");
                if (!t) {
                    return fail(c, "material '%s': pole needs 'type'", name);
                }
                if (strcmp(t, "lorentz") == 0) {
                    q->type = HEM_POLE_LORENTZ;
                } else if (strcmp(t, "drude") == 0) {
                    q->type = HEM_POLE_DRUDE;
                } else if (strcmp(t, "debye") == 0) {
                    q->type = HEM_POLE_DEBYE;
                } else {
                    return fail(c, "material '%s': unknown pole '%s' (lorentz, drude, debye)", name,
                                t);
                }
                if (get_number(c, pj, "delta_eps", &q->delta_eps, 0, name) < 0 ||
                    get_number(c, pj, "f0", &q->f0, 0, name) < 0 ||
                    get_number(c, pj, "fp", &q->fp, 0, name) < 0 ||
                    get_number(c, pj, "gamma", &q->gamma, 0, name) < 0 ||
                    get_number(c, pj, "tau", &q->tau, 0, name) < 0) {
                    return -1;
                }
            }
            /* "eps_inf" is accepted as an alias of eps_r for dispersive materials */
            if (get_number(c, it, "eps_inf", &m.eps_r, 0, name) < 0) {
                return -1;
            }
        }
        if (hem_scene_add_material(s, &m) < 0) {
            return fail(c, "material '%s': too many materials", name);
        }
    }
    return 0;
}

static int parse_objects(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "objects");
    if (!arr) {
        return 0;
    }
    if (!cJSON_IsArray(arr)) {
        return fail(c, "'objects' must be an array");
    }
    int n = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        HemShape sh;
        memset(&sh, 0, sizeof sh);
        const char *name = get_string(c, it, "name");
        hem_utf8_copy(sh.name, sizeof sh.name, name ? name : "");
        if (!name) {
            snprintf(sh.name, sizeof sh.name, "object%d", n);
        }
        ++n;
        const char *type = get_string(c, it, "type");
        const char *mat = get_string(c, it, "material");
        if (type && !mat && strcmp(type, "sheet") == 0 &&
            cJSON_GetObjectItemCaseSensitive(it, "sheet_resistance")) {
            mat = "vacuum"; /* resistive sheet: the material is implied */
        }
        if (!type || !mat) {
            return fail(c, "object '%s': needs 'type' and 'material'", sh.name);
        }
        char mat_name[HEM_NAME_MAX]; /* cut as the material's own name was */
        hem_utf8_copy(mat_name, sizeof mat_name, mat);
        sh.material = hem_scene_find_material(s, mat_name);
        if (sh.material < 0) {
            return fail(c, "object '%s': unknown material '%s'", sh.name, mat);
        }
        if (strcmp(type, "box") == 0) {
            sh.type = HEM_SHAPE_BOX;
            if (get_vec3(c, it, "min", sh.min, 1, sh.name) < 0 ||
                get_vec3(c, it, "max", sh.max, 1, sh.name) < 0) {
                return -1;
            }
        } else if (strcmp(type, "sphere") == 0) {
            sh.type = HEM_SHAPE_SPHERE;
            if (get_vec3(c, it, "center", sh.center, 1, sh.name) < 0 ||
                get_number(c, it, "radius", &sh.radius, 1, sh.name) < 0) {
                return -1;
            }
        } else if (strcmp(type, "cylinder") == 0) {
            sh.type = HEM_SHAPE_CYLINDER;
            if (get_vec3(c, it, "center", sh.center, 1, sh.name) < 0 ||
                get_number(c, it, "radius", &sh.radius, 1, sh.name) < 0 ||
                get_number(c, it, "height", &sh.height, 1, sh.name) < 0) {
                return -1;
            }
            const char *axis = get_string(c, it, "axis");
            sh.axis = 2;
            if (axis) {
                if (strcmp(axis, "x") == 0) {
                    sh.axis = 0;
                } else if (strcmp(axis, "y") == 0) {
                    sh.axis = 1;
                } else if (strcmp(axis, "z") != 0) {
                    return fail(c, "object '%s': axis must be x, y or z", sh.name);
                }
            }
        } else if (strcmp(type, "mesh") == 0) {
            sh.type = HEM_SHAPE_MESH;
            sh.scale = 1.0;
            const char *file = get_string(c, it, "file");
            if (!file || !file[0]) {
                return fail(c, "object '%s': mesh needs 'file' (an STL path)", sh.name);
            }
            if (get_number(c, it, "scale", &sh.scale, 0, sh.name) < 0 ||
                get_vec3(c, it, "translate", sh.translate, 0, sh.name) < 0) {
                return -1;
            }
            char path[4096];
            if (c->gate) {
                /* a document's mesh: its own folder (or the mesh cache) only, unless the
                 * person opening it allowed more (mesh_gate.h) */
                const HemMeshPlace at = hem_mesh_place(c->base, file, path, sizeof path);
                if (at == HEM_MESH_PLACE_MISSING) {
                    return fail(c, "object '%s': cannot open mesh '%s'", sh.name, file);
                }
                if (at == HEM_MESH_PLACE_NOT_FILE) {
                    return fail(c, "object '%s': mesh '%s' is not a regular file", sh.name, file);
                }
                if (at == HEM_MESH_PLACE_OUTSIDE) {
                    hem_mesh_gate_add(c->gate, path);
                    if (c->gate->policy != HEM_MESH_ALLOW) {
                        continue; /* left out: refused at the end, or skipped */
                    }
                }
            } else {
                snprintf(path, sizeof path, "%s%s", hem_path_is_absolute(file) ? "" : c->base,
                         file);
            }
            char merr[512];
            sh.mesh = hem_mesh_load_stl(path, merr, sizeof merr);
            if (!sh.mesh) {
                return fail(c, "object '%s': %s", sh.name, merr);
            }
        } else if (strcmp(type, "wire") == 0) {
            sh.type = HEM_SHAPE_WIRE;
            if (get_vec3(c, it, "start", sh.min, 1, sh.name) < 0 ||
                get_vec3(c, it, "end", sh.max, 1, sh.name) < 0 ||
                get_number(c, it, "radius", &sh.radius, 1, sh.name) < 0) {
                return -1;
            }
        } else if (strcmp(type, "sheet") == 0) {
            sh.type = HEM_SHAPE_SHEET;
            if (get_vec3(c, it, "min", sh.min, 1, sh.name) < 0 ||
                get_vec3(c, it, "max", sh.max, 1, sh.name) < 0 ||
                get_number(c, it, "sheet_resistance", &sh.sheet_resistance, 0, sh.name) < 0) {
                return -1;
            }
        } else {
            return fail(c,
                        "object '%s': unknown type '%s' (box, sphere, cylinder, mesh, wire, "
                        "sheet)",
                        sh.name, type);
        }
        const int added = hem_scene_add_shape(s, &sh);
        hem_mesh_release(sh.mesh); /* the scene holds its own reference */
        if (added < 0) {
            return fail(c, "out of memory");
        }
    }
    return 0;
}

static int parse_waveform(Ctx *c, const cJSON *w, HemWaveform *out, const char *where) {
    if (!cJSON_IsObject(w)) {
        return fail(c, "%s: missing 'waveform' object", where);
    }
    memset(out, 0, sizeof *out);
    out->amplitude = 1.0;
    const char *type = get_string(c, w, "type");
    if (!type) {
        return fail(c, "%s: waveform needs 'type'", where);
    }
    if (strcmp(type, "gaussian") == 0) {
        out->type = HEM_WAVE_GAUSSIAN;
    } else if (strcmp(type, "modulated_gaussian") == 0) {
        out->type = HEM_WAVE_MOD_GAUSSIAN;
    } else if (strcmp(type, "ricker") == 0) {
        out->type = HEM_WAVE_RICKER;
    } else if (strcmp(type, "sine") == 0) {
        out->type = HEM_WAVE_SINE;
    } else {
        return fail(c, "%s: unknown waveform '%s'", where, type);
    }
    if (get_number(c, w, "amplitude", &out->amplitude, 0, where) < 0 ||
        get_number(c, w, "f0", &out->f0, 0, where) < 0 ||
        get_number(c, w, "bandwidth", &out->bandwidth, 0, where) < 0 ||
        get_number(c, w, "f_max", &out->f_max, 0, where) < 0 ||
        get_number(c, w, "delay", &out->delay, 0, where) < 0) {
        return -1;
    }
    return 0;
}

static int parse_component(Ctx *c, const cJSON *it, const char *where, HemComponent *out) {
    const char *comp = get_string(c, it, "component");
    int ci = comp ? hem_component_from_name(comp) : -1;
    if (ci < 0) {
        return fail(c, "%s: 'component' must be one of Ex Ey Ez Hx Hy Hz", where);
    }
    *out = (HemComponent)ci;
    return 0;
}

static int parse_sources(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "sources");
    if (!arr) {
        return 0;
    }
    if (!cJSON_IsArray(arr)) {
        return fail(c, "'sources' must be an array");
    }
    int n = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        HemSource src;
        memset(&src, 0, sizeof src);
        const char *name = get_string(c, it, "name");
        if (name) {
            hem_utf8_copy(src.name, sizeof src.name, name);
        } else {
            snprintf(src.name, sizeof src.name, "source%d", n);
        }
        ++n;
        const char *type = get_string(c, it, "type");
        if (type && strcmp(type, "current") != 0) {
            return fail(c, "source '%s': unsupported type '%s' (current)", src.name, type);
        }
        if (parse_component(c, it, src.name, &src.component) < 0 ||
            get_vec3(c, it, "position", src.position, 1, src.name) < 0 ||
            parse_waveform(c, cJSON_GetObjectItemCaseSensitive(it, "waveform"), &src.wave,
                           src.name) < 0) {
            return -1;
        }
        if (hem_scene_add_source(s, &src) < 0) {
            return fail(c, "out of memory");
        }
    }
    return 0;
}

static int parse_axis_name(const char *v, int *axis, int *sign) {
    if (!v) {
        return -1;
    }
    int sg = 1;
    if (v[0] == '+' || v[0] == '-') {
        sg = v[0] == '-' ? -1 : 1;
        ++v;
    }
    if ((v[0] == 'x' || v[0] == 'y' || v[0] == 'z') && v[1] == '\0') {
        *axis = v[0] - 'x';
        if (sign) {
            *sign = sg;
        }
        return 0;
    }
    return -1;
}

static int parse_plane_wave(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *pw = cJSON_GetObjectItemCaseSensitive(root, "plane_wave");
    if (!pw) {
        return 0;
    }
    if (!cJSON_IsObject(pw)) {
        return fail(c, "'plane_wave' must be an object");
    }
    HemPlaneWave *p = &s->plane_wave;
    memset(p, 0, sizeof *p);
    p->enabled = 1;
    if (parse_axis_name(get_string(c, pw, "direction"), &p->axis, &p->direction) != 0) {
        return fail(c, "plane_wave: 'direction' must be one of +x -x +y -y +z -z");
    }
    if (parse_axis_name(get_string(c, pw, "polarization"), &p->polarization, NULL) != 0) {
        return fail(c, "plane_wave: 'polarization' must be x, y or z");
    }
    const cJSON *box = cJSON_GetObjectItemCaseSensitive(pw, "box");
    if (box) {
        if (get_vec3(c, box, "min", p->box_min, 1, "plane_wave.box") < 0 ||
            get_vec3(c, box, "max", p->box_max, 1, "plane_wave.box") < 0) {
            return -1;
        }
        p->has_box = 1;
    }
    return parse_waveform(c, cJSON_GetObjectItemCaseSensitive(pw, "waveform"), &p->wave,
                          "plane_wave");
}

static int parse_far_field(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *ff = cJSON_GetObjectItemCaseSensitive(root, "far_field");
    if (!ff) {
        return 0;
    }
    if (!cJSON_IsObject(ff)) {
        return fail(c, "'far_field' must be an object");
    }
    HemFarField *f = &s->far_field;
    memset(f, 0, sizeof *f);
    f->enabled = 1;
    const cJSON *box = cJSON_GetObjectItemCaseSensitive(ff, "box");
    if (!cJSON_IsObject(box) || get_vec3(c, box, "min", f->box_min, 1, "far_field.box") < 0 ||
        get_vec3(c, box, "max", f->box_max, 1, "far_field.box") < 0) {
        return fail(c, "far_field: needs 'box' with 'min' and 'max'");
    }
    const cJSON *fr = cJSON_GetObjectItemCaseSensitive(ff, "frequencies");
    if (cJSON_IsNumber(fr)) {
        f->nfreq = 1;
        f->freq[0] = fr->valuedouble;
    } else if (cJSON_IsArray(fr)) {
        const cJSON *v;
        cJSON_ArrayForEach(v, fr) {
            if (!cJSON_IsNumber(v) || f->nfreq >= HEM_MAX_DFT_FREQS) {
                return fail(c, "far_field: up to %d numeric frequencies", HEM_MAX_DFT_FREQS);
            }
            f->freq[f->nfreq++] = v->valuedouble;
        }
    } else {
        return fail(c, "far_field: missing 'frequencies'");
    }
    return 0;
}

static int parse_ports(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "ports");
    if (arr) {
        if (!cJSON_IsArray(arr)) {
            return fail(c, "'ports' must be an array");
        }
        int n = 0;
        const cJSON *it;
        cJSON_ArrayForEach(it, arr) {
            HemPort p;
            memset(&p, 0, sizeof p);
            const char *name = get_string(c, it, "name");
            if (name) {
                hem_utf8_copy(p.name, sizeof p.name, name);
            } else {
                snprintf(p.name, sizeof p.name, "P%d", n + 1);
            }
            ++n;
            if (parse_axis_name(get_string(c, it, "direction"), &p.axis, NULL) != 0) {
                return fail(c, "port '%s': 'direction' must be x, y or z", p.name);
            }
            p.impedance = 50.0;
            if (get_vec3(c, it, "min", p.min, 1, p.name) < 0 ||
                get_vec3(c, it, "max", p.max, 1, p.name) < 0 ||
                get_number(c, it, "impedance", &p.impedance, 0, p.name) < 0) {
                return -1;
            }
            if (get_bool(c, it, "excite", &p.excite, p.name) < 0) {
                return -1;
            }
            const cJSON *w = cJSON_GetObjectItemCaseSensitive(it, "waveform");
            if (w && parse_waveform(c, w, &p.wave, p.name) < 0) {
                return -1;
            }
            if (hem_scene_add_port(s, &p) < 0) {
                return fail(c, "too many ports (max %d)", HEM_MAX_PORTS);
            }
        }
    }
    const cJSON *sp = cJSON_GetObjectItemCaseSensitive(root, "sparams");
    if (sp) {
        double pts = 0.0;
        if (!cJSON_IsObject(sp) ||
            get_number(c, sp, "start", &s->sparams.f_start, 1, "sparams") < 0 ||
            get_number(c, sp, "stop", &s->sparams.f_stop, 1, "sparams") < 0 ||
            get_number(c, sp, "points", &pts, 1, "sparams") < 0) {
            return fail(c, "sparams: needs 'start', 'stop' and 'points'");
        }
        if (!(pts >= 0.0 && pts <= 1e6)) {
            return fail(c, "sparams: 'points' is out of range");
        }
        s->sparams.nfreq = (int)pts;
    }
    return 0;
}

/* A photon detector: a plane, one frequency, how many detection events to sample (and the
 * seed of the sampling), optionally limited to a rectangle given by min / max corners. */
static int parse_photon_detector(Ctx *c, const cJSON *it, HemMonitor *m) {
    m->type = HEM_MONITOR_PHOTON_DETECTOR;
    if (parse_axis_name(get_string(c, it, "normal"), &m->axis, NULL) != 0) {
        return fail(c, "detector '%s': 'normal' must be x, y or z", m->name);
    }
    if (get_number(c, it, "position", &m->position, 1, m->name) < 0) {
        return -1;
    }
    double f = 0.0;
    const int rf = get_number(c, it, "frequency", &f, 0, m->name);
    if (rf < 0) {
        return -1;
    }
    if (rf == 1) {
        const cJSON *fr = cJSON_GetObjectItemCaseSensitive(it, "frequencies");
        if (cJSON_IsArray(fr) && cJSON_GetArraySize(fr) == 1 &&
            cJSON_IsNumber(cJSON_GetArrayItem(fr, 0))) {
            f = cJSON_GetArrayItem(fr, 0)->valuedouble;
        } else if (cJSON_IsNumber(fr)) {
            f = fr->valuedouble;
        } else {
            return fail(c, "detector '%s': missing 'frequency'", m->name);
        }
    }
    m->nfreq = 1;
    m->freq[0] = f;
    double photons = 10000.0, seed = 1.0;
    if (get_number(c, it, "photons", &photons, 0, m->name) < 0 ||
        get_number(c, it, "seed", &seed, 0, m->name) < 0) {
        return -1;
    }
    if (!(photons >= 1.0 && photons <= HEM_MAX_PHOTONS)) {
        return fail(c, "detector '%s': 'photons' must be 1 to %d", m->name, HEM_MAX_PHOTONS);
    }
    if (!(seed >= 0.0 && seed <= 4294967295.0)) {
        return fail(c, "detector '%s': 'seed' must be 0 to 4294967295", m->name);
    }
    m->photons = floor(photons);
    m->seed = (unsigned int)seed;
    double lo[3], hi[3];
    const int rmin = get_vec3(c, it, "min", lo, 0, m->name);
    const int rmax = get_vec3(c, it, "max", hi, 0, m->name);
    if (rmin < 0 || rmax < 0) {
        return -1;
    }
    if (rmin != rmax) {
        return fail(c, "detector '%s': give both 'min' and 'max', or neither", m->name);
    }
    if (rmin == 0) {
        /* the rectangle is kept in single precision: a corner beyond its range would turn
         * into an infinity that cannot be written back (IEEE 754-2019 binary32) */
        for (int i = 0; i < 3; ++i) {
            if (!(fabs(lo[i]) <= FLT_MAX && fabs(hi[i]) <= FLT_MAX)) {
                return fail(c, "detector '%s': 'min' and 'max' must be within +/-%g m", m->name,
                            (double)FLT_MAX);
            }
        }
        const int ua = m->axis == 0 ? 1 : 0, va = m->axis == 2 ? 1 : 2;
        m->has_rect = 1;
        m->rect[0] = (float)lo[ua];
        m->rect[1] = (float)hi[ua];
        m->rect[2] = (float)lo[va];
        m->rect[3] = (float)hi[va];
    }
    return 0;
}

static int parse_monitors(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "monitors");
    if (!arr) {
        return 0;
    }
    if (!cJSON_IsArray(arr)) {
        return fail(c, "'monitors' must be an array");
    }
    int n = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        HemMonitor m;
        memset(&m, 0, sizeof m);
        const char *name = get_string(c, it, "name");
        if (name) {
            hem_utf8_copy(m.name, sizeof m.name, name);
        } else {
            snprintf(m.name, sizeof m.name, "monitor%d", n);
        }
        ++n;
        const char *type = get_string(c, it, "type");
        if (type && strcmp(type, "photon_detector") == 0) {
            if (parse_photon_detector(c, it, &m) != 0) {
                return -1;
            }
            if (hem_scene_add_monitor(s, &m) < 0) {
                return fail(c, "out of memory");
            }
            continue;
        }
        if (type && strcmp(type, "dft_plane") != 0) {
            return fail(c, "monitor '%s': unsupported type '%s' (dft_plane, photon_detector)",
                        m.name, type);
        }
        m.type = HEM_MONITOR_DFT_PLANE;
        if (parse_axis_name(get_string(c, it, "normal"), &m.axis, NULL) != 0) {
            return fail(c, "monitor '%s': 'normal' must be x, y or z", m.name);
        }
        if (get_number(c, it, "position", &m.position, 1, m.name) < 0) {
            return -1;
        }
        const cJSON *fr = cJSON_GetObjectItemCaseSensitive(it, "frequencies");
        if (cJSON_IsNumber(fr)) {
            m.nfreq = 1;
            m.freq[0] = fr->valuedouble;
        } else if (cJSON_IsArray(fr)) {
            const cJSON *f;
            cJSON_ArrayForEach(f, fr) {
                if (!cJSON_IsNumber(f) || m.nfreq >= HEM_MAX_DFT_FREQS) {
                    return fail(c, "monitor '%s': up to %d numeric frequencies", m.name,
                                HEM_MAX_DFT_FREQS);
                }
                m.freq[m.nfreq++] = f->valuedouble;
            }
        } else {
            return fail(c, "monitor '%s': missing 'frequencies'", m.name);
        }
        if (hem_scene_add_monitor(s, &m) < 0) {
            return fail(c, "out of memory");
        }
    }
    return 0;
}

static int parse_probes(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "probes");
    if (!arr) {
        return 0;
    }
    if (!cJSON_IsArray(arr)) {
        return fail(c, "'probes' must be an array");
    }
    int n = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        HemProbe p;
        memset(&p, 0, sizeof p);
        const char *name = get_string(c, it, "name");
        if (name) {
            hem_utf8_copy(p.name, sizeof p.name, name);
        } else {
            snprintf(p.name, sizeof p.name, "probe%d", n);
        }
        ++n;
        if (parse_component(c, it, p.name, &p.component) < 0 ||
            get_vec3(c, it, "position", p.position, 1, p.name) < 0) {
            return -1;
        }
        if (hem_scene_add_probe(s, &p) < 0) {
            return fail(c, "out of memory");
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- particles */

static int parse_species(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "species");
    if (!arr) {
        return 0;
    }
    if (!cJSON_IsArray(arr)) {
        return fail(c, "'species' must be an array");
    }
    int n = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        HemSpecies sp;
        memset(&sp, 0, sizeof sp);
        sp.weight = 1.0;
        const char *name = get_string(c, it, "name");
        char where[HEM_NAME_MAX + 16];
        snprintf(where, sizeof where, "species '%.*s'",
                 name ? (int)hem_utf8_fit(name, HEM_NAME_MAX - 1) : 1, name ? name : "?");
        const char *preset = get_string(c, it, "preset");
        if (preset) {
            double cs = 1.0, amu = 0.0;
            if (get_number(c, it, "charge_state", &cs, 0, where) < 0 ||
                get_number(c, it, "mass_amu", &amu, 0, where) < 0) {
                return -1;
            }
            if (!(cs >= -1000.0 && cs <= 1000.0) ||
                hem_species_preset(preset, (int)cs, amu, &sp) != 0) {
                return fail(c,
                            "%s: preset must be electron, positron, proton or ion (ion needs "
                            "mass_amu and a non-zero charge_state)",
                            where);
            }
        }
        if (get_number(c, it, "charge", &sp.charge, !preset, where) < 0 ||
            get_number(c, it, "mass", &sp.mass, !preset, where) < 0 ||
            get_number(c, it, "weight", &sp.weight, 0, where) < 0) {
            return -1;
        }
        if (name) {
            hem_utf8_copy(sp.name, sizeof sp.name, name);
        } else {
            snprintf(sp.name, sizeof sp.name, "species%d", n);
        }
        ++n;
        if (hem_scene_find_species(s, sp.name) >= 0) {
            return fail(c, "species '%s': name used twice", sp.name);
        }
        if (hem_scene_add_species(s, &sp) < 0) {
            return fail(c, "species: at most %d", HEM_MAX_SPECIES);
        }
    }
    return 0;
}

static int parse_particle_sources(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "particle_sources");
    if (!arr) {
        return 0;
    }
    if (!cJSON_IsArray(arr)) {
        return fail(c, "'particle_sources' must be an array");
    }
    int n = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        HemParticleSource ps;
        memset(&ps, 0, sizeof ps);
        const char *name = get_string(c, it, "name");
        if (name) {
            hem_utf8_copy(ps.name, sizeof ps.name, name);
        } else {
            snprintf(ps.name, sizeof ps.name, "particles%d", n);
        }
        ++n;
        const char *type = get_string(c, it, "type");
        const char *species = get_string(c, it, "species");
        char sp_name[HEM_NAME_MAX]; /* cut as the species' own name was */
        hem_utf8_copy(sp_name, sizeof sp_name, species);
        ps.species = species ? hem_scene_find_species(s, sp_name) : -1;
        if (ps.species < 0) {
            return fail(c, "particle source '%s': 'species' must name one of the species", ps.name);
        }
        if (type && strcmp(type, "beam") == 0) {
            ps.type = HEM_PSRC_BEAM;
            if (parse_axis_name(get_string(c, it, "direction"), &ps.axis, &ps.direction) != 0) {
                return fail(c,
                            "particle source '%s': 'direction' must be one of +x -x +y -y "
                            "+z -z",
                            ps.name);
            }
            if (get_vec3(c, it, "center", ps.center, 1, ps.name) < 0 ||
                get_number(c, it, "radius", &ps.radius, 0, ps.name) < 0 ||
                get_number(c, it, "energy_ev", &ps.energy_ev, 1, ps.name) < 0 ||
                get_number(c, it, "current", &ps.current, 1, ps.name) < 0) {
                return -1;
            }
            const cJSON *w = cJSON_GetObjectItemCaseSensitive(it, "waveform");
            if (w) {
                ps.has_waveform = 1;
                ps.wave.amplitude = 1.0;
                if (parse_waveform(c, w, &ps.wave, ps.name) < 0) {
                    return -1;
                }
            }
        } else if (type && strcmp(type, "plasma") == 0) {
            ps.type = HEM_PSRC_PLASMA;
            const cJSON *box = cJSON_GetObjectItemCaseSensitive(it, "box");
            if (!cJSON_IsObject(box)) {
                return fail(c, "particle source '%s': plasma needs 'box' {min, max}", ps.name);
            }
            if (get_vec3(c, box, "min", ps.box_min, 1, ps.name) < 0 ||
                get_vec3(c, box, "max", ps.box_max, 1, ps.name) < 0 ||
                get_number(c, it, "density", &ps.density, 1, ps.name) < 0 ||
                get_number(c, it, "temperature_ev", &ps.temperature_ev, 0, ps.name) < 0 ||
                get_vec3(c, it, "drift", ps.drift, 0, ps.name) < 0) {
                return -1;
            }
        } else if (type && strcmp(type, "emission") == 0) {
            ps.type = HEM_PSRC_EMISSION;
            if (parse_axis_name(get_string(c, it, "direction"), &ps.axis, &ps.direction) != 0) {
                return fail(c,
                            "particle source '%s': 'direction' must be one of +x -x +y -y "
                            "+z -z",
                            ps.name);
            }
            double pos = 0.0;
            if (get_number(c, it, "position", &pos, 1, ps.name) < 0 ||
                get_number(c, it, "energy_ev", &ps.energy_ev, 0, ps.name) < 0) {
                return -1;
            }
            /* the emitting rectangle: the whole domain across unless a box narrows it */
            for (int a = 0; a < 3; ++a) {
                ps.box_min[a] = s->domain_min[a];
                ps.box_max[a] = s->domain_max[a];
            }
            const cJSON *box = cJSON_GetObjectItemCaseSensitive(it, "box");
            if (box &&
                (!cJSON_IsObject(box) || get_vec3(c, box, "min", ps.box_min, 1, ps.name) < 0 ||
                 get_vec3(c, box, "max", ps.box_max, 1, ps.name) < 0)) {
                return box && !cJSON_IsObject(box)
                           ? fail(c, "particle source '%s': 'box' must be {min, max}", ps.name)
                           : -1;
            }
            ps.center[ps.axis] = pos;
            ps.box_min[ps.axis] = ps.box_max[ps.axis] = pos;
        } else {
            return fail(c, "particle source '%s': 'type' must be beam, plasma or emission",
                        ps.name);
        }
        if (hem_scene_add_particle_source(s, &ps) < 0) {
            return fail(c, "out of memory");
        }
    }
    return 0;
}

/* An LXCat file named by a scene: resolved against the scene's folder; a document's file must
 * lie in that folder (or below it), as its mesh files must (mesh_gate.h), unless the person
 * opening it allowed more. */
static int lxcat_path(Ctx *c, const char *file, char *out, size_t size, const char *who) {
    char path[4096];
    if (c->gate) {
        const HemMeshPlace at = hem_mesh_place(c->base, file, path, sizeof path);
        if (at == HEM_MESH_PLACE_MISSING) {
            return fail(c, "collisions of '%s': cannot open the LXCat file '%s'", who, file);
        }
        if (at == HEM_MESH_PLACE_NOT_FILE) {
            return fail(c, "collisions of '%s': '%s' is not a regular file", who, file);
        }
        if (at == HEM_MESH_PLACE_OUTSIDE && c->gate->policy != HEM_MESH_ALLOW) {
            return fail(c,
                        "collisions of '%s': the LXCat file '%s' lies outside the scene's "
                        "folder",
                        who, file);
        }
    } else {
        snprintf(path, sizeof path, "%s%s", hem_path_is_absolute(file) ? "" : c->base, file);
    }
    if (strlen(path) >= size) {
        return fail(c, "collisions of '%s': the LXCat path is too long", who);
    }
    snprintf(out, size, "%s", path);
    return 0;
}

static int parse_collision_set(Ctx *c, const cJSON *it, HemScene *s, int index) {
    char where[96];
    snprintf(where, sizeof where, "collisions.sets[%d]", index);
    if (!cJSON_IsObject(it)) {
        return fail(c, "%s: must be an object", where);
    }
    const char *kind = get_string(c, it, "kind");
    HemCollisionKind k = HEM_COLL_ELECTRON;
    if (kind && strcmp(kind, "ion") == 0) {
        k = HEM_COLL_ION;
    } else if (kind && strcmp(kind, "electron") != 0) {
        return fail(c, "%s: 'kind' must be electron or ion", where);
    }
    HemCollisionSet cs;
    hem_collision_set_defaults(&cs, k);
    const char *sp = get_string(c, it, "species");
    if (!sp || !sp[0]) {
        return fail(c, "%s: 'species' must name the colliding species", where);
    }
    hem_utf8_copy(cs.species, sizeof cs.species, sp);
    const char *data = get_string(c, it, "cross_sections");
    if (data && strcmp(data, "lxcat") == 0) {
        cs.data = HEM_XS_LXCAT;
    } else if (data && strcmp(data, "argon") != 0) {
        return fail(c, "%s: 'cross_sections' must be argon or lxcat", where);
    }
    const char *ion = get_string(c, it, "ion_species");
    if (ion) {
        hem_utf8_copy(cs.ion_species, sizeof cs.ion_species, ion);
    }
    const char *target = get_string(c, it, "target");
    if (target) {
        hem_utf8_copy(cs.target, sizeof cs.target, target);
    }
    if (get_bool(c, it, "elastic", &cs.elastic, where) < 0 ||
        get_bool(c, it, "excitation", &cs.excitation, where) < 0 ||
        get_bool(c, it, "ionisation", &cs.ionisation, where) < 0 ||
        get_bool(c, it, "isotropic", &cs.isotropic, where) < 0 ||
        get_bool(c, it, "charge_exchange", &cs.charge_exchange, where) < 0) {
        return -1;
    }
    if (cs.data == HEM_XS_LXCAT) {
        const char *file = get_string(c, it, "file");
        if (!file || !file[0]) {
            return fail(c, "%s: LXCat cross-sections need 'file'", where);
        }
        if (lxcat_path(c, file, cs.file, sizeof cs.file, cs.species) != 0) {
            return -1;
        }
    }
    if (hem_scene_add_collision_set(s, &cs) < 0) {
        return fail(c, "collisions: at most %d sets", HEM_MAX_COLLISION_SETS);
    }
    return 0;
}

static int parse_collisions(Ctx *c, const cJSON *o, HemScene *s) {
    if (!cJSON_IsObject(o)) {
        return fail(c, "particles: 'collisions' must be an object");
    }
    HemCollisions *col = hem_scene_collisions(s);
    if (!col) {
        return fail(c, "out of memory");
    }
    double seed = (double)col->seed;
    if (get_bool(c, o, "enabled", &col->enabled, "collisions") < 0 ||
        get_number(c, o, "pressure", &col->pressure, 0, "collisions") < 0 ||
        get_number(c, o, "density", &col->density, 0, "collisions") < 0 ||
        get_number(c, o, "temperature", &col->temperature, 0, "collisions") < 0 ||
        get_number(c, o, "mass_amu", &col->mass_amu, 0, "collisions") < 0 ||
        get_number(c, o, "seed", &seed, 0, "collisions") < 0) {
        return -1;
    }
    if (cJSON_GetObjectItemCaseSensitive(o, "density") &&
        !cJSON_GetObjectItemCaseSensitive(o, "pressure")) {
        col->pressure = 0.0; /* the density sets the gas */
    }
    if (!(seed >= 0.0 && seed <= 4294967295.0)) {
        return fail(c, "collisions: 'seed' must be 0 .. 4294967295");
    }
    col->seed = (unsigned)seed;
    const char *gas = get_string(c, o, "gas");
    if (gas) {
        hem_utf8_copy(col->gas, sizeof col->gas, gas);
    }
    const cJSON *sets = cJSON_GetObjectItemCaseSensitive(o, "sets");
    if (sets && !cJSON_IsArray(sets)) {
        return fail(c, "collisions: 'sets' must be an array");
    }
    int i = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, sets) {
        if (parse_collision_set(c, it, s, i++) != 0) {
            return -1;
        }
    }
    return 0;
}

static const char *const k_yield_json[4] = {"constant", "argon_ion", "argon_ion_clean", "electron"};
static const char *const k_emit_json[2] = {"maxwellian", "chung_everhart"};

/* The index of `v` among `names`, or -1. */
static int name_index(const char *v, const char *const *names, int n) {
    for (int i = 0; v && i < n; ++i) {
        if (strcmp(v, names[i]) == 0) {
            return i;
        }
    }
    return -1;
}

static int parse_emission_rule(Ctx *c, const cJSON *it, HemScene *s, int index) {
    char where[96];
    snprintf(where, sizeof where, "secondary_emission.rules[%d]", index);
    if (!cJSON_IsObject(it)) {
        return fail(c, "%s: must be an object", where);
    }
    HemEmissionRule r;
    hem_emission_rule_defaults(&r);
    const char *surface = get_string(c, it, "surface");
    const char *species = get_string(c, it, "species");
    const char *electrons = get_string(c, it, "electrons");
    if (!species || !species[0] || !electrons || !electrons[0]) {
        return fail(c,
                    "%s: 'species' (the impacting species) and 'electrons' (the species "
                    "released) are needed",
                    where);
    }
    hem_utf8_copy(r.surface, sizeof r.surface, surface ? surface : "");
    hem_utf8_copy(r.species, sizeof r.species, species);
    hem_utf8_copy(r.electrons, sizeof r.electrons, electrons);
    const char *yield = get_string(c, it, "yield");
    if (yield) {
        r.model = name_index(yield, k_yield_json, 4);
        if (r.model < 0) {
            return fail(c, "%s: 'yield' must be constant, argon_ion, argon_ion_clean or electron",
                        where);
        }
    }
    const char *energy = get_string(c, it, "energy");
    if (energy) {
        r.energy = name_index(energy, k_emit_json, 2);
        if (r.energy < 0) {
            return fail(c, "%s: 'energy' must be maxwellian or chung_everhart", where);
        }
    }
    if (get_number(c, it, "gamma", &r.gamma, 0, where) < 0 ||
        get_number(c, it, "yield_max", &r.yield_max, 0, where) < 0 ||
        get_number(c, it, "energy_max_ev", &r.energy_max_ev, 0, where) < 0 ||
        get_number(c, it, "emit_ev", &r.emit_ev, 0, where) < 0) {
        return -1;
    }
    if (hem_scene_add_emission_rule(s, &r) < 0) {
        return fail(c, "secondary_emission: at most %d rules", HEM_MAX_EMISSION_RULES);
    }
    return 0;
}

static int parse_emission(Ctx *c, const cJSON *o, HemScene *s) {
    if (!cJSON_IsObject(o)) {
        return fail(c, "particles: 'secondary_emission' must be an object");
    }
    HemEmission *e = hem_scene_emission(s);
    if (!e) {
        return fail(c, "out of memory");
    }
    if (get_bool(c, o, "enabled", &e->enabled, "secondary_emission") < 0) {
        return -1;
    }
    const cJSON *rules = cJSON_GetObjectItemCaseSensitive(o, "rules");
    if (rules && !cJSON_IsArray(rules)) {
        return fail(c, "secondary_emission: 'rules' must be an array");
    }
    int i = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, rules) {
        if (parse_emission_rule(c, it, s, i++) != 0) {
            return -1;
        }
    }
    return 0;
}

static int parse_particle_settings(Ctx *c, const cJSON *root, HemScene *s) {
    const cJSON *o = cJSON_GetObjectItemCaseSensitive(root, "particles");
    if (!o) {
        return 0;
    }
    if (!cJSON_IsObject(o)) {
        return fail(c, "'particles' must be an object");
    }
    HemParticles *p = hem_scene_particles(s);
    if (!p) {
        return fail(c, "out of memory");
    }
    double max = (double)p->max, seed = (double)p->seed;
    if (get_number(c, o, "max", &max, 0, "particles") < 0 ||
        get_number(c, o, "seed", &seed, 0, "particles") < 0 ||
        get_vec3(c, o, "static_e", p->static_e, 0, "particles") < 0 ||
        get_vec3(c, o, "static_b", p->static_b, 0, "particles") < 0 ||
        get_bool(c, o, "hold_voltage", &p->hold_voltage, "particles") < 0) {
        return -1;
    }
    if (!(max >= 1.0 && max <= (double)HEM_PARTICLES_MAX)) {
        return fail(c, "particles: 'max' must be 1 .. %ld", HEM_PARTICLES_MAX);
    }
    if (!(seed >= 0.0 && seed <= 4294967295.0)) {
        return fail(c, "particles: 'seed' must be 0 .. 4294967295");
    }
    p->max = (long)max;
    p->seed = (unsigned)seed;
    const cJSON *col = cJSON_GetObjectItemCaseSensitive(o, "collisions");
    if (col && parse_collisions(c, col, s) != 0) {
        return -1;
    }
    const cJSON *em = cJSON_GetObjectItemCaseSensitive(o, "secondary_emission");
    return em ? parse_emission(c, em, s) : 0;
}

static int parse_scene(const char *text, const char *base, HemMeshGate *gate, HemScene *s,
                       char *err, size_t err_size) {
    Ctx c = {err, err_size, base, 0, 0, gate};
    if (gate) {
        gate->n_outside = gate->n_listed = 0;
    }
    hem_scene_init(s);
    size_t bad = 0;
    if (!hem_utf8_valid(text, strlen(text), &bad)) {
        fail(&c, "the scene is not UTF-8 text: byte %zu is not part of a valid UTF-8 character",
             bad);
        hem_scene_free(s);
        return -1;
    }
    cJSON *root = cJSON_Parse(text);
    if (!root) {
        const char *at = cJSON_GetErrorPtr();
        fail(&c, "JSON syntax error near: %.40s", at ? at : "?");
        hem_scene_free(s);
        return -1;
    }
    int rc = -1;
    double schema = 0.0;
    if (!cJSON_IsObject(root)) {
        fail(&c, "scene root must be an object");
        goto done;
    }
    if (get_number(&c, root, "schema_version", &schema, 1, "scene") < 0) {
        goto done;
    }
    if (schema != 1.0 && schema != (double)HEM_SCENE_SCHEMA_WORLD &&
        schema != (double)HEM_SCENE_SCHEMA_DESIGN) {
        fail(&c, "unsupported schema_version %g (expected 1 to %d)", schema, HEM_SCENE_SCHEMA_MAX);
        goto done;
    }
    c.schema = (int)schema;
    const char *name = get_string(&c, root, "name");
    if (name) {
        hem_utf8_copy(s->name, sizeof s->name, name);
    }
    if (parse_domain(&c, root, s) < 0 || parse_time(&c, root, s) < 0 ||
        parse_boundaries(&c, root, s) < 0 || parse_pml(&c, root, s) < 0 ||
        parse_solver(&c, root, s) < 0 || parse_materials(&c, root, s) < 0 ||
        parse_objects(&c, root, s) < 0 || parse_sources(&c, root, s) < 0 ||
        parse_plane_wave(&c, root, s) < 0 || parse_probes(&c, root, s) < 0 ||
        parse_monitors(&c, root, s) < 0 || parse_far_field(&c, root, s) < 0 ||
        parse_ports(&c, root, s) < 0 || parse_species(&c, root, s) < 0 ||
        parse_particle_sources(&c, root, s) < 0 || parse_particle_settings(&c, root, s) < 0 ||
        c.type_error) {
        goto done;
    }
    if (gate && gate->policy == HEM_MESH_REFUSE && gate->n_outside > 0) {
        char list[2048];
        hem_mesh_gate_list(gate, list, sizeof list);
        fail(&c,
             "the document names mesh files outside its folder, so they were not loaded: %s. "
             "Open it with allow_outside_meshes (hem-cli: --allow-outside-meshes) to load them "
             "this once",
             list);
        goto done;
    }
    if (c.schema >= 2 && hem_scene_world_parse(root, s, err, err_size) != 0) {
        goto done;
    }
    if (hem_scene_design_parse(root, s, err, err_size) != 0) {
        goto done;
    }
    rc = hem_scene_validate(s, err, err_size);
done:
    cJSON_Delete(root);
    if (rc != 0) {
        hem_scene_free(s);
    }
    return rc;
}

int hem_scene_parse_json(const char *text, HemScene *s, char *err, size_t err_size) {
    return parse_scene(text, "", NULL, s, err, err_size);
}

int hem_scene_parse_json_in_gated(const char *text, const char *file, HemScene *s,
                                  HemMeshGate *gate, char *err, size_t err_size) {
    /* relative mesh paths resolve against the folder of `file`, and every mesh path must
     * stay in it (mesh_gate.h) */
    char base[4096];
    hem_path_dir_of(file, base, sizeof base);
    HemMeshGate refuse;
    if (!gate) {
        memset(&refuse, 0, sizeof refuse);
        gate = &refuse;
    }
    return parse_scene(text, base, gate, s, err, err_size);
}

int hem_scene_parse_json_in(const char *text, const char *file, HemScene *s, char *err,
                            size_t err_size) {
    return hem_scene_parse_json_in_gated(text, file, s, NULL, err, err_size);
}

int hem_scene_load_json_gated(const char *path, HemScene *s, HemMeshGate *gate, char *err,
                              size_t err_size) {
    Ctx c = {err, err_size, "", 0, 0, NULL};
    FILE *f = fopen(path, "rb");
    if (!f) {
        return fail(&c, "cannot open '%s'", path);
    }
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (len >= 0 && fseek(f, 0, SEEK_SET) != 0) {
        len = -1;
    }
    if (len < 0 || len > (64L << 20)) {
        (void)fclose(f); /* read only */
        return fail(&c, "'%s': invalid size", path);
    }
    char *buf = (char *)malloc((size_t)len + 1);
    if (!buf) {
        (void)fclose(f); /* read only */
        return fail(&c, "out of memory");
    }
    size_t got = fread(buf, 1, (size_t)len, f);
    (void)fclose(f); /* read only */
    buf[got] = '\0';
    int rc = hem_scene_parse_json_in_gated(buf, path, s, gate, err, err_size);
    free(buf);
    return rc;
}

int hem_scene_load_json(const char *path, HemScene *s, char *err, size_t err_size) {
    /* a scene file is a document: its mesh files must be in its folder (mesh_gate.h) */
    return hem_scene_load_json_gated(path, s, NULL, err, err_size);
}
