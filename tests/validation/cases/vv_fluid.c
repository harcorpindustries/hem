/*
 * V&V report cases: fluid flow, following ASME V&V 20-2009 (R2021). Code verification by the
 * observed order of accuracy against exact solutions; solution verification by the grid
 * convergence index (Celik et al. 2008); validation against published benchmarks with E and
 * u_val. The scenes and tolerances are those of the authoritative ctests unit.fluid_comp,
 * unit.fluid_proj and unit.fluid_proj_convection.
 */
#include "validation/vv.h"

#include "fluid/fluid.h"
#include "hem/hem.h"
#include "hem/world.h"
#include "thermo/thermo.h"
#include "world/modules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define M_AIR 0.0289647

static HemWorld *build(const char *json, VvResult *r) {
    HemScene s;
    char err[1024] = "";
    if (hem_scene_parse_json(json, &s, err, sizeof err) != 0) {
        vv_error(r, "scene refused: %.200s", err);
        return NULL;
    }
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    if (!w) {
        vv_error(r, "world refused: %.200s", err);
    }
    return w;
}

static int run_to(HemWorld *w, double t, double window, VvResult *r) {
    while (hem_world_time(w) < t * (1.0 - 1e-12)) {
        const double left = t - hem_world_time(w);
        if (hem_world_step(w, left < window ? left : window) != 0) {
            return vv_error(r, "step failed: %.200s", hem_world_error(w));
        }
    }
    return 0;
}

static void *fluid_state(HemWorld *w, const char *name) {
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        const char *n = NULL;
        void *st = fl_world_module(w, m, &n);
        if (st && n && strcmp(n, name) == 0) {
            return st;
        }
    }
    return NULL;
}

static double u_num(const VvStudy *st) {
    return st && st->gci.ok ? st->gci.gci21 * fabs(st->phi[0]) / 1.25 : NAN;
}

/* ------------------------------------------------------------------ Sod's shock tube */

/* the exact density of Sod's problem at s = x / t (rarefaction, contact, shock) */
static double sod_exact(double s) {
    const double g = 1.4, cl = sqrt(g * 1e5), ps = 30313.0, us = 0.927453 * sqrt(1e5);
    const double c3 = cl * pow(ps / 1e5, (g - 1.0) / (2.0 * g));
    const double ss = sqrt(g * 1e4 / 0.125) * sqrt(2.4 / 2.8 * ps / 1e4 + 0.4 / 2.8);
    if (s <= -cl) {
        return 1.0;
    }
    if (s <= us - c3) {
        return pow(2.0 / 2.4 * (cl - 0.2 * s) / cl, 5.0);
    }
    if (s <= us) {
        return pow(ps / 1e5, 1.0 / g);
    }
    if (s <= ss) {
        return 0.125 * (ps / 1e4 + 1.0 / 6.0) / (ps / 1e4 / 6.0 + 1.0);
    }
    return 0.125;
}

