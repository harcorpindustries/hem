/*
 * Fluid flow (src/fluid) on the CPU reference, through scenes and the world engine:
 *
 *   - the velocity sets (weights, isotropy up to fourth order, opposites and reflections)
 *   - gas transport properties (Sutherland, Wilke) against tables; the law of the wall
 *   - lattice scales and the set-up refusals (cubic cells, under-resolved flow, no velocity
 *     scale, too high a Mach number, conditions that do not fit), the air of Mars from the
 *     environment alone
 *   - plane Poiseuille flow (BGK, TRT, regularised; D3Q19 and D3Q27) and Couette flow against
 *     the analytic profiles; a wall function that is exactly a no-slip wall in the sublayer
 *   - walls between cells: Bouzidi's interpolation against the staircase
 *   - an inlet and an outlet: mass flow, developed profile and the Hagen-Poiseuille pressure
 *     drop
 *   - forces on walls against the momentum put in; input power against viscous dissipation
 *   - mass conservation in closed and periodic boxes
 *   - the lid-driven cavity at Re 100 against Ghia, Ghia and Shin (1982)
 *   - checkpoint / restore and repeated runs bit for bit
 *
 * Tolerances come from the physics and the discretisation, stated with each check; they are
 * not to be loosened.
 */
#include "fluid_cases.h"

#include "thermo/thermo.h"

/* ------------------------------------------------------------------ lattices */

static void test_lattice(void) {
    for (int l = 0; l < 2; ++l) {
        FlLatticeDef L;
        fl_lattice_get(l ? FL_D3Q27 : FL_D3Q19, &L);
        CHECK(L.q == (l ? 27 : 19));
        double s0 = 0.0, s1[3] = {0, 0, 0}, s2[3][3] = {{0}}, e4 = 0.0;
        for (int i = 0; i < L.q; ++i) {
            s0 += L.w[i];
            for (int a = 0; a < 3; ++a) {
                s1[a] += L.w[i] * L.c[i][a];
                for (int b = 0; b < 3; ++b) {
                    s2[a][b] += L.w[i] * L.c[i][a] * L.c[i][b];
                }
            }
            CHECK(L.opp[L.opp[i]] == i);
            for (int a = 0; a < 3; ++a) {
                CHECK(L.c[L.opp[i]][a] == -L.c[i][a]);
                CHECK(L.c[L.refl[a][i]][a] == -L.c[i][a]);
            }
            if (i > 0) {
                CHECK(L.opp[i] == (i % 2 ? i + 1 : i - 1));
            }
        }
        /* fourth moments: sum w c_a c_b c_c c_d = (d_ab d_cd + d_ac d_bd + d_ad d_bc) / 9 */
        for (int a = 0; a < 3; ++a) {
            for (int b = 0; b < 3; ++b) {
                for (int c = 0; c < 3; ++c) {
                    for (int d = 0; d < 3; ++d) {
                        double s = 0.0;
                        for (int i = 0; i < L.q; ++i) {
                            s += L.w[i] * L.c[i][a] * L.c[i][b] * L.c[i][c] * L.c[i][d];
                        }
                        const double want =
                            ((a == b && c == d) + (a == c && b == d) + (a == d && b == c)) / 9.0;
                        e4 = fmax(e4, fabs(s - want));
                    }
                }
            }
        }
        CHECK_NEAR(s0, 1.0, 1e-15);
        for (int a = 0; a < 3; ++a) {
            CHECK_NEAR(s1[a], 0.0, 1e-15);
            for (int b = 0; b < 3; ++b) {
                CHECK_NEAR(s2[a][b], a == b ? 1.0 / 3.0 : 0.0, 1e-15);
            }
        }
        CHECK(e4 < 1e-15);
    }
}

/* ------------------------------------------------------------------ gases and walls */

static void test_transport(void) {
    double mu, k;
    /* Incropera et al., Table A.4 at 300 K: air 184.6e-7 Pa s and 26.3e-3 W/(m K); carbon
     * dioxide 149e-7 and 16.55e-3. Sutherland's fits hold these to a few per cent. */
    CHECK(hem_gas_transport("air", 300.0, &mu, &k) == 0);
    printf("  air at 300 K: mu %.4e Pa s, k %.4e W/(m K)\n", mu, k);
    CHECK(fabs(mu / 1.846e-5 - 1.0) < 0.01);
    CHECK(fabs(k / 0.0263 - 1.0) < 0.03);
    CHECK(hem_gas_transport("CO2", 300.0, &mu, &k) == 0);
    CHECK(fabs(mu / 1.49e-5 - 1.0) < 0.03);
    CHECK(fabs(k / 0.01655 - 1.0) < 0.06);
    CHECK(hem_gas_transport("argon", 300.0, &mu, NULL) == 0);
    CHECK(fabs(mu / 2.27e-5 - 1.0) < 0.03); /* CRC: 22.7 uPa s at 300 K */
    CHECK(hem_gas_transport("xenon", 300.0, &mu, &k) != 0);
    /* a mixture of one gas is that gas; dry air by composition is close to air itself */
    const char one[1][16] = {"N2"};
    const double x1[1] = {1.0};
    HemGasMixture gm;
    char err[256];
    CHECK(hem_gas_mixture(1, one, x1, 250.0, &gm, err, sizeof err) == 0);
    CHECK(hem_gas_transport("nitrogen", 250.0, &mu, &k) == 0);
    CHECK_NEAR(gm.mu, mu, 1e-18);
    CHECK_NEAR(gm.k, k, 1e-15);
    CHECK_NEAR(gm.molar_mass, 0.0280134, 1e-12);
    const char air[3][16] = {"N2", "O2", "Ar"};
    const double xa[3] = {0.7808, 0.2095, 0.0093};
    CHECK(hem_gas_mixture(3, air, xa, 300.0, &gm, err, sizeof err) == 0);
    printf("  N2/O2/Ar at 300 K by Wilke's rule: mu %.4e Pa s, M %.5f kg/mol, gamma %.4f\n", gm.mu,
           gm.molar_mass, gm.gamma);
    CHECK(fabs(gm.mu / 1.846e-5 - 1.0) < 0.02);
    CHECK(fabs(gm.molar_mass / 0.0289647 - 1.0) < 1e-3);
    CHECK(fabs(gm.gamma - 1.4) < 0.01);
    const char bad[1][16] = {"unobtainium"};
    CHECK(hem_gas_mixture(1, bad, x1, 300.0, &gm, err, sizeof err) != 0);
    CHECK(strstr(err, "unobtainium") != NULL);
}

