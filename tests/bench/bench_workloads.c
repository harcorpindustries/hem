/*
 * Reference benchmark workloads (PLAN.md Phase 12e item 1, used by every speed change of
 * Phase 12f): the same scenes, run the same way, on any machine, through the public API only
 * (so the file also builds against an installed SDK, like bench_gpu).
 *
 *   fdtd_demo     the app's built-in demo scene (examples/demo_tactical.json), FDTD on the GPU
 *   fdtd_large    a 192^3-cell CPML box with a dipole and a dielectric sphere, FDTD on the GPU
 *   heat          a powered board, 64 x 64 x 16 cells, backward Euler heat (the default scheme:
 *                 conjugate gradients) on the GPU
 *   heat_explicit the same board, 128 x 128 x 32 cells, explicit heat on the GPU, one stable
 *                 step per window
 *   acoustics     a room, 120 x 100 x 60 cells, acoustics on the GPU
 *   fluid_cavity  a lid-driven cubic cavity, 64^3 cells, lattice Boltzmann on the GPU
 *   pic_diode     a diode with a space-charge-limited cathode, a 2 keV beam and a proton
 *                 plasma, particle-in-cell on the GPU (the fields' digest covers the particles'
 *                 current)
 *   photons       the double slit (examples/double_slit.json) with its photon detector: the
 *                 FDTD run on the GPU, then each CPU stage of the detector timed on its own
 *                 (DFT readback, flux map, sampling 1e6 and 1e7 events, histogram, CSV export)
 *
 * The scenes live in tests/bench/workloads/ (the demo in examples/). Each workload runs a
 * warm-up (shader compilation, first uploads) that is not timed, then a timed run; it is
 * repeated and the median is printed.
 *
 * usage: bench_workloads [--root DIR] [--repeat N] [--scale S] [--list] [name ...]
 *   --root DIR   the source tree holding examples/ and tests/bench/workloads/
 *                (default: HEM_BENCH_ROOT, else the tree this was built from)
 *   --repeat N   timed runs per workload, median reported (default 3)
 *   --scale S    multiply the timed steps (FDTD) or windows (world) by S (default 1;
 *                HEM_BENCH_SCALE also sets it)
 *   --list       print the workloads and exit
 *
 * Output, one line per workload (and one DIGEST line: a hash of every field value at the end
 * of the last run, equal for two builds that computed bit-identical results):
 *   WORKLOAD <name> <steps/s> steps/s <Mcell/s> Mcell/s  (<cells> M cells, <steps> steps, <s> s)
 *   DIGEST <name> <hash>
 * Mcell/s is million cell updates per second: cells times steps over the timed seconds (for a
 * world with several modules, summed over the modules).
 *
 * The photons workload prints one line per stage, in the same columns, so bench.yml compares
 * them like the others (the third column, higher is faster):
 *   WORKLOAD photons_run      <steps/s> steps/s <Mcell/s> Mcell/s  (...)
 *   WORKLOAD photons_<stage>  <runs/s>  runs/s  <Mitem/s> Mitem/s  (<items> <what>, median
 *                             <ms> ms, min <ms>, max <ms>)
 *   DIGEST   photons_<stage>  <hash of what the stage produced>
 * Stages: dft (the first detector read after the run: the DFT readback from the GPU and one
 * flux map, items = DFT values read), flux (the flux map again, DFT already read, items =
 * cells), sample_1e6 and sample_1e7 (hem_solver_detector_hits, items = events), histogram
 * (60 bins over the 1e7 events, items = events; built in the source tree only: it is not in
 * the SDK), export_1e7 (hem_solver_write_photons_csv: sampling and writing, items = events).
 * --scale scales the event counts (not the run: the light must reach the detector).
 */
#include <hem/hem.h>
#include <hem/world.h>

#ifdef HEM_BENCH_IN_TREE
#include "fdtd/photons.h" /* hem_photon_histogram: internal, not in the SDK */
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef HEM_BENCH_SOURCE_DIR
#define HEM_BENCH_SOURCE_DIR "."
#endif

typedef enum { KIND_FDTD, KIND_WORLD, KIND_PHOTONS } Kind;

typedef struct Workload {
    const char *name;
    const char *file; /* relative to the root */
    Kind kind;
    long steps; /* FDTD: timed steps at scale 1 (world: from world.end_time / window) */
    const char *what;
} Workload;

