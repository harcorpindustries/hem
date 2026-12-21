/*
 * The time-harmonic electromagnetic module (module_em.h).
 */
#include "world/module_em.h"

#include "hem/hem.h"
#include "world/world_internal.h"

#include <cJSON.h>

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EM_PI 3.14159265358979323846

/* ------------------------------------------------------------------ options */

/* clang-format off */
#define O(k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r)}

static const HemOption k_em[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Unique module name; its fields are called name.field (name.loss_density: absorbed power, "
      "W/m^3; name.e_rms: RMS electric field, V/m; name.j_rms: RMS loss current density, "
      "A/m^2).", 0, NULL),
    O("kind", HEM_OPT_NAME, "", 0, 31, 0, 1, 0.0, NULL, "em", "Which physics module runs.", 0,
      NULL),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "domain", NULL,
      "Electromagnetics runs on the scene's domain ('domain').", 0, "region"),
    O("units", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "units",
      "The module's own units; electromagnetics works in SI, so only 1, 1, 1 is accepted.",
      HEM_OPTF_ADVANCED, NULL),
    O("frequency", HEM_OPT_NUMBER, "Hz", 0.0, 1e15, 0, 0, 0.0, NULL, NULL,
      "Frequency of the time-harmonic fields (0: that of the scene's continuous-wave sources).",
      0, NULL),
    O("settle_periods", HEM_OPT_NUMBER, "1", 1.0, 1e6, 0, 0, 30.0, NULL, NULL,
      "Periods run before averaging, so the fields are periodic (sources ramp up over 3).", 0,
      NULL),
    O("average_periods", HEM_OPT_INTEGER, "1", 1.0, 1000.0, 0, 0, 4.0, NULL, NULL,
      "Periods over which E^2 is averaged.", 0, NULL),
    O("device", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "auto", "auto|cpu|gpu",
      "Where the FDTD solver runs.", 0, NULL),
    O("temperature_update", HEM_OPT_NUMBER, "K", 0.0, 1e6, 0, 0, 2.0, NULL, NULL,
      "With a temperature coupled in: the fields are solved again when an object's mean "
      "temperature has moved this much (0: every window).", 0, NULL),
    O("dependence", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Materials whose permittivity and conductivity depend on temperature.", 0,
      "em.dependence"),
};

static const HemOption k_dep[] = {
    O("material", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL, "The material.", 0, NULL),
    O("eps_r", HEM_OPT_PROPERTY, "1", 0.0, 1e9, 1, 0, 0.0, NULL, NULL,
      "Relative permittivity against temperature: a table {\"T\": [K...], \"value\": [...]}.",
      0, NULL),
    O("sigma", HEM_OPT_PROPERTY, "S/m", 0.0, 1e12, 0, 0, 0.0, NULL, NULL,
      "Electric conductivity against temperature: a table {\"T\": [K...], \"value\": [...]}.",
      0, NULL),
};
/* clang-format on */

static const HemOptionSet k_sets[] = {
    {"module.em", "Electromagnetics", "physics[] (kind em)",
     "Time-harmonic electromagnetics on the scene's domain, materials, objects and continuous-"
     "wave sources: the FDTD solver runs until the fields are periodic and publishes the cycle-"
     "averaged absorbed power density loss_density (W/m^3), the RMS electric field e_rms (V/m) "
     "and the RMS loss current density j_rms (A/m^2); with a temperature coupled in, "
     "materials take eps_r and sigma at their objects' temperatures.",
     k_em, (int)(sizeof k_em / sizeof k_em[0]), 1, 0},
    {"em.dependence", "Temperature dependence", "physics[].dependence[] (kind em)",
     "Permittivity and conductivity of one material against temperature.", k_dep,
     (int)(sizeof k_dep / sizeof k_dep[0]), 1, 0},
};

const HemOptionSet *hem_em_option_sets(int *count) {
    *count = (int)(sizeof k_sets / sizeof k_sets[0]);
    return k_sets;
}

/* ------------------------------------------------------------------ set-up */

typedef struct EmSetup {
    char magic[4]; /* "EMWS" */
    char *scene;   /* the whole scene as JSON */
    char *json;    /* the physics entry */
    int coupled;   /* a coupling feeds <name>.temperature */
} EmSetup;

