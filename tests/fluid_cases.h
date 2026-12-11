/*
 * Flow cases shared by the CPU tests (tests/unit/test_fluid.c) and the GPU tests
 * (tests/gpu/test_gpu_fluid.c): scenes run through the world engine and the analytic and
 * published solutions they are checked against. Each case takes the device ("cpu" or "gpu").
 */
#ifndef HEM_TEST_FLUID_CASES_H
#define HEM_TEST_FLUID_CASES_H

#include "hem_test.h"

#include "fluid/fluid.h"
#include "hem/hem.h"
#include "hem/world.h"
#include "world/modules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FL_PI 3.14159265358979323846

static inline HemWorld *fl_build(const char *json, char *err, size_t n) {
    HemScene s;
    if (hem_scene_parse_json(json, &s, err, n) != 0) {
        return NULL;
    }
    HemWorld *w = hem_world_from_scene(&s, err, n);
    hem_scene_free(&s);
    return w;
}

static inline HemWorld *fl_must_build(const char *json) {
    char err[1024] = "";
    HemWorld *w = fl_build(json, err, sizeof err);
    if (!w) {
        printf("  world refused: %s\n", err);
    }
    CHECK(w != NULL);
    return w;
}

/* The fluid module named `name` (its state). */
static inline void *fl_state(HemWorld *w, const char *name) {
    char f[96];
    snprintf(f, sizeof f, "%s.u", name);
    const int fi = hem_world_find_field(w, f);
    HemFieldInfo info;
    if (fi < 0 || hem_world_field_info(w, fi, &info) != 0) {
        return NULL;
    }
    return hem_world_module_state(w, info.module);
}

/* Run until time t in windows of `window` seconds. 0 on success. */
static inline int fl_run(HemWorld *w, double t, double window) {
    while (hem_world_time(w) < t * (1.0 - 1e-12)) {
        const double left = t - hem_world_time(w);
        if (hem_world_step(w, left < window ? left : window) != 0) {
            printf("  step failed: %s\n", hem_world_error(w));
            return -1;
        }
    }
    return 0;
}

/* Velocity component `comp` (m/s) of cell (i, j, k) of the module's region. */
static inline double fl_u(HemWorld *w, const char *name, int comp, unsigned i, unsigned j,
                          unsigned k) {
    char f[96];
    snprintf(f, sizeof f, "%s.u", name);
    const int fi = hem_world_find_field(w, f);
    HemFieldInfo info;
    if (fi < 0 || hem_world_field_info(w, fi, &info) != 0) {
        return NAN;
    }
    const float *d = hem_world_field_data(w, fi);
    const size_t n = info.count[0] * info.count[1] * info.count[2];
    return d[(size_t)comp * n + i + info.count[0] * (j + info.count[1] * k)];
}

/* An example scene with its fluid module `module` on the CPU (unit tests leave the GPU to the
 * GPU tests: a driver's own allocations would show as leaks). 0 on success. */
static inline int fl_load_example_cpu(const char *path, const char *module, HemScene *s) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("  cannot read %s\n", path);
        return -1;
    }
    char *text = (char *)calloc(1u << 20, 1);
    const size_t n = text ? fread(text, 1, (1u << 20) - 1, f) : 0;
    fclose(f);
    char err[1024] = "", where[128];
    snprintf(where, sizeof where, "physics/%s/device", module);
    char *json = n ? hem_scene_json_set(text, where, "\"cpu\"", err, sizeof err) : NULL;
    free(text);
    const int rc = json ? hem_scene_parse_json(json, s, err, sizeof err) : -1;
    if (rc != 0) {
        printf("  %s: %s\n", path, err);
    }
    hem_world_free(json);
    return rc;
}

/* An example scene with edits applied: `edits` holds path, value pairs (JSON values), ended by
 * NULL. 0 on success. */
static inline int fl_load_example_edits(const char *path, const char *const *edits, HemScene *s) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("  cannot read %s\n", path);
        return -1;
    }
    char *json = (char *)calloc(1u << 20, 1);
    const size_t n = json ? fread(json, 1, (1u << 20) - 1, f) : 0;
    fclose(f);
    char err[1024] = "";
    for (int i = 0; n && json && edits && edits[i]; i += 2) {
        char *next = hem_scene_json_set(json, edits[i], edits[i + 1], err, sizeof err);
        if (json) {
            free(json); /* the first buffer is ours; the next ones the world's */
        }
        json = NULL;
        if (!next) {
            printf("  %s: %s: %s\n", path, edits[i], err);
            return -1;
        }
        json = (char *)calloc(strlen(next) + 1, 1);
        if (json) {
            memcpy(json, next, strlen(next) + 1);
        }
        hem_world_free(next);
    }
    const int rc = json ? hem_scene_parse_json(json, s, err, sizeof err) : -1;
    if (rc != 0) {
        printf("  %s: %s\n", path, err);
    }
    free(json);
    return rc;
}

