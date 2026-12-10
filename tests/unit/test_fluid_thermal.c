/*
 * Heat and passive scalars in the fluid module (src/fluid) on the CPU reference:
 *
 *   - conduction between walls at two temperatures, and from a wall with a heat flux, against
 *     the exact linear profiles
 *   - a puff of a scalar in uniform flow: it keeps its amount, moves with the flow and spreads
 *     at the scheme's diffusivity (its exact second-order value)
 *   - sources of heat and of a scalar against the amounts they put in
 *   - natural convection in a square cavity against de Vahl Davis (1983), with gravity from the
 *     environment (Earth at Ra 1e3, Mars at Ra 1e4)
 *   - the onset of Rayleigh-Benard convection near Ra 1708 from growth rates above it
 *   - one tool: a copper wall heated by a heat module drives the cavity's convection through
 *     the coupled wall temperature and heat (conjugate heat transfer), and its Nusselt number
 *     and heat flow match de Vahl Davis's
 *   - Lighthill's source vanishes in uniform flow; checkpoints with heat and scalars bit for bit;
 *     set-up refusals
 *
 * Tolerances come from the physics and the discretisation, stated with each check; they are
 * not to be loosened.
 */
#include "fluid_cases.h"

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
             "\"background\":\"oil\",\"device\":\"cpu\",\"thermal\":\"passive\","
             "\"temperature\":300,\"velocity_scale\":0.01,\"time_step\":0.001,"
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
        /* 16 decay times of the slowest mode: H^2 / (pi^2 alpha) between two temperatures,
         * four times that with an insulated (flux) wall */
        CHECK(fl_run(w, (v == 0 ? 16.0 : 64.0) * H * H / (FL_PI * FL_PI * alpha), 2.0) == 0);
        const int f = hem_world_find_field(w, "fl.T");
        const float *T = f >= 0 ? hem_world_field_data(w, f) : NULL;
        double e = 0.0, span = 0.0;
        for (int j = 0; T && j < 16; ++j) {
            const double y = (j + 0.5) * 1e-3;
            /* walls half way: 310 K at y = 0 and 290 K at y = H; or a flux of 1000 W/m^2 in at
             * y = 0, so dT/dy = -q / k */
            const double want = v == 0 ? 310.0 - 20.0 * y / H : 290.0 + 1000.0 * (H - y) / k;
            e = fmax(e, fabs((double)T[j] - want));
            span = v == 0 ? 20.0 : 1000.0 * H / k;
        }
        printf("  conduction, %s: largest error %.3e K of %.3g K\n",
               v == 0 ? "two wall temperatures" : "a heat flux and a temperature", e, span);
        /* the linear profile is the scheme's exact steady state (anti-bounce-back walls half
         * way); float storage of the fields limits it to about 1e-5 K */
        CHECK(e < 1e-4 * span);
        hem_world_destroy(w);
    }
}

/* ------------------------------------------------------------------ a puff in a stream */

/* Moments of the scalar along x, from the module's own (double) values. */
static void moments(HemWorld *w, double *m0, double *m1, double *var) {
    void *st = fl_state(w, "fl");
    double *mac = NULL;
    const int d = fl_module_scalar_find(st, "dye");
    const double *c =
        d >= 0 && fl_module_mac(st, &mac) == 0 ? mac + (size_t)(FL_MAC + d) * 512u : NULL;
    double s0 = 0.0, s1 = 0.0, s2 = 0.0;
    for (int i = 0; c && i < 512; ++i) {
        const double x = (i + 0.5) * 1e-3;
        s0 += c[i];
        s1 += c[i] * x;
        s2 += c[i] * x * x;
    }
    *m0 = s0;
    *m1 = s0 > 0.0 ? s1 / s0 : NAN;
    *var = s0 > 0.0 ? s2 / s0 - (*m1) * (*m1) : NAN;
}