static char *dup_text(const char *s) {
    const size_t n = strlen(s ? s : "");
    char *d = (char *)malloc(n + 1);
    if (d) {
        memcpy(d, s ? s : "", n + 1);
    }
    return d;
}

void hem_em_release_config(void *config) {
    EmSetup *s = (EmSetup *)config;
    if (s) {
        free(s->scene);
        free(s->json);
        free(s);
    }
}

void *hem_em_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                            char *err, size_t n) {
    (void)g;
    if (strcmp(p->region, "domain") != 0) {
        snprintf(err, n, "physics '%s': electromagnetics runs on the domain (region 'domain')",
                 p->name);
        return NULL;
    }
    EmSetup *e = (EmSetup *)calloc(1, sizeof *e);
    if (!e) {
        snprintf(err, n, "out of memory");
        return NULL;
    }
    memcpy(e->magic, "EMWS", 4);
    e->scene = hem_scene_to_json(s);
    e->json = dup_text(p->config);
    if (!e->scene || !e->json) {
        hem_em_release_config(e);
        snprintf(err, n, "out of memory");
        return NULL;
    }
    char want[HEM_FIELD_NAME_MAX];
    snprintf(want, sizeof want, "%s.temperature", p->name);
    for (int i = 0; s->world && i < s->world->n_couplings; ++i) {
        e->coupled |= strcmp(s->world->couplings[i].to, want) == 0;
    }
    return e;
}

/* ------------------------------------------------------------------ state */

typedef struct EmDep {
    char material[HEM_NAME_MAX];
    HemProperty eps, sig;
} EmDep;

typedef struct Em {
    HemScene scene; /* parsed once: geometry, materials and sources */
    char *scene_json;
    int coupled;
    double freq, settle, update;
    int avg_periods;
    HemBackend backend;
    int ndep;
    EmDep *dep;
    int self, f_loss, f_erms, f_jrms, f_temp;
    HemWorld *w;
    HemGridSpec grid; /* the domain's */
    size_t ncell;
    double vol;
    double *loss;     /* W/m^3 per cell */
    double *e2;       /* per component, per cell: cycle mean of E_c^2, (V/m)^2 */
    double *sig;      /* per cell: effective conductivity of the material at its centre, S/m */
    int *cell_obj;    /* per cell: the object (with a dependent material) it is in, or -1 */
    double *t_solved; /* per object: the mean temperature of the last solve (NAN: none) */
    int solved, solves;
    long fdtd_steps, steps;
    double energy_out;
} Em;

/* A property from its JSON (a number, {value}, or a table {T, value}). */
static void property_from(const cJSON *v, HemProperty *p) {
    memset(p, 0, sizeof *p);
    if (cJSON_IsNumber(v)) {
        p->n = 1;
        p->v[0] = v->valuedouble;
        return;
    }
    const cJSON *T = cJSON_GetObjectItemCaseSensitive(v, "T");
    const cJSON *val = cJSON_GetObjectItemCaseSensitive(v, "value");
    if (cJSON_IsNumber(val)) {
        p->n = 1;
        p->v[0] = val->valuedouble;
        return;
    }
    const int m = cJSON_GetArraySize(T);
    for (int i = 0; i < m && i < HEM_PROP_POINTS && i < cJSON_GetArraySize(val); ++i) {
        p->T[i] = cJSON_GetArrayItem(T, i)->valuedouble;
        p->v[i] = cJSON_GetArrayItem(val, i)->valuedouble;
        p->n = i + 1;
    }
}

static double scene_frequency(const HemScene *s) {
    for (int i = 0; i < s->n_sources; ++i) {
        if (s->sources[i].wave.type == HEM_WAVE_SINE) {
            return s->sources[i].wave.f0;
        }
    }
    if (s->plane_wave.enabled && s->plane_wave.wave.type == HEM_WAVE_SINE) {
        return s->plane_wave.wave.f0;
    }
    for (int i = 0; i < s->n_ports; ++i) {
        if (s->ports[i].excite && s->ports[i].wave.type == HEM_WAVE_SINE) {
            return s->ports[i].wave.f0;
        }
    }
    return 0.0;
}

