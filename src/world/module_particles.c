/*
 * The charged-particle module (module_particles.h).
 *
 * The particles' time scale (picoseconds) is far below that of heat (seconds), so the module
 * samples: it runs the scene on the FDTD solver for settle_time, then for average_time, and
 * takes the energy carried into metal over that window as a steady rate. The rate goes to the
 * domain's cells next to where the particles went in (cells inside objects first), so every
 * joule of the rate lands in the metal the particles hit.
 */
#include "world/module_particles.h"

#include "hem/hem.h"
#include "world/world_internal.h"

#include <cJSON.h>

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ options */

/* clang-format off */
#define O(k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r)}

static const HemOption k_particles[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Unique module name; its fields are called name.field (name.wall_heat: heat from "
      "particles that go into metal, W/m^3).", 0, NULL),
    O("kind", HEM_OPT_NAME, "", 0, 31, 0, 1, 0.0, NULL, "particles", "Which physics module runs.",
      0, NULL),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "domain", NULL,
      "Particles run on the scene's domain ('domain').", 0, "region"),
    O("units", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "units",
      "The module's own units; particles work in SI, so only 1, 1, 1 is accepted.",
      HEM_OPTF_ADVANCED, NULL),
    O("settle_time", HEM_OPT_NUMBER, "s", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
      "Time the particles and fields run before sampling, so beams and emission reach their "
      "steady state.", 0, NULL),
    O("average_time", HEM_OPT_NUMBER, "s", 0.0, 1.0, 1, 0, 1e-9, NULL, NULL,
      "Time over which the energy carried into metal is summed; the rate is taken as steady.",
      0, NULL),
    O("device", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "auto", "auto|cpu|gpu",
      "Where the particle-in-cell solver runs.", 0, NULL),
};
/* clang-format on */

static const HemOptionSet k_sets[] = {
    {"module.particles", "Charged particles", "physics[] (kind particles)",
     "The scene's charged particles (beams, plasmas, emitters) and fields on the FDTD solver: "
     "the kinetic energy they carry into metal (objects and PEC walls) is published as the "
     "heat source wall_heat (W/m^3), sampled over a window and held steady.",
     k_particles, (int)(sizeof k_particles / sizeof k_particles[0]), 1, 0},
};

const HemOptionSet *hem_particles_option_sets(int *count) {
    *count = (int)(sizeof k_sets / sizeof k_sets[0]);
    return k_sets;
}

/* ------------------------------------------------------------------ set-up */

typedef struct PartSetup {
    char magic[4]; /* "PICW" */
    char *scene;   /* the whole scene as JSON */
    char *json;    /* the physics entry */
} PartSetup;

static char *dup_text(const char *s) {
    const size_t n = strlen(s ? s : "");
    char *d = (char *)malloc(n + 1);
    if (d) {
        memcpy(d, s ? s : "", n + 1);
    }
    return d;
}

void hem_particles_release_config(void *config) {
    PartSetup *s = (PartSetup *)config;
    if (s) {
        free(s->scene);
        free(s->json);
        free(s);
    }
}

void *hem_particles_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                                   char *err, size_t n) {
    (void)g;
    if (strcmp(p->region, "domain") != 0) {
        snprintf(err, n, "physics '%s': particles run on the domain (region 'domain')", p->name);
        return NULL;
    }
    PartSetup *e = (PartSetup *)calloc(1, sizeof *e);
    if (!e) {
        snprintf(err, n, "out of memory");
        return NULL;
    }
    memcpy(e->magic, "PICW", 4);
    e->scene = hem_scene_to_json(s);
    e->json = dup_text(p->config);
    if (!e->scene || !e->json) {
        hem_particles_release_config(e);
        snprintf(err, n, "out of memory");
        return NULL;
    }
    return e;
}

/* ------------------------------------------------------------------ state */

typedef struct Part {
    char *scene_json;
    HemScene scene;
    double settle, average;
    HemBackend backend;
    int self, f_heat;
    HemWorld *w;
    HemGridSpec grid; /* the domain's */
    size_t ncell;
    double vol;
    double *heat;          /* W/m^3 per cell */
    unsigned char *in_obj; /* per cell: inside an object */
    int runs;
    long fdtd_steps, steps;
    double sampled, window, energy_out;
} Part;

