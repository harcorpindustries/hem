/*
 * E^2 time sums (hem_solver_accumulate_e2 / hem_solver_read_e2), shared by the CPU test
 * (tests/unit/test_e2_sums.c) and the GPU test (tests/gpu/test_reduce.c): a dielectric cube
 * lit by a continuous-wave dipole, summed over a window, against the sum of the fields read
 * back after every step.
 */
#ifndef HEM_TEST_E2_CASES_H
#define HEM_TEST_E2_CASES_H

#include "hem_test.h"

#include "hem/hem.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *k_e2_scene =
    "{\"schema_version\":1,\"domain\":{\"min\":-0.012,\"max\":0.012,\"cell\":0.001},"
    "\"time\":{\"steps\":200},\"boundaries\":\"cpml\",\"pml\":{\"cells\":6},"
    "\"materials\":[{\"name\":\"lossy\",\"eps_r\":4,\"sigma\":0.05}],"
    "\"objects\":[{\"name\":\"cube\",\"type\":\"box\",\"material\":\"lossy\","
    "\"min\":[0.002,-0.004,-0.004],\"max\":[0.008,0.004,0.004]}],"
    "\"sources\":[{\"name\":\"d\",\"type\":\"current\",\"component\":\"Ez\","
    "\"position\":[0,0,0.0005],\"waveform\":{\"type\":\"sine\",\"f0\":1e10,\"amplitude\":0.001}}]}";

typedef struct E2Result {
    long summed;     /* steps hem_solver_read_e2 reported */
    long after_stop; /* the same after stopping and stepping on */
    double rel_err;  /* largest |sum - reference| over the largest reference sum */
    double kept_err; /* the same, after stopping: the sums must not move */
    double total;    /* sum over every node and component */
    int ok;          /* the solver ran on the backend asked for */
} E2Result;

/* Settle `settle` steps, sum `window` steps, then stop and step 5 more. */
static inline E2Result e2_case(HemBackend backend, long settle, long window) {
    E2Result r;
    memset(&r, 0, sizeof r);
    char err[512] = "";
    HemScene s;
    if (hem_scene_parse_json(k_e2_scene, &s, err, sizeof err) != 0) {
        fprintf(stderr, "parse: %s\n", err);
        return r;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = backend;
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "solver: %s\n", err);
        hem_scene_free(&s);
        return r;
    }
    HemSolverInfo in;
    hem_solver_get_info(sv, &in);
    const size_t nn = (size_t)in.nodes[0] * in.nodes[1] * in.nodes[2];
    double *ref = (double *)calloc(3 * nn, sizeof(double));
    double *got = (double *)calloc(3 * nn, sizeof(double));
    float *buf = (float *)malloc(nn * sizeof(float));
    r.ok = in.backend == backend && ref && got && buf;
    if (r.ok && hem_solver_step(sv, settle) != settle) {
        r.ok = 0;
    }
    if (r.ok && hem_solver_accumulate_e2(sv, 1) != 0) {
        r.ok = 0;
    }
    for (long it = 0; r.ok && it < window; ++it) {
        if (hem_solver_step(sv, 1) < 0) {
            r.ok = 0;
            break;
        }
        for (int c = 0; c < 3; ++c) {
            if (hem_solver_read_field(sv, (HemComponent)(HEM_EX + c), buf, nn) != 0) {
                r.ok = 0;
                break;
            }
            for (size_t q = 0; q < nn; ++q) {
                ref[(size_t)c * nn + q] += (double)buf[q] * buf[q];
            }
        }
    }
    if (r.ok) {
        r.summed = hem_solver_read_e2(sv, got, 3 * nn);
        double big = 0.0, worst = 0.0;
        for (size_t q = 0; q < 3 * nn; ++q) {
            big = fmax(big, ref[q]);
            worst = fmax(worst, fabs(got[q] - ref[q]));
            r.total += got[q];
        }
        r.rel_err = big > 0.0 ? worst / big : 1.0;
        /* stopped: the sums stay as they are */
        r.ok = hem_solver_accumulate_e2(sv, 0) == 0 && hem_solver_step(sv, 5) >= 0;
        r.after_stop = hem_solver_read_e2(sv, ref, 3 * nn);
        for (size_t q = 0; q < 3 * nn; ++q) {
            r.kept_err = fmax(r.kept_err, fabs(ref[q] - got[q]) / (big > 0.0 ? big : 1.0));
        }
    }
    free(ref);
    free(got);
    free(buf);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return r;
}

/* The checks every backend must pass. */
static inline E2Result e2_check(HemBackend backend) {
    const E2Result r = e2_case(backend, 60, 40);
    CHECK(r.ok);
    CHECK(r.summed == 40);
    CHECK(r.after_stop == 40);
    CHECK(r.total > 0.0);
    /* the same float fields: on the host the sums are in double; on a GPU in float with Kahan
     * compensation, within the plain float bound of 40 terms, 40 * 2^-24 = 2.4e-6, regardless */
    CHECK(r.rel_err < (backend == HEM_BACKEND_GPU ? 2.4e-6 : 1e-12));
    CHECK(r.kept_err == 0.0);
    printf("  E^2 sums (backend %d): 40 steps, largest error %.2e of the largest sum\n",
           (int)backend, r.rel_err);
    return r;
}

#endif