static void test_wall_law(void) {
    const double nu = 1e-6, y = 1e-3;
    /* the viscous sublayer: u+ = y+ */
    double ut = 5.0 * nu / y; /* y+ = 5 */
    CHECK_NEAR(fl_wall_utau(ut * 5.0, y, nu), ut, 1e-12 * ut);
    CHECK(fl_wall_slip(ut * 5.0, y, nu) < 1e-12 * ut);
    /* the log layer: u+ = ln(y+) / 0.41 + 5.2 */
    ut = 200.0 * nu / y; /* y+ = 200 */
    const double u = ut * (log(200.0) / 0.41 + 5.2);
    CHECK_NEAR(fl_wall_utau(u, y, nu), ut, 1e-9 * ut);
    /* the two laws meet near y+ = 11.06 */
    ut = 11.06 * nu / y;
    const double lin = ut * 11.06, lg = ut * (log(11.06) / 0.41 + 5.2);
    CHECK(fabs(lin - lg) < 1e-3 * lin);
    CHECK(fl_wall_utau(0.0, y, nu) == 0.0);
}

/* ------------------------------------------------------------------ set-up */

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

static void box_scene(char *buf, size_t size, const char *cell, const char *physics) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"box\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
             "\"viscosity\":0.1}},{\"name\":\"steel\",\"eps_r\":1}],"
             "\"objects\":[{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"steel\","
             "\"center\":[0.006,0.006,0.006],\"radius\":0.002}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.012,0.012,0.012],"
             "\"cell\":%s}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"r\",%s}]}",
             cell, physics);
}

static void test_refusals(void) {
    static char json[4096];
    box_scene(json, sizeof json, "[0.001,0.001,0.002]",
              "\"background\":\"oil\",\"velocity_scale\":0.01");
    CHECK(refused_with(json, "cubic cells"));
    box_scene(json, sizeof json, "0.001", "\"background\":\"oil\"");
    CHECK(refused_with(json, "velocity_scale"));
    box_scene(json, sizeof json, "0.001",
              "\"background\":\"oil\",\"velocity_scale\":0.01,\"time_step\":1");
    CHECK(refused_with(json, "Mach number"));
    box_scene(json, sizeof json, "0.001",
              "\"background\":\"oil\",\"boundaries\":[{\"where\":\"surface\","
              "\"type\":\"velocity\"}]");
    CHECK(refused_with(json, "can only be walls"));
    box_scene(json, sizeof json, "0.001",
              "\"background\":\"oil\",\"velocity_scale\":0.01,\"boundaries\":[{\"where\":"
              "\"xmin\",\"type\":\"periodic\"}]");
    CHECK(refused_with(json, "must both be periodic"));
    box_scene(json, sizeof json, "0.001", "\"background\":\"none\",\"velocity_scale\":0.01");
    CHECK(refused_with(json, "no cell of the region holds a fluid"));
    box_scene(json, sizeof json, "0.001",
              "\"background\":\"oil\",\"velocity_scale\":0.01,\"units\":{\"length\":0.001}");
    CHECK(refused_with(json, "SI units"));
    /* water at 1 m/s on 1 mm cells: a cell Reynolds number of about 1200 */
    box_scene(json, sizeof json, "0.001",
              "\"background\":\"water\",\"boundaries\":[{\"where\":\"xmin\","
              "\"type\":\"velocity\",\"velocity\":[1,0,0]},{\"where\":\"xmax\","
              "\"type\":\"pressure\"}]");
    CHECK(refused_with(json, "under-resolved"));
    /* ...which a turbulence model accepts */
    box_scene(json, sizeof json, "0.001",
              "\"background\":\"water\",\"turbulence\":\"smagorinsky\",\"boundaries\":[{"
              "\"where\":\"xmin\",\"type\":\"velocity\",\"velocity\":[1,0,0]},{\"where\":"
              "\"xmax\",\"type\":\"pressure\"}]");
    HemWorld *w = fl_must_build(json);
    if (w) {
        FlReport r;
        memset(&r, 0, sizeof r);
        CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
        /* the time step from the inlet's speed at the target Mach number 0.1 */
        CHECK_NEAR(r.dt, 0.1 * sqrt(1.0 / 3.0) * 1e-3 / 1.0, 1e-15);
        CHECK(r.tau > 0.5 && r.tau < 0.505);
        CHECK(fabs(r.rho0 - 996.51) < 1e-9);
        hem_world_destroy(w);
    }
    /* a very viscous fluid: the time step shrinks so tau stays at max_tau */
    box_scene(json, sizeof json, "0.001",
              "\"background\":\"oil\",\"velocity_scale\":0.001,\"max_tau\":1.5");
    w = fl_must_build(json);
    if (w) {
        FlReport r;
        memset(&r, 0, sizeof r);
        CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
        CHECK_NEAR(r.tau, 1.5, 1e-12);
        CHECK_NEAR(r.nu, 1e-4, 1e-16);
        hem_world_destroy(w);
    }
}

