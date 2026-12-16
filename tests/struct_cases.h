/*
 * Structures cases shared by the CPU tests (tests/unit/test_struct_wave.c) and the GPU tests
 * (tests/gpu/test_gpu_struct.c): scenes run through the world engine, and the references they
 * are checked against. Each case takes the device ("cpu" or "gpu").
 */
#ifndef HEM_TEST_STRUCT_CASES_H
#define HEM_TEST_STRUCT_CASES_H

#include "hem_test.h"
#include "struct_lamb.h"

#include "hem/hem.h"
#include "hem/world.h"
#include "struct/struct.h"
#include "world/modules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SM_PI 3.14159265358979323846

static inline HemWorld *sm_build(const char *json, char *err, size_t n) {
    HemScene s;
    if (hem_scene_parse_json(json, &s, err, n) != 0) {
        return NULL;
    }
    HemWorld *w = hem_world_from_scene(&s, err, n);
    hem_scene_free(&s);
    return w;
}

static inline HemWorld *sm_must_build(const char *json) {
    char err[1024] = "";
    HemWorld *w = sm_build(json, err, sizeof err);
    if (!w) {
        printf("  world refused: %s\n", err);
    }
    CHECK(w != NULL);
    return w;
}

/* The structures module named `name` (its state). */
static inline void *sm_state(HemWorld *w, const char *name) {
    char f[96];
    snprintf(f, sizeof f, "%s.u", name);
    const int fi = hem_world_find_field(w, f);
    HemFieldInfo info;
    if (fi < 0 || hem_world_field_info(w, fi, &info) != 0) {
        return NULL;
    }
    return hem_world_module_state(w, info.module);
}

static inline int sm_run(HemWorld *w, double t, double window) {
    while (hem_world_time(w) < t * (1.0 - 1e-12)) {
        const double left = t - hem_world_time(w);
        if (hem_world_step(w, left < window ? left : window) != 0) {
            printf("  step failed: %s\n", hem_world_error(w));
            return -1;
        }
    }
    return 0;
}

/* Component c (0..5: velocity, displacement) of a probe's series (caller frees). */
static inline double *sm_series(HemWorld *w, const char *module, const char *probe, int c,
                                size_t *n, double *dt) {
    void *st = sm_state(w, module);
    const double *s =
        st ? sm_module_probe_series(st, sm_module_probe_find(st, probe), n, dt) : NULL;
    if (!s || *n == 0) {
        *n = 0;
        return NULL;
    }
    double *x = (double *)malloc(*n * sizeof(double));
    for (size_t i = 0; x && i < *n; ++i) {
        x[i] = s[6 * i + (size_t)c];
    }
    return x;
}

/* ------------------------------------------------------------------ Lamb's problem
 * A vertical point force on the free surface of a Poisson solid (lambda = mu), a quarter of the
 * half-space with symmetry planes through the source, CPML on the far sides and below. The
 * surface's vertical displacement at two distances is compared with the wavenumber-integral
 * solution (struct_lamb.h) for the same force history. */

#define LAMB_CS  1000.0
#define LAMB_RHO 2000.0
#define LAMB_F0  5.0 /* Ricker peak frequency, Hz */
#define LAMB_H   4.0 /* cell, m */

typedef struct LambResult {
    double misfit[2];   /* RMS of (simulated - reference) over RMS of the reference */
    double peak_err[2]; /* relative error of the largest |w| */
    double r[2];
} LambResult;

