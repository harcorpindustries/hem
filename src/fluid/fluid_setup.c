/*
 * Fluid module set-up: options, the scene's fluids and solids on the region's grid, the fluids'
 * properties (the materials' fluid groups, the thermodynamics library's gases for the ambient
 * medium), the walls' links and where each wall cuts its link, the lattice scales with their
 * stability checks, and the model the steppers read.
 */
#include "fluid/fluid.h"

#include "fluid/fluid_options.h"
#include "hem/hem.h"
#include "thermo/thermo.h"

#include <cJSON.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ferr(char *err, size_t n, const char *fmt, ...) HEM_PRINTF_LIKE(3, 4);
static int ferr(char *err, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
    return -1;
}

static char *dup_str(const char *s) {
    const size_t len = strlen(s ? s : "");
    char *d = (char *)malloc(len + 1);
    if (d) {
        memcpy(d, s ? s : "", len + 1);
    }
    return d;
}

static void *dup_mem(const void *p, size_t bytes) {
    if (!p) {
        return NULL;
    }
    void *d = malloc(bytes ? bytes : 1);
    if (d) {
        memcpy(d, p, bytes);
    }
    return d;
}

static size_t grid_cells(const HemGridSpec *g) {
    return (size_t)g->n[0] * g->n[1] * g->n[2];
}

static int enum_index(const char *s, const char *choices) {
    int i = 0;
    const char *p = choices;
    const size_t len = strlen(s ? s : "");
    while (p && *p) {
        const char *e = strchr(p, '|');
        const size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == len && strncmp(p, s, l) == 0) {
            return i;
        }
        ++i;
        p = e ? e + 1 : NULL;
    }
    return -1;
}

static void get_vec3(const cJSON *o, const char *key, double out[3]) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    for (int a = 0; a < 3; ++a) {
        const cJSON *e = cJSON_IsArray(v) ? cJSON_GetArrayItem(v, a) : v;
        out[a] = cJSON_IsNumber(e) ? e->valuedouble : 0.0;
    }
}

