/*
 * Heat conduction cases shared by the CPU tests (tests/unit/test_heat.c) and the GPU tests
 * (tests/gpu/test_gpu_heat.c): scenes, runs through the world engine, and their checks. Each
 * case takes the device ("cpu" or "gpu").
 */
#ifndef HEM_TEST_HEAT_CASES_H
#define HEM_TEST_HEAT_CASES_H

#include "hem_test.h"

#include "heat/heat.h"
#include "hem/hem.h"
#include "hem/world.h"
#include "world/modules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline HemWorld *heat_build(const char *json, char *err, size_t n) {
    HemScene s;
    if (hem_scene_parse_json(json, &s, err, n) != 0) {
        return NULL;
    }
    HemWorld *w = hem_world_from_scene(&s, err, n);
    hem_scene_free(&s);
    return w;
}

static inline HemWorld *heat_must_build(const char *json) {
    char err[1024] = "";
    HemWorld *w = heat_build(json, err, sizeof err);
    if (!w) {
        printf("  world refused: %s\n", err);
    }
    CHECK(w != NULL);
    return w;
}

static inline int heat_steps(HemWorld *w, double dt, int n) {
    for (int i = 0; i < n; ++i) {
        if (hem_world_step(w, dt) != 0) {
            printf("  step failed: %s\n", hem_world_error(w));
            return -1;
        }
    }
    return 0;
}

static inline const float *heat_temperature(HemWorld *w, const char *field) {
    return hem_world_field_data(w, hem_world_find_field(w, field));
}

static inline float *heat_snapshot(HemWorld *w, size_t *count) {
    HemFieldInfo fi;
    const int f = hem_world_find_field(w, "heat.T");
    hem_world_field_info(w, f, &fi);
    float *c = (float *)malloc(fi.values * sizeof(float));
    if (c) {
        memcpy(c, hem_world_field_data(w, f), fi.values * sizeof(float));
    }
    *count = fi.values;
    return c;
}

/* ------------------------------------------------------------------ erfc slab */

#define HEAT_SLAB_K   50.0
#define HEAT_SLAB_RHO 7800.0
#define HEAT_SLAB_CP  500.0

/* Largest |T - erfc solution| (K) of a 0.1 m steel slab of n cells whose face x = 0 is held
 * 100 K above the initial 300 K, after t seconds of windows dt. */
static inline double heat_erfc_error(int n, const char *scheme, const char *device, double dt,
                                     double t) {
    char json[2048];
    const double h = 0.1 / n;
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"slab\",\"domain\":{\"min\":0,\"max\":0.1,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"steel\",\"eps_r\":1,\"thermal\":{\"density\":%g,"
             "\"conductivity\":%g,\"heat_capacity\":%g}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.1,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"steel\",\"scheme\":\"%s\",\"device\":\"%s\","
             "\"initial_temperature\":300,\"tolerance\":%g,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"temperature\","
             "\"temperature\":400}]}]}",
             HEAT_SLAB_RHO, HEAT_SLAB_K, HEAT_SLAB_CP, h, h, h, scheme, device,
             strcmp(device, "gpu") == 0 ? 1e-6 : 1e-12);
    HemWorld *w = heat_must_build(json);
    if (!w) {
        return INFINITY;
    }
    const int windows = (int)floor(t / dt + 0.5);
    double err = INFINITY;
    if (heat_steps(w, dt, windows) == 0) {
        const float *T = heat_temperature(w, "heat.T");
        const double alpha = HEAT_SLAB_K / (HEAT_SLAB_RHO * HEAT_SLAB_CP);
        err = 0.0;
        for (int i = 0; i < n; ++i) {
            const double x = (i + 0.5) * h;
            const double ex = 400.0 + (300.0 - 400.0) * erf(x / (2.0 * sqrt(alpha * t)));
            err = fmax(err, fabs(T[i] - ex));
        }
    }
    hem_world_destroy(w);
    return err;
}

