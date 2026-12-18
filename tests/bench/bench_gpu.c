/*
 * GPU solver benchmark through the public API (builds against an installed SDK, so the same
 * source times two releases side by side; see .github/workflows/bench.yml):
 *   box     a 128 mm CPML box of 1 mm cells with a dipole (about 3.3 M nodes)
 *   rcs     a plane wave on a dielectric sphere with a far-field box and a DFT plane monitor,
 *           8 frequencies each
 *   plasma  one million macro-particles in a periodic 64 mm box
 *   readback  the box's readbacks after the steps are done: all of E and H, and a slice
 *           across each axis (HEM_GPU_DIRECT_READ=0 reads through a staging copy even on
 *           unified memory, to compare)
 *   pw      a plane wave on a dielectric sphere in a 128 mm CPML box with one probe (3.3 M
 *           nodes): a field-update-bound run without current sources, where the preview
 *           precision applies
 *
 * usage: bench_gpu [box|rcs|plasma|readback|pw ...]   (all by default)
 * HEM_BENCH_PRECISION=preview runs the scenes in the preview precision (solver.precision:
 * 16-bit field storage where the GPU has it); its digests differ from full precision.
 * Prints "BENCH <case> <steps/s> <Mnode-steps/s>" lines, then "DIGEST <case> <hash>": a hash of
 * every field value, probe sample, monitor amplitude and far-field value at the end of the
 * timed run. Two builds that give the same digest computed bit-identical results (bench.yml
 * compares them).
 */
#include "hem/hem.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

/* FNV-1a over the bytes of n floats */
static unsigned long long fnv(unsigned long long h, const void *p, size_t bytes) {
    const unsigned char *b = (const unsigned char *)p;
    for (size_t i = 0; i < bytes; ++i) {
        h = (h ^ b[i]) * 1099511628211ull;
    }
    return h;
}

/* Hash of everything the solver computed so far; 0 when a read fails. */
static unsigned long long digest(HemSolver *sv, const HemSolverInfo *in) {
    unsigned long long h = 1469598103934665603ull;
    const size_t n = (size_t)in->nodes[0] * (size_t)in->nodes[1] * (size_t)in->nodes[2];
    const long done = hem_solver_steps_done(sv);
    size_t np = (size_t)(done > 0 ? done : 0) * (size_t)in->n_probes;
    size_t most = n > np ? n : np;
    for (int m = 0; m < in->n_monitors; ++m) {
        HemMonitorInfo mi;
        if (hem_solver_monitor_info(sv, m, &mi) == 0) {
            const size_t c = 6u * (size_t)mi.width * (size_t)mi.height;
            most = c > most ? c : most;
        }
    }
    float *buf = (float *)malloc((most ? most : 1) * sizeof(float));
    if (!buf) {
        return 0;
    }
    for (int c = HEM_EX; c <= HEM_HZ; ++c) {
        if (hem_solver_read_field(sv, (HemComponent)c, buf, n) != 0) {
            free(buf);
            return 0;
        }
        h = fnv(h, buf, n * sizeof(float));
    }
    if (np && hem_solver_read_probes(sv, buf, np) == 0) {
        h = fnv(h, buf, np * sizeof(float));
    }
    for (int m = 0; m < in->n_monitors; ++m) {
        HemMonitorInfo mi;
        if (hem_solver_monitor_info(sv, m, &mi) != 0) {
            continue;
        }
        const size_t c = 6u * (size_t)mi.width * (size_t)mi.height;
        for (int f = 0; f < mi.nfreq; ++f) {
            if (hem_solver_read_monitor(sv, m, f, buf, c) == 0) {
                h = fnv(h, buf, c * sizeof(float));
            }
        }
    }
    for (int f = 0; in->far_field && f < in->far_field_nfreq; ++f) {
        double r[3];
        if (hem_solver_rcs(sv, f, 1.0, 0.5, r) == 0) {
            h = fnv(h, r, sizeof r);
        }
    }
    free(buf);
    return h;
}

static const char box_scene[] =
    "{\"schema_version\":1,\"domain\":{\"min\":-0.064,\"max\":0.064,\"cell\":0.001},"
    "\"time\":{\"steps\":100000},\"boundaries\":\"cpml\",\"pml\":{\"cells\":10},"
    "\"sources\":[{\"name\":\"d\",\"type\":\"current\",\"component\":\"Ez\","
    "\"position\":[0,0,0.0005],\"waveform\":{\"type\":\"ricker\",\"f0\":6e9,"
    "\"amplitude\":0.001}}]}";

