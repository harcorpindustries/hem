/*
 * Statics, thermal stress and modal analysis of the structures module on the CPU reference
 * (docs/physics/structures.md): the element's patch tests, uniaxial stress, a cantilever
 * against Timoshenko beam theory, self-weight, the thermal expansion of a bar (free, held, and
 * bent by a temperature gradient from a coupled heat module), the energy bookkeeping, clamped
 * plate modes against Leissa, the rigid-body modes of a free body, and checkpoints.
 */
#include "struct_cases.h"

#include "hem/hem.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ the element */

static void test_element(void) {
    const double h[3] = {0.01, 0.02, 0.005};
    const double E = 2e11, nu = 0.3;
    const double mu = E / (2.0 * (1.0 + nu)), lam = E * nu / ((1.0 + nu) * (1.0 - 2.0 * nu));
    static double ke[576], ge[24];
    double ce = 0.0;
    CHECK(sm_fe_element(h, lam, mu, 1e-5, 1, ke, ge, &ce) == 0);
    double asym = 0.0, scale = 0.0;
    for (int i = 0; i < 24; ++i) {
        for (int j = 0; j < 24; ++j) {
            asym = fmax(asym, fabs(ke[i * 24 + j] - ke[j * 24 + i]));
            scale = fmax(scale, fabs(ke[i * 24 + j]));
        }
    }
    /* rigid motions: three translations, three rotations */
    double worst = 0.0;
    for (int mode = 0; mode < 6; ++mode) {
        double u[24];
        for (int a = 0; a < 8; ++a) {
            const double x[3] = {(a & 1) * h[0], ((a >> 1) & 1) * h[1], ((a >> 2) & 1) * h[2]};
            for (int c = 0; c < 3; ++c) {
                if (mode < 3) {
                    u[3 * a + c] = c == mode ? 1e-3 : 0.0;
                } else {
                    /* rotation about axis r: omega x x */
                    const int r = mode - 3;
                    double w[3] = {0.0, 0.0, 0.0};
                    w[r] = 1e-3;
                    const double cr[3] = {w[1] * x[2] - w[2] * x[1], w[2] * x[0] - w[0] * x[2],
                                          w[0] * x[1] - w[1] * x[0]};
                    u[3 * a + c] = cr[c];
                }
            }
        }
        for (int i = 0; i < 24; ++i) {
            double f = 0.0;
            for (int j = 0; j < 24; ++j) {
                f += ke[i * 24 + j] * u[j];
            }
            worst = fmax(worst, fabs(f) / (scale * 1e-3 * h[1]));
        }
    }
    printf("  element: asymmetry %.1e, rigid motions load it with %.1e (relative)\n", asym / scale,
           worst);
    CHECK(asym <= 1e-12 * scale);
    CHECK(worst < 1e-10);
    /* a uniform temperature rise of a free brick: the thermal load equals K times the free
     * expansion alpha dT x */
    double u[24], err = 0.0;
    for (int a = 0; a < 8; ++a) {
        const double x[3] = {(a & 1) * h[0], ((a >> 1) & 1) * h[1], ((a >> 2) & 1) * h[2]};
        for (int c = 0; c < 3; ++c) {
            u[3 * a + c] = 1e-5 * x[c];
        }
    }
    for (int i = 0; i < 24; ++i) {
        double f = 0.0;
        for (int j = 0; j < 24; ++j) {
            f += ke[i * 24 + j] * u[j];
        }
        err = fmax(err, fabs(f - ge[i]) / fabs(ge[i]));
    }
    printf("  element: free thermal expansion matches the thermal load to %.1e\n", err);
    CHECK(err < 1e-10);
}

/* ------------------------------------------------------------------ static scenes */

static HemWorld *static_world(const char *region, const char *mats, const char *physics_extra,
                              const char *extra) {
    static char json[16384];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"s\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},\"materials\":[%s],%s"
             "\"regions\":[%s],"
             "\"physics\":[{\"name\":\"s\",\"kind\":\"struct\",\"region\":\"r\","
             "%s\"device\":\"cpu\",\"tolerance\":1e-10,%s}]}",
             mats, extra ? extra : "", region,
             strstr(physics_extra, "\"analysis\"") ? "" : "\"analysis\":\"static\",",
             physics_extra);
    return sm_must_build(json);
}