/* ------------------------------------------------------------------ a small board */

/* An aluminium chip on a circuit-board block: an own source in the chip, a coupled uniform
 * source, a contact resistance, convection and radiation everywhere, a fixed temperature
 * below and a heat flux out of one side. */
static inline void heat_board_scene(char *buf, size_t size, const char *scheme, const char *device,
                                    double cell) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"board\",\"domain\":{\"min\":0,\"max\":0.06,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"al\",\"eps_r\":1,\"thermal\":{\"density\":2700,"
             "\"conductivity\":200,\"heat_capacity\":900,\"emissivity\":0.3}},"
             "{\"name\":\"pcb\",\"eps_r\":4,\"thermal\":{\"density\":1850,\"conductivity\":0.3,"
             "\"heat_capacity\":1100,\"emissivity\":0.9}}],"
             "\"objects\":[{\"name\":\"chip\",\"type\":\"box\",\"material\":\"al\","
             "\"min\":[0.02,0.02,0.02],\"max\":[0.04,0.04,0.03]}],"
             "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":[0.06,0.05,0.04],\"cell\":%g}],"
             "\"physics\":[{\"name\":\"q\",\"kind\":\"source\",\"region\":\"r\","
             "\"power_density\":2e4},"
             "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\",\"background\":\"pcb\","
             "\"scheme\":\"%s\",\"device\":\"%s\",\"initial_temperature\":300,"
             "\"tolerance\":%g,"
             "\"sources\":[{\"entity\":\"chip\",\"power\":5}],"
             "\"contacts\":[{\"a\":\"chip\",\"b\":\"pcb\",\"resistance\":1e-4}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"convection_radiation\",\"h\":15,"
             "\"ambient\":290,\"radiation_temperature\":250},{\"where\":\"zmin\","
             "\"type\":\"temperature\",\"temperature\":310},{\"where\":\"xmax\","
             "\"type\":\"flux\",\"flux\":-200}]}],"
             "\"couplings\":[{\"from\":\"q.q\",\"to\":\"heat.source\","
             "\"transfer\":\"conservative\"}]}",
             cell, scheme, device, strcmp(device, "gpu") == 0 ? 1e-6 : 1e-13);
}

/* Run the board; the energy balance in - lost - stored (J) and its scale. */
static inline double heat_board_balance(const char *scheme, const char *device, double dt,
                                        int windows, double *scale) {
    char json[8192];
    heat_board_scene(json, sizeof json, scheme, device, 0.01);
    HemWorld *w = heat_must_build(json);
    double bal = INFINITY;
    *scale = 1.0;
    if (w && heat_steps(w, dt, windows) == 0) {
        HemModuleStats st;
        HemCouplingStats cs;
        HeatReport rep;
        hem_world_module_stats(w, 1, &st);
        hem_world_coupling_stats(w, 0, &cs);
        heat_module_report(hem_world_module_state(w, 1), &rep);
        bal = st.energy_in - st.energy_lost - st.energy_stored;
        *scale = fabs(st.energy_in) + fabs(st.energy_lost) + fabs(st.energy_stored);
        const double own = 5.0 * dt * windows;
        printf("  budget %s on the %s: in %.6f J (own %.3f, coupled %.6f), lost %.6f J, stored "
               "%.6f J, balance %.2e J; T %.2f .. %.2f K\n",
               scheme, device, st.energy_in, own, cs.energy_received, st.energy_lost,
               st.energy_stored, bal, rep.t_min, rep.t_max);
        CHECK_NEAR(st.energy_in, own + cs.energy_received, 1e-6 * st.energy_in);
        CHECK(rep.on_gpu == (strcmp(device, "gpu") == 0));
    }
    hem_world_destroy(w);
    return bal;
}

/* ------------------------------------------------------------------ checkpoints */