static void em_destroy(void *st) {
    Em *e = (Em *)st;
    if (!e) {
        return;
    }
    hem_scene_free(&e->scene);
    free(e->scene_json);
    free(e->dep);
    free(e->loss);
    free(e->e2);
    free(e->sig);
    free(e->cell_obj);
    free(e->t_solved);
    free(e);
}

static int em_create(HemWorld *w, int self, const void *config, void **state, char *err, size_t n) {
    const char *c0 = (const char *)config;
    if (!c0 || !(c0[0] == 'E' && c0[1] == 'M' && c0[2] == 'W' && c0[3] == 'S')) {
        snprintf(err, n, "electromagnetics needs its scene: build the world from a scene");
        return -1;
    }
    const EmSetup *setup = (const EmSetup *)config;
    Em *e = (Em *)calloc(1, sizeof *e);
    if (!e) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    e->w = w;
    e->self = self;
    e->f_temp = -1;
    e->coupled = setup->coupled;
    e->scene_json = dup_text(setup->scene);
    cJSON *c = cJSON_Parse(setup->json ? setup->json : "{}");
    const HemOptionSet *set = &k_sets[0];
    int rc = e->scene_json && c ? 0 : -1;
    if (rc != 0) {
        snprintf(err, n, "out of memory or bad configuration");
    }
    if (rc == 0 && hem_option_check(set, c, "em", err, n) != 0) {
        rc = -1;
    }
    if (rc == 0 && hem_scene_parse_json(e->scene_json, &e->scene, err, n) != 0) {
        rc = -1;
    } else if (rc != 0) {
        hem_scene_init(&e->scene); /* so destroy can free it */
    }
    if (rc == 0) {
        e->freq = hem_option_number(set, c, "frequency");
        e->settle = hem_option_number(set, c, "settle_periods");
        e->avg_periods = (int)hem_option_number(set, c, "average_periods");
        e->update = hem_option_number(set, c, "temperature_update");
        const char *dev = hem_option_string(set, c, "device");
        e->backend = strcmp(dev, "cpu") == 0   ? HEM_BACKEND_CPU
                     : strcmp(dev, "gpu") == 0 ? HEM_BACKEND_GPU
                                               : HEM_BACKEND_AUTO;
        if (e->freq <= 0.0) {
            e->freq = scene_frequency(&e->scene);
        }
        if (!(e->freq > 0.0)) {
            snprintf(err, n,
                     "electromagnetics: the scene has no continuous-wave (sine) source; give "
                     "'frequency' or a sine source");
            rc = -1;
        }
        const cJSON *units = cJSON_GetObjectItemCaseSensitive(c, "units");
        if (rc == 0 && units) {
            const HemOptionSet *us = hem_option_set_find("units");
            if (hem_option_number(us, units, "length") != 1.0 ||
                hem_option_number(us, units, "time") != 1.0 ||
                hem_option_number(us, units, "energy") != 1.0) {
                snprintf(err, n, "electromagnetics works in SI units: leave 'units' out");
                rc = -1;
            }
        }
    }
    const cJSON *dl = c ? cJSON_GetObjectItemCaseSensitive(c, "dependence") : NULL;
    const int nd = cJSON_GetArraySize(dl);
    if (rc == 0 && nd > 0) {
        e->dep = (EmDep *)calloc((size_t)nd, sizeof *e->dep);
        if (!e->dep) {
            rc = -1;
        }
        const cJSON *it;
        cJSON_ArrayForEach(it, dl) {
            if (!e->dep) {
                break;
            }
            EmDep *d = &e->dep[e->ndep++];
            const cJSON *m = cJSON_GetObjectItemCaseSensitive(it, "material");
            snprintf(d->material, sizeof d->material, "%s",
                     cJSON_IsString(m) ? m->valuestring : "");
            property_from(cJSON_GetObjectItemCaseSensitive(it, "eps_r"), &d->eps);
            property_from(cJSON_GetObjectItemCaseSensitive(it, "sigma"), &d->sig);
            if (hem_scene_find_material(&e->scene, d->material) < 0) {
                snprintf(err, n, "electromagnetics: dependence names no material '%s'",
                         d->material);
                rc = -1;
            }
        }
    }
    cJSON_Delete(c);
    if (rc != 0) {
        em_destroy(e);
        return -1;
    }
    *state = e;
    return 0;
}

