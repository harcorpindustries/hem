/*
 * Heat conduction (src/heat) on the CPU reference, through scenes and the world engine:
 *
 *   - the variable-coefficient stencil and its conjugate-gradient solver (numerics/stencil.h)
 *   - 1D transient slab against the erfc solution: explicit, backward Euler, Crank-Nicolson,
 *     and second-order convergence in space
 *   - steady 3D conduction with a source and anisotropic conductivity against the series
 *     solution, second order
 *   - a composite wall with a contact resistance (exact in 1D)
 *   - radiation to a sink at steady state, through Newton iterations
 *   - the energy budget: sources (own and coupled), boundaries and storage close to round-off
 *   - checkpoint / restore and repeated runs bit for bit, with temperature-dependent properties
 *   - one tool: a body from the material library, its region attached to the entity, the
 *     ambient temperature from the environment (Mars), edited through document operators
 *   - set-up errors
 *
 * Tolerances come from the discretisation error measured once; they are not to be loosened.
 */
#include "heat_cases.h"

#include "doc/doc.h"
#include "numerics/stencil.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;

/* ------------------------------------------------------------------ stencil */

static void test_stencil(void) {
    HemStencil7 op;
    op.n[0] = 7;
    op.n[1] = 5;
    op.n[2] = 4;
    op.periodic = 1u; /* x wraps */
    op.offdiag = 1.0;
    const size_t n = hem_stencil7_count(&op);
    double *coef = (double *)calloc(4 * n, sizeof(double));
    double *x = (double *)calloc(n, sizeof(double)), *y = (double *)calloc(n, sizeof(double));
    double *ax = (double *)calloc(n, sizeof(double)), *ay = (double *)calloc(n, sizeof(double));
    double *b = (double *)calloc(n, sizeof(double)), *u = (double *)calloc(n, sizeof(double));
    if (!coef || !x || !y || !ax || !ay || !b || !u) {
        CHECK(0);
        return;
    }
    unsigned seed = 12345u;
    for (size_t q = 0; q < n; ++q) {
        for (int a = 1; a < 4; ++a) {
            seed = seed * 1103515245u + 12345u;
            coef[4 * q + (size_t)a] = 0.5 + (double)(seed >> 16) / 65536.0;
        }
        x[q] = sin(0.37 * (double)q);
        y[q] = cos(0.11 * (double)q);
    }
    op.coef = coef;
    /* the diagonal: the weights around each cell, plus a little */
    size_t q = 0;
    for (uint32_t k = 0; k < op.n[2]; ++k) {
        for (uint32_t j = 0; j < op.n[1]; ++j) {
            for (uint32_t i = 0; i < op.n[0]; ++i, ++q) {
                double s = 0.1;
                for (int a = 0; a < 3; ++a) {
                    const long up = hem_stencil7_neighbour(&op, i, j, k, a, 1);
                    const long dn = hem_stencil7_neighbour(&op, i, j, k, a, -1);
                    s += up >= 0 ? coef[4 * q + 1 + (size_t)a] : 0.0;
                    s += dn >= 0 ? coef[4 * (size_t)dn + 1 + (size_t)a] : 0.0;
                }
                coef[4 * q] = s;
            }
        }
    }
    hem_stencil7_apply(&op, x, ax);
    hem_stencil7_apply(&op, y, ay);
    double xay = 0.0, yax = 0.0;
    for (q = 0; q < n; ++q) {
        xay += x[q] * ay[q];
        yax += y[q] * ax[q];
    }
    CHECK_NEAR(xay, yax, 1e-12 * fabs(xay)); /* symmetric */
    HemSolveStats st;
    CHECK(hem_stencil7_pcg(&op, ax, u, 1e-12, 1000, &st) == 0);
    double err = 0.0;
    for (q = 0; q < n; ++q) {
        err = fmax(err, fabs(u[q] - x[q]));
    }
    printf("  stencil PCG: %d iterations, error %.2e\n", st.iterations, err);
    CHECK(err < 1e-9);
    free(coef);
    free(x);
    free(y);
    free(ax);
    free(ay);
    free(b);
    free(u);
}

