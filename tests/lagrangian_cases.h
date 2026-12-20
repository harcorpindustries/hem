/*
 * Particle (lagrangian module) cases shared by the CPU tests (tests/unit/test_lagrangian.c) and
 * the GPU tests (tests/gpu/test_gpu_lagrangian.c): scenes run through the world engine. Each
 * case takes the device ("cpu" or "gpu").
 */
#ifndef HEM_TEST_LAGRANGIAN_CASES_H
#define HEM_TEST_LAGRANGIAN_CASES_H

#include "hem_test.h"

#include "hem/hem.h"
#include "hem/world.h"
#include "fluid/fluid.h"
#include "particles/particles.h"
#include "world/modules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline HemWorld *pt_build(const char *json, char *err, size_t n) {
    HemScene s;
    if (hem_scene_parse_json(json, &s, err, n) != 0) {
        return NULL;
    }
    HemWorld *w = hem_world_from_scene(&s, err, n);
    hem_scene_free(&s);
    return w;
}

static inline HemWorld *pt_must_build(const char *json) {
    char err[1024] = "";
    HemWorld *w = pt_build(json, err, sizeof err);
    if (!w) {
        printf("  world refused: %s\n", err);
    }
    CHECK(w != NULL);
    return w;
}

/* The first lagrangian module's state. */
static inline void *pt_state(HemWorld *w) {
    for (int m = 0; w && m < hem_world_module_count(w); ++m) {
        void *st = pt_world_module(w, m, NULL);
        if (st) {
            return st;
        }
    }
    return NULL;
}

static inline int pt_run(HemWorld *w, double until, double window) {
    while (hem_world_time(w) < until - 1e-12) {
        if (hem_world_step(w, window) != 0) {
            printf("  step failed: %s\n", hem_world_error(w));
            return -1;
        }
    }
    return 0;
}

/* A box of 10 x 10 x 10 m, cells of 1 m, with `physics` as the module's entry (after name,
 * kind and region) and `env` the environment block ("" for none). */
static inline void pt_scene(char *out, size_t n, const char *physics, const char *env) {
    snprintf(out, n,
             "{\"schema_version\":2,\"name\":\"particles\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},\"world\":{\"window\":0.01,\"end_time\":1}%s%s,"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[10,10,10],\"cell\":1}],"
             "\"physics\":[{\"name\":\"p\",\"kind\":\"lagrangian\",\"region\":\"box\",%s}]}",
             env[0] ? "," : "", env, physics);
}

/* A projectile from (1, 5, 1) at (3, 0, 8) m/s under standard gravity, dt 1 ms. */
static inline void pt_projectile_scene(char *out, size_t n, const char *device) {
    char phys[1024];
    snprintf(phys, sizeof phys,
             "\"device\":\"%s\",\"gravity\":\"standard\",\"time_step\":0.001,"
             "\"species\":[{\"name\":\"ball\",\"method\":\"ballistic\",\"density\":1000,"
             "\"diameter\":0.01}],"
             "\"sources\":[{\"species\":\"ball\",\"min\":[1,5,1],\"max\":[1,5,1],\"count\":1,"
             "\"velocity\":[3,0,8]}]",
             device);
    pt_scene(out, n, phys, "");
}

/* A busy box: a cloud of ballistic grains under gravity bouncing off reflecting floor and
 * sides, a stream of tracers fed at a rate through a periodic x axis that leave through an
 * absorbing top, and capacity `cap`. */
static inline void pt_busy_scene(char *out, size_t n, const char *device, long cap, int seed) {
    char phys[2048];
    snprintf(
        phys, sizeof phys,
        "\"device\":\"%s\",\"gravity\":\"standard\",\"time_step\":0.002,\"seed\":%d,"
        "\"max_particles\":%ld,\"record_interval\":0.05,"
        "\"species\":[{\"name\":\"grain\",\"method\":\"ballistic\",\"density\":2500,"
        "\"diameter\":0.002},{\"name\":\"smoke\",\"method\":\"tracer\",\"density\":1.2,"
        "\"diameter\":1e-5}],"
        "\"sources\":[{\"species\":\"grain\",\"min\":[2,2,5],\"max\":[8,8,9],\"count\":3000,"
        "\"velocity\":[0,0,-1],\"velocity_spread\":[2,2,2]},"
        "{\"species\":\"smoke\",\"min\":[0.5,4,0.5],\"max\":[1.5,6,1.5],\"rate\":20000,"
        "\"velocity\":[4,0.5,30],\"velocity_spread\":1}],"
        "\"boundaries\":[{\"where\":\"all\",\"type\":\"reflect\"},"
        "{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":\"xmax\",\"type\":\"periodic\"},"
        "{\"where\":\"zmax\",\"type\":\"absorb\"}]",
        device, seed, cap);
    pt_scene(out, n, phys, "");
}

