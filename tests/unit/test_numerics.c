/*
 * The CPU reference numerics (src/numerics): Philox against the published known-answer
 * vectors, the Poisson operator, the three solvers, and second-order convergence of the
 * discrete solution to an analytic one.
 */
#include "hem_test.h"

#include "numerics/philox.h"
#include "numerics/poisson.h"
#include "stencil_cases.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;

/* Known-answer vectors of Random123 (kat_vectors, philox4x32 with 10 rounds). */
static void test_philox_kat(void) {
    static const struct {
        uint32_t ctr[4], key[2], out[4];
    } kat[] = {
        {{0, 0, 0, 0}, {0, 0}, {0x6627e8d5u, 0xe169c58du, 0xbc57ac4cu, 0x9b00dbd8u}},
        {{0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu},
         {0xffffffffu, 0xffffffffu},
         {0x408f276du, 0x41c83b0eu, 0xa20bc7c6u, 0x6d5451fdu}},
        {{0x243f6a88u, 0x85a308d3u, 0x13198a2eu, 0x03707344u},
         {0xa4093822u, 0x299f31d0u},
         {0xd16cfe09u, 0x94fdccebu, 0x5001e420u, 0x24126ea1u}},
    };
    for (size_t t = 0; t < sizeof kat / sizeof kat[0]; ++t) {
        HemPhilox4 c;
        memcpy(c.v, kat[t].ctr, sizeof c.v);
        const HemPhilox4 r = hem_philox4x32_10(c, kat[t].key[0], kat[t].key[1]);
        for (int w = 0; w < 4; ++w) {
            CHECK(r.v[w] == kat[t].out[w]);
        }
    }
}

static void test_philox_uniform(void) {
    enum { N = 1 << 16 };
    uint32_t *w = (uint32_t *)malloc(N * sizeof(uint32_t));
    CHECK(w != NULL);
    if (!w) {
        return;
    }
    hem_philox_fill(12345u, 7u, 0u, N, w);
    double mean = 0.0, var = 0.0;
    int bins[16] = {0};
    for (int i = 0; i < N; ++i) {
        const double x = hem_u01(w[i]);
        CHECK(x >= 0.0 && x < 1.0);
        mean += x;
        var += (x - 0.5) * (x - 0.5);
        ++bins[(int)(x * 16.0)];
    }
    mean /= N;
    var /= N;
    CHECK_NEAR(mean, 0.5, 0.01);
    CHECK_NEAR(var, 1.0 / 12.0, 0.005);
    double chi2 = 0.0;
    for (int b = 0; b < 16; ++b) {
        const double e = N / 16.0;
        chi2 += (bins[b] - e) * (bins[b] - e) / e;
    }
    CHECK(chi2 < 40.0); /* 15 degrees of freedom: p ~ 5e-4 at 40 */
    /* another counter: different words */
    uint32_t v[8];
    hem_philox_fill(12345u, 8u, 0u, 8, v);
    CHECK(memcmp(v, w, sizeof v) != 0);
    free(w);
}

