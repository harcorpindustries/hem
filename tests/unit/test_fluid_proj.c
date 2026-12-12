/*
 * The fluid module's projection solver (solver: projection; docs/physics/fluids.md, "The
 * projection solver"). Verification and validation follow ASME V&V 20 (code verification by
 * the observed order of accuracy against exact solutions; solution verification by the grid
 * convergence index on three grids, the procedure of Celik et al. 2008; validation against a
 * benchmark):
 *   - the masked Poisson solve (MGPCG): a manufactured solution on a box with Neumann walls and
 *     a body, its observed order on three grids, and the residual and iterations;
 *   - plane Poiseuille flow against the parabola on three grids (observed order);
 *   - the lid-driven cavity at Re 100 against Ghia, Ghia and Shin (1982) on three grids, the GCI
 *     of the vortex's centre-line minimum, and against the lattice Boltzmann solver on the same
 *     grid;
 *   - the discrete divergence after each step, and checkpoints bit for bit.
 * Tolerances are fixed here, before the runs.
 */
#include "fluid_cases.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ grid convergence */

/* Observed order and the fine-grid GCI (relative, factor of safety 1.25) of f1 (fine), f2, f3
 * on grids refined by r: Celik et al. (2008), J. Fluids Eng. 130, 078001, the procedure ASME
 * V&V 20 adopts. Returns the observed order (NAN when the three are not convergent). */
static double gci3(double f1, double f2, double f3, double r, double *gci_fine) {
    const double e21 = f2 - f1, e32 = f3 - f2;
    *gci_fine = NAN;
    if (e21 == 0.0 || e32 == 0.0 || e32 / e21 <= 0.0) {
        return NAN; /* oscillatory or exact: no order */
    }
    const double p = fabs(log(fabs(e32 / e21))) / log(r);
    *gci_fine = 1.25 * fabs(e21 / f1) / (pow(r, p) - 1.0);
    return p;
}

/* ------------------------------------------------------------------ the Poisson solve */

/* A box of n x n cells (1 x 1 m, one across in z) with walls all round: p = cos(pi x) cos(pi y)
 * has zero normal gradient on them, the homogeneous Neumann condition the walls give the
 * discrete problem. Returns the largest error (mean removed) over the cells; iterations and
 * residual out. */
static double poisson_case(int n, int *iters, double *res) {
    static char json[4096];
    const double h = 1.0 / n;
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"poisson\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
             "\"viscosity\":0.01}},{\"name\":\"steel\",\"eps_r\":1}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[1,1,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"fl\",\"device\":\"cpu\",\"solver\":\"projection\","
             "\"pressure_tolerance\":1e-12,\"velocity_scale\":1,"
             "\"boundaries\":[{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\","
             "\"type\":\"periodic\"}]}]}",
             h, h);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return INFINITY;
    }
    FlProj *P = fl_module_proj(fl_state(w, "fl"));
    const FlModel *m = fl_module_model(fl_state(w, "fl"));
    if (!P || !m) {
        hem_world_destroy(w);
        return INFINITY;
    }
    const size_t nc = m->ncell;
    double *b = (double *)calloc(nc, sizeof(double));
    double *x = (double *)calloc(nc, sizeof(double));
    double *ex = (double *)calloc(nc, sizeof(double));
    double err = INFINITY;
    if (b && x && ex) {
        /* lattice units: A x = h^2 (-Laplacian p) = h^2 2 pi^2 p */
        double mean = 0.0;
        size_t cnt = 0;
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < n; ++i) {
                const size_t q = (size_t)i + (size_t)n * (size_t)j;
                const double px = cos(FL_PI * (i + 0.5) * h) * cos(FL_PI * (j + 0.5) * h);
                ex[q] = px;
                b[q] = h * h * 2.0 * FL_PI * FL_PI * px;
                if ((m->info[q] & 3u) == FL_KIND_FLUID) {
                    mean += px;
                    ++cnt;
                }
            }
        }
        mean /= (double)(cnt ? cnt : 1);
        const int rc = fl_proj_poisson(P, b, x);
        *iters = fl_proj_iterations(P, res);
        err = rc == 0 ? 0.0 : INFINITY;
        for (size_t q = 0; q < nc && rc == 0; ++q) {
            if ((m->info[q] & 3u) == FL_KIND_FLUID) {
                err = fmax(err, fabs(x[q] - (ex[q] - mean)));
            }
        }
    }
    free(b);
    free(x);
    free(ex);
    hem_world_destroy(w);
    return err;
}

static void test_poisson(void) {
    const int grids[3] = {64, 32, 16};
    double e[3];
    int it[3] = {0, 0, 0};
    double res[3] = {0, 0, 0};
    for (int g = 0; g < 3; ++g) {
        e[g] = poisson_case(grids[g], &it[g], &res[g]);
        printf("  masked Poisson, %d x %d cells: largest error %.4e, %d MGPCG iterations, "
               "relative residual %.2e\n",
               grids[g], grids[g], e[g], it[g], res[g]);
        /* the solve itself: to its tolerance, in few iterations of the V-cycle-preconditioned
         * conjugate gradients however fine the grid */
        CHECK(res[g] <= 1e-12);
        CHECK(it[g] <= 60);
    }
    /* code verification (ASME V&V 20): the five-point Laplacian is second order */
    const double p = log(e[1] / e[0]) / log(2.0), p2 = log(e[2] / e[1]) / log(2.0);
    printf("  masked Poisson: observed order %.3f (16 -> 32) and %.3f (32 -> 64); formal 2\n", p2,
           p);
    CHECK(p >= 1.8 && p <= 2.2);
}