static const Workload k_workloads[] = {
    {"fdtd_demo", "examples/demo_tactical.json", KIND_FDTD, 300,
     "the app's demo scene, 121 x 121 x 61 nodes, FDTD (GPU)"},
    {"fdtd_large", "tests/bench/workloads/fdtd_large.json", KIND_FDTD, 100,
     "CPML box, 193^3 nodes, FDTD (GPU)"},
    {"heat", "tests/bench/workloads/heat.json", KIND_WORLD, 0,
     "powered board, 64 x 64 x 16 cells, backward Euler heat (GPU)"},
    {"heat_explicit", "tests/bench/workloads/heat_explicit.json", KIND_WORLD, 0,
     "powered board, 128 x 128 x 32 cells, explicit heat (GPU)"},
    {"acoustics", "tests/bench/workloads/acoustics.json", KIND_WORLD, 0,
     "room, 120 x 100 x 60 cells, acoustics (GPU)"},
    {"fluid_cavity", "tests/bench/workloads/fluid_cavity.json", KIND_WORLD, 0,
     "lid-driven cavity, 64^3 cells, lattice Boltzmann (GPU)"},
    {"pic_diode", "tests/bench/workloads/pic_diode.json", KIND_FDTD, 300,
     "diode, 33^3 nodes: cathode emission, a beam and a plasma, particle-in-cell (GPU)"},
    {"photons", "examples/double_slit.json", KIND_PHOTONS, 0,
     "double slit, 300 x 4 x 240 cells, FDTD (GPU) and its photon detector (CPU)"},
};
#define N_WORKLOADS ((int)(sizeof k_workloads / sizeof k_workloads[0]))

typedef struct Result {
    double seconds;
    double steps;
    double cell_steps;
    double cells;
    unsigned long long digest;
} Result;

static double now_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

/* FNV-1a */
static unsigned long long fnv(unsigned long long h, const void *p, size_t bytes) {
    const unsigned char *b = (const unsigned char *)p;
    for (size_t i = 0; i < bytes; ++i) {
        h = (h ^ b[i]) * 1099511628211ull;
    }
    return h;
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    char *buf = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        const long n = ftell(f);
        if (n >= 0 && fseek(f, 0, SEEK_SET) == 0) {
            buf = (char *)malloc((size_t)n + 1);
            if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) {
                free(buf);
                buf = NULL;
            } else if (buf) {
                buf[n] = '\0';
            }
        }
    }
    fclose(f);
    return buf;
}

static int run_fdtd(const Workload *wl, const HemScene *scene, double scale, Result *r) {
    char err[512] = "";
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_GPU;
    HemSolver *sv = hem_solver_create(scene, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "%s: solver: %s\n", wl->name, err);
        return 1;
    }
    HemSolverInfo in;
    hem_solver_get_info(sv, &in);
    const size_t n = (size_t)in.nodes[0] * (size_t)in.nodes[1] * (size_t)in.nodes[2];
    const size_t plane = (size_t)in.nodes[0] * (size_t)in.nodes[1];
    float *buf = (float *)malloc(n * sizeof(float));
    long steps = (long)llround((double)wl->steps * scale);
    steps = steps < 1 ? 1 : steps;
    int rc = buf ? 0 : 1;
    /* a slice read waits for the GPU, so it brackets the timed steps */
    if (rc == 0 && (hem_solver_step(sv, 10) < 0 ||
                    hem_solver_read_slice(sv, HEM_EZ, 2, in.nodes[2] / 2, buf, plane) != 0)) {
        rc = 1;
    }
    const double t0 = now_s();
    if (rc == 0 && (hem_solver_step(sv, steps) < 0 ||
                    hem_solver_read_slice(sv, HEM_EZ, 2, in.nodes[2] / 2, buf, plane) != 0)) {
        rc = 1;
    }
    r->seconds = now_s() - t0;
    r->steps = (double)steps;
    r->cells = (double)n;
    r->cell_steps = (double)n * (double)steps;
    r->digest = 1469598103934665603ull;
    for (int c = HEM_EX; rc == 0 && c <= HEM_HZ; ++c) {
        if (hem_solver_read_field(sv, (HemComponent)c, buf, n) != 0) {
            rc = 1;
        } else {
            r->digest = fnv(r->digest, buf, n * sizeof(float));
        }
    }
    if (rc != 0) {
        fprintf(stderr, "%s: run failed: %s\n", wl->name, hem_solver_error(sv));
    }
    free(buf);
    hem_solver_destroy(sv);
    return rc;
}