/* ------------------------------------------------------------------ erfc */

static void test_erfc(void) {
    const double cn = heat_erfc_error(200, "crank_nicolson", "cpu", 0.02, 20.0);
    const double be = heat_erfc_error(200, "backward_euler", "cpu", 0.02, 20.0);
    const double ex = heat_erfc_error(200, "explicit", "cpu", 0.05, 20.0);
    const double cn_coarse = heat_erfc_error(100, "crank_nicolson", "cpu", 0.02, 20.0);
    printf("  erfc slab, 100 K step, 20 s: max error CN %.2e K, BE %.2e K, explicit %.2e K; "
           "CN on half the cells %.2e K (ratio %.2f)\n",
           cn, be, ex, cn_coarse, cn_coarse / cn);
    CHECK(cn < 0.006);
    CHECK(be < 0.03);
    CHECK(ex < 0.002);
    CHECK(cn_coarse / cn > 3.3); /* second order in space */
}

/* ------------------------------------------------------------------ steady 3D */

/* Centre value of -lap u = 1 on the box a * b * c with u = 0 on the faces (series). */
static double box_centre(double a, double b, double c) {
    double s = 0.0;
    for (int l = 1; l < 400; l += 2) {
        const double sl = ((l - 1) / 2) % 2 ? -1.0 : 1.0;
        for (int m = 1; m < 400; m += 2) {
            const double sm = ((m - 1) / 2) % 2 ? -1.0 : 1.0;
            for (int n = 1; n < 400; n += 2) {
                const double sn = ((n - 1) / 2) % 2 ? -1.0 : 1.0;
                const double lam =
                    k_pi * k_pi *
                    ((double)l * l / (a * a) + (double)m * m / (b * b) + (double)n * n / (c * c));
                s += 64.0 / (k_pi * k_pi * k_pi * l * m * n) * sl * sm * sn / lam;
            }
        }
    }
    return s;
}

static double steady_aniso(int n) {
    char json[4096];
    const double L = 0.1, h = L / n;
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"cube\",\"domain\":{\"min\":0,\"max\":0.1,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"m\",\"eps_r\":1,\"thermal\":{\"density\":1000,"
             "\"conductivity\":2,\"heat_capacity\":1000}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":0.1,\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"m\",\"scheme\":\"steady\",\"device\":\"cpu\","
             "\"initial_temperature\":300,\"tolerance\":1e-13,\"newton_tolerance\":1e-9,"
             "\"anisotropy\":[{\"material\":\"m\",\"factors\":[1,4,9]}],"
             "\"sources\":[{\"power_density\":1e5}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"temperature\","
             "\"temperature\":300}]}]}",
             h);
    HemWorld *w = heat_must_build(json);
    double rel = INFINITY;
    if (w && heat_steps(w, 1.0, 1) == 0) {
        const float *T = heat_temperature(w, "heat.T");
        const int c = n / 2;
        const double got = T[c + n * (c + n * c)] - 300.0;
        /* k (u_xx + 4 u_yy + 9 u_zz) = -Q is the isotropic problem on L * L/2 * L/3 */
        const double want = 1e5 / 2.0 * box_centre(L, L / 2.0, L / 3.0);
        rel = fabs(got - want) / want;
        printf("  steady anisotropic cube, %d^3 cells: centre rise %.6f K, series %.6f K, "
               "relative error %.2e\n",
               n, got, want, rel);
    }
    hem_world_destroy(w);
    return rel;
}

static void test_steady_3d(void) {
    const double fine = steady_aniso(21), coarse = steady_aniso(11);
    CHECK(fine < 2.5e-3);
    CHECK(coarse < 8e-3);
    CHECK(coarse / fine > 3.0);
}

/* ------------------------------------------------------------------ contact resistance */

