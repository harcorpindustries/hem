/*
 * The projection solver (solver: projection) with heat, buoyancy and passive scalars, and its
 * flows that the plan's validation list names (docs/physics/fluids.md, "The projection
 * solver"). Verification and validation follow ASME V&V 20:
 *
 *   - plane Couette flow against the exact line
 *   - conduction between two wall temperatures, and from a heat flux, against the exact lines
 *   - a puff of a scalar in uniform flow: its amount, its speed and its spread (central
 *     advection), and that van Leer's limiter makes no new highs or lows
 *   - sources of heat and of a scalar against the amounts they put in
 *   - natural convection in a square cavity against de Vahl Davis (1983) at Ra 1e3 (Earth's
 *     gravity) and Ra 1e4 (Mars's, from the environment)
 *   - the lattice Boltzmann solver against this one on the same cavity (the cross-check)
 *   - a copper plate in a heat module heating the cavity (conjugate heat transfer)
 *   - flow past a cylinder at Re 100: the Strouhal number and the drag coefficient
 *   - checkpoints with heat and scalars bit for bit, and repeated runs bit for bit
 *
 * Tolerances are fixed here, before the runs, from the physics and the discretisation; they
 * are not to be loosened.
 */
#include "fluid_cases.h"

#define PROJ ",\"solver\":\"projection\""

/* ------------------------------------------------------------------ Couette */

static double couette(double y, const double *p) {
    return p[0] * y / p[1];
}

static void test_couette(void) {
    const int ny = 16;
    const double dx = 1e-3, nu = 1e-4, H = ny * dx, lid = 0.01;
    static char json[8192];
    fl_channel_scene(json, sizeof json, "cpu", ny, dx, nu, 0.0, lid, 0.0, NULL, PROJ);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    const double par[2] = {lid, H};
    /* 14 viscous times: the slowest mode is down by e^-14 */
    const double e = fl_run(w, 14.0 * H * H / (FL_PI * FL_PI * nu), 0.5) == 0
                         ? fl_profile_error(w, ny, dx, couette, par)
                         : INFINITY;
    printf("  Couette by projection, 16 cells: largest error %.3e of the wall speed\n", e);
    /* the line is the scheme's exact steady state: the tolerance of the lattice Boltzmann case */
    CHECK(e < 1e-4);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ conduction */

static void slab_scene(char *buf, size_t size, const char *ymin_bc) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"slab\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
             "\"viscosity\":0.1},\"thermal\":{\"conductivity\":4,\"heat_capacity\":1000}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.001,0.016,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"r\","
             "\"background\":\"oil\",\"device\":\"cpu\",\"thermal\":\"passive\"" PROJ ","
             "\"temperature\":300,\"velocity_scale\":0.01,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":\"xmax\","
             "\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":"
             "\"zmax\",\"type\":\"periodic\"},%s,{\"where\":\"ymax\",\"type\":\"wall\","
             "\"thermal\":\"temperature\",\"temperature\":290}]}]}",
             ymin_bc);
}

static void test_conduction(void) {
    static char json[4096];
    const double H = 0.016, k = 4.0, alpha = 4.0 / (1000.0 * 1000.0);
    for (int v = 0; v < 2; ++v) {
        slab_scene(json, sizeof json,
                   v == 0 ? "{\"where\":\"ymin\",\"type\":\"wall\",\"thermal\":\"temperature\","
                            "\"temperature\":310}"
                          : "{\"where\":\"ymin\",\"type\":\"wall\",\"thermal\":\"heat_flux\","
                            "\"heat_flux\":1000}");
        HemWorld *w = fl_must_build(json);
        if (!w) {
            continue;
        }
        CHECK(fl_run(w, (v == 0 ? 16.0 : 64.0) * H * H / (FL_PI * FL_PI * alpha), 2.0) == 0);
        const int f = hem_world_find_field(w, "fl.T");
        const float *T = f >= 0 ? hem_world_field_data(w, f) : NULL;
        double e = 0.0;
        const double span = v == 0 ? 20.0 : 1000.0 * H / k;
        for (int j = 0; T && j < 16; ++j) {
            const double y = (j + 0.5) * 1e-3;
            const double want = v == 0 ? 310.0 - 20.0 * y / H : 290.0 + 1000.0 * (H - y) / k;
            e = fmax(e, fabs((double)T[j] - want));
        }
        printf("  conduction by projection, %s: largest error %.3e K of %.3g K\n",
               v == 0 ? "two wall temperatures" : "a heat flux and a temperature", e, span);
        /* the line is the finite-volume scheme's exact steady state (walls half a cell away);
         * the float fields limit it to about 1e-5 K */
        CHECK(T != NULL && e < 1e-4 * span);
        hem_world_destroy(w);
    }
}

