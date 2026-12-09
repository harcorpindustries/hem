/*
 * hem-cli: headless runner.
 */
#include "hem/hem.h"
#include "hem/scene.h"
#include "hem/solver.h"
#include "io/text_safe.h"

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
           "                   [--out-dir DIR] [--fields-vti FILE] [--particle-dump N]\n"
           "                   [--dft-decimation N|auto] [--gpu-tiling on|off]\n"
           "                   [--gpus N|all|same:N] [--halo K]\n"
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
           "  --fields-vti F   write the final E/H fields as a .vti snapshot\n"
           "  --particle-dump N  scenes with particles: also write the particles every N steps\n"
           "                   to particle_dump.csv (at most 100000 per dump, 10 million rows)\n"
           "  (scenes with particles also get particles.csv and collected.csv in --out-dir)\n"
           "  --dft-decimation N|auto  DFT monitors accumulate every N steps (1: every step;\n"
           "                   auto: from the sources' spectrum, the default)\n"
           "  --gpu-tiling on|off  field updates through workgroup memory (default off;\n"
           "                   same results, speed depends on the GPU)\n"
           "  --gpus N|all|same:N  cut the grid into slabs over N GPUs (all: every GPU;\n"
           "                   same:N: N devices on one GPU, for testing); same results\n"
           "  --halo K         ghost layers between slabs, swapped every K steps (default:\n"
           "                   chosen from the exchange latency)\n\n"
           "environment:\n"
           "  HEM_FORCE_FALLBACK_ADAPTER=1   prefer a software adapter\n"
           "  HEM_GPU_BACKEND=vulkan|metal|dx12|gl\n"
           "  HEM_GPU_VALIDATION=1           enable backend validation\n"
           "  HEM_GPU_TILING=1               tiled field updates (as --gpu-tiling on)\n"
           "  HEM_GPUS=N|all|same:N|i,j,...  several GPUs (as --gpus; i,j: adapter numbers)\n"
           "  HEM_HALO=K                     ghost layers (as --halo)\n",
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

/* A name as one CSV field: quoted when it holds a comma, a quote or a line break. */
/* A name as one CSV cell: quoted when needed, never a spreadsheet formula. */
static void csv_name(FILE *f, const char *name) {
    hem_csv_write_cell(f, name);
}

/* Particle outputs of `hem-cli run`: totals over time, charge collected per object, and
 * optional dumps of the particles themselves. */
typedef struct ParticleOut {
    FILE *series; /* particles.csv */
    FILE *dump;   /* particle_dump.csv, or NULL */
    long dump_every;
    long dump_rows;
    int nobj;
    double *q_prev; /* collected charge at the previous row, per object */
    double t_prev;
    float *pos, *mom;
    int *spc;
} ParticleOut;

#define DUMP_PER_STEP 100000L
#define DUMP_ROWS_MAX 10000000L

static int particle_out_open(ParticleOut *po, const char *out_dir, const HemScene *s,
                             long dump_every) {
    memset(po, 0, sizeof *po);
    char path[1024];
    snprintf(path, sizeof path, "%s/particles.csv", out_dir);
    po->series = fopen(path, "w");
    if (!po->series) {
        HEM_FAIL("run: cannot write %s", path);
        return -1;
    }
    po->nobj = s->n_shapes;
    po->q_prev = (double *)calloc((size_t)(po->nobj > 0 ? po->nobj : 1), sizeof(double));
    if (!po->q_prev) {
        HEM_FAIL("run: out of memory");
        fclose(po->series);
        po->series = NULL;
        return -1;
    }
    fputs("step,time_s,count,injected,removed,dropped,kinetic_energy_j,field_energy_j,"
          "total_energy_j,escaped_charge_c",
          po->series);
    for (int o = 0; o < po->nobj; ++o) {
        char col[96];
        snprintf(col, sizeof col, "collected_c:%s", s->shapes[o].name);
        fputc(',', po->series);
        csv_name(po->series, col); /* quoted as a whole when the name holds a comma */
    }
    fputc('\n', po->series);
    if (dump_every > 0) {
        snprintf(path, sizeof path, "%s/particle_dump.csv", out_dir);
        po->dump = fopen(path, "w");
        po->pos = (float *)malloc((size_t)DUMP_PER_STEP * 3 * sizeof(float));
        po->mom = (float *)malloc((size_t)DUMP_PER_STEP * 3 * sizeof(float));
        po->spc = (int *)malloc((size_t)DUMP_PER_STEP * sizeof(int));
        if (!po->dump || !po->pos || !po->mom || !po->spc) {
            HEM_FAIL("run: cannot write %s", path);
            return -1;
        }
        po->dump_every = dump_every;
        fputs("step,time_s,species,x_m,y_m,z_m,ux_m_s,uy_m_s,uz_m_s\n", po->dump);
    }
    return 0;
}