#define STEEL_MAT                                                                                  \
    "{\"name\":\"m\",\"eps_r\":1,\"mechanical\":{\"density\":7850,\"youngs_modulus\":2e11,"        \
    "\"poisson_ratio\":0.3,\"thermal_expansion\":1.2e-5}}"

/* The mean of component c of the displacement over the nodes of the face x = xf (of the
 * module's node field, via its report helper). */
static double face_mean(void *st, int axis, double at, int c) {
    return sm_module_face_mean(st, axis, at, c);
}

static void test_uniaxial(void) {
    HemWorld *w = static_world(
        "{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.1,0.03,0.02],\"cell\":0.01}", STEEL_MAT,
        "\"background\":\"m\",\"boundaries\":[{\"where\":\"xmin\",\"type\":\"symmetry\"},"
        "{\"where\":\"ymin\",\"type\":\"symmetry\"},{\"where\":\"zmin\",\"type\":\"symmetry\"}],"
        "\"loads\":[{\"kind\":\"traction\",\"where\":\"xmax\",\"direction\":[1,0,0],"
        "\"amount\":1e8}]",
        NULL);
    if (!w) {
        return;
    }
    CHECK(sm_run(w, 1.0, 1.0) == 0);
    void *st = sm_state(w, "s");
    const double ux = face_mean(st, 0, 0.1, 0), uy = face_mean(st, 1, 0.03, 1);
    const double ex = 1e8 / 2e11 * 0.1, ey = -0.3 * 1e8 / 2e11 * 0.03;
    SmReport r;
    sm_module_report(st, &r);
    printf("  uniaxial stress 100 MPa: elongation %.6g m (exact %.6g), contraction %.6g m (exact "
           "%.6g), von Mises %.6g MPa\n",
           ux, ex, uy, ey, r.vm_max / 1e6);
    CHECK(fabs(ux / ex - 1.0) < 1e-6);
    CHECK(fabs(uy / ey - 1.0) < 1e-6);
    CHECK(fabs(r.vm_max / 1e8 - 1.0) < 1e-6);
    hem_world_destroy(w);
}

/* A cantilever 0.4 m long, 20 mm wide, 40 mm deep, clamped at x = 0, a tip load of 1 kN down
 * spread over the end face. Timoshenko: w = P L^3 / (3 E I) + P L / (k G A), with Cowper's
 * shear coefficient k = 10 (1 + nu) / (12 + 11 nu) of a rectangle. */
static void test_cantilever(void) {
    const double L = 0.4, b = 0.02, hgt = 0.04, P = 1000.0, E = 2e11, nu = 0.3;
    const double I = b * hgt * hgt * hgt / 12.0, A = b * hgt, G = E / (2.0 * (1.0 + nu));
    const double kap = 10.0 * (1.0 + nu) / (12.0 + 11.0 * nu);
    const double w_ref = P * L * L * L / (3.0 * E * I) + P * L / (kap * G * A);
    double res[2];
    const double cells[2] = {0.01, 0.005};
    for (int k = 0; k < 2; ++k) {
        char region[256], phys[512];
        snprintf(region, sizeof region,
                 "{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.4,0.02,0.04],\"cell\":%g}", cells[k]);
        snprintf(phys, sizeof phys,
                 "\"background\":\"m\",\"boundaries\":[{\"where\":\"xmin\",\"type\":\"fixed\"}],"
                 "\"loads\":[{\"kind\":\"traction\",\"where\":\"xmax\",\"direction\":[0,0,-1],"
                 "\"amount\":%.17g}]",
                 P / A);
        HemWorld *w = static_world(region, STEEL_MAT, phys, NULL);
        if (!w) {
            return;
        }
        CHECK(sm_run(w, 1.0, 1.0) == 0);
        res[k] = -face_mean(sm_state(w, "s"), 0, L, 2);
        hem_world_destroy(w);
    }
    printf("  cantilever: tip deflection %.5g mm (10 mm cells), %.5g mm (5 mm), Timoshenko %.5g "
           "mm: %.2f %%, %.2f %%\n",
           1e3 * res[0], 1e3 * res[1], 1e3 * w_ref, 100.0 * (res[0] / w_ref - 1.0),
           100.0 * (res[1] / w_ref - 1.0));
    /* a 3D clamp adds a little root flexibility beam theory lacks; bricks with incompatible
     * modes are exact in bending: within 1.5 % on four cells through the depth, 1 % on eight */
    CHECK(fabs(res[0] / w_ref - 1.0) < 0.015);
    CHECK(fabs(res[1] / w_ref - 1.0) < 0.01);
}