static void test_puff(void) {
    static const char *json =
        "{\"schema_version\":2,\"name\":\"puff\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.1},"
        "\"time\":{\"steps\":1},"
        "\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
        "\"viscosity\":0.1}}],"
        "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.512,0.001,0.001],"
        "\"cell\":0.001}],"
        "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"r\","
        "\"background\":\"oil\",\"device\":\"cpu\",\"time_step\":0.0025,"
        "\"initial_velocity\":[0.01,0,0],"
        "\"scalars\":[{\"name\":\"dye\",\"unit\":\"kg/m^3\",\"diffusivity\":1e-6}],"
        "\"initial\":[{\"min\":[0.028,-1,-1],\"max\":[0.036,1,1],\"scalars\":{\"dye\":1}}],"
        "\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]}]}";
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    double a0, a1, av, b0, b1, bv;
    const double t1 = 5.0, t2 = 20.0;
    CHECK(fl_run(w, t1, 0.5) == 0);
    moments(w, &a0, &a1, &av);
    CHECK(fl_run(w, t2, 0.5) == 0);
    moments(w, &b0, &b1, &bv);
    /* D3Q7 with a linear equilibrium diffuses at (tau - 1/2)(1/4 - u^2) in lattice units:
     * D (1 - 4 u^2) with u = 0.025 */
    const double U = 0.01, D = 1e-6 * (1.0 - 4.0 * 0.025 * 0.025);
    const double shift = (b1 - a1) / (U * (t2 - t1));
    const double spread = (bv - av) / (2.0 * D * (t2 - t1));
    printf("  puff: amount kept to %.2e; moved at %.7f of the flow; spread at %.5f of the "
           "scheme's diffusivity\n",
           b0 / a0 - 1.0, shift, spread);
    CHECK(fabs(b0 / a0 - 1.0) < 1e-12);
    CHECK(fabs(shift - 1.0) < 1e-6);
    CHECK(fabs(spread - 1.0) < 5e-3);
    /* uniform flow makes no sound: Lighthill's source is zero */
    const int f = hem_world_find_field(w, "fl.lighthill");
    const float *lh = f >= 0 ? hem_world_field_data(w, f) : NULL;
    double lmax = 0.0;
    for (int i = 0; lh && i < 512; ++i) {
        lmax = fmax(lmax, fabs((double)lh[i]));
    }
    CHECK(lh != NULL && lmax < 1e-9);
    hem_world_destroy(w);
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
        "\"background\":\"oil\",\"device\":\"cpu\",\"thermal\":\"passive\",\"temperature\":300,"
        "\"velocity_scale\":0.01,\"time_step\":0.001,\"initial_velocity\":[0.005,0.002,0],"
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
    const double t = 2.0;
    CHECK(fl_run(w, t, 0.25) == 0);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
    const int f = hem_world_find_field(w, "fl.smoke");
    const float *c = f >= 0 ? hem_world_field_data(w, f) : NULL;
    double amount = 0.0;
    for (size_t q = 0; c && q < 12 * 12 * 12; ++q) {
        amount += (double)c[q] * 1e-9;
    }
    printf("  sources: thermal energy %.6f J (0.5 W for %g s: %.6f J), smoke %.6e (2e-9 / s: "
           "%.6e); %.3f to %.3f K\n",
           r.thermal_energy, t, 0.5 * t, amount, 2e-9 * t, r.t_min, r.t_max);
    /* insulated walls and periodic faces: what the sources put in stays (the energy to round-off;
     * the scalar's field is float) */
    CHECK(fabs(r.thermal_energy / (0.5 * t) - 1.0) < 1e-9);
    CHECK(fabs(amount / (2e-9 * t) - 1.0) < 1e-5);
    CHECK(r.t_max > 300.0 && r.t_min >= 300.0 - 1e-9);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ natural convection */

static void test_cavity(void) {
    /* de Vahl Davis (1983), benchmark solution: Nu 1.118 at Ra 1e3, 2.243 at Ra 1e4; 48 cells
     * resolve them to 3 % */
    const double nu3 = fl_heat_cavity("cpu", 48, 1e3, 9.80665, 0.5);
    printf("  natural convection, Ra 1e3, Earth's gravity: Nu %.4f (de Vahl Davis 1.118)\n", nu3);
    CHECK(fabs(nu3 / 1.118 - 1.0) < 0.03);
    /* on Mars: the same Rayleigh number with Mars's gravity from the environment */
    const double nu4 = fl_heat_cavity("cpu", 48, 1e4, 3.72076, 0.5);
    printf("  natural convection, Ra 1e4, Mars's gravity: Nu %.4f (de Vahl Davis 2.243)\n", nu4);
    CHECK(fabs(nu4 / 2.243 - 1.0) < 0.03);
}

/* Rayleigh-Benard: a layer 16 cells deep and 32 wide (one critical wavelength), heated from
 * below. Below Ra_c disturbances decay, above it they grow; the rate crosses zero at Ra_c. */
static double rb_rate(double ra) {
    const double H = 0.016, dT = 1.0, beta = 1e-3, g = 9.80665, pr = 0.71;
    const double nual = g * beta * dT * H * H * H / ra, a = sqrt(nual / pr), nu = pr * a;
    static char json[8192];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"rb\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
             "\"viscosity\":%.17g,\"expansion\":%.17g},\"thermal\":{\"conductivity\":%.17g,"
             "\"heat_capacity\":1000}}],"
             "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[0,%.17g,0]}},"
             "\"regions\":[{\"name\":\"layer\",\"min\":[0,0,0],\"max\":[0.032,%.17g,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"layer\","
             "\"background\":\"fl\",\"device\":\"cpu\",\"thermal\":\"boussinesq\","
             "\"temperature\":300,\"temperature_gradient\":[0,%.17g,0],"
             "\"temperature_noise\":0.01,\"velocity_scale\":%.17g,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":\"xmax\","
             "\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":"
             "\"zmax\",\"type\":\"periodic\"},{\"where\":\"ymin\",\"type\":\"wall\",\"thermal\":"
             "\"temperature\",\"temperature\":300.5},{\"where\":\"ymax\",\"type\":\"wall\","
             "\"thermal\":\"temperature\",\"temperature\":299.5}]}]}",
             nu, beta, 1000.0 * a, -g, H, -dT / H, sqrt(g * beta * dT * H));
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return NAN;
    }
    const double tdiff = H * H / a, t1 = 1.0 * tdiff, t2 = 2.0 * tdiff;
    double k1 = NAN, k2 = NAN;
    FlReport r;
    memset(&r, 0, sizeof r);
    if (fl_run(w, t1, tdiff / 10.0) == 0 && fl_module_report(fl_state(w, "fl"), &r) == 0) {
        k1 = r.kinetic_energy;
    }
    if (fl_run(w, t2, tdiff / 10.0) == 0 && fl_module_report(fl_state(w, "fl"), &r) == 0) {
        k2 = r.kinetic_energy;
    }
    hem_world_destroy(w);
    /* the kinetic energy grows as exp(2 s t): s in units of alpha / H^2 */
    const double s = log(k2 / k1) / (2.0 * (t2 - t1)) * tdiff;
    printf("  Rayleigh-Benard at Ra %.0f: growth rate %.4f alpha / H^2\n", ra, s);
    return s;
}