static void test_contact(void) {
    const double R = 2e-4, ka = 10.0, kb = 200.0, h = 0.001;
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"wall\",\"domain\":{\"min\":0,\"max\":0.05,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"a\",\"eps_r\":1,\"thermal\":{\"density\":1000,"
             "\"conductivity\":%g,\"heat_capacity\":500}},{\"name\":\"b\",\"eps_r\":1,"
             "\"thermal\":{\"density\":2700,\"conductivity\":%g,\"heat_capacity\":900}}],"
             "\"objects\":[{\"name\":\"A\",\"type\":\"box\",\"material\":\"a\","
             "\"min\":[0,0,0],\"max\":[0.02,0.001,0.001]},{\"name\":\"B\",\"type\":\"box\","
             "\"material\":\"b\",\"min\":[0.02,0,0],\"max\":[0.05,0.001,0.001]}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.05,0.001,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"scheme\":\"steady\",\"device\":\"cpu\",\"tolerance\":1e-14,"
             "\"newton_tolerance\":1e-10,\"contacts\":[{\"a\":\"A\",\"b\":\"B\","
             "\"resistance\":%g}],\"boundaries\":[{\"where\":\"xmin\",\"type\":\"temperature\","
             "\"temperature\":400},{\"where\":\"xmax\",\"type\":\"temperature\","
             "\"temperature\":300}]}]}",
             ka, kb, R);
    HemWorld *w = heat_must_build(json);
    if (!w || heat_steps(w, 1.0, 1) != 0) {
        hem_world_destroy(w);
        CHECK(0);
        return;
    }
    const float *T = heat_temperature(w, "heat.T");
    const double q = 100.0 / (0.02 / ka + R + 0.03 / kb);
    double err = 0.0;
    for (int i = 0; i < 50; ++i) {
        const double x = (i + 0.5) * h;
        const double ex = x < 0.02 ? 400.0 - q * x / ka : 300.0 + q * (0.05 - x) / kb;
        err = fmax(err, fabs(T[i] - ex));
    }
    const double jump = (double)T[19] - T[20];
    const double want = q * (0.5 * h / ka + R + 0.5 * h / kb);
    HeatReport rep;
    CHECK(heat_module_report(hem_world_module_state(w, 0), &rep) == 0);
    printf("  contact resistance: flux %.1f W/m^2, jump across the joint %.4f K (expected "
           "%.4f), largest error %.2e K, net boundary power %.2e W\n",
           q, jump, want, err, rep.power_boundary);
    CHECK(err < 1e-4);            /* exact in 1D; the field is stored in float */
    CHECK_NEAR(jump, want, 2e-4); /* two float values of about 350 K */
    CHECK(fabs(rep.power_boundary) < 1e-6 * q * h * h);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ radiation */

static void test_radiation(void) {
    const double q = 5000.0, eps = 0.8, k = 20.0, h = 0.001, tsink = 300.0;
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"rad\",\"domain\":{\"min\":0,\"max\":0.02,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"m\",\"eps_r\":1,\"thermal\":{\"density\":3000,"
             "\"conductivity\":%g,\"heat_capacity\":800,\"emissivity\":%g}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.02,0.001,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"m\",\"scheme\":\"steady\",\"device\":\"cpu\","
             "\"initial_temperature\":300,\"tolerance\":1e-14,\"newton_tolerance\":1e-10,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"flux\",\"flux\":%g},"
             "{\"where\":\"xmax\",\"type\":\"radiation\",\"radiation_temperature\":%g}]}]}",
             k, eps, q, tsink);
    HemWorld *w = heat_must_build(json);
    if (!w || heat_steps(w, 1.0, 1) != 0) {
        hem_world_destroy(w);
        CHECK(0);
        return;
    }
    const float *T = heat_temperature(w, "heat.T");
    const double tlast = pow(q / (eps * HEAT_SIGMA) + pow(tsink, 4.0), 0.25);
    double err = 0.0;
    for (int i = 0; i < 20; ++i) {
        const double ex = tlast + q * (19 - i) * h / k;
        err = fmax(err, fabs(T[i] - ex));
    }
    HeatReport rep;
    heat_module_report(hem_world_module_state(w, 0), &rep);
    printf("  radiation to a %g K sink: surface cell %.4f K (expected %.4f), largest error "
           "%.2e K, %d Newton iterations\n",
           tsink, T[19], tlast, err, rep.last.newton);
    CHECK(err < 1e-3);
    CHECK(rep.last.converged);
    CHECK(rep.last.newton >= 2 && rep.last.newton <= 20);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ energy budget */

