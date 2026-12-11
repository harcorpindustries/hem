/*
 * Heat from particles that go into metal (hem_solver_read_wall_heat), shared by the CPU test
 * (tests/unit/test_pic.c) and the GPU test (tests/gpu/test_pic_backends.c): 2 keV electrons
 * fired at a metal anode and at a PEC wall of the domain. Every joule of kinetic energy they
 * carry in must come back as wall heat, at the nodes of the surfaces they hit.
 */
#ifndef HEM_TEST_WALL_HEAT_CASES_H
#define HEM_TEST_WALL_HEAT_CASES_H

#include "hem_test.h"

#include "hem/hem.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* PEC walls on z; the anode plate stands at z = 16 mm (its lower face). Few, light
 * macro-particles: the fields they make change their energy by far less than 1e-6. */
static const char *k_wall_heat_scene =
    "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.02,\"cell\":0.001},"
    "\"time\":{\"steps\":400},\"boundaries\":{\"x-\":\"periodic\",\"x+\":\"periodic\","
    "\"y-\":\"periodic\",\"y+\":\"periodic\",\"z-\":\"pec\",\"z+\":\"pec\"},"
    "\"objects\":[{\"name\":\"anode\",\"type\":\"box\",\"material\":\"pec\","
    "\"min\":[0.004,0.004,0.016],\"max\":[0.016,0.016,0.018]}],"
    "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":10}],"
    "\"particles\":{\"max\":1000,\"seed\":5}}";

typedef struct WallHeatResult {
    int ok;
    double want;      /* J: the kinetic energy fired */
    double got;       /* J: wall heat summed over the nodes */
    double off_plane; /* J: wall heat away from the two surfaces hit */
    double after;     /* J: the sum after a reset */
    long left;        /* particles still flying */
} WallHeatResult;

static inline WallHeatResult wall_heat_case(HemBackend backend) {
    WallHeatResult r;
    memset(&r, 0, sizeof r);
    char err[512] = "";
    HemScene s;
    if (hem_scene_parse_json(k_wall_heat_scene, &s, err, sizeof err) != 0) {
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
    double *heat = (double *)calloc(nn, sizeof(double));
    r.ok = in.backend == backend && heat != NULL;
    /* 2 keV electrons: 40 up into the anode, 40 down into the z = 0 wall */
    const double c = HEM_C0, me = 9.1093837015e-31, ek = 2000.0 * HEM_QE;
    const double gam = 1.0 + ek / (me * c * c), u = c * sqrt(gam * gam - 1.0);
    for (int i = 0; r.ok && i < 80; ++i) {
        const double pos[3] = {0.006 + 0.0001 * (i % 40), 0.007 + 0.00005 * (i % 40), 0.01};
        const double mom[3] = {0.0, 0.0, i < 40 ? u : -u};
        r.ok = hem_solver_add_particles(sv, 0, pos, mom, 1) == 1;
    }
    r.want = 80.0 * 10.0 * ek;
    if (r.ok && hem_solver_step(sv, 300) < 0) {
        r.ok = 0;
    }
    HemParticleStats st;
    if (r.ok && hem_solver_particle_stats(sv, &st) == 0) {
        r.left = st.count;
    }
    if (r.ok && hem_solver_read_wall_heat(sv, heat, nn, 1) != 0) {
        r.ok = 0;
    }
    for (size_t q = 0; r.ok && q < nn; ++q) {
        const size_t k = q / ((size_t)in.nodes[0] * in.nodes[1]);
        r.got += heat[q];
        if (k != 0 && k != 16) {
            r.off_plane += heat[q]; /* only the wall (node plane 0) and the anode (16) */
        }
    }
    if (r.ok && hem_solver_read_wall_heat(sv, heat, nn, 0) == 0) {
        for (size_t q = 0; q < nn; ++q) {
            r.after += heat[q];
        }
    }
    printf("  wall heat (backend %d): %.6e J fired, %.6e J into metal (%.2e), %.2e J off the "
           "surfaces, %ld still flying\n",
           (int)backend, r.want, r.got, r.got / r.want - 1.0, r.off_plane, r.left);
    free(heat);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return r;
}

static inline void wall_heat_check(HemBackend backend) {
    const WallHeatResult r = wall_heat_case(backend);
    CHECK(r.ok);
    CHECK(r.left == 0);
    /* every joule: in double on the CPU; float sums of 80 terms on a GPU */
    CHECK(fabs(r.got / r.want - 1.0) < (backend == HEM_BACKEND_GPU ? 1e-5 : 1e-6));
    CHECK(r.off_plane == 0.0);
    CHECK(r.after == 0.0);
}

#endif
