#include "world/modules.h"

#include "acoustics/acoustics.h"
#include "fluid/fluid.h"
#include "heat/heat.h"
#include "particles/particles.h"
#include "rigid/rigid.h"
#include "schema/options.h"
#include "struct/struct.h"
#include "world/module_em.h"
#include "world/advisor.h"
#include "world/module_particles.h"
#include "world/quantities.h"

#include <cJSON.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_two_pi = 6.283185307179586476925286766559;

static double cell_volume(HemWorld *w, int field) {
    HemFieldInfo fi;
    if (hem_world_field_info(w, field, &fi) != 0) {
        return 0.0;
    }
    const HemGridSpec *g = hem_world_region_grid(w, fi.region);
    return g ? g->cell[0] * g->cell[1] * g->cell[2] : 0.0;
}

static size_t field_values(HemWorld *w, int field) {
    HemFieldInfo fi;
    return hem_world_field_info(w, field, &fi) == 0 ? fi.values : 0;
}

/* Parse a physics entry against its option set. */
static cJSON *config_json(const void *config, const char *set_id, char *err, size_t n) {
    cJSON *c = cJSON_Parse(config ? (const char *)config : "{}");
    if (!c) {
        snprintf(err, n, "configuration is not valid JSON");
        return NULL;
    }
    const HemOptionSet *set = hem_option_set_find(set_id);
    if (set && hem_option_check(set, c, set->id, err, n) != 0) {
        cJSON_Delete(c);
        return NULL;
    }
    return c;
}

/* ------------------------------------------------------------------ source */

typedef struct Source {
    double power, depth, freq, max_step; /* SI, from the options */
    double t, emitted;                   /* t in the module's time unit; emitted in J */
    double sc[3];                        /* its length, time and energy units */
    int q, self;
    HemWorld *w;
} Source;

/* q at module time t, in the module's units of power density */
static double src_value(const Source *s, double t) {
    const double unit = s->sc[2] / (s->sc[1] * s->sc[0] * s->sc[0] * s->sc[0]);
    return s->power * (1.0 + s->depth * sin(k_two_pi * s->freq * t * s->sc[1])) / unit;
}

static void src_fill(Source *s) {
    float *q = hem_world_field_data(s->w, s->q);
    const size_t n = field_values(s->w, s->q);
    const float v = (float)src_value(s, s->t);
    for (size_t i = 0; i < n; ++i) {
        q[i] = v;
    }
}

static void *src_make(HemWorld *w, int self, const void *config, char *err, size_t n) {
    cJSON *c = config_json(config, "module.source", err, n);
    if (!c) {
        return NULL;
    }
    const HemOptionSet *set = hem_option_set_find("module.source");
    Source *s = (Source *)calloc(1, sizeof *s);
    if (s) {
        s->power = hem_option_number(set, c, "power_density");
        s->depth = hem_option_number(set, c, "modulation");
        s->freq = hem_option_number(set, c, "frequency");
        s->max_step = hem_option_number(set, c, "max_step");
        s->w = w;
        s->self = self;
        s->sc[0] = s->sc[1] = s->sc[2] = 1.0;
    } else {
        snprintf(err, n, "out of memory");
    }
    cJSON_Delete(c);
    (void)self;
    return s;
}

static int src_create(HemWorld *w, int self, const void *config, void **state, char *err,
                      size_t n) {
    *state = src_make(w, self, config, err, n);
    return *state ? 0 : -1;
}

static int src_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Source *s = (Source *)st;
    s->q = hem_world_provide(w, self, "q", "W/m^3", HEM_LOC_CELL, 1);
    (void)err;
    (void)n;
    return s->q < 0 ? -1 : 0;
}

static int src_setup(void *st, HemWorld *w, char *err, size_t n) {
    Source *s = (Source *)st;
    hem_world_get_unit_scales(w, s->self, s->sc);
    src_fill(s);
    (void)w;
    (void)err;
    (void)n;
    return 0;
}