static void test_rayleigh_benard(void) {
    /* two growing cases: a decaying disturbance soon sinks below the steady state's own round-off
     * currents, so the rate is measured where disturbances grow and extrapolated to zero */
    const double ra1 = 1900.0, ra2 = 2300.0;
    const double s1 = rb_rate(ra1), s2 = rb_rate(ra2);
    CHECK(s1 > 0.0 && s2 > s1);
    const double rac = ra1 - s1 * (ra2 - ra1) / (s2 - s1);
    printf("  onset of convection at Ra %.1f (linear theory 1707.8)\n", rac);
    /* 16 cells across the layer: the critical Rayleigh number to 5 % */
    CHECK(fabs(rac / 1707.76 - 1.0) < 0.05);
}

/* ------------------------------------------------------------------ one tool: heat <-> flow */

static void test_conjugate(void) {
    /* the cavity at Ra 1e4 whose hot wall is a copper plate 2 mm thick in a heat module, held
     * at 305 K on its far face; the heat module gives the fluid its surface temperature and
     * takes the heat the fluid draws from each cell (direct coupling every 50 ms) */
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
             "\"device\":\"cpu\",\"thermal\":\"boussinesq\",\"temperature\":300,"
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
    /* the Nusselt number over the fluid's own columns (the two plate cells left out) */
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
    /* the heat the plate gives the fluid, against Nu k dT per metre of depth */
    const double k = 1000.0 * a, depth = 1e-3;
    const double want = 2.243 * k * dT * depth;
    printf("  copper plate heated by a heat module: Nu %.4f (de Vahl Davis 2.243); heat into the "
           "fluid %.4e W (%.4e W from Nu); fluid %.2f to %.2f K\n",
           nus, -r.heat_to_walls, want, r.t_min, r.t_max);
    /* the plate's surface sits within a few millikelvin of 305 K: the cavity's Nusselt number
     * to 3 %, and the heat the coupling carries to 5 % */
    CHECK(fabs(nus / 2.243 - 1.0) < 0.03);
    CHECK(fabs(-r.heat_to_walls / want - 1.0) < 0.05);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ checkpoints, refusals */

static void test_checkpoint(void) {
    static char json[8192];
    double alpha;
    fl_heat_cavity_scene(json, sizeof json, "cpu", 16, 1e4, 9.80665, &alpha,
                         ",\"turbulence\":\"smagorinsky\",\"scalars\":[{\"name\":\"h2o\","
                         "\"diffusivity\":5e-5}],\"sources\":[{\"quantity\":\"h2o\",\"rate\":"
                         "1e-9,\"position\":[0.008,0.004,0.0005]}]");
    HemWorld *a = fl_must_build(json);
    HemWorld *b = fl_must_build(json);
    if (!a || !b) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        return;
    }
    CHECK(fl_run(a, 0.5, 0.1) == 0);
    void *mid = NULL, *ea = NULL, *eb = NULL;
    size_t nm = 0, na = 0, nb = 0;
    CHECK(hem_world_save_memory(a, &mid, &nm) == 0);
    CHECK(fl_run(a, 1.0, 0.1) == 0);
    CHECK(hem_world_load_memory(b, mid, nm) == 0);
    CHECK(fl_run(b, 1.0, 0.1) == 0);
    CHECK(hem_world_save_memory(a, &ea, &na) == 0);
    CHECK(hem_world_save_memory(b, &eb, &nb) == 0);
    CHECK(na == nb && ea && eb && memcmp(ea, eb, na) == 0);
    hem_world_free(mid);
    hem_world_free(ea);
    hem_world_free(eb);
    hem_world_destroy(a);
    hem_world_destroy(b);
}