/* Temperature-dependent conductivity and capacity, re-evaluated as T moves. */
static const char *const k_heat_varying =
    "{\"schema_version\":2,\"name\":\"cp\",\"domain\":{\"min\":0,\"max\":0.05,\"cell\":0.01},"
    "\"time\":{\"steps\":1},"
    "\"materials\":[{\"name\":\"m\",\"eps_r\":1,\"thermal\":{\"density\":2000,"
    "\"conductivity\":{\"T\":[250,450],\"value\":[60,20]},\"heat_capacity\":{\"T\":[250,450],"
    "\"value\":[700,1100]},\"emissivity\":0.7}}],"
    "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":[0.05,0.04,0.03],\"cell\":0.005}],"
    "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\",\"background\":\"m\","
    "\"scheme\":\"crank_nicolson\",\"device\":\"%s\",\"property_update\":0.25,"
    "\"sources\":[{\"power\":40}],"
    "\"boundaries\":[{\"where\":\"all\",\"type\":\"convection_radiation\",\"h\":8}]}]}";

/* 0 when a restored run and a fresh run both match a first run bit for bit. */
static inline int heat_checkpoint_case(const char *device) {
    char json[4096];
    snprintf(json, sizeof json, k_heat_varying, device);
    HemWorld *a = heat_must_build(json), *b = heat_must_build(json), *c = NULL;
    void *mid = NULL;
    size_t n = 0, count = 0;
    float *ta = NULL, *tb = NULL, *tc = NULL;
    int ok = a && b && heat_steps(a, 5.0, 6) == 0 && hem_world_save_memory(a, &mid, &n) == 0 &&
             heat_steps(a, 5.0, 6) == 0;
    if (ok) {
        ta = heat_snapshot(a, &count);
        ok = ta && heat_steps(b, 5.0, 12) == 0;
    }
    if (ok) {
        tb = heat_snapshot(b, &count);
        c = heat_must_build(json);
        ok = tb && c && hem_world_load_memory(c, mid, n) == 0 && heat_steps(c, 5.0, 6) == 0;
    }
    if (ok) {
        tc = heat_snapshot(c, &count);
    }
    const int same_fresh = ok && tb && memcmp(ta, tb, count * sizeof(float)) == 0;
    int same_restored = ok && tc && memcmp(ta, tc, count * sizeof(float)) == 0;
    if (ok) {
        HemModuleStats sa, sc;
        hem_world_module_stats(a, 0, &sa);
        hem_world_module_stats(c, 0, &sc);
        same_restored &= sa.energy_lost == sc.energy_lost && sa.energy_in == sc.energy_in &&
                         sa.energy_stored == sc.energy_stored;
    }
    double lo = 1e9, hi = 0.0;
    for (size_t q = 0; ta && q < count; ++q) {
        lo = fmin(lo, ta[q]);
        hi = fmax(hi, ta[q]);
    }
    printf("  checkpoint on the %s: T %.3f .. %.3f K after 60 s; a fresh run is %s, a restored "
           "run is %s\n",
           device, lo, hi, same_fresh ? "identical" : "DIFFERENT",
           same_restored ? "identical" : "DIFFERENT");
    hem_world_free(mid);
    free(ta);
    free(tb);
    free(tc);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
    return same_fresh && same_restored && hi > lo ? 0 : -1;
}

/* Melting of a solid at its melting point by a hotter face (the Stefan problem): the front is
 * at s = 2 lambda sqrt(alpha t), lambda exp(lambda^2) erf(lambda) = St / sqrt(pi), St = cp (Ts -
 * Tm) / L. Returns the relative error of the front after an hour; checks the energy budget. */