static const char rcs_scene[] =
    "{\"schema_version\":1,\"domain\":{\"min\":-0.05,\"max\":0.05,\"cell\":0.001},"
    "\"time\":{\"steps\":100000},\"boundaries\":\"cpml\",\"pml\":{\"cells\":10},"
    "\"materials\":[{\"name\":\"ceramic\",\"eps_r\":6.0}],"
    "\"objects\":[{\"name\":\"sphere\",\"type\":\"sphere\",\"material\":\"ceramic\","
    "\"center\":[0,0,0],\"radius\":0.015}],"
    "\"plane_wave\":{\"direction\":\"+x\",\"polarization\":\"z\","
    "\"box\":{\"min\":-0.035,\"max\":0.035},\"waveform\":{\"type\":\"modulated_gaussian\","
    "\"f0\":6e9,\"bandwidth\":6e9,\"amplitude\":1.0}},"
    "\"far_field\":{\"box\":{\"min\":-0.042,\"max\":0.042},"
    "\"frequencies\":[3e9,4e9,5e9,6e9,7e9,8e9,9e9,10e9]},"
    "\"monitors\":[{\"name\":\"xy\",\"type\":\"dft_plane\",\"normal\":\"z\",\"position\":0.0,"
    "\"frequencies\":[3e9,4e9,5e9,6e9,7e9,8e9,9e9,10e9]}]}";

static const char pw_scene[] =
    "{\"schema_version\":1,\"domain\":{\"min\":-0.064,\"max\":0.064,\"cell\":0.001},"
    "\"time\":{\"steps\":100000},\"boundaries\":\"cpml\",\"pml\":{\"cells\":10},"
    "\"materials\":[{\"name\":\"ceramic\",\"eps_r\":6.0}],"
    "\"objects\":[{\"name\":\"sphere\",\"type\":\"sphere\",\"material\":\"ceramic\","
    "\"center\":[0,0,0],\"radius\":0.02}],"
    "\"plane_wave\":{\"direction\":\"+x\",\"polarization\":\"z\","
    "\"box\":{\"min\":-0.05,\"max\":0.05},\"waveform\":{\"type\":\"modulated_gaussian\","
    "\"f0\":6e9,\"bandwidth\":6e9,\"amplitude\":1.0}},"
    "\"probes\":[{\"name\":\"p\",\"component\":\"Ez\",\"position\":[0.03,0,0]}]}";

/* density 1e16 m^-3 over (64 mm)^3 = 2.62e12 electrons in 1e6 macro-particles */
static const char plasma_scene[] =
    "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.064,\"cell\":0.001},"
    "\"time\":{\"steps\":100000},\"boundaries\":\"periodic\","
    "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":2.62144e6}],"
    "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\","
    "\"box\":{\"min\":0,\"max\":0.064},\"density\":1e16,\"temperature_ev\":10}],"
    "\"particles\":{\"max\":1100000,\"seed\":1}}";

static int run_case(const char *name, const char *txt, long warm, long steps) {
    HemScene s;
    char err[512] = "";
    /* the preview precision: "solver": {"precision": "preview"} after the version */
    const char *prec = getenv("HEM_BENCH_PRECISION");
    char *edited = NULL;
    if (prec && strcmp(prec, "preview") == 0) {
        static const char key[] = "\"schema_version\":1,";
        static const char add[] = "\"solver\":{\"precision\":\"preview\"},";
        const char *at = strstr(txt, key);
        edited = at ? (char *)malloc(strlen(txt) + sizeof add) : NULL;
        if (edited) {
            const size_t head = (size_t)(at - txt) + sizeof key - 1u;
            memcpy(edited, txt, head);
            memcpy(edited + head, add, sizeof add - 1u);
            strcpy(edited + head + sizeof add - 1u, txt + head);
            txt = edited;
        }
    }
    const int parsed = hem_scene_parse_json(txt, &s, err, sizeof err);
    free(edited);
    if (parsed != 0) {
        fprintf(stderr, "%s: scene: %s\n", name, err);
        return 1;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_GPU;
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "%s: solver: %s\n", name, err);
        hem_scene_free(&s);
        return 1;
    }
    HemSolverInfo in;
    hem_solver_get_info(sv, &in);
    const double nodes = (double)in.nodes[0] * in.nodes[1] * in.nodes[2];
    const size_t plane = (size_t)in.nodes[0] * (size_t)in.nodes[1];
    float *buf = (float *)malloc(plane * sizeof(float));
    int rc = buf ? 0 : 1;
    /* a slice read waits for the GPU: it brackets the timed steps */
    if (rc == 0 && (hem_solver_step(sv, warm) < 0 ||
                    hem_solver_read_slice(sv, HEM_EZ, 2, in.nodes[2] / 2, buf, plane) != 0)) {
        rc = 1;
    }
    double t0 = now_s(), t1 = t0;
    if (rc == 0) {
        if (hem_solver_step(sv, steps) < 0 ||
            hem_solver_read_slice(sv, HEM_EZ, 2, in.nodes[2] / 2, buf, plane) != 0) {
            rc = 1;
        }
        t1 = now_s();
    }
    if (rc != 0) {
        fprintf(stderr, "%s: run failed: %s\n", name, hem_solver_error(sv));
    } else {
        const double sps = (double)steps / (t1 - t0);
        printf("BENCH %-7s %10.2f steps/s %10.1f Mnode-steps/s  (%.2f M nodes, %ld steps)\n", name,
               sps, sps * nodes * 1e-6, nodes * 1e-6, steps);
        printf("DIGEST %-7s %016llx\n", name, digest(sv, &in));
    }
    free(buf);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return rc;
}

