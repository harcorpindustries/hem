/*
 * hem-cli: headless runner.
 */
#include "hem/hem.h"
#include "hem/scene.h"

#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
#include "gpu/gpu_context.h"
#include "gpu/gpu_selftest.h"
#include "io/out_csv.h"
#include "io/out_vti.h"
#include "fdtd/nf2ff.h"
#include "fdtd/sparams.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(void) {
    printf("HEM headless runner %s\n\n"
           "usage: hem-cli [options]\n"
           "       hem-cli run <scene.json> [-o probes.csv] [--cpu] [--steps N]\n"
           "                   [--out-dir DIR] [--fields-vti FILE]\n"
           "       hem-cli sparams <scene.json> [--cpu] [--out-dir DIR]\n\n"
           "options:\n"
           "  --version        print version and exit\n"
           "  --gpu-info       print the selected GPU adapter and limits\n"
           "  --gpu-selftest   run a compute self-test on the GPU (exit 0 on success)\n"
           "  --verbose        debug logging\n"
           "  --help           this text\n\n"
           "run options:\n"
           "  -o FILE          probe time series CSV (default: probes.csv)\n"
           "  --cpu            use the CPU reference solver instead of the GPU\n"
           "  --steps N        override the number of time steps\n"
           "  --out-dir DIR    directory for monitor outputs (<name>.vti, default .)\n"
           "  --fields-vti F   write the final E/H fields as a .vti snapshot\n\n"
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

static int open_gpu(HemGpu *gpu) {
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    if (hem_gpu_create_instance(gpu, &opt) != 0 || hem_gpu_create_device(gpu, &opt, NULL) != 0) {
        hem_gpu_destroy(gpu);
        return -1;
    }
    return 0;
}

/* Bistatic RCS cuts: phi = 0 and phi = 90 deg planes, theta 0..180 deg in 1 deg steps. */
static int write_farfield(const char *out_dir, const HemFdtdSetup *s, const float *dft) {
    char path[1024];
    snprintf(path, sizeof path, "%s/farfield.csv", out_dir);
    FILE *f = fopen(path, "w");
    if (!f) {
        HEM_FAIL("run: cannot write %s", path);
        return -1;
    }
    fprintf(f, "freq_hz,phi_deg,theta_deg,rcs_m2,rcs_dbsm,rcs_theta_m2,rcs_phi_m2\n");
    const HemFdtdMonitor *m = &s->mon[s->ff_mon[0]];
    for (uint32_t fi = 0; fi < m->nfreq; ++fi) {
        for (int pc = 0; pc < 2; ++pc) {
            for (int t = 0; t <= 180; ++t) {
                double out[3];
                const double th = t * 3.14159265358979323846 / 180.0;
                const double ph = pc * 3.14159265358979323846 / 2.0;
                if (hem_nf2ff_rcs(s, dft, fi, th, ph, out) != 0) {
                    fclose(f);
                    return -1;
                }
                fprintf(f, "%.6e,%d,%d,%.6e,%.3f,%.6e,%.6e\n", m->freq[fi], pc * 90, t, out[0],
                        10.0 * log10(out[0] + 1e-300), out[1], out[2]);
            }
        }
    }
    fclose(f);
    HEM_INFO("run: wrote %s", path);
    return 0;
}

static int cmd_run(int argc, char **argv) {
    const char *scene_path = NULL;
    const char *out_path = "probes.csv";
    int use_cpu = 0;
    long steps_override = 0;
    const char *out_dir = ".";
    const char *fields_vti = NULL;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "--cpu") == 0) {
            use_cpu = 1;
        } else if (strcmp(argv[i], "--steps") == 0 && i + 1 < argc) {
            steps_override = atol(argv[++i]);
        } else if (strcmp(argv[i], "--out-dir") == 0 && i + 1 < argc) {
            out_dir = argv[++i];
        } else if (strcmp(argv[i], "--fields-vti") == 0 && i + 1 < argc) {
            fields_vti = argv[++i];
        } else if (strcmp(argv[i], "--verbose") == 0) {
            hem_log_set_level(HEM_LOG_DEBUG);
        } else if (argv[i][0] != '-' && !scene_path) {
            scene_path = argv[i];
        } else {
            fprintf(stderr, "run: unknown argument '%s'\n", argv[i]);
            return 2;
        }
    }
    if (!scene_path) {
        fprintf(stderr, "run: missing scene file\n");
        return 2;
    }

    char err[512];
    HemScene scene;
    if (hem_scene_load_json(scene_path, &scene, err, sizeof err) != 0) {
        HEM_FAIL("scene: %s", err);
        return 1;
    }
    if (steps_override > 0) {
        scene.steps = steps_override;
    }
    HemFdtdSetup setup;
    if (hem_fdtd_setup_build(&scene, &setup, err, sizeof err) != 0) {
        HEM_FAIL("setup: %s", err);
        hem_scene_free(&scene);
        return 1;
    }
    HEM_INFO("scene '%s': grid %ux%ux%u (%.2f M nodes), dt=%.4g s, %u steps, %u sources, "
             "%u probes",
             scene.name, setup.nx, setup.ny, setup.nz, (double)setup.n * 1e-6, setup.dt,
             setup.steps, setup.nsrc, setup.nprobe);
    if (setup.nwire) {
        HEM_INFO("thin wires: Courant factor %.3f in use", setup.courant);
    }
    if (setup.nconf) {
        HEM_INFO("sub-cell: %u face corrections (%u reopened edges, %u stabilised, %u wires)",
                 setup.nconf, setup.conf_edges, setup.conf_clamped, setup.nwire);
    }
    hem_scene_free(&scene);

    int rc = 1;
    float *probes =
        (float *)calloc((size_t)setup.steps * (setup.nprobe ? setup.nprobe : 1), sizeof(float));
    float *dft = setup.dft_count ? (float *)calloc((size_t)setup.dft_count, sizeof(float)) : NULL;
    float *fE = fields_vti ? (float *)malloc((size_t)(3 * setup.n) * sizeof(float)) : NULL;
    float *fH = fields_vti ? (float *)malloc((size_t)(3 * setup.n) * sizeof(float)) : NULL;
    if ((setup.dft_count && !dft) || (fields_vti && (!fE || !fH))) {
        HEM_FAIL("run: out of memory for outputs");
        free(probes);
        free(dft);
        free(fE);
        free(fH);
        hem_fdtd_setup_free(&setup);
        return 1;
    }
    double t0 = hem_clock_seconds();
    if (use_cpu) {
        HemFdtdCpu cpu;
        if (probes && hem_fdtd_cpu_init(&cpu, &setup) == 0) {
            hem_fdtd_cpu_run(&cpu, setup.steps);
            if (setup.nprobe) {
                memcpy(probes, cpu.probe_out, (size_t)setup.steps * setup.nprobe * sizeof(float));
            }
            if (dft) {
                memcpy(dft, cpu.dft, (size_t)setup.dft_count * sizeof(float));
            }
            if (fE) {
                memcpy(fE, cpu.E, (size_t)(3 * setup.n) * sizeof(float));
                memcpy(fH, cpu.H, (size_t)(3 * setup.n) * sizeof(float));
            }
            hem_fdtd_cpu_free(&cpu);
            rc = 0;
        }
    } else {
        HemGpu gpu;
        if (probes && open_gpu(&gpu) == 0) {
            HEM_INFO("gpu memory needed: %.1f MiB",
                     (double)hem_fdtd_setup_gpu_bytes(&setup) / (1024.0 * 1024.0));
            HemFdtdGpu solver;
            if (hem_fdtd_gpu_init(&solver, &gpu, &setup) == 0) {
                uint32_t report = setup.steps / 10u ? setup.steps / 10u : 1u;
                while (solver.step < setup.steps) {
                    hem_fdtd_gpu_run(&solver, report);
                    hem_gpu_wait_idle(&gpu);
                    HEM_INFO("run: step %u / %u", solver.step, setup.steps);
                }
                rc = hem_fdtd_gpu_read_probes(&solver, probes) == 0 ? 0 : 1;
                if (rc == 0 && dft && hem_fdtd_gpu_read_dft(&solver, dft) != 0) {
                    rc = 1;
                }
                if (rc == 0 && fE && hem_fdtd_gpu_read_fields(&solver, fE, fH) != 0) {
                    rc = 1;
                }
                hem_fdtd_gpu_destroy(&solver);
            }
            hem_gpu_destroy(&gpu);
        }
    }
    double elapsed = hem_clock_seconds() - t0;
    if (rc == 0) {
        double rate = (double)setup.n * setup.steps / (elapsed > 0 ? elapsed : 1e-9);
        HEM_INFO("run: done in %.2f s (%.1f Mcell-updates/s, %s)", elapsed, rate * 1e-6,
                 use_cpu ? "cpu" : "gpu");
        if (setup.nprobe) {
            if (hem_write_probes_csv(out_path, &setup, probes, setup.steps) == 0) {
                HEM_INFO("run: wrote %s", out_path);
            } else {
                HEM_FAIL("run: cannot write %s", out_path);
                rc = 1;
            }
        }
    }
    if (rc == 0) {
        if (setup.nf2ff && write_farfield(out_dir, &setup, dft) != 0) {
            rc = 1;
        }
        for (uint32_t m = 0; m < setup.nmon; ++m) {
            if (setup.mon[m].internal) {
                continue;
            }
            char path[1024];
            snprintf(path, sizeof path, "%s/%s.vti", out_dir, setup.mon[m].name);
            if (hem_write_vti_monitor(path, &setup, m, dft) == 0) {
                HEM_INFO("run: wrote %s", path);
            } else {
                HEM_FAIL("run: cannot write %s", path);
                rc = 1;
            }
        }
        if (fields_vti) {
            if (hem_write_vti_fields(fields_vti, &setup, fE, fH) == 0) {
                HEM_INFO("run: wrote %s", fields_vti);
            } else {
                HEM_FAIL("run: cannot write %s", fields_vti);
                rc = 1;
            }
        }
    }
    free(probes);
    free(dft);
    free(fE);
    free(fH);
    hem_fdtd_setup_free(&setup);
    return rc;
}

