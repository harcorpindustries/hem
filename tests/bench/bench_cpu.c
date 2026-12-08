/*
 * CPU solver timings (not a pass/fail test): a vacuum box, a CPML dipole, a plasma and a
 * far-field evaluation, all on the CPU reference solver through the public API only (so the
 * same file also builds against older releases for a baseline). HEM_THREADS sets the thread
 * count of releases that have threads.
 *
 * usage: bench_cpu [scale]   (scale < 1 shrinks the grids, e.g. 0.5 for a quick run)
 */
#include <hem/hem.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

static HemSolver *make(const char *json, HemScene *scene) {
    char err[512];
    if (hem_scene_parse_json(json, scene, err, sizeof err) != 0) {
        fprintf(stderr, "bench: scene: %s\n", err);
        return NULL;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_CPU;
    HemSolver *sv = hem_solver_create(scene, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "bench: solver: %s\n", err);
        hem_scene_free(scene);
    }
    return sv;
}

/* Time `steps` steps; prints Mcell/s (nodes x steps per second). */
static int bench_fields(const char *name, const char *json, long steps) {
    HemScene scene;
    HemSolver *sv = make(json, &scene);
    if (!sv) {
        return 1;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    const double nodes = (double)info.nodes[0] * info.nodes[1] * info.nodes[2];
    hem_solver_step(sv, 2); /* warm up */
    const double t0 = now();
    hem_solver_step(sv, steps);
    const double t = now() - t0;
    printf("%-14s %4dx%4dx%4d  %5ld steps  %8.3f s  %8.1f Mcell/s\n", name, info.nodes[0],
           info.nodes[1], info.nodes[2], steps, t, nodes * (double)steps / t * 1e-6);
    hem_solver_destroy(sv);
    hem_scene_free(&scene);
    return 0;
}

static int bench_plasma(const char *json, long steps) {
    HemScene scene;
    HemSolver *sv = make(json, &scene);
    if (!sv) {
        return 1;
    }
    HemParticleStats st;
    hem_solver_particle_stats(sv, &st);
    const long count = st.count;
    hem_solver_step(sv, 2);
    const double t0 = now();
    hem_solver_step(sv, steps);
    const double t = now() - t0;
    printf("%-14s %8ld particles  %5ld steps  %8.3f s  %8.2f M pushes/s\n", "plasma", count, steps,
           t, (double)count * (double)steps / t * 1e-6);
    hem_solver_destroy(sv);
    hem_scene_free(&scene);
    return 0;
}

static int bench_far_field(const char *json) {
    HemScene scene;
    HemSolver *sv = make(json, &scene);
    if (!sv) {
        return 1;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    hem_solver_step(sv, info.steps);
    int dirs = 0, bad = 0;
    double sum = 0.0;
    const double t0 = now();
    for (int f = 0; f < info.far_field_nfreq; ++f) {
        for (int it = 0; it <= 90; ++it) {
            for (int ip = 0; ip < 72; ++ip) {
                double out[3];
                const double th = it * 2.0 * 3.14159265358979 / 180.0;
                const double ph = ip * 5.0 * 3.14159265358979 / 180.0;
                if (hem_solver_rcs(sv, f, th, ph, out) == 0) {
                    sum += out[0];
                } else {
                    bad++;
                }
                dirs++;
            }
        }
    }
    const double t = now() - t0;
    printf("%-14s %8d directions  %8.3f s  %8.1f directions/s  (sum %.6e, %d refused)\n",
           "far field", dirs, t, (double)dirs / t, sum, bad);
    hem_solver_destroy(sv);
    hem_scene_free(&scene);
    return 0;
}

int main(int argc, char **argv) {
    double scale = argc > 1 ? atof(argv[1]) : 1.0;
    if (!(scale > 0.0)) {
        scale = 1.0;
    }
    const char *thr = getenv("HEM_THREADS");
    printf("HEM %s  CPU benchmarks  (HEM_THREADS=%s, scale %.2f)\n", hem_version_string(),
           thr && thr[0] ? thr : "unset", scale);
    const int n = (int)lround(100.0 * scale);
    const double len = 0.001 * n; /* 1 mm cells */
    char json[2048];
    int rc = 0;

    snprintf(json, sizeof json,
             "{\"schema_version\":1,\"name\":\"vacuum\",\"domain\":{\"min\":[0,0,0],\"max\":[%g,%g,"
             "%g],\"cell\":0.001},\"time\":{\"steps\":40},\"boundaries\":\"pec\","
             "\"sources\":[{\"name\":\"d\",\"component\":\"Ez\",\"position\":[%g,%g,%g],"
             "\"waveform\":{\"type\":\"gaussian\",\"f_max\":10e9}}]}",
             len, len, len, 0.5 * len, 0.5 * len, 0.5 * len);
    rc |= bench_fields("vacuum box", json, 30);

    snprintf(json, sizeof json,
             "{\"schema_version\":1,\"name\":\"dipole\",\"domain\":{\"min\":[0,0,0],\"max\":[%g,%g,"
             "%g],\"cell\":0.001},\"time\":{\"steps\":40},\"boundaries\":\"cpml\","
             "\"pml\":{\"cells\":10},\"sources\":[{\"name\":\"d\",\"component\":\"Ez\","
             "\"position\":[%g,%g,%g],\"waveform\":{\"type\":\"gaussian\",\"f_max\":10e9}}]}",
             len, len, len, 0.5 * len, 0.5 * len, 0.5 * len);
    rc |= bench_fields("CPML dipole", json, 30);

    /* about 1e5 electrons (1e5 * scale^3) in a 30 mm box inside a 40 mm PEC domain */
    snprintf(json, sizeof json,
             "{\"schema_version\":1,\"name\":\"plasma\",\"domain\":{\"min\":[-0.02,-0.02,-0.02],"
             "\"max\":[0.02,0.02,0.02],\"cell\":0.001},\"time\":{\"steps\":40},"
             "\"boundaries\":\"pec\",\"species\":[{\"name\":\"e\",\"preset\":\"electron\","
             "\"weight\":1000}],\"particle_sources\":[{\"name\":\"p\",\"type\":\"plasma\","
             "\"species\":\"e\",\"box\":{\"min\":[-0.015,-0.015,-0.015],"
             "\"max\":[0.015,0.015,0.015]},\"density\":%g,\"temperature_ev\":1}],"
             "\"particles\":{\"max\":2000000,\"seed\":1}}",
             1e5 * scale * scale * scale * 1000.0 / 2.7e-5);
    rc |= bench_plasma(json, 30);

    snprintf(json, sizeof json,
             "{\"schema_version\":1,\"name\":\"ff\",\"domain\":{\"min\":[-0.02,-0.02,-0.02],"
             "\"max\":[0.02,0.02,0.02],\"cell\":0.001},\"time\":{\"steps\":320},"
             "\"boundaries\":\"cpml\",\"pml\":{\"cells\":8},"
             "\"materials\":[{\"name\":\"c\",\"eps_r\":4}],\"objects\":[{\"name\":\"s\","
             "\"type\":\"sphere\",\"material\":\"c\",\"center\":[0,0,0],\"radius\":0.006}],"
             "\"plane_wave\":{\"direction\":\"+x\",\"polarization\":\"z\",\"box\":{\"min\":"
             "[-0.012,-0.012,-0.012],\"max\":[0.012,0.012,0.012]},\"waveform\":{\"type\":"
             "\"modulated_gaussian\",\"f0\":6e9,\"bandwidth\":6e9}},\"far_field\":{\"box\":"
             "{\"min\":[-0.016,-0.016,-0.016],\"max\":[0.016,0.016,0.016]},\"frequencies\":"
             "[6e9,8e9]}}");
    rc |= bench_far_field(json);
    return rc;
}