/* ------------------------------------------------------------------ scenes */

/* A channel between two walls at y = 0 and y = H (H = ny cells of dx), periodic along x and z,
 * driven by a body force g along x (or by a moving wall at y = H when lid > 0): plane
 * Poiseuille or Couette flow. The fluid has density 1000 and kinematic viscosity nu. */
static inline void fl_channel_scene(char *buf, size_t size, const char *device, int ny, double dx,
                                    double nu, double g, double lid, double dt,
                                    const char *extra_bc, const char *extra) {
    snprintf(
        buf, size,
        "{\"schema_version\":2,\"name\":\"channel\",\"domain\":{\"min\":0,\"max\":1,"
        "\"cell\":0.1},\"time\":{\"steps\":1},"
        "\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
        "\"viscosity\":%.17g}}],"
        "\"regions\":[{\"name\":\"ch\",\"min\":[0,0,0],\"max\":[%.17g,%.17g,%.17g],"
        "\"cell\":%.17g}],"
        "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"ch\","
        "\"background\":\"oil\",\"device\":\"%s\",\"time_step\":%.17g,"
        "\"body_force\":[%.17g,0,0],\"velocity_scale\":0.01,"
        "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},"
        "{\"where\":\"xmax\",\"type\":\"periodic\"},"
        "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":\"periodic\"},"
        "{\"where\":\"ymax\",\"type\":\"wall\",\"velocity\":[%.17g,0,0]}%s]%s}]}",
        1000.0 * nu, dx, ny * dx, dx, dx, device, dt, g, lid, extra_bc ? extra_bc : "",
        extra ? extra : "");
}

/* Largest error of the channel's profile against u(y) (m/s), relative to the largest |u(y)|. */
static inline double fl_profile_error(HemWorld *w, int ny, double dx,
                                      double (*exact)(double y, const double *p),
                                      const double *par) {
    double e = 0.0, peak = 0.0;
    for (int j = 0; j < ny; ++j) {
        const double y = (j + 0.5) * dx;
        const double ue = exact(y, par);
        const double un = fl_u(w, "fl", 0, 0, (unsigned)j, 0);
        e = fmax(e, fabs(un - ue));
        peak = fmax(peak, fabs(ue));
    }
    return peak > 0.0 ? e / peak : INFINITY;
}

static inline double fl_poiseuille(double y, const double *p) {
    /* p: g, nu, H */
    return p[0] / (2.0 * p[1]) * y * (p[2] - y);
}

/* Plane Poiseuille flow with walls at y = 0 and H = 16 cells: the largest error of the steady
 * profile, relative to the centre velocity, for a collision model and lattice. */
static inline double fl_poiseuille_error(const char *device, const char *extra) {
    const int ny = 16;
    const double dx = 1e-3, nu = 1e-4, H = ny * dx, umax = 0.01;
    const double g = 8.0 * nu * umax / (H * H);
    static char json[8192];
    fl_channel_scene(json, sizeof json, device, ny, dx, nu, g, 0.0, 1e-3, NULL, extra);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return INFINITY;
    }
    /* 12 viscous times H^2 / (pi^2 nu): the slowest mode is down by e^-12 */
    const double par[3] = {g, nu, H};
    double e = fl_run(w, 12.0 * H * H / (FL_PI * FL_PI * nu), 0.25) == 0
                   ? fl_profile_error(w, ny, dx, fl_poiseuille, par)
                   : INFINITY;
    hem_world_destroy(w);
    return e;
}

/* Flow past a circular cylinder of diameter D = 10 cells at Re 100 in a channel 20 D long and
 * 10 D wide (free-slip sides), periodic across (2D), started from rest with the inflow ramped
 * up. The cylinder sits half a cell (5 % of D) off the channel's centre line, so it sheds without
 * waiting for noise, and centred on a cell, so the lattice is symmetric about it: 0.2 cells off
 * that symmetry, ten cells to the diameter give a mean lift coefficient of 0.11 (its sign
 * follows the offset's), a resolution effect, not the flow's. `offset` is in diameters. */