/* A column under its own weight on a symmetry base, sides on symmetry planes: uniaxial strain,
 * u(top) = -rho g L^2 / (2 M), M = lambda + 2 mu (exact at the nodes for linear bricks). */
static void test_gravity(void) {
    HemWorld *w = static_world(
        "{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.02,0.02,2],\"cell\":0.01}", STEEL_MAT,
        "\"background\":\"m\",\"gravity\":\"standard\","
        "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"symmetry\"},"
        "{\"where\":\"xmax\",\"type\":\"symmetry\"},{\"where\":\"ymin\",\"type\":\"symmetry\"},"
        "{\"where\":\"ymax\",\"type\":\"symmetry\"},{\"where\":\"zmin\",\"type\":\"symmetry\"}]",
        NULL);
    if (!w) {
        return;
    }
    CHECK(sm_run(w, 1.0, 1.0) == 0);
    const double E = 2e11, nu = 0.3;
    const double M = E * (1.0 - nu) / ((1.0 + nu) * (1.0 - 2.0 * nu));
    const double ref = -7850.0 * 9.80665 * 4.0 / (2.0 * M);
    const double top = face_mean(sm_state(w, "s"), 2, 2.0, 2);
    printf("  column under its weight: top moves %.6g m, exact %.6g m\n", top, ref);
    CHECK(fabs(top / ref - 1.0) < 1e-6);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ thermal expansion */

static void test_thermal_bar(void) {
    const double alpha = 1.2e-5, dT = 100.0, L = 0.2, E = 2e11;
    /* free: it grows by alpha dT L and stays unstressed */
    HemWorld *w = static_world(
        "{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.2,0.02,0.02],\"cell\":0.01}", STEEL_MAT,
        "\"background\":\"m\",\"temperature_source\":\"fixed\",\"temperature\":393.15,"
        "\"reference_temperature\":293.15,"
        "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"symmetry\"},"
        "{\"where\":\"ymin\",\"type\":\"symmetry\"},{\"where\":\"zmin\",\"type\":\"symmetry\"}]",
        NULL);
    if (!w) {
        return;
    }
    CHECK(sm_run(w, 1.0, 1.0) == 0);
    void *st = sm_state(w, "s");
    const double grow = face_mean(st, 0, L, 0);
    SmReport r;
    sm_module_report(st, &r);
    printf("  free bar heated 100 K: grows %.6g m (alpha dT L = %.6g m), largest stress %.2g Pa\n",
           grow, alpha * dT * L, r.vm_max);
    CHECK(fabs(grow / (alpha * dT * L) - 1.0) < 1e-6);
    CHECK(r.vm_max < 1e-6 * E * alpha * dT);
    hem_world_destroy(w);
    /* held between two walls: sigma_xx = -E alpha dT, nothing moves along x */
    w = static_world("{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.2,0.02,0.02],\"cell\":0.01}",
                     STEEL_MAT,
                     "\"background\":\"m\",\"temperature_source\":\"fixed\","
                     "\"temperature\":393.15,\"reference_temperature\":293.15,"
                     "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"symmetry\"},"
                     "{\"where\":\"xmax\",\"type\":\"symmetry\"},"
                     "{\"where\":\"ymin\",\"type\":\"symmetry\"},"
                     "{\"where\":\"zmin\",\"type\":\"symmetry\"}]",
                     NULL);
    if (!w) {
        return;
    }
    CHECK(sm_run(w, 1.0, 1.0) == 0);
    st = sm_state(w, "s");
    const double sxx = sm_module_mean_stress(st, 0);
    printf("  bar held between walls, heated 100 K: sigma_xx %.6g MPa, -E alpha dT = %.6g MPa\n",
           sxx / 1e6, -E * alpha * dT / 1e6);
    CHECK(fabs(sxx / (-E * alpha * dT) - 1.0) < 1e-6);
    hem_world_destroy(w);
}

/* One tool: a heat module holds the top of a cantilever at 393.15 K and the bottom at
 * 293.15 K (steady conduction); the structures module takes its temperatures through a
 * coupling and bends. Thin-beam theory with the layers' own temperatures:
 *   kappa = 12 alpha sum_l T_l z_l h_l / h^3, tip deflection kappa L^2 / 2. */
static void test_heat_coupling(void) {
    static char json[16384];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"bimorph\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"m\",\"eps_r\":1,\"thermal\":{\"density\":7850,"
             "\"conductivity\":50,\"heat_capacity\":460},\"mechanical\":{\"density\":7850,"
             "\"youngs_modulus\":2e11,\"poisson_ratio\":0.3,\"thermal_expansion\":1.2e-5}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.4,0.02,0.04],"
             "\"cell\":0.005}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"m\",\"scheme\":\"steady\",\"initial_temperature\":293.15,"
             "\"boundaries\":[{\"where\":\"zmax\",\"type\":\"temperature\","
             "\"temperature\":393.15},{\"where\":\"zmin\",\"type\":\"temperature\","
             "\"temperature\":293.15}]},"
             "{\"name\":\"s\",\"kind\":\"struct\",\"region\":\"r\",\"analysis\":\"static\","
             "\"device\":\"cpu\",\"tolerance\":1e-10,\"background\":\"m\","
             "\"reference_temperature\":293.15,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"fixed\"}]}],"
             "\"couplings\":[{\"from\":\"heat.T\",\"to\":\"s.temperature\"}]}");
    HemWorld *w = sm_must_build(json);
    if (!w) {
        return;
    }
    CHECK(sm_run(w, 2.0, 1.0) == 0);
    /* the layers' temperatures as the heat module gives them */
    const int ft = hem_world_find_field(w, "heat.T");
    const float *T = hem_world_field_data(w, ft);
    const double hz = 0.005, h = 0.04;
    double sum = 0.0;
    for (int l = 0; l < 8; ++l) {
        const size_t cell = (size_t)80 * 4 * (size_t)l; /* i = 0, j = 0 of layer l */
        const double z = (l + 0.5) * hz - 0.5 * h;
        sum += (T[cell] - 293.15) * z * hz;
    }
    const double kappa = 12.0 * 1.2e-5 * sum / (h * h * h);
    /* the hot top grows: the beam curves down, the tip goes down */
    const double ref = -0.5 * kappa * 0.4 * 0.4;
    const double tip = face_mean(sm_state(w, "s"), 0, 0.4, 2);
    printf("  heat -> struct: a cantilever 100 K hotter on top bends %.5g mm, thin-beam theory "
           "%.5g mm (%.2f %%)\n",
           1e3 * tip, 1e3 * ref, 100.0 * (tip / ref - 1.0));
    /* a 3D clamp holds the root's thermal shear; beam theory has none: 2 % */
    CHECK(fabs(tip / ref - 1.0) < 0.02);
    hem_world_destroy(w);
}

