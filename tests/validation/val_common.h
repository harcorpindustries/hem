/* Shared runner for validation programs: run a setup on CPU or GPU, return probe samples. */
#ifndef HEM_VAL_COMMON_H
#define HEM_VAL_COMMON_H

#include "hem/hem.h"

#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
#include "gpu/gpu_context.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Returns malloc'd [steps * nprobe] samples or NULL. */
static inline float *val_run(const HemFdtdSetup *setup, int use_gpu, double *elapsed) {
    float *probes = (float *)calloc((size_t)setup->steps * setup->nprobe, sizeof(float));
    if (!probes) {
        return NULL;
    }
    int ok = 0;
    double t0 = hem_clock_seconds();
    if (use_gpu) {
        HemGpu gpu;
        HemGpuOptions opt;
        hem_gpu_options_from_env(&opt);
        if (hem_gpu_create_instance(&gpu, &opt) == 0 &&
            hem_gpu_create_device(&gpu, &opt, NULL) == 0) {
            HemFdtdGpu g;
            if (hem_fdtd_gpu_init(&g, &gpu, setup) == 0) {
                hem_fdtd_gpu_run(&g, setup->steps);
                ok = hem_fdtd_gpu_read_probes(&g, probes) == 0;
                hem_fdtd_gpu_destroy(&g);
            }
        }
        hem_gpu_destroy(&gpu);
    } else {
        HemFdtdCpu cpu;
        if (hem_fdtd_cpu_init(&cpu, setup) == 0) {
            hem_fdtd_cpu_run(&cpu, setup->steps);
            memcpy(probes, cpu.probe_out, (size_t)setup->steps * setup->nprobe * sizeof(float));
            hem_fdtd_cpu_free(&cpu);
            ok = 1;
        }
    }
    if (elapsed) {
        *elapsed = hem_clock_seconds() - t0;
    }
    if (!ok) {
        free(probes);
        return NULL;
    }
    return probes;
}

static inline void val_summary(const char *markdown) {
    const char *summary = getenv("GITHUB_STEP_SUMMARY");
    if (summary && summary[0]) {
        FILE *f = fopen(summary, "a");
        if (f) {
            fprintf(f, "%s\n", markdown);
            fclose(f);
        }
    }
}

static inline int val_parse_gpu(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--gpu") == 0) {
            return 1;
        }
    }
    return 0;
}

#endif