static int sod_run(const VvContext *ctx, int n, VvResult *r, double *l1, double *x, double *rho,
                   double *ex) {
    char json[4096];
    const double dx = 1.0 / n, R = HEM_R_UNIVERSAL;
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"sod\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},\"materials\":[{\"name\":\"gas\",\"eps_r\":1,"
             "\"fluid\":{\"eos\":\"ideal_gas\",\"gamma\":1.4,\"molar_mass\":%.17g,"
             "\"viscosity\":1.8e-5}}],"
             "\"regions\":[{\"name\":\"tube\",\"min\":[0,0,0],\"max\":[1,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"tube\","
             "\"background\":\"gas\",\"device\":\"%s\",\"solver\":\"compressible\","
             "\"equations\":\"euler\",\"temperature\":%.17g,\"pressure\":1e5,\"cfl\":0.45,"
             "\"initial\":[{\"min\":[0.5,-1,-1],\"max\":[2,2,2],\"temperature\":%.17g,"
             "\"pressure\":1e4}],"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"outflow\"},{\"where\":\"xmax\","
             "\"type\":\"outflow\"},{\"where\":\"ymin\",\"type\":\"periodic\"},{\"where\":"
             "\"ymax\",\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":\"periodic\"},"
             "{\"where\":\"zmax\",\"type\":\"periodic\"}]}]}",
             M_AIR, dx, dx, dx, ctx->use_gpu ? "gpu" : "cpu", 1e5 * M_AIR / R,
             1e4 * M_AIR / (0.125 * R));
    HemWorld *w = build(json, r);
    if (!w) {
        return -1;
    }
    const double t_end = 0.2 / sqrt(1e5);
    int rc = run_to(w, t_end, t_end / 4.0, r);
    FlReport rep;
    memset(&rep, 0, sizeof rep);
    void *st = fluid_state(w, "fl");
    if (rc == 0 && (!st || fl_module_report(st, &rep) != 0)) {
        rc = vv_error(r, "no report");
    }
    const float *d = hem_world_field_data(w, hem_world_find_field(w, "fl.rho"));
    *l1 = 0.0;
    for (int i = 0; rc == 0 && d && i < n; ++i) {
        const double xi = (i + 0.5) * dx;
        const double e = sod_exact((xi - 0.5) / rep.time);
        *l1 += fabs((double)d[i] - e) * dx;
        if (x) {
            x[i] = xi;
            rho[i] = d[i];
            ex[i] = e;
        }
    }
    hem_world_destroy(w);
    return rc;
}

static int run_sod(const VvContext *ctx, VvResult *r) {
    const int quick = ctx->level == VV_QUICK;
    double x[200], rho[200], ex[200], l1 = NAN;
    vv_progress(ctx, "Sod's shock tube, 200 cells");
    if (sod_run(ctx, 200, r, &l1, x, rho, ex) != 0) {
        return -1;
    }
    vv_check(r, "L1 density error, MUSCL (van Leer) and HLLC, 200 cells", "kg/m^2", l1, 0.0,
             VV_ERR_UPPER, 0.006, "unit.fluid_comp: Toro (2009), ch. 13-14, second-order schemes");
    vv_series(r, "density at Sod's time 0.2 against the exact Riemann solution", "x (m)",
              "rho (kg/m^3)", x, rho, ex, 200, 1);
    if (!quick) {
        const double h[3] = {1.0 / 400.0, 1.0 / 200.0, 1.0 / 100.0};
        double e[3];
        const int n[3] = {400, 200, 100};
        for (int g = 0; g < 3; ++g) {
            vv_progress(ctx, "Sod, %d cells", n[g]);
            if (sod_run(ctx, n[g], r, &e[g], NULL, NULL, NULL) != 0) {
                return -1;
            }
        }
        vv_study(r, "L1 density error (discontinuities limit the order)", "kg/m^2", h, e, 3, NAN,
                 1.0, 0.0, "informational: shocks and contacts converge at first order or less");
    }
    vv_note(r, "Exact solution: Toro (2009), ch. 4; p* = 30313 Pa, u* = 293.3 m/s.");
    return 0;
}

/* ------------------------------------------------------------------ the cavity by projection */

static const double k_ghia_y[17] = {1.0000, 0.9766, 0.9688, 0.9609, 0.9531, 0.8516,
                                    0.7344, 0.6172, 0.5000, 0.4531, 0.2813, 0.1719,
                                    0.1016, 0.0703, 0.0625, 0.0547, 0.0000};
static const double k_ghia_u[17] = {1.00000,  0.84123,  0.78871,  0.73722,  0.68717,  0.23151,
                                    0.00332,  -0.13641, -0.20581, -0.21090, -0.15662, -0.10150,
                                    -0.06434, -0.04775, -0.04192, -0.03717, 0.00000};

static double line_at(const double *v, int n, double s) {
    const double x = s * n - 0.5;
    if (x <= 0.0) {
        return v[0] * (s * n) / 0.5;
    }
    if (x >= n - 1) {
        return v[n - 1] + (1.0 - v[n - 1]) * (s * n - (n - 0.5)) / 0.5;
    }
    const int i = (int)floor(x);
    return v[i] + (v[i + 1] - v[i]) * (x - i);
}