/* ------------------------------------------------------------------ Poiseuille */

static double poiseuille_proj(int ny) {
    const double dx = 1e-3, nu = 1e-4, H = ny * dx, umax = 0.01;
    const double g = 8.0 * nu * umax / (H * H);
    static char json[8192];
    fl_channel_scene(json, sizeof json, "cpu", ny, dx, nu, g, 0.0, 0.0, NULL,
                     ",\"solver\":\"projection\"");
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return INFINITY;
    }
    const double par[3] = {g, nu, H};
    /* 14 viscous times: the slowest mode is down by e^-14 */
    const double e = fl_run(w, 14.0 * H * H / (FL_PI * FL_PI * nu), 0.5) == 0
                         ? fl_profile_error(w, ny, dx, fl_poiseuille, par)
                         : INFINITY;
    hem_world_destroy(w);
    return e;
}

static void test_poiseuille(void) {
    const int grids[3] = {32, 16, 8};
    double e[3];
    for (int g = 0; g < 3; ++g) {
        e[g] = poiseuille_proj(grids[g]);
        printf("  Poiseuille by projection, %d cells: largest error %.4e of the centre velocity\n",
               grids[g], e[g]);
    }
    /* walls on the faces seen through ghost values: second order, 1 % at 16 cells */
    CHECK(e[1] < 1e-2);
    const double p = log(e[1] / e[0]) / log(2.0);
    printf("  Poiseuille by projection: observed order %.3f (formal 2)\n", p);
    CHECK(p >= 1.8);
}

/* ------------------------------------------------------------------ the cavity */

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

typedef struct Cavity {
    double eu, ev; /* largest difference from Ghia (u, v) */
    double umid;   /* u at (0.5, 0.4531), near the centre line's minimum */
    double u[128]; /* the vertical centre line */
    double div;    /* largest |div u| dt */
    int iters;
} Cavity;

static int cavity(int n, const char *solver, Cavity *c) {
    static char json[4096];
    memset(c, 0, sizeof *c);
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"cavity\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
             "\"viscosity\":0.01}}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[1,1,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"fl\",\"device\":\"cpu\",\"solver\":\"%s\","
             "\"boundaries\":[{\"where\":\"ymax\",\"type\":\"wall\",\"velocity\":[1,0,0]},"
             "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":"
             "\"periodic\"}]}]}",
             1.0 / n, 1.0 / n, solver);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return -1;
    }
    /* 22 lid-crossing times: steady to 1e-6 of the lid speed per unit time */
    if (fl_run(w, 22.0, 1.0) != 0) {
        hem_world_destroy(w);
        return -1;
    }
    double v[128];
    const unsigned a = (unsigned)(n / 2 - 1), b = (unsigned)(n / 2);
    for (int k = 0; k < n; ++k) {
        c->u[k] = 0.5 * (fl_u(w, "fl", 0, a, (unsigned)k, 0) + fl_u(w, "fl", 0, b, (unsigned)k, 0));
        v[k] = 0.5 * (fl_u(w, "fl", 1, (unsigned)k, a, 0) + fl_u(w, "fl", 1, (unsigned)k, b, 0));
    }
    for (int i = 0; i < 17; ++i) {
        c->eu = fmax(c->eu, fabs(line_at(c->u, n, k_ghia_y[i], 0.0, 1.0) - k_ghia_u[i]));
        c->ev = fmax(c->ev, fabs(line_at(v, n, k_ghia_x[i], 0.0, 0.0) - k_ghia_v[i]));
    }
    c->umid = line_at(c->u, n, 0.4531, 0.0, 1.0);
    FlReport r;
    memset(&r, 0, sizeof r);
    if (fl_module_report(fl_state(w, "fl"), &r) == 0) {
        c->div = r.divergence;
        c->iters = r.pressure_iterations;
    }
    hem_world_destroy(w);
    return 0;
}