/* ------------------------------------------------------------------ a puff in a stream */

static void moments(HemWorld *w, double *m0, double *m1, double *var, double *lo, double *hi) {
    void *st = fl_state(w, "fl");
    double *mac = NULL;
    const int d = fl_module_scalar_find(st, "dye");
    const double *c =
        d >= 0 && fl_module_mac(st, &mac) == 0 ? mac + (size_t)(FL_MAC + d) * 512u : NULL;
    double s0 = 0.0, s1 = 0.0, s2 = 0.0;
    *lo = INFINITY;
    *hi = -INFINITY;
    for (int i = 0; c && i < 512; ++i) {
        const double x = (i + 0.5) * 1e-3;
        s0 += c[i];
        s1 += c[i] * x;
        s2 += c[i] * x * x;
        *lo = fmin(*lo, c[i]);
        *hi = fmax(*hi, c[i]);
    }
    *m0 = s0;
    *m1 = s0 > 0.0 ? s1 / s0 : NAN;
    *var = s0 > 0.0 ? s2 / s0 - (*m1) * (*m1) : NAN;
}

static void puff(const char *scheme) {
    static char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"puff\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
             "\"viscosity\":0.1}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.512,0.001,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"r\","
             "\"background\":\"oil\",\"device\":\"cpu\"" PROJ ",\"advection\":\"%s\","
             "\"initial_velocity\":[0.01,0,0],\"velocity_scale\":0.01,"
             "\"scalars\":[{\"name\":\"dye\",\"unit\":\"kg/m^3\",\"diffusivity\":1e-6}],"
             "\"initial\":[{\"min\":[0.028,-1,-1],\"max\":[0.036,1,1],\"scalars\":{\"dye\":1}}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]}]}",
             scheme);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    double a0, a1, av, b0, b1, bv, lo, hi, lo1, hi1;
    FlReport r1, r2;
    memset(&r1, 0, sizeof r1);
    memset(&r2, 0, sizeof r2);
    CHECK(fl_run(w, 5.0, 0.5) == 0);
    moments(w, &a0, &a1, &av, &lo1, &hi1);
    CHECK(fl_module_report(fl_state(w, "fl"), &r1) == 0);
    CHECK(fl_run(w, 20.0, 0.5) == 0);
    moments(w, &b0, &b1, &bv, &lo, &hi);
    CHECK(fl_module_report(fl_state(w, "fl"), &r2) == 0);
    /* the module's own times: its step need not divide the windows, so it lags them by less
     * than a step */
    const double t1 = r1.time, t2 = r2.time;
    const double U = 0.01, D = 1e-6;
    const double shift = (b1 - a1) / (U * (t2 - t1));
    const double spread = (bv - av) / (2.0 * D * (t2 - t1));
    printf("  puff by projection, %s: amount kept to %.2e; moved at %.9f of the flow; spread at "
           "%.5f of the diffusivity; values %.3e to %.6f\n",
           scheme, b0 / a0 - 1.0, shift, spread, fmin(lo, lo1), fmax(hi, hi1));
    /* finite volumes: what leaves a cell enters the next, so the amount stays to round-off */
    CHECK(fabs(b0 / a0 - 1.0) < 1e-12);
    if (strcmp(scheme, "central") == 0) {
        /* central fluxes move the first moment at the flow's speed and the second at 2 D
         * exactly (the moments are linear and quadratic in time: Adams-Bashforth integrates
         * them exactly) */
        CHECK(fabs(shift - 1.0) < 1e-6);
        CHECK(fabs(spread - 1.0) < 5e-3);
    } else {
        /* the limiter: no value above the puff's 1 or below 0 (to round-off) */
        CHECK(fmin(lo, lo1) > -1e-12 && fmax(hi, hi1) < 1.0 + 1e-12);
        CHECK(fabs(shift - 1.0) < 1e-2);
    }
    hem_world_destroy(w);
}