/* A two-dimensional SPH tank (the x-z plane, one cell deep in y) under standard gravity: water
 * filling x in [0, a], z in [0, hc] (a lattice of spacing dx), fixed boundary particles three
 * layers thick under the floor and outside the walls at x = 0 and x = lt up to ht, reflecting
 * faces behind them, and a region of cells `cell` (at least 2 h = 3 dx) from (-cell, -cell) to
 * (lt + cell, ht). `extra`: more module options (after a comma) or "". */
static inline void pt_sph_tank_scene(char *out, size_t n, const char *device, double a, double hc,
                                     double lt, double ht, double dx, double cell,
                                     const char *extra) {
    char phys[4096];
    const double y = 0.5 * cell, t = 3.0 * dx;
    snprintf(phys, sizeof phys,
             "\"device\":\"%s\",\"gravity\":\"standard\",\"time_step\":0.001,"
             "\"sph_dimensions\":2,\"sph_spacing\":%.17g,\"max_particles\":200000%s%s,"
             "\"species\":[{\"name\":\"water\",\"method\":\"sph\",\"density\":1000},"
             "{\"name\":\"wall\",\"method\":\"sph_boundary\",\"density\":1000}],"
             "\"sources\":["
             "{\"name\":\"column\",\"species\":\"water\",\"fill\":\"lattice\","
             "\"min\":[0,%.17g,0],\"max\":[%.17g,%.17g,%.17g]},"
             "{\"name\":\"floor\",\"species\":\"wall\",\"fill\":\"lattice\","
             "\"min\":[%.17g,%.17g,%.17g],\"max\":[%.17g,%.17g,0]},"
             "{\"name\":\"left\",\"species\":\"wall\",\"fill\":\"lattice\","
             "\"min\":[%.17g,%.17g,0],\"max\":[0,%.17g,%.17g]},"
             "{\"name\":\"right\",\"species\":\"wall\",\"fill\":\"lattice\","
             "\"min\":[%.17g,%.17g,0],\"max\":[%.17g,%.17g,%.17g]}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"reflect\"}]",
             device, dx, extra[0] ? "," : "", extra, y, a, y, hc, -t, y, -t, lt + t, y, -t, y, y,
             ht, lt, y, lt + t, y, ht);
    snprintf(out, n,
             "{\"schema_version\":2,\"name\":\"sph\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},\"world\":{\"window\":0.01,\"end_time\":1},"
             "\"regions\":[{\"name\":\"tank\",\"min\":[%.17g,0,%.17g],\"max\":[%.17g,%.17g,"
             "%.17g],\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"p\",\"kind\":\"lagrangian\",\"region\":\"tank\",%s}]}",
             -cell, -cell, lt + cell, cell, ht, cell, phys);
}

/* The dam break of Martin and Moyce (1952), n^2 = 2: a column a = 0.06 m wide and 2 a high at
 * the left wall of a tank 5 a long, dx = a / 20. */
#define PT_DAM_A 0.06
static inline void pt_dam_scene(char *out, size_t n, const char *device, const char *extra) {
    pt_sph_tank_scene(out, n, device, PT_DAM_A, 2.0 * PT_DAM_A, 5.0 * PT_DAM_A, 2.5 * PT_DAM_A,
                      PT_DAM_A / 20.0, 0.01, extra);
}

/* One droplet at rest at (5, 5, 9) m in still air (the carrier options) under standard
 * gravity: material density rho_p (kg/m^3), diameter d (m), drag law, step dt (s); the z faces
 * periodic, so it falls for as long as the run lasts. */
static inline void pt_settle_scene(char *out, size_t n, const char *device, const char *drag,
                                   double rho_p, double d, double dt) {
    char phys[2048];
    snprintf(phys, sizeof phys,
             "\"device\":\"%s\",\"gravity\":\"standard\",\"time_step\":%.17g,"
             "\"carrier_density\":1.2041,\"carrier_viscosity\":1.8205e-5,"
             "\"species\":[{\"name\":\"drop\",\"method\":\"droplet\",\"drag\":\"%s\","
             "\"density\":%.17g,\"diameter\":%.17g}],"
             "\"sources\":[{\"species\":\"drop\",\"min\":[5,5,9],\"max\":[5,5,9],"
             "\"count\":1}],"
             "\"boundaries\":[{\"where\":\"zmin\",\"type\":\"periodic\"},"
             "{\"where\":\"zmax\",\"type\":\"periodic\"}]",
             device, dt, drag, rho_p, d);
    pt_scene(out, n, phys, "");
}

