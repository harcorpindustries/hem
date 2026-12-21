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

/* Mass-loaded relaxation and settling: a fluid (density 1000 kg/m^3, viscosity 50 Pa s) at rest
 * in a periodic box of 2 x 2 x 2 cells of 0.05 m, and in every cell 10 droplets (density
 * 2000 kg/m^3, diameter d, Stokes drag) thrown at 1 m/s along x under standard gravity, their
 * mass `loading` times the cell's fluid's; the fluid steps 0.1 ms, the droplets 1 ms, windows
 * 10 ms; two-way coupled. Uniform, so the two-phase solution is exact (test_loaded). */
#define PT_LOADED_RHO_F 1000.0
#define PT_LOADED_MU    50.0
#define PT_LOADED_RHO_P 2000.0
#define PT_LOADED_CELL  0.05
static inline void pt_loaded_scene(char *out, size_t n, const char *device, const char *solver,
                                   double loading, double d) {
    const double vc = PT_LOADED_CELL * PT_LOADED_CELL * PT_LOADED_CELL;
    const double m1 = PT_LOADED_RHO_P * 3.14159265358979323846 * d * d * d / 6.0;
    const double weight = loading * PT_LOADED_RHO_F * vc / (10.0 * m1);
    char src[4096] = "";
    size_t at = 0;
    for (int k = 0; k < 8; ++k) {
        const double x = (k & 1) ? 0.075 : 0.025, y = (k & 2) ? 0.075 : 0.025;
        const double z = (k & 4) ? 0.075 : 0.025;
        at += (size_t)snprintf(src + at, sizeof src - at,
                               "%s{\"species\":\"drop\",\"min\":[%g,%g,%g],\"max\":[%g,%g,%g],"
                               "\"count\":10,\"velocity\":[1,0,0]}",
                               k ? "," : "", x, y, z, x, y, z);
    }
    snprintf(
        out, n,
        "{\"schema_version\":2,\"name\":\"loaded\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
        "\"time\":{\"steps\":1},\"world\":{\"window\":0.01,\"end_time\":1},"
        "\"materials\":[{\"name\":\"goo\",\"eps_r\":1,\"fluid\":{\"density\":%g,\"viscosity\":%g}}]"
        ","
        "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[0.1,0.1,0.1],\"cell\":%g}],"
        "\"physics\":[{\"name\":\"flow\",\"kind\":\"fluid\",\"region\":\"box\",\"background\":"
        "\"goo\","
        "\"solver\":\"%s\",\"device\":\"%s\",\"time_step\":0.0001,\"velocity_scale\":1,"
        "\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]},"
        "{\"name\":\"p\",\"kind\":\"lagrangian\",\"region\":\"box\",\"device\":\"%s\","
        "\"gravity\":\"standard\",\"time_step\":0.001,\"carrier_density\":%g,"
        "\"carrier_viscosity\":%g,"
        "\"species\":[{\"name\":\"drop\",\"method\":\"droplet\",\"drag\":\"stokes\",\"density\":%g,"
        "\"diameter\":%.17g,\"weight\":%.17g}],\"sources\":[%s],"
        "\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]}],"
        "\"couplings\":[{\"from\":\"flow.u\",\"to\":\"p.carrier_velocity\","
        "\"kind\":\"direct\",\"transfer\":\"trilinear\"},"
        "{\"from\":\"p.force_density\",\"to\":\"flow.force_density\",\"kind\":\"direct\","
        "\"transfer\":\"conservative\"}]}",
        PT_LOADED_RHO_F, PT_LOADED_MU, PT_LOADED_CELL, solver, device, device, PT_LOADED_RHO_F,
        PT_LOADED_MU, PT_LOADED_RHO_P, d, weight, src);
}

/* The exact two-phase solution of the loaded box at time t (x and z components): the droplets'
 * and the fluid's velocity, with tau = rho_p d^2 / (18 mu), lambda = (1 + loading) / tau,
 * kappa = loading / (1 + loading), slip r = r_inf + (r0 - r_inf) e^-lambda t, r_inf = g' /
 * lambda, centre of mass V = kappa (v0 + g' t); v = V + (1 - kappa) r, u = V - kappa r. */
