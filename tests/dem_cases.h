/*
 * Grain (dem) cases of the particle module shared by the CPU tests (tests/unit/test_dem.c) and
 * the GPU tests (tests/gpu/test_gpu_lagrangian.c), each taking the device ("cpu" or "gpu").
 */
#ifndef HEM_TEST_DEM_CASES_H
#define HEM_TEST_DEM_CASES_H

#include "lagrangian_cases.h"

#include <string.h>

/* A scene with one region `lo`..`hi` (m, a cube's corners on every axis), cells of `cell` m, the
 * module's entry `physics` and the environment block `env` ("" for none). */
static inline void dem_scene(char *out, size_t n, double lo, double hi, double cell,
                             const char *physics, const char *env) {
    snprintf(out, n,
             "{\"schema_version\":2,\"name\":\"grains\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},\"world\":{\"window\":0.01,\"end_time\":1}%s%s,"
             "\"regions\":[{\"name\":\"box\",\"min\":[%.17g,%.17g,%.17g],\"max\":[%.17g,%.17g,"
             "%.17g],\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"p\",\"kind\":\"lagrangian\",\"region\":\"box\",%s}]}",
             env[0] ? "," : "", env, lo, lo, lo, hi, hi, hi, cell, physics);
}

/* The impact grains: glass-like spheres of 10 mm, 2500 kg/m^3, a softened 10 MPa modulus and
 * Poisson's ratio 0.25 */
#define DEM_D   0.01
#define DEM_RHO 2500.0
#define DEM_E   1e7
#define DEM_NU  0.25

static inline double dem_estar(void) {
    return 1.0 / (2.0 * (1.0 - DEM_NU * DEM_NU) / DEM_E);
}

static inline double dem_mass(void) {
    return DEM_RHO * 3.14159265358979323846 * DEM_D * DEM_D * DEM_D / 6.0;
}

/* A grain's position and velocity (x components) by id; 0 when found. */
static inline int dem_grain(void *st, uint32_t id, double *x, double *v) {
    const PtStore *s = pt_module_store(st);
    for (long i = 0; s && i < s->n; ++i) {
        if (s->id[i] == id) {
            *x = s->x[i];
            *v = s->v[i];
            return 0;
        }
    }
    return -1;
}

/* A normal impact at relative speed 1 m/s with restitution e: two grains head on (wall 0) or
 * one against the xmin face (wall 1), without gravity or drag, each window one sub-step of
 * t_H / 200 (t_H Johnson's Hertz contact time). Gives the measured restitution, the contact
 * duration (sub-steps in contact) and t_H. 0, or -1 when the run failed. */
