/*
 * hem-cli: headless runner.
 */
#include "hem/hem.h"

#include "gpu/gpu_context.h"
#include "gpu/gpu_selftest.h"

#include <stdio.h>
#include <string.h>

static void usage(void) {
    printf("HEM headless runner %s\n\n"
           "usage: hem-cli [options]\n"
           "  --version        print version and exit\n"
           "  --gpu-info       print the selected GPU adapter and limits\n"
           "  --gpu-selftest   run a compute self-test on the GPU (exit 0 on success)\n"
           "  --verbose        debug logging\n"
           "  --help           this text\n\n"
           "environment:\n"
           "  HEM_FORCE_FALLBACK_ADAPTER=1   prefer a software adapter\n"
           "  HEM_GPU_BACKEND=vulkan|metal|dx12|gl\n"
           "  HEM_GPU_VALIDATION=1           enable backend validation\n",
           hem_version_string());
}

static void print_gpu_info(const HemGpu *gpu) {
    printf("adapter      : %s\n", gpu->adapter_name);
    printf("vendor       : %s\n", gpu->adapter_vendor);
    printf("driver       : %s\n", gpu->adapter_driver);
    printf("backend      : %s\n", hem_gpu_backend_name(gpu->backend_type));
    printf("type         : %s\n", hem_gpu_adapter_type_name(gpu->adapter_type));
    printf("max buffer   : %llu MiB\n", (unsigned long long)(gpu->limits.maxBufferSize >> 20));
    printf("max storage  : %llu MiB\n",
           (unsigned long long)(gpu->limits.maxStorageBufferBindingSize >> 20));
    printf("max wg inv.  : %u\n", gpu->limits.maxComputeInvocationsPerWorkgroup);
}

int main(int argc, char **argv) {
    int want_info = 0;
    int want_selftest = 0;
    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        if (strcmp(a, "--version") == 0) {
            printf("hem-cli %s (%s)\n", hem_version_string(), hem_git_sha());
            return 0;
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage();
            return 0;
        } else if (strcmp(a, "--gpu-info") == 0) {
            want_info = 1;
        } else if (strcmp(a, "--gpu-selftest") == 0) {
            want_selftest = 1;
        } else if (strcmp(a, "--verbose") == 0) {
            hem_log_set_level(HEM_LOG_DEBUG);
        } else {
            fprintf(stderr, "unknown option: %s\n\n", a);
            usage();
            return 2;
        }
    }
    if (!want_info && !want_selftest) {
        usage();
        return 0;
    }

    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    HemGpu gpu;
    if (hem_gpu_create_instance(&gpu, &opt) != 0 || hem_gpu_create_device(&gpu, &opt, NULL) != 0) {
        hem_gpu_destroy(&gpu);
        return 1;
    }
    int rc = 0;
    if (want_info) {
        print_gpu_info(&gpu);
    }
    if (want_selftest) {
        rc = hem_gpu_selftest(&gpu, 1u << 20) == 0 ? 0 : 1;
    }
    hem_gpu_destroy(&gpu);
    return rc;
}