static inline double heat_stefan_case(const char *scheme, double window, const char *device) {
    /* solver tolerances a float solve can reach (T - T0 is stored in float); the checks on the
     * front are the same on both devices */
    const int gpu = strcmp(device, "gpu") == 0;
    const double k = 0.2, rho = 800.0, cp = 2000.0, L = 2e5, tm = 300.0, ts = 310.0;
    const double mushy = 0.5, h = 0.00025, t = 3600.0;
    const int n = 80;
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"stefan\",\"domain\":{\"min\":0,\"max\":0.02,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"wax\",\"eps_r\":2,\"thermal\":{\"density\":%g,"
             "\"conductivity\":%g,\"heat_capacity\":%g},\"phase_change\":{\"melting_point\":%g,"
             "\"latent_fusion\":%g}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[%g,%g,%g],\"cell\":%g}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"wax\",\"scheme\":\"%s\",\"device\":\"%s\",\"mushy_range\":%g,"
             "\"initial_temperature\":%g,\"tolerance\":%g,\"newton_tolerance\":%g,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"temperature\",\"temperature\":%g}]}]}",
             rho, k, cp, tm, L, n * h, h, h, h, scheme, device, mushy, tm - 0.5 * mushy,
             gpu ? 1e-6 : 1e-12, gpu ? 1e-4 : 1e-7, ts);
    HemWorld *w = heat_must_build(json);
    double rel = INFINITY;
    if (w && heat_steps(w, window, (int)(t / window + 0.5)) == 0) {
        HeatReport rep;
        HemModuleStats st;
        heat_module_report(hem_world_module_state(w, 0), &rep);
        hem_world_module_stats(w, 0, &st);
        const double front = rep.liquid_fraction * n * h;
        const double st_n = cp * (ts - tm) / L;
        double lo = 1e-6, hi = 3.0;
        for (int i = 0; i < 200; ++i) {
            const double mid = 0.5 * (lo + hi);
            if (mid * exp(mid * mid) * erf(mid) < st_n / sqrt(3.14159265358979323846)) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        const double exact = 2.0 * lo * sqrt(k / (rho * cp) * t);
        rel = (front - exact) / exact;
        printf(
            "  Stefan problem, %s on the %s: front %.4f mm after 1 h, exact %.4f mm (lambda %.5f), "
            "relative error %.2e; %d Newton iterations in the last step; stored %.4f J, "
            "lost %.4f J\n",
            scheme, device, front * 1e3, exact * 1e3, lo, rel, rep.last.newton, st.energy_stored,
            st.energy_lost);
        /* the latent heat is in the budget: what came in through the face is stored */
        CHECK(fabs(st.energy_stored + st.energy_lost) <
              (strcmp(device, "gpu") == 0 ? 1e-4 : 1e-6) * st.energy_stored);
    }
    hem_world_destroy(w);
    return rel;
}

/* ------------------------------------------------------------------ radiation exchange */

/* Two infinite gray plates (x and y periodic), the outer faces held at 1000 K and 500 K:
 * q = sigma (T1^4 - T2^4) / (1/eps1 + 1/eps2 - 1) between the facing surfaces. */