static int cavity_run(const VvContext *ctx, int n, VvResult *r, double *line17, double *umid) {
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"cavity\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
             "\"viscosity\":0.01}}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[1,1,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"fl\",\"device\":\"%s\",\"solver\":\"projection\","
             "\"boundaries\":[{\"where\":\"ymax\",\"type\":\"wall\",\"velocity\":[1,0,0]},"
             "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":"
             "\"periodic\"}]}]}",
             1.0 / n, 1.0 / n, ctx->use_gpu ? "gpu" : "cpu");
    HemWorld *w = build(json, r);
    if (!w) {
        return -1;
    }
    int rc = run_to(w, 22.0, 1.0, r);
    const int fi = hem_world_find_field(w, "fl.u");
    HemFieldInfo info;
    if (rc == 0 && (fi < 0 || hem_world_field_info(w, fi, &info) != 0)) {
        rc = vv_error(r, "no velocity field");
    }
    double u[128];
    if (rc == 0) {
        const float *d = hem_world_field_data(w, fi);
        for (int k = 0; k < n; ++k) {
            const size_t a = (size_t)(n / 2 - 1) + (size_t)n * (size_t)k, b = a + 1;
            u[k] = 0.5 * ((double)d[a] + (double)d[b]);
        }
        for (int i = 0; line17 && i < 17; ++i) {
            line17[i] = line_at(u, n, k_ghia_y[i]);
        }
        *umid = line_at(u, n, 0.4531);
    }
    hem_world_destroy(w);
    return rc;
}

static int run_cavity(const VvContext *ctx, VvResult *r) {
    double line[17], um[3];
    const int n[3] = {64, 32, 16};
    vv_progress(ctx, "cavity, 64 x 64");
    if (cavity_run(ctx, 64, r, line, &um[0]) != 0) {
        return -1;
    }
    double e = 0.0;
    for (int i = 0; i < 17; ++i) {
        e = fmax(e, fabs(line[i] - k_ghia_u[i]));
    }
    vv_check(r, "largest difference of u on the vertical centre line from Ghia, 64 x 64", "1", e,
             0.0, VV_ERR_UPPER, 0.02, "unit.fluid_proj: the lattice Boltzmann cavity's tolerance");
    vv_series(r, "u on the vertical centre line against Ghia, Ghia and Shin (1982)", "y / L",
              "u / U", k_ghia_y, line, k_ghia_u, 17, 0);
    for (int g = 1; g < 3; ++g) {
        vv_progress(ctx, "cavity, %d x %d", n[g], n[g]);
        if (cavity_run(ctx, n[g], r, NULL, &um[g]) != 0) {
            return -1;
        }
    }
    const double h[3] = {1.0 / 64.0, 1.0 / 32.0, 1.0 / 16.0};
    VvStudy *st = vv_study(r, "u(0.5, 0.4531) / U", "1", h, um, 3, NAN, 2.0, 1.5,
                           "unit.fluid_proj: observed order >= 1.5 of the second-order scheme");
    vv_validation(r, "u(0.5, 0.4531) / U", "1", um[0], -0.21090, u_num(st), 0.0, 0.0,
                  "fine-grid GCI / 1.25 (Celik et al. 2008)");
    return 0;
}

/* ------------------------------------------------------------------ natural convection */