static int em_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Em *e = (Em *)st;
    e->f_loss = hem_world_provide(w, self, "loss_density", "W/m^3", HEM_LOC_CELL, 1);
    e->f_erms = hem_world_provide(w, self, "e_rms", "V/m", HEM_LOC_CELL, 3);
    e->f_jrms = hem_world_provide(w, self, "j_rms", "A/m^2", HEM_LOC_CELL, 3);
    if (e->coupled) {
        e->f_temp = hem_world_require(w, self, "temperature", "K", HEM_LOC_CELL, 1);
    }
    (void)err;
    (void)n;
    return e->f_loss < 0 || e->f_erms < 0 || e->f_jrms < 0 || (e->coupled && e->f_temp < 0) ? -1
                                                                                            : 0;
}

static const EmDep *dep_of(const Em *e, int object) {
    const HemShape *sh = &e->scene.shapes[object];
    if (sh->material < 0 || sh->material >= e->scene.n_materials) {
        return NULL;
    }
    for (int d = 0; d < e->ndep; ++d) {
        if (strcmp(e->dep[d].material, e->scene.materials[sh->material].name) == 0) {
            return &e->dep[d];
        }
    }
    return NULL;
}

static int em_setup(void *st, HemWorld *w, char *err, size_t n) {
    Em *e = (Em *)st;
    HemFieldInfo fi;
    hem_world_field_info(w, e->f_loss, &fi);
    const HemGridSpec *g = hem_world_region_grid(w, fi.region);
    e->grid = *g;
    e->ncell = (size_t)g->n[0] * g->n[1] * g->n[2];
    e->vol = g->cell[0] * g->cell[1] * g->cell[2];
    const size_t nc = e->ncell ? e->ncell : 1;
    const int nobj = e->scene.n_shapes;
    e->loss = (double *)calloc(nc, sizeof(double));
    e->e2 = (double *)calloc(3 * nc, sizeof(double));
    e->sig = (double *)calloc(nc, sizeof(double));
    e->cell_obj = (int *)malloc(nc * sizeof(int));
    e->t_solved = (double *)malloc((size_t)(nobj > 0 ? nobj : 1) * sizeof(double));
    if (!e->loss || !e->e2 || !e->sig || !e->cell_obj || !e->t_solved) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    for (int o = 0; o < nobj; ++o) {
        e->t_solved[o] = NAN;
    }
    size_t q = 0;
    for (unsigned k = 0; k < g->n[2]; ++k) {
        for (unsigned j = 0; j < g->n[1]; ++j) {
            for (unsigned i = 0; i < g->n[0]; ++i, ++q) {
                const double p[3] = {g->origin[0] + ((double)i + 0.5) * g->cell[0],
                                     g->origin[1] + ((double)j + 0.5) * g->cell[1],
                                     g->origin[2] + ((double)k + 0.5) * g->cell[2]};
                e->cell_obj[q] = -1;
                for (int o = nobj - 1; e->ndep && o >= 0; --o) {
                    if (hem_shape_contains(&e->scene.shapes[o], p)) {
                        e->cell_obj[q] = dep_of(e, o) ? o : -1;
                        break;
                    }
                }
            }
        }
    }
    return 0;
}

/* Mean temperature of each object with a dependent material (NAN where none is known). */
static void object_temperatures(const Em *e, double *t) {
    const int nobj = e->scene.n_shapes;
    int *count = (int *)calloc((size_t)(nobj > 0 ? nobj : 1), sizeof(int));
    for (int o = 0; o < nobj; ++o) {
        t[o] = 0.0;
    }
    const float *T = e->f_temp >= 0 ? hem_world_field_data(e->w, e->f_temp) : NULL;
    for (size_t q = 0; count && T && q < e->ncell; ++q) {
        const int o = e->cell_obj[q];
        if (o >= 0 && T[q] > 0.0f) {
            t[o] += T[q];
            ++count[o];
        }
    }
    for (int o = 0; o < nobj; ++o) {
        t[o] = count && count[o] ? t[o] / count[o] : NAN;
    }
    free(count);
}