/* The energy bookkeeping across solves: a transient heat module warms a held bar, a load
 * grows; the stored energy equals the work of the loads plus the work of thermal expansion
 * (each by the trapezoidal rule, exact for the quadratic energy). */
static void test_energy(void) {
    static char json[16384];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"e\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"m\",\"eps_r\":1,\"thermal\":{\"density\":7850,"
             "\"conductivity\":50,\"heat_capacity\":460},\"mechanical\":{\"density\":7850,"
             "\"youngs_modulus\":2e11,\"poisson_ratio\":0.3,\"thermal_expansion\":1.2e-5}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.1,0.02,0.02],"
             "\"cell\":0.01}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"m\",\"scheme\":\"backward_euler\",\"initial_temperature\":293.15,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"temperature\","
             "\"temperature\":493.15}]},"
             "{\"name\":\"s\",\"kind\":\"struct\",\"region\":\"r\",\"analysis\":\"static\","
             "\"device\":\"cpu\",\"tolerance\":1e-11,\"background\":\"m\","
             "\"reference_temperature\":293.15,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"fixed\"},"
             "{\"where\":\"xmax\",\"type\":\"symmetry\"}],"
             "\"loads\":[{\"kind\":\"traction\",\"where\":\"zmax\",\"direction\":[0,0,-1],"
             "\"amount\":2e6}]}],"
             "\"couplings\":[{\"from\":\"heat.T\",\"to\":\"s.temperature\"}]}");
    HemWorld *w = sm_must_build(json);
    if (!w) {
        return;
    }
    double worst = 0.0, stored = 0.0;
    for (int k = 1; k <= 6; ++k) {
        CHECK(sm_run(w, 20.0 * k, 20.0) == 0);
        HemModuleStats s;
        memset(&s, 0, sizeof s);
        hem_world_module_stats(w, 1, &s);
        stored = s.energy_stored;
        worst = fmax(worst, fabs(s.energy_stored - s.energy_in) / s.energy_stored);
    }
    printf("  energy bookkeeping over six heated windows: stored %.6g J, |stored - work in| up to "
           "%.1e of it\n",
           stored, worst);
    CHECK(stored > 0.0);
    CHECK(worst < 1e-6);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ modes */