static inline void sm_lamb_scene(char *json, size_t n, const char *device, double eta) {
    const double cp = sqrt(3.0) * LAMB_CS;
    const double mu = LAMB_RHO * LAMB_CS * LAMB_CS;
    const double E = 2.0 * mu * 1.25;
    (void)cp;
    snprintf(json, n,
             "{\"schema_version\":2,\"name\":\"lamb\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"rock\",\"eps_r\":1,\"mechanical\":{\"density\":%.17g,"
             "\"youngs_modulus\":%.17g,\"poisson_ratio\":0.25,\"loss_factor\":%.17g}}],"
             "\"regions\":[{\"name\":\"ground\",\"min\":[0,0,-208],\"max\":[296,296,0],"
             "\"cell\":%g}],"
             "\"physics\":[{\"name\":\"s\",\"kind\":\"struct\",\"region\":\"ground\","
             "\"background\":\"rock\",\"device\":\"%s\",\"courant\":0.9,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"symmetry\"},"
             "{\"where\":\"ymin\",\"type\":\"symmetry\"},"
             "{\"where\":\"xmax\",\"type\":\"cpml\",\"cells\":12},"
             "{\"where\":\"ymax\",\"type\":\"cpml\",\"cells\":12},"
             "{\"where\":\"zmin\",\"type\":\"cpml\",\"cells\":12}],"
             "\"sources\":[{\"kind\":\"force\",\"position\":[0,0,0],\"direction\":[0,0,-1],"
             "\"force\":0.25,\"signal\":\"ricker\",\"frequency\":%g}],"
             "\"probes\":[{\"name\":\"r1\",\"position\":[%g,%g,0]},"
             "{\"name\":\"r2\",\"position\":[%g,%g,0]}]}]}",
             LAMB_RHO, E, eta, LAMB_H, device, LAMB_F0, 120.0 / sqrt(2.0), 120.0 / sqrt(2.0),
             200.0 / sqrt(2.0), 200.0 / sqrt(2.0));
}

/* The modulus factors of the module's constant-Q fit, for the reference. */
typedef struct LambQ {
    int nmech;
    double w[SM_MAX_MECH], yp[SM_MAX_MECH], ys[SM_MAX_MECH];
} LambQ;

static void lamb_mp(double w, double *re, double *im, const void *ctx) {
    const LambQ *q = (const LambQ *)ctx;
    sm_modulus_factor(q->nmech, q->w, q->yp, w, re, im);
}

static void lamb_ms(double w, double *re, double *im, const void *ctx) {
    const LambQ *q = (const LambQ *)ctx;
    sm_modulus_factor(q->nmech, q->w, q->ys, w, re, im);
}

static inline int sm_lamb(const char *device, double eta, LambResult *out) {
    static char json[4096];
    sm_lamb_scene(json, sizeof json, device, eta);
    HemWorld *w = sm_must_build(json);
    if (!w) {
        return -1;
    }
    const double t_end = 0.75;
    int rc = sm_run(w, t_end, 0.05);
    void *st = sm_state(w, "s");
    const SmModel *m = st ? sm_module_model(st) : NULL;
    const SmConfig *cfg = st ? sm_module_config(st) : NULL;
    if (rc != 0 || !m || !cfg) {
        hem_world_destroy(w);
        return -1;
    }
    LambQ q;
    memset(&q, 0, sizeof q);
    q.nmech = m->nmech;
    if (m->nmech) {
        sm_fit_q(m->nmech, cfg->band, eta, q.w, q.yp);
        sm_fit_q(m->nmech, cfg->band, eta, q.w, q.ys);
    }
    const char *names[2] = {"r1", "r2"};
    const double rr[2] = {120.0, 200.0};
    for (int k = 0; k < 2; ++k) {
        size_t n = 0;
        double dt = 0.0;
        double *uz = sm_series(w, "s", names[k], 5, &n, &dt);
        if (!uz || n < 10) {
            free(uz);
            rc = -1;
            break;
        }
        double *P = (double *)malloc(n * sizeof(double));
        double *ref = (double *)malloc(n * sizeof(double));
        for (size_t i = 0; i < n; ++i) {
            /* the force of step i, at (i + 1/2) dt (the whole force: the quarter model carries a
             * quarter of it on a quarter of the load) */
            P[i] = hem_signal_value(&cfg->src[0].sig, ((double)i + 0.5) * dt, dt);
        }
        /* the force sits on the vertical velocity point at (h/2, h/2) on the surface; with the
         * symmetry planes it acts at its four images (+-h/2, +-h/2), a quarter each: the
         * reference is the mean of the responses to the four */
        double *one = (double *)malloc(n * sizeof(double));
        for (size_t i = 0; i < n; ++i) {
            ref[i] = 0.0;
        }
        const double rx = rr[k] / sqrt(2.0);
        /* (h/2, -h/2) and (-h/2, h/2) are the same distance away: three distinct images */
        static const int images[3] = {0, 1, 3};
        static const double share[3] = {0.25, 0.5, 0.25};
        for (int ii = 0; ii < 3; ++ii) {
            const int im = images[ii];
            const double sx = (im & 1) ? -0.5 * LAMB_H : 0.5 * LAMB_H;
            const double sy = (im & 2) ? -0.5 * LAMB_H : 0.5 * LAMB_H;
            const double d = sqrt((rx - sx) * (rx - sx) + (rx - sy) * (rx - sy));
            lamb_surface(LAMB_RHO, sqrt(3.0) * LAMB_CS, LAMB_CS, q.nmech ? lamb_mp : NULL,
                         q.nmech ? lamb_ms : NULL, &q, d, P, (int)n, dt, 4, one);
            for (size_t i = 0; i < n; ++i) {
                ref[i] += share[ii] * one[i];
            }
        }
        free(one);
        double e2 = 0.0, r2 = 0.0, pk = 0.0, ps = 0.0;
        for (size_t i = 0; i < n; ++i) {
            const double sim = -uz[i]; /* downward */
            e2 += (sim - ref[i]) * (sim - ref[i]);
            r2 += ref[i] * ref[i];
            pk = fmax(pk, fabs(ref[i]));
            ps = fmax(ps, fabs(sim));
        }
        out->misfit[k] = sqrt(e2 / r2);
        out->peak_err[k] = fabs(ps - pk) / pk;
        out->r[k] = rr[k];
        free(uz);
        free(P);
        free(ref);
    }
    hem_world_destroy(w);
    return rc;
}