static double src_stable(void *st) {
    const Source *s = (const Source *)st;
    return s->max_step / s->sc[1];
}

static int src_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Source *s = (Source *)st;
    /* exact integral of q over [t, t + dt], in SI */
    const double ts = t * s->sc[1], dts = dt * s->sc[1];
    double integral = s->power * dts;
    if (s->freq > 0.0 && s->depth != 0.0) {
        const double om = k_two_pi * s->freq;
        integral += s->power * s->depth * (cos(om * ts) - cos(om * (ts + dts))) / om;
    }
    s->emitted += integral * cell_volume(w, s->q) * (double)field_values(w, s->q);
    s->t = t + dt;
    src_fill(s);
    (void)err;
    (void)n;
    return 0;
}

static int src_checkpoint(void *st, void **blob, size_t *size) {
    const Source *s = (const Source *)st;
    double *b = (double *)malloc(2 * sizeof(double));
    if (!b) {
        return -1;
    }
    b[0] = s->t;
    b[1] = s->emitted;
    *blob = b;
    *size = 2 * sizeof(double);
    return 0;
}

static int src_restore(void *st, const void *blob, size_t size) {
    Source *s = (Source *)st;
    double b[2];
    if (size != sizeof b) {
        return -1;
    }
    memcpy(b, blob, sizeof b);
    s->t = b[0];
    s->emitted = b[1];
    return 0;
}

static void src_stats(void *st, HemModuleStats *o) {
    o->energy_out = ((Source *)st)->emitted;
}

static void src_destroy(void *st) {
    free(st);
}

static const HemModuleClass k_source = {HEM_MODULE_CLASS_HEADER, .name = "source",
                                        .create = src_create,    .declare = src_declare,
                                        .setup = src_setup,      .stable_dt = src_stable,
                                        .advance = src_advance,  .checkpoint = src_checkpoint,
                                        .restore = src_restore,  .stats = src_stats,
                                        .destroy = src_destroy};

/* ------------------------------------------------------------------ relaxation */

typedef struct Relax {
    double tau, initial, max_step; /* SI, from the options */
    double sc[3];                  /* its length, time and energy units */
    int self;
    double *e;
    size_t n;
    double in, lost;
    long steps;
    int src, u;
    HemWorld *w;
} Relax;

static void *rel_make(HemWorld *w, int self, const void *config, char *err, size_t n) {
    cJSON *c = config_json(config, "module.relaxation", err, n);
    if (!c) {
        return NULL;
    }
    const HemOptionSet *set = hem_option_set_find("module.relaxation");
    Relax *r = (Relax *)calloc(1, sizeof *r);
    if (r) {
        r->tau = hem_option_number(set, c, "tau");
        r->initial = hem_option_number(set, c, "initial");
        r->max_step = hem_option_number(set, c, "max_step");
        r->w = w;
        r->self = self;
        r->sc[0] = r->sc[1] = r->sc[2] = 1.0;
    } else {
        snprintf(err, n, "out of memory");
    }
    cJSON_Delete(c);
    (void)self;
    return r;
}

static int rel_create(HemWorld *w, int self, const void *config, void **state, char *err,
                      size_t n) {
    *state = rel_make(w, self, config, err, n);
    return *state ? 0 : -1;
}

static int rel_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Relax *r = (Relax *)st;
    r->src = hem_world_require(w, self, "source", "W/m^3", HEM_LOC_CELL, 1);
    r->u = hem_world_provide(w, self, "u", "J/m^3", HEM_LOC_CELL, 1);
    (void)err;
    (void)n;
    return r->src < 0 || r->u < 0 ? -1 : 0;
}

static int rel_setup(void *st, HemWorld *w, char *err, size_t n) {
    Relax *r = (Relax *)st;
    hem_world_get_unit_scales(w, r->self, r->sc);
    r->tau /= r->sc[1];                                        /* to its time unit */
    r->initial /= r->sc[2] / (r->sc[0] * r->sc[0] * r->sc[0]); /* its energy density */
    r->n = field_values(w, r->u);
    r->e = (double *)malloc((r->n ? r->n : 1) * sizeof(double));
    if (!r->e) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    float *u = hem_world_field_data(w, r->u);
    for (size_t i = 0; i < r->n; ++i) {
        r->e[i] = r->initial;
        u[i] = (float)r->initial;
    }
    return 0;
}