static int cmp_d(const void *a, const void *b) {
    const double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

/* Median time (ms) of `reps` calls of one readback; -1 when one fails. */
static double time_reads(HemSolver *sv, int what, int axis, int index, float *buf, size_t cap,
                         int reps) {
    double t[64] = {0.0};
    reps = reps < 1 ? 1 : (reps > 64 ? 64 : reps);
    for (int r = 0; r < reps; ++r) {
        const double t0 = now_s();
        const int rc = what == 0 ? hem_solver_read_field(sv, HEM_EZ, buf, cap)
                                 : hem_solver_read_slice(sv, HEM_EZ, axis, index, buf, cap);
        t[r] = (now_s() - t0) * 1e3;
        if (rc != 0) {
            return -1.0;
        }
    }
    qsort(t, (size_t)reps, sizeof t[0], cmp_d);
    return t[reps / 2];
}

static int run_readback(void) {
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(box_scene, &s, err, sizeof err) != 0) {
        fprintf(stderr, "readback: scene: %s\n", err);
        return 1;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_GPU;
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "readback: solver: %s\n", err);
        hem_scene_free(&s);
        return 1;
    }
    HemSolverInfo in;
    hem_solver_get_info(sv, &in);
    const size_t n = (size_t)in.nodes[0] * in.nodes[1] * in.nodes[2];
    float *buf = (float *)malloc(n * sizeof(float));
    int rc = buf && hem_solver_step(sv, 20) >= 0 ? 0 : 1;
    double ms[4] = {-1.0, -1.0, -1.0, -1.0};
    if (rc == 0) {
        ms[0] = time_reads(sv, 0, 0, 0, buf, n, 9); /* E and H, 6 n floats */
        for (int a = 0; a < 3; ++a) {
            ms[1 + a] = time_reads(sv, 1, a, in.nodes[a] / 2 + 1, buf, n, 31);
        }
        rc = ms[0] < 0.0 || ms[1] < 0.0 || ms[2] < 0.0 || ms[3] < 0.0;
    }
    if (rc != 0) {
        fprintf(stderr, "readback: failed: %s\n", hem_solver_error(sv));
    } else {
        printf("BENCH readback  fields %.2f ms (%.0f MB)  slice x %.3f ms  y %.3f ms  z %.3f ms"
               "  (medians)\n",
               ms[0], 24.0 * (double)n / 1e6, ms[1], ms[2], ms[3]);
        printf("DIGEST readback %016llx\n", digest(sv, &in));
    }
    free(buf);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return rc;
}

int main(int argc, char **argv) {
    const char *only = getenv("HEM_BENCH_STEPS");
    const long scale = only && atol(only) > 0 ? atol(only) : 1;
    int fails = 0;
    const char *wg = getenv("HEM_FIELD_WG");
    printf("hem %s, field workgroup %s\n", hem_version_string(), wg && wg[0] ? wg : "default");
    for (int c = 0; c < 5; ++c) {
        static const char *const names[5] = {"box", "rcs", "plasma", "readback", "pw"};
        int want = argc < 2;
        for (int i = 1; i < argc; ++i) {
            want |= strcmp(argv[i], names[c]) == 0;
        }
        if (!want) {
            continue;
        }
        if (c == 0) {
            fails += run_case("box", box_scene, 10, 100 * scale);
        } else if (c == 1) {
            fails += run_case("rcs", rcs_scene, 10, 100 * scale);
        } else if (c == 2) {
            fails += run_case("plasma", plasma_scene, 3, 10 * scale);
        } else {
            if (c == 3) {
                fails += run_readback();
            } else {
                fails += run_case("pw", pw_scene, 10, 100 * scale);
            }
        }
    }
    return fails ? 1 : 0;
}