static int refused_with(const char *json, const char *words) {
    char err[1024] = "";
    HemWorld *w = fl_build(json, err, sizeof err);
    if (w) {
        hem_world_destroy(w);
        printf("  accepted, but should be refused for '%s'\n", words);
        return 0;
    }
    if (!strstr(err, words)) {
        printf("  refused with '%s' (wanted '%s')\n", err, words);
        return 0;
    }
    return 1;
}

static void test_refusals(void) {
    static char json[4096];
    const char *head =
        "{\"schema_version\":2,\"name\":\"x\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.1},"
        "\"time\":{\"steps\":1},\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{"
        "\"density\":1000,\"viscosity\":0.1}}],\"regions\":[{\"name\":\"r\",\"min\":0,"
        "\"max\":0.008,\"cell\":0.001}],\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\","
        "\"region\":\"r\",\"background\":\"oil\",\"velocity_scale\":0.01,";
    snprintf(json, sizeof json, "%s\"thermal\":\"passive\"}]}", head);
    CHECK(refused_with(json, "conductivity and heat capacity"));
    snprintf(json, sizeof json,
             "%s\"sources\":[{\"quantity\":\"temperature\",\"rate\":1,\"position\":[0.004,0.004,"
             "0.004]}]}]}",
             head);
    CHECK(refused_with(json, "needs thermal on"));
    snprintf(json, sizeof json,
             "%s\"boundaries\":[{\"where\":\"xmin\",\"type\":\"velocity\",\"scalars\":{\"ink\":"
             "1}}]}]}",
             head);
    CHECK(refused_with(json, "no scalar 'ink'"));
    snprintf(json, sizeof json, "%s\"scalars\":[{\"name\":\"T\"}]}]}", head);
    CHECK(refused_with(json, "cannot be called 'T'"));
    snprintf(json, sizeof json, "%s\"scalars\":[{\"name\":\"ink\",\"diffusivity\":1e-12}]}]}",
             head);
    CHECK(refused_with(json, "under-resolved"));
    snprintf(json, sizeof json,
             "%s\"sources\":[{\"quantity\":\"ink\",\"rate\":1}],\"scalars\":[{\"name\":\"ink\"}]}"
             "]}",
             head);
    CHECK(refused_with(json, "give an entity"));
}

/* The example scene: a heat module's plate with a heater in still air, coupled both ways. */
static const char *g_examples = NULL;

static void test_example(void) {
    if (!g_examples) {
        return;
    }
    char path[1024], err[1024] = "";
    snprintf(path, sizeof path, "%s/world/fluid_heated_plate.json", g_examples);
    HemScene s;
    CHECK(hem_scene_load_json(path, &s, err, sizeof err) == 0);
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    if (!w) {
        printf("  fluid_heated_plate.json: %s\n", err);
    }
    CHECK(w != NULL);
    hem_scene_free(&s);
    if (!w) {
        return;
    }
    CHECK(fl_run(w, 0.25, 0.05) == 0);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "air"), &r) == 0);
    printf("  heated plate: %ld steps on the %s, air %.3f to %.3f K, %.4f W into the air\n",
           r.steps, r.on_gpu ? "GPU" : "CPU", r.t_min, r.t_max, -r.heat_to_walls);
    /* the heater warms the plate, and the plate the air */
    CHECK(r.steps > 0 && r.t_max > 293.15 && -r.heat_to_walls > 0.0);
    hem_world_destroy(w);
}

int main(int argc, char **argv) {
    g_examples = argc > 1 ? argv[1] : NULL;
    RUN_TEST(test_conduction);
    RUN_TEST(test_puff);
    RUN_TEST(test_sources);
    RUN_TEST(test_refusals);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_cavity);
    RUN_TEST(test_rayleigh_benard);
    RUN_TEST(test_conjugate);
    RUN_TEST(test_example);
    return TEST_EXIT();
}