/* The air of Mars from the environment alone: density and viscosity of its CO2, N2 and Ar at
 * 610 Pa and 210 K. */
static void test_mars(void) {
    static const char *json =
        "{\"schema_version\":2,\"name\":\"mars\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.1},"
        "\"time\":{\"steps\":1},"
        "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[0,0,-3.72076]},"
        "\"ambient\":{\"pressure\":610,\"temperature\":210,"
        "\"composition\":{\"CO2\":0.951,\"N2\":0.0259,\"Ar\":0.0194}}},"
        "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.8,0.8,0.8],\"cell\":0.1}],"
        "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"r\","
        "\"turbulence\":\"wale\",\"boundaries\":[{\"where\":\"xmin\",\"type\":\"velocity\","
        "\"velocity\":[5,0,0],\"ramp_time\":0.02},{\"where\":\"xmax\",\"type\":\"outflow\"}]}]}";
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    const char sp[3][16] = {"CO2", "N2", "Ar"};
    const double x[3] = {0.951, 0.0259, 0.0194};
    HemGasMixture gm;
    char err[256];
    CHECK(hem_gas_mixture(3, sp, x, 210.0, &gm, err, sizeof err) == 0);
    const double rho = 610.0 * gm.molar_mass / (HEM_R_UNIVERSAL * 210.0);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
    printf("  Mars: rho %.5f kg/m^3, nu %.4e m^2/s, Re %.0f at 5 m/s over 0.8 m\n", r.rho0, r.nu,
           r.reynolds);
    CHECK_NEAR(r.rho0, rho, 1e-12 * rho);
    CHECK_NEAR(r.nu, gm.mu / rho, 1e-6 * gm.mu / rho);
    CHECK_NEAR(r.p0, 610.0, 1e-9);
    CHECK(fl_run(w, 0.05, 0.05) == 0);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ channels */

static void test_poiseuille(void) {
    struct {
        const char *extra, *label;
        double tol;
    } cases[] = {
        /* TRT with the magic parameter 3/16 puts the walls exactly half way: the parabola is
         * the scheme's exact steady state, so only the e^-12 of the transient is left */
        {",\"collision\":\"trt\"", "TRT, D3Q19", 1e-4},
        {",\"collision\":\"trt\",\"lattice\":\"d3q27\"", "TRT, D3Q27", 1e-4},
        /* BGK and the regularised collision place the walls a little off half way at tau 0.8:
         * second order in the cell size, below 1 % on 16 cells */
        {",\"collision\":\"bgk\"", "BGK, D3Q19", 1e-2},
        {",\"collision\":\"regularized\"", "regularised, D3Q19", 1e-2},
        {",\"collision\":\"regularized\",\"lattice\":\"d3q27\"", "regularised, D3Q27", 1e-2},
    };
    for (size_t c = 0; c < sizeof cases / sizeof cases[0]; ++c) {
        const double e = fl_poiseuille_error("cpu", cases[c].extra);
        printf("  Poiseuille, %s: largest error %.3e of the centre velocity\n", cases[c].label, e);
        CHECK(e < cases[c].tol);
    }
}

static double couette(double y, const double *p) {
    return p[0] * y / p[1]; /* p: U, H */
}

static void test_couette(void) {
    const int ny = 16;
    const double dx = 1e-3, nu = 1e-4, U = 0.01, H = ny * dx;
    static char json[8192];
    double prof[2][16];
    for (int wf = 0; wf < 2; ++wf) {
        fl_channel_scene(json, sizeof json, "cpu", ny, dx, nu, 0.0, U, 1e-3,
                         wf ? ",{\"where\":\"ymin\",\"type\":\"wall\",\"wall_function\":"
                              "\"log\"}"
                            : NULL,
                         ",\"collision\":\"bgk\"");
        HemWorld *w = fl_must_build(json);
        if (!w) {
            return;
        }
        const double par[2] = {U, H};
        CHECK(fl_run(w, 12.0 * H * H / (FL_PI * FL_PI * nu), 0.25) == 0);
        const double e = fl_profile_error(w, ny, dx, couette, par);
        printf("  Couette (BGK%s): largest error %.3e of the wall speed\n",
               wf ? ", log wall function on the wall at rest" : "", e);
        /* a linear profile is exact for half-way walls whatever tau */
        CHECK(e < 1e-4);
        for (int j = 0; j < ny; ++j) {
            prof[wf][j] = fl_u(w, "fl", 0, 0, (unsigned)j, 0);
        }
        hem_world_destroy(w);
    }
    /* in the viscous sublayer the wall function is exactly a no-slip wall */
    double d = 0.0;
    for (int j = 0; j < ny; ++j) {
        d = fmax(d, fabs(prof[0][j] - prof[1][j]));
    }
    printf("  wall function in the sublayer: profiles differ by %.2e m/s\n", d);
    CHECK(d < 1e-10 * U);
}

/* Walls between cells: a channel whose walls are bodies at y = 2.3 and 17.7 cells. */
static double bouzidi_error(const char *interp, double *force_x, double *mass, double *g_out) {
    const double dx = 1e-3, nu = 1e-4, y0 = 2.3e-3, y1 = 17.7e-3, H = y1 - y0, umax = 0.01;
    const double g = 8.0 * nu * umax / (H * H);
    static char json[8192];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"walls\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
             "\"viscosity\":0.1}},{\"name\":\"steel\",\"eps_r\":1}],"
             "\"objects\":[{\"name\":\"lo\",\"type\":\"box\",\"material\":\"steel\","
             "\"min\":[-1,-1,-1],\"max\":[1,%.17g,1]},{\"name\":\"hi\",\"type\":\"box\","
             "\"material\":\"steel\",\"min\":[-1,%.17g,-1],\"max\":[1,1,1]}],"
             "\"regions\":[{\"name\":\"ch\",\"min\":[0,0,0],\"max\":[%.17g,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"ch\","
             "\"background\":\"oil\",\"device\":\"cpu\",\"time_step\":0.001,"
             "\"collision\":\"trt\",\"body_force\":[%.17g,0,0],\"velocity_scale\":0.01,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},"
             "{\"where\":\"xmax\",\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":"
             "\"periodic\"},{\"where\":\"zmax\",\"type\":\"periodic\"},"
             "{\"where\":\"surface\",\"type\":\"wall\",\"interpolation\":\"%s\"}],"
             "\"forces\":[{\"name\":\"walls\",\"material\":\"steel\"}]}]}",
             y0, y1, dx, 20 * dx, dx, dx, g, interp);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return INFINITY;
    }
    double e = INFINITY;
    if (fl_run(w, 12.0 * H * H / (FL_PI * FL_PI * nu), 0.25) == 0) {
        e = 0.0;
        for (int j = 2; j < 18; ++j) {
            const double y = (j + 0.5) * dx;
            const double ue = g / (2.0 * nu) * (y - y0) * (y1 - y);
            e = fmax(e, fabs(fl_u(w, "fl", 0, 0, (unsigned)j, 0) - ue) / umax);
        }
        FlReport r;
        memset(&r, 0, sizeof r);
        CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0 && r.nforce == 1);
        *force_x = r.force[0].force[0];
        *mass = r.mass;
        *g_out = g;
    }
    hem_world_destroy(w);
    return e;
}