static inline void fl_cylinder_scene_ex(char *buf, size_t size, const char *device, double t_avg,
                                        double offset, const char *wall) {
    const double D = 0.1, dx = 0.01, U = 1.0, nu = U * D / 100.0;
    snprintf(
        buf, size,
        "{\"schema_version\":2,\"name\":\"cylinder\",\"domain\":{\"min\":0,\"max\":1,"
        "\"cell\":0.1},\"time\":{\"steps\":1},"
        "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
        "\"viscosity\":%.17g}},{\"name\":\"steel\",\"eps_r\":1}],"
        "\"objects\":[{\"name\":\"cyl\",\"type\":\"cylinder\",\"material\":\"steel\","
        "\"center\":[%.17g,%.17g,-1],\"radius\":%.17g,\"height\":2,\"axis\":\"z\"}],"
        "\"regions\":[{\"name\":\"tunnel\",\"min\":[0,0,0],\"max\":[%.17g,%.17g,%.17g],"
        "\"cell\":%.17g}],"
        "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"tunnel\","
        "\"background\":\"fl\",\"device\":\"%s\",\"collision\":\"regularized\","
        "\"average_start\":%.17g,\"sample_interval\":%.17g,\"length_scale\":0.1,"
        "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"velocity\",\"velocity\":[%.17g,0,0],"
        "\"ramp_time\":%.17g},{\"where\":\"xmax\",\"type\":\"pressure\"},"
        "{\"where\":\"ymin\",\"type\":\"symmetry\"},{\"where\":\"ymax\",\"type\":\"symmetry\"},"
        "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":\"periodic\"}%s],"
        "\"forces\":[{\"name\":\"drag\",\"entity\":\"cyl\"}]}]}",
        nu, 5.0 * D, 5.0 * D + offset * D, 0.5 * D, 20.0 * D, 10.0 * D, dx, dx, device, t_avg,
        0.02 * D / U, U, 2.0 * D / U, wall);
}
static inline void fl_cylinder_scene(char *buf, size_t size, const char *device, double t_avg) {
    fl_cylinder_scene_ex(buf, size, device, t_avg, 0.05, "");
}

/* St and the mean Cd of the cylinder after `t_end` (s); D / U = 0.1 s. 0 on success. */
static inline int fl_cylinder_ex(const char *device, double offset, const char *wall, double *st,
                                 double *cd, double *cl) {
    static char json[8192];
    /* the small offset starts the shedding slowly: by 100 D / U the street is periodic, and
     * the means are taken over whole periods from there to 160 D / U */
    const double t_avg = 10.0, t_end = 16.0;
    fl_cylinder_scene_ex(json, sizeof json, device, t_avg, offset, wall);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return -1;
    }
    int rc = fl_run(w, t_end, 0.5);
    FlReport r;
    memset(&r, 0, sizeof r);
    if (rc == 0 && fl_module_report(fl_state(w, "fl"), &r) == 0 && r.nforce == 1) {
        *st = r.force[0].strouhal;
        *cd = r.force[0].cd;
        *cl = r.force[0].cl;
        printf("  cylinder at Re %.1f on the %s: St %.4f, mean Cd %.4f, mean Cl %.4f (tau %.4f, "
               "%ld steps, %zu samples)\n",
               r.reynolds, device, *st, *cd, *cl, r.tau, r.steps, r.samples);
    } else {
        rc = -1;
    }
    hem_world_destroy(w);
    return rc;
}
static inline int fl_cylinder(const char *device, double *st, double *cd, double *cl) {
    return fl_cylinder_ex(device, 0.05, "", st, cd, cl);
}

/* A busy scene that uses most of the module at once: an inlet with a parabolic profile and a
 * ramp, a pressure outlet, a wall with a wall function, a symmetry face, a curved body
 * (Bouzidi) that also spins, a staircase box, WALE turbulence, a body force, probes, forces and
 * planes. */
static inline void fl_busy_scene(char *buf, size_t size, const char *device, const char *lattice,
                                 const char *collision, const char *turbulence) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"busy\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"water2\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
             "\"viscosity\":0.02}},{\"name\":\"steel\",\"eps_r\":1}],"
             "\"objects\":[{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"steel\","
             "\"center\":[0.012,0.0081,0.0079],\"radius\":0.0031},"
             "{\"name\":\"step\",\"type\":\"box\",\"material\":\"steel\","
             "\"min\":[0.022,0,0],\"max\":[0.026,0.004,0.016]}],"
             "\"regions\":[{\"name\":\"duct\",\"min\":[0,0,0],\"max\":[0.032,0.016,0.016],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"duct\","
             "\"background\":\"water2\",\"device\":\"%s\",\"lattice\":\"%s\","
             "\"collision\":\"%s\",\"turbulence\":\"%s\","
             "\"body_force\":[0,0,-0.5],\"initial_velocity\":[0.02,0,0],"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"velocity\",\"velocity\":[0.1,0,0],"
             "\"profile\":\"parabolic\",\"ramp_time\":0.002},"
             "{\"where\":\"xmax\",\"type\":\"pressure\",\"pressure\":1},"
             "{\"where\":\"ymin\",\"type\":\"wall\",\"wall_function\":\"log\"},"
             "{\"where\":\"zmax\",\"type\":\"symmetry\"},"
             "{\"where\":\"surface\",\"entity\":\"ball\",\"type\":\"wall\","
             "\"angular_velocity\":[0,0,20]},"
             "{\"where\":\"surface\",\"entity\":\"step\",\"type\":\"wall\","
             "\"interpolation\":\"bounce_back\"}],"
             "\"forces\":[{\"name\":\"ball\",\"entity\":\"ball\"},"
             "{\"name\":\"all\"}],"
             "\"probes\":[{\"name\":\"a\",\"position\":[0.018,0.0083,0.0077]},"
             "{\"name\":\"b\",\"position\":[0.029,0.012,0.004]}],"
             "\"planes\":[{\"name\":\"in\",\"axis\":\"x\",\"position\":0.003},"
             "{\"name\":\"out\",\"axis\":\"x\",\"position\":0.030}]}]}",
             device, lattice, collision, turbulence);
}