static void part_destroy(void *st) {
    Part *e = (Part *)st;
    if (!e) {
        return;
    }
    hem_scene_free(&e->scene);
    free(e->scene_json);
    free(e->heat);
    free(e->in_obj);
    free(e);
}

static int part_create(HemWorld *w, int self, const void *config, void **state, char *err,
                       size_t n) {
    const char *c0 = (const char *)config;
    if (!c0 || !(c0[0] == 'P' && c0[1] == 'I' && c0[2] == 'C' && c0[3] == 'W')) {
        snprintf(err, n, "particles need their scene: build the world from a scene");
        return -1;
    }
    const PartSetup *setup = (const PartSetup *)config;
    Part *e = (Part *)calloc(1, sizeof *e);
    if (!e) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    e->w = w;
    e->self = self;
    e->scene_json = dup_text(setup->scene);
    cJSON *c = cJSON_Parse(setup->json ? setup->json : "{}");
    const HemOptionSet *set = &k_sets[0];
    int rc = e->scene_json && c ? 0 : -1;
    if (rc != 0) {
        snprintf(err, n, "out of memory or bad configuration");
    }
    if (rc == 0 && hem_option_check(set, c, "particles", err, n) != 0) {
        rc = -1;
    }
    if (rc == 0 && hem_scene_parse_json(e->scene_json, &e->scene, err, n) != 0) {
        rc = -1;
    } else if (rc != 0) {
        hem_scene_init(&e->scene); /* so destroy can free it */
    }
    if (rc == 0) {
        e->settle = hem_option_number(set, c, "settle_time");
        e->average = hem_option_number(set, c, "average_time");
        const char *dev = hem_option_string(set, c, "device");
        e->backend = strcmp(dev, "cpu") == 0   ? HEM_BACKEND_CPU
                     : strcmp(dev, "gpu") == 0 ? HEM_BACKEND_GPU
                                               : HEM_BACKEND_AUTO;
        const cJSON *units = cJSON_GetObjectItemCaseSensitive(c, "units");
        if (units) {
            const HemOptionSet *us = hem_option_set_find("units");
            if (hem_option_number(us, units, "length") != 1.0 ||
                hem_option_number(us, units, "time") != 1.0 ||
                hem_option_number(us, units, "energy") != 1.0) {
                snprintf(err, n, "particles work in SI units: leave 'units' out");
                rc = -1;
            }
        }
        if (rc == 0 && !hem_scene_has_particles(&e->scene)) {
            snprintf(err, n, "particles: the scene has no particle species");
            rc = -1;
        }
    }
    cJSON_Delete(c);
    if (rc != 0) {
        part_destroy(e);
        return -1;
    }
    *state = e;
    return 0;
}

static int part_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Part *e = (Part *)st;
    e->f_heat = hem_world_provide(w, self, "wall_heat", "W/m^3", HEM_LOC_CELL, 1);
    (void)err;
    (void)n;
    return e->f_heat < 0 ? -1 : 0;
}

static int part_setup(void *st, HemWorld *w, char *err, size_t n) {
    Part *e = (Part *)st;
    HemFieldInfo fi;
    hem_world_field_info(w, e->f_heat, &fi);
    const HemGridSpec *g = hem_world_region_grid(w, fi.region);
    e->grid = *g;
    e->ncell = (size_t)g->n[0] * g->n[1] * g->n[2];
    e->vol = g->cell[0] * g->cell[1] * g->cell[2];
    const size_t nc = e->ncell ? e->ncell : 1;
    e->heat = (double *)calloc(nc, sizeof(double));
    e->in_obj = (unsigned char *)calloc(nc, 1);
    if (!e->heat || !e->in_obj) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    size_t q = 0;
    for (unsigned k = 0; k < g->n[2]; ++k) {
        for (unsigned j = 0; j < g->n[1]; ++j) {
            for (unsigned i = 0; i < g->n[0]; ++i, ++q) {
                const double p[3] = {g->origin[0] + ((double)i + 0.5) * g->cell[0],
                                     g->origin[1] + ((double)j + 0.5) * g->cell[1],
                                     g->origin[2] + ((double)k + 0.5) * g->cell[2]};
                for (int o = 0; o < e->scene.n_shapes && !e->in_obj[q]; ++o) {
                    e->in_obj[q] = (unsigned char)hem_shape_contains(&e->scene.shapes[o], p);
                }
            }
        }
    }
    return 0;
}

