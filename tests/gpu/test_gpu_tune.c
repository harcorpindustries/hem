/*
 * Workgroup shape tuning (gpu/gpu_tune.h, fdtd/fdtd_tune.h).
 *
 *   test_gpu_tune --cache   (unit) the cache file: keys per adapter and driver, a stored shape
 *                           read back, shapes over the device's limits refused, a broken file
 *                           read as empty, forgetting one adapter or all
 *   test_gpu_tune --gpu     (gpu) the tuner on a small box: each candidate timed, the kept
 *                           shape fits and is cached, and the order runs choose a shape in:
 *                           HemGpu.field_wg, HEM_FIELD_WG, HEM_GPU_TUNE=0, the cache
 *
 * Each run keeps its cache in a folder of its own (HEM_CONFIG_DIR, the first argument after
 * the mode). That every shape computes bit-identical fields is checked in gpu.vs_cpu.
 */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* setenv */
#endif
#include "fdtd/fdtd_tune.h"
#include "gpu/gpu_tune.h"
#include "hem/hem.h"
#include "hem_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_env(const char *name, const char *v) {
#ifdef _WIN32
    _putenv_s(name, v ? v : "");
#else
    if (v) {
        setenv(name, v, 1);
    } else {
        unsetenv(name);
    }
#endif
}

/* A device that was never opened: only what the cache looks at. */
static void fake_gpu(HemGpu *g, const char *name, const char *driver) {
    memset(g, 0, sizeof *g);
    snprintf(g->adapter_name, sizeof g->adapter_name, "%s", name);
    snprintf(g->adapter_vendor, sizeof g->adapter_vendor, "vendor");
    snprintf(g->adapter_driver, sizeof g->adapter_driver, "%s", driver);
    g->backend_type = WGPUBackendType_Vulkan;
    g->limits.maxComputeWorkgroupSizeX = 256;
    g->limits.maxComputeWorkgroupSizeY = 256;
    g->limits.maxComputeWorkgroupSizeZ = 64;
    g->limits.maxComputeInvocationsPerWorkgroup = 256;
}

static void test_cache(void) {
    HemGpu a, a2, b;
    fake_gpu(&a, "GPU A", "driver 1");
    fake_gpu(&a2, "GPU A", "driver 2"); /* a new driver is timed again */
    fake_gpu(&b, "GPU B", "driver 1");
    CHECK(hem_gpu_tune_forget(NULL) == 0);
    uint32_t wg[3] = {0, 0, 0};
    CHECK(hem_gpu_tune_get(&a, HEM_TUNE_FDTD_FIELD, wg) != 0);

    const uint32_t s1[3] = {32, 8, 1}, s2[3] = {16, 4, 4};
    CHECK(hem_gpu_tune_put(&a, HEM_TUNE_FDTD_FIELD, s1, 1.5) == 0);
    CHECK(hem_gpu_tune_put(&b, HEM_TUNE_FDTD_FIELD, s2, 1.1) == 0);
    CHECK(hem_gpu_tune_get(&a, HEM_TUNE_FDTD_FIELD, wg) == 0);
    CHECK(wg[0] == 32 && wg[1] == 8 && wg[2] == 1);
    CHECK(hem_gpu_tune_get(&b, HEM_TUNE_FDTD_FIELD, wg) == 0);
    CHECK(wg[0] == 16 && wg[1] == 4 && wg[2] == 4);
    CHECK(hem_gpu_tune_get(&a2, HEM_TUNE_FDTD_FIELD, wg) != 0);
    CHECK(hem_gpu_tune_get(&a, "other.kernel", wg) != 0);

    /* a stored shape the device cannot run is not used */
    HemGpu small = a;
    small.limits.maxComputeInvocationsPerWorkgroup = 128;
    CHECK(hem_gpu_tune_get(&small, HEM_TUNE_FDTD_FIELD, wg) != 0);
    const uint32_t big[3] = {16, 16, 2}, deep[3] = {1, 1, 65}, zero[3] = {0, 8, 4};
    CHECK(!hem_gpu_tune_fits(&a, big));
    CHECK(!hem_gpu_tune_fits(&a, deep));
    CHECK(!hem_gpu_tune_fits(&a, zero));
    CHECK(hem_gpu_tune_fits(&a, s1));

    /* forgetting one adapter keeps the others */
    CHECK(hem_gpu_tune_forget(&a) == 0);
    CHECK(hem_gpu_tune_get(&a, HEM_TUNE_FDTD_FIELD, wg) != 0);
    CHECK(hem_gpu_tune_get(&b, HEM_TUNE_FDTD_FIELD, wg) == 0);

    /* a broken file reads as an empty cache, and the next store replaces it */
    char path[4200];
    CHECK(hem_gpu_tune_path(path, sizeof path) == 0);
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f) {
        fputs("{\"adapters\":[1,2", f);
        fclose(f);
    }
    CHECK(hem_gpu_tune_get(&b, HEM_TUNE_FDTD_FIELD, wg) != 0);
    CHECK(hem_gpu_tune_put(&a, HEM_TUNE_FDTD_FIELD, s2, 1.0) == 0);
    CHECK(hem_gpu_tune_get(&a, HEM_TUNE_FDTD_FIELD, wg) == 0);
    CHECK(wg[0] == 16);
    /* a shape out of range in the file is refused */
    f = fopen(path, "wb");
    if (f) {
        char key[1024];
        hem_gpu_tune_key(&a, key, sizeof key);
        fprintf(f, "{\"version\":1,\"adapters\":{\"%s\":{\"fdtd.field\":{\"wg\":[8.5,8,4]}}}}",
                key);
        fclose(f);
    }
    CHECK(hem_gpu_tune_get(&a, HEM_TUNE_FDTD_FIELD, wg) != 0);
    CHECK(hem_gpu_tune_forget(NULL) == 0);

    /* the mode */
    set_env("HEM_GPU_TUNE", "0");
    CHECK(hem_gpu_tune_mode() == HEM_TUNE_OFF);
    set_env("HEM_GPU_TUNE", "force");
    CHECK(hem_gpu_tune_mode() == HEM_TUNE_FORCE);
    set_env("HEM_GPU_TUNE", NULL);
    CHECK(hem_gpu_tune_mode() == HEM_TUNE_AUTO);
}