static void test_puff(void) {
    puff("central");
    puff("van_leer");
}

/* ------------------------------------------------------------------ sources */

static void test_sources(void) {
    static const char *json =
        "{\"schema_version\":2,\"name\":\"src\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.1},"
        "\"time\":{\"steps\":1},"
        "\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
        "\"viscosity\":0.1},\"thermal\":{\"conductivity\":4,\"heat_capacity\":1000}},"
        "{\"name\":\"steel\",\"eps_r\":1}],"
        "\"objects\":[{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"steel\","
        "\"center\":[0.006,0.006,0.006],\"radius\":0.002}],"
        "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.012,0.012,0.012],"
        "\"cell\":0.001}],"
        "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"r\","
        "\"background\":\"oil\",\"device\":\"cpu\",\"thermal\":\"passive\"" PROJ ","
        "\"temperature\":300,\"velocity_scale\":0.01,\"initial_velocity\":[0.005,0.002,0],"
        "\"scalars\":[{\"name\":\"smoke\",\"diffusivity\":4e-6}],"
        "\"sources\":[{\"quantity\":\"temperature\",\"rate\":0.5,\"min\":[0.001,0.001,0.001],"
        "\"max\":[0.004,0.004,0.011]},{\"quantity\":\"smoke\",\"rate\":2e-9,"
        "\"position\":[0.0095,0.0095,0.0095]}],"
        "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":\"xmax\","
        "\"type\":\"periodic\"}]}]}";
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    CHECK(fl_run(w, 2.0, 0.25) == 0);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
    const double t = r.time; /* the module's own time (it lags the windows by under a step) */
    void *st = fl_state(w, "fl");
    double *mac = NULL;
    const int d = fl_module_scalar_find(st, "smoke");
    double amount = 0.0;
    if (d >= 0 && fl_module_mac(st, &mac) == 0) {
        for (size_t q = 0; q < 12 * 12 * 12; ++q) {
            amount += mac[(size_t)(FL_MAC + d) * 1728u + q] * 1e-9;
        }
    }
    printf("  sources by projection: thermal energy %.9f J (%.6f J put in), smoke %.9e (%.6e "
           "put in); %.3f to %.3f K\n",
           r.thermal_energy, 0.5 * t, amount, 2e-9 * t, r.t_min, r.t_max);
    /* insulated walls and periodic faces: what the sources put in stays, to round-off */
    CHECK(fabs(r.thermal_energy / (0.5 * t) - 1.0) < 1e-9);
    CHECK(fabs(amount / (2e-9 * t) - 1.0) < 1e-9);
    CHECK(r.t_max > 300.0);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ natural convection */

static double heat_cavity(const char *solver, int n, double ra, double g, double *vpeak,
                          double *vline) {
    static char json[8192];
    char extra[96];
    double alpha = 0.0;
    snprintf(extra, sizeof extra, ",\"solver\":\"%s\"", solver);
    fl_heat_cavity_scene(json, sizeof json, "cpu", n, ra, g, &alpha, extra);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return NAN;
    }
    const double L = n * 1e-3, t = 0.5 * L * L / alpha;
    double nu = NAN;
    if (fl_run(w, t, t / 40.0) == 0) {
        nu = fl_cavity_nusselt(w, "fl", n, n, 1e-3, alpha, 10.0);
        /* the vertical velocity along the horizontal centre line */
        *vpeak = 0.0;
        for (int i = 0; i < n && vline; ++i) {
            vline[i] = 0.5 * (fl_u(w, "fl", 1, (unsigned)i, (unsigned)(n / 2 - 1), 0) +
                              fl_u(w, "fl", 1, (unsigned)i, (unsigned)(n / 2), 0));
            *vpeak = fmax(*vpeak, fabs(vline[i]));
        }
    }
    hem_world_destroy(w);
    return nu;
}