static void test_bouzidi(void) {
    double fb = 0.0, mb = 0.0, gb = 0.0, fs = 0.0, ms = 0.0, gs = 0.0;
    const double eb = bouzidi_error("bouzidi", &fb, &mb, &gb);
    const double es = bouzidi_error("bounce_back", &fs, &ms, &gs);
    printf("  walls 0.3 cells off the cell faces: Bouzidi %.3e, staircase %.3e of the centre "
           "velocity\n",
           eb, es);
    /* the staircase moves each wall by 0.2 to 0.3 cells (about 8 % of the flow); Bouzidi's
     * interpolation keeps them in place to second order */
    CHECK(eb < 0.02);
    CHECK(es > 4.0 * eb);
    /* momentum: at steady state the walls take what the body force puts in, exactly for
     * bounce-back (momentum exchange is the scheme's own momentum flux) */
    printf("  force on the walls %.6e N against the body force %.6e N (bounce-back), %.6e N "
           "against %.6e N (Bouzidi)\n",
           fs, ms * gs, fb, mb * gb);
    CHECK(fabs(fs - ms * gs) < 1e-4 * ms * gs);
    CHECK(fabs(fb - mb * gb) < 0.02 * mb * gb);
}

/* A channel with a parabolic inlet and a pressure outlet: developed flow, the same mass flow
 * through every section, and the pressure gradient of Hagen-Poiseuille, 8 mu U / H^2. */
static void test_inlet_outlet(void) {
    static char json[8192];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"duct\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
             "\"viscosity\":0.1}}],"
             "\"regions\":[{\"name\":\"ch\",\"min\":[0,0,0],\"max\":[0.048,0.016,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"ch\","
             "\"background\":\"oil\",\"device\":\"cpu\",\"time_step\":0.001,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"velocity\",\"velocity\":[0.01,0,0],"
             "\"profile\":\"parabolic\"},{\"where\":\"xmax\",\"type\":\"pressure\"},"
             "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":"
             "\"periodic\"}],"
             "\"planes\":[{\"name\":\"a\",\"axis\":\"x\",\"position\":0.0125},"
             "{\"name\":\"b\",\"axis\":\"x\",\"position\":0.0365}]}]}");
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    CHECK(fl_run(w, 6.0, 0.5) == 0);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0 && r.nplane == 2);
    if (r.nplane == 2) {
        const FlPlaneReport *a = &r.plane[0], *b = &r.plane[1];
        const double mu = 0.1, U = 0.01, H = 0.016, dxp = 0.024;
        const double want = 8.0 * mu * U * dxp / (H * H);
        printf("  duct: mass flow %.6e and %.6e kg/s, mean velocity %.5f m/s (2U/3 = %.5f), "
               "pressure drop %.5f Pa (Hagen-Poiseuille %.5f Pa)\n",
               a->mass_flow, b->mass_flow, b->mean_velocity, 2.0 * U / 3.0,
               a->mean_pressure - b->mean_pressure, want);
        /* steady: what comes in at one section leaves at the next */
        CHECK(fabs(a->mass_flow - b->mass_flow) < 5e-3 * fabs(a->mass_flow));
        /* the inlet's parabola sampled at cell centres carries 2/3 of its peak to 1 % */
        CHECK(fabs(b->mean_velocity / (2.0 * U / 3.0) - 1.0) < 0.03);
        CHECK(fabs((a->mean_pressure - b->mean_pressure) / want - 1.0) < 0.05);
    }
    hem_world_destroy(w);
}