/* Run the FDTD solver to a periodic state and average the absorbed power density. */
static int solve(Em *e, const double *t_obj, char *err, size_t n) {
    HemScene s;
    if (hem_scene_parse_json(e->scene_json, &s, err, n) != 0) {
        return -1;
    }
    const int nobj = s.n_shapes;
    for (int o = 0; t_obj && o < nobj; ++o) {
        const EmDep *d = dep_of(e, o);
        if (!d || !isfinite(t_obj[o])) {
            continue;
        }
        HemMaterial m = s.materials[s.shapes[o].material];
        snprintf(m.name, sizeof m.name, "%.30s@%d", s.materials[s.shapes[o].material].name, o);
        if (d->eps.n) {
            m.eps_r = hem_property_eval(&d->eps, t_obj[o]);
        }
        if (d->sig.n) {
            m.sigma = hem_property_eval(&d->sig, t_obj[o]);
        }
        const int mi = hem_scene_add_material(&s, &m);
        if (mi < 0) {
            hem_scene_free(&s);
            snprintf(err, n, "electromagnetics: too many materials");
            return -1;
        }
        s.shapes[o].material = mi;
    }
    const double dt = hem_scene_dt(&s);
    const double period = 1.0 / e->freq;
    const long nset = (long)ceil(e->settle * period / dt);
    long navg = (long)floor(e->avg_periods * period / dt + 0.5);
    navg = navg < 1 ? 1 : navg;
    s.steps = nset + navg;
    s.duration = 0.0;
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = e->backend;
    HemSolver *sv = hem_solver_create(&s, &opt, err, n);
    if (!sv) {
        hem_scene_free(&s);
        return -1;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    const size_t nn = (size_t)info.nodes[0] * info.nodes[1] * info.nodes[2];
    double *acc = (double *)calloc(3 * nn, sizeof(double));
    int *mat = (int *)malloc((size_t)info.nodes[0] * info.nodes[1] * sizeof(int));
    double *loss = (double *)calloc(e->ncell ? e->ncell : 1, sizeof(double));
    unsigned char *lossy = (unsigned char *)calloc(e->ncell ? e->ncell : 1, 1);
    double *sig_eff = (double *)calloc((size_t)s.n_materials, sizeof(double));
    const size_t nc = e->ncell ? e->ncell : 1;
    double *esum = (double *)calloc(3 * nc, sizeof(double)); /* sums of E_c^2 over cell edges */
    int *ecount = (int *)calloc(3 * nc, sizeof(int));        /* and how many edges were summed */
    double *sigc = (double *)calloc(nc, sizeof(double));
    int rc = acc && mat && loss && lossy && sig_eff && esum && ecount && sigc ? 0 : -1;
    if (rc != 0) {
        snprintf(err, n, "out of memory");
    }
    if (rc == 0 && hem_solver_step(sv, nset) < 0) {
        snprintf(err, n, "electromagnetics: %s", hem_solver_error(sv));
        rc = -1;
    }
    /* the E^2 time sums over the averaging window: on a GPU they stay on the device and come
     * back once */
    if (rc == 0 && hem_solver_accumulate_e2(sv, 1) != 0) {
        snprintf(err, n, "electromagnetics: %s", hem_solver_error(sv));
        rc = -1;
    }
    if (rc == 0 && hem_solver_step(sv, navg) < 0) {
        snprintf(err, n, "electromagnetics: %s", hem_solver_error(sv));
        rc = -1;
    }
    if (rc == 0) {
        const long summed = hem_solver_read_e2(sv, acc, 3 * nn);
        if (summed != navg) {
            snprintf(err, n, "electromagnetics: %s",
                     summed < 0 ? hem_solver_error(sv) : "the E^2 sums missed steps");
            rc = -1;
        }
    }
    const double w = 2.0 * EM_PI * e->freq;
    for (int m = 0; rc == 0 && m < s.n_materials; ++m) {
        double re = 0.0, im = 0.0;
        if (!s.materials[m].pec) {
            hem_material_eps(&s.materials[m], e->freq, &re, &im);
            sig_eff[m] = -im * w * HEM_EPS0;
        }
    }
    /* Each E sample stands for one cell's volume of absorbed power. It goes to the cells around
     * its edge, shared equally; at the surface of a lossy body only to the body's cells, so the
     * body receives all the power its edges absorb (the cells outside get none). Periodic axes
     * wrap. */
    const HemGridSpec *g = &e->grid;
    int periodic[3];
    for (int a = 0; a < 3; ++a) {
        periodic[a] =
            s.boundary[2 * a] == HEM_BC_PERIODIC && s.boundary[2 * a + 1] == HEM_BC_PERIODIC;
    }
    size_t q0 = 0;
    for (unsigned k = 0; rc == 0 && k < g->n[2]; ++k) {
        for (unsigned j = 0; j < g->n[1]; ++j) {
            for (unsigned i = 0; i < g->n[0]; ++i, ++q0) {
                const double pc[3] = {g->origin[0] + ((double)i + 0.5) * g->cell[0],
                                      g->origin[1] + ((double)j + 0.5) * g->cell[1],
                                      g->origin[2] + ((double)k + 0.5) * g->cell[2]};
                int mi = 0; /* vacuum */
                for (int o = s.n_shapes - 1; o >= 0; --o) {
                    if (hem_shape_contains(&s.shapes[o], pc)) {
                        mi = s.shapes[o].material;
                        break;
                    }
                }
                lossy[q0] = mi >= 0 && mi < s.n_materials && sig_eff[mi] > 0.0;
                sigc[q0] = mi >= 0 && mi < s.n_materials ? sig_eff[mi] : 0.0;
            }
        }
    }
    const size_t plane = (size_t)info.nodes[0] * info.nodes[1];
    for (int c = 0; rc == 0 && c < 3; ++c) {
        const int a1 = (c + 1) % 3, a2 = (c + 2) % 3;
        for (int k = 0; rc == 0 && k < info.nodes[2]; ++k) {
            if (hem_solver_read_material_slice(sv, (HemComponent)(HEM_EX + c), 2, k, mat, plane) !=
                0) {
                rc = -1;
                snprintf(err, n, "electromagnetics: cannot read the materials");
                break;
            }
            for (int j = 0; j < info.nodes[1]; ++j) {
                for (int i = 0; i < info.nodes[0]; ++i) {
                    const int mi = mat[(size_t)i + (size_t)info.nodes[0] * j];
                    const double sg = mi >= 0 && mi < s.n_materials ? sig_eff[mi] : 0.0;
                    const size_t node =
                        (size_t)i + (size_t)info.nodes[0] * ((size_t)j + (size_t)info.nodes[1] * k);
                    const double ms = acc[(size_t)c * nn + node] / (double)navg; /* <E_c^2> */
                    const double qd = sg * ms;
                    double pos[3];
                    hem_solver_node_position(sv, (HemComponent)(HEM_EX + c), i, j, k, pos);
                    const double fc = floor((pos[c] - g->origin[c]) / g->cell[c]);
                    if (fc < 0.0 || fc >= (double)g->n[c]) {
                        continue;
                    }
                    const long m1 = lround((pos[a1] - g->origin[a1]) / g->cell[a1]);
                    const long m2 = lround((pos[a2] - g->origin[a2]) / g->cell[a2]);
                    if ((periodic[a1] && m1 == (long)g->n[a1]) ||
                        (periodic[a2] && m2 == (long)g->n[a2])) {
                        continue; /* the same edge as on the opposite face */
                    }
                    size_t cells[4];
                    int na = 0, nl = 0;
                    for (long d1 = m1 - 1; d1 <= m1; ++d1) {
                        for (long d2 = m2 - 1; d2 <= m2; ++d2) {
                            long e1 = d1, e2 = d2;
                            if (periodic[a1]) {
                                e1 = (e1 + (long)g->n[a1]) % (long)g->n[a1];
                            }
                            if (periodic[a2]) {
                                e2 = (e2 + (long)g->n[a2]) % (long)g->n[a2];
                            }
                            if (e1 < 0 || e2 < 0 || e1 >= (long)g->n[a1] || e2 >= (long)g->n[a2]) {
                                continue;
                            }
                            size_t idx[3];
                            idx[c] = (size_t)fc;
                            idx[a1] = (size_t)e1;
                            idx[a2] = (size_t)e2;
                            cells[na++] = idx[0] + g->n[0] * (idx[1] + (size_t)g->n[1] * idx[2]);
                            nl += lossy[cells[na - 1]];
                        }
                    }
                    for (int t = 0; t < na; ++t) {
                        esum[(size_t)c * nc + cells[t]] += ms;
                        ++ecount[(size_t)c * nc + cells[t]];
                        if (sg > 0.0 && (nl == 0 || lossy[cells[t]])) {
                            loss[cells[t]] += qd / (double)(nl ? nl : na);
                        }
                    }
                }
            }
        }
    }
    if (rc == 0) {
        memcpy(e->loss, loss, e->ncell * sizeof(double));
        /* each cell's mean square per component: the mean over the edges of that component
         * around it (four inside the domain) */
        for (size_t q = 0; q < 3 * e->ncell; ++q) {
            e->e2[q] = ecount[q] ? esum[q] / ecount[q] : 0.0;
        }
        memcpy(e->sig, sigc, e->ncell * sizeof(double));
        e->solved = 1;
        ++e->solves;
        e->fdtd_steps = nset + navg;
        for (int o = 0; t_obj && o < nobj; ++o) {
            e->t_solved[o] = t_obj[o];
        }
    }
    free(acc);
    free(mat);
    free(loss);
    free(lossy);
    free(sig_eff);
    free(esum);
    free(ecount);
    free(sigc);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return rc;
}

static void write_field(Em *e) {
    float *f = hem_world_field_data(e->w, e->f_loss);
    for (size_t q = 0; f && q < e->ncell; ++q) {
        f[q] = (float)e->loss[q];
    }
    float *er = hem_world_field_data(e->w, e->f_erms);
    float *jr = hem_world_field_data(e->w, e->f_jrms);
    for (size_t q = 0; er && jr && q < 3 * e->ncell; ++q) {
        const double rms = sqrt(e->e2[q]);
        er[q] = (float)rms;
        jr[q] = (float)(e->sig[q % e->ncell] * rms);
    }
}

static double power_now(const Em *e) {
    double p = 0.0;
    for (size_t q = 0; q < e->ncell; ++q) {
        p += e->loss[q] * e->vol;
    }
    return p;
}

/* Solve again when there is no solution yet or an object's temperature has moved enough. */
static int solve_if_needed(Em *e, char *err, size_t n) {
    const int nobj = e->scene.n_shapes;
    double *tobj = e->coupled && e->ndep
                       ? (double *)malloc((size_t)(nobj > 0 ? nobj : 1) * sizeof(double))
                       : NULL;
    int again = !e->solved;
    if (tobj) {
        object_temperatures(e, tobj);
        for (int o = 0; o < nobj; ++o) {
            if (isfinite(tobj[o]) &&
                (!isfinite(e->t_solved[o]) || fabs(tobj[o] - e->t_solved[o]) > e->update)) {
                again = 1;
            }
        }
    }
    const int rc = again ? solve(e, tobj, err, n) : 0;
    free(tobj);
    if (rc == 0 && again) {
        write_field(e);
    }
    return rc;
}

/* The world reads loss_density (at the first exchange, before any step): solve first. */
static int em_provide(void *st, HemWorld *w, int field) {
    Em *e = (Em *)st;
    (void)w;
    (void)field;
    if (e->solved) {
        return 0;
    }
    char err[512] = "";
    if (solve_if_needed(e, err, sizeof err) != 0) {
        HEM_FAIL("em: %s", err);
        return -1;
    }
    return 0;
}

static int em_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Em *e = (Em *)st;
    (void)w;
    (void)t;
    if (solve_if_needed(e, err, n) != 0) {
        return -1;
    }
    e->energy_out += power_now(e) * dt;
    ++e->steps;
    write_field(e);
    return 0;
}