static void particle_out_row(ParticleOut *po, HemSolver *sv, const HemScene *s, double dt) {
    HemParticleStats st;
    if (hem_solver_particle_stats(sv, &st) != 0) {
        return;
    }
    const long step = hem_solver_steps_done(sv);
    fprintf(po->series, "%ld,%.9e,%ld,%ld,%ld,%ld,%.9e,%.9e,%.9e,%.9e", step, (double)step * dt,
            st.count, st.injected, st.removed, st.dropped, st.kinetic_energy, st.field_energy,
            st.kinetic_energy + st.field_energy, st.escaped_charge);
    for (int o = 0; o < po->nobj; ++o) {
        double q = 0.0;
        hem_solver_collected_charge(sv, o, &q);
        fprintf(po->series, ",%.9e", q);
    }
    fputc('\n', po->series);
    if (po->dump && step % po->dump_every == 0 && po->dump_rows < DUMP_ROWS_MAX) {
        const long n = hem_solver_read_particles(sv, po->pos, po->mom, po->spc, DUMP_PER_STEP);
        for (long i = 0; i < n && po->dump_rows < DUMP_ROWS_MAX; ++i, ++po->dump_rows) {
            const int k = po->spc[i];
            fprintf(po->dump, "%ld,%.9e,", step, (double)step * dt);
            csv_name(po->dump,
                     k >= 0 && k < s->particles->n_species ? s->particles->species[k].name : "?");
            fprintf(po->dump, ",%.7e,%.7e,%.7e,%.7e,%.7e,%.7e\n", po->pos[3 * i],
                    po->pos[3 * i + 1], po->pos[3 * i + 2], po->mom[3 * i], po->mom[3 * i + 1],
                    po->mom[3 * i + 2]);
        }
    }
}

/* collected.csv: final charge per object, the mean current over the run and the current over
 * the last part of it. */