/* cells of each module's region: the region of a field it provides */
static double module_cells(HemWorld *w, int module) {
    for (int f = 0; f < hem_world_field_count(w); ++f) {
        HemFieldInfo fi;
        if (hem_world_field_info(w, f, &fi) == 0 && fi.module == module && fi.provided) {
            const HemGridSpec *g = hem_world_region_grid(w, fi.region);
            return g ? (double)g->n[0] * g->n[1] * g->n[2] : 0.0;
        }
    }
    return 0.0;
}

#define MAX_MODULES 16

static int run_world(const Workload *wl, const HemScene *scene, double scale, Result *r) {
    char err[512] = "";
    if (!scene->world || !(scene->world->window > 0.0) || !(scene->world->end_time > 0.0)) {
        fprintf(stderr, "%s: the scene needs world.window and world.end_time\n", wl->name);
        return 1;
    }
    const double window = scene->world->window;
    long windows = (long)llround(scene->world->end_time / window * scale);
    windows = windows < 1 ? 1 : windows;
    HemWorld *w = hem_world_build(scene, err, sizeof err);
    if (!w) {
        fprintf(stderr, "%s: world: %s\n", wl->name, err);
        return 1;
    }
    int nm = hem_world_module_count(w);
    nm = nm > MAX_MODULES ? MAX_MODULES : nm;
    int rc = hem_world_step(w, window) == 0 ? 0 : 1; /* warm-up, not timed */
    long before[MAX_MODULES];
    HemModuleStats st;
    for (int m = 0; m < nm; ++m) {
        before[m] = hem_world_module_stats(w, m, &st) == 0 ? st.steps : 0;
    }
    const double t0 = now_s();
    for (long i = 0; rc == 0 && i < windows; ++i) {
        rc = hem_world_step(w, window) == 0 ? 0 : 1;
    }
    r->seconds = now_s() - t0;
    r->steps = 0.0;
    r->cells = 0.0;
    r->cell_steps = 0.0;
    for (int m = 0; rc == 0 && m < nm; ++m) {
        const double d =
            hem_world_module_stats(w, m, &st) == 0 ? (double)(st.steps - before[m]) : 0;
        const double c = module_cells(w, m);
        r->steps = d > r->steps ? d : r->steps;
        r->cells += c;
        r->cell_steps += c * d;
    }
    r->digest = 1469598103934665603ull;
    for (int f = 0; rc == 0 && f < hem_world_field_count(w); ++f) {
        HemFieldInfo fi;
        const float *v = hem_world_field_data(w, f);
        if (hem_world_field_info(w, f, &fi) == 0 && fi.provided && v) {
            r->digest = fnv(r->digest, v, fi.values * sizeof(float));
        }
    }
    if (rc != 0) {
        fprintf(stderr, "%s: run failed: %s\n", wl->name, hem_world_error(w));
    }
    hem_world_destroy(w);
    return rc;
}

static int cmp_double(const void *a, const void *b) {
    const double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

/* ------------------------------------------------------------------ photons */

enum { PH_RUN, PH_DFT, PH_FLUX, PH_S6, PH_S7, PH_HIST, PH_EXPORT, PH_STAGES };
static const char *const k_ph_name[PH_STAGES] = {
    "photons_run",        "photons_dft",       "photons_flux",      "photons_sample_1e6",
    "photons_sample_1e7", "photons_histogram", "photons_export_1e7"};
static const char *const k_ph_item[PH_STAGES] = {"steps",  "DFT values", "cells", "events",
                                                 "events", "events",     "events"};
#define PH_BINS        60
#define PH_FLUX_REPEAT 20 /* flux maps per timing: one is a few microseconds */

typedef struct PhotonRun {
    double seconds[PH_STAGES];
    double items[PH_STAGES];
    double cells; /* FDTD nodes, for Mcell/s of the run */
    unsigned long long digest[PH_STAGES];
} PhotonRun;

static unsigned long long fnv_file(unsigned long long h, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    static unsigned char buf[1 << 16];
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) {
        h = fnv(h, buf, got);
    }
    fclose(f);
    return h;
}