static inline int dem_impact(const char *device, double e, int wall, double *e_out, double *t_out,
                             double *t_hertz) {
    const double m = dem_mass(), r = 0.5 * DEM_D;
    const double mstar = wall ? m : 0.5 * m, rstar = wall ? r : 0.5 * r;
    *t_hertz = pt_dem_hertz_time(mstar, rstar, dem_estar(), 1.0);
    const double h = *t_hertz / 200.0;
    char phys[3072], json[4096];
    if (wall) {
        snprintf(phys, sizeof phys,
                 "\"device\":\"%s\",\"gravity\":\"none\",\"time_step\":%.17g,\"max_particles\":64,"
                 "\"record_interval\":1,\"contact_steps\":100,\"rayleigh_fraction\":1,\"impact_"
                 "speed\":1,"
                 "\"wall_youngs_modulus\":%g,\"wall_poisson_ratio\":%g,"
                 "\"wall_restitution\":%.17g,\"wall_friction\":0.3,"
                 "\"wall_rolling_friction\":0,"
                 "\"species\":[{\"name\":\"g\",\"method\":\"dem\",\"drag\":\"none\","
                 "\"density\":%g,\"diameter\":%g,\"youngs_modulus\":%g,\"poisson_ratio\":%g,"
                 "\"restitution\":%.17g,\"friction\":0.3,\"rolling_friction\":0}],"
                 "\"sources\":[{\"species\":\"g\",\"min\":[0.012,0.05,0.05],"
                 "\"max\":[0.012,0.05,0.05],\"count\":1,\"velocity\":[-1,0,0]}],"
                 "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"reflect\"}]",
                 device, h, DEM_E, DEM_NU, e, DEM_RHO, DEM_D, DEM_E, DEM_NU, e);
    } else {
        snprintf(phys, sizeof phys,
                 "\"device\":\"%s\",\"gravity\":\"none\",\"time_step\":%.17g,\"max_particles\":64,"
                 "\"record_interval\":1,\"contact_steps\":100,\"rayleigh_fraction\":1,\"impact_"
                 "speed\":1,"
                 "\"species\":[{\"name\":\"g\",\"method\":\"dem\",\"drag\":\"none\","
                 "\"density\":%g,\"diameter\":%g,\"youngs_modulus\":%g,\"poisson_ratio\":%g,"
                 "\"restitution\":%.17g,\"friction\":0.3,\"rolling_friction\":0}],"
                 "\"sources\":[{\"species\":\"g\",\"min\":[0.044,0.05,0.05],"
                 "\"max\":[0.044,0.05,0.05],\"count\":1,\"velocity\":[0.5,0,0]},"
                 "{\"species\":\"g\",\"min\":[0.056,0.05,0.05],\"max\":[0.056,0.05,0.05],"
                 "\"count\":1,\"velocity\":[-0.5,0,0]}]",
                 device, h, DEM_RHO, DEM_D, DEM_E, DEM_NU, e);
    }
    dem_scene(json, sizeof json, 0.0, 0.1, 0.02, phys, "");
    HemWorld *w = pt_must_build(json);
    void *st = pt_state(w);
    if (!w || !st) {
        hem_world_destroy(w);
        return -1;
    }
    /* The CPU reads the contacts after every step. A report on the GPU reads the store back, so
     * there the steps run unread through the ballistic approach (to 90 % of the analytic time to
     * touch, the gap closing at 1 m/s; the first read must find no contact) and through the
     * contact's middle (from its first step to 90 % of the predicted duration; the read after
     * must find it still open): the contact's first and last steps are still found exactly. */
    const int sparse = strcmp(device, "gpu") == 0;
    double e_model = 0.0, dur = 0.0;
    pt_dem_impact(pt_dem_damping_ratio(e), &e_model, &dur);
    const double gap = wall ? 0.012 - r : 0.012 - DEM_D;
    const long approach = sparse ? (long)(0.9 * gap / 1.0 / h) : 0;
    const long middle = sparse ? (long)(0.9 * *t_hertz * dur / 3.2181 / h) : 0;
    long in = 0, seen = 0, skip = approach, first = 1;
    int rc = 0;
    for (long k = 0; k < 20000; ++k) {
        if (hem_world_step(w, h) != 0) {
            printf("  step failed: %s\n", hem_world_error(w));
            rc = -1;
            break;
        }
        if (skip > 0) {
            --skip;
            in += seen;
            continue;
        }
        PtReport rep;
        if (pt_module_report(st, &rep) != 0 || rep.dem_substeps != 1) {
            rc = -1;
            break;
        }
        const double c = wall ? rep.dem_wall_contacts : rep.dem_contacts;
        if (sparse &&
            ((first && !seen && c > 0.0) || (seen && middle > 0 && in == middle && c <= 0.0))) {
            printf("  contact %s an unread stretch\n", first ? "began in" : "ended in");
            rc = -1;
            break;
        }
        first = 0;
        if (c > 0.0) {
            ++in;
            if (!seen) {
                seen = 1;
                skip = middle > 1 ? middle - 1 : 0;
            }
        } else if (seen) {
            break;
        }
    }
    double xa = 0.0, va = 0.0, xb = 0.0, vb = 0.0;
    if (rc == 0 && wall) {
        rc = dem_grain(st, 0, &xa, &va);
        *e_out = va / 1.0;
    } else if (rc == 0) {
        rc = dem_grain(st, 0, &xa, &va) | dem_grain(st, 1, &xb, &vb);
        *e_out = (vb - va) / 1.0;
    }
    *t_out = (double)in * h;
    hem_world_destroy(w);
    return rc;
}

/* Grains (2 mm, glass-like, modulus `e` Pa, restitution 0.5, friction 0.5, rolling friction
 * 0.05, in still air) poured from a 4 x 4 grid of points 2.5 mm apart at height z0, one grain per
 * point per time_step of 4 ms at 0.6 m/s down (each has moved 1.2 diameters before the next
 * starts there: no overlaps), until `count` (a multiple of 16) are in, onto the floor of a
 * 0.04 m box with reflecting walls under standard gravity; seed 3. */
static inline void dem_cluster_scene(char *out, size_t n, const char *device, int count, double e,
                                     double z0) {
    char src[8192] = "", phys[12288];
    size_t at = 0;
    const double stop = (double)count / (16.0 * 250.0) - 0.002;
    for (int a = 0; a < 4; ++a) {
        for (int b = 0; b < 4; ++b) {
            const double x = 0.01625 + 0.0025 * a, y = 0.01625 + 0.0025 * b;
            at += (size_t)snprintf(src + at, sizeof src - at,
                                   "%s{\"species\":\"bead\",\"min\":[%.17g,%.17g,%.17g],"
                                   "\"max\":[%.17g,%.17g,%.17g],\"rate\":250,\"stop\":%.17g,"
                                   "\"velocity\":[0,0,-0.6],\"velocity_spread\":[0.02,0.02,0],"
                                   "\"size_spread\":0.1}",
                                   at ? "," : "", x, y, z0, x, y, z0, stop);
        }
    }
    snprintf(phys, sizeof phys,
             "\"device\":\"%s\",\"gravity\":\"standard\",\"time_step\":0.004,\"seed\":3,"
             "\"max_particles\":%d,\"record_interval\":0.02,\"impact_speed\":1.2,"
             "\"wall_youngs_modulus\":%.17g,"
             "\"species\":[{\"name\":\"bead\",\"method\":\"dem\",\"density\":2500,"
             "\"diameter\":0.002,\"youngs_modulus\":%.17g,\"restitution\":0.5,\"friction\":0.5,"
             "\"rolling_friction\":0.05}],\"sources\":[%s],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"reflect\"}]",
             device, count, e, e, src);
    dem_scene(out, n, 0.0, 0.04, 0.0025, phys, "");
}

#endif