static inline void heat_plates_case(const char *device) {
    /* solver tolerances a float solve can reach; the checks are the same on both devices */
    const int gpu = strcmp(device, "gpu") == 0;
    const double k = 50.0, h = 0.001, e1 = 0.8, e2 = 0.5;
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"plates\",\"domain\":{\"min\":0,\"max\":0.01,"
             "\"cell\":0.001},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"a\",\"eps_r\":1,\"thermal\":{\"density\":3000,"
             "\"conductivity\":%g,\"heat_capacity\":500,\"emissivity\":%g}},{\"name\":\"b\","
             "\"eps_r\":1,\"thermal\":{\"density\":3000,\"conductivity\":%g,\"heat_capacity\":500,"
             "\"emissivity\":%g}}],"
             "\"objects\":[{\"name\":\"A\",\"type\":\"box\",\"material\":\"a\",\"min\":[0,0,0],"
             "\"max\":[0.004,0.004,0.002]},{\"name\":\"B\",\"type\":\"box\",\"material\":\"b\","
             "\"min\":[0,0,0.008],\"max\":[0.004,0.004,0.01]}],"
             "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":[0.004,0.004,0.01],\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"scheme\":\"steady\",\"device\":\"%s\",\"initial_temperature\":750,"
             "\"tolerance\":%g,\"newton_tolerance\":%g,\"newton_iterations\":200,"
             "\"exchange_rays\":4096,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":\"xmax\","
             "\"type\":\"periodic\"},{\"where\":\"ymin\",\"type\":\"periodic\"},{\"where\":"
             "\"ymax\",\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":\"temperature\","
             "\"temperature\":1000},{\"where\":\"zmax\",\"type\":\"temperature\","
             "\"temperature\":500},{\"where\":\"surface\",\"type\":\"exchange\"}]}]}",
             k, e1, k, e2, device, gpu ? 1e-6 : 1e-13, gpu ? 1e-3 : 1e-7);
    HemWorld *w = heat_must_build(json);
    if (!w || heat_steps(w, 1.0, 1) != 0) {
        hem_world_destroy(w);
        CHECK(0);
        return;
    }
    const float *T = heat_temperature(w, "heat.T");
    /* averages over the 16 columns: cells 0, 1 (plate A) and 8, 9 (plate B) along z */
    const size_t layer = 16;
    double t1 = 0.0, t2 = 0.0, q_in = 0.0, q_out = 0.0;
    for (size_t c = 0; c < layer; ++c) {
        t1 += pow(T[1 * layer + c], 4.0) / layer;
        t2 += pow(T[8 * layer + c], 4.0) / layer;
        q_in += k * (1000.0 - T[c]) / (0.5 * h) / layer;
        q_out += k * (T[9 * layer + c] - 500.0) / (0.5 * h) / layer;
    }
    t1 = pow(t1, 0.25);
    t2 = pow(t2, 0.25);
    const double q_rad = HEAT_SIGMA * (pow(t1, 4.0) - pow(t2, 4.0)) / (1.0 / e1 + 1.0 / e2 - 1.0);
    printf("  parallel plates on the %s: surfaces %.3f K and %.3f K; conducted in %.1f W/m^2, out "
           "%.1f W/m^2, "
           "radiated (analytic at those temperatures) %.1f W/m^2\n",
           device, t1, t2, q_in, q_out, q_rad);
    CHECK(fabs(q_in - q_rad) < 2e-3 * q_rad);
    CHECK(fabs(q_out - q_rad) < 2e-3 * q_rad);
    hem_world_destroy(w);
}

/* A black sphere heated inside a gray spherical cavity in a cooled block:
 * P = sigma A1 (T1^4 - T2^4) / (1/eps1 + (A1/A2)(1/eps2 - 1)). The relative difference of
 * that exchange at the temperatures reached from the power, on cells of `cell`. */