/* ------------------------------------------------------------------ a busy free block
 * A steel block with free faces, an explosion and a tilted force, a moment tensor and a
 * transducer: everything moves; with attenuation off the scheme's energy is conserved once the
 * sources have stopped. */
static inline void sm_block_scene(char *json, size_t n, const char *device, int lossy,
                                  const char *bounds) {
    snprintf(json, n,
             "{\"schema_version\":2,\"name\":\"block\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"steel\",\"library\":\"structural_steel\"},"
             "{\"name\":\"glass\",\"library\":\"glass\"}],"
             "\"objects\":[{\"name\":\"pane\",\"type\":\"box\",\"material\":\"glass\","
             "\"min\":[0.04,0.0,0.0],\"max\":[0.06,0.1,0.06]}],"
             "\"regions\":[{\"name\":\"b\",\"min\":[0,0,0],\"max\":[0.1,0.08,0.06],"
             "\"cell\":0.005}],"
             "\"physics\":[{\"name\":\"s\",\"kind\":\"struct\",\"region\":\"b\","
             "\"background\":\"steel\",\"device\":\"%s\",\"attenuation\":%s,"
             "\"boundaries\":%s,"
             "\"sources\":[{\"kind\":\"explosion\",\"position\":[0.02,0.03,0.03],"
             "\"moment\":5,\"signal\":\"gaussian\",\"frequency\":2e5},"
             "{\"kind\":\"force\",\"position\":[0.07,0.05,0.02],\"direction\":[1,1,-1],"
             "\"force\":100,\"signal\":\"ricker\",\"frequency\":1e5},"
             "{\"kind\":\"moment_tensor\",\"position\":[0.03,0.06,0.04],"
             "\"moment_tensor\":[1,-2,0.5,1.5,-1,0.7],\"signal\":\"gaussian\","
             "\"frequency\":1.5e5},"
             "{\"kind\":\"transducer\",\"axis\":\"z\",\"position\":[0.08,0.03,0.055],"
             "\"radius\":0.01,\"stress\":1e5,\"signal\":\"tone_burst\",\"frequency\":2e5,"
             "\"cycles\":3}],"
             "\"probes\":[{\"name\":\"a\",\"position\":[0.05,0.04,0.03]},"
             "{\"name\":\"b\",\"position\":[0.09,0.07,0.055]}]}]}",
             device, lossy ? "true" : "false", bounds);
}

#endif