static double rel_stable(void *st) {
    const Relax *r = (const Relax *)st;
    return r->max_step / r->sc[1];
}

static int rel_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Relax *r = (Relax *)st;
    const float *s = hem_world_field_data(w, r->src);
    float *u = hem_world_field_data(w, r->u);
    const double k = exp(-dt / r->tau);
    /* the cell volume in its own length unit */
    const double vol = cell_volume(w, r->u) / (r->sc[0] * r->sc[0] * r->sc[0]);
    for (size_t i = 0; i < r->n; ++i) {
        const double before = r->e[i];
        r->e[i] = before * k + s[i] * r->tau * (1.0 - k); /* exact with the source held */
        const double got = s[i] * dt * vol;
        r->in += got;
        r->lost += got - (r->e[i] - before) * vol;
        u[i] = (float)r->e[i];
    }
    ++r->steps;
    (void)t;
    (void)err;
    (void)n;
    return 0;
}

static int rel_checkpoint(void *st, void **blob, size_t *size) {
    const Relax *r = (const Relax *)st;
    const size_t bytes = (r->n + 3) * sizeof(double);
    double *b = (double *)malloc(bytes);
    if (!b) {
        return -1;
    }
    memcpy(b, r->e, r->n * sizeof(double));
    b[r->n] = r->in;
    b[r->n + 1] = r->lost;
    b[r->n + 2] = (double)r->steps;
    *blob = b;
    *size = bytes;
    return 0;
}

static int rel_restore(void *st, const void *blob, size_t size) {
    Relax *r = (Relax *)st;
    if (size != (r->n + 3) * sizeof(double)) {
        return -1;
    }
    double tail[3]; /* the blob may sit at any alignment: copy, never cast */
    memcpy(r->e, blob, r->n * sizeof(double));
    memcpy(tail, (const unsigned char *)blob + r->n * sizeof(double), sizeof tail);
    r->in = tail[0];
    r->lost = tail[1];
    r->steps = (long)tail[2];
    return 0;
}

static void rel_stats(void *st, HemModuleStats *o) {
    const Relax *r = (const Relax *)st;
    const double vol = cell_volume(r->w, r->u) / (r->sc[0] * r->sc[0] * r->sc[0]);
    double s = 0.0;
    for (size_t i = 0; i < r->n; ++i) {
        s += r->e[i] * vol;
    }
    /* reported in joules */
    o->energy_stored = s * r->sc[2];
    o->energy_in = r->in * r->sc[2];
    o->energy_lost = r->lost * r->sc[2];
    o->bytes = (double)(r->n * sizeof(double));
    o->steps = r->steps;
}

static void rel_destroy(void *st) {
    Relax *r = (Relax *)st;
    free(r->e);
    free(r);
}

static const HemModuleClass k_relax = {
    HEM_MODULE_CLASS_HEADER, .name = "relaxation",         .create = rel_create,
    .declare = rel_declare,  .setup = rel_setup,           .stable_dt = rel_stable,
    .advance = rel_advance,  .checkpoint = rel_checkpoint, .restore = rel_restore,
    .stats = rel_stats,      .destroy = rel_destroy};

/* ------------------------------------------------------------------ registry */