static void test_tuner(void) {
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    HemGpu gpu;
    if (hem_gpu_create_instance(&gpu, &opt) != 0 || hem_gpu_create_device(&gpu, &opt, NULL) != 0) {
        fprintf(stderr, "no GPU adapter\n");
        CHECK(0);
        return;
    }
    set_env("HEM_FIELD_WG", NULL);
    set_env("HEM_GPU_TUNE", NULL);
    CHECK(hem_gpu_tune_forget(NULL) == 0);

    HemFdtdTune t;
    char err[256] = "";
    CHECK(hem_fdtd_tune_box(&gpu, 10, &t, err, sizeof err) == 0);
    printf("tuned on %s in %.2f s (%llu nodes): %ux%ux%u, %.2fx\n", gpu.adapter_name, t.seconds,
           (unsigned long long)t.nodes, t.best[0], t.best[1], t.best[2], t.speedup);
    CHECK(t.n >= 2);
    CHECK(t.cand[0].wg[0] == 8 && t.cand[0].wg[1] == 8 && t.cand[0].wg[2] == 4);
    for (int i = 0; i < t.n; ++i) {
        CHECK(hem_gpu_tune_fits(&gpu, t.cand[i].wg));
        CHECK(t.cand[i].steps_per_s > 0.0);
    }
    CHECK(hem_gpu_tune_fits(&gpu, t.best));
    CHECK(t.speedup >= 1.0);
    CHECK(gpu.tuning == 0 && gpu.field_wg[0] == 0);

    /* the cache now names the kept shape, and runs use it */
    uint32_t wg[3];
    CHECK(hem_gpu_tune_get(&gpu, HEM_TUNE_FDTD_FIELD, wg) == 0);
    CHECK(memcmp(wg, t.best, sizeof wg) == 0);
    CHECK(hem_fdtd_field_shape(&gpu, wg) == HEM_SHAPE_CACHED);
    CHECK(memcmp(wg, t.best, sizeof wg) == 0);

    /* HEM_GPU_TUNE=0: the built-in shape, whatever the cache holds */
    set_env("HEM_GPU_TUNE", "0");
    CHECK(hem_fdtd_field_shape(&gpu, wg) == HEM_SHAPE_BUILTIN);
    CHECK(wg[0] == 8 && wg[1] == 8 && wg[2] == 4);
    set_env("HEM_GPU_TUNE", NULL);

    /* HEM_FIELD_WG wins over the cache; a bad one is ignored */
    set_env("HEM_FIELD_WG", "16,4,2");
    CHECK(hem_fdtd_field_shape(&gpu, wg) == HEM_SHAPE_ENV);
    CHECK(wg[0] == 16 && wg[1] == 4 && wg[2] == 2);
    set_env("HEM_FIELD_WG", "64,64,64");
    CHECK(hem_fdtd_field_shape(&gpu, wg) == HEM_SHAPE_CACHED);
    set_env("HEM_FIELD_WG", NULL);

    /* HemGpu.field_wg wins over everything */
    const uint32_t mine[3] = {4, 4, 4};
    memcpy(gpu.field_wg, mine, sizeof mine);
    CHECK(hem_fdtd_field_shape(&gpu, wg) == HEM_SHAPE_SET);
    CHECK(memcmp(wg, mine, sizeof wg) == 0);
    memset(gpu.field_wg, 0, sizeof gpu.field_wg);

    /* the front ends' command: show, then forget */
    HemTuneStatus st;
    CHECK(hem_fdtd_tune_command(&gpu, HEM_TUNE_SHOW, &st, NULL, err, sizeof err) == 0);
    CHECK(st.cached == 1);
    CHECK(memcmp(st.wg, t.best, sizeof st.wg) == 0);
    CHECK(strcmp(st.from, "tuned (cached)") == 0);
    CHECK(hem_fdtd_tune_command(&gpu, HEM_TUNE_FORGET, &st, NULL, err, sizeof err) == 0);
    CHECK(st.cached == 0);
    CHECK(hem_gpu_tune_get(&gpu, HEM_TUNE_FDTD_FIELD, wg) != 0);
    hem_gpu_destroy(&gpu);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: test_gpu_tune --cache|--gpu <scratch config folder>\n");
        return 2;
    }
    set_env("HEM_CONFIG_DIR", argv[2]);
    if (strcmp(argv[1], "--cache") == 0) {
        RUN_TEST(test_cache);
    } else {
        RUN_TEST(test_tuner);
    }
    return TEST_EXIT();
}