static void test_energy(void) {
    static const char *const schemes[] = {"crank_nicolson", "backward_euler", "explicit"};
    for (int s = 0; s < 3; ++s) {
        double scale = 1.0;
        const double bal = heat_board_balance(schemes[s], "cpu", 2.0, 30, &scale);
        CHECK(fabs(bal) < 1e-10 * scale);
    }
}

/* ------------------------------------------------------------------ checkpoints */

static void test_checkpoint(void) {
    CHECK(heat_checkpoint_case("cpu") == 0);
}

/* ------------------------------------------------------------------ one tool */

static const char *k_rover =
    "{\"schema_version\":2,\"name\":\"rover\",\"domain\":{\"min\":-0.05,\"max\":0.05,"
    "\"cell\":0.01},\"time\":{\"steps\":1},"
    "\"materials\":[{\"name\":\"cu\",\"library\":\"copper\"}],"
    "\"objects\":[{\"name\":\"plate\",\"type\":\"box\",\"material\":\"cu\","
    "\"min\":[0,0,0],\"max\":[0.02,0.02,0.005]}],"
    "\"environment\":{\"ambient\":{\"pressure\":610,\"temperature\":210,"
    "\"composition\":{\"CO2\":0.95,\"N2\":0.03}},\"radiation\":{\"background_temperature\":150}},"
    "\"world\":{\"window\":10,\"end_time\":100}}";

static double rover_mean(const cJSON *doc, double *expected) {
    char *text = cJSON_PrintUnformatted(doc);
    char err[512] = "";
    HemWorld *w = text ? heat_build(text, err, sizeof err) : NULL;
    free(text);
    if (!w) {
        printf("  refused: %s\n", err);
        return NAN;
    }
    double mean = NAN;
    HeatReport rep;
    if (heat_steps(w, 10.0, 1) == 0 &&
        heat_module_report(hem_world_module_state(w, 0), &rep) == 0) {
        mean = rep.t_mean;
        /* copper is nearly isothermal (Biot ~1e-4): T = ambient + P / (h A) */
        const double area = 2.0 * (0.02 * 0.02 + 2.0 * 0.02 * 0.005);
        *expected = 0.5 / (5.0 * area);
    }
    hem_world_destroy(w);
    return mean;
}

static void test_one_tool(void) {
    cJSON *doc = cJSON_Parse(k_rover);
    char err[512] = "";
    cJSON *res = cJSON_CreateObject();
    /* give the plate heat physics through the entity operator: a region on its bounds */
    cJSON *p = cJSON_Parse(
        "{\"entity\":\"plate\",\"cell\":0.0025,\"modules\":[{\"name\":\"heat\",\"kind\":\"heat\","
        "\"scheme\":\"steady\",\"device\":\"cpu\",\"tolerance\":1e-12,"
        "\"sources\":[{\"entity\":\"plate\",\"power\":0.5}],"
        "\"boundaries\":[{\"where\":\"all\",\"type\":\"convection\",\"h\":5}]}]}");
    const int rc =
        hem_operator_run(hem_operator_find("entity.physics.attach"), doc, p, res, err, sizeof err);
    if (rc != 0) {
        printf("  attach: %s\n", err);
    }
    CHECK(rc == 0);
    cJSON_Delete(p);
    double rise = 0.0;
    const double mars = rover_mean(doc, &rise);
    printf("  copper plate on Mars (ambient 210 K), 0.5 W: mean %.3f K, lumped %.3f K\n", mars,
           210.0 + rise);
    CHECK(fabs(mars - (210.0 + rise)) < 0.01 * rise);
    /* the ambient temperature is the environment's: change it through the document */
    p = cJSON_Parse("{\"path\":\"environment/ambient/temperature\",\"value\":288}");
    CHECK(hem_operator_run(hem_operator_find("property.set"), doc, p, res, err, sizeof err) == 0);
    cJSON_Delete(p);
    const double earth = rover_mean(doc, &rise);
    printf("  the same plate at 288 K ambient: mean %.3f K\n", earth);
    CHECK(fabs(earth - (288.0 + rise)) < 0.01 * rise);
    /* no environment: the initial temperature is the ambient */
    p = cJSON_Parse("{\"path\":\"environment\"}");
    CHECK(hem_operator_run(hem_operator_find("property.unset"), doc, p, res, err, sizeof err) == 0);
    cJSON_Delete(p);
    const double none = rover_mean(doc, &rise);
    CHECK(fabs(none - (293.15 + rise)) < 0.01 * rise);
    cJSON_Delete(res);
    cJSON_Delete(doc);
}