static int find_obj(const FlSetup *s, const char *name) {
    for (int i = 0; name && name[0] && i < s->nobj; ++i) {
        if (strcmp(s->obj_name[i], name) == 0) {
            return i;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ the lattices */

void fl_lattice_get(FlLattice l, FlLatticeDef *L) {
    static const int c27[FL_QMAX][3] = {
        {0, 0, 0},  {1, 0, 0},   {-1, 0, 0},  {0, 1, 0},   {0, -1, 0}, {0, 0, 1},   {0, 0, -1},
        {1, 1, 0},  {-1, -1, 0}, {1, -1, 0},  {-1, 1, 0},  {1, 0, 1},  {-1, 0, -1}, {1, 0, -1},
        {-1, 0, 1}, {0, 1, 1},   {0, -1, -1}, {0, 1, -1},  {0, -1, 1}, {1, 1, 1},   {-1, -1, -1},
        {1, 1, -1}, {-1, -1, 1}, {1, -1, 1},  {-1, 1, -1}, {-1, 1, 1}, {1, -1, -1}};
    const int q = l == FL_D3Q27 ? 27 : 19;
    memset(L, 0, sizeof *L);
    L->q = q;
    for (int i = 0; i < q; ++i) {
        int len2 = 0;
        for (int a = 0; a < 3; ++a) {
            L->c[i][a] = c27[i][a];
            len2 += c27[i][a] * c27[i][a];
        }
        if (q == 19) {
            L->w[i] = len2 == 0 ? 1.0 / 3.0 : len2 == 1 ? 1.0 / 18.0 : 1.0 / 36.0;
        } else {
            L->w[i] = len2 == 0   ? 8.0 / 27.0
                      : len2 == 1 ? 2.0 / 27.0
                      : len2 == 2 ? 1.0 / 54.0
                                  : 1.0 / 216.0;
        }
    }
    for (int i = 0; i < q; ++i) {
        for (int j = 0; j < q; ++j) {
            if (L->c[j][0] == -L->c[i][0] && L->c[j][1] == -L->c[i][1] &&
                L->c[j][2] == -L->c[i][2]) {
                L->opp[i] = j;
            }
            for (int a = 0; a < 3; ++a) {
                int same = 1;
                for (int b = 0; b < 3; ++b) {
                    same &= L->c[j][b] == (b == a ? -L->c[i][b] : L->c[i][b]);
                }
                if (same) {
                    L->refl[a][i] = j;
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ options */

static const char *const k_face_names[] = {"xmin", "xmax", "ymin", "ymax", "zmin", "zmax"};

void fl_config_free(FlConfig *cfg) {
    free(cfg->force);
    free(cfg->probe);
    free(cfg->plane);
    free(cfg->source);
    free(cfg->init);
    cfg->force = NULL;
    cfg->probe = NULL;
    cfg->plane = NULL;
    cfg->source = NULL;
    cfg->init = NULL;
    cfg->nforce = cfg->nprobe = cfg->nplane = cfg->nsource = cfg->ninit = 0;
}

/* The index of scalar `name` (-1: none). */
static int scalar_index(const FlConfig *cfg, const char *name) {
    for (int k = 0; name && k < cfg->nscalar; ++k) {
        if (strcmp(cfg->scalar[k].name, name) == 0) {
            return k;
        }
    }
    return -1;
}

/* Scalar values by name from a map option into val[1 + k], flagging them in set[1 + k]. */
static int scalar_map(const FlConfig *cfg, const cJSON *map, double *val, int *set,
                      const char *where, int idx, char *err, size_t n) {
    const cJSON *e;
    cJSON_ArrayForEach(e, map) {
        const int k = scalar_index(cfg, e->string);
        if (k < 0 || !cJSON_IsNumber(e)) {
            return ferr(err, n, "fluid: %s[%d]: no scalar '%s'", where, idx,
                        e->string ? e->string : "");
        }
        val[1 + k] = e->valuedouble;
        set[1 + k] = 1;
    }
    return 0;
}

/* The heat and scalar conditions of a boundary entry of this type (field 0 the temperature,
 * 1 + k scalar k). A velocity inlet's temperature of 0 stands for the reference. */
static int boundary_fields(const FlConfig *cfg, const HemOptionSet *bs, const cJSON *b,
                           FlFaceType type, FlTBc *t_type, double *t_value, int idx, char *err,
                           size_t n) {
    double val[FL_MAX_FIELDS] = {0.0};
    int set[FL_MAX_FIELDS] = {0};
    for (int k = 0; k < FL_MAX_FIELDS; ++k) {
        t_type[k] = FL_TBC_ZERO_FLUX;
        t_value[k] = 0.0;
    }
    if (type == FL_FACE_WALL || type == FL_FACE_VELOCITY) {
        if (scalar_map(cfg, cJSON_GetObjectItemCaseSensitive(b, "scalars"), val, set, "boundaries",
                       idx, err, n) != 0) {
            return -1;
        }
    }
    switch (type) {
    case FL_FACE_WALL: {
        const int th = enum_index(hem_option_string(bs, b, "thermal"),
                                  "insulated|temperature|heat_flux|coupled");
        if (th == 1) {
            t_type[0] = FL_TBC_VALUE;
            t_value[0] = hem_option_number(bs, b, "temperature");
        } else if (th == 2) {
            t_type[0] = FL_TBC_FLUX;
            t_value[0] = hem_option_number(bs, b, "heat_flux");
        } else if (th == 3) {
            t_type[0] = FL_TBC_COUPLED;
        }
        for (int k = 1; k < FL_MAX_FIELDS; ++k) {
            if (set[k]) {
                t_type[k] = FL_TBC_VALUE;
                t_value[k] = val[k];
            }
        }
        break;
    }
    case FL_FACE_VELOCITY:
        for (int k = 0; k < FL_MAX_FIELDS; ++k) {
            t_type[k] = FL_TBC_VALUE;
            t_value[k] = k == 0 ? hem_option_number(bs, b, "inlet_temperature") : val[k];
        }
        break;
    case FL_FACE_PRESSURE:
    case FL_FACE_OUTFLOW:
        for (int k = 0; k < FL_MAX_FIELDS; ++k) {
            t_type[k] = FL_TBC_ZERO_GRADIENT;
        }
        break;
    default:
        break; /* symmetry: no flux; periodic: none */
    }
    return 0;
}

static int parse_scalars(const cJSON *c, FlConfig *cfg, char *err, size_t n) {
    static const char *const reserved[] = {
        "u",         "p",          "rho",       "vorticity",
        "lighthill", "T",          "wall_heat", "wall_temperature",
        "gravity",   "temperature"};
    const HemOptionSet *ss = hem_option_set_find("fluid.scalar");
    const cJSON *it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(c, "scalars")) {
        if (hem_option_check(ss, it, "fluid scalar", err, n) != 0) {
            return -1;
        }
        if (cfg->nscalar == FL_MAX_SCALARS) {
            return ferr(err, n, "fluid: at most %d scalars", FL_MAX_SCALARS);
        }
        FlScalarDef *d = &cfg->scalar[cfg->nscalar];
        snprintf(d->name, sizeof d->name, "%s", hem_option_string(ss, it, "name"));
        const char *unit = hem_option_string(ss, it, "unit");
        snprintf(d->unit, sizeof d->unit, "%s", unit && unit[0] ? unit : "1");
        int dims[7];
        if (hem_unit_parse(d->unit, dims) != 0) {
            return ferr(err, n, "fluid: scalar '%s': '%s' is not an SI unit", d->name, d->unit);
        }
        d->diffusivity = hem_option_number(ss, it, "diffusivity");
        d->initial = hem_option_number(ss, it, "initial");
        d->schmidt_t = hem_option_number(ss, it, "turbulent_schmidt");
        for (size_t r = 0; r < sizeof reserved / sizeof reserved[0]; ++r) {
            if (strcmp(d->name, reserved[r]) == 0) {
                return ferr(err, n, "fluid: a scalar cannot be called '%s' (a field of the module)",
                            d->name);
            }
        }
        if (scalar_index(cfg, d->name) >= 0) {
            return ferr(err, n, "fluid: two scalars are called '%s'", d->name);
        }
        ++cfg->nscalar;
    }
    return 0;
}

/* Where a source or initial condition acts: an entity, a box (min and max) or a point. */
static int parse_place(const FlSetup *s, const HemOptionSet *set, const cJSON *it, FlPlace *pl,
                       const char *what, int idx, char *err, size_t n) {
    memset(pl, 0, sizeof *pl);
    pl->obj = -1;
    const char *ent = hem_option_string(set, it, "entity");
    if (ent && ent[0]) {
        pl->obj = find_obj(s, ent);
        if (pl->obj < 0) {
            return ferr(err, n, "fluid: %s[%d]: no object '%s'", what, idx, ent);
        }
        return 0;
    }
    if (cJSON_GetObjectItemCaseSensitive(it, "min") &&
        cJSON_GetObjectItemCaseSensitive(it, "max")) {
        get_vec3(it, "min", pl->lo);
        get_vec3(it, "max", pl->hi);
        pl->box = 1;
        return 0;
    }
    if (hem_option_find(set, "position") && cJSON_GetObjectItemCaseSensitive(it, "position")) {
        get_vec3(it, "position", pl->lo);
        pl->point = 1;
        return 0;
    }
    return ferr(err, n, "fluid: %s[%d]: give an entity, a box (min and max)%s", what, idx,
                hem_option_find(set, "position") ? " or a position" : "");
}

static int parse_sources(const FlSetup *s, const cJSON *c, FlConfig *cfg, char *err, size_t n) {
    const HemOptionSet *ss = hem_option_set_find("fluid.source");
    const HemOptionSet *is = hem_option_set_find("fluid.initial");
    const cJSON *src = cJSON_GetObjectItemCaseSensitive(c, "sources");
    const cJSON *ini = cJSON_GetObjectItemCaseSensitive(c, "initial");
    const int ns = cJSON_GetArraySize(src), ni = cJSON_GetArraySize(ini);
    cfg->source = (FlSourceDef *)calloc((size_t)(ns ? ns : 1), sizeof *cfg->source);
    cfg->init = (FlInitDef *)calloc((size_t)(ni ? ni : 1), sizeof *cfg->init);
    if (!cfg->source || !cfg->init) {
        return ferr(err, n, "out of memory");
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, src) {
        if (hem_option_check(ss, it, "fluid source", err, n) != 0) {
            return -1;
        }
        FlSourceDef *d = &cfg->source[cfg->nsource];
        const int idx = cfg->nsource;
        const char *name = hem_option_string(ss, it, "name");
        snprintf(d->name, sizeof d->name, "%s", name ? name : "");
        const char *qty = hem_option_string(ss, it, "quantity");
        if (qty && strcmp(qty, "temperature") == 0) {
            if (cfg->thermal == FL_THERMAL_NONE) {
                return ferr(err, n, "fluid: sources[%d]: a heat source needs thermal on", idx);
            }
            d->field = 0;
        } else {
            const int k = scalar_index(cfg, qty);
            if (k < 0) {
                return ferr(err, n, "fluid: sources[%d]: no scalar '%s'", idx, qty ? qty : "");
            }
            d->field = 1 + k;
        }
        d->rate = hem_option_number(ss, it, "rate");
        if (parse_place(s, ss, it, &d->at, "sources", idx, err, n) != 0) {
            return -1;
        }
        ++cfg->nsource;
    }
    cJSON_ArrayForEach(it, ini) {
        if (hem_option_check(is, it, "fluid initial condition", err, n) != 0) {
            return -1;
        }
        FlInitDef *d = &cfg->init[cfg->ninit];
        const int idx = cfg->ninit;
        if (parse_place(s, is, it, &d->at, "initial", idx, err, n) != 0) {
            return -1;
        }
        d->temperature = hem_option_number(is, it, "temperature");
        d->pressure = hem_option_number(is, it, "pressure");
        d->has_velocity = cJSON_GetObjectItemCaseSensitive(it, "velocity") != NULL;
        get_vec3(it, "velocity", d->velocity);
        double val[FL_MAX_FIELDS] = {0.0};
        int set[FL_MAX_FIELDS] = {0};
        if (scalar_map(cfg, cJSON_GetObjectItemCaseSensitive(it, "scalars"), val, set, "initial",
                       idx, err, n) != 0) {
            return -1;
        }
        for (int k = 0; k < cfg->nscalar; ++k) {
            d->scalar[k] = val[1 + k];
            d->scalar_set |= set[1 + k] ? 1u << k : 0u;
        }
        ++cfg->ninit;
    }
    return 0;
}

static int parse_boundaries(const FlSetup *s, const cJSON *c, FlConfig *cfg, char *err, size_t n) {
    const HemOptionSet *bs = hem_option_set_find("fluid.boundary");
    for (int f = 0; f < 6; ++f) {
        memset(&cfg->face[f], 0, sizeof cfg->face[f]);
        cfg->face[f].type = FL_FACE_WALL;
    }
    /* slot 0: the default surface, no-slip at its exact place */
    memset(&cfg->slot[0], 0, sizeof cfg->slot[0]);
    cfg->slot[0].obj = -1;
    cfg->slot[0].all = 1;
    cfg->slot[0].bouzidi = 1;
    cfg->nslot = 1;
    const cJSON *b;
    int idx = 0;
    cJSON_ArrayForEach(b, cJSON_GetObjectItemCaseSensitive(c, "boundaries")) {
        if (hem_option_check(bs, b, "fluid boundary", err, n) != 0) {
            return -1;
        }
        const int where = enum_index(hem_option_string(bs, b, "where"),
                                     "xmin|xmax|ymin|ymax|zmin|zmax|surface|all");
        const int type = enum_index(hem_option_string(bs, b, "type"),
                                    "wall|velocity|pressure|outflow|symmetry|periodic");
        if (where < 0 || type < 0) {
            return ferr(err, n, "fluid: boundaries[%d]: bad where or type", idx);
        }
        FlFace fc;
        memset(&fc, 0, sizeof fc);
        fc.type = (FlFaceType)type;
        get_vec3(b, "velocity", fc.velocity);
        fc.profile = enum_index(hem_option_string(bs, b, "profile"), "uniform|parabolic") == 1
                         ? FL_PROFILE_PARABOLIC
                         : FL_PROFILE_UNIFORM;
        fc.pressure = hem_option_number(bs, b, "pressure");
        fc.ramp = hem_option_number(bs, b, "ramp_time");
        fc.sponge = hem_option_number(bs, b, "sponge");
        fc.wall_function = enum_index(hem_option_string(bs, b, "wall_function"), "none|log") == 1;
        if (boundary_fields(cfg, bs, b, fc.type, fc.t_type, fc.t_value, idx, err, n) != 0) {
            return -1;
        }
        if (fc.t_type[0] == FL_TBC_COUPLED && where < 6) {
            return ferr(err, n,
                        "fluid: boundaries[%d]: a face of the box cannot be coupled (the "
                        "surfaces of bodies can)",
                        idx);
        }
        if (where < 6) {
            cfg->face[where] = fc;
        } else if (where == 7) {
            for (int f = 0; f < 6; ++f) {
                cfg->face[f] = fc;
                if (fc.t_type[0] == FL_TBC_COUPLED) {
                    cfg->face[f].t_type[0] = FL_TBC_ZERO_FLUX; /* faces: insulated */
                }
            }
        }
        if (where >= 6) {
            if (fc.type != FL_FACE_WALL) {
                if (where == 6) {
                    return ferr(err, n,
                                "fluid: boundaries[%d]: the surfaces of bodies can only be walls "
                                "(type wall)",
                                idx);
                }
                ++idx;
                continue; /* 'all' with an open type: the faces only */
            }
            if (cfg->nslot == FL_MAX_SLOTS) {
                return ferr(err, n, "fluid: more than %d surface conditions", FL_MAX_SLOTS - 1);
            }
            FlSlot *sl = &cfg->slot[cfg->nslot];
            memset(sl, 0, sizeof *sl);
            const char *ent = hem_option_string(bs, b, "entity");
            const char *mat = hem_option_string(bs, b, "material");
            sl->obj = -1;
            if (ent && ent[0]) {
                sl->obj = find_obj(s, ent);
                if (sl->obj < 0) {
                    return ferr(err, n, "fluid: boundaries[%d]: no object '%s'", idx, ent);
                }
            }
            snprintf(sl->mat, sizeof sl->mat, "%s", mat ? mat : "");
            sl->all = sl->obj < 0 && !sl->mat[0];
            sl->bouzidi =
                enum_index(hem_option_string(bs, b, "interpolation"), "bouzidi|bounce_back") != 1;
            sl->wall_function = fc.wall_function;
            memcpy(sl->velocity, fc.velocity, sizeof sl->velocity);
            get_vec3(b, "angular_velocity", sl->angular);
            sl->ramp = fc.ramp;
            memcpy(sl->t_type, fc.t_type, sizeof sl->t_type);
            memcpy(sl->t_value, fc.t_value, sizeof sl->t_value);
            if (cJSON_GetObjectItemCaseSensitive(b, "center")) {
                get_vec3(b, "center", sl->centre);
            } else if (sl->obj >= 0) {
                for (int a = 0; a < 3; ++a) {
                    sl->centre[a] = 0.5 * (s->obj_lo[sl->obj][a] + s->obj_hi[sl->obj][a]);
                }
            } else {
                for (int a = 0; a < 3; ++a) {
                    sl->centre[a] = s->grid.origin[a] + 0.5 * s->grid.n[a] * s->grid.cell[a];
                }
            }
            ++cfg->nslot;
        }
        ++idx;
    }
    cfg->periodic = 0;
    for (int a = 0; a < 3; ++a) {
        const int lo = cfg->face[2 * a].type == FL_FACE_PERIODIC;
        const int hi = cfg->face[2 * a + 1].type == FL_FACE_PERIODIC;
        if (lo != hi) {
            return ferr(err, n, "fluid: %s and %s must both be periodic", k_face_names[2 * a],
                        k_face_names[2 * a + 1]);
        }
        cfg->periodic |= lo ? 1u << a : 0u;
    }
    return 0;
}

static int parse_lists(const FlSetup *s, const cJSON *c, FlConfig *cfg, char *err, size_t n) {
    const HemOptionSet *fs = hem_option_set_find("fluid.force");
    const HemOptionSet *ps = hem_option_set_find("fluid.probe");
    const HemOptionSet *ls = hem_option_set_find("fluid.plane");
    const cJSON *forces = cJSON_GetObjectItemCaseSensitive(c, "forces");
    const cJSON *probes = cJSON_GetObjectItemCaseSensitive(c, "probes");
    const cJSON *planes = cJSON_GetObjectItemCaseSensitive(c, "planes");
    const int nf = cJSON_GetArraySize(forces), np = cJSON_GetArraySize(probes);
    const int nl = cJSON_GetArraySize(planes);
    cfg->force = (FlForceDef *)calloc((size_t)(nf ? nf : 1), sizeof *cfg->force);
    cfg->probe = (FlProbeDef *)calloc((size_t)(np ? np : 1), sizeof *cfg->probe);
    cfg->plane = (FlPlaneDef *)calloc((size_t)(nl ? nl : 1), sizeof *cfg->plane);
    if (!cfg->force || !cfg->probe || !cfg->plane) {
        return ferr(err, n, "out of memory");
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, forces) {
        if (hem_option_check(fs, it, "fluid force", err, n) != 0) {
            return -1;
        }
        FlForceDef *d = &cfg->force[cfg->nforce];
        snprintf(d->name, sizeof d->name, "%s", hem_option_string(fs, it, "name"));
        const char *ent = hem_option_string(fs, it, "entity");
        const char *mat = hem_option_string(fs, it, "material");
        d->obj = -1;
        if (ent && ent[0]) {
            d->obj = find_obj(s, ent);
            if (d->obj < 0) {
                return ferr(err, n, "fluid: forces '%s': no object '%s'", d->name, ent);
            }
        }
        snprintf(d->mat, sizeof d->mat, "%s", mat ? mat : "");
        d->area = hem_option_number(fs, it, "reference_area");
        d->length = hem_option_number(fs, it, "reference_length");
        d->velocity = hem_option_number(fs, it, "reference_velocity");
        d->drag_axis = enum_index(hem_option_string(fs, it, "drag_axis"), "x|y|z");
        d->lift_axis = enum_index(hem_option_string(fs, it, "lift_axis"), "x|y|z");
        for (int k = 0; k < cfg->nforce; ++k) {
            if (strcmp(cfg->force[k].name, d->name) == 0) {
                return ferr(err, n, "fluid: two forces are called '%s'", d->name);
            }
        }
        ++cfg->nforce;
    }
    cJSON_ArrayForEach(it, probes) {
        if (hem_option_check(ps, it, "fluid probe", err, n) != 0) {
            return -1;
        }
        FlProbeDef *d = &cfg->probe[cfg->nprobe];
        snprintf(d->name, sizeof d->name, "%s", hem_option_string(ps, it, "name"));
        get_vec3(it, "position", d->pos);
        const char *ent = hem_option_string(ps, it, "entity");
        if (ent && ent[0]) {
            const int o = find_obj(s, ent);
            if (o < 0) {
                return ferr(err, n, "fluid: probes '%s': no object '%s'", d->name, ent);
            }
            for (int a = 0; a < 3; ++a) {
                d->pos[a] += 0.5 * (s->obj_lo[o][a] + s->obj_hi[o][a]);
            }
        }
        for (int k = 0; k < cfg->nprobe; ++k) {
            if (strcmp(cfg->probe[k].name, d->name) == 0) {
                return ferr(err, n, "fluid: two probes are called '%s'", d->name);
            }
        }
        ++cfg->nprobe;
    }
    cJSON_ArrayForEach(it, planes) {
        if (hem_option_check(ls, it, "fluid plane", err, n) != 0) {
            return -1;
        }
        FlPlaneDef *d = &cfg->plane[cfg->nplane++];
        snprintf(d->name, sizeof d->name, "%s", hem_option_string(ls, it, "name"));
        d->axis = enum_index(hem_option_string(ls, it, "axis"), "x|y|z");
        d->position = hem_option_number(ls, it, "position");
    }
    return 0;
}

int fl_config_parse(const FlSetup *s, FlConfig *cfg, char *err, size_t n) {
    memset(cfg, 0, sizeof *cfg);
    cJSON *c = cJSON_Parse(s->json ? s->json : "{}");
    if (!c) {
        return ferr(err, n, "configuration is not valid JSON");
    }
    const HemOptionSet *set = hem_option_set_find("module.fluid");
    if (hem_option_check(set, c, "fluid", err, n) != 0) {
        cJSON_Delete(c);
        return -1;
    }
    cfg->device = (FlDevice)enum_index(hem_option_string(set, c, "device"), "auto|cpu|gpu");
    cfg->solver =
        (FlSolver)enum_index(hem_option_string(set, c, "solver"), "lbm|projection|compressible");
    cfg->equations = enum_index(hem_option_string(set, c, "equations"), "navier_stokes|euler") == 1
                         ? FL_EQ_EULER
                         : FL_EQ_NAVIER_STOKES;
    {
        const int r =
            enum_index(hem_option_string(set, c, "reconstruction"), "muscl|weno5|first_order");
        const int l = enum_index(hem_option_string(set, c, "limiter"), "van_leer|minmod|mc");
        const int rs = enum_index(hem_option_string(set, c, "riemann"), "hllc|hll|rusanov");
        cfg->reconstruction = r < 0 ? FL_RECON_MUSCL : (FlReconstruction)r;
        cfg->limiter = l < 0 ? FL_LIMITER_VAN_LEER : (FlLimiter)l;
        cfg->riemann = rs < 0 ? FL_RIEMANN_HLLC : (FlRiemann)rs;
        cfg->time_scheme =
            enum_index(hem_option_string(set, c, "time_integration"), "ssp_rk3|ssp_rk2") == 1
                ? FL_RK_SSP2
                : FL_RK_SSP3;
    }
    cfg->advection = enum_index(hem_option_string(set, c, "advection"), "van_leer|central") == 1
                         ? FL_ADVECTION_CENTRAL
                         : FL_ADVECTION_VAN_LEER;
    cfg->cfl = hem_option_number(set, c, "cfl");
    cfg->p_tolerance = hem_option_number(set, c, "pressure_tolerance");
    cfg->p_iterations = (int)hem_option_number(set, c, "pressure_iterations");
    cfg->lattice =
        enum_index(hem_option_string(set, c, "lattice"), "d3q19|d3q27") == 1 ? FL_D3Q27 : FL_D3Q19;
    cfg->collision =
        (FlCollision)enum_index(hem_option_string(set, c, "collision"), "bgk|trt|regularized");
    cfg->magic = hem_option_number(set, c, "trt_magic");
    cfg->turbulence =
        (FlTurbulence)enum_index(hem_option_string(set, c, "turbulence"), "none|smagorinsky|wale");
    cfg->c_smag = hem_option_number(set, c, "smagorinsky_constant");
    cfg->c_wale = hem_option_number(set, c, "wale_constant");
    cfg->velocity_scale = hem_option_number(set, c, "velocity_scale");
    cfg->length_scale = hem_option_number(set, c, "length_scale");
    cfg->mach = hem_option_number(set, c, "mach");
    cfg->mach_limit = hem_option_number(set, c, "mach_limit");
    cfg->min_tau = hem_option_number(set, c, "min_tau");
    cfg->max_tau = hem_option_number(set, c, "max_tau");
    cfg->time_step = hem_option_number(set, c, "time_step");
    cfg->temperature = hem_option_number(set, c, "temperature");
    if (!cJSON_GetObjectItemCaseSensitive(c, "temperature") && s->has_env &&
        s->env_temperature > 0.0) {
        cfg->temperature = s->env_temperature;
    }
    cfg->pressure = hem_option_number(set, c, "pressure");
    if (!(cfg->pressure > 0.0)) {
        cfg->pressure = s->has_env && s->env_pressure > 0.0 ? s->env_pressure : 101325.0;
    }
    get_vec3(c, "initial_velocity", cfg->initial_velocity);
    get_vec3(c, "body_force", cfg->body_force);
    cfg->sample_interval = hem_option_number(set, c, "sample_interval");
    cfg->average_start = hem_option_number(set, c, "average_start");
    cfg->max_samples = (long)hem_option_number(set, c, "max_samples");
    if ((int)cfg->collision < 0 || (int)cfg->turbulence < 0 || (int)cfg->device < 0) {
        cJSON_Delete(c);
        return ferr(err, n, "fluid: bad collision, turbulence or device");
    }
    const cJSON *units = cJSON_GetObjectItemCaseSensitive(c, "units");
    if (units) {
        const HemOptionSet *us = hem_option_set_find("units");
        if (hem_option_number(us, units, "length") != 1.0 ||
            hem_option_number(us, units, "time") != 1.0 ||
            hem_option_number(us, units, "energy") != 1.0) {
            cJSON_Delete(c);
            return ferr(err, n, "the fluid module works in SI units: leave 'units' out");
        }
    }
    cfg->thermal =
        (FlThermal)enum_index(hem_option_string(set, c, "thermal"), "none|boussinesq|passive");
    get_vec3(c, "temperature_gradient", cfg->t_gradient);
    cfg->t_noise = hem_option_number(set, c, "temperature_noise");
    cfg->seed = (uint32_t)hem_option_number(set, c, "seed");
    cfg->expansion = hem_option_number(set, c, "expansion");
    cfg->prandtl_t = hem_option_number(set, c, "turbulent_prandtl");
    cfg->gravity =
        (FlGravity)enum_index(hem_option_string(set, c, "gravity"), "environment|fixed|none");
    get_vec3(c, "gravity_vector", cfg->gravity_vector);
    if ((int)cfg->thermal < 0 || (int)cfg->gravity < 0) {
        cJSON_Delete(c);
        return ferr(err, n, "fluid: bad thermal or gravity");
    }
    if (cfg->thermal == FL_THERMAL_NONE) {
        memset(cfg->t_gradient, 0, sizeof cfg->t_gradient);
        cfg->t_noise = 0.0;
    }
    if (cfg->solver == FL_SOLVER_COMPRESSIBLE) {
        if (cfg->thermal == FL_THERMAL_BOUSSINESQ) {
            cJSON_Delete(c);
            return ferr(err, n,
                        "fluid: the compressible solver has the full buoyancy of its density, not "
                        "Boussinesq's: leave thermal out and give gravity as body_force");
        }
        /* the energy equation is part of compressible flow: its temperature is always carried */
        cfg->thermal = FL_THERMAL_PASSIVE;
    }
    int rc = parse_scalars(c, cfg, err, n);
    if (rc == 0) {
        rc = parse_boundaries(s, c, cfg, err, n);
    }
    if (rc == 0) {
        rc = parse_lists(s, c, cfg, err, n);
    }
    if (rc == 0) {
        rc = parse_sources(s, c, cfg, err, n);
    }
    cJSON_Delete(c);
    if (rc != 0) {
        fl_config_free(cfg);
    }
    return rc;
}

/* ------------------------------------------------------------------ setups */

void fl_setup_free(FlSetup *s) {
    if (!s) {
        return;
    }
    free(s->json);
    free(s->mat);
    free(s->cell_mat);
    free(s->cell_obj);
    free(s->link);
    free(s->obj_name);
    free(s->obj_lo);
    free(s->obj_hi);
    free(s->obj_mat);
    free(s);
}

FlSetup *fl_setup_copy(const FlSetup *s) {
    FlSetup *d = (FlSetup *)calloc(1, sizeof *d);
    if (!d) {
        return NULL;
    }
    *d = *s;
    const size_t cells = grid_cells(&s->grid);
    d->json = dup_str(s->json);
    d->mat = (FlMaterial *)dup_mem(s->mat, (size_t)s->nmat * sizeof *s->mat);
    d->cell_mat = (int *)dup_mem(s->cell_mat, cells * sizeof(int));
    d->cell_obj = (int *)dup_mem(s->cell_obj, cells * sizeof(int));
    d->link = (FlLink *)dup_mem(s->link, (size_t)s->nlink * sizeof *s->link);
    d->obj_name =
        (char(*)[HEM_NAME_MAX])dup_mem(s->obj_name, (size_t)s->nobj * sizeof *s->obj_name);
    d->obj_lo = (double(*)[3])dup_mem(s->obj_lo, (size_t)s->nobj * sizeof *s->obj_lo);
    d->obj_hi = (double(*)[3])dup_mem(s->obj_hi, (size_t)s->nobj * sizeof *s->obj_hi);
    d->obj_mat = (char(*)[HEM_NAME_MAX])dup_mem(s->obj_mat, (size_t)s->nobj * sizeof *s->obj_mat);
    if (!d->json || (s->mat && !d->mat) || (s->cell_mat && !d->cell_mat) ||
        (s->cell_obj && !d->cell_obj) || (s->link && !d->link) || (s->obj_name && !d->obj_name) ||
        (s->obj_lo && !d->obj_lo) || (s->obj_hi && !d->obj_hi) || (s->obj_mat && !d->obj_mat)) {
        fl_setup_free(d);
        return NULL;
    }
    return d;
}

static FlSetup *setup_new(const char *json, const HemGridSpec *g, char *err, size_t n) {
    FlSetup *s = (FlSetup *)calloc(1, sizeof *s);
    const size_t cells = grid_cells(g);
    if (s) {
        memcpy(s->magic, FL_MAGIC, 4);
        s->grid = *g;
        s->json = dup_str(json ? json : "{}");
        s->cell_mat = (int *)malloc((cells ? cells : 1) * sizeof(int));
        s->cell_obj = (int *)malloc((cells ? cells : 1) * sizeof(int));
    }
    if (!s || !s->json || !s->cell_mat || !s->cell_obj) {
        fl_setup_free(s);
        ferr(err, n, "out of memory for %zu cells", cells);
        return NULL;
    }
    return s;
}

static int add_material(FlSetup *s, const FlMaterial *m) {
    if (s->nmat == FL_MAX_MATS) {
        return -1;
    }
    FlMaterial *a = (FlMaterial *)realloc(s->mat, (size_t)(s->nmat + 1) * sizeof *a);
    if (!a) {
        return -1;
    }
    s->mat = a;
    s->mat[s->nmat] = *m;
    return s->nmat++;
}

#define FL_SOLID     (-1)
#define FL_MAT_ERROR (-1000000)

/* The ambient medium of the environment: its gas mixture at T and p (dry air without one). */
static int ambient_material(FlSetup *s, double T, double p, char *err, size_t n) {
    for (int i = 0; i < s->nmat; ++i) {
        if (s->mat[i].ambient) {
            return i;
        }
    }
    HemGasMixture gm;
    char e2[256];
    if (hem_gas_mixture(s->env_nspecies, (const char(*)[16])s->env_species, s->env_fraction, T, &gm,
                        e2, sizeof e2) != 0) {
        ferr(err, n, "fluid: the environment's gas: %s", e2);
        return FL_MAT_ERROR;
    }
    FlMaterial m;
    memset(&m, 0, sizeof m);
    snprintf(m.name, sizeof m.name, "environment");
    m.ambient = 1;
    m.rho = s->has_env && s->env_density > 0.0 ? s->env_density
                                               : p * gm.molar_mass / (HEM_R_UNIVERSAL * T);
    m.mu = gm.mu;
    m.nu = m.mu / m.rho;
    m.k = gm.k;
    m.cp = gm.cp;
    m.gas = 1;
    m.gamma = gm.gamma;
    m.molar_mass = gm.molar_mass;
    const int i = add_material(s, &m);
    if (i < 0) {
        ferr(err, n, "fluid: too many fluid materials (at most %d)", FL_MAX_MATS);
        return FL_MAT_ERROR;
    }
    return i;
}

/* A fluid material (>= 0) or a solid (FL_SOLID) for a material name; FL_MAT_ERROR: error. */
static int material_code(FlSetup *s, const HemScene *sc, const char *name, double T, double p,
                         char *err, size_t n) {
    for (int i = 0; i < s->nmat; ++i) {
        if (!s->mat[i].ambient && strcmp(s->mat[i].name, name) == 0) {
            return i;
        }
    }
    HemMaterialPhysics lib;
    const HemMaterialPhysics *ph = sc ? hem_scene_material_physics(sc, name) : NULL;
    const int in_scene = sc && hem_scene_find_material(sc, name) >= 0;
    if (!ph && !in_scene) {
        HemMaterial em;
        char e2[256];
        if (hem_material_library_get(name, &em, &lib, e2, sizeof e2) != 0) {
            ferr(err, n, "fluid: no material '%s' in the scene or the library", name);
            return FL_MAT_ERROR;
        }
        ph = &lib;
    }
    if (!ph || !ph->has_fluid) {
        return FL_SOLID;
    }
    FlMaterial m;
    memset(&m, 0, sizeof m);
    snprintf(m.name, sizeof m.name, "%s", name);
    m.mu = hem_property_eval(&ph->viscosity, T);
    if (ph->eos == HEM_EOS_IDEAL_GAS && ph->molar_mass > 0.0) {
        m.rho = p * ph->molar_mass / (HEM_R_UNIVERSAL * T);
    } else {
        m.rho = hem_property_eval(&ph->density, T);
    }
    if (!(m.mu > 0.0) || !(m.rho > 0.0)) {
        ferr(err, n,
             "fluid: material '%s' needs a viscosity and a density (or an ideal-gas molar mass) "
             "in its fluid group",
             name);
        return FL_MAT_ERROR;
    }
    m.nu = m.mu / m.rho;
    m.k = hem_property_eval(&ph->conductivity, T);
    m.cp = hem_property_eval(&ph->heat_capacity, T);
    m.gas = ph->eos == HEM_EOS_IDEAL_GAS;
    m.beta = ph->expansion;
    if (m.gas) {
        m.gamma = ph->gamma;
        m.molar_mass = ph->molar_mass;
        if (!(m.cp > 0.0) && m.gamma > 1.0 && m.molar_mass > 0.0) {
            /* a calorically perfect gas: cp = gamma R / ((gamma - 1) M) */
            m.cp = m.gamma * HEM_R_UNIVERSAL / ((m.gamma - 1.0) * m.molar_mass);
        }
    }
    const int i = add_material(s, &m);
    if (i < 0) {
        ferr(err, n, "fluid: too many fluid materials (at most %d)", FL_MAX_MATS);
        return FL_MAT_ERROR;
    }
    return i;
}

static int background_code(FlSetup *s, const HemScene *sc, const cJSON *c, double T, double p,
                           char *err, size_t n) {
    const char *bg = hem_option_string(hem_option_set_find("module.fluid"), c, "background");
    snprintf(s->bg_name, sizeof s->bg_name, "%s", bg && bg[0] ? bg : "environment");
    if (!bg || strcmp(bg, "environment") == 0) {
        return ambient_material(s, T, p, err, n);
    }
    if (strcmp(bg, "none") == 0 || !bg[0]) {
        return FL_SOLID;
    }
    return material_code(s, sc, bg, T, p, err, n);
}

static void environment_from(FlSetup *s, const HemScene *sc, const char *name) {
    if (!sc || !sc->world) {
        return;
    }
    char want[HEM_FIELD_NAME_MAX];
    snprintf(want, sizeof want, "%s.wall_temperature", name);
    for (int i = 0; i < sc->world->n_couplings; ++i) {
        s->coupled_wall_t |= strcmp(sc->world->couplings[i].to, want) == 0;
    }
    snprintf(want, sizeof want, "%s.force_density", name);
    for (int i = 0; i < sc->world->n_couplings; ++i) {
        s->coupled_force |= strcmp(sc->world->couplings[i].to, want) == 0;
    }
    const HemEnvironmentSpec *e = &sc->world->environment;
    s->has_env = e->present;
    if (e->present) {
        s->env_pressure = e->pressure;
        s->env_temperature = e->temperature;
        s->env_density = e->density;
        s->env_nspecies = e->n_species > 16 ? 16 : e->n_species;
        for (int i = 0; i < s->env_nspecies; ++i) {
            snprintf(s->env_species[i], sizeof s->env_species[i], "%s", e->species[i]);
            s->env_fraction[i] = e->fraction[i];
        }
        if (e->gravity_model == 1) {
            memcpy(s->env_gravity, e->gravity, sizeof s->env_gravity);
        }
    }
}

static int objects_from(FlSetup *s, const HemScene *sc) {
    if (!sc || sc->n_shapes == 0) {
        return 0;
    }
    const size_t no = (size_t)sc->n_shapes;
    s->obj_name = (char(*)[HEM_NAME_MAX])calloc(no, sizeof *s->obj_name);
    s->obj_mat = (char(*)[HEM_NAME_MAX])calloc(no, sizeof *s->obj_mat);
    s->obj_lo = (double(*)[3])calloc(no, sizeof *s->obj_lo);
    s->obj_hi = (double(*)[3])calloc(no, sizeof *s->obj_hi);
    if (!s->obj_name || !s->obj_mat || !s->obj_lo || !s->obj_hi) {
        return -1;
    }
    for (int i = 0; i < sc->n_shapes; ++i) {
        hem_shape_bounds(&sc->shapes[i], s->obj_lo[i], s->obj_hi[i]);
        snprintf(s->obj_name[i], HEM_NAME_MAX, "%s", sc->shapes[i].name);
        const int m = sc->shapes[i].material;
        snprintf(s->obj_mat[i], HEM_NAME_MAX, "%s",
                 m >= 0 && m < sc->n_materials ? sc->materials[m].name : "");
    }
    s->nobj = sc->n_shapes;
    return 0;
}

/* The topmost object containing p (-1: none). */
static int object_at(const HemScene *sc, const double p[3]) {
    for (int o = sc ? sc->n_shapes - 1 : -1; o >= 0; --o) {
        if (hem_shape_contains(&sc->shapes[o], p)) {
            return o;
        }
    }
    return -1;
}

/* Is the point a wall? (the object there, or the background, has no fluid group) */
static int solid_at(const HemScene *sc, int bg, const int *obj_code, const double p[3]) {
    const int o = object_at(sc, p);
    const int code = o >= 0 ? obj_code[o] : bg;
    return code < 0;
}

/* Wall links: for every fluid cell and direction whose upstream cell (across periodic faces) is
 * a wall, where the wall cuts the link (bisection on the scene's geometry). */
static int compute_links(FlSetup *s, const HemScene *sc, int bg, const int *obj_code,
                         unsigned periodic, char *err, size_t n) {
    FlLatticeDef lat;
    fl_lattice_get(FL_D3Q27, &lat);
    const FlLatticeDef *L = &lat;
    const HemGridSpec *g = &s->grid;
    const long nx = g->n[0], ny = g->n[1], nz = g->n[2];
    int cap = 0;
    s->nlink = 0;
    size_t q = 0;
    for (long k = 0; k < nz; ++k) {
        for (long j = 0; j < ny; ++j) {
            for (long i = 0; i < nx; ++i, ++q) {
                if (s->cell_mat[q] < 0) {
                    continue;
                }
                for (int d = 1; d < L->q; ++d) {
                    long u[3] = {i - L->c[d][0], j - L->c[d][1], k - L->c[d][2]};
                    const long nn[3] = {nx, ny, nz};
                    int out = 0;
                    for (int a = 0; a < 3; ++a) {
                        if (u[a] < 0 || u[a] >= nn[a]) {
                            if (periodic & (1u << a)) {
                                u[a] = (u[a] + nn[a]) % nn[a];
                            } else {
                                out = 1;
                            }
                        }
                    }
                    if (out) {
                        continue;
                    }
                    const size_t uq =
                        (size_t)u[0] + (size_t)nx * ((size_t)u[1] + (size_t)ny * (size_t)u[2]);
                    if (s->cell_mat[uq] >= 0) {
                        continue;
                    }
                    /* the link from the fluid centre towards the wall's centre, in metres (not
                     * wrapped: the geometry is periodic like the flow) */
                    const double x0[3] = {g->origin[0] + ((double)i + 0.5) * g->cell[0],
                                          g->origin[1] + ((double)j + 0.5) * g->cell[1],
                                          g->origin[2] + ((double)k + 0.5) * g->cell[2]};
                    double lo = 0.0, hi = 1.0;
                    for (int it = 0; it < 24; ++it) {
                        const double t = 0.5 * (lo + hi);
                        double pt[3];
                        for (int a = 0; a < 3; ++a) {
                            pt[a] = x0[a] - t * L->c[d][a] * g->cell[a];
                            const double len = (double)g->n[a] * g->cell[a];
                            if (periodic & (1u << a)) {
                                const double r = pt[a] - g->origin[a];
                                pt[a] = g->origin[a] + r - floor(r / len) * len;
                            }
                        }
                        if (solid_at(sc, bg, obj_code, pt)) {
                            hi = t;
                        } else {
                            lo = t;
                        }
                    }
                    double qf = 0.5 * (lo + hi);
                    qf = qf < 1e-3 ? 1e-3 : qf > 1.0 ? 1.0 : qf;
                    if (s->nlink == cap) {
                        cap = cap ? 2 * cap : 1024;
                        FlLink *nl = (FlLink *)realloc(s->link, (size_t)cap * sizeof *nl);
                        if (!nl) {
                            return ferr(err, n, "out of memory for the wall links");
                        }
                        s->link = nl;
                    }
                    FlLink *lk = &s->link[s->nlink++];
                    lk->cell = (uint32_t)q;
                    lk->dir = (uint8_t)d;
                    lk->q = (float)qf;
                    lk->obj = s->cell_obj[uq];
                }
            }
        }
    }
    return 0;
}

static int paint(FlSetup *s, const HemScene *sc, const cJSON *c, char *err, size_t n) {
    FlConfig cfg;
    if (fl_config_parse(s, &cfg, err, n) != 0) {
        return -1;
    }
    const double T = cfg.temperature, p = cfg.pressure;
    const unsigned periodic = cfg.periodic;
    fl_config_free(&cfg);
    const int bg = background_code(s, sc, c, T, p, err, n);
    if (bg == FL_MAT_ERROR) {
        return -1;
    }
    const int nobj = sc ? sc->n_shapes : 0;
    int *code = (int *)calloc((size_t)(nobj ? nobj : 1), sizeof(int));
    if (!code) {
        return ferr(err, n, "out of memory");
    }
    int rc = 0;
    for (int o = 0; o < nobj && rc == 0; ++o) {
        const int em = sc->shapes[o].material;
        code[o] = em >= 0 && em < sc->n_materials
                      ? material_code(s, sc, sc->materials[em].name, T, p, err, n)
                      : bg;
        rc = code[o] == FL_MAT_ERROR ? -1 : 0;
    }
    const HemGridSpec *g = &s->grid;
    size_t q = 0;
    for (unsigned k = 0; rc == 0 && k < g->n[2]; ++k) {
        for (unsigned j = 0; j < g->n[1]; ++j) {
            for (unsigned i = 0; i < g->n[0]; ++i, ++q) {
                const double pt[3] = {g->origin[0] + ((double)i + 0.5) * g->cell[0],
                                      g->origin[1] + ((double)j + 0.5) * g->cell[1],
                                      g->origin[2] + ((double)k + 0.5) * g->cell[2]};
                const int o = object_at(sc, pt);
                s->cell_obj[q] = o;
                s->cell_mat[q] = o >= 0 ? code[o] : bg;
            }
        }
    }
    if (rc == 0) {
        rc = compute_links(s, sc, bg, code, periodic, err, n);
    }
    free(code);
    return rc;
}

FlSetup *fl_prepare(const HemScene *sc, const HemPhysicsSpec *p, const HemGridSpec *g, char *err,
                    size_t n) {
    cJSON *c = cJSON_Parse(p->config ? p->config : "{}");
    if (!c) {
        ferr(err, n, "physics '%s': configuration is not valid JSON", p->name);
        return NULL;
    }
    FlSetup *s = setup_new(p->config, g, err, n);
    int rc = s ? 0 : -1;
    if (rc == 0) {
        environment_from(s, sc, p->name);
        rc = objects_from(s, sc) == 0 ? 0 : ferr(err, n, "out of memory");
    }
    if (rc == 0) {
        rc = paint(s, sc, c, err, n);
    }
    cJSON_Delete(c);
    if (rc != 0) {
        fl_setup_free(s);
        return NULL;
    }
    return s;
}

FlSetup *fl_setup_from_json(const char *json, const HemGridSpec *g, char *err, size_t n) {
    cJSON *c = cJSON_Parse(json ? json : "{}");
    if (!c) {
        ferr(err, n, "configuration is not valid JSON");
        return NULL;
    }
    FlSetup *s = setup_new(json, g, err, n);
    const int rc = s ? paint(s, NULL, c, err, n) : -1;
    cJSON_Delete(c);
    if (rc != 0) {
        fl_setup_free(s);
        return NULL;
    }
    return s;
}

/* ------------------------------------------------------------------ lattice scales */

/* The fastest speed the boundaries and the initial state ask for (m/s). */
static double speed_scale(const FlSetup *s, const FlConfig *cfg) {
    double u = sqrt(cfg->initial_velocity[0] * cfg->initial_velocity[0] +
                    cfg->initial_velocity[1] * cfg->initial_velocity[1] +
                    cfg->initial_velocity[2] * cfg->initial_velocity[2]);
    for (int f = 0; f < 6; ++f) {
        const FlFace *fc = &cfg->face[f];
        if (fc->type == FL_FACE_WALL || fc->type == FL_FACE_VELOCITY) {
            const double *v = fc->velocity;
            u = fmax(u, sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
        }
    }
    const HemGridSpec *g = &s->grid;
    for (int k = 1; k < cfg->nslot; ++k) {
        const FlSlot *sl = &cfg->slot[k];
        const double *v = sl->velocity, *w = sl->angular;
        const double wn = sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
        /* the farthest point of the body (or the region) from the centre */
        double r2 = 0.0;
        for (int a = 0; a < 3; ++a) {
            const double lo = sl->obj >= 0 ? s->obj_lo[sl->obj][a] : g->origin[a];
            const double hi =
                sl->obj >= 0 ? s->obj_hi[sl->obj][a] : g->origin[a] + g->n[a] * g->cell[a];
            const double d = fmax(fabs(lo - sl->centre[a]), fabs(hi - sl->centre[a]));
            r2 += d * d;
        }
        u = fmax(u, sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) + wn * sqrt(r2));
    }
    return u;
}

/* What heat needs of the fluids present (used[i]: material i has a cell; ref: the reference
 * fluid): their conductivity and heat capacity, and for buoyancy the reference's expansion. */
static int thermal_needs(const FlSetup *s, const FlConfig *cfg, const char *used, int ref,
                         char *err, size_t n) {
    for (int i = 0; i < s->nmat && cfg->thermal != FL_THERMAL_NONE; ++i) {
        const FlMaterial *mt = &s->mat[i];
        if (used[i] && (!(mt->k > 0.0) || !(mt->cp > 0.0))) {
            return ferr(err, n,
                        "fluid: heat needs the conductivity and heat capacity of '%s' (its "
                        "thermal group)",
                        mt->name);
        }
    }
    if (cfg->thermal == FL_THERMAL_BOUSSINESQ && !(cfg->expansion > 0.0) && !s->mat[ref].gas &&
        !(s->mat[ref].beta > 0.0)) {
        return ferr(err, n,
                    "fluid: buoyancy needs the thermal expansion of '%s': give its fluid group an "
                    "expansion, or the module an expansion",
                    s->mat[ref].name);
    }
    return 0;
}

int fl_choose_units(const FlSetup *s, const FlConfig *cfg, FlUnits *u, char *err, size_t n) {
    memset(u, 0, sizeof *u);
    const HemGridSpec *g = &s->grid;
    const double dx = g->cell[0];
    if (fabs(g->cell[1] - dx) > 1e-6 * dx || fabs(g->cell[2] - dx) > 1e-6 * dx) {
        return ferr(err, n,
                    "fluid: the lattice Boltzmann method needs cubic cells; the region's are "
                    "%g x %g x %g m",
                    g->cell[0], g->cell[1], g->cell[2]);
    }
    /* the fluids present: the background's first, then the others */
    double nu_min = INFINITY, nu_max = 0.0;
    int ref = -1;
    const size_t cells = grid_cells(g);
    char used[FL_MAX_MATS] = {0};
    for (size_t q = 0; q < cells; ++q) {
        if (s->cell_mat[q] >= 0) {
            used[s->cell_mat[q]] = 1;
        }
    }
    for (int i = 0; i < s->nmat; ++i) {
        if (!used[i]) {
            continue;
        }
        nu_min = fmin(nu_min, s->mat[i].nu);
        nu_max = fmax(nu_max, s->mat[i].nu);
        const int is_bg = s->mat[i].ambient ? strcmp(s->bg_name, "environment") == 0
                                            : strcmp(s->mat[i].name, s->bg_name) == 0;
        if (ref < 0 || is_bg) {
            ref = is_bg || ref < 0 ? i : ref;
        }
    }
    if (ref < 0) {
        return ferr(err, n,
                    "fluid: no cell of the region holds a fluid (give the background or an "
                    "object a material with a fluid group)");
    }
    u->dx = dx;
    u->rho0 = s->mat[ref].rho;
    u->p0 = cfg->pressure;
    const double U = cfg->velocity_scale > 0.0 ? cfg->velocity_scale : speed_scale(s, cfg);
    u->u_scale = U;
    double ext = INFINITY;
    for (int a = 0; a < 3; ++a) {
        if (g->n[a] > 1) {
            ext = fmin(ext, g->n[a] * g->cell[a]);
        }
    }
    u->l_scale = cfg->length_scale > 0.0 ? cfg->length_scale : (isfinite(ext) ? ext : dx);
    const double cs = sqrt(FL_CS2);
    double dt;
    if (cfg->solver == FL_SOLVER_COMPRESSIBLE) {
        if (cfg->turbulence != FL_LES_NONE) {
            return ferr(err, n,
                        "fluid: the compressible solver has no turbulence model yet; use "
                        "turbulence none (a direct simulation) or solver lbm");
        }
        double rho0 = 0.0, c0 = 0.0, gamma = 0.0;
        if (fl_comp_reference(s, cfg, &rho0, &c0, &gamma, err, n) != 0) {
            return -1;
        }
        /* the step is chosen every step from the waves; this is the reference the module's
         * lattice units are taken in: the Courant number of the reference state's fastest wave */
        dt = cfg->time_step > 0.0 ? cfg->time_step : cfg->cfl * dx / (U + c0);
        u->dt = dt;
        u->rho0 = rho0;
        u->u_lat = U * dt / dx;
        u->tau0 = 0.5 + 3.0 * s->mat[ref].nu * dt / (dx * dx);
        u->t0 = cfg->temperature;
        u->rhocp0 = s->mat[ref].rho * s->mat[ref].cp;
        return 0;
    }
    if (cfg->solver == FL_SOLVER_PROJECTION) {
        if (cfg->turbulence != FL_LES_NONE) {
            return ferr(err, n,
                        "fluid: the projection solver has no turbulence model yet; use solver "
                        "lbm or turbulence none");
        }
        int dims = 0;
        for (int a = 0; a < 3; ++a) {
            dims += g->n[a] > 1;
        }
        dims = dims ? dims : 1;
        /* the explicit diffusion limit of the fastest diffuser: momentum, heat or a scalar */
        double d_max = nu_max;
        for (int i = 0; i < s->nmat && cfg->thermal != FL_THERMAL_NONE; ++i) {
            const FlMaterial *mt = &s->mat[i];
            if (used[i] && mt->k > 0.0 && mt->cp > 0.0) {
                d_max = fmax(d_max, mt->k / (mt->rho * mt->cp));
            }
        }
        for (int k = 0; k < cfg->nscalar; ++k) {
            d_max = fmax(d_max, cfg->scalar[k].diffusivity);
        }
        const double dt_visc = dx * dx / (4.0 * (double)dims * d_max);
        if (cfg->time_step > 0.0) {
            dt = cfg->time_step;
        } else {
            if (!(U > 0.0)) {
                return ferr(err, n,
                            "fluid: no velocity scale: nothing moves the fluid at a known "
                            "speed; set velocity_scale to the largest speed expected, in m/s");
            }
            dt = fmin(cfg->cfl * dx / U, 0.9 * dt_visc);
        }
        if (dt > dt_visc * (1.0 + 1e-9)) {
            return ferr(err, n,
                        "fluid: the time step %.4g s is above the projection solver's diffusion "
                        "limit dx^2 / (4 d D) = %.4g s (D the largest of the viscosity and the "
                        "heat and scalar diffusivities; explicit Adams-Bashforth); leave "
                        "time_step 0",
                        dt, dt_visc);
        }
        u->dt = dt;
        u->u_lat = U * dt / dx;
        u->tau0 = 0.5 + 3.0 * s->mat[ref].nu * dt / (dx * dx);
        u->t0 = cfg->temperature;
        u->rhocp0 = s->mat[ref].rho * s->mat[ref].cp;
        return thermal_needs(s, cfg, used, ref, err, n);
    }
    if (cfg->time_step > 0.0) {
        dt = cfg->time_step;
    } else {
        if (!(U > 0.0)) {
            return ferr(err, n,
                        "fluid: no velocity scale: nothing moves the fluid at a known speed "
                        "(an inlet, a moving wall, an initial velocity); set velocity_scale to "
                        "the largest speed expected, in m/s");
        }
        dt = cfg->mach * cs * dx / U;
        const double tau_hi = 0.5 + 3.0 * nu_max * dt / (dx * dx);
        if (tau_hi > cfg->max_tau) {
            dt = (cfg->max_tau - 0.5) * dx * dx / (3.0 * nu_max);
        }
    }
    u->dt = dt;
    u->u_lat = U * dt / dx;
    u->tau0 = 0.5 + 3.0 * s->mat[ref].nu * dt / (dx * dx);
    const double tau_min = 0.5 + 3.0 * nu_min * dt / (dx * dx);
    const double tau_max = 0.5 + 3.0 * nu_max * dt / (dx * dx);
    const double limit = cfg->turbulence == FL_LES_NONE ? cfg->min_tau : 0.5 + 1e-6;
    if (tau_min < limit) {
        const double re_cell = U * dx / nu_min;
        const double need = 3.0 * nu_min * u->u_lat / (U * (limit - 0.5));
        if (cfg->turbulence == FL_LES_NONE) {
            return ferr(err, n,
                        "fluid: the flow is under-resolved: the cell Reynolds number U dx / nu "
                        "= %.3g gives a relaxation time %.6f, below min_tau %.4f, and the run "
                        "would be unstable; use cells of %.3g m or less, a turbulence model "
                        "(turbulence: smagorinsky or wale), or a larger mach",
                        re_cell, tau_min, limit, need);
        }
        return ferr(err, n,
                    "fluid: the relaxation time %.8f is at the stability limit even with the "
                    "turbulence model (cell Reynolds number %.3g); use finer cells",
                    tau_min, re_cell);
    }
    if (tau_max > 1e4) {
        return ferr(err, n,
                    "fluid: the relaxation time %.4g is far too large: the fluid is too viscous "
                    "for this time step (set time_step smaller or leave it 0)",
                    tau_max);
    }
    const double ma = u->u_lat / cs;
    if (U > 0.0 && ma > cfg->mach_limit) {
        return ferr(err, n,
                    "fluid: the lattice Mach number %.3g of the velocity scale %.4g m/s is above "
                    "mach_limit %.3g: the time step %.4g s is too long (leave time_step 0)",
                    ma, U, cfg->mach_limit, dt);
    }
    /* heat and scalars: their relaxation times on the D3Q7 lattice, tau = 1/2 + 4 D dt / dx^2 */
    u->t0 = cfg->temperature;
    u->rhocp0 = s->mat[ref].rho * s->mat[ref].cp;
    const double tlimit = cfg->turbulence == FL_LES_NONE ? cfg->min_tau : 0.5 + 1e-6;
    for (int i = 0; i < s->nmat; ++i) {
        if (!used[i] || cfg->thermal == FL_THERMAL_NONE) {
            continue;
        }
        const FlMaterial *mt = &s->mat[i];
        if (!(mt->k > 0.0) || !(mt->cp > 0.0)) {
            break; /* thermal_needs says what is missing */
        }
        const double alpha = mt->k / (mt->rho * mt->cp);
        const double tg = 0.5 + 4.0 * alpha * dt / (dx * dx);
        if (tg < tlimit) {
            return ferr(err, n,
                        "fluid: heat in '%s' is under-resolved: the cell Peclet number U dx / "
                        "alpha = %.3g gives a relaxation time %.6f below %.4f; use finer cells "
                        "or a turbulence model",
                        mt->name, U * dx / alpha, tg, tlimit);
        }
    }
    for (int k = 0; k < cfg->nscalar; ++k) {
        const double tg = 0.5 + 4.0 * cfg->scalar[k].diffusivity * dt / (dx * dx);
        if (tg < tlimit) {
            return ferr(err, n,
                        "fluid: scalar '%s' is under-resolved: the cell Peclet number U dx / D = "
                        "%.3g gives a relaxation time %.6f below %.4f; use finer cells, a larger "
                        "diffusivity or a turbulence model",
                        cfg->scalar[k].name, U * dx / cfg->scalar[k].diffusivity, tg, tlimit);
        }
    }
    return thermal_needs(s, cfg, used, ref, err, n);
}

/* ------------------------------------------------------------------ the model */

void fl_model_free(FlModel *m) {
    free(m->info);
    free(m->mask);
    free(m->lbase);
    free(m->lq);
    free(m->lslot);
    free(m->lobj);
    free(m->lcell);
    free(m->ldir);
    free(m->force_first);
    free(m->force_count);
    free(m->force_link);
    free(m->probe_cell);
    free(m->probe_w);
    free(m->grav);
    free(m->fext);
    free(m->sponge);
    free(m->gsrc);
    free(m->wall_theta);
    free(m->wall_cell);
    memset(m, 0, sizeof *m);
}

int fl_place_has(const FlSetup *s, const FlPlace *pl, size_t q) {
    const HemGridSpec *g = &s->grid;
    const size_t nx = g->n[0], ny = g->n[1];
    const size_t idx[3] = {q % nx, (q / nx) % ny, q / (nx * ny)};
    if (pl->obj >= 0) {
        return s->cell_obj[q] == pl->obj;
    }
    for (int a = 0; a < 3; ++a) {
        const double c = g->origin[a] + ((double)idx[a] + 0.5) * g->cell[a];
        if (pl->box && (c < fmin(pl->lo[a], pl->hi[a]) || c > fmax(pl->lo[a], pl->hi[a]))) {
            return 0;
        }
        if (pl->point && floor((pl->lo[a] - g->origin[a]) / g->cell[a]) != (double)idx[a]) {
            return 0;
        }
    }
    return pl->box || pl->point;
}

/* A field condition in lattice terms: values as theta (temperature, K above t0; an inlet's 0
 * is the reference) or the scalar's value; fluxes per link and step. */
static double field_value(const FlModel *m, FlTBc type, double v, int ci) {
    const FlUnits *U = &m->units;
    if (type == FL_TBC_VALUE) {
        return ci == 0 ? (v > 0.0 ? v - U->t0 : 0.0) : v;
    }
    if (type == FL_TBC_FLUX) {
        return ci == 0 ? v * U->dt / (U->rhocp0 * U->dx) : v * U->dt / U->dx;
    }
    return 0.0;
}

/* Heat and scalars: relaxation rates, expansion, conditions, sources, the wall cells. */
/* Absorbing layers of the open faces: tau rises towards 1 as the face nears, quadratically. */
static int sponge_init(FlModel *m, const FlConfig *cfg, char *err, size_t n) {
    int any_sponge = 0;
    for (int f = 0; f < 6; ++f) {
        const FlFaceType t = cfg->face[f].type;
        any_sponge |= (t == FL_FACE_PRESSURE || t == FL_FACE_OUTFLOW) &&
                      cfg->face[f].sponge > 0.0 && !((m->periodic >> (f / 2)) & 1u);
    }
    if (any_sponge) {
        m->sponge = (double *)calloc(m->ncell ? m->ncell : 1, sizeof(double));
        if (!m->sponge) {
            return ferr(err, n, "out of memory");
        }
        for (size_t q = 0; q < m->ncell; ++q) {
            if ((m->info[q] & 3u) != FL_KIND_FLUID) {
                continue;
            }
            const long x[3] = {(long)(q % m->n[0]), (long)((q / m->n[0]) % m->n[1]),
                               (long)(q / ((size_t)m->n[0] * m->n[1]))};
            const double tau0 = 1.0 / m->omega[(m->info[q] >> 8) & 0xFFu];
            double add = 0.0;
            for (int f = 0; f < 6; ++f) {
                const FlFaceType t = cfg->face[f].type;
                const double L = cfg->face[f].sponge / m->units.dx;
                if ((t != FL_FACE_PRESSURE && t != FL_FACE_OUTFLOW) || !(L > 0.0) ||
                    ((m->periodic >> (f / 2)) & 1u)) {
                    continue;
                }
                const int a = f / 2;
                const double d =
                    (f & 1) ? (double)m->n[a] - 0.5 - (double)x[a] : (double)x[a] + 0.5;
                if (d < L) {
                    const double r = 1.0 - d / L;
                    add = fmax(add, r * r * fmax(0.0, 1.0 - tau0));
                }
            }
            m->sponge[q] = add;
        }
    }
    return 0;
}

static int thermal_init(FlModel *m, const FlSetup *s, const FlConfig *cfg, char *err, size_t n) {
    const FlUnits *U = &m->units;
    const double dt = U->dt, dx = U->dx;
    const size_t nc = m->ncell;
    m->thermal = (int)cfg->thermal;
    m->field0 = cfg->thermal != FL_THERMAL_NONE ? 1 : 0;
    m->nd = m->field0 + cfg->nscalar;
    for (int i = 0; i < s->nmat; ++i) {
        const FlMaterial *mt = &s->mat[i];
        m->rhocp[i] = mt->rho * mt->cp;
        m->beta[i] = cfg->expansion > 0.0 ? cfg->expansion : mt->gas ? 1.0 / U->t0 : mt->beta;
    }
    for (int d = 0; d < m->nd; ++d) {
        const int ci = d + 1 - m->field0; /* in the options: 0 temperature, 1 + k scalar k */
        for (int i = 0; i < s->nmat; ++i) {
            const FlMaterial *mt = &s->mat[i];
            const double D = ci == 0
                                 ? (mt->k > 0.0 && mt->cp > 0.0 ? mt->k / (mt->rho * mt->cp) : 0.0)
                                 : cfg->scalar[ci - 1].diffusivity;
            m->omega_g[d][i] = 1.0 / (0.5 + 4.0 * D * dt / (dx * dx));
        }
        m->turb_g[d] = cfg->turbulence == FL_LES_NONE
                           ? 0.0
                           : 4.0 / (ci == 0 ? cfg->prandtl_t : cfg->scalar[ci - 1].schmidt_t);
        for (int f = 0; f < 6; ++f) {
            const FlTBc t = cfg->face[f].t_type[ci];
            m->tface[f].type[d] = t;
            m->tface[f].value[d] = field_value(m, t, cfg->face[f].t_value[ci], ci);
        }
        for (int k = 0; k < cfg->nslot; ++k) {
            const FlTBc t = cfg->slot[k].t_type[ci];
            m->tslot[k].type[d] = t == FL_TBC_COUPLED && ci != 0 ? FL_TBC_ZERO_FLUX : t;
            m->tslot[k].value[d] = field_value(m, t, cfg->slot[k].t_value[ci], ci);
        }
    }
    /* sources: per field and cell, the amount each step adds */
    if (cfg->nsource > 0 && m->nd > 0) {
        m->gsrc = (double *)calloc((size_t)m->nd * nc, sizeof(double));
        if (!m->gsrc) {
            return ferr(err, n, "out of memory");
        }
        for (int k = 0; k < cfg->nsource; ++k) {
            const FlSourceDef *sd = &cfg->source[k];
            const int d = sd->field - 1 + m->field0;
            size_t cnt = 0;
            for (size_t q = 0; q < nc; ++q) {
                cnt += s->cell_mat[q] >= 0 && fl_place_has(s, &sd->at, q);
            }
            if (cnt == 0) {
                return ferr(err, n, "fluid: sources[%d] covers no fluid cell", k);
            }
            for (size_t q = 0; q < nc; ++q) {
                if (s->cell_mat[q] >= 0 && fl_place_has(s, &sd->at, q)) {
                    const double per = sd->rate * dt / ((double)cnt * dx * dx * dx);
                    m->gsrc[(size_t)d * nc + q] +=
                        sd->field == 0 ? per / m->rhocp[s->cell_mat[q]] : per;
                }
            }
        }
    }
    /* gravity of the buoyancy (the environment's is filled by the module from its field) */
    if (cfg->thermal == FL_THERMAL_BOUSSINESQ && cfg->gravity != FL_GRAVITY_NONE) {
        m->grav = (double *)calloc(3 * nc, sizeof(double));
        if (!m->grav) {
            return ferr(err, n, "out of memory");
        }
        for (size_t q = 0; cfg->gravity == FL_GRAVITY_FIXED && q < nc; ++q) {
            for (int a = 0; a < 3; ++a) {
                m->grav[(size_t)a * nc + q] = cfg->gravity_vector[a] * dt * dt / dx;
            }
        }
    }
    /* a coupled force density (filled by the module from its field) */
    if (s->coupled_force) {
        m->fext = (double *)calloc(3 * nc, sizeof(double));
        if (!m->fext) {
            return ferr(err, n, "out of memory");
        }
    }
    if (cfg->thermal == FL_THERMAL_NONE) {
        return 0;
    }
    /* the solid cells next to the fluid across a face, whose heat is reported */
    int coupled = 0;
    for (int k = 0; k < cfg->nslot; ++k) {
        coupled |= cfg->slot[k].t_type[0] == FL_TBC_COUPLED;
    }
    if (coupled) {
        m->wall_theta = (double *)calloc(nc ? nc : 1, sizeof(double));
        if (!m->wall_theta) {
            return ferr(err, n, "out of memory");
        }
    }
    for (int pass = 0; pass < 2; ++pass) {
        size_t cnt = 0;
        for (size_t q = 0; q < nc; ++q) {
            if (s->cell_mat[q] >= 0) {
                continue;
            }
            const long x[3] = {(long)(q % m->n[0]), (long)((q / m->n[0]) % m->n[1]),
                               (long)(q / ((size_t)m->n[0] * m->n[1]))};
            int touch = 0;
            for (int j = 1; j <= 6 && !touch; ++j) {
                long y[3];
                int in = 1;
                for (int a = 0; a < 3; ++a) {
                    y[a] = x[a] + m->lat.c[j][a];
                    const long na = (long)m->n[a];
                    if (y[a] < 0 || y[a] >= na) {
                        if (m->periodic & (1u << a)) {
                            y[a] = (y[a] + na) % na;
                        } else {
                            in = 0;
                        }
                    }
                }
                touch = in && s->cell_mat[(size_t)y[0] +
                                          (size_t)m->n[0] *
                                              ((size_t)y[1] + (size_t)m->n[1] * (size_t)y[2])] >= 0;
            }
            if (touch && pass == 1) {
                m->wall_cell[cnt] = (uint32_t)q;
            }
            cnt += (size_t)touch;
        }
        if (pass == 0) {
            m->wall_cell = (uint32_t *)calloc(cnt ? cnt : 1, sizeof(uint32_t));
            if (!m->wall_cell) {
                return ferr(err, n, "out of memory");
            }
        }
        m->nwall = (int)cnt;
    }
    return 0;
}

/* The surface condition of a link to object o (-1: the background). */
static int slot_of(const FlSetup *s, const FlConfig *cfg, int o) {
    const char *mat = o >= 0 ? s->obj_mat[o] : s->bg_name;
    int best = 0;
    for (int k = 1; k < cfg->nslot; ++k) {
        const FlSlot *sl = &cfg->slot[k];
        if (sl->all || (sl->obj >= 0 && sl->obj == o) ||
            (sl->obj < 0 && sl->mat[0] && strcmp(sl->mat, mat) == 0)) {
            best = k;
        }
    }
    return best;
}

static int force_has(const FlSetup *s, const FlForceDef *d, int o) {
    if (d->obj >= 0) {
        return o == d->obj;
    }
    if (d->mat[0]) {
        return strcmp(d->mat, o >= 0 ? s->obj_mat[o] : s->bg_name) == 0;
    }
    return 1;
}

int fl_model_init(FlModel *m, const FlSetup *s, const FlConfig *cfg, char *err, size_t n) {
    memset(m, 0, sizeof *m);
    if (fl_choose_units(s, cfg, &m->units, err, n) != 0) {
        return -1;
    }
    const HemGridSpec *g = &s->grid;
    const FlUnits *U = &m->units;
    memcpy(m->n, g->n, sizeof m->n);
    m->ncell = grid_cells(g);
    if (m->ncell > 0xFFFFFFF0u) {
        return ferr(err, n, "fluid: too many cells (%zu)", m->ncell);
    }
    fl_lattice_get(cfg->lattice, &m->lat);
    m->q = m->lat.q;
    m->periodic = cfg->periodic;
    m->collision = cfg->collision;
    m->magic = cfg->magic;
    m->turbulence = cfg->turbulence;
    m->c_les = cfg->turbulence == FL_LES_WALE ? cfg->c_wale : cfg->c_smag;
    const double ascale = U->dt * U->dt / U->dx, vscale = U->dt / U->dx;
    for (int a = 0; a < 3; ++a) {
        m->force[a] = cfg->body_force[a] * ascale;
    }
    m->nmat = s->nmat;
    for (int i = 0; i < s->nmat; ++i) {
        m->omega[i] = 1.0 / (0.5 + 3.0 * s->mat[i].nu * U->dt / (U->dx * U->dx));
    }
    /* faces */
    const double cs2v2 = U->rho0 * (U->dx / U->dt) * (U->dx / U->dt) * FL_CS2;
    for (int f = 0; f < 6; ++f) {
        const FlFace *fc = &cfg->face[f];
        m->face[f].type = fc->type;
        m->face[f].profile = fc->profile;
        m->face[f].wall_function = fc->type == FL_FACE_WALL && fc->wall_function;
        for (int a = 0; a < 3; ++a) {
            m->face[f].v[a] = fc->velocity[a] * vscale;
        }
        if (fc->type == FL_FACE_WALL) {
            m->face[f].v[f / 2] = 0.0; /* a wall slides along itself */
        }
        m->face[f].rho = 1.0 + fc->pressure / cs2v2;
        m->face[f].ramp = fc->ramp / U->dt;
    }
    /* slots */
    m->nslot = cfg->nslot;
    for (int k = 0; k < cfg->nslot; ++k) {
        const FlSlot *sl = &cfg->slot[k];
        m->slot[k].bouzidi = sl->bouzidi;
        m->slot[k].wall_function = sl->wall_function;
        for (int a = 0; a < 3; ++a) {
            m->slot[k].v[a] = sl->velocity[a] * vscale;
            m->slot[k].w[a] = sl->angular[a] * U->dt;
            m->slot[k].c[a] = (sl->centre[a] - g->origin[a]) / U->dx;
        }
        m->slot[k].ramp = sl->ramp / U->dt;
    }
    /* cells */
    const size_t nc = m->ncell;
    m->info = (uint32_t *)calloc(nc ? nc : 1, sizeof(uint32_t));
    m->mask = (uint32_t *)calloc(nc ? nc : 1, sizeof(uint32_t));
    m->lbase = (uint32_t *)calloc(nc ? nc : 1, sizeof(uint32_t));
    if (!m->info || !m->mask || !m->lbase) {
        return ferr(err, n, "out of memory for %zu cells", nc);
    }
    for (size_t q = 0; q < nc; ++q) {
        const int cm = s->cell_mat[q];
        m->info[q] = cm >= 0 ? FL_KIND_FLUID | ((uint32_t)cm << 8) : FL_KIND_SOLID;
        m->active += cm >= 0;
    }
    /* links of this lattice's directions (the setup's are sorted by cell, then direction) */
    int nl = 0;
    for (int k = 0; k < s->nlink; ++k) {
        nl += s->link[k].dir < m->q;
    }
    m->nlink = nl;
    const size_t nla = (size_t)(nl ? nl : 1);
    m->lq = (float *)calloc(nla, sizeof(float));
    m->lslot = (uint16_t *)calloc(nla, sizeof(uint16_t));
    m->lobj = (int *)calloc(nla, sizeof(int));
    m->lcell = (uint32_t *)calloc(nla, sizeof(uint32_t));
    m->ldir = (uint8_t *)calloc(nla, sizeof(uint8_t));
    if (!m->lq || !m->lslot || !m->lobj || !m->lcell || !m->ldir) {
        return ferr(err, n, "out of memory for the wall links");
    }
    int at = 0;
    for (int k = 0; k < s->nlink; ++k) {
        const FlLink *lk = &s->link[k];
        if (lk->dir >= m->q) {
            continue;
        }
        if (m->mask[lk->cell] == 0u) {
            m->lbase[lk->cell] = (uint32_t)at;
        }
        m->mask[lk->cell] |= 1u << lk->dir;
        m->lq[at] = lk->q;
        m->lslot[at] = (uint16_t)slot_of(s, cfg, lk->obj);
        m->lobj[at] = lk->obj;
        m->lcell[at] = lk->cell;
        m->ldir[at] = lk->dir;
        ++at;
    }
    /* forces */
    m->nforce = cfg->nforce;
    m->force_first = (int *)calloc((size_t)(cfg->nforce ? cfg->nforce : 1), sizeof(int));
    m->force_count = (int *)calloc((size_t)(cfg->nforce ? cfg->nforce : 1), sizeof(int));
    size_t total = 0;
    for (int f = 0; f < cfg->nforce; ++f) {
        for (int k = 0; k < m->nlink; ++k) {
            total += (size_t)force_has(s, &cfg->force[f], m->lobj[k]);
        }
    }
    m->force_link = (int *)calloc(total ? total : 1, sizeof(int));
    if (!m->force_first || !m->force_count || !m->force_link) {
        return ferr(err, n, "out of memory");
    }
    int fl = 0;
    for (int f = 0; f < cfg->nforce; ++f) {
        m->force_first[f] = fl;
        for (int k = 0; k < m->nlink; ++k) {
            if (force_has(s, &cfg->force[f], m->lobj[k])) {
                m->force_link[fl++] = k;
            }
        }
        m->force_count[f] = fl - m->force_first[f];
    }
    /* probes: trilinear between cell centres, fluid cells only */
    m->nprobe = cfg->nprobe;
    m->probe_cell =
        (uint32_t(*)[8])calloc((size_t)(cfg->nprobe ? cfg->nprobe : 1), sizeof *m->probe_cell);
    m->probe_w = (double(*)[8])calloc((size_t)(cfg->nprobe ? cfg->nprobe : 1), sizeof *m->probe_w);
    if (!m->probe_cell || !m->probe_w) {
        return ferr(err, n, "out of memory");
    }
    for (int p = 0; p < cfg->nprobe; ++p) {
        long i0[3];
        double fr[3];
        for (int a = 0; a < 3; ++a) {
            const double x = (cfg->probe[p].pos[a] - g->origin[a]) / g->cell[a] - 0.5;
            const double hi = (double)g->n[a] - 1.0;
            const double xc = x < 0.0 ? 0.0 : x > hi ? hi : x;
            i0[a] = (long)floor(xc);
            if (i0[a] > (long)g->n[a] - 2) {
                i0[a] = (long)g->n[a] - 2;
            }
            if (i0[a] < 0) {
                i0[a] = 0;
            }
            fr[a] = g->n[a] > 1 ? xc - (double)i0[a] : 0.0;
        }
        double sw = 0.0;
        for (int c = 0; c < 8; ++c) {
            long id[3];
            double w = 1.0;
            for (int a = 0; a < 3; ++a) {
                const int up = (c >> a) & 1;
                id[a] = i0[a] + up;
                if (id[a] >= (long)g->n[a]) {
                    id[a] = (long)g->n[a] - 1;
                }
                w *= up ? fr[a] : 1.0 - fr[a];
            }
            const size_t q =
                (size_t)id[0] + (size_t)g->n[0] * ((size_t)id[1] + (size_t)g->n[1] * (size_t)id[2]);
            m->probe_cell[p][c] = (uint32_t)q;
            m->probe_w[p][c] = s->cell_mat[q] >= 0 ? w : 0.0;
            sw += m->probe_w[p][c];
        }
        for (int c = 0; c < 8 && sw > 0.0; ++c) {
            m->probe_w[p][c] /= sw;
        }
    }
    if (sponge_init(m, cfg, err, n) != 0) {
        return -1;
    }
    return thermal_init(m, s, cfg, err, n);
}