static const HemModuleKind k_kinds[] = {
    {"em", &hem_em_module, "module.em", hem_em_prepare_config, hem_em_release_config},
    {"source", &k_source, "module.source", NULL, NULL},
    {"relaxation", &k_relax, "module.relaxation", NULL, NULL},
    {"heat", &hem_heat_module, "module.heat", hem_heat_prepare_config, hem_heat_release_config},
    {"particles", &hem_particles_module, "module.particles", hem_particles_prepare_config,
     hem_particles_release_config},
    {"acoustics", &hem_acoustics_module, "module.acoustics", hem_acoustics_prepare_config,
     hem_acoustics_release_config},
    {"fluid", &hem_fluid_module, "module.fluid", hem_fluid_prepare_config,
     hem_fluid_release_config},
    {"struct", &hem_struct_module, "module.struct", hem_struct_prepare_config,
     hem_struct_release_config},
    {"rigid", &hem_rigid_module, "module.rigid", hem_rigid_prepare_config,
     hem_rigid_release_config},
    {"lagrangian", &hem_lagrangian_module, "module.lagrangian", hem_lagrangian_prepare_config,
     hem_lagrangian_release_config},
};

int hem_module_kind_count(void) {
    return (int)(sizeof k_kinds / sizeof k_kinds[0]);
}

const HemModuleKind *hem_module_kind_at(int index) {
    return index >= 0 && index < hem_module_kind_count() ? &k_kinds[index] : NULL;
}