/* Energy: in steady Poiseuille flow the body force's power is dissipated by viscosity. */
static void test_energy_budget(void) {
    const int ny = 16;
    const double dx = 1e-3, nu = 1e-4, H = ny * dx, umax = 0.01;
    const double g = 8.0 * nu * umax / (H * H);
    static char json[8192];
    fl_channel_scene(json, sizeof json, "cpu", ny, dx, nu, g, 0.0, 1e-3, NULL,
                     ",\"collision\":\"trt\"");
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    CHECK(fl_run(w, 12.0 * H * H / (FL_PI * FL_PI * nu), 0.25) == 0);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
    printf("  Poiseuille: power in %.6e W, dissipated %.6e W; kinetic energy %.4e J\n", r.power_in,
           r.dissipation, r.kinetic_energy);
    /* the midpoint sums of g u and nu (du/dy)^2 over 16 cells differ by 0.6 % */
    CHECK(fabs(r.dissipation / r.power_in - 1.0) < 0.02);
    HemModuleStats st;
    memset(&st, 0, sizeof st);
    CHECK(hem_world_module_stats(w, 0, &st) == 0);
    CHECK(st.energy_in > 0.0 && st.energy_lost > 0.0);
    CHECK_NEAR(st.energy_stored, r.kinetic_energy + r.compression_energy, 1e-12 * r.kinetic_energy);
    /* the budget closes: in = stored + dissipated, to the trapezoids of the windows */
    CHECK(fabs(st.energy_in - st.energy_stored - st.energy_lost) < 0.03 * st.energy_in);
    hem_world_destroy(w);
}

/* Energy in a transient: a slab of fluid set moving in a closed periodic box launches sound
 * both ways. The kinetic energy turns into compression energy and back while viscosity takes
 * its share, so the budget closes only with the compression energy counted:
 * stored (kinetic + compression) + dissipated stays what it was after the first step. */