/* A acts exactly on quadratics away from the boundary: -Lap(x^2 + 2y^2 + 3z^2) = -12. */
static void test_operator(void) {
    HemGrid3 g = {9, 7, 5, 0.1, 0.2, 0.25};
    const size_t n = hem_grid3_count(&g);
    double *u = (double *)malloc(n * sizeof(double));
    double *o = (double *)malloc(n * sizeof(double));
    CHECK(u && o);
    if (!u || !o) {
        free(u);
        free(o);
        return;
    }
    for (uint32_t k = 0; k < g.nz; ++k) {
        for (uint32_t j = 0; j < g.ny; ++j) {
            for (uint32_t i = 0; i < g.nx; ++i) {
                const double x = (i + 1) * g.hx, y = (j + 1) * g.hy, z = (k + 1) * g.hz;
                u[i + g.nx * (j + g.ny * k)] = x * x + 2 * y * y + 3 * z * z;
            }
        }
    }
    hem_poisson_apply(&g, u, o);
    for (uint32_t k = 1; k + 1 < g.nz; ++k) {
        for (uint32_t j = 1; j + 1 < g.ny; ++j) {
            for (uint32_t i = 1; i + 1 < g.nx; ++i) {
                CHECK_NEAR(o[i + g.nx * (j + g.ny * k)], -12.0, 1e-9);
            }
        }
    }
    /* symmetric: v.(A u) == u.(A v) */
    double *v = (double *)malloc(n * sizeof(double));
    double *ov = (double *)malloc(n * sizeof(double));
    if (v && ov) {
        for (size_t q = 0; q < n; ++q) {
            v[q] = sin(0.37 * (double)q) + 0.1;
        }
        hem_poisson_apply(&g, v, ov);
        double a = 0.0, b = 0.0;
        for (size_t q = 0; q < n; ++q) {
            a += v[q] * o[q];
            b += u[q] * ov[q];
        }
        CHECK_NEAR(a / b, 1.0, 1e-12);
    }
    free(v);
    free(ov);
    free(u);
    free(o);
}

/* -Lap u = 3 pi^2 sin(pi x) sin(pi y) sin(pi z) on the unit cube: u = the product of sines. */
static double max_error(uint32_t m, HemSolveMethod method, HemSolveStats *st) {
    HemGrid3 g = {m, m, m, 1.0 / (m + 1), 1.0 / (m + 1), 1.0 / (m + 1)};
    const size_t n = hem_grid3_count(&g);
    double *f = (double *)malloc(n * sizeof(double));
    double *u = (double *)calloc(n, sizeof(double));
    if (!f || !u) {
        free(f);
        free(u);
        return 1e9;
    }
    for (uint32_t k = 0; k < m; ++k) {
        for (uint32_t j = 0; j < m; ++j) {
            for (uint32_t i = 0; i < m; ++i) {
                const double x = (i + 1) * g.hx, y = (j + 1) * g.hy, z = (k + 1) * g.hz;
                f[i + m * (j + m * k)] =
                    3.0 * k_pi * k_pi * sin(k_pi * x) * sin(k_pi * y) * sin(k_pi * z);
            }
        }
    }
    const int rc = hem_poisson_solve(&g, method, f, u, 1e-10, 2000, st);
    CHECK(rc == 0);
    double e = 0.0;
    for (uint32_t k = 0; k < m; ++k) {
        for (uint32_t j = 0; j < m; ++j) {
            for (uint32_t i = 0; i < m; ++i) {
                const double x = (i + 1) * g.hx, y = (j + 1) * g.hy, z = (k + 1) * g.hz;
                const double ex = sin(k_pi * x) * sin(k_pi * y) * sin(k_pi * z);
                e = fmax(e, fabs(u[i + m * (j + m * k)] - ex));
            }
        }
    }
    free(f);
    free(u);
    return e;
}

static void test_convergence_mg(void) {
    HemSolveStats st;
    const double e1 = max_error(15, HEM_SOLVE_MG, &st);
    CHECK(st.iterations <= 15);
    const double e2 = max_error(31, HEM_SOLVE_MG, &st);
    CHECK(st.iterations <= 15); /* multigrid: cycles do not grow with the grid */
    const double e3 = max_error(63, HEM_SOLVE_MG, &st);
    CHECK(st.iterations <= 15);
    printf("  mg max errors: %.3e %.3e %.3e (ratios %.2f %.2f)\n", e1, e2, e3, e1 / e2, e2 / e3);
    CHECK(e1 / e2 > 3.5 && e1 / e2 < 4.5); /* second order */
    CHECK(e2 / e3 > 3.5 && e2 / e3 < 4.5);
    CHECK(e3 < 3e-4);
}