/* ------------------------------------------------------------------ errors */

static void refused(const char *physics, const char *needle) {
    char json[2048], err[1024] = "";
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"e\",\"domain\":{\"min\":0,\"max\":0.1,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"m\",\"eps_r\":1,\"thermal\":{\"density\":1000,"
             "\"conductivity\":1,\"heat_capacity\":1000}},{\"name\":\"bare\",\"eps_r\":2}],"
             "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":0.1,\"cell\":0.02}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\",%s}]}",
             physics);
    HemWorld *w = heat_build(json, err, sizeof err);
    CHECK(w == NULL);
    if (w || !strstr(err, needle)) {
        printf("  expected a refusal mentioning '%s', got: %s\n", needle, w ? "a world" : err);
        CHECK(0);
    }
    hem_world_destroy(w);
}

static void test_errors(void) {
    refused("\"background\":\"m\",\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"}]",
            "periodic");
    refused("\"background\":\"m\",\"scheme\":\"steady\"", "steady state");
    refused("\"background\":\"nothing_like_it\"", "no material");
    refused("\"background\":\"bare\"", "thermal");
    refused("\"scheme\":\"implicit\"", "scheme");
    refused("\"background\":\"m\",\"units\":{\"length\":0.001}", "SI");
    refused("\"background\":\"m\",\"boundaries\":[{\"where\":\"xmin\",\"type\":\"temperature\"}]",
            "temperature");
    refused("\"boundaries\":[]", "no cell");
}

/* ------------------------------------------------------------------ phase change */

static void test_stefan(void) {
    CHECK(fabs(heat_stefan_case("explicit", 60.0, "cpu")) < 0.02);
    CHECK(fabs(heat_stefan_case("backward_euler", 10.0, "cpu")) < 0.03);
}

/* ------------------------------------------------------------------ radiation exchange */

/* Two infinite gray plates (x and y periodic), the outer faces held at 1000 K and 500 K:
 * q = sigma (T1^4 - T2^4) / (1/eps1 + 1/eps2 - 1) between the facing surfaces. */
static void test_plates(void) {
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
             "\"scheme\":\"steady\",\"device\":\"cpu\",\"initial_temperature\":750,"
             "\"tolerance\":1e-13,\"newton_tolerance\":1e-7,\"newton_iterations\":200,"
             "\"exchange_rays\":4096,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":\"xmax\","
             "\"type\":\"periodic\"},{\"where\":\"ymin\",\"type\":\"periodic\"},{\"where\":"
             "\"ymax\",\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":\"temperature\","
             "\"temperature\":1000},{\"where\":\"zmax\",\"type\":\"temperature\","
             "\"temperature\":500},{\"where\":\"surface\",\"type\":\"exchange\"}]}]}",
             k, e1, k, e2);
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
    printf(
        "  parallel plates: surfaces %.3f K and %.3f K; conducted in %.1f W/m^2, out %.1f W/m^2, "
        "radiated (analytic at those temperatures) %.1f W/m^2\n",
        t1, t2, q_in, q_out, q_rad);
    CHECK(fabs(q_in - q_rad) < 2e-3 * q_rad);
    CHECK(fabs(q_out - q_rad) < 2e-3 * q_rad);
    hem_world_destroy(w);
}