static void test_cavity(void) {
    static double vp[48], vl[48];
    double pk = 0.0, pl = 0.0;
    /* de Vahl Davis (1983), benchmark solution: Nu 1.118 at Ra 1e3, 2.243 at Ra 1e4; 48 cells
     * resolve them to 3 % (the tolerance of the lattice Boltzmann case) */
    const double nu3 = heat_cavity("projection", 48, 1e3, 9.80665, &pk, vp);
    printf("  natural convection by projection, Ra 1e3, Earth's gravity: Nu %.4f (de Vahl Davis "
           "1.118)\n",
           nu3);
    CHECK(fabs(nu3 / 1.118 - 1.0) < 0.03);
    const double nu4 = heat_cavity("projection", 48, 1e4, 3.72076, &pk, vp);
    printf("  natural convection by projection, Ra 1e4, Mars's gravity: Nu %.4f (de Vahl Davis "
           "2.243)\n",
           nu4);
    CHECK(fabs(nu4 / 2.243 - 1.0) < 0.03);
    /* the cross-check: the lattice Boltzmann solver on the same grid and Rayleigh number */
    const double nl = heat_cavity("lbm", 48, 1e4, 3.72076, &pl, vl);
    double dv = 0.0;
    for (int i = 0; i < 48; ++i) {
        dv = fmax(dv, fabs(vp[i] - vl[i]));
    }
    printf("  natural convection, Ra 1e4: lattice Boltzmann Nu %.4f against projection %.4f "
           "(%.2f %%); centre-line vertical velocity differs by %.2f %% of its peak %.4g m/s\n",
           nl, nu4, 100.0 * (nl / nu4 - 1.0), 100.0 * dv / pk, pk);
    /* two second-order methods on one grid: the Nusselt numbers within 2 %, the velocity
     * profiles within 3 % of their peak */
    CHECK(fabs(nl / nu4 - 1.0) < 0.02);
    CHECK(pk > 0.0 && dv < 0.03 * pk);
}

/* ------------------------------------------------------------------ one tool: heat <-> flow */