/* The cells next to node coordinate x on axis a: the two cells sharing that node plane,
 * clamped to the grid. */
static void cells_at(const HemGridSpec *g, int a, double x, long out[2]) {
    const long m = lround((x - g->origin[a]) / g->cell[a]);
    for (int t = 0; t < 2; ++t) {
        long c = m - 1 + t;
        c = c < 0 ? 0 : (c >= (long)g->n[a] ? (long)g->n[a] - 1 : c);
        out[t] = c;
    }
}

/* Run the particles: settle, then sum the energy carried into metal over the window; spread
 * the rate over the cells around each node (inside an object first). */
static int run(Part *e, char *err, size_t n) {
    err[0] = '\0';
    HemScene s;
    if (hem_scene_parse_json(e->scene_json, &s, err, n) != 0) {
        return -1;
    }
    const double dt = hem_scene_dt(&s);
    const long nset = (long)ceil(e->settle / dt - 1e-9);
    long navg = (long)ceil(e->average / dt - 1e-9);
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
    const int *nd = info.nodes;
    const size_t nn = (size_t)nd[0] * nd[1] * nd[2];
    double *wall = (double *)calloc(nn ? nn : 1, sizeof(double));
    double *heat = (double *)calloc(e->ncell ? e->ncell : 1, sizeof(double));
    double *coord[3] = {NULL, NULL, NULL};
    int rc = wall && heat ? 0 : -1;
    for (int a = 0; rc == 0 && a < 3; ++a) {
        coord[a] = (double *)malloc((size_t)(nd[a] > 0 ? nd[a] : 1) * sizeof(double));
        rc = coord[a] ? 0 : -1;
    }
    if (rc != 0) {
        snprintf(err, n, "out of memory");
    }
    /* node coordinates: an E component lies on whole nodes along the two other axes */
    for (int a = 0; rc == 0 && a < 3; ++a) {
        for (int i = 0; i < nd[a]; ++i) {
            int ijk[3] = {0, 0, 0};
            ijk[a] = i;
            double pos[3];
            hem_solver_node_position(sv, (HemComponent)(HEM_EX + (a + 1) % 3), ijk[0], ijk[1],
                                     ijk[2], pos);
            coord[a][i] = pos[a];
        }
    }
    if (rc == 0 && hem_solver_step(sv, nset) < 0) {
        rc = -1;
    }
    if (rc == 0 && hem_solver_read_wall_heat(sv, NULL, 0, 1) != 0) {
        rc = -1;
    }
    if (rc == 0 && hem_solver_step(sv, navg) < 0) {
        rc = -1;
    }
    if (rc == 0 && hem_solver_read_wall_heat(sv, wall, nn, 0) != 0) {
        rc = -1;
    }
    if (rc != 0 && !err[0]) {
        snprintf(err, n, "particles: %s", hem_solver_error(sv));
    }
    const double window = (double)navg * dt;
    const HemGridSpec *g = &e->grid;
    double sampled = 0.0;
    size_t node = 0;
    for (int k = 0; rc == 0 && k < nd[2]; ++k) {
        for (int j = 0; j < nd[1]; ++j) {
            for (int i = 0; i < nd[0]; ++i, ++node) {
                const double en = wall[node];
                if (en == 0.0) {
                    continue;
                }
                sampled += en;
                long ci[2], cj[2], ck[2];
                cells_at(g, 0, coord[0][i], ci);
                cells_at(g, 1, coord[1][j], cj);
                cells_at(g, 2, coord[2][k], ck);
                size_t cells[8];
                int na = 0, nin = 0;
                for (int t = 0; t < 8; ++t) {
                    cells[na] = (size_t)ci[t & 1] +
                                (size_t)g->n[0] * ((size_t)cj[(t >> 1) & 1] +
                                                   (size_t)g->n[1] * (size_t)ck[(t >> 2) & 1]);
                    nin += e->in_obj[cells[na]];
                    ++na;
                }
                for (int t = 0; t < na; ++t) {
                    if (nin == 0 || e->in_obj[cells[t]]) {
                        heat[cells[t]] += en / window / e->vol / (double)(nin ? nin : na);
                    }
                }
            }
        }
    }
    if (rc == 0) {
        memcpy(e->heat, heat, e->ncell * sizeof(double));
        e->sampled = sampled;
        e->window = window;
        e->fdtd_steps = nset + navg;
        ++e->runs;
    }
    free(wall);
    free(heat);
    for (int a = 0; a < 3; ++a) {
        free(coord[a]);
    }
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return rc;
}