static inline double heat_sphere_case(double cell, const char *device) {
    /* solver tolerances a float solve can reach; the checks are the same on both devices */
    const int gpu = strcmp(device, "gpu") == 0;
    const double r1 = 0.03, r2 = 0.08, e2 = 0.5, power = 50.0;
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"spheres\",\"domain\":{\"min\":-0.1,\"max\":0.1,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"shell\",\"eps_r\":1,\"thermal\":{\"density\":2700,"
             "\"conductivity\":200,\"heat_capacity\":900,\"emissivity\":%g}},{\"name\":\"core\","
             "\"eps_r\":1,\"thermal\":{\"density\":8900,\"conductivity\":400,\"heat_capacity\":385,"
             "\"emissivity\":1}},{\"name\":\"void\",\"eps_r\":1}],"
             "\"objects\":[{\"name\":\"cavity\",\"type\":\"sphere\",\"material\":\"void\","
             "\"center\":[0,0,0],\"radius\":%g},{\"name\":\"core\",\"type\":\"sphere\","
             "\"material\":\"core\",\"center\":[0,0,0],\"radius\":%g}],"
             "\"regions\":[{\"name\":\"r\",\"min\":-0.1,\"max\":0.1,\"cell\":%g}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"shell\",\"scheme\":\"steady\",\"device\":\"%s\","
             "\"initial_temperature\":400,\"tolerance\":%g,\"newton_tolerance\":%g,"
             "\"newton_iterations\":200,\"exchange_rays\":2000,"
             "\"sources\":[{\"entity\":\"core\",\"power\":%g}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"temperature\",\"temperature\":300},"
             "{\"where\":\"surface\",\"type\":\"exchange\"}]}]}",
             e2, r2, r1, cell, device, gpu ? 1e-6 : 1e-10, gpu ? 1e-3 : 1e-5, power);
    HemWorld *w = heat_must_build(json);
    if (!w || heat_steps(w, 1.0, 1) != 0) {
        hem_world_destroy(w);
        CHECK(0);
        return INFINITY;
    }
    void *st = hem_world_module_state(w, 0);
    const double hc = 0.5 * cell;
    const double c[3] = {hc, hc, hc}, wall[3] = {r2 + 1.2 * cell, hc, hc};
    const double t1 = heat_module_probe(st, c), t2 = heat_module_probe(st, wall);
    const double a1 = 4.0 * 3.14159265358979323846 * r1 * r1,
                 a2 = 4.0 * 3.14159265358979323846 * r2 * r2;
    const double want =
        HEAT_SIGMA * a1 * (pow(t1, 4.0) - pow(t2, 4.0)) / (1.0 + (a1 / a2) * (1.0 / e2 - 1.0));
    HeatReport rep;
    heat_module_report(st, &rep);
    printf("  concentric spheres on the %s, %g mm cells: core %.3f K, cavity wall %.3f K; %g W "
           "heats the "
           "core, the analytic exchange at those temperatures carries %.3f W (%.2e); %d cells\n",
           device, cell * 1e3, t1, t2, power, want, (want - power) / power, rep.active);
    hem_world_destroy(w);
    return (want - power) / power;
}

/* ------------------------------------------------------------------ surface sources */

/* A bar along x (periodic in y and z: one-dimensional), its ends held at 300 K. A heater block
 * in the middle, of the same metal, takes `power` W on its surface: its two faces to the rest
 * of the bar (the periodic sides are no surface). Steady state: each face sends power / 2
 * through the bar to its end, so the heater stands at 300 + q x / k with q = power / (2 A).
 * Returns the heater's temperature rise over the discrete exact one (the source sits in the
 * heater's face cells, half a cell in from the face: x = 0.04 + h / 2) minus one; *cont gets
 * the same against the continuum answer (the source on the face itself, x = 0.04). */