static int particle_out_close(ParticleOut *po, HemSolver *sv, const HemScene *s, double dt,
                              const char *out_dir, long last_span) {
    int rc = 0;
    if (po->series) {
        rc |= fclose(po->series) != 0;
    }
    if (po->dump) {
        rc |= fclose(po->dump) != 0;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/collected.csv", out_dir);
    FILE *f = sv ? fopen(path, "w") : NULL;
    if (sv && !f) {
        rc = 1;
    }
    if (f) {
        const double t = (double)hem_solver_steps_done(sv) * dt;
        fputs("object,name,collected_charge_c,mean_current_a,final_current_a\n", f);
        for (int o = 0; o < po->nobj; ++o) {
            double q = 0.0;
            hem_solver_collected_charge(sv, o, &q);
            const double span = (double)last_span * dt;
            fprintf(f, "%d,", o);
            csv_name(f, s->shapes[o].name);
            fprintf(f, ",%.9e,%.9e,%.9e\n", q, t > 0.0 ? q / t : 0.0,
                    span > 0.0 ? (q - po->q_prev[o]) / span : 0.0);
        }
        rc |= fclose(f) != 0;
    }
    free(po->q_prev);
    free(po->pos);
    free(po->mom);
    free(po->spc);
    return rc;
}

static int cmd_run(int argc, char **argv) {
    const char *scene_path = NULL;
    const char *out_path = "probes.csv";
    int use_cpu = 0;
    long steps_override = 0;
    const char *out_dir = ".";
    const char *fields_vti = NULL;
    long particle_dump = 0;
    long dft_decimation = -1; /* -1: as the scene says */
    int tiling = 0;           /* 0: HEM_GPU_TILING, 1: on, 2: off */
    int gpus = 0, halo = 0;   /* 0: HEM_GPUS / HEM_HALO */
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
        } else if (strcmp(argv[i], "--particle-dump") == 0 && i + 1 < argc) {
            particle_dump = atol(argv[++i]);
            if (particle_dump <= 0) {
                fprintf(stderr, "run: --particle-dump needs a positive step count\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--gpus") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            gpus = strcmp(v, "all") == 0         ? HEM_GPUS_ALL
                   : strncmp(v, "same:", 5) == 0 ? -atoi(v + 5)
                                                 : atoi(v);
            if (gpus == 0 || gpus < -16) {
                fprintf(stderr, "run: --gpus needs a count, all or same:N\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--halo") == 0 && i + 1 < argc) {
            halo = atoi(argv[++i]);
            if (halo < 1 || halo > 64) {
                fprintf(stderr, "run: --halo needs 1 to 64\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--gpu-tiling") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(v, "on") == 0) {
                tiling = 1;
            } else if (strcmp(v, "off") == 0) {
                tiling = 2;
            } else {
                fprintf(stderr, "run: --gpu-tiling needs on or off\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--dft-decimation") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            dft_decimation = strcmp(v, "auto") == 0 ? 0 : atol(v);
            if (dft_decimation < 0 || (dft_decimation == 0 && strcmp(v, "auto") != 0) ||
                dft_decimation > HEM_MAX_DFT_DECIMATION) {
                fprintf(stderr, "run: --dft-decimation needs auto or 1 to %d\n",
                        HEM_MAX_DFT_DECIMATION);
                return 2;
            }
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
    if (dft_decimation >= 0) {
        scene.dft_decimation = (int)dft_decimation;
    }
    HemSolverOptions opt;
    cli_options(&opt, use_cpu);
    opt.gpu_tiling = tiling;
    opt.gpu_count = gpus;
    opt.gpu_halo = halo;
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
    if (info.gpu_count > 1) {
        HEM_INFO("solver: %d GPUs, %d ghost layers", info.gpu_count, info.gpu_halo);
    }
    if (info.n_monitors || info.far_field || info.n_detectors) {
        HEM_INFO("DFT monitors: every %d step%s", info.dft_decimation,
                 info.dft_decimation == 1 ? "" : "s");
    }
    const int n_monitors = info.n_monitors;
    const int n_detectors = info.n_detectors;
    const int has_particles = hem_scene_has_particles(&scene);

    const double t0 = hem_clock_seconds();
    long next = 0;
    int rc = 0;
    if (!has_particles) {
        rc = hem_solver_run(sv, report_progress, &next) == 0 ? 0 : 1;
    } else {
        /* step in blocks so the particle totals can be written about 1000 times a run */
        ParticleOut po;
        rc = particle_out_open(&po, out_dir, &scene, particle_dump) == 0 ? 0 : 1;
        long every = info.steps / 1000 > 0 ? info.steps / 1000 : 1;
        if (particle_dump > 0 && particle_dump < every) {
            every = particle_dump;
        }
        long last_span = 0;
        if (rc == 0) {
            particle_out_row(&po, sv, &scene, info.dt);
        }
        while (rc == 0 && hem_solver_steps_done(sv) < info.steps) {
            const long before = hem_solver_steps_done(sv);
            long n = every - before % every;
            if (particle_dump > 0) {
                const long to_dump = particle_dump - before % particle_dump;
                n = to_dump < n ? to_dump : n;
            }
            for (int o = 0; o < po.nobj; ++o) {
                hem_solver_collected_charge(sv, o, &po.q_prev[o]);
            }
            const long done = hem_solver_step(sv, n);
            if (done < 0) {
                rc = 1;
                break;
            }
            last_span = done - before;
            particle_out_row(&po, sv, &scene, info.dt);
            report_progress(done, info.steps, &next);
        }
        if (particle_out_close(&po, rc == 0 ? sv : NULL, &scene, info.dt, out_dir, last_span) !=
                0 &&
            rc == 0) {
            HEM_FAIL("run: cannot write the particle files in %s", out_dir);
            rc = 1;
        }
        if (rc == 0) {
            HEM_INFO("run: wrote %s/particles.csv and %s/collected.csv%s", out_dir, out_dir,
                     particle_dump > 0 ? " and particle_dump.csv" : "");
        }
    }
    hem_scene_free(&scene);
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
            printf("hem-cli %s (%s)\nHEM by Harcorp Industries - https://harcorp.ai\n",
                   hem_version_string(), hem_git_sha());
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
