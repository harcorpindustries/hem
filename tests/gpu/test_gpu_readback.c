/*
 * Readbacks in place on unified memory (HemGpu.direct_read) against readbacks through a staging
 * copy, the portable path. Both must give the same bits:
 *   1. shared numerics: a pattern uploaded and read back whole and at offsets that are and are
 *      not multiples of 8 bytes, with the device opened each way
 *   2. the FDTD solver through the public API: every field component, slices across each axis
 *      (odd and even planes) and the probes after the same run, with direct reads allowed and
 *      with HEM_GPU_DIRECT_READ=0
 * On an adapter without unified memory (or without wgpu's mappable storage buffers) both runs
 * take the staging path and the test still checks they agree.
 */
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* setenv */
#endif

#include "gpu/gpu_context.h"
#include "hem/hem.h"
#include "hem_test.h"
#include "numerics/gpu_num.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_direct(const char *v) {
#if defined(_WIN32)
    _putenv_s("HEM_GPU_DIRECT_READ", v);
#else
    setenv("HEM_GPU_DIRECT_READ", v, 1);
#endif
}

static void test_numerics(void) {
    enum { N = 4099 };
    float *pat = (float *)malloc(N * sizeof(float));
    float *back = (float *)malloc(N * sizeof(float));
    CHECK(pat && back);
    if (!pat || !back) {
        free(pat);
        free(back);
        return;
    }
    for (int i = 0; i < N; ++i) {
        pat[i] = (float)i * 0.37f - 11.0f;
    }
    int modes = 0;
    for (int no_direct = 0; no_direct < 2; ++no_direct) {
        HemGpuOptions opt;
        hem_gpu_options_from_env(&opt);
        opt.no_direct_read = no_direct;
        HemGpu gpu;
        memset(&gpu, 0, sizeof gpu);
        if (hem_gpu_create_instance(&gpu, &opt) != 0 ||
            hem_gpu_create_device(&gpu, &opt, NULL) != 0) {
            printf("  no GPU: skipped\n");
            hem_gpu_destroy(&gpu);
            break;
        }
        CHECK(!no_direct || !gpu.direct_read);
        modes |= gpu.direct_read ? 1 : 0;
        char err[256] = "";
        HemGpuNum *num = hem_gpu_num_create(&gpu, 0, err, sizeof err);
        CHECK(num != NULL);
        WGPUBuffer b = num ? hem_gpu_num_buffer(num, "readback-test", N * sizeof(float)) : NULL;
        CHECK(b != NULL);
        if (b) {
            CHECK(hem_gpu_num_upload(num, b, 0, pat, N * sizeof(float)) == 0);
            /* offsets: 0, a multiple of 8, and 4 and 12 bytes (not mappable in place) */
            static const int first[5] = {0, 2, 1, 3, 1000};
            static const int count[5] = {N, 17, 33, 1, N - 1000};
            for (int k = 0; k < 5; ++k) {
                memset(back, 0, N * sizeof(float));
                CHECK(hem_gpu_num_download(num, b, (uint64_t)first[k] * 4u, back,
                                           (uint64_t)count[k] * 4u) == 0);
                const int ok = memcmp(back, pat + first[k], (size_t)count[k] * sizeof(float)) == 0;
                if (!ok) {
                    printf("  read of %d floats at float %d (%s) differs\n", count[k], first[k],
                           gpu.direct_read ? "in place allowed" : "staged");
                }
                CHECK(ok);
            }
            hem_gpu_num_forget(num, b);
            wgpuBufferRelease(b);
        }
        hem_gpu_num_destroy(num);
        printf("  numerics, readbacks %s: checked\n",
               gpu.direct_read ? "in place" : "through a staging copy");
        hem_gpu_destroy(&gpu);
    }
    printf("  this adapter %s read in place\n", modes ? "can" : "cannot");
    free(pat);
    free(back);
}

/* A dielectric block, a dipole and three probes in an 18 x 21 x 15 cell box: odd sizes, so
 * slices start at offsets that are and are not multiples of 8 bytes. */