/* A scratch file for the CSV export, in the system's temporary folder. */
static void temp_path(char *out, size_t size) {
    const char *dir = getenv("TMPDIR");
    dir = dir && dir[0] ? dir : getenv("TEMP");
    dir = dir && dir[0] ? dir : getenv("TMP");
    dir = dir && dir[0] ? dir : ".";
    snprintf(out, size, "%s/hem_bench_photons_%lu.csv", dir, (unsigned long)time(NULL));
}

static int run_photons_once(const Workload *wl, HemScene *scene, long n6, long n7, PhotonRun *r) {
    char err[512] = "";
    /* the export writes the scene's photon count */
    int det = -1;
    for (int i = 0; i < scene->n_monitors; ++i) {
        if (scene->monitors[i].type == HEM_MONITOR_PHOTON_DETECTOR) {
            scene->monitors[i].photons = (double)n7;
            det = det < 0 ? i : det;
        }
    }
    if (det < 0) {
        fprintf(stderr, "%s: the scene has no photon detector\n", wl->name);
        return 1;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_GPU;
    HemSolver *sv = hem_solver_create(scene, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "%s: solver: %s\n", wl->name, err);
        return 1;
    }
    HemSolverInfo in;
    hem_solver_get_info(sv, &in);
    HemDetectorInfo di;
    memset(&di, 0, sizeof di);
    const size_t plane = (size_t)in.nodes[0] * (size_t)in.nodes[1];
    const long steps = in.steps > 10 ? in.steps : 11;
    float *slice = (float *)malloc(plane * sizeof(float));
    double *hits = (double *)malloc(2 * (size_t)n7 * sizeof(double));
    double *flux = NULL;
    int rc = slice && hits && in.n_detectors > 0 ? 0 : 1;
    memset(r, 0, sizeof *r);
    r->cells = (double)in.nodes[0] * in.nodes[1] * in.nodes[2];
    /* warm-up (shaders, first uploads), then the rest of the scene's steps, timed */
    if (rc == 0 && (hem_solver_step(sv, 10) < 0 ||
                    hem_solver_read_slice(sv, HEM_EZ, 2, in.nodes[2] / 2, slice, plane) != 0)) {
        rc = 1;
    }
    double t0 = now_s();
    if (rc == 0 && (hem_solver_step(sv, steps - 10) < 0 ||
                    hem_solver_read_slice(sv, HEM_EZ, 2, in.nodes[2] / 2, slice, plane) != 0)) {
        rc = 1;
    }
    r->seconds[PH_RUN] = now_s() - t0;
    r->items[PH_RUN] = (double)(steps - 10);
    r->digest[PH_RUN] = 1469598103934665603ull;
    float *field = (float *)malloc((size_t)r->cells * sizeof(float));
    for (int c = HEM_EX; rc == 0 && c <= HEM_HZ; ++c) {
        if (!field || hem_solver_read_field(sv, (HemComponent)c, field, (size_t)r->cells) != 0) {
            rc = 1;
        } else {
            r->digest[PH_RUN] = fnv(r->digest[PH_RUN], field, (size_t)r->cells * sizeof(float));
        }
    }
    free(field);
    size_t cells = 0;
    if (rc == 0) {
        /* the first detector read waits for the DFT readback and makes one flux map */
        t0 = now_s();
        rc = hem_solver_detector_info(sv, 0, &di) == 0 ? 0 : 1;
        r->seconds[PH_DFT] = now_s() - t0;
        cells = (size_t)di.width * (size_t)di.height;
        flux = rc == 0 ? (double *)malloc(cells * sizeof(double)) : NULL;
        rc = flux ? rc : 1;
    }
    if (rc == 0) {
        /* raw DFT values: 6 tangential components, re and im, on the (w + 1) (h + 1) nodes */
        r->items[PH_DFT] = 12.0 * (di.width + 1.0) * (di.height + 1.0);
        r->digest[PH_DFT] = fnv(1469598103934665603ull, &di.energy_per_hz, sizeof(double));
        t0 = now_s();
        for (int i = 0; i < PH_FLUX_REPEAT && rc == 0; ++i) {
            rc = hem_solver_read_detector_flux(sv, 0, flux, cells) == 0 ? 0 : 1;
        }
        r->seconds[PH_FLUX] = (now_s() - t0) / PH_FLUX_REPEAT;
        r->items[PH_FLUX] = (double)cells;
        r->digest[PH_FLUX] = fnv(1469598103934665603ull, flux, cells * sizeof(double));
    }
    const long ns[2] = {n6, n7};
    for (int k = 0; k < 2 && rc == 0; ++k) {
        t0 = now_s();
        rc = hem_solver_detector_hits(sv, 0, ns[k], di.seed, hits, 2 * (size_t)ns[k]) == 0 ? 0 : 1;
        r->seconds[PH_S6 + k] = now_s() - t0;
        r->items[PH_S6 + k] = (double)ns[k];
        r->digest[PH_S6 + k] =
            fnv(1469598103934665603ull, hits, 2 * (size_t)ns[k] * sizeof(double));
    }
    r->items[PH_HIST] = (double)n7;
#ifdef HEM_BENCH_IN_TREE
    if (rc == 0) {
        /* hits back to cell units along u, as the app and MCP do before their histogram */
        const double ou = di.origin[di.axis == 0 ? 1 : 0];
        for (long k = 0; k < n7; ++k) {
            hits[2 * k] = (hits[2 * k] - ou) / di.cell[0];
        }
        double count[PH_BINS];
        t0 = now_s();
        hem_photon_histogram(hits, n7, di.width, PH_BINS, count);
        r->seconds[PH_HIST] = now_s() - t0;
        r->digest[PH_HIST] = fnv(1469598103934665603ull, count, sizeof count);
    }
#endif
    if (rc == 0) {
        char path[4096];
        temp_path(path, sizeof path);
        t0 = now_s();
        rc = hem_solver_write_photons_csv(sv, 0, path) == 0 ? 0 : 1;
        r->seconds[PH_EXPORT] = now_s() - t0;
        r->items[PH_EXPORT] = (double)n7;
        r->digest[PH_EXPORT] = rc == 0 ? fnv_file(1469598103934665603ull, path) : 0;
        remove(path);
    }
    if (rc != 0) {
        fprintf(stderr, "%s: run failed: %s\n", wl->name, hem_solver_error(sv));
    }
    free(slice);
    free(hits);
    free(flux);
    hem_solver_destroy(sv);
    return rc;
}