static void test_conjugate(void) {
    /* the cavity at Ra 1e4 whose hot wall is a copper plate 2 mm thick in a heat module, held
     * at 305 K on its far face (unit.fluid_thermal's case, by projection) */
    const int n = 48;
    const double L = n * 1e-3, beta = 1e-3, dT = 10.0, pr = 0.71, g = 9.80665, ra = 1e4;
    const double nual = g * beta * dT * L * L * L / ra, a = sqrt(nual / pr), nu = pr * a;
    static char json[8192];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"cht\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
             "\"viscosity\":%.17g,\"expansion\":%.17g},\"thermal\":{\"conductivity\":%.17g,"
             "\"heat_capacity\":1000}},{\"name\":\"cu\",\"library\":\"copper\"}],"
             "\"objects\":[{\"name\":\"plate\",\"type\":\"box\",\"material\":\"cu\","
             "\"min\":[-0.002,-1,-1],\"max\":[0,1,1]}],"
             "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[0,%.17g,0]}},"
             "\"world\":{\"window\":0.05},"
             "\"regions\":[{\"name\":\"box\",\"min\":[-0.002,0,0],\"max\":[%.17g,%.17g,0.001],"
             "\"cell\":0.001},{\"name\":\"wall\",\"min\":[-0.002,0,0],\"max\":[0,%.17g,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"wall\","
             "\"scheme\":\"backward_euler\",\"initial_temperature\":305,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"temperature\",\"temperature\":305}]},"
             "{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\",\"background\":\"fl\","
             "\"device\":\"cpu\",\"thermal\":\"boussinesq\"" PROJ ",\"temperature\":300,"
             "\"velocity_scale\":%.17g,"
             "\"boundaries\":[{\"where\":\"surface\",\"type\":\"wall\",\"thermal\":\"coupled\"},"
             "{\"where\":\"xmax\",\"type\":\"wall\",\"thermal\":\"temperature\",\"temperature\":"
             "295},{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":"
             "\"periodic\"}]}],"
             "\"couplings\":[{\"from\":\"heat.T\",\"to\":\"fl.wall_temperature\"},"
             "{\"from\":\"fl.wall_heat\",\"to\":\"heat.source\",\"transfer\":\"conservative\"}]}",
             nu, beta, 1000.0 * a, -g, L, L, L, sqrt(g * beta * dT * L));
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    CHECK(fl_run(w, 0.5 * L * L / a, 0.05) == 0);
    const int f = hem_world_find_field(w, "fl.u"), ft = hem_world_find_field(w, "fl.T");
    const float *u = f >= 0 ? hem_world_field_data(w, f) : NULL;
    const float *T = ft >= 0 ? hem_world_field_data(w, ft) : NULL;
    const int nx = n + 2;
    double nus = 0.0;
    for (int i = 2; u && T && i + 1 < nx; ++i) {
        double q = 0.0;
        for (int j = 0; j < n; ++j) {
            const size_t p = (size_t)i + (size_t)nx * (size_t)j, p1 = p + 1;
            const double uf = 0.5 * ((double)u[p] + (double)u[p1]);
            const double tf = 0.5 * ((double)T[p] + (double)T[p1]) - 300.0;
            q += (uf * tf - a * ((double)T[p1] - (double)T[p]) / 1e-3) * 1e-3;
        }
        nus += q / (a * dT);
    }
    nus /= (double)(nx - 3);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
    const double k = 1000.0 * a, depth = 1e-3;
    const double want = 2.243 * k * dT * depth;
    printf("  copper plate heated by a heat module, by projection: Nu %.4f (de Vahl Davis 2.243); "
           "heat into the fluid %.4e W (%.4e W from Nu); fluid %.2f to %.2f K\n",
           nus, -r.heat_to_walls, want, r.t_min, r.t_max);
    /* the tolerances of the lattice Boltzmann case */
    CHECK(fabs(nus / 2.243 - 1.0) < 0.03);
    CHECK(fabs(-r.heat_to_walls / want - 1.0) < 0.05);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ a cylinder */

/* Flow past a circular cylinder at Re 100: the channel and cylinder of gpu.fluid's lattice
 * Boltzmann case (D = 10 cells, 20 D x 10 D, free-slip sides, half a cell off the centre line),
 * here a staircase of cells. */
static void test_cylinder(void) {
    const double D = 0.1, dx = 0.01, U = 1.0, nu = U * D / 100.0;
    static char json[8192];
    snprintf(
        json, sizeof json,
        "{\"schema_version\":2,\"name\":\"cylinder\",\"domain\":{\"min\":0,\"max\":1,"
        "\"cell\":0.1},\"time\":{\"steps\":1},"
        "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
        "\"viscosity\":%.17g}},{\"name\":\"steel\",\"eps_r\":1}],"
        "\"objects\":[{\"name\":\"cyl\",\"type\":\"cylinder\",\"material\":\"steel\","
        "\"center\":[%.17g,%.17g,-1],\"radius\":%.17g,\"height\":2,\"axis\":\"z\"}],"
        "\"regions\":[{\"name\":\"tunnel\",\"min\":[0,0,0],\"max\":[%.17g,%.17g,%.17g],"
        "\"cell\":%.17g}],"
        "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"tunnel\","
        "\"background\":\"fl\",\"device\":\"cpu\"" PROJ ","
        "\"average_start\":10,\"sample_interval\":%.17g,\"length_scale\":0.1,"
        "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"velocity\",\"velocity\":[%.17g,0,0],"
        "\"ramp_time\":%.17g},{\"where\":\"xmax\",\"type\":\"pressure\"},"
        "{\"where\":\"ymin\",\"type\":\"symmetry\"},{\"where\":\"ymax\",\"type\":\"symmetry\"},"
        "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":"
        "\"periodic\"}],\"forces\":[{\"name\":\"drag\",\"entity\":\"cyl\"}]}]}",
        nu, 5.0 * D, 5.05 * D, 0.5 * D, 20.0 * D, 10.0 * D, dx, dx, 0.02 * D / U, U, 2.0 * D / U);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    CHECK(fl_run(w, 16.0, 0.5) == 0);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0 && r.nforce == 1);
    const double st = r.nforce ? r.force[0].strouhal : 0.0, cd = r.nforce ? r.force[0].cd : 0.0;
    const double cl = r.nforce ? r.force[0].cl : 0.0;
    printf("  cylinder at Re %.1f by projection: St %.4f, mean Cd %.4f, mean Cl %.4f (%ld steps, "
           "%d MGPCG iterations in the last)\n",
           r.reynolds, st, cd, cl, r.steps, r.pressure_iterations);
    /* the tolerances of the lattice Boltzmann case (gpu.fluid): St 0.16-0.21 for Re 100-200
     * (PLAN 4.6), mean Cd within 15 % of 1.35 (Park, Kwon and Choi 1998), mean Cl near zero */
    CHECK(st >= 0.16 && st <= 0.21);
    CHECK(fabs(cd / 1.35 - 1.0) < 0.15);
    CHECK(fabs(cl) < 0.1);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ checkpoints */