static inline double heat_surface_bar_case(const char *device, double *cont) {
    const double k = 200.0, h = 0.002, area = 0.01 * 0.01, power = 4.0;
    char json[4096];
    snprintf(
        json, sizeof json,
        "{\"schema_version\":2,\"name\":\"bar\",\"domain\":{\"min\":0,\"max\":[0.1,0.01,0.01],"
        "\"cell\":0.002},\"time\":{\"steps\":1},"
        "\"materials\":[{\"name\":\"al\",\"eps_r\":1,\"thermal\":{\"density\":2700,"
        "\"conductivity\":%g,\"heat_capacity\":900}}],"
        "\"objects\":[{\"name\":\"heater\",\"type\":\"box\",\"material\":\"al\","
        "\"min\":[0.04,0,0],\"max\":[0.06,0.01,0.01]}],"
        "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":[0.1,0.01,0.01],\"cell\":%g}],"
        "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
        "\"background\":\"al\",\"scheme\":\"steady\",\"device\":\"%s\","
        "\"initial_temperature\":300,\"tolerance\":%g,\"newton_tolerance\":%g,"
        "\"sources\":[{\"entity\":\"heater\",\"distribution\":\"surface\",\"power\":%g}],"
        "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"temperature\",\"temperature\":300},"
        "{\"where\":\"xmax\",\"type\":\"temperature\",\"temperature\":300},"
        "{\"where\":\"ymin\",\"type\":\"periodic\"},{\"where\":\"ymax\",\"type\":\"periodic\"},"
        "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":\"periodic\"}"
        "]}]}",
        k, h, device, strcmp(device, "gpu") == 0 ? 1e-6 : 1e-13,
        strcmp(device, "gpu") == 0 ? 1e-3 : 1e-7, power);
    HemWorld *w = heat_must_build(json);
    *cont = INFINITY;
    if (!w || heat_steps(w, 1.0, 1) != 0) {
        hem_world_destroy(w);
        CHECK(0);
        return INFINITY;
    }
    void *st = hem_world_module_state(w, 0);
    const double mid[3] = {0.05, 0.005, 0.005};
    const double rise = heat_module_probe(st, mid) - 300.0;
    const double q = power / (2.0 * area);
    const double discrete = q * (0.04 + 0.5 * h) / k, continuum = q * 0.04 / k;
    HeatReport rep;
    heat_module_report(st, &rep);
    CHECK_NEAR(rep.power_source, power, 1e-12 * power);
    printf("  surface source on the %s: heater +%.6f K; discrete exact +%.6f K, continuum "
           "+%.6f K; %.6f W in\n",
           device, rise, discrete, continuum, rep.power_source);
    hem_world_destroy(w);
    *cont = rise / continuum - 1.0;
    return rise / discrete - 1.0;
}

/* A sphere of radius 2 cm on 2 mm cells with a surface flux of 1000 W/m^2: the power that goes
 * in over the true area 4 pi r^2 q (the staircase alone has about 1.5 times that area).
 * Returns the relative error. */
static inline double heat_surface_sphere_case(const char *device) {
    const double r = 0.02, flux = 1000.0;
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"ball\",\"domain\":{\"min\":-0.03,\"max\":0.03,"
             "\"cell\":0.002},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"al\",\"eps_r\":1,\"thermal\":{\"density\":2700,"
             "\"conductivity\":200,\"heat_capacity\":900}}],"
             "\"objects\":[{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"al\","
             "\"center\":[0.0005,0.0003,0.0002],\"radius\":%g}],"
             "\"regions\":[{\"name\":\"r\",\"min\":-0.03,\"max\":0.03,\"cell\":0.002}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"scheme\":\"explicit\",\"device\":\"%s\",\"initial_temperature\":300,"
             "\"sources\":[{\"entity\":\"ball\",\"distribution\":\"surface\",\"flux\":%g}]}]}",
             r, device, flux);
    HemWorld *w = heat_must_build(json);
    if (!w || heat_steps(w, 1.0, 2) != 0) {
        hem_world_destroy(w);
        CHECK(0);
        return INFINITY;
    }
    HeatReport rep;
    HemModuleStats ms;
    heat_module_report(hem_world_module_state(w, 0), &rep);
    hem_world_module_stats(w, 0, &ms);
    const double want = 4.0 * 3.14159265358979323846 * r * r * flux;
    printf("  surface flux on a sphere (%s): %.5f W in, 4 pi r^2 q = %.5f W (%.2e); stored "
           "%.5f J of %.5f J\n",
           device, rep.power_source, want, rep.power_source / want - 1.0, ms.energy_stored,
           ms.energy_in);
    /* adiabatic: every joule that goes in is stored */
    CHECK_NEAR(ms.energy_stored, ms.energy_in, 1e-4 * ms.energy_in);
    CHECK_NEAR(ms.energy_in, 2.0 * rep.power_source, 1e-9 * ms.energy_in);
    hem_world_destroy(w);
    return rep.power_source / want - 1.0;
}

#endif