static void write_field(Part *e) {
    float *f = hem_world_field_data(e->w, e->f_heat);
    for (size_t q = 0; f && q < e->ncell; ++q) {
        f[q] = (float)e->heat[q];
    }
}

static double power_now(const Part *e) {
    double p = 0.0;
    for (size_t q = 0; q < e->ncell; ++q) {
        p += e->heat[q] * e->vol;
    }
    return p;
}

static int run_once(Part *e, char *err, size_t n) {
    if (e->runs > 0) {
        return 0;
    }
    if (run(e, err, n) != 0) {
        return -1;
    }
    write_field(e);
    return 0;
}

/* The world reads wall_heat at the first exchange, before any step: run first. */
static int part_provide(void *st, HemWorld *w, int field) {
    Part *e = (Part *)st;
    (void)w;
    (void)field;
    char err[512] = "";
    if (run_once(e, err, sizeof err) != 0) {
        HEM_FAIL("particles: %s", err);
        return -1;
    }
    return 0;
}

static int part_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Part *e = (Part *)st;
    (void)w;
    (void)t;
    if (run_once(e, err, n) != 0) {
        return -1;
    }
    e->energy_out += power_now(e) * dt;
    ++e->steps;
    write_field(e);
    return 0;
}

static int part_checkpoint(void *st, void **blob, size_t *size) {
    const Part *e = (const Part *)st;
    const size_t bytes = (8 + e->ncell) * sizeof(double);
    double *b = (double *)calloc(1, bytes);
    if (!b) {
        return -1;
    }
    b[0] = 1.0;
    b[1] = (double)e->ncell;
    b[2] = e->runs;
    b[3] = (double)e->fdtd_steps;
    b[4] = e->energy_out;
    b[5] = (double)e->steps;
    b[6] = e->sampled;
    b[7] = e->window;
    memcpy(b + 8, e->heat, e->ncell * sizeof(double));
    *blob = b;
    *size = bytes;
    return 0;
}

static int part_restore(void *st, const void *blob, size_t size) {
    Part *e = (Part *)st;
    if (size != (8 + e->ncell) * sizeof(double)) {
        return -1;
    }
    double head[8];
    const unsigned char *p = (const unsigned char *)blob;
    memcpy(head, p, sizeof head);
    if (head[0] != 1.0 || head[1] != (double)e->ncell ||
        !hem_ckpt_count_ok(head[2], (double)INT_MAX) ||
        !hem_ckpt_count_ok(head[3], (double)LONG_MAX) ||
        !hem_ckpt_count_ok(head[5], (double)LONG_MAX)) {
        return -1;
    }
    e->runs = (int)head[2];
    e->fdtd_steps = (long)head[3];
    e->energy_out = head[4];
    e->steps = (long)head[5];
    e->sampled = head[6];
    e->window = head[7];
    const size_t heat_at = sizeof head; /* bytes */
    memcpy(e->heat, p + heat_at, e->ncell * sizeof(double));
    write_field(e);
    return 0;
}

static void part_stats(void *st, HemModuleStats *o) {
    const Part *e = (const Part *)st;
    o->energy_out = e->energy_out;
    o->steps = e->steps;
    o->bytes = (double)e->ncell * (sizeof(double) + 1);
}

const HemModuleClass hem_particles_module = {
    HEM_MODULE_CLASS_HEADER, .name = "particles",           .create = part_create,
    .declare = part_declare, .setup = part_setup,           .advance = part_advance,
    .provide = part_provide, .checkpoint = part_checkpoint, .restore = part_restore,
    .stats = part_stats,     .destroy = part_destroy};

int hem_particles_module_report(HemWorld *w, int module, HemParticlesReport *out) {
    memset(out, 0, sizeof *out);
    if (!w || module < 0 || module >= w->nmodules || w->module[module].cls.create != part_create) {
        return -1;
    }
    const Part *e = (const Part *)w->module[module].state;
    out->power = power_now(e);
    out->sampled = e->sampled;
    out->window = e->window;
    out->fdtd_steps = e->fdtd_steps;
    out->energy_out = e->energy_out;
    out->runs = e->runs;
    return 0;
}