const HemModuleKind *hem_module_kind_find(const char *kind) {
    for (int i = 0; kind && i < hem_module_kind_count(); ++i) {
        if (strcmp(k_kinds[i].kind, kind) == 0) {
            return &k_kinds[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ builder */

HemGridSpec hem_region_grid(const double min[3], const double max[3], const double cell[3]) {
    HemGridSpec g;
    for (int a = 0; a < 3; ++a) {
        g.origin[a] = min[a];
        g.cell[a] = cell[a];
        const double c = floor((max[a] - min[a]) / cell[a] + 0.5);
        g.n[a] = c < 1.0 ? 1u : (unsigned)c;
    }
    return g;
}

/* A coupling end "module.name" with name a catalogue quantity becomes the module's own field
 * name for it (published for `from`, needed for `to`), so every kind's prepare sees the names
 * its module declares. */
static void resolve_end(const HemWorldScene *ws, char *end, size_t size, int provided) {
    const char *dot = strchr(end, '.');
    for (int i = 0; dot && i < ws->n_physics; ++i) {
        const HemPhysicsSpec *p = &ws->physics[i];
        if (strlen(p->name) != (size_t)(dot - end) || strncmp(p->name, end, dot - end) != 0) {
            continue;
        }
        const char *local = hem_field_port_resolve(p->kind, dot + 1, provided);
        if (local && strcmp(local, dot + 1) != 0) {
            char out[HEM_FIELD_NAME_MAX];
            snprintf(out, sizeof out, "%s.%s", p->name, local);
            snprintf(end, size, "%s", out);
        }
        return;
    }
}

static HemWorld *from_scene(const HemScene *s, char *err, size_t n);

HemWorld *hem_world_from_scene(const HemScene *s, char *err, size_t n) {
    const HemWorldScene *ws0 = s ? s->world : NULL;
    if (!ws0 || ws0->n_physics == 0) {
        snprintf(err, n, "the scene has no physics modules (scene format version 2, 'physics')");
        return NULL;
    }
    /* the same scene with every coupling end in the modules' own field names */
    HemScene sc = *s;
    HemWorldScene ws = *ws0;
    /* and the couplings the coupler wires by itself: two modules on, one object, a heat
     * source one publishes and the other reads (advisor.h) */
    HemCouplingSpec wired[HEM_ADVICE_MAX];
    const int nw = hem_advice_wired(s, wired, HEM_ADVICE_MAX);
    HemCouplingSpec *cp = NULL;
    if (ws.n_couplings + nw > 0) {
        cp = (HemCouplingSpec *)malloc((size_t)(ws.n_couplings + nw) * sizeof *cp);
        if (!cp) {
            snprintf(err, n, "out of memory");
            return NULL;
        }
        if (ws.n_couplings) {
            memcpy(cp, ws0->couplings, (size_t)ws.n_couplings * sizeof *cp);
        }
        for (int i = 0; i < ws.n_couplings; ++i) {
            resolve_end(&ws, cp[i].from, sizeof cp[i].from, 1);
            resolve_end(&ws, cp[i].to, sizeof cp[i].to, 0);
        }
        for (int i = 0; i < nw && ws.n_couplings < HEM_MAX_COUPLINGS; ++i) {
            cp[ws.n_couplings++] = wired[i];
        }
        ws.couplings = cp;
    }
    sc.world = &ws;
    HemWorld *w = from_scene(&sc, err, n);
    free(cp);
    return w;
}

static HemWorld *from_scene(const HemScene *s, char *err, size_t n) {
    const HemWorldScene *ws = s->world;
    HemWorld *w = hem_world_create();
    if (!w) {
        snprintf(err, n, "out of memory");
        return NULL;
    }
    int domain = -1;
    int ok = 1;
    /* frames, in order: a parent comes before its children */
    for (int i = 0; ok && i < ws->n_frames; ++i) {
        const HemFrameSpec *f = &ws->frames[i];
        HemFrameDef d;
        memset(&d, 0, sizeof d);
        snprintf(d.name, sizeof d.name, "%s", f->name);
        d.parent = f->parent[0] ? hem_world_find_frame(w, f->parent) : 0;
        d.kind = (HemFrameKind)f->kind;
        memcpy(d.origin, f->origin, sizeof d.origin);
        const double half = 0.5 * f->rotation_angle * 3.14159265358979323846 / 180.0;
        const double an = sqrt(f->rotation_axis[0] * f->rotation_axis[0] +
                               f->rotation_axis[1] * f->rotation_axis[1] +
                               f->rotation_axis[2] * f->rotation_axis[2]);
        d.rotation[0] = cos(half);
        for (int a = 0; a < 3; ++a) {
            d.rotation[1 + a] = an > 0.0 ? sin(half) * f->rotation_axis[a] / an : 0.0;
        }
        memcpy(d.axis, f->axis, sizeof d.axis);
        d.rate = f->rate;
        memcpy(d.velocity, f->velocity, sizeof d.velocity);
        d.epoch = f->epoch;
        d.lat = f->lat;
        d.lon = f->lon;
        d.height = f->height;
        d.equatorial_radius = f->equatorial_radius;
        d.flattening = f->flattening;
        ok = d.parent >= 0 && hem_world_add_frame(w, &d) >= 0;
    }
    for (int i = 0; ok && i < ws->n_regions; ++i) {
        const HemRegionSpec *r = &ws->regions[i];
        double lo[3], hi[3];
        ok = hem_scene_region_bounds(s, r, lo, hi) == 0;
        if (!ok) {
            break;
        }
        const HemGridSpec g = hem_region_grid(lo, hi, r->cell);
        const int idx = hem_world_add_region(w, r->name, &g);
        ok = idx >= 0;
        if (ok && r->frame[0]) {
            ok = hem_world_set_region_frame(w, idx, hem_world_find_frame(w, r->frame)) == 0;
        }
    }
    if (ok && ws->environment.present) {
        const HemEnvironmentSpec *e = &ws->environment;
        HemEnvironment env;
        memset(&env, 0, sizeof env);
        env.frame = e->frame[0] ? hem_world_find_frame(w, e->frame) : 0;
        env.gravity_model = (HemGravityModel)e->gravity_model;
        memcpy(env.gravity, e->gravity, sizeof env.gravity);
        env.mu = e->mu;
        memcpy(env.gravity_center, e->center, sizeof env.gravity_center);
        env.body_radius = e->radius;
        env.j2 = e->j2;
        env.pressure = e->pressure;
        env.temperature = e->temperature;
        env.density = e->density;
        env.n_species = e->n_species;
        for (int k = 0; k < e->n_species && k < HEM_ENV_MAX_SPECIES; ++k) {
            snprintf(env.species[k], sizeof env.species[k], "%s", e->species[k]);
            env.fraction[k] = e->fraction[k];
        }
        env.irradiance = e->irradiance;
        memcpy(env.irradiance_direction, e->direction, sizeof env.irradiance_direction);
        env.background_temperature = e->background_temperature;
        env.magnetic_model = (HemMagneticModel)e->magnetic_model;
        memcpy(env.magnetic, e->magnetic, sizeof env.magnetic);
        memcpy(env.dipole_moment, e->moment, sizeof env.dipole_moment);
        memcpy(env.dipole_center, e->dipole_center, sizeof env.dipole_center);
        ok = env.frame >= 0 && hem_world_set_environment(w, &env) == 0;
    }
    for (int i = 0; ok && i < ws->n_physics; ++i) {
        const HemPhysicsSpec *p = &ws->physics[i];
        const HemModuleKind *k = hem_module_kind_find(p->kind);
        if (!k) {
            char known[256] = "";
            for (int j = 0; j < hem_module_kind_count(); ++j) {
                if (k_kinds[j].cls) {
                    strncat(known, known[0] ? ", " : "", sizeof known - strlen(known) - 1);
                    strncat(known, k_kinds[j].kind, sizeof known - strlen(known) - 1);
                }
            }
            snprintf(err, n, "physics '%s': unknown kind '%s' (available: %s)", p->name, p->kind,
                     known);
            hem_world_destroy(w);
            return NULL;
        }
        if (!k->cls) {
            snprintf(err, n,
                     "physics '%s': the '%s' module does not run inside the world engine yet "
                     "(run electromagnetics with the run tool)",
                     p->name, p->kind);
            hem_world_destroy(w);
            return NULL;
        }
        int region = -1;
        if (strcmp(p->region, "domain") == 0) {
            if (domain < 0) {
                const HemGridSpec g = hem_region_grid(s->domain_min, s->domain_max, s->cell);
                domain = hem_world_add_region(w, "domain", &g);
            }
            region = domain;
        } else {
            for (int r = 0; r < ws->n_regions; ++r) {
                if (strcmp(ws->regions[r].name, p->region) == 0) {
                    region = r;
                }
            }
        }
        const void *config = p->config;
        void *prepared = NULL;
        if (region >= 0 && k->prepare) {
            prepared = k->prepare(s, p, hem_world_region_grid(w, region), err, n);
            if (!prepared) {
                hem_world_destroy(w);
                return NULL;
            }
            config = prepared;
        }
        const int mi = region >= 0 ? hem_world_add_module(w, k->cls, p->name, region, config) : -1;
        if (prepared) {
            k->release(prepared);
        }
        ok = mi >= 0;
        cJSON *cfg = ok ? cJSON_Parse(p->config) : NULL;
        const cJSON *units = cJSON_GetObjectItemCaseSensitive(cfg, "units");
        if (ok && units) {
            const HemOptionSet *us = hem_option_set_find("units");
            ok = hem_world_set_unit_scales(w, mi, hem_option_number(us, units, "length"),
                                           hem_option_number(us, units, "time"),
                                           hem_option_number(us, units, "energy")) == 0;
        }
        cJSON_Delete(cfg);
    }
    for (int i = 0; ok && i < ws->n_couplings; ++i) {
        const HemCouplingSpec *c = &ws->couplings[i];
        HemCouplingDesc d;
        memset(&d, 0, sizeof d);
        d.from = c->from;
        d.to = c->to;
        d.kind = (HemCouplingKind)c->kind;
        d.transfer = (HemTransferMode)c->transfer;
        d.fill = c->fill;
        d.max_iterations = c->max_iterations;
        d.tolerance = c->tolerance;
        d.theta = c->theta;
        ok = hem_world_couple(w, &d) >= 0;
    }
    if (!ok || hem_world_setup(w) != 0) {
        snprintf(err, n, "%s", hem_world_error(w)[0] ? hem_world_error(w) : "world setup failed");
        hem_world_destroy(w);
        return NULL;
    }
    return w;
}

HemWorld *hem_world_build(const HemScene *scene, char *err, size_t err_size) {
    return hem_world_from_scene(scene, err, err_size);
}
