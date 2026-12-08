/*
 * hem-cli: headless runner.
 */
#include "hem/hem.h"
#include "hem/scene.h"
#include "hem/solver.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A scene name as a file name: folder separators and leading dots become '_', so a monitor
 * named "../x" cannot write outside the output folder. */
static void file_safe(const char *name, char *out, size_t size) {
    size_t o = 0;
    for (const char *p = name; *p && o + 1 < size; ++p) {
        const int bad = *p == '/' || *p == '\\' || *p == ':' || (o == 0 && *p == '.');
        out[o++] = bad ? '_' : *p;
    }
    if (o == 0 && size > 1) {
        out[o++] = '_';
    }
    out[o] = '\0';
}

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

static void cli_options(HemSolverOptions *opt, int use_cpu) {
    hem_solver_options_init(opt);
    opt->backend = use_cpu ? HEM_BACKEND_CPU : HEM_BACKEND_GPU;
}

static int print_gpu_info(void) {
    HemSolverOptions opt;
    cli_options(&opt, 0);
    HemDeviceInfo d;
    char err[256];
    if (hem_device_query(&opt, &d, err, sizeof err) != 0) {
        HEM_FAIL("gpu: %s", err);
        return -1;
    }
    printf("adapter      : %s\n", d.name);
    printf("vendor       : %s\n", d.vendor);
    printf("driver       : %s\n", d.driver);
    printf("backend      : %s\n", d.backend);
    printf("type         : %s\n", d.adapter_type);
    printf("max buffer   : %llu MiB\n", (unsigned long long)(d.max_buffer_bytes >> 20));
    printf("max storage  : %llu MiB\n", (unsigned long long)(d.max_storage_binding_bytes >> 20));
    return 0;
}

