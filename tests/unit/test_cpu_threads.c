/*
 * The CPU solver on several threads: fields are bit-for-bit the same as on one thread (every
 * cell is computed with the same arithmetic), particles agree to rounding (the current
 * deposit is summed in another order), and far-field values do not change.
 */
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* setenv */
#endif

#include "hem_test.h"

#include <hem/hem.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

static void set_threads(const char *v) {
#if defined(_WIN32)
    _putenv_s("HEM_THREADS", v);
#else
    setenv("HEM_THREADS", v, 1);
#endif
}

typedef struct Run {
    float *f[6];
    size_t n;
    HemParticleStats ps;
    int has_particles;
    double rcs[3];
    int has_rcs;
} Run;

static void run_free(Run *r) {
    for (int c = 0; c < 6; ++c) {
        free(r->f[c]);
    }
    memset(r, 0, sizeof *r);
}

static int run(const char *json, const char *threads, long steps, Run *r) {
    memset(r, 0, sizeof *r);
    set_threads(threads);
    HemScene scene;
    char err[512];
    if (hem_scene_parse_json(json, &scene, err, sizeof err) != 0) {
        fprintf(stderr, "scene: %s\n", err);
        return -1;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_CPU;
    HemSolver *sv = hem_solver_create(&scene, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "solver: %s\n", err);
        hem_scene_free(&scene);
        return -1;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    hem_solver_step(sv, steps);
    r->n = (size_t)info.nodes[0] * (size_t)info.nodes[1] * (size_t)info.nodes[2];
    for (int c = 0; c < 6; ++c) {
        r->f[c] = (float *)malloc(r->n * sizeof(float));
        if (r->f[c]) {
            hem_solver_read_field(sv, (HemComponent)c, r->f[c], r->n);
        }
    }
    r->has_particles = hem_solver_particle_stats(sv, &r->ps) == 0;
    if (info.far_field) {
        r->has_rcs = hem_solver_rcs(sv, 0, 1.0, 0.5, r->rcs) == 0;
    }
    hem_solver_destroy(sv);
    hem_scene_free(&scene);
    return 0;
}

static int same_fields(const Run *a, const Run *b) {
    if (a->n != b->n) {
        return 0;
    }
    for (int c = 0; c < 6; ++c) {
        if (!a->f[c] || !b->f[c] || memcmp(a->f[c], b->f[c], a->n * sizeof(float)) != 0) {
            return 0;
        }
    }
    return 1;
}

static double max_abs(const Run *r) {
    double m = 0.0;
    for (int c = 0; c < 3; ++c) {
        for (size_t i = 0; r->f[c] && i < r->n; ++i) {
            m = fmax(m, fabs((double)r->f[c][i]));
        }
    }
    return m;
}

static double max_diff(const Run *a, const Run *b) {
    double m = 0.0;
    for (int c = 0; c < 3; ++c) {
        for (size_t i = 0; a->f[c] && b->f[c] && i < a->n; ++i) {
            m = fmax(m, fabs((double)a->f[c][i] - (double)b->f[c][i]));
        }
    }
    return m;
}

/* CPML on every face, a lossy sphere, a dipole and a DFT monitor */
static void test_cpml_fields(void) {
    const char *json =
        "{\"schema_version\":1,\"domain\":{\"min\":[0,0,0],\"max\":[0.026,0.022,0.024],"
        "\"cell\":0.001},\"time\":{\"steps\":60},\"boundaries\":\"cpml\",\"pml\":{\"cells\":6},"
        "\"materials\":[{\"name\":\"d\",\"eps_r\":4,\"sigma\":0.02}],\"objects\":[{\"name\":\"s\","
        "\"type\":\"sphere\",\"material\":\"d\",\"center\":[0.016,0.011,0.012],\"radius\":0.004}],"
        "\"sources\":[{\"name\":\"j\",\"component\":\"Ez\",\"position\":[0.008,0.011,0.012],"
        "\"waveform\":{\"type\":\"gaussian\",\"f_max\":20e9}}],"
        "\"monitors\":[{\"name\":\"m\",\"type\":\"dft_plane\",\"normal\":\"z\",\"position\":0.012,"
        "\"frequencies\":[10e9]}]}";
    Run a, b;
    CHECK(run(json, "1", 50, &a) == 0);
    CHECK(run(json, "4", 50, &b) == 0);
    CHECK(max_abs(&a) > 0.0);
    CHECK(same_fields(&a, &b));
    run_free(&a);
    run_free(&b);
}

/* periodic y, PEC z, CPML x: the wrap-around offsets and the periodic copy */
static void test_periodic_fields(void) {
    const char *json =
        "{\"schema_version\":1,\"domain\":{\"min\":[0,0,0],\"max\":[0.03,0.02,0.02],"
        "\"cell\":0.001},\"time\":{\"steps\":60},\"boundaries\":{\"x-\":\"cpml\",\"x+\":\"cpml\","
        "\"y-\":\"periodic\",\"y+\":\"periodic\",\"z-\":\"pec\",\"z+\":\"pec\"},"
        "\"pml\":{\"cells\":5},\"sources\":[{\"name\":\"j\",\"component\":\"Ey\","
        "\"position\":[0.01,0.003,0.01],\"waveform\":{\"type\":\"gaussian\",\"f_max\":20e9}}]}";
    Run a, b;
    CHECK(run(json, "1", 50, &a) == 0);
    CHECK(run(json, "3", 50, &b) == 0);
    CHECK(max_abs(&a) > 0.0);
    CHECK(same_fields(&a, &b));
    run_free(&a);
    run_free(&b);
}

/* a plane wave (TFSF) and a far-field box: fields and RCS */
static void test_plane_wave(void) {
    Run a, b;
    const char *scene =
        "{\"schema_version\":1,\"domain\":{\"min\":[-0.012,-0.012,-0.012],"
        "\"max\":[0.012,0.012,0.012],\"cell\":0.001},\"time\":{\"steps\":260},"
        "\"boundaries\":\"cpml\",\"pml\":{\"cells\":6},\"materials\":[{\"name\":\"c\","
        "\"eps_r\":4}],\"objects\":[{\"name\":\"s\",\"type\":\"sphere\",\"material\":\"c\","
        "\"center\":[0,0,0],\"radius\":0.004}],\"plane_wave\":{\"direction\":\"+x\","
        "\"polarization\":\"z\",\"box\":{\"min\":[-0.007,-0.007,-0.007],"
        "\"max\":[0.007,0.007,0.007]},\"waveform\":{\"type\":\"modulated_gaussian\","
        "\"f0\":10e9,\"bandwidth\":10e9}},\"far_field\":{\"box\":{\"min\":[-0.009,-0.009,"
        "-0.009],\"max\":[0.009,0.009,0.009]},\"frequencies\":[10e9]}}";
    CHECK(run(scene, "1", 260, &a) == 0);
    CHECK(run(scene, "4", 260, &b) == 0);
    CHECK(max_abs(&a) > 0.0);
    CHECK(same_fields(&a, &b));
    CHECK(a.has_rcs && b.has_rcs);
    CHECK(a.rcs[0] == b.rcs[0]);
    run_free(&a);
    run_free(&b);
}

/* a thermal plasma: the push runs in parallel and the deposit is summed in another order */
static void test_plasma(void) {
    const char *json =
        "{\"schema_version\":1,\"domain\":{\"min\":[-0.01,-0.01,-0.01],\"max\":[0.01,0.01,0.01],"
        "\"cell\":0.001},\"time\":{\"steps\":40},\"boundaries\":\"pec\","
        "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1e5}],"
        "\"particle_sources\":[{\"name\":\"p\",\"type\":\"plasma\",\"species\":\"e\","
        "\"box\":{\"min\":[-0.008,-0.008,-0.008],\"max\":[0.008,0.008,0.008]},"
        "\"density\":5e14,\"temperature_ev\":100}],\"particles\":{\"max\":100000,\"seed\":3}}";
    Run a, b;
    CHECK(run(json, "1", 30, &a) == 0);
    CHECK(run(json, "4", 30, &b) == 0);
    CHECK(a.has_particles && b.has_particles);
    CHECK(a.ps.count > 1000);
    CHECK(labs(a.ps.count - b.ps.count) <= 2);
    CHECK(a.ps.removed + a.ps.count == b.ps.removed + b.ps.count);
    CHECK_NEAR(b.ps.kinetic_energy / a.ps.kinetic_energy, 1.0, 1e-4);
    const double peak = max_abs(&a);
    CHECK(peak > 0.0);
    CHECK(max_diff(&a, &b) <= 1e-3 * peak);
    run_free(&a);
    run_free(&b);
}

int main(void) {
    RUN_TEST(test_cpml_fields);
    RUN_TEST(test_periodic_fields);
    RUN_TEST(test_plane_wave);
    RUN_TEST(test_plasma);
    return TEST_EXIT();
}