/* S-parameter sweep: one run per port, Touchstone + CSV output. */
static int cmd_sparams(int argc, char **argv) {
    const char *scene_path = NULL, *out_dir = ".";
    int use_cpu = 0;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--cpu") == 0) {
            use_cpu = 1;
        } else if (strcmp(argv[i], "--out-dir") == 0 && i + 1 < argc) {
            out_dir = argv[++i];
        } else if (argv[i][0] != '-' && !scene_path) {
            scene_path = argv[i];
        } else {
            fprintf(stderr, "sparams: unknown argument '%s'\n", argv[i]);
            return 2;
        }
    }
    if (!scene_path) {
        fprintf(stderr, "sparams: missing scene file\n");
        return 2;
    }
    char err[512];
    HemScene scene;
    if (hem_scene_load_json(scene_path, &scene, err, sizeof err) != 0) {
        HEM_FAIL("scene: %s", err);
        return 1;
    }
    HemSParams sp;
    const double t0 = hem_clock_seconds();
    int rc = hem_sparams_compute(&scene, !use_cpu, &sp, err, sizeof err);
    hem_scene_free(&scene);
    if (rc != 0) {
        HEM_FAIL("sparams: %s", err);
        return 1;
    }
    HEM_INFO("sparams: %d ports x %d frequencies in %.2f s", sp.nports, sp.nfreq,
             hem_clock_seconds() - t0);
    char path[1024];
    snprintf(path, sizeof path, "%s/sparams.s%dp", out_dir, sp.nports);
    int w = hem_sparams_write_touchstone(path, &sp);
    if (w == 0) {
        HEM_INFO("sparams: wrote %s", path);
    } else if (w == -2) {
        HEM_WARN("sparams: ports have different impedances; Touchstone skipped (see CSV)");
    } else {
        HEM_FAIL("sparams: cannot write %s", path);
        rc = 1;
    }
    snprintf(path, sizeof path, "%s/sparams.csv", out_dir);
    if (hem_sparams_write_csv(path, &sp) == 0) {
        HEM_INFO("sparams: wrote %s", path);
    } else {
        HEM_FAIL("sparams: cannot write %s", path);
        rc = 1;
    }
    hem_sparams_free(&sp);
    return rc;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "run") == 0) {
        return cmd_run(argc - 2, argv + 2);
    }
    if (argc >= 2 && strcmp(argv[1], "sparams") == 0) {
        return cmd_sparams(argc - 2, argv + 2);
    }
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
    HemGpu gpu;
    if (open_gpu(&gpu) != 0) {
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