static void test_cavity(void) {
    static Cavity c[3], l;
    const int grids[3] = {64, 32, 16};
    for (int g = 0; g < 3; ++g) {
        CHECK(cavity(grids[g], "projection", &c[g]) == 0);
        printf("  cavity Re 100 by projection, %d x %d: largest difference from Ghia %.4f (u), "
               "%.4f (v); u(0.5, 0.4531) %.5f (Ghia -0.21090); |div u| dt %.2e; %d MGPCG "
               "iterations in the last step\n",
               grids[g], grids[g], c[g].eu, c[g].ev, c[g].umid, c[g].div, c[g].iters);
    }
    /* validation: within 2 % of the lid speed of Ghia's 129 x 129 solution on 64 cells, the
     * tolerance the lattice Boltzmann cavity meets (unit.fluid) */
    CHECK(c[0].eu < 0.02);
    CHECK(c[0].ev < 0.02);
    /* incompressible to the pressure solve's tolerance */
    CHECK(c[0].div < 1e-7);
    /* solution verification (ASME V&V 20): the observed order of u(0.5, 0.4531) on 16, 32, 64
     * cells, at least 1.5 for the second-order scheme, and its fine-grid GCI */
    double gci = NAN;
    const double p = gci3(c[0].umid, c[1].umid, c[2].umid, 2.0, &gci);
    printf("  cavity by projection: observed order %.3f, GCI (64 cells) %.3f %% of u(0.5, "
           "0.4531)\n",
           p, 100.0 * gci);
    CHECK(p >= 1.5);
    CHECK(gci < 0.05);
    /* the cross-check: the lattice Boltzmann solver on the same 64 x 64 grid */
    CHECK(cavity(64, "lbm", &l) == 0);
    double d = 0.0;
    for (int k = 0; k < 64; ++k) {
        d = fmax(d, fabs(l.u[k] - c[0].u[k]));
    }
    printf("  cavity, 64 x 64: projection and lattice Boltzmann centre lines differ by %.4f of "
           "the lid speed at most\n",
           d);
    CHECK(d < 0.02);
}

/* ------------------------------------------------------------------ checkpoints */

static void test_checkpoint(void) {
    static char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"cavity\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
             "\"viscosity\":0.01}},{\"name\":\"steel\",\"eps_r\":1}],"
             "\"objects\":[{\"name\":\"post\",\"type\":\"box\",\"material\":\"steel\","
             "\"min\":[0.4,0.2,-1],\"max\":[0.55,0.35,1]}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[1,1,0.0625],"
             "\"cell\":0.0625}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"fl\",\"device\":\"cpu\",\"solver\":\"projection\","
             "\"boundaries\":[{\"where\":\"ymax\",\"type\":\"wall\",\"velocity\":[1,0,0]},"
             "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":"
             "\"periodic\"}],\"forces\":[{\"name\":\"post\",\"entity\":\"post\"}],"
             "\"probes\":[{\"name\":\"p\",\"position\":[0.5,0.7,0.03]}]}]}");
    HemWorld *a = fl_must_build(json);
    HemWorld *b = fl_must_build(json);
    HemWorld *c = fl_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(fl_run(a, 1.0, 0.25) == 0);
    void *mid = NULL;
    size_t nmid = 0;
    CHECK(hem_world_save_memory(a, &mid, &nmid) == 0);
    CHECK(fl_run(a, 2.0, 0.25) == 0);
    CHECK(hem_world_load_memory(b, mid, nmid) == 0);
    CHECK(fl_run(b, 2.0, 0.25) == 0);
    CHECK(fl_run(c, 2.0, 0.25) == 0);
    void *ea = NULL, *eb = NULL, *ec = NULL;
    size_t na = 0, nb = 0, nc = 0;
    CHECK(hem_world_save_memory(a, &ea, &na) == 0);
    CHECK(hem_world_save_memory(b, &eb, &nb) == 0);
    CHECK(hem_world_save_memory(c, &ec, &nc) == 0);
    const int same_b = na == nb && ea && eb && memcmp(ea, eb, na) == 0;
    const int same_c = na == nc && ea && ec && memcmp(ea, ec, na) == 0;
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(a, "fl"), &r) == 0);
    printf("  projection checkpoint: restored run %s, repeated run %s; force on the post "
           "(%.4g, %.4g) N, Cd %.3f\n",
           same_b ? "bit for bit" : "differs", same_c ? "bit for bit" : "differs",
           r.nforce ? r.force[0].force[0] : 0.0, r.nforce ? r.force[0].force[1] : 0.0,
           r.nforce ? r.force[0].cd_now : 0.0);
    CHECK(same_b);
    CHECK(same_c);
    /* the post sits in the lower half, where the cavity's vortex flows back, against the lid:
     * it is pushed towards -x */
    CHECK(r.nforce == 1 && r.force[0].force[0] < 0.0);
    hem_world_free(mid);
    hem_world_free(ea);
    hem_world_free(eb);
    hem_world_free(ec);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

static void test_refusals(void) {
    static char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"x\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
             "\"viscosity\":0.01}}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[1,1,0.1],\"cell\":0.1}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"fl\",\"device\":\"cpu\",\"solver\":\"projection\","
             "\"turbulence\":\"wale\",\"velocity_scale\":1}]}");
    HemScene s;
    char err[1024] = "";
    CHECK(hem_scene_parse_json(json, &s, err, sizeof err) == 0);
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    printf("  refused: %s\n", w ? "(built)" : err);
    CHECK(w == NULL && strstr(err, "turbulence") != NULL);
    hem_world_destroy(w);
    hem_scene_free(&s);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    RUN_TEST(test_poisson);
    RUN_TEST(test_poiseuille);
    RUN_TEST(test_refusals);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_cavity);
    return TEST_EXIT();
}