static void test_energy_transient(void) {
    static const char *json =
        "{\"schema_version\":2,\"name\":\"slab\",\"domain\":{\"min\":0,\"max\":1,"
        "\"cell\":0.1},\"time\":{\"steps\":1},"
        "\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
        "\"viscosity\":0.01}}],"
        "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.064,0.001,0.001],"
        "\"cell\":0.001}],"
        "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"r\","
        "\"background\":\"oil\",\"device\":\"cpu\",\"time_step\":0.001,"
        "\"velocity_scale\":0.01,"
        "\"initial\":[{\"min\":[0.016,-1,-1],\"max\":[0.048,1,1],\"velocity\":[0.01,0,0]}],"
        "\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]}]}";
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    const double dt = 0.001;
    CHECK(fl_run(w, dt, dt) == 0);
    HemModuleStats s0, s1;
    memset(&s0, 0, sizeof s0);
    memset(&s1, 0, sizeof s1);
    CHECK(hem_world_module_stats(w, 0, &s0) == 0);
    FlReport r0;
    memset(&r0, 0, sizeof r0);
    CHECK(fl_module_report(fl_state(w, "fl"), &r0) == 0);
    /* about one and a half crossings of the box by sound (c_s = 0.577 m/s, 64 mm), in windows
     * of a step so the trapezoids follow the waves */
    CHECK(fl_run(w, 0.16, dt) == 0);
    CHECK(hem_world_module_stats(w, 0, &s1) == 0);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
    const double e0 = s0.energy_stored + s0.energy_lost;
    const double e1 = s1.energy_stored + s1.energy_lost;
    const double ke_only = r.kinetic_energy + s1.energy_lost;
    printf("  sound in a closed box: kinetic %.4e -> %.4e J, compression %.4e -> %.4e J, "
           "dissipated %.4e J; kinetic + compression + dissipated %.6e -> %.6e J (%.2e); "
           "without compression %.2e\n",
           r0.kinetic_energy, r.kinetic_energy, r0.compression_energy, r.compression_energy,
           s1.energy_lost, e0, e1, e1 / e0 - 1.0, ke_only / e0 - 1.0);
    /* the steady budget's tolerance (3 %), now in a transient */
    CHECK(fabs(e1 / e0 - 1.0) < 0.03);
    CHECK(r.compression_energy > 0.0);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ conservation */

static void test_mass(void) {
    static char json[4096];
    const char *variants[3] = {
        "\"interpolation\":\"bounce_back\"",
        "\"interpolation\":\"bounce_back\",\"angular_velocity\":[0,0,3]",
        "\"interpolation\":\"bouzidi\"",
    };
    for (int v = 0; v < 3; ++v) {
        char phys[1024];
        snprintf(phys, sizeof phys,
                 "\"background\":\"oil\",\"device\":\"cpu\",\"velocity_scale\":0.01,"
                 "\"time_step\":0.001,\"initial_velocity\":[0.01,0.004,0],"
                 "\"body_force\":[0,0,0.05],\"boundaries\":[{\"where\":\"xmin\",\"type\":"
                 "\"periodic\"},{\"where\":\"xmax\",\"type\":\"periodic\"},"
                 "{\"where\":\"surface\",\"type\":\"wall\",%s}]",
                 variants[v]);
        box_scene(json, sizeof json, "0.001", phys);
        HemWorld *w = fl_must_build(json);
        if (!w) {
            continue;
        }
        CHECK(fl_run(w, 1.0, 0.25) == 0);
        FlReport r;
        memset(&r, 0, sizeof r);
        CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
        const double drift = fabs(r.mass / r.mass_initial - 1.0);
        printf("  closed and periodic box with a %s ball: mass changed by %.2e\n",
               v == 0   ? "bounce-back"
               : v == 1 ? "spinning bounce-back"
                        : "Bouzidi",
               drift);
        /* half-way walls, at rest or sliding along themselves, keep the mass to round-off;
         * Bouzidi's interpolation is not exactly conservative */
        CHECK(drift < (v < 2 ? 1e-12 : 1e-3));
        hem_world_destroy(w);
    }
}

/* ------------------------------------------------------------------ the lid-driven cavity */

/* Ghia, Ghia and Shin (1982), Re 100: u on the vertical centre line, v on the horizontal. */
static const double k_ghia_y[17] = {1.0000, 0.9766, 0.9688, 0.9609, 0.9531, 0.8516,
                                    0.7344, 0.6172, 0.5000, 0.4531, 0.2813, 0.1719,
                                    0.1016, 0.0703, 0.0625, 0.0547, 0.0000};
static const double k_ghia_u[17] = {1.00000,  0.84123,  0.78871,  0.73722,  0.68717,  0.23151,
                                    0.00332,  -0.13641, -0.20581, -0.21090, -0.15662, -0.10150,
                                    -0.06434, -0.04775, -0.04192, -0.03717, 0.00000};
static const double k_ghia_x[17] = {1.0000, 0.9688, 0.9609, 0.9531, 0.9453, 0.9063,
                                    0.8594, 0.8047, 0.5000, 0.2344, 0.2266, 0.1563,
                                    0.0938, 0.0781, 0.0703, 0.0625, 0.0000};
static const double k_ghia_v[17] = {0.00000,  -0.05906, -0.07391, -0.08864, -0.10313, -0.16914,
                                    -0.22445, -0.24533, 0.05454,  0.17527,  0.17507,  0.16077,
                                    0.12317,  0.10890,  0.10091,  0.09233,  0.00000};

/* Linear interpolation of a centre line sampled at cell centres, with the wall values at the
 * ends (lo at 0, hi at 1). */
static double line_at(const double *v, int n, double s, double lo, double hi) {
    const double x = s * n - 0.5;
    if (x <= 0.0) {
        return lo + (v[0] - lo) * (s * n) / 0.5;
    }
    if (x >= n - 1) {
        return v[n - 1] + (hi - v[n - 1]) * (s * n - (n - 0.5)) / 0.5;
    }
    const int i = (int)floor(x);
    return v[i] + (v[i + 1] - v[i]) * (x - i);
}

static void test_cavity(void) {
    const int n = 64;
    static char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"cavity\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
             "\"viscosity\":0.01}}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[1,1,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"fl\",\"device\":\"cpu\","
             "\"boundaries\":[{\"where\":\"ymax\",\"type\":\"wall\",\"velocity\":[1,0,0]},"
             "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":"
             "\"periodic\"}]}]}",
             1.0 / n, 1.0 / n);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    CHECK(fl_run(w, 20.0, 1.0) == 0);
    double u[64], v[64];
    for (int k = 0; k < n; ++k) {
        u[k] = 0.5 * (fl_u(w, "fl", 0, 31, (unsigned)k, 0) + fl_u(w, "fl", 0, 32, (unsigned)k, 0));
        v[k] = 0.5 * (fl_u(w, "fl", 1, (unsigned)k, 31, 0) + fl_u(w, "fl", 1, (unsigned)k, 32, 0));
    }
    double eu = 0.0, ev = 0.0;
    for (int i = 0; i < 17; ++i) {
        eu = fmax(eu, fabs(line_at(u, n, k_ghia_y[i], 0.0, 1.0) - k_ghia_u[i]));
        ev = fmax(ev, fabs(line_at(v, n, k_ghia_x[i], 0.0, 0.0) - k_ghia_v[i]));
    }
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
    printf("  lid-driven cavity, Re %.1f on 64 x 64 cells: largest difference from Ghia et al. "
           "%.4f (u) and %.4f (v) of the lid speed; u_min %.4f (Ghia -0.2109)\n",
           r.reynolds, eu, ev, line_at(u, n, 0.4531, 0.0, 1.0));
    /* Ghia's 129 x 129 multigrid solution; 64 cells and Mach 0.1 compressibility stay within
     * 2 % of the lid speed */
    CHECK(eu < 0.02);
    CHECK(ev < 0.02);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ checkpoints */

static void test_checkpoint(void) {
    static char json[8192];
    fl_busy_scene(json, sizeof json, "cpu", "d3q19", "regularized", "wale");
    HemWorld *a = fl_must_build(json);
    HemWorld *b = fl_must_build(json);
    HemWorld *c = fl_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(fl_run(a, 0.01, 0.005) == 0);
    void *mid = NULL;
    size_t nmid = 0;
    CHECK(hem_world_save_memory(a, &mid, &nmid) == 0);
    CHECK(fl_run(a, 0.02, 0.005) == 0);
    CHECK(hem_world_load_memory(b, mid, nmid) == 0);
    CHECK(fl_run(b, 0.02, 0.005) == 0);
    CHECK(fl_run(c, 0.02, 0.005) == 0);
    void *ea = NULL, *eb = NULL, *ec = NULL;
    size_t na = 0, nb = 0, nc = 0;
    CHECK(hem_world_save_memory(a, &ea, &na) == 0);
    CHECK(hem_world_save_memory(b, &eb, &nb) == 0);
    CHECK(hem_world_save_memory(c, &ec, &nc) == 0);
    CHECK(na == nb && na == nc);
    CHECK(na == nb && ea && eb && memcmp(ea, eb, na) == 0); /* restored = continued */
    CHECK(na == nc && ea && ec && memcmp(ea, ec, na) == 0); /* repeated runs alike */
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(a, "fl"), &r) == 0);
    printf("  busy scene: %ld steps, %zu samples, forces %.3e / %.3e N, flow in %.4e kg/s, "
           "Mach %.3f\n",
           r.steps, r.samples, r.force[0].force[0], r.force[1].force[0], r.plane[0].mass_flow,
           r.mach_max);
    CHECK(r.nforce == 2 && r.nprobe == 2 && r.nplane == 2 && r.samples > 10);
    CHECK(isfinite(r.force[0].force[0]) && isfinite(r.force[1].force[2]));
    CHECK(r.plane[0].mass_flow > 0.0);
    size_t ns = 0;
    const double *ps = fl_module_probe_series(fl_state(a, "fl"),
                                              fl_module_probe_find(fl_state(a, "fl"), "a"), &ns);
    CHECK(ps && ns == r.samples && isfinite(ps[4 * 2 * (ns - 1)]));
    /* a damaged checkpoint is refused and changes nothing */
    if (mid && nmid > 64) {
        ((unsigned char *)mid)[nmid / 2] ^= 0x55u;
        CHECK(hem_world_load_memory(c, mid, nmid) != 0);
    }
    hem_world_free(mid);
    hem_world_free(ea);
    hem_world_free(eb);
    hem_world_free(ec);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