static int run_photons(const Workload *wl, HemScene *scene, int repeat, double scale) {
    long n6 = (long)llround(1e6 * scale), n7 = (long)llround(1e7 * scale);
    n6 = n6 < 1 ? 1 : n6;
    n7 = n7 < 1 ? 1 : (n7 > HEM_MAX_PHOTONS ? HEM_MAX_PHOTONS : n7);
    static double t[PH_STAGES][64];
    PhotonRun r;
    for (int i = 0; i < repeat; ++i) {
        if (run_photons_once(wl, scene, n6, n7, &r) != 0) {
            return 1;
        }
        for (int s = 0; s < PH_STAGES; ++s) {
            t[s][i] = r.seconds[s];
        }
    }
    for (int s = 0; s < PH_STAGES; ++s) {
#ifndef HEM_BENCH_IN_TREE
        if (s == PH_HIST) {
            continue; /* the histogram is internal: timed in the source tree only */
        }
#endif
        qsort(t[s], (size_t)repeat, sizeof t[s][0], cmp_double);
        const double med = t[s][repeat / 2];
        if (s == PH_RUN) {
            printf("WORKLOAD %-18s %10.2f steps/s %10.1f Mcell/s  (%.2f M cells, %.0f steps, "
                   "median %.3f s, min %.3f, max %.3f)\n",
                   k_ph_name[s], med > 0.0 ? r.items[s] / med : 0.0,
                   med > 0.0 ? r.items[s] * r.cells / med * 1e-6 : 0.0, r.cells * 1e-6, r.items[s],
                   med, t[s][0], t[s][repeat - 1]);
        } else {
            printf("WORKLOAD %-18s %10.2f runs/s  %10.2f Mitem/s  (%.0f %s, median %.3f ms, "
                   "min %.3f, max %.3f)\n",
                   k_ph_name[s], med > 0.0 ? 1.0 / med : 0.0,
                   med > 0.0 ? r.items[s] / med * 1e-6 : 0.0, r.items[s], k_ph_item[s], med * 1e3,
                   t[s][0] * 1e3, t[s][repeat - 1] * 1e3);
        }
        printf("DIGEST %-18s %016llx\n", k_ph_name[s], r.digest[s]);
    }
    fflush(stdout);
    return 0;
}