static const char *k_scene =
    "{\"schema_version\":1,\"domain\":{\"min\":[0,0,0],\"max\":[0.018,0.021,0.015],"
    "\"cell\":0.001},\"time\":{\"steps\":200},\"boundaries\":\"cpml\",\"pml\":{\"cells\":4},"
    "\"materials\":[{\"name\":\"d\",\"eps_r\":4.0}],"
    "\"objects\":[{\"name\":\"b\",\"type\":\"box\",\"material\":\"d\","
    "\"min\":[0.004,0.005,0.004],\"max\":[0.01,0.012,0.009]}],"
    "\"sources\":[{\"name\":\"s\",\"type\":\"current\",\"component\":\"Ez\","
    "\"position\":[0.009,0.01,0.0075],\"waveform\":{\"type\":\"ricker\",\"f0\":2e10,"
    "\"amplitude\":0.001}}],"
    "\"probes\":[{\"name\":\"p1\",\"component\":\"Ez\",\"position\":[0.012,0.01,0.0075]},"
    "{\"name\":\"p2\",\"component\":\"Hx\",\"position\":[0.005,0.015,0.006]},"
    "{\"name\":\"p3\",\"component\":\"Ey\",\"position\":[0.014,0.004,0.01]}]}";

/* Everything readable after 60 steps, one float after another; NULL without a GPU. */
static float *fdtd_reads(const char *direct, size_t *count) {
    set_direct(direct);
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(k_scene, &s, err, sizeof err) != 0) {
        fprintf(stderr, "parse: %s\n", err);
        CHECK(0);
        return NULL;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_GPU;
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    HemSolverInfo in;
    memset(&in, 0, sizeof in);
    if (sv) {
        hem_solver_get_info(sv, &in);
    }
    if (!sv || in.backend != HEM_BACKEND_GPU) {
        printf("  no GPU solver: skipped\n");
        hem_solver_destroy(sv);
        hem_scene_free(&s);
        return NULL;
    }
    const size_t n = (size_t)in.nodes[0] * in.nodes[1] * in.nodes[2];
    const long steps = 60;
    const size_t total = 6 * n + 6 * n + (size_t)steps * (size_t)in.n_probes;
    float *out = (float *)calloc(total, sizeof(float));
    CHECK(out != NULL);
    size_t at = 0;
    if (out && hem_solver_step(sv, steps) == steps) {
        for (int c = HEM_EX; c <= HEM_HZ; ++c) {
            CHECK(hem_solver_read_field(sv, (HemComponent)c, out + at, n) == 0);
            at += n;
        }
        for (int a = 0; a < 3; ++a) {
            const int nu = in.nodes[a == 0 ? 1 : 0], nv = in.nodes[a == 2 ? 1 : 2];
            for (int k = 0; k < 2; ++k) {
                const int idx = in.nodes[a] / 2 + k;
                CHECK(hem_solver_read_slice(sv, k ? HEM_HY : HEM_EZ, a, idx, out + at,
                                            (size_t)nu * nv) == 0);
                at += (size_t)nu * nv;
            }
        }
        CHECK(hem_solver_read_probes(sv, out + at, (size_t)steps * in.n_probes) == 0);
        at += (size_t)steps * in.n_probes;
    } else {
        CHECK(0);
    }
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    *count = at;
    return out;
}

static void test_fdtd(void) {
    size_t na = 0, nb = 0;
    float *a = fdtd_reads("1", &na);
    float *b = fdtd_reads("0", &nb);
    set_direct("1");
    if (a && b) {
        CHECK(na == nb && na > 0);
        const int same = na == nb && memcmp(a, b, na * sizeof(float)) == 0;
        double peak = 0.0;
        for (size_t i = 0; i < na; ++i) {
            peak = fabs(a[i]) > peak ? fabs(a[i]) : peak;
        }
        printf("  FDTD: %zu values (fields, six slices, probes; peak %.3g), in place and staged "
               "%s\n",
               na, peak, same ? "agree bit for bit" : "DIFFER");
        CHECK(same);
        CHECK(peak > 0.0);
    }
    free(a);
    free(b);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    hem_log_set_level(HEM_LOG_WARN);
    RUN_TEST(test_numerics);
    RUN_TEST(test_fdtd);
    return TEST_EXIT();
}