static void test_solvers_agree(void) {
    HemSolveStats a, b, c;
    const double em = max_error(15, HEM_SOLVE_MG, &a);
    const double ec = max_error(15, HEM_SOLVE_CG, &b);
    CHECK_NEAR(em, ec, 1e-8);
    CHECK(b.iterations < 100);
    /* Jacobi converges slowly: a looser tolerance, many sweeps */
    HemGrid3 g = {7, 7, 7, 0.125, 0.125, 0.125};
    const size_t n = hem_grid3_count(&g);
    double f[343], uj[343], um[343];
    for (size_t q = 0; q < n; ++q) {
        f[q] = 1.0 + 0.01 * (double)(q % 13);
        uj[q] = um[q] = 0.0;
    }
    CHECK(hem_poisson_solve(&g, HEM_SOLVE_JACOBI, f, uj, 1e-8, 5000, &c) == 0);
    CHECK(hem_poisson_solve(&g, HEM_SOLVE_MG, f, um, 1e-11, 50, &a) == 0);
    for (size_t q = 0; q < n; ++q) {
        CHECK_NEAR(uj[q], um[q], 1e-6 * fabs(um[q]) + 1e-12);
    }
}

static void test_levels_and_edges(void) {
    HemGrid3 g = {63, 31, 15, 1, 1, 1};
    CHECK(hem_mg_levels(&g) == 4); /* 63,31,15 -> 31,15,7 -> 15,7,3 -> 7,3,1 */
    HemGrid3 even = {16, 15, 15, 1, 1, 1};
    CHECK(hem_mg_levels(&even) == 1);
    HemGrid3 one = {1, 1, 1, 1, 1, 1};
    CHECK(hem_mg_levels(&one) == 1);
    /* zero right-hand side: zero solution at once */
    double f[1] = {0.0}, u[1] = {5.0};
    HemSolveStats st;
    CHECK(hem_poisson_solve(&one, HEM_SOLVE_CG, f, u, 1e-6, 10, &st) == 0);
    CHECK(u[0] == 0.0);
    /* a single node: A = 6 / h^2 */
    f[0] = 6.0;
    CHECK(hem_poisson_solve(&one, HEM_SOLVE_MG, f, u, 1e-12, 5, &st) == 0);
    CHECK_NEAR(u[0], 1.0, 1e-12);
    /* bad input */
    HemGrid3 bad = {0, 1, 1, 1, 1, 1};
    CHECK(hem_poisson_solve(&bad, HEM_SOLVE_MG, f, u, 1e-6, 5, &st) == -1);
    HemGrid3 badh = {1, 1, 1, 0.0, 1, 1};
    CHECK(hem_poisson_solve(&badh, HEM_SOLVE_MG, f, u, 1e-6, 5, &st) == -1);
}

/* Restriction and prolongation: restriction of a constant interior field keeps the constant
 * well inside; prolongation of a coarse constant gives the constant on fine nodes whose
 * stencil stays inside. */
static void test_transfer(void) {
    HemGrid3 fine = {15, 15, 15, 1, 1, 1};
    const HemGrid3 c = hem_grid3_coarse(&fine);
    CHECK(c.nx == 7 && c.hx == 2.0);
    const size_t nf = hem_grid3_count(&fine), nc = hem_grid3_count(&c);
    double *r = (double *)malloc(nf * sizeof(double));
    double *rc = (double *)malloc(nc * sizeof(double));
    double *u = (double *)calloc(nf, sizeof(double));
    if (!r || !rc || !u) {
        free(r);
        free(rc);
        free(u);
        CHECK(0);
        return;
    }
    for (size_t q = 0; q < nf; ++q) {
        r[q] = 2.0;
    }
    hem_mg_restrict(&fine, r, rc);
    CHECK_NEAR(rc[3 + 7 * (3 + 7 * 3)], 2.0, 1e-14);
    for (size_t q = 0; q < nc; ++q) {
        rc[q] = 3.0;
    }
    hem_mg_prolong_add(&fine, rc, u);
    CHECK_NEAR(u[7 + 15 * (7 + 15 * 7)], 3.0, 1e-14); /* on a coarse node */
    CHECK_NEAR(u[6 + 15 * (6 + 15 * 6)], 3.0, 1e-14); /* between coarse nodes */
    CHECK_NEAR(u[0], 3.0 / 8.0, 1e-14);               /* next to the boundary corner */
    free(r);
    free(rc);
    free(u);
}

