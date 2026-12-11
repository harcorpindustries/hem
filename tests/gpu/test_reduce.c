/*
 * Energies summed on the GPU (shaders/reduce.wgsl) against host references:
 *   1. kinetic energy of a loaded plasma: GPU solver vs the CPU reference solver (same load)
 *   2. after a run: GPU kinetic energy vs the sum over every particle read back, and GPU field
 *      energy vs the sum over every field value read back (vacuum: eps0 E^2 + mu0 H^2)
 *   3. after the same run on both backends: kinetic and field energy agree
 *   4. E^2 time sums kept on the GPU: against the fields read back after every step, and
 *      against the CPU's sums
 */
#include "e2_cases.h"
#include "hem/hem.h"
#include "hem_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A periodic 10 mm vacuum box with a hot drifting electron plasma: the drift and the thermal
 * noise make fields from step one. */
static const char *k_scene =
    "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},"
    "\"time\":{\"steps\":1000},\"boundaries\":\"periodic\","
    "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1.25e5}],"
    "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\","
    "\"box\":{\"min\":0,\"max\":0.01},\"density\":2e15,"
    "\"temperature_ev\":500,\"drift\":[2e6,0,0]}],\"particles\":{\"seed\":11}}";

static HemSolver *open_on(HemScene *s, HemBackend backend) {
    char err[512] = "";
    if (hem_scene_parse_json(k_scene, s, err, sizeof err) != 0) {
        fprintf(stderr, "parse: %s\n", err);
        return NULL;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = backend;
    HemSolver *sv = hem_solver_create(s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "solver: %s\n", err);
        hem_scene_free(s);
        return NULL;
    }
    HemSolverInfo in;
    hem_solver_get_info(sv, &in);
    if (in.backend != backend) {
        fprintf(stderr, "solver: wanted backend %d, got %d\n", (int)backend, (int)in.backend);
        hem_solver_destroy(sv);
        hem_scene_free(s);
        return NULL;
    }
    return sv;
}

static double rel(double a, double b) {
    const double m = fmax(fabs(a), fabs(b));
    return m > 0.0 ? fabs(a - b) / m : 0.0;
}

/* Kinetic energy from every particle read back, in double precision. */
static double host_kinetic(HemSolver *sv, HemScene *s, long count) {
    float *mom = (float *)malloc((size_t)(count > 0 ? count : 1) * 3 * sizeof(float));
    int *sp = (int *)malloc((size_t)(count > 0 ? count : 1) * sizeof(int));
    double sum = -1.0;
    const HemParticles *pp = hem_scene_particles(s);
    if (mom && sp && pp) {
        const long n = hem_solver_read_particles(sv, NULL, mom, sp, count);
        sum = 0.0;
        for (long i = 0; i < n; ++i) {
            const HemSpecies *e = &pp->species[sp[i]];
            const double c2 = HEM_C0 * HEM_C0;
            const double u2 =
                ((double)mom[3 * i] * mom[3 * i] + (double)mom[3 * i + 1] * mom[3 * i + 1] +
                 (double)mom[3 * i + 2] * mom[3 * i + 2]) /
                c2;
            sum += e->weight * e->mass * c2 * (u2 / (sqrt(1.0 + u2) + 1.0));
        }
    }
    free(mom);
    free(sp);
    return sum;
}

/* Field energy from every field value read back: vacuum everywhere (periodic box). */
static double host_field(HemSolver *sv) {
    HemSolverInfo in;
    hem_solver_get_info(sv, &in);
    const size_t n = (size_t)in.nodes[0] * (size_t)in.nodes[1] * (size_t)in.nodes[2];
    float *f = (float *)malloc(n * sizeof(float));
    if (!f) {
        return -1.0;
    }
    double we = 0.0, wh = 0.0;
    for (int c = 0; c < 6; ++c) {
        if (hem_solver_read_field(sv, (HemComponent)c, f, n) != 0) {
            free(f);
            return -1.0;
        }
        for (size_t i = 0; i < n; ++i) {
            if (c < 3) {
                we += (double)f[i] * f[i];
            } else {
                wh += (double)f[i] * f[i];
            }
        }
    }
    free(f);
    const double dv = in.cell[0] * in.cell[1] * in.cell[2];
    return 0.5 * (HEM_EPS0 * we + HEM_MU0 * wh) * dv;
}

static void test_energies(void) {
    HemScene sg, sc;
    HemSolver *gpu = open_on(&sg, HEM_BACKEND_GPU);
    HemSolver *cpu = open_on(&sc, HEM_BACKEND_CPU);
    CHECK(gpu != NULL);
    CHECK(cpu != NULL);
    if (!gpu || !cpu) {
        if (gpu) {
            hem_solver_destroy(gpu);
            hem_scene_free(&sg);
        }
        if (cpu) {
            hem_solver_destroy(cpu);
            hem_scene_free(&sc);
        }
        return;
    }
    HemParticleStats a, b;
    CHECK(hem_solver_particle_stats(gpu, &a) == 0);
    CHECK(hem_solver_particle_stats(cpu, &b) == 0);
    printf("  loaded: %ld particles, kinetic gpu %.9e J, cpu %.9e J (rel %.2e)\n", a.count,
           a.kinetic_energy, b.kinetic_energy, rel(a.kinetic_energy, b.kinetic_energy));
    CHECK(a.count == b.count && a.count > 1000);
    CHECK(a.kinetic_energy > 0.0);
    CHECK(rel(a.kinetic_energy, b.kinetic_energy) < 1e-4);

    const long steps = 60;
    CHECK(hem_solver_step(gpu, steps) == steps);
    CHECK(hem_solver_step(cpu, steps) == steps);
    CHECK(hem_solver_particle_stats(gpu, &a) == 0);
    CHECK(hem_solver_particle_stats(cpu, &b) == 0);
    const double hk = host_kinetic(gpu, &sg, a.count);
    const double hf = host_field(gpu);
    printf("  after %ld steps: gpu kinetic %.9e J vs read back %.9e J (rel %.2e)\n", steps,
           a.kinetic_energy, hk, rel(a.kinetic_energy, hk));
    printf("  gpu field %.9e J vs read back %.9e J (rel %.2e)\n", a.field_energy, hf,
           rel(a.field_energy, hf));
    printf("  gpu vs cpu: kinetic rel %.2e, field rel %.2e (cpu field %.9e J)\n",
           rel(a.kinetic_energy, b.kinetic_energy), rel(a.field_energy, b.field_energy),
           b.field_energy);
    CHECK(a.field_energy > 0.0);
    CHECK(rel(a.kinetic_energy, hk) < 1e-4);
    CHECK(rel(a.field_energy, hf) < 1e-4);
    CHECK(rel(a.kinetic_energy, b.kinetic_energy) < 1e-3);
    CHECK(rel(a.field_energy, b.field_energy) < 5e-2);
    hem_solver_destroy(gpu);
    hem_solver_destroy(cpu);
    hem_scene_free(&sg);
    hem_scene_free(&sc);
}

static void test_e2_sums(void) {
    const E2Result g = e2_check(HEM_BACKEND_GPU);
    const E2Result c = e2_case(HEM_BACKEND_CPU, 60, 40);
    CHECK(c.ok);
    CHECK(rel(g.total, c.total) < 1e-3); /* two backends, float fields */
}

int main(void) {
    RUN_TEST(test_energies);
    RUN_TEST(test_e2_sums);
    return TEST_EXIT();
}