static inline void pt_loaded_exact(double loading, double d, double t, double v[2], double u[2]) {
    const double tau = PT_LOADED_RHO_P * d * d / (18.0 * PT_LOADED_MU);
    const double lam = (1.0 + loading) / tau, kap = loading / (1.0 + loading);
    const double gp[2] = {0.0, -9.80665 * (1.0 - PT_LOADED_RHO_F / PT_LOADED_RHO_P)};
    const double v0[2] = {1.0, 0.0};
    for (int k = 0; k < 2; ++k) {
        const double rinf = gp[k] / lam;
        const double r = rinf + (v0[k] - rinf) * exp(-lam * t);
        const double cm = kap * (v0[k] + gp[k] * t);
        v[k] = cm + (1.0 - kap) * r;
        u[k] = cm - kap * r;
    }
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

/* One loaded-box run (pt_loaded_scene) for 5 windows: the largest errors of the droplets'
 * and the fluid's velocity against pt_loaded_exact (m/s) and of the momentum budget
 * (relative to the initial momentum). */
static inline void pt_loaded_case(const char *device, const char *solver, double loading, double d,
                                  double *ev, double *eu, double *eb) {
    static char json[16384];
    pt_loaded_scene(json, sizeof json, device, solver, loading, d);
    *ev = *eu = *eb = INFINITY;
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    void *ps = pt_state(w), *fs = pt_fluid_state(w);
    PtReport r0;
    CHECK(pt_module_report(ps, &r0) == 0);
    double mv = 0.0, mu = 0.0, mb = 0.0;
    const double gp = -9.80665 * (1.0 - PT_LOADED_RHO_F / PT_LOADED_RHO_P);
    for (int k = 1; k <= 5; ++k) {
        const double t = 0.01 * k;
        if (pt_run(w, t, 0.01) != 0) {
            mv = mu = mb = INFINITY;
            break;
        }
        PtReport r;
        FlReport f;
        memset(&r, 0, sizeof r);
        memset(&f, 0, sizeof f);
        if (pt_module_report(ps, &r) != 0 || fl_module_report(fs, &f) != 0) {
            mv = INFINITY;
            break;
        }
        const double mf = PT_LOADED_RHO_F * 0.001; /* the box's fluid */
        double v[2], u[2];
        pt_loaded_exact(loading, d, t, v, u);
        static const int axis[2] = {0, 2};
        for (int q = 0; q < 2; ++q) {
            const int c = axis[q];
            const double pf = f.momentum[c] + r.carrier_force[c] * 0.01;
            const double vp = r.momentum[c] / r.mass, uf = pf / mf;
            mv = fmax(mv, fabs(vp - v[q]));
            mu = fmax(mu, fabs(uf - u[q]));
            const double ext = c == 2 ? r.mass * gp * t : 0.0;
            mb = fmax(mb, fabs(r.momentum[c] + pf - r0.momentum[c] - ext) / r0.momentum[0]);
        }
    }
    *ev = mv;
    *eu = mu;
    *eb = mb;
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ material point method */

/* A region of nx x ny x nz cells of size h at the origin with one lagrangian module whose entry
 * (after name, kind and region) is `physics`. */
static inline void pt_mpm_scene(char *out, size_t n, double h, int nx, int ny, int nz,
                                const char *physics) {
    snprintf(out, n,
             "{\"schema_version\":2,\"name\":\"mpm\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},\"world\":{\"window\":0.01,\"end_time\":10},"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[%.17g,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"p\",\"kind\":\"lagrangian\",\"region\":\"box\",%s}]}",
             nx * h, ny * h, nz * h, h, physics);
}

/* An elastic column (neo-Hookean, E 25 MPa, nu 0.25: P-wave modulus 30 MPa; 1000 kg/m^3) of
 * height H = cells h on a sticky floor between slip walls (uniaxial strain), released under
 * standard gravity: two particles per cell along each axis, 2 x 2 cells across. */
#define PT_COL_E   2.5e7
#define PT_COL_NU  0.25
#define PT_COL_RHO 1000.0
static inline void pt_elastic_column_scene(char *out, size_t n, const char *device, int cells) {
    const double h = 1.0 / cells, z0 = 1.5 * h;
    char phys[2048];
    snprintf(phys, sizeof phys,
             "\"device\":\"%s\",\"gravity\":\"standard\",\"time_step\":1,\"max_particles\":%d,"
             "\"record_interval\":0.01,"
             "\"species\":[{\"name\":\"rubber\",\"method\":\"mpm\",\"model\":\"neo_hookean\","
             "\"density\":%g,\"youngs_modulus\":%g,\"poisson_ratio\":%g}],"
             "\"sources\":[{\"species\":\"rubber\",\"fill\":\"lattice\",\"spacing\":%.17g,"
             "\"min\":[%.17g,%.17g,%.17g],\"max\":[%.17g,%.17g,%.17g]}],"
             "\"boundaries\":[{\"where\":\"all\",\"mpm_wall\":\"slip\"},"
             "{\"where\":\"zmin\",\"mpm_wall\":\"sticky\"},"
             "{\"where\":\"zmax\",\"mpm_wall\":\"separate\"}]",
             device, 32 * cells + 64, PT_COL_RHO, PT_COL_E, PT_COL_NU, 0.5 * h, z0, z0, z0,
             z0 + 2.0 * h, z0 + 2.0 * h, z0 + 1.0);
    pt_mpm_scene(out, n, h, 5, 5, cells + 5, phys);
}

/* A plane granular column (sand: Drucker-Prager, friction angle 25 degrees with the cone matched
 * in triaxial compression, 1600 kg/m^3, E 0.25 MPa) of width L0 = 0.1 m and height a L0 against the
 * back face xmin, released on a floor with friction 0.5; cells of L0 / res, two particles per cell
 * along each axis, one cell thick between frictionless slip faces (plane strain). */
#define PT_SAND_L0 0.1
static inline void pt_collapse_scene(char *out, size_t n, const char *device, double a, int res,
                                     double run_out) {
    const double h = PT_SAND_L0 / res, z0 = 1.5 * h;
    const double H = a * PT_SAND_L0;
    const int nx = (int)ceil(run_out * 1.3 / h) + 6, nz = (int)ceil(H / h) + 6;
    const long cap = (long)(4.0 * (H / h + 1) * (PT_SAND_L0 / h + 1) * 2.0) + 64;
    char phys[2048];
    snprintf(phys, sizeof phys,
             "\"device\":\"%s\",\"gravity\":\"standard\",\"time_step\":1,\"max_particles\":%ld,"
             "\"record_interval\":0.05,"
             "\"species\":[{\"name\":\"sand\",\"method\":\"mpm\",\"model\":\"sand\","
             "\"density\":1600,\"youngs_modulus\":2.5e5,\"poisson_ratio\":0.3,"
             "\"friction_angle\":25}],"
             "\"sources\":[{\"species\":\"sand\",\"fill\":\"lattice\",\"spacing\":%.17g,"
             "\"min\":[%.17g,%.17g,%.17g],\"max\":[%.17g,%.17g,%.17g]}],"
             "\"boundaries\":[{\"where\":\"all\",\"mpm_wall\":\"separate\",\"friction\":0.5},"
             "{\"where\":\"ymin\",\"mpm_wall\":\"slip\",\"friction\":0},"
             "{\"where\":\"ymax\",\"mpm_wall\":\"slip\",\"friction\":0}]",
             device, cap, 0.5 * h, z0, 2.0 * h, z0, z0 + PT_SAND_L0, 3.0 * h, z0 + H);
    pt_mpm_scene(out, n, h, nx, 5, nz, phys);
}

/* Mass-weighted mean z (m, region-relative) of the mpm particles held. */
static inline double pt_mean_z(void *st) {
    const PtStore *s = pt_module_store(st);
    if (!s || s->naux < PT_MPM_AUX || s->n == 0) {
        return NAN;
    }
    const size_t cap = (size_t)s->cap;
    double mz = 0.0, m = 0.0;
    for (long i = 0; i < s->n; ++i) {
        const double v0 = s->aux[(size_t)PT_AUX_V0 * cap + (size_t)i];
        mz += v0 * s->x[2 * cap + (size_t)i];
        m += v0;
    }
    return mz / m;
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
