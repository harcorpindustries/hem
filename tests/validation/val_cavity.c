/*
 * Validation: PEC rectangular cavity resonances.
 *
 * A 200 x 150 x 100 mm PEC box is excited by a broadband current element and
 * the resonance frequencies observed at a probe are compared with
 *   (1) the analytical cavity modes  f = c/2 sqrt((m/a)^2 + (n/b)^2 + (p/d)^2)
 *   (2) the exact discrete Yee-scheme resonance (numerical dispersion included):
 *       sin^2(w dt / 2) / (c dt)^2 = sum_i sin^2(k_i d_i / 2) / d_i^2
 * (1) checks the physics (tolerance 0.5 %), (2) checks the implementation
 * itself (tolerance 0.05 %).
 *
 * usage: val_cavity --cpu | --gpu  [--steps N]
 */
#include "hem/hem.h"
#include "hem/scene.h"

#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
#include "gpu/gpu_context.h"
#include "scene_util.h"
#include "spectrum.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define A    0.20
#define B    0.15
#define D    0.10
#define CELL 0.005

typedef struct Mode {
    int m, n, p;
} Mode;

static double analytic_freq(Mode md) {
    double x = md.m / A, y = md.n / B, z = md.p / D;
    return 0.5 * HEM_C0 * sqrt(x * x + y * y + z * z);
}

static double yee_freq(Mode md, double dt) {
    const double k[3] = {md.m * SPEC_PI / A, md.n * SPEC_PI / B, md.p * SPEC_PI / D};
    double sum = 0.0;
    for (int i = 0; i < 3; ++i) {
        double s = sin(0.5 * k[i] * CELL) / CELL;
        sum += s * s;
    }
    return asin(HEM_C0 * dt * sqrt(sum)) / (SPEC_PI * dt);
}