/* ------------------------------------------------------------------ heat */

/* Natural convection in a square cavity of n cells (1 mm each): the wall at x = 0 at 305 K, the
 * one at x = L at 295 K, insulated top and bottom, gravity -g along y from the environment. The
 * fluid (Pr 0.71, beta 1e-3 / K) is chosen so the Rayleigh number is ra. *alpha gets its
 * thermal diffusivity. */
static inline void fl_heat_cavity_scene(char *buf, size_t size, const char *device, int n,
                                        double ra, double g, double *alpha, const char *extra) {
    const double L = n * 1e-3, beta = 1e-3, dT = 10.0, pr = 0.71;
    const double nual = g * beta * dT * L * L * L / ra;
    const double a = sqrt(nual / pr), nu = pr * a;
    *alpha = a;
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"cavity\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
             "\"viscosity\":%.17g,\"expansion\":%.17g},\"thermal\":{\"conductivity\":%.17g,"
             "\"heat_capacity\":1000}}],"
             "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[0,%.17g,0]}},"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[%.17g,%.17g,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"fl\",\"device\":\"%s\",\"thermal\":\"boussinesq\","
             "\"temperature\":300,\"velocity_scale\":%.17g,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"wall\",\"thermal\":\"temperature\","
             "\"temperature\":305},{\"where\":\"xmax\",\"type\":\"wall\",\"thermal\":"
             "\"temperature\",\"temperature\":295},{\"where\":\"zmin\",\"type\":\"periodic\"},"
             "{\"where\":\"zmax\",\"type\":\"periodic\"}]%s}]}",
             nu, beta, 1000.0 * a, -g, L, L, device, sqrt(g * beta * dT * L), extra ? extra : "");
}

/* The cavity's mean Nusselt number from its fields: the heat flux u T - alpha dT/dx across each
 * vertical line of cell faces inside the cavity, over alpha dT, averaged over the lines. */
static inline double fl_cavity_nusselt(HemWorld *w, const char *name, int nx, int ny, double dx,
                                       double alpha, double dT) {
    char fu[96], ft[96];
    snprintf(fu, sizeof fu, "%s.u", name);
    snprintf(ft, sizeof ft, "%s.T", name);
    const int iu = hem_world_find_field(w, fu), it = hem_world_find_field(w, ft);
    if (iu < 0 || it < 0) {
        return NAN;
    }
    const float *u = hem_world_field_data(w, iu), *T = hem_world_field_data(w, it);
    double nu = 0.0;
    for (int i = 0; i + 1 < nx; ++i) {
        double q = 0.0;
        for (int j = 0; j < ny; ++j) {
            const size_t a = (size_t)i + (size_t)nx * (size_t)j, b = a + 1;
            const double uf = 0.5 * ((double)u[a] + (double)u[b]);
            const double tf = 0.5 * ((double)T[a] + (double)T[b]) - 300.0;
            q += (uf * tf - alpha * ((double)T[b] - (double)T[a]) / dx) * dx;
        }
        nu += q / (alpha * dT);
    }
    return nu / (nx - 1);
}

/* Run the cavity at Rayleigh number ra and gravity g for `diff` of its diffusion times L^2 /
 * alpha; its Nusselt number. */
static inline double fl_heat_cavity(const char *device, int n, double ra, double g, double diff) {
    static char json[8192];
    double alpha = 0.0;
    fl_heat_cavity_scene(json, sizeof json, device, n, ra, g, &alpha, NULL);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return NAN;
    }
    const double L = n * 1e-3;
    const double t = diff * L * L / alpha;
    double nu = NAN;
    if (fl_run(w, t, t / 40.0) == 0) {
        nu = fl_cavity_nusselt(w, "fl", n, n, 1e-3, alpha, 10.0);
    }
    hem_world_destroy(w);
    return nu;
}

#endif