static void test_checkpoint(void) {
    static char json[8192];
    double alpha;
    fl_heat_cavity_scene(json, sizeof json, "cpu", 16, 1e4, 9.80665, &alpha,
                         PROJ ",\"scalars\":[{\"name\":\"h2o\",\"diffusivity\":5e-5}],"
                              "\"sources\":[{\"quantity\":\"h2o\",\"rate\":1e-9,\"position\":"
                              "[0.008,0.004,0.0005]}]");
    HemWorld *a = fl_must_build(json);
    HemWorld *b = fl_must_build(json);
    HemWorld *c = fl_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(fl_run(a, 0.5, 0.1) == 0);
    void *mid = NULL, *ea = NULL, *eb = NULL, *ec = NULL;
    size_t nm = 0, na = 0, nb = 0, nc = 0;
    CHECK(hem_world_save_memory(a, &mid, &nm) == 0);
    CHECK(fl_run(a, 1.0, 0.1) == 0);
    CHECK(hem_world_load_memory(b, mid, nm) == 0);
    CHECK(fl_run(b, 1.0, 0.1) == 0);
    CHECK(fl_run(c, 1.0, 0.1) == 0);
    CHECK(hem_world_save_memory(a, &ea, &na) == 0);
    CHECK(hem_world_save_memory(b, &eb, &nb) == 0);
    CHECK(hem_world_save_memory(c, &ec, &nc) == 0);
    const int same_b = na == nb && ea && eb && memcmp(ea, eb, na) == 0;
    const int same_c = na == nc && ea && ec && memcmp(ea, ec, na) == 0;
    printf("  projection with heat and a scalar: restored run %s, repeated run %s\n",
           same_b ? "bit for bit" : "differs", same_c ? "bit for bit" : "differs");
    CHECK(same_b);
    CHECK(same_c);
    hem_world_free(mid);
    hem_world_free(ea);
    hem_world_free(eb);
    hem_world_free(ec);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

/* usage: test_fluid_proj_heat [basic|convection|cylinder] (no argument: everything); the
 * groups run as separate ctests so each keeps its own time limit under the sanitizers */
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *g = argc > 1 ? argv[1] : "";
    const int all = g[0] == 0;
    if (all || strcmp(g, "basic") == 0) {
        RUN_TEST(test_couette);
        RUN_TEST(test_conduction);
        RUN_TEST(test_puff);
        RUN_TEST(test_sources);
        RUN_TEST(test_checkpoint);
    }
    if (all || strcmp(g, "convection") == 0) {
        RUN_TEST(test_cavity);
        RUN_TEST(test_conjugate);
    }
    if (all || strcmp(g, "cylinder") == 0) {
        RUN_TEST(test_cylinder);
    }
    return TEST_EXIT();
}