/* A black sphere heated inside a gray spherical cavity in a cooled block:
 * P = sigma A1 (T1^4 - T2^4) / (1/eps1 + (A1/A2)(1/eps2 - 1)). The relative difference of
 * that exchange at the temperatures reached from the power, on cells of `cell`. */
static double sphere_error(double cell) {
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
             "\"background\":\"shell\",\"scheme\":\"steady\",\"device\":\"cpu\","
             "\"initial_temperature\":400,\"tolerance\":1e-10,\"newton_tolerance\":1e-5,"
             "\"newton_iterations\":200,\"exchange_rays\":2000,"
             "\"sources\":[{\"entity\":\"core\",\"power\":%g}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"temperature\",\"temperature\":300},"
             "{\"where\":\"surface\",\"type\":\"exchange\"}]}]}",
             e2, r2, r1, cell, power);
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
    const double a1 = 4.0 * k_pi * r1 * r1, a2 = 4.0 * k_pi * r2 * r2;
    const double want =
        HEAT_SIGMA * a1 * (pow(t1, 4.0) - pow(t2, 4.0)) / (1.0 + (a1 / a2) * (1.0 / e2 - 1.0));
    HeatReport rep;
    heat_module_report(st, &rep);
    printf("  concentric spheres, %g mm cells: core %.3f K, cavity wall %.3f K; %g W heats the "
           "core, the analytic exchange at those temperatures carries %.3f W (%.2e); %d cells\n",
           cell * 1e3, t1, t2, power, want, (want - power) / power, rep.active);
    hem_world_destroy(w);
    return (want - power) / power;
}

static void test_spheres(void) {
    const double coarse = sphere_error(0.01), fine = sphere_error(0.005);
    printf("  concentric spheres: the error falls %.2f times when the cells halve (order %.2f)\n",
           fabs(coarse / fine), log(fabs(coarse / fine)) / log(2.0));
    CHECK(fabs(fine) < 0.05);
    CHECK(fabs(coarse) / fabs(fine) > 1.5); /* at least first order: surfaces sit within h */
}

/* ------------------------------------------------------------------ radiation exchange */

/* Two infinite gray plates (x and y periodic), the outer faces held at 1000 K and 500 K:
 * q = sigma (T1^4 - T2^4) / (1/eps1 + 1/eps2 - 1) between the facing surfaces. */
static void test_plates(void) {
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
             "\"scheme\":\"steady\",\"device\":\"cpu\",\"initial_temperature\":750,"
             "\"tolerance\":1e-13,\"newton_tolerance\":1e-7,\"newton_iterations\":200,"
             "\"exchange_rays\":4096,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":\"xmax\","
             "\"type\":\"periodic\"},{\"where\":\"ymin\",\"type\":\"periodic\"},{\"where\":"
             "\"ymax\",\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":\"temperature\","
             "\"temperature\":1000},{\"where\":\"zmax\",\"type\":\"temperature\","
             "\"temperature\":500},{\"where\":\"surface\",\"type\":\"exchange\"}]}]}",
             k, e1, k, e2);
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
    printf(
        "  parallel plates: surfaces %.3f K and %.3f K; conducted in %.1f W/m^2, out %.1f W/m^2, "
        "radiated (analytic at those temperatures) %.1f W/m^2\n",
        t1, t2, q_in, q_out, q_rad);
    CHECK(fabs(q_in - q_rad) < 2e-3 * q_rad);
    CHECK(fabs(q_out - q_rad) < 2e-3 * q_rad);
    hem_world_destroy(w);
}