/* ------------------------------------------------------------------ examples */

static const char *g_examples = NULL;

/* The cylinder example with edits, run on the CPU in 1 s windows to `until`: whether it stays
 * stable, and where the fastest cell is. 0 when stable. */
static int cyl_variant(const char *label, const char *const *edits, double until) {
    char path[1024], err[1024] = "";
    snprintf(path, sizeof path, "%s/world/fluid_cylinder.json", g_examples);
    HemScene s;
    if (fl_load_example_edits(path, edits, &s) != 0) {
        return -1;
    }
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    if (!w) {
        printf("  %s: %s\n", label, err);
        return -1;
    }
    double t = 0.0;
    int rc = 0;
    while (rc == 0 && t < until - 1e-9) {
        t += 1.0;
        rc = hem_world_step(w, 1.0);
        const int fi = hem_world_find_field(w, "flow.u");
        HemFieldInfo info;
        if (fi < 0 || hem_world_field_info(w, fi, &info) != 0) {
            break;
        }
        const float *d = hem_world_field_data(w, fi);
        const size_t nx = info.count[0], ny = info.count[1], n = nx * ny * info.count[2];
        double best = 0.0;
        size_t bq = 0;
        for (size_t q = 0; q < n; ++q) {
            const double v = sqrt((double)d[q] * d[q] + (double)d[n + q] * d[n + q]);
            if (v > best || isnan(v)) {
                best = v;
                bq = q;
                if (isnan(v)) {
                    break;
                }
            }
        }
        if (rc != 0 || ((long)t % 10) == 0) {
            printf("  %s t=%.0f: fastest %.4g m/s at cell (%zu, %zu)%s%s\n", label, t, best,
                   bq % nx, (bq / nx) % ny, rc ? ": " : "", rc ? hem_world_error(w) : "");
        }
    }
    FlReport r;
    memset(&r, 0, sizeof r);
    if (fl_module_report(fl_state(w, "flow"), &r) == 0 && r.nforce == 1) {
        printf("  %s: %s to t=%.0f s; tau %.4f, St %.4f, Cd %.4f, mass drift %.3e\n", label,
               rc ? "stopped" : "stable", t, r.tau, r.force[0].strouhal, r.force[0].cd,
               (r.mass - r.mass_initial - r.mass_inflow) / r.mass_initial);
    }
    hem_world_destroy(w);
    return rc;
}

/* Regression: the cylinder example at Re 117 and Mach 0.1 (tau 0.515). It blew up after 22 to
 * 38 D / U: with BGK because the pressure outlet's anti-bounce-back reflected the outgoing
 * non-equilibrium of the vortices back into the box. With the outlet taking the zero-gradient
 * populations and moving the cell to its density, BGK holds to the example's 90 s (gpu.fluid
 * runs that); here 40 D / U with and without the absorbing layer. At this tau the regularised
 * collision still goes unstable in the wake (about 24 to 30 D / U, outlet or not) and TRT at
 * the velocity inlet (about 48 D / U): printed, not checked; docs/physics/fluids.md says so. */