static int report_progress(long done, long total, void *user) {
    long *next = (long *)user;
    if (done >= *next || done == total) {
        HEM_INFO("run: step %ld / %ld", done, total);
        *next = done + (total / 10 > 0 ? total / 10 : 1);
    }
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
    HemSolverOptions opt;
    cli_options(&opt, use_cpu);
    HemSolver *sv = hem_solver_create(&scene, &opt, err, sizeof err);
    if (!sv) {
        HEM_FAIL("setup: %s", err);
        hem_scene_free(&scene);
        return 1;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    const double nodes = (double)info.nodes[0] * info.nodes[1] * info.nodes[2];
    HEM_INFO("scene '%s': grid %dx%dx%d (%.2f M nodes), dt=%.4g s, %ld steps, %d probes",
             scene.name, info.nodes[0], info.nodes[1], info.nodes[2], nodes * 1e-6, info.dt,
             info.steps, info.n_probes);
    if (info.subcell_faces) {
        HEM_INFO("sub-cell: %u face corrections, Courant factor %.3f", info.subcell_faces,
                 info.courant);
    }
    HEM_INFO("solver: %s (%s), %.1f MiB", use_cpu ? "cpu" : "gpu", info.device,
             (double)info.gpu_bytes / (1024.0 * 1024.0));
    const int n_monitors = info.n_monitors;
    const int n_detectors = info.n_detectors;
    hem_scene_free(&scene);

    const double t0 = hem_clock_seconds();
    long next = 0;
    int rc = hem_solver_run(sv, report_progress, &next) == 0 ? 0 : 1;
    const double elapsed = hem_clock_seconds() - t0;
    if (rc != 0) {
        HEM_FAIL("run: %s", hem_solver_error(sv));
    } else {
        const double rate = nodes * (double)info.steps / (elapsed > 0 ? elapsed : 1e-9);
        HEM_INFO("run: done in %.2f s (%.1f Mcell-updates/s, %s)", elapsed, rate * 1e-6,
                 use_cpu ? "cpu" : "gpu");
    }
    char path[1024];
    if (rc == 0 && info.n_probes) {
        rc = hem_solver_write_probes_csv(sv, out_path) == 0 ? 0 : 1;
        if (rc == 0) {
            HEM_INFO("run: wrote %s", out_path);
        }
    }
    if (rc == 0 && info.far_field) {
        snprintf(path, sizeof path, "%s/farfield.csv", out_dir);
        rc = hem_solver_write_far_field_csv(sv, path) == 0 ? 0 : 1;
        if (rc == 0) {
            HEM_INFO("run: wrote %s", path);
        }
    }
    for (int m = 0; m < n_monitors && rc == 0; ++m) {
        HemMonitorInfo mi;
        hem_solver_monitor_info(sv, m, &mi);
        char file[64];
        file_safe(mi.name, file, sizeof file);
        snprintf(path, sizeof path, "%s/%s.vti", out_dir, file);
        rc = hem_solver_write_monitor_vti(sv, m, path) == 0 ? 0 : 1;
        if (rc == 0) {
            HEM_INFO("run: wrote %s", path);
        }
    }
    for (int d = 0; d < n_detectors && rc == 0; ++d) {
        HemDetectorInfo di;
        if (hem_solver_detector_info(sv, d, &di) != 0) {
            rc = 1;
            break;
        }
        char file[64];
        file_safe(di.name, file, sizeof file);
        snprintf(path, sizeof path, "%s/photons_%s.csv", out_dir, file);
        rc = hem_solver_write_photons_csv(sv, d, path) == 0 ? 0 : 1;
        if (rc == 0) {
            HEM_INFO("run: wrote %s (%ld photons at %.4g GHz, %.3e photons/Hz)", path, di.photons,
                     di.frequency * 1e-9, di.photons_per_hz);
        }
    }
    if (rc == 0 && fields_vti) {
        rc = hem_solver_write_fields_vti(sv, fields_vti) == 0 ? 0 : 1;
        if (rc == 0) {
            HEM_INFO("run: wrote %s", fields_vti);
        }
    }
    if (rc != 0 && hem_solver_error(sv)[0]) {
        HEM_FAIL("run: %s", hem_solver_error(sv));
    }
    hem_solver_destroy(sv);
    return rc;
}

static int sweep_progress(long done, long total, void *user) {
    (void)user;
    HEM_INFO("sparams: %ld / %ld ports", done, total);
    return 0;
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
    HemSolverOptions opt;
    cli_options(&opt, use_cpu);
    const double t0 = hem_clock_seconds();
    HemSParamResult *sp = hem_sparams_run(&scene, &opt, sweep_progress, NULL, err, sizeof err);
    hem_scene_free(&scene);
    if (!sp) {
        HEM_FAIL("sparams: %s", err);
        return 1;
    }
    const int np = hem_sparams_port_count(sp);
    HEM_INFO("sparams: %d ports x %d frequencies in %.2f s", np, hem_sparams_freq_count(sp),
             hem_clock_seconds() - t0);
    int rc = 0;
    char path[1024];
    snprintf(path, sizeof path, "%s/sparams.s%dp", out_dir, np);
    const int w = hem_sparams_write_touchstone(sp, path);
    if (w == 0) {
        HEM_INFO("sparams: wrote %s", path);
    } else if (w == -2) {
        HEM_WARN("sparams: ports have different impedances; Touchstone skipped (see CSV)");
    } else {
        HEM_FAIL("sparams: cannot write %s", path);
        rc = 1;
    }
    snprintf(path, sizeof path, "%s/sparams.csv", out_dir);
    if (hem_sparams_write_csv(sp, path) == 0) {
        HEM_INFO("sparams: wrote %s", path);
    } else {
        HEM_FAIL("sparams: cannot write %s", path);
        rc = 1;
    }
    hem_sparams_destroy(sp);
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
    int rc = 0;
    if (want_info && print_gpu_info() != 0) {
        rc = 1;
    }
    if (want_selftest) {
        HemSolverOptions opt;
        cli_options(&opt, 0);
        char err[256];
        if (hem_device_selftest(&opt, err, sizeof err) == 0) {
            HEM_INFO("gpu self-test passed");
        } else {
            HEM_FAIL("gpu self-test: %s", err);
            rc = 1;
        }
    }
    return rc;
}