/* A black sphere heated inside a gray spherical cavity in a cooled block:
 * P = sigma A1 (T1^4 - T2^4) / (1/eps1 + (A1/A2)(1/eps2 - 1)). The relative difference of
 * that exchange at the temperatures reached from the power, on cells of `cell`. */
static double sphere_error(double cell) {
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
             "\"background\":\"shell\",\"scheme\":\"steady\",\"device\":\"cpu\","
             "\"initial_temperature\":400,\"tolerance\":1e-10,\"newton_tolerance\":1e-5,"
             "\"newton_iterations\":200,\"exchange_rays\":2000,"
             "\"sources\":[{\"entity\":\"core\",\"power\":%g}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"temperature\",\"temperature\":300},"
             "{\"where\":\"surface\",\"type\":\"exchange\"}]}]}",
             e2, r2, r1, cell, power);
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
    const double a1 = 4.0 * k_pi * r1 * r1, a2 = 4.0 * k_pi * r2 * r2;
    const double want =
        HEAT_SIGMA * a1 * (pow(t1, 4.0) - pow(t2, 4.0)) / (1.0 + (a1 / a2) * (1.0 / e2 - 1.0));
    HeatReport rep;
    heat_module_report(st, &rep);
    printf("  concentric spheres, %g mm cells: core %.3f K, cavity wall %.3f K; %g W heats the "
           "core, the analytic exchange at those temperatures carries %.3f W (%.2e); %d cells\n",
           cell * 1e3, t1, t2, power, want, (want - power) / power, rep.active);
    hem_world_destroy(w);
    return (want - power) / power;
}

static void test_spheres(void) {
    const double coarse = sphere_error(0.01), fine = sphere_error(0.005);
    printf("  concentric spheres: the error falls %.2f times when the cells halve (order %.2f)\n",
           fabs(coarse / fine), log(fabs(coarse / fine)) / log(2.0));
    CHECK(fabs(fine) < 0.05);
    CHECK(fabs(coarse) / fabs(fine) > 1.5); /* at least first order: surfaces sit within h */
}

/* ------------------------------------------------------------------ examples */

static void test_examples(const char *dir) {
    static const char *const files[] = {"world/heat_board.json", "world/heat_mars_plate.json"};
    for (size_t i = 0; dir && i < sizeof files / sizeof files[0]; ++i) {
        char path[1024], err[1024] = "";
        snprintf(path, sizeof path, "%s/%s", dir, files[i]);
        HemScene s;
        if (hem_scene_load_json(path, &s, err, sizeof err) != 0) {
            printf("  %s: %s\n", files[i], err);
            CHECK(0);
            continue;
        }
        const double window = s.world ? s.world->window : 1.0;
        HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
        hem_scene_free(&s);
        if (!w) {
            printf("  %s: %s\n", files[i], err);
            CHECK(0);
            continue;
        }
        HeatReport rep;
        memset(&rep, 0, sizeof rep);
        CHECK(heat_steps(w, window, 5) == 0);
        CHECK(heat_module_report(hem_world_module_state(w, 0), &rep) == 0);
        printf("  %s: %d cells, after %g s T %.2f .. %.2f K, %.3g W in, %.3g W through the "
               "boundary\n",
               files[i], rep.active, 5 * window, rep.t_min, rep.t_max, rep.power_source,
               rep.power_boundary);
        CHECK(rep.t_max > rep.t_min && isfinite(rep.t_max));
        hem_world_destroy(w);
    }
}

int main(int argc, char **argv) {
    hem_log_set_level(HEM_LOG_WARN);
    RUN_TEST(test_stencil);
    RUN_TEST(test_erfc);
    RUN_TEST(test_steady_3d);
    RUN_TEST(test_contact);
    RUN_TEST(test_radiation);
    RUN_TEST(test_energy);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_one_tool);
    RUN_TEST(test_errors);
    RUN_TEST(test_stefan);
    RUN_TEST(test_plates);
    RUN_TEST(test_spheres);
    test_examples(argc > 1 ? argv[1] : NULL);
    return TEST_EXIT();
}