static int run_convection(const VvContext *ctx, VvResult *r) {
    char json[4096];
    const int n = 48;
    const double L = n * 1e-3, beta = 1e-3, dT = 10.0, pr = 0.71, g = 9.80665, ra = 1e4;
    const double nual = g * beta * dT * L * L * L / ra, a = sqrt(nual / pr), nu = pr * a;
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"cavity\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
             "\"viscosity\":%.17g,\"expansion\":%.17g},\"thermal\":{\"conductivity\":%.17g,"
             "\"heat_capacity\":1000}}],"
             "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[0,%.17g,0]}},"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[%.17g,%.17g,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"fl\",\"device\":\"%s\",\"solver\":\"projection\","
             "\"thermal\":\"boussinesq\",\"temperature\":300,\"velocity_scale\":%.17g,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"wall\",\"thermal\":\"temperature\","
             "\"temperature\":305},{\"where\":\"xmax\",\"type\":\"wall\",\"thermal\":"
             "\"temperature\",\"temperature\":295},{\"where\":\"zmin\",\"type\":\"periodic\"},"
             "{\"where\":\"zmax\",\"type\":\"periodic\"}]}]}",
             nu, beta, 1000.0 * a, -g, L, L, ctx->use_gpu ? "gpu" : "cpu", sqrt(g * beta * dT * L));
    HemWorld *w = build(json, r);
    if (!w) {
        return -1;
    }
    const double t = 0.5 * L * L / a;
    vv_progress(ctx, "natural convection, Ra 1e4, 48 x 48");
    int rc = run_to(w, t, t / 40.0, r);
    const float *u = hem_world_field_data(w, hem_world_find_field(w, "fl.u"));
    const float *T = hem_world_field_data(w, hem_world_find_field(w, "fl.T"));
    if (rc == 0 && (!u || !T)) {
        rc = vv_error(r, "no fields");
    }
    double nus = 0.0;
    for (int i = 0; rc == 0 && i + 1 < n; ++i) {
        double q = 0.0;
        for (int j = 0; j < n; ++j) {
            const size_t p = (size_t)i + (size_t)n * (size_t)j, p1 = p + 1;
            const double uf = 0.5 * ((double)u[p] + (double)u[p1]);
            const double tf = 0.5 * ((double)T[p] + (double)T[p1]) - 300.0;
            q += (uf * tf - a * ((double)T[p1] - (double)T[p]) / 1e-3) * 1e-3;
        }
        nus += q / (a * dT);
    }
    nus /= (double)(n - 1);
    hem_world_destroy(w);
    if (rc != 0) {
        return -1;
    }
    vv_check(r, "mean Nusselt number, Ra 1e4, 48 x 48", "1", nus, 2.243, VV_ERR_REL, 0.03,
             "unit.fluid_proj_convection: the lattice Boltzmann case's tolerance");
    vv_note(r, "Reference: de Vahl Davis (1983), benchmark Nu = 2.243 at Ra 1e4, Pr 0.71.");
    return 0;
}

const VvCase vv_cases_fluid[] = {
    {.id = "fluid.sod",
     .title = "Sod's shock tube (compressible solver)",
     .domain = "Fluid flow",
     .standard = "ASME V&V 20",
     .clause = "code verification against an exact solution",
     .reference = "the exact solution of the Riemann problem (Toro 2009, ch. 4)",
     .quantity = "L1 density error; the density profile",
     .tolerance = "0.006 kg/m^2 on 200 cells (unit.fluid_comp)",
     .grids = "quick: 200 cells; full: 100, 200, 400 cells",
     .ctest = "unit.fluid_comp, gpu.fluid_comp",
     .quick = 1,
     .gpu = 1,
     .run = run_sod},
    {.id = "fluid.cavity",
     .title = "Lid-driven cavity at Re 100 (projection solver)",
     .domain = "Fluid flow",
     .standard = "ASME V&V 20",
     .clause = "solution verification by the GCI; validation E and u_val",
     .reference = "Ghia, Ghia and Shin (1982), J. Comput. Phys. 48, 387-411",
     .quantity = "u on the vertical centre line; u(0.5, 0.4531)",
     .tolerance = "0.02 of the lid speed on 64 x 64; order >= 1.5 (unit.fluid_proj)",
     .grids = "16, 32, 64 cells across (r = 2)",
     .ctest = "unit.fluid_proj, gpu.fluid_proj_full",
     .quick = 0,
     .gpu = 1,
     .run = run_cavity},
    {.id = "fluid.natural_convection",
     .title = "Natural convection in a square cavity at Ra 1e4 (projection solver)",
     .domain = "Fluid flow",
     .standard = "ASME V&V 20",
     .clause = "validation against a benchmark solution",
     .reference = "de Vahl Davis (1983), Int. J. Numer. Methods Fluids 3, 249-264",
     .quantity = "mean Nusselt number",
     .tolerance = "3 % (unit.fluid_proj_convection)",
     .grids = "48 x 48",
     .ctest = "unit.fluid_proj_convection",
     .quick = 0,
     .gpu = 1,
     .run = run_convection},
};
const int vv_cases_fluid_count = (int)(sizeof vv_cases_fluid / sizeof vv_cases_fluid[0]);