static int em_checkpoint(void *st, void **blob, size_t *size) {
    const Em *e = (const Em *)st;
    const size_t nobj = (size_t)e->scene.n_shapes;
    /* version 2: the loss, then the object temperatures, then E^2 per component and the
     * cells' conductivity */
    const size_t bytes = (8 + e->ncell + nobj + 4 * e->ncell) * sizeof(double);
    double *b = (double *)calloc(1, bytes);
    if (!b) {
        return -1;
    }
    b[0] = 2.0;
    b[1] = (double)e->ncell;
    b[2] = (double)nobj;
    b[3] = e->solved;
    b[4] = e->solves;
    b[5] = (double)e->fdtd_steps;
    b[6] = e->energy_out;
    b[7] = (double)e->steps;
    memcpy(b + 8, e->loss, e->ncell * sizeof(double));
    memcpy(b + 8 + e->ncell, e->t_solved, nobj * sizeof(double));
    memcpy(b + 8 + e->ncell + nobj, e->e2, 3 * e->ncell * sizeof(double));
    memcpy(b + 8 + 4 * e->ncell + nobj, e->sig, e->ncell * sizeof(double));
    *blob = b;
    *size = bytes;
    return 0;
}

static int em_restore(void *st, const void *blob, size_t size) {
    Em *e = (Em *)st;
    const size_t nobj = (size_t)e->scene.n_shapes;
    const size_t v1 = (8 + e->ncell + nobj) * sizeof(double),
                 v2 = v1 + 4 * e->ncell * sizeof(double);
    if (size != v1 && size != v2) {
        return -1;
    }
    double head[8];
    const unsigned char *p = (const unsigned char *)blob;
    memcpy(head, p, sizeof head);
    if (head[0] != (size == v1 ? 1.0 : 2.0) || head[1] != (double)e->ncell ||
        head[2] != (double)nobj || !hem_ckpt_count_ok(head[3], (double)INT_MAX) ||
        !hem_ckpt_count_ok(head[4], (double)INT_MAX) ||
        !hem_ckpt_count_ok(head[5], (double)LONG_MAX) ||
        !hem_ckpt_count_ok(head[7], (double)LONG_MAX)) {
        return -1;
    }
    e->solved = (int)head[3];
    e->solves = (int)head[4];
    e->fdtd_steps = (long)head[5];
    e->energy_out = head[6];
    e->steps = (long)head[7];
    const size_t loss_at = sizeof head, tobj_at = loss_at + e->ncell * sizeof(double); /* bytes */
    memcpy(e->loss, p + loss_at, e->ncell * sizeof(double));
    memcpy(e->t_solved, p + tobj_at, nobj * sizeof(double));
    if (size == v2) {
        const size_t e2_at = tobj_at + nobj * sizeof(double);
        memcpy(e->e2, p + e2_at, 3 * e->ncell * sizeof(double));
        memcpy(e->sig, p + e2_at + 3 * e->ncell * sizeof(double), e->ncell * sizeof(double));
    } else {
        /* a version 1 state (before e_rms and j_rms): its loss is kept, and the fields are
         * solved again at the next step for the field strengths */
        memset(e->e2, 0, 3 * e->ncell * sizeof(double));
        memset(e->sig, 0, e->ncell * sizeof(double));
        e->solved = 0;
    }
    write_field(e);
    return 0;
}