/* A square steel plate 0.5 m wide and 10 mm thick clamped on all four edges. Kirchhoff (Leissa
 * 1969, Table 4.23): w a^2 sqrt(rho h / D) = 35.99 for the first mode, 73.41 for the second
 * (a pair), with D = E h^3 / (12 (1 - nu^2)). */
static void test_plate_modes(void) {
    HemWorld *w = static_world(
        "{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.5,0.5,0.01],\"cell\":[0.025,0.025,0.005]}",
        STEEL_MAT,
        "\"analysis\":\"modal\",\"modes\":4,\"background\":\"m\","
        "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"fixed\"},"
        "{\"where\":\"xmax\",\"type\":\"fixed\"},{\"where\":\"ymin\",\"type\":\"fixed\"},"
        "{\"where\":\"ymax\",\"type\":\"fixed\"}]",
        NULL);
    if (!w) {
        return;
    }
    CHECK(sm_run(w, 1.0, 1.0) == 0);
    void *st = sm_state(w, "s");
    const double E = 2e11, nu = 0.3, rho = 7850.0, a = 0.5, h = 0.01;
    const double D = E * h * h * h / (12.0 * (1.0 - nu * nu));
    const double f1 = 35.99 / (2.0 * SM_PI * a * a) * sqrt(D / (rho * h));
    const double f2 = 73.41 / (2.0 * SM_PI * a * a) * sqrt(D / (rho * h));
    int count = 0;
    const double *f = sm_module_frequencies(st, &count);
    CHECK(f && count == 4);
    if (f && count == 4) {
        printf("  clamped plate: %.2f, %.2f, %.2f Hz; Kirchhoff %.2f, %.2f (pair) Hz: %.2f %%, "
               "%.2f %%, %.2f %%\n",
               f[0], f[1], f[2], f1, f2, 100.0 * (f[0] / f1 - 1.0), 100.0 * (f[1] / f2 - 1.0),
               100.0 * (f[2] / f2 - 1.0));
        /* 20 bricks across, 2 through the thickness; at a / h = 50 the thickness shear Kirchhoff
         * ignores lowers the frequencies by well under 1 %: 2 % */
        CHECK(fabs(f[0] / f1 - 1.0) < 0.02);
        CHECK(fabs(f[1] / f2 - 1.0) < 0.02);
        CHECK(fabs(f[2] / f2 - 1.0) < 0.02);
        CHECK(fabs(f[1] / f[2] - 1.0) < 1e-4); /* the symmetric pair */
    }
    hem_world_destroy(w);
}