int main(int argc, char **argv) {
    int use_gpu = 0;
    long steps = 20000;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--gpu") == 0) {
            use_gpu = 1;
        } else if (strcmp(argv[i], "--cpu") == 0) {
            use_gpu = 0;
        } else if (strcmp(argv[i], "--steps") == 0 && i + 1 < argc) {
            steps = atol(argv[++i]);
        }
    }

    HemScene scene;
    hem_scene_init(&scene);
    snprintf(scene.name, sizeof scene.name, "validation: PEC cavity");
    tu_set_domain(&scene, 0, 0, 0, A, B, D, CELL);
    scene.steps = steps;
    scene.courant = 0.99;
    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_RICKER;
    w.f0 = 1.6e9;
    w.amplitude = 1.0;
    tu_add_source(&scene, HEM_EX, 0.074, 0.0435, 0.023, &w);
    tu_add_source(&scene, HEM_EY, 0.074, 0.0435, 0.023, &w);
    tu_add_source(&scene, HEM_EZ, 0.074, 0.0435, 0.023, &w);
    tu_add_probe(&scene, HEM_EX, 0.131, 0.1015, 0.067);
    tu_add_probe(&scene, HEM_EY, 0.131, 0.1015, 0.067);
    tu_add_probe(&scene, HEM_EZ, 0.131, 0.1015, 0.067);

    char err[256];
    HemFdtdSetup setup;
    if (hem_fdtd_setup_build(&scene, &setup, err, sizeof err) != 0) {
        fprintf(stderr, "setup failed: %s\n", err);
        return 1;
    }
    hem_scene_free(&scene);
    printf("grid %ux%ux%u, dt=%.6e s, %u steps, solver=%s\n", setup.nx, setup.ny, setup.nz,
           setup.dt, setup.steps, use_gpu ? "gpu" : "cpu");

    float *probes = (float *)calloc((size_t)setup.steps * setup.nprobe, sizeof(float));
    int ok_run = 0;
    double t0 = hem_clock_seconds();
    if (use_gpu) {
        HemGpu gpu;
        HemGpuOptions opt;
        hem_gpu_options_from_env(&opt);
        if (hem_gpu_create_instance(&gpu, &opt) == 0 &&
            hem_gpu_create_device(&gpu, &opt, NULL) == 0) {
            HemFdtdGpu g;
            if (hem_fdtd_gpu_init(&g, &gpu, &setup) == 0) {
                hem_fdtd_gpu_run(&g, setup.steps);
                ok_run = hem_fdtd_gpu_read_probes(&g, probes) == 0;
                hem_fdtd_gpu_destroy(&g);
            }
        }
        hem_gpu_destroy(&gpu);
    } else {
        HemFdtdCpu cpu;
        if (hem_fdtd_cpu_init(&cpu, &setup) == 0) {
            hem_fdtd_cpu_run(&cpu, setup.steps);
            memcpy(probes, cpu.probe_out, (size_t)setup.steps * setup.nprobe * sizeof(float));
            hem_fdtd_cpu_free(&cpu);
            ok_run = 1;
        }
    }
    double elapsed = hem_clock_seconds() - t0;
    if (!ok_run) {
        fprintf(stderr, "solver run failed\n");
        free(probes);
        hem_fdtd_setup_free(&setup);
        return 1;
    }
    printf("solver time %.2f s (%.1f Mcell-updates/s)\n", elapsed,
           (double)setup.n * setup.steps / (elapsed > 0 ? elapsed : 1e-9) * 1e-6);

    int finite = 1;
    for (size_t i = 0; i < (size_t)setup.steps * setup.nprobe; ++i) {
        if (!isfinite(probes[i])) {
            finite = 0;
            break;
        }
    }

    const Mode modes[] = {{1, 1, 0}, {1, 0, 1}, {1, 1, 1}};
    const int nmodes = (int)(sizeof modes / sizeof modes[0]);
    int failures = finite ? 0 : 1;
    char table[2048];
    int len = snprintf(table, sizeof table,
                       "### PEC cavity resonances (%s, %u steps)\n\n"
                       "| mode | analytic GHz | Yee GHz | measured GHz | err vs analytic | err vs "
                       "Yee | result |\n|---|---|---|---|---|---|---|\n",
                       use_gpu ? "GPU" : "CPU", setup.steps);
    for (int i = 0; i < nmodes; ++i) {
        double fa = analytic_freq(modes[i]);
        double fy = yee_freq(modes[i], setup.dt);
        double fm =
            spectrum_peak(probes, setup.nprobe, setup.steps, setup.dt, 0.97 * fa, 1.03 * fa);
        double ea = fabs(fm - fa) / fa;
        double ey = fabs(fm - fy) / fy;
        int pass = finite && ea < 5e-3 && ey < 5e-4;
        failures += !pass;
        printf("TM/TE %d%d%d: analytic %.6f GHz  yee %.6f GHz  measured %.6f GHz  "
               "err %.4f %% / %.4f %%  %s\n",
               modes[i].m, modes[i].n, modes[i].p, fa * 1e-9, fy * 1e-9, fm * 1e-9, ea * 100,
               ey * 100, pass ? "PASS" : "FAIL");
        len += snprintf(table + len, sizeof table - (size_t)len,
                        "| %d%d%d | %.5f | %.5f | %.5f | %.4f %% | %.4f %% | %s |\n", modes[i].m,
                        modes[i].n, modes[i].p, fa * 1e-9, fy * 1e-9, fm * 1e-9, ea * 100, ey * 100,
                        pass ? "PASS" : "FAIL");
    }
    if (!finite) {
        printf("non-finite field values detected (instability)\n");
    }
    const char *summary = getenv("GITHUB_STEP_SUMMARY");
    if (summary && summary[0]) {
        FILE *f = fopen(summary, "a");
        if (f) {
            fprintf(f, "%s\n", table);
            fclose(f);
        }
    }
    free(probes);
    hem_fdtd_setup_free(&setup);
    printf("%s\n", failures ? "VALIDATION FAILED" : "VALIDATION PASSED");
    return failures ? 1 : 0;
}