static void test_outlet_regularized(void) {
    if (!g_examples) {
        return;
    }
    static const char *const ex[] = {"physics/flow/device", "\"cpu\"", NULL};
    static const char *const bare[] = {"physics/flow/device",
                                       "\"cpu\"",
                                       "physics/flow/boundaries/1/sponge",
                                       "0",
                                       "objects/cylinder/center",
                                       "[0.05,0.0502,-1]",
                                       NULL};
    static const char *const reg[] = {"physics/flow/device", "\"cpu\"", "physics/flow/collision",
                                      "\"regularized\"", NULL};
    CHECK(cyl_variant("Re 117, Mach 0.1, the example (BGK, outlet sponge)", ex, 40.0) == 0);
    CHECK(cyl_variant("Re 117, Mach 0.1, BGK, no sponge, 0.2 cells off", bare, 40.0) == 0);
    (void)cyl_variant("Re 117, Mach 0.1, regularised (known limit at this tau)", reg, 40.0);
}

/* Mass in the open cylinder example: the net inflow through its faces integrated over 1 s
 * windows and over 0.02 s windows for the start-up (10 s), against the change of mass. */
static void cyl_drift(double window, double *drift) {
    char path[1024], err[1024] = "";
    static const char *const cpu[] = {"physics/flow/device", "\"cpu\"", NULL};
    snprintf(path, sizeof path, "%s/world/fluid_cylinder.json", g_examples);
    HemScene s;
    *drift = NAN;
    if (fl_load_example_edits(path, cpu, &s) != 0) {
        return;
    }
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    if (!w) {
        return;
    }
    if (fl_run(w, 10.0, window) == 0) {
        FlReport r;
        memset(&r, 0, sizeof r);
        if (fl_module_report(fl_state(w, "flow"), &r) == 0) {
            *drift = (r.mass - r.mass_initial - r.mass_inflow) / r.mass_initial;
            printf("  cylinder start-up, windows of %g s: mass %.9e kg, initial %.9e kg, net "
                   "inflow %.6e kg; drift %.3e of the mass\n",
                   window, r.mass, r.mass_initial, r.mass_inflow, *drift);
        }
    }
    hem_world_destroy(w);
}

static void test_mass_open(void) {
    if (!g_examples) {
        return;
    }
    double coarse = NAN, fine = NAN;
    cyl_drift(1.0, &coarse);
    cyl_drift(0.02, &fine);
    CHECK(isfinite(coarse) && isfinite(fine));
    /* the books close to the bound the closed boxes with curved walls meet (1e-3 of the mass,
     * test_mass) once the open faces' flow is integrated finely; the 1 s windows' trapezoids
     * add a few 1e-4 in the start-up (the earlier -2 % came from the anti-bounce-back outlet
     * and the regularised collision, not from the windows) */
    printf("  windows of 1 s change the drift by %.2e of the mass\n", coarse - fine);
    CHECK(fabs(fine) < 1e-3);
}

static void test_examples(void) {
    static const char *const files[] = {"world/fluid_cylinder.json", "world/fluid_cavity.json",
                                        "world/fluid_mars_wind.json"};
    static const char *const modules[] = {"flow", "flow", "wind"};
    static const double run_for[] = {1.0, 1.0, 0.1};
    for (size_t i = 0; g_examples && i < sizeof files / sizeof files[0]; ++i) {
        char path[1024], err[1024] = "";
        snprintf(path, sizeof path, "%s/%s", g_examples, files[i]);
        HemScene s;
        CHECK(fl_load_example_cpu(path, modules[i], &s) == 0);
        HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
        if (!w) {
            printf("  %s: %s\n", files[i], err);
        }
        CHECK(w != NULL);
        hem_scene_free(&s);
        if (!w) {
            continue;
        }
        CHECK(fl_run(w, run_for[i], run_for[i]) == 0);
        const char *name = NULL;
        void *st = NULL;
        for (int m = 0; m < hem_world_module_count(w) && !st; ++m) {
            st = fl_world_module(w, m, &name);
        }
        FlReport r;
        memset(&r, 0, sizeof r);
        CHECK(st && fl_module_report(st, &r) == 0);
        if (st) {
            printf("  %s: Re %.0f, tau %.4f, dt %.3e s, %ld steps on the %s, Mach %.3f\n", files[i],
                   r.reynolds, r.tau, r.dt, r.steps, r.on_gpu ? "GPU" : "CPU", r.mach_max);
            CHECK(r.steps > 0 && r.mach_max < 0.3);
        }
        hem_world_destroy(w);
    }
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0); /* the last line is there if a test crashes */
    g_examples = argc > 1 ? argv[1] : NULL;
    RUN_TEST(test_lattice);
    RUN_TEST(test_transport);
    RUN_TEST(test_wall_law);
    RUN_TEST(test_refusals);
    RUN_TEST(test_mars);
    RUN_TEST(test_poiseuille);
    RUN_TEST(test_couette);
    RUN_TEST(test_bouzidi);
    RUN_TEST(test_inlet_outlet);
    RUN_TEST(test_energy_budget);
    RUN_TEST(test_energy_transient);
    RUN_TEST(test_mass);
    RUN_TEST(test_cavity);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_examples);
    RUN_TEST(test_outlet_regularized);
    RUN_TEST(test_mass_open);
    return TEST_EXIT();
}