/* Multigrid-preconditioned CG on masked operators (a hole, unequal weights, Neumann or
 * Dirichlet walls, a periodic axis): it agrees with Jacobi-preconditioned CG, and its iterations
 * hardly grow with the grid (the point of multigrid). */
static void stencil_mg_case(uint32_t n, uint32_t nz, int dirichlet, int *iters) {
    StencilCase c;
    *iters = -1;
    if (sc_build(&c, n, n, nz, dirichlet, nz > 1) != 0) {
        CHECK(0);
        return;
    }
    char err[256] = "";
    HemStencilMg *mg = hem_stencil7_mg_create(&c.op, err, sizeof err);
    CHECK(mg != NULL);
    double *x = (double *)calloc(c.n, sizeof(double));
    double *y = (double *)calloc(c.n, sizeof(double));
    double *jc = (double *)malloc(4 * c.n * sizeof(double));
    if (mg && x && y && jc) {
        CHECK(hem_stencil7_mg_singular(mg) == !dirichlet);
        HemSolveStats s;
        CHECK(hem_stencil7_mgpcg(mg, c.b, x, 1e-10, 200, &s) == 0);
        *iters = s.iterations;
        /* the reference: Jacobi-preconditioned CG (cells outside take diag 1, b 0) */
        memcpy(jc, c.coef, 4 * c.n * sizeof(double));
        for (size_t q = 0; q < c.n; ++q) {
            jc[4 * q] = jc[4 * q] > 0.0 ? jc[4 * q] : 1.0;
        }
        HemStencil7 op = c.op;
        op.coef = jc;
        HemSolveStats sj;
        CHECK(hem_stencil7_pcg(&op, c.b, y, 1e-12, 100000, &sj) == 0);
        const double d = sc_diff(&c, x, y, !dirichlet);
        printf("  %u x %u x %u, %s: %d MGPCG iterations (%d levels), Jacobi-PCG %d; differ by "
               "%.2e\n",
               n, n, nz, dirichlet ? "Dirichlet face" : "Neumann (singular)", s.iterations,
               hem_stencil7_mg_levels(mg), sj.iterations, d);
        CHECK(d < 1e-8);
    }
    free(x);
    free(y);
    free(jc);
    hem_stencil7_mg_destroy(mg);
    sc_free(&c);
}

static void test_stencil_mg(void) {
    for (int dir = 0; dir < 2; ++dir) {
        int it[3];
        const uint32_t sizes[3] = {16, 32, 64};
        for (int g = 0; g < 3; ++g) {
            stencil_mg_case(sizes[g], 1, dir, &it[g]);
        }
        /* to 1e-10 in a few tens of iterations however fine: at most 40, and the 64 grid takes
         * at most twice the 16 grid's */
        CHECK(it[2] > 0 && it[2] <= 40 && it[2] <= 2 * it[0]);
    }
    int it3 = 0;
    stencil_mg_case(24, 8, 0, &it3);
    CHECK(it3 > 0 && it3 <= 40);
}

int main(void) {
    RUN_TEST(test_philox_kat);
    RUN_TEST(test_philox_uniform);
    RUN_TEST(test_operator);
    RUN_TEST(test_transfer);
    RUN_TEST(test_levels_and_edges);
    RUN_TEST(test_solvers_agree);
    RUN_TEST(test_convergence_mg);
    RUN_TEST(test_stencil_mg);
    return TEST_EXIT();
}