static void em_stats(void *st, HemModuleStats *o) {
    const Em *e = (const Em *)st;
    o->energy_out = e->energy_out;
    o->steps = e->steps;
    o->bytes = (double)e->ncell * 5 * sizeof(double);
}

const HemModuleClass hem_em_module = {HEM_MODULE_CLASS_HEADER, .name = "em",
                                      .create = em_create,     .declare = em_declare,
                                      .setup = em_setup,       .advance = em_advance,
                                      .provide = em_provide,   .checkpoint = em_checkpoint,
                                      .restore = em_restore,   .stats = em_stats,
                                      .destroy = em_destroy};

int hem_em_module_report(HemWorld *w, int module, HemEmReport *out) {
    memset(out, 0, sizeof *out);
    if (!w || module < 0 || module >= w->nmodules || w->module[module].cls.create != em_create) {
        return -1;
    }
    const Em *e = (const Em *)w->module[module].state;
    out->frequency = e->freq;
    out->power = power_now(e);
    out->solves = e->solves;
    out->fdtd_steps = e->fdtd_steps;
    out->energy_out = e->energy_out;
    out->temperature = NAN;
    for (int o = 0; o < e->scene.n_shapes && e->t_solved; ++o) {
        if (isfinite(e->t_solved[o])) {
            out->temperature = e->t_solved[o];
            break;
        }
    }
    return 0;
}
