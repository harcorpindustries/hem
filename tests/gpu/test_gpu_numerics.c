/*
 * GPU numerics (src/numerics/gpu_num.c) against the CPU reference: sums and dot products, scans
 * and compaction (exact), Philox words (bit for bit), the Poisson operator, and Jacobi, CG and
 * multigrid solves, including second-order convergence to the analytic solution on the GPU.
 */
#include "hem_test.h"

#include "gpu/gpu_context.h"
#include "numerics/gpu_num.h"
#include "numerics/philox.h"
#include "numerics/poisson.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;

#define RUN_TEST_ARG(fn, arg)                                                                      \
    do {                                                                                           \
        int _before = hem_test_failures;                                                           \
        fn(arg);                                                                                   \
        printf("[%s] %s\n", hem_test_failures == _before ? " OK " : "FAIL", #fn);                  \
    } while (0)

static void test_reductions(HemGpuNum *num) {
    static const uint32_t sizes[] = {1, 255, 256, 257, 4097, 300000};
    for (size_t s = 0; s < sizeof sizes / sizeof sizes[0]; ++s) {
        const uint32_t n = sizes[s];
        float *a = (float *)malloc(n * sizeof(float));
        float *b = (float *)malloc(n * sizeof(float));
        if (!a || !b) {
            free(a);
            free(b);
            CHECK(0);
            return;
        }
        double sa = 0.0, sq = 0.0, sd = 0.0;
        for (uint32_t i = 0; i < n; ++i) {
            a[i] = (float)sin(0.001 * i) + 0.25f;
            b[i] = (float)cos(0.003 * i);
            sa += a[i];
            sq += (double)a[i] * a[i];
            sd += (double)a[i] * b[i];
        }
        WGPUBuffer ga = hem_gpu_num_buffer(num, "a", (uint64_t)n * 4);
        WGPUBuffer gb = hem_gpu_num_buffer(num, "b", (uint64_t)n * 4);
        CHECK(hem_gpu_num_upload(num, ga, 0, a, (uint64_t)n * 4) == 0);
        CHECK(hem_gpu_num_upload(num, gb, 0, b, (uint64_t)n * 4) == 0);
        double gs = 0.0, gq = 0.0, gd = 0.0, gself = 0.0;
        CHECK(hem_gpu_num_sum(num, ga, n, &gs) == 0);
        CHECK(hem_gpu_num_sumsq(num, ga, n, &gq) == 0);
        CHECK(hem_gpu_num_dot(num, ga, gb, n, &gd) == 0);
        CHECK(hem_gpu_num_dot(num, ga, ga, n, &gself) == 0);
        CHECK_NEAR(gs, sa, 1e-5 * fabs(sa) + 1e-6);
        CHECK_NEAR(gq, sq, 1e-5 * sq + 1e-6);
        CHECK_NEAR(gd, sd, 1e-5 * (fabs(sd) + sq) + 1e-6);
        CHECK_NEAR(gself, sq, 1e-5 * sq + 1e-6);
        hem_gpu_num_forget(num, ga);
        hem_gpu_num_forget(num, gb);
        wgpuBufferRelease(ga);
        wgpuBufferRelease(gb);
        free(a);
        free(b);
    }
}

static void test_scan_compact(HemGpuNum *num) {
    static const uint32_t sizes[] = {1, 2, 255, 256, 257, 65536, 65537, 1000003};
    for (size_t s = 0; s < sizeof sizes / sizeof sizes[0]; ++s) {
        const uint32_t n = sizes[s];
        uint32_t *in = (uint32_t *)malloc(n * sizeof(uint32_t));
        uint32_t *out = (uint32_t *)malloc(n * sizeof(uint32_t));
        uint32_t *idx = (uint32_t *)malloc(n * sizeof(uint32_t));
        if (!in || !out || !idx) {
            free(in);
            free(out);
            free(idx);
            CHECK(0);
            return;
        }
        uint32_t x = 2463534242u;
        for (uint32_t i = 0; i < n; ++i) { /* xorshift: flags about one in three */
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            in[i] = (x % 3u == 0u) ? 1u + (x >> 28) : 0u;
        }
        WGPUBuffer gi = hem_gpu_num_buffer(num, "in", (uint64_t)n * 4);
        WGPUBuffer go = hem_gpu_num_buffer(num, "out", (uint64_t)n * 4);
        CHECK(hem_gpu_num_upload(num, gi, 0, in, (uint64_t)n * 4) == 0);
        uint32_t total = 0;
        CHECK(hem_gpu_num_scan_u32(num, gi, go, n, &total) == 0);
        CHECK(hem_gpu_num_download(num, go, 0, out, (uint64_t)n * 4) == 0);
        uint32_t run = 0, bad = 0, nz = 0;
        for (uint32_t i = 0; i < n; ++i) {
            bad += out[i] != run;
            run += in[i];
            nz += in[i] != 0u;
        }
        CHECK(bad == 0);
        CHECK(total == run);
        uint32_t count = 0;
        CHECK(hem_gpu_num_compact(num, gi, go, n, &count) == 0);
        CHECK(count == nz);
        if (count == nz && count > 0) {
            CHECK(hem_gpu_num_download(num, go, 0, idx, (uint64_t)count * 4) == 0);
            uint32_t k = 0, wrong = 0;
            for (uint32_t i = 0; i < n; ++i) {
                if (in[i]) {
                    wrong += idx[k++] != i;
                }
            }
            CHECK(wrong == 0);
        }
        if (bad || total != run || count != nz) {
            printf("  scan/compact failed at n = %u\n", n);
        }
        hem_gpu_num_forget(num, gi);
        hem_gpu_num_forget(num, go);
        wgpuBufferRelease(gi);
        wgpuBufferRelease(go);
        free(in);
        free(out);
        free(idx);
    }
}

static void test_rng(HemGpuNum *num) {
    const uint32_t n = 100003;
    uint32_t *cpu = (uint32_t *)malloc(n * sizeof(uint32_t));
    uint32_t *gpu = (uint32_t *)malloc(n * sizeof(uint32_t));
    if (!cpu || !gpu) {
        free(cpu);
        free(gpu);
        CHECK(0);
        return;
    }
    const uint64_t seed = 0x0123456789abcdefull;
    hem_philox_fill(seed, 42u, 7u, n, cpu);
    WGPUBuffer g = hem_gpu_num_buffer(num, "rng", (uint64_t)n * 4);
    CHECK(hem_gpu_num_rng_fill(num, g, n, seed, 42u, 7u) == 0);
    CHECK(hem_gpu_num_download(num, g, 0, gpu, (uint64_t)n * 4) == 0);
    uint32_t diff = 0;
    for (uint32_t i = 0; i < n; ++i) {
        diff += cpu[i] != gpu[i];
    }
    CHECK(diff == 0);
    hem_gpu_num_forget(num, g);
    wgpuBufferRelease(g);
    free(cpu);
    free(gpu);
}

static void fill_problem(const HemGrid3 *g, float *f, double *fd, double *exact) {
    const uint32_t m = g->nx;
    for (uint32_t k = 0; k < g->nz; ++k) {
        for (uint32_t j = 0; j < g->ny; ++j) {
            for (uint32_t i = 0; i < m; ++i) {
                const double x = (i + 1) * g->hx, y = (j + 1) * g->hy, z = (k + 1) * g->hz;
                const double e = sin(k_pi * x) * sin(k_pi * y) * sin(k_pi * z);
                const size_t q = i + m * (j + (size_t)g->ny * k);
                if (exact) {
                    exact[q] = e;
                }
                if (fd) {
                    fd[q] = 3.0 * k_pi * k_pi * e;
                }
                f[q] = (float)(3.0 * k_pi * k_pi * e);
            }
        }
    }
}

static void test_operator(HemGpuNum *num) {
    HemGrid3 g = {13, 9, 6, 0.1, 0.15, 0.2};
    const size_t n = hem_grid3_count(&g);
    float *u = (float *)malloc(n * sizeof(float));
    float *o = (float *)malloc(n * sizeof(float));
    double *ud = (double *)malloc(n * sizeof(double));
    double *od = (double *)malloc(n * sizeof(double));
    char err[256] = "";
    HemGpuPoisson *p = hem_gpu_poisson_create(num, &g, err, sizeof err);
    CHECK(p != NULL);
    if (p && u && o && ud && od) {
        for (size_t q = 0; q < n; ++q) {
            u[q] = (float)sin(0.21 * (double)q);
            ud[q] = u[q];
        }
        CHECK(hem_gpu_poisson_apply(p, u, o) == 0);
        hem_poisson_apply(&g, ud, od);
        double worst = 0.0, scale = 0.0;
        for (size_t q = 0; q < n; ++q) {
            worst = fmax(worst, fabs(o[q] - od[q]));
            scale = fmax(scale, fabs(od[q]));
        }
        CHECK(worst <= 1e-5 * scale);
    }
    hem_gpu_poisson_destroy(p);
    free(u);
    free(o);
    free(ud);
    free(od);
}

/* GPU solve of the sine problem; returns the max error against the analytic solution. In f32
 * the measured residual stops falling near 1e-7 * diag * |u| / |f| (about 1e-5 at 15^3, 1e-4 at
 * 63^3: the operator's terms cancel), while multigrid keeps improving the solution: so fixed
 * cycle counts are run where the tolerance cannot be measured, and want_rc says what to expect. */
static double gpu_error(HemGpuNum *num, uint32_t m, HemSolveMethod method, double tol, int maxit,
                        int want_rc, HemSolveStats *st, double *vs_cpu) {
    HemGrid3 g = {m, m, m, 1.0 / (m + 1), 1.0 / (m + 1), 1.0 / (m + 1)};
    const size_t n = hem_grid3_count(&g);
    float *f = (float *)malloc(n * sizeof(float));
    float *u = (float *)malloc(n * sizeof(float));
    double *fd = (double *)malloc(n * sizeof(double));
    double *ud = (double *)calloc(n, sizeof(double));
    double *ex = (double *)malloc(n * sizeof(double));
    double e = 1e9;
    char err[256] = "";
    HemGpuPoisson *p =
        f && u && fd && ud && ex ? hem_gpu_poisson_create(num, &g, err, sizeof err) : NULL;
    CHECK(p != NULL);
    if (p) {
        fill_problem(&g, f, fd, ex);
        CHECK(hem_gpu_poisson_set(p, f, NULL) == 0);
        const int rc = hem_gpu_poisson_solve(p, method, tol, maxit, st);
        CHECK(rc == want_rc);
        if (rc != want_rc) {
            printf("  solve m=%u method=%d: rc %d after %d, residual %.3e (%s)\n", m, (int)method,
                   rc, st->iterations, st->rel_residual,
                   hem_gpu_num_error(num) ? hem_gpu_num_error(num) : "");
        }
        CHECK(hem_gpu_poisson_get(p, u) == 0);
        e = 0.0;
        for (size_t q = 0; q < n; ++q) {
            e = fmax(e, fabs(u[q] - ex[q]));
        }
        if (vs_cpu) {
            HemSolveStats cs;
            CHECK(hem_poisson_solve(&g, method, fd, ud, 1e-10, 5000, &cs) == 0);
            double d = 0.0;
            for (size_t q = 0; q < n; ++q) {
                d = fmax(d, fabs(u[q] - ud[q]));
            }
            *vs_cpu = d;
        }
    }
    hem_gpu_poisson_destroy(p);
    free(f);
    free(u);
    free(fd);
    free(ud);
    free(ex);
    return e;
}

static void test_solvers(HemGpuNum *num) {
    HemSolveStats st;
    double d = 0.0;
    gpu_error(num, 7, HEM_SOLVE_JACOBI, 1e-5, 3000, 0, &st, &d);
    printf("  jacobi 7^3: %d sweeps, |gpu - cpu| %.2e\n", st.iterations, d);
    CHECK(d < 1e-4);
    gpu_error(num, 15, HEM_SOLVE_CG, 1e-4, 500, 0, &st, &d);
    printf("  cg 15^3: %d iterations, |gpu - cpu| %.2e\n", st.iterations, d);
    CHECK(d < 5e-4);
    CHECK(st.iterations < 120);
    gpu_error(num, 15, HEM_SOLVE_MG, 1e-12, 10, 1, &st, &d);
    printf("  mg 15^3: %d cycles, residual %.2e, |gpu - cpu| %.2e\n", st.iterations,
           st.rel_residual, d);
    CHECK(d < 1e-4);
    CHECK(st.rel_residual < 1e-4);
}

static void test_mg_convergence(HemGpuNum *num) {
    HemSolveStats s1, s2, s3;
    const double e1 = gpu_error(num, 15, HEM_SOLVE_MG, 1e-12, 12, 1, &s1, NULL);
    const double e2 = gpu_error(num, 31, HEM_SOLVE_MG, 1e-12, 12, 1, &s2, NULL);
    const double e3 = gpu_error(num, 63, HEM_SOLVE_MG, 1e-12, 12, 1, &s3, NULL);
    printf("  gpu mg max errors: %.3e %.3e %.3e (ratios %.2f %.2f), residuals %.1e %.1e %.1e\n", e1,
           e2, e3, e1 / e2, e2 / e3, s1.rel_residual, s2.rel_residual, s3.rel_residual);
    CHECK(e1 / e2 > 3.3 && e1 / e2 < 4.7); /* second order, as on the CPU */
    CHECK(e2 / e3 > 3.3 && e2 / e3 < 4.7);
    CHECK(s3.rel_residual < 1e-3); /* at the f32 floor */
}

int main(void) {
    HemGpu gpu;
    memset(&gpu, 0, sizeof gpu);
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    const int ok =
        hem_gpu_create_instance(&gpu, &opt) == 0 && hem_gpu_create_device(&gpu, &opt, NULL) == 0;
    CHECK(ok);
    if (!ok) {
        return TEST_EXIT();
    }
    printf("adapter: %s\n", gpu.adapter_name);
    char err[256] = "";
    HemGpuNum *num = hem_gpu_num_create(&gpu, 0, err, sizeof err);
    CHECK(num != NULL);
    if (!num) {
        printf("numerics: %s\n", err);
    } else {
        RUN_TEST_ARG(test_reductions, num);
        RUN_TEST_ARG(test_scan_compact, num);
        RUN_TEST_ARG(test_rng, num);
        RUN_TEST_ARG(test_operator, num);
        RUN_TEST_ARG(test_solvers, num);
        RUN_TEST_ARG(test_mg_convergence, num);
        CHECK(hem_gpu_num_error(num) == NULL);
        hem_gpu_num_destroy(num);
    }
    hem_gpu_destroy(&gpu);
    return TEST_EXIT();
}