/* The modal solves by the banded Cholesky factorisation of K + s M (the default where it
 * fits) against the conjugate gradients: the same frequencies, and far faster on a
 * thin plate (K badly conditioned: thousands of iterations a solve). The plate of the
 * Structures view's example, examples/world/struct_plate_modes.json. */
static void plate_run(int direct, double f[6], int *used, double *seconds) {
    sm_modal_direct(direct);
    const double t0 = hem_clock_seconds(); /* the modes are found when the module is set up */
    HemWorld *w = static_world(
        "{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.3,0.3,0.01],\"cell\":[0.015,0.015,0.005]}",
        STEEL_MAT,
        "\"analysis\":\"modal\",\"modes\":6,\"background\":\"m\","
        "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"fixed\"},"
        "{\"where\":\"xmax\",\"type\":\"fixed\"},{\"where\":\"ymin\",\"type\":\"fixed\"},"
        "{\"where\":\"ymax\",\"type\":\"fixed\"}]",
        NULL);
    sm_modal_direct(1);
    *used = -1;
    if (!w) {
        return;
    }
    CHECK(sm_run(w, 1.0, 1.0) == 0);
    *seconds = hem_clock_seconds() - t0;
    const SmModes *md = sm_module_modes(sm_state(w, "s"));
    CHECK(md && md->count == 6 && md->converged);
    if (md && md->count == 6) {
        memcpy(f, md->freq, 6 * sizeof(double));
        *used = md->direct;
    }
    hem_world_destroy(w);
}

static void test_modes_direct(void) {
    double fd[6] = {0}, fc[6] = {0}, td = 0.0, tc = 0.0;
    int ud = -1, uc = -1;
    plate_run(1, fd, &ud, &td);
    plate_run(0, fc, &uc, &tc);
    CHECK(ud == 1); /* the plate's band fits */
    CHECK(uc == 0);
    double worst = 0.0;
    for (int i = 0; i < 6; ++i) {
        worst = fmax(worst, fabs(fd[i] / fc[i] - 1.0));
    }
    printf("  plate modes: %.2f .. %.2f Hz; banded Cholesky %.3f s, conjugate gradients %.3f s "
           "(%.0fx); frequencies agree to %.2g\n",
           fd[0], fd[5], td, tc, tc / fmax(td, 1e-9), worst);
    /* both converge the frequencies to 1e-9 relative; the solves' own errors (CG to 1e-10)
     * stay well below that */
    CHECK(worst < 1e-8);
}

static void test_free_modes(void) {
    HemWorld *w =
        static_world("{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.06,0.04,0.02],\"cell\":0.01}",
                     STEEL_MAT, "\"analysis\":\"modal\",\"modes\":7,\"background\":\"m\"", NULL);
    if (!w) {
        return;
    }
    CHECK(sm_run(w, 1.0, 1.0) == 0);
    void *st = sm_state(w, "s");
    int count = 0;
    const double *f = sm_module_frequencies(st, &count);
    CHECK(f && count == 7);
    if (f && count == 7) {
        double rigid = 0.0;
        for (int i = 0; i < 6; ++i) {
            rigid = fmax(rigid, f[i]);
        }
        printf("  free block: six rigid-body modes below %.3g Hz, the first elastic one %.5g Hz\n",
               rigid, f[6]);
        CHECK(rigid < 1e-3 * f[6]);
        CHECK(f[6] > 1e4);
    }
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ checkpoints */

static void test_checkpoint(void) {
    HemWorld *a = static_world(
        "{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.1,0.02,0.02],\"cell\":0.01}", STEEL_MAT,
        "\"background\":\"m\",\"boundaries\":[{\"where\":\"xmin\",\"type\":\"fixed\"}],"
        "\"temperature_source\":\"fixed\",\"temperature\":353.15,"
        "\"loads\":[{\"kind\":\"force\",\"position\":[0.1,0.01,0.01],\"direction\":[0,1,-1],"
        "\"amount\":500}]",
        NULL);
    HemWorld *b = static_world(
        "{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.1,0.02,0.02],\"cell\":0.01}", STEEL_MAT,
        "\"background\":\"m\",\"boundaries\":[{\"where\":\"xmin\",\"type\":\"fixed\"}],"
        "\"temperature_source\":\"fixed\",\"temperature\":353.15,"
        "\"loads\":[{\"kind\":\"force\",\"position\":[0.1,0.01,0.01],\"direction\":[0,1,-1],"
        "\"amount\":500}]",
        NULL);
    if (!a || !b) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        return;
    }
    CHECK(sm_run(a, 1.0, 1.0) == 0);
    void *blob = NULL;
    size_t size = 0;
    CHECK(hem_world_save_memory(a, &blob, &size) == 0);
    CHECK(hem_world_load_memory(b, blob, size) == 0);
    const int fa = hem_world_find_field(a, "s.u"), fb = hem_world_find_field(b, "s.u");
    HemFieldInfo fi;
    hem_world_field_info(a, fa, &fi);
    const int same = memcmp(hem_world_field_data(a, fa), hem_world_field_data(b, fb),
                            fi.values * sizeof(float)) == 0;
    printf("  static checkpoint / restore: %s\n", same ? "bit for bit" : "different");
    CHECK(same);
    hem_world_free(blob);
    hem_world_destroy(a);
    hem_world_destroy(b);
}