static int run_workload(const Workload *wl, const char *root, int repeat, double scale) {
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", root, wl->file);
    char *json = read_file(path);
    if (!json) {
        fprintf(stderr, "%s: cannot read %s (give --root)\n", wl->name, path);
        return 1;
    }
    HemScene scene;
    char err[512] = "";
    const int parsed = hem_scene_parse_json(json, &scene, err, sizeof err);
    free(json);
    if (parsed != 0) {
        fprintf(stderr, "%s: scene: %s\n", wl->name, err);
        return 1;
    }
    if (wl->kind == KIND_PHOTONS) {
        const int rc = run_photons(wl, &scene, repeat, scale);
        hem_scene_free(&scene);
        return rc;
    }
    double sps[64] = {0}, mcs[64] = {0};
    Result r;
    memset(&r, 0, sizeof r);
    int rc = 0;
    for (int i = 0; i < repeat && rc == 0; ++i) {
        rc = wl->kind == KIND_FDTD ? run_fdtd(wl, &scene, scale, &r)
                                   : run_world(wl, &scene, scale, &r);
        if (rc == 0 && r.seconds > 0.0) {
            sps[i] = r.steps / r.seconds;
            mcs[i] = r.cell_steps / r.seconds * 1e-6;
        } else if (rc == 0) {
            sps[i] = mcs[i] = 0.0;
        }
    }
    hem_scene_free(&scene);
    if (rc != 0) {
        return 1;
    }
    qsort(sps, (size_t)repeat, sizeof sps[0], cmp_double);
    qsort(mcs, (size_t)repeat, sizeof mcs[0], cmp_double);
    printf("WORKLOAD %-13s %10.2f steps/s %10.1f Mcell/s  (%.2f M cells, %.0f steps, %.2f s)\n",
           wl->name, sps[repeat / 2], mcs[repeat / 2], r.cells * 1e-6, r.steps, r.seconds);
    printf("DIGEST %-13s %016llx\n", wl->name, r.digest);
    fflush(stdout);
    return 0;
}

int main(int argc, char **argv) {
    const char *root = getenv("HEM_BENCH_ROOT");
    root = root && root[0] ? root : HEM_BENCH_SOURCE_DIR;
    const char *s = getenv("HEM_BENCH_SCALE");
    double scale = s && atof(s) > 0.0 ? atof(s) : 1.0;
    int repeat = 3;
    int want[N_WORKLOADS] = {0};
    int any = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--root") == 0 && i + 1 < argc) {
            root = argv[++i];
        } else if (strcmp(argv[i], "--repeat") == 0 && i + 1 < argc) {
            repeat = atoi(argv[++i]);
            repeat = repeat < 1 ? 1 : repeat > 64 ? 64 : repeat;
        } else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            scale = atof(argv[++i]);
            if (!(scale > 0.0)) {
                fprintf(stderr, "bench_workloads: --scale must be positive\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--list") == 0) {
            for (int k = 0; k < N_WORKLOADS; ++k) {
                printf("%-13s %s (%s)\n", k_workloads[k].name, k_workloads[k].what,
                       k_workloads[k].file);
            }
            return 0;
        } else {
            int found = 0;
            for (int k = 0; k < N_WORKLOADS; ++k) {
                if (strcmp(argv[i], k_workloads[k].name) == 0) {
                    want[k] = found = any = 1;
                }
            }
            if (!found) {
                fprintf(stderr,
                        "usage: bench_workloads [--root DIR] [--repeat N] [--scale S] [--list] "
                        "[name ...]\nunknown argument or workload '%s' (--list names them)\n",
                        argv[i]);
                return 2;
            }
        }
    }
    printf("hem %s, %d run(s) per workload, scale %g\n", hem_version_string(), repeat, scale);
    int fails = 0;
    for (int k = 0; k < N_WORKLOADS; ++k) {
        if (!any || want[k]) {
            fails += run_workload(&k_workloads[k], root, repeat, scale);
        }
    }
    return fails ? 1 : 0;
}
