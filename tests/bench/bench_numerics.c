/*
 * GPU numerics benchmark (label "bench"): the reductions and the conjugate gradients they
 * drive, with and without subgroup operations.
 *
 *   sum     hem_gpu_num_sum over 16 M floats, read back each time (GB/s of input)
 *   cg      Poisson conjugate gradients on 128^3 nodes, 200 iterations (iterations/s): two
 *           dot products and a sum per iteration, each a reduction
 *   field   the FDTD field energy (reduce.wgsl) of a 3.3 M-node grid (sums/s)
 *
 * usage: bench_numerics            run with what the device has (subgroups where offered)
 *        HEM_GPU_SUBGROUPS=0 ...   the same through workgroup memory only
 * Prints "BENCH <case> <rate> <unit>" and "SUM <case> <value>" (the result, to compare the
 * two paths' accuracy).
 */
#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
#include "gpu/gpu_context.h"
#include "hem/hem.h"
#include "numerics/gpu_num.h"
#include "numerics/poisson.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

static float rnd(unsigned *s) {
    *s = *s * 1664525u + 1013904223u;
    return (float)((*s >> 8) & 0xFFFFu) / 65536.0f - 0.5f;
}

static int bench_sum(HemGpu *gpu) {
    char err[256];
    HemGpuNum *num = hem_gpu_num_create(gpu, 1u << 12, err, sizeof err);
    if (!num) {
        fprintf(stderr, "num: %s\n", err);
        return 1;
    }
    const uint32_t n = 1u << 24;
    float *h = (float *)malloc((size_t)n * sizeof(float));
    unsigned s = 1u;
    for (uint32_t i = 0; i < n; ++i) {
        h[i] = rnd(&s);
    }
    WGPUBuffer a = hem_gpu_num_buffer(num, "a", (uint64_t)n * 4u);
    double v = 0.0, best = 1e30;
    int rc = hem_gpu_num_upload(num, a, 0, h, (uint64_t)n * 4u) || hem_gpu_num_sum(num, a, n, &v);
    for (int r = 0; r < 5 && rc == 0; ++r) {
        const double t0 = now_s();
        for (int k = 0; k < 10 && rc == 0; ++k) {
            rc = hem_gpu_num_sum(num, a, n, &v);
        }
        const double dt = (now_s() - t0) / 10.0;
        best = dt < best ? dt : best;
    }
    if (rc == 0) {
        printf("BENCH sum   %10.1f GB/s   (%u floats, %.3f ms)\n", 4e-9 * n / best, n, 1e3 * best);
        printf("SUM sum   %.9g\n", v);
    }
    free(h);
    hem_gpu_num_destroy(num);
    return rc ? 1 : 0;
}

static int bench_cg(HemGpu *gpu) {
    char err[256];
    HemGpuNum *num = hem_gpu_num_create(gpu, 1u << 12, err, sizeof err);
    if (!num) {
        fprintf(stderr, "num: %s\n", err);
        return 1;
    }
    const HemGrid3 g = {128, 128, 128, 1.0 / 129.0, 1.0 / 129.0, 1.0 / 129.0};
    HemGpuPoisson *p = hem_gpu_poisson_create(num, &g, err, sizeof err);
    if (!p) {
        fprintf(stderr, "poisson: %s\n", err);
        hem_gpu_num_destroy(num);
        return 1;
    }
    const size_t n = hem_grid3_count(&g);
    float *f = (float *)malloc(n * sizeof(float));
    unsigned s = 7u;
    for (size_t i = 0; i < n; ++i) {
        f[i] = rnd(&s);
    }
    int rc = hem_gpu_poisson_set(p, f, NULL);
    HemSolveStats st;
    memset(&st, 0, sizeof st);
    double best = 1e30;
    for (int r = 0; r < 3 && rc == 0; ++r) {
        rc = hem_gpu_poisson_set(p, f, NULL);
        hem_gpu_wait_idle(gpu);
        const double t0 = now_s();
        rc |= hem_gpu_poisson_solve(p, HEM_SOLVE_CG, 1e-30, 200, &st) < 0;
        const double dt = now_s() - t0;
        best = dt < best ? dt : best;
    }
    if (rc == 0) {
        printf("BENCH cg    %10.1f it/s   (128^3, %d iterations, residual %.3e)\n",
               st.iterations / best, st.iterations, st.rel_residual);
        printf("SUM cg    %.9g\n", st.rel_residual);
    }
    free(f);
    hem_gpu_poisson_destroy(p);
    hem_gpu_num_destroy(num);
    return rc ? 1 : 0;
}

static int bench_field(HemGpu *gpu) {
    static const char scene_txt[] =
        "{\"schema_version\":1,\"domain\":{\"min\":-0.064,\"max\":0.064,\"cell\":0.001},"
        "\"time\":{\"steps\":1000},\"boundaries\":\"cpml\",\"pml\":{\"cells\":10},"
        "\"sources\":[{\"name\":\"d\",\"type\":\"current\",\"component\":\"Ez\","
        "\"position\":[0,0,0.0005],\"waveform\":{\"type\":\"ricker\",\"f0\":6e9,"
        "\"amplitude\":0.001}}]}";
    HemScene sc;
    HemFdtdSetup s;
    char err[256];
    if (hem_scene_parse_json(scene_txt, &sc, err, sizeof err) != 0 ||
        hem_fdtd_setup_build(&sc, &s, err, sizeof err) != 0) {
        fprintf(stderr, "field: %s\n", err);
        return 1;
    }
    HemFdtdGpu g;
    int rc = hem_fdtd_gpu_init(&g, gpu, &s);
    double e = 0.0, best = 1e30;
    if (rc == 0) {
        rc = hem_fdtd_gpu_run(&g, 200) || hem_fdtd_gpu_field_energy(&g, &e);
        for (int r = 0; r < 5 && rc == 0; ++r) {
            const double t0 = now_s();
            for (int k = 0; k < 20 && rc == 0; ++k) {
                rc = hem_fdtd_gpu_field_energy(&g, &e);
            }
            const double dt = (now_s() - t0) / 20.0;
            best = dt < best ? dt : best;
        }
        if (rc == 0) {
            printf("BENCH field %10.1f sums/s (%.2f M nodes)\n", 1.0 / best, 1e-6 * (double)s.n);
            printf("SUM field %.9g\n", e);
        }
        hem_fdtd_gpu_destroy(&g);
    }
    hem_fdtd_setup_free(&s);
    hem_scene_free(&sc);
    return rc ? 1 : 0;
}

int main(int argc, char **argv) {
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    HemGpu gpu;
    if (hem_gpu_create_instance(&gpu, &opt) != 0 || hem_gpu_create_device(&gpu, &opt, NULL) != 0) {
        fprintf(stderr, "no GPU\n");
        return 1;
    }
    printf("%s [%s], subgroups %s (%u to %u)\n", gpu.adapter_name,
           hem_gpu_backend_name(gpu.backend_type), gpu.subgroups ? "on" : "off", gpu.subgroup_min,
           gpu.subgroup_max);
    int fails = 0;
    const int all = argc < 2;
    for (int c = 0; c < 3; ++c) {
        static const char *const names[3] = {"sum", "cg", "field"};
        int want = all;
        for (int i = 1; i < argc; ++i) {
            want |= strcmp(argv[i], names[c]) == 0;
        }
        if (want) {
            fails += c == 0 ? bench_sum(&gpu) : c == 1 ? bench_cg(&gpu) : bench_field(&gpu);
        }
    }
    hem_gpu_destroy(&gpu);
    return fails ? 1 : 0;
}