/* Droplets thrown through a still fluid in a periodic box, two-way coupled: a lattice
 * Boltzmann fluid (density 1000 kg/m^3, viscosity 250 Pa s) on a 0.4 m box of 0.05 m cells and
 * 1500 heavy droplets (density 10^4 kg/m^3, 4 mm, 10 real ones each: a tenth of the fluid's
 * mass) starting at 1 m/s along x with a spread, the fluid stepping 0.5 ms and the droplets
 * 1 ms; the droplets follow flow.u and their drag goes to flow.force_density. No gravity:
 * particles and fluid together keep their momentum. */
static inline void pt_two_way_scene(char *out, size_t n, const char *device, const char *solver) {
    snprintf(out, n,
             "{\"schema_version\":2,\"name\":\"two-way\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},\"world\":{\"window\":0.01,\"end_time\":1},"
             "\"materials\":[{\"name\":\"goo\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
             "\"viscosity\":250}}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[0.4,0.4,0.4],"
             "\"cell\":0.05}],"
             "\"physics\":[{\"name\":\"flow\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"goo\",\"solver\":\"%s\",\"device\":\"%s\",\"time_step\":0.0005,"
             "\"velocity_scale\":1,\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]},"
             "{\"name\":\"p\",\"kind\":\"lagrangian\",\"region\":\"box\",\"device\":\"%s\","
             "\"gravity\":\"none\",\"time_step\":0.001,\"carrier_density\":1000,"
             "\"carrier_viscosity\":250,\"seed\":11,"
             "\"species\":[{\"name\":\"drop\",\"method\":\"droplet\",\"density\":10000,"
             "\"diameter\":0.004,\"weight\":10}],"
             "\"sources\":[{\"species\":\"drop\",\"min\":[0,0,0],\"max\":[0.4,0.4,0.2],"
             "\"count\":1500,\"velocity\":[1,0,0],\"velocity_spread\":[0.5,0.5,0.5]}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]}],"
             "\"couplings\":[{\"from\":\"flow.u\",\"to\":\"p.carrier_velocity\","
             "\"kind\":\"direct\",\"transfer\":\"trilinear\"},"
             "{\"from\":\"p.force_density\",\"to\":\"flow.force_density\",\"kind\":\"direct\","
             "\"transfer\":\"conservative\"}]}",
             solver, device, device);
}

/* The first fluid module's state. */
static inline void *pt_fluid_state(HemWorld *w) {
    for (int m = 0; w && m < hem_world_module_count(w); ++m) {
        void *st = fl_world_module(w, m, NULL);
        if (st) {
            return st;
        }
    }
    return NULL;
}

/* The store sorted by id into x, v (3 per particle): for comparing two runs whose stores may
 * hold the particles in another order. Returns the count. */
static inline long pt_by_id(void *st, double **x, double **v, uint32_t **ids) {
    const PtStore *s = pt_module_store(st);
    if (!s) {
        return -1;
    }
    uint32_t maxid = 0;
    for (long i = 0; i < s->n; ++i) {
        maxid = s->id[i] > maxid ? s->id[i] : maxid;
    }
    const size_t m = (size_t)maxid + 1u;
    long *at = (long *)malloc(m * sizeof(long));
    *x = (double *)calloc(3 * (size_t)(s->n ? s->n : 1), sizeof(double));
    *v = (double *)calloc(3 * (size_t)(s->n ? s->n : 1), sizeof(double));
    *ids = (uint32_t *)calloc((size_t)(s->n ? s->n : 1), sizeof(uint32_t));
    if (!at || !*x || !*v || !*ids) {
        free(at);
        return -1;
    }
    for (size_t k = 0; k < m; ++k) {
        at[k] = -1;
    }
    for (long i = 0; i < s->n; ++i) {
        at[s->id[i]] = i;
    }
    long j = 0;
    const size_t cap = (size_t)s->cap;
    for (size_t k = 0; k < m; ++k) {
        if (at[k] < 0) {
            continue;
        }
        for (int c = 0; c < 3; ++c) {
            (*x)[3 * j + c] = s->x[(size_t)c * cap + (size_t)at[k]];
            (*v)[3 * j + c] = s->v[(size_t)c * cap + (size_t)at[k]];
        }
        (*ids)[j] = (uint32_t)k;
        ++j;
    }
    free(at);
    return j;
}

#endif