/* The example scenes load and solve: the bracket on its wall bends down under its loads, and
 * its modes come out positive and ascending. */
static void test_examples(const char *dir) {
    static const char *const names[] = {"struct_bracket_cli.json", "struct_bracket_modes.json"};
    for (size_t i = 0; dir && i < sizeof names / sizeof names[0]; ++i) {
        char path[1024], err[1024] = "";
        snprintf(path, sizeof path, "%s/world/%s", dir, names[i]);
        HemScene s;
        int ok = hem_scene_load_json(path, &s, err, sizeof err) == 0;
        HemWorld *w = ok ? hem_world_from_scene(&s, err, sizeof err) : NULL;
        if (ok) {
            hem_scene_free(&s);
        }
        if (w && hem_world_step(w, 1.0) != 0) {
            snprintf(err, sizeof err, "%s", hem_world_error(w));
            hem_world_destroy(w);
            w = NULL;
        }
        void *st = w ? sm_state(w, "bracket") : NULL;
        SmReport r;
        memset(&r, 0, sizeof r);
        ok = st && sm_module_report(st, &r) == 0;
        if (ok && r.analysis == SM_STATIC) {
            const double tip = sm_module_face_mean(st, 0, 0.15, 2);
            printf("  example %s: %d solid cells, tip %.4g mm, von Mises up to %.4g MPa, %d "
                   "iterations\n",
                   names[i], r.active, 1e3 * tip, r.vm_max / 1e6, r.iterations);
            CHECK(tip < 0.0 && r.vm_max > 0.0 && r.residual <= 1e-8);
        } else if (ok) {
            int count = 0;
            const double *f = sm_module_frequencies(st, &count);
            printf("  example %s: %d solid cells, %d modes from %.5g Hz to %.5g Hz\n", names[i],
                   r.active, count, f && count ? f[0] : 0.0, f && count ? f[count - 1] : 0.0);
            CHECK(f && count == 6 && f[0] > 0.0);
            for (int k = 1; f && k < count; ++k) {
                CHECK(f[k] >= f[k - 1]);
            }
        } else {
            printf("  example %s: %s\n", names[i], err);
        }
        CHECK(ok);
        hem_world_destroy(w);
    }
}

int main(int argc, char **argv) {
    test_examples(argc > 1 ? argv[1] : NULL);
    RUN_TEST(test_element);
    RUN_TEST(test_uniaxial);
    RUN_TEST(test_gravity);
    RUN_TEST(test_thermal_bar);
    RUN_TEST(test_cantilever);
    RUN_TEST(test_heat_coupling);
    RUN_TEST(test_energy);
    RUN_TEST(test_free_modes);
    RUN_TEST(test_plate_modes);
    RUN_TEST(test_modes_direct);
    RUN_TEST(test_checkpoint);
    return TEST_EXIT();
}
