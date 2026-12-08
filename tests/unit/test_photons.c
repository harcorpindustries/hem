/*
 * Photon detectors on the CPU path: the sampler follows the flux it is given (chi-square),
 * the same seed gives the same photons, the scene format round-trips, and a short run gives
 * a flux that travels away from the source, is symmetric about it, and whose sampled photons
 * agree with it.
 *
 * usage: test_photons OUT_DIR
 */
#include "hem/hem.h"
#include "hem_test.h"

#include "fdtd/photons.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_out = ".";

/* chi-square of counts against expected values, bins with fewer than 5 expected skipped */
static double chi_square(const double *count, const double *expect, int n, int *dof) {
    double chi2 = 0.0;
    *dof = -1;
    for (int i = 0; i < n; ++i) {
        if (expect[i] >= 5.0) {
            chi2 += (count[i] - expect[i]) * (count[i] - expect[i]) / expect[i];
            ++*dof;
        }
    }
    return chi2;
}

/* The sampler on a made-up map: every cell is hit in proportion to |flux|. */
static void test_sampler(void) {
    enum { NU = 8, NV = 3, CELLS = NU * NV };
    double flux[CELLS];
    double total = 0.0;
    for (int i = 0; i < CELLS; ++i) {
        flux[i] = (i % 5 == 0 ? 0.0 : 1.0 + (double)(i % 7)) * (i % 2 ? -1.0 : 1.0);
        total += fabs(flux[i]);
    }
    const long n = 200000;
    double *a = (double *)malloc(2 * (size_t)n * sizeof(double));
    double *b = (double *)malloc(2 * (size_t)n * sizeof(double));
    CHECK(a && b);
    if (!a || !b) {
        free(a);
        free(b);
        return;
    }
    CHECK(hem_photon_sample(flux, NU, NV, n, 5u, a) == 0);
    CHECK(hem_photon_sample(flux, NU, NV, n, 5u, b) == 0);
    CHECK(memcmp(a, b, 2 * (size_t)n * sizeof(double)) == 0); /* same seed, same photons */
    CHECK(hem_photon_sample(flux, NU, NV, n, 6u, b) == 0);
    CHECK(memcmp(a, b, 2 * (size_t)n * sizeof(double)) != 0);

    double count[CELLS] = {0}, expect[CELLS];
    int inside = 1;
    for (long k = 0; k < n; ++k) {
        const double u = a[2 * k], v = a[2 * k + 1];
        inside &= u >= 0.0 && u < NU && v >= 0.0 && v < NV;
        const int iu = (int)u, iv = (int)v;
        if (iu >= 0 && iu < NU && iv >= 0 && iv < NV) {
            count[iu + NU * iv] += 1.0;
        }
    }
    CHECK(inside);
    for (int i = 0; i < CELLS; ++i) {
        expect[i] = fabs(flux[i]) / total * (double)n;
        if (flux[i] == 0.0) {
            CHECK(count[i] == 0.0); /* no light, no photons */
        }
    }
    int dof;
    const double chi2 = chi_square(count, expect, CELLS, &dof);
    printf("sampler: chi2 %.1f, %d degrees of freedom\n", chi2, dof);
    CHECK(dof > 10);
    CHECK(chi2 < dof + 6.0 * sqrt(2.0 * dof));

    /* histogram and expected counts along u add up to n */
    double h[5], e[5];
    hem_photon_histogram(a, n, NU, 5, h);
    hem_photon_expected(flux, NU, NV, 5, n, e);
    double sh = 0.0, se = 0.0;
    for (int i = 0; i < 5; ++i) {
        sh += h[i];
        se += e[i];
    }
    CHECK_NEAR(sh, (double)n, 0.5);
    CHECK_NEAR(se, (double)n, 1e-6 * n);

    double zero[CELLS] = {0};
    CHECK(hem_photon_sample(zero, NU, NV, 10, 1u, a) == -1); /* no light: no photons */
    free(a);
    free(b);
}

#define DETECTOR_SCENE                                                                             \
    "{\"schema_version\":1,\"domain\":{\"min\":[-0.03,0,0],\"max\":[0.03,0.002,0.06],"             \
    "\"cell\":0.001},\"time\":{\"steps\":600,\"courant\":0.99},"                                   \
    "\"boundaries\":{\"x-\":\"cpml\",\"x+\":\"cpml\",\"y-\":\"periodic\",\"y+\":\"periodic\","     \
    "\"z-\":\"cpml\",\"z+\":\"cpml\"},\"pml\":{\"cells\":8},"                                      \
    "\"sources\":[{\"name\":\"line\",\"component\":\"Ey\",\"position\":[0,0.0005,0.01],"           \
    "\"waveform\":{\"type\":\"modulated_gaussian\",\"f0\":20e9,\"bandwidth\":10e9}}],"             \
    "\"monitors\":[{\"name\":\"screen\",\"type\":\"photon_detector\",\"normal\":\"z\","            \
    "\"position\":0.045,\"frequency\":20e9,\"photons\":5000,\"seed\":3}]}"

static void test_format(void) {
    HemScene s, t;
    memset(&t, 0, sizeof t);
    char err[256] = "";
    CHECK(hem_scene_parse_json(
              "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},"
              "\"time\":{\"steps\":10},\"monitors\":[{\"name\":\"d\",\"type\":\"photon_detector\","
              "\"normal\":\"x\",\"position\":0.005,\"frequency\":5e9,\"photons\":123,\"seed\":9,"
              "\"min\":[0,0.002,0.001],\"max\":[0,0.008,0.009]}]}",
              &s, err, sizeof err) == 0);
    if (s.n_monitors != 1) {
        CHECK(s.n_monitors == 1);
        return;
    }
    const HemMonitor *m = &s.monitors[0];
    CHECK(m->type == HEM_MONITOR_PHOTON_DETECTOR);
    CHECK(m->axis == 0 && m->nfreq == 1 && m->freq[0] == 5e9);
    CHECK(m->photons == 123.0 && m->seed == 9u && m->has_rect);
    CHECK_NEAR(m->rect[0], 0.002, 1e-7); /* u = y */
    CHECK_NEAR(m->rect[3], 0.009, 1e-7); /* v = z */
    char *json = hem_scene_to_json(&s);
    CHECK(json && strstr(json, "photon_detector"));
    const int reparsed = json && hem_scene_parse_json(json, &t, err, sizeof err) == 0;
    CHECK(reparsed);
    if (reparsed && t.n_monitors == 1) {
        const HemMonitor *q = &t.monitors[0];
        CHECK(q->type == m->type && q->photons == m->photons && q->seed == m->seed);
        CHECK(q->has_rect && q->rect[0] == m->rect[0] && q->rect[3] == m->rect[3]);
    }
    if (reparsed) {
        hem_scene_free(&t);
    }
    free(json);
    hem_scene_free(&s);

    /* refused: no photons, half a rectangle, an unknown type */
    static const char *const bad[] = {
        "{\"name\":\"d\",\"type\":\"photon_detector\",\"normal\":\"z\",\"position\":0.005,"
        "\"frequency\":5e9,\"photons\":0}",
        "{\"name\":\"d\",\"type\":\"photon_detector\",\"normal\":\"z\",\"position\":0.005,"
        "\"frequency\":5e9,\"min\":[0,0,0]}",
        "{\"name\":\"d\",\"type\":\"photon_counter\",\"normal\":\"z\",\"position\":0.005,"
        "\"frequency\":5e9}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        char txt[600];
        snprintf(txt, sizeof txt,
                 "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},"
                 "\"time\":{\"steps\":10},\"monitors\":[%s]}",
                 bad[i]);
        CHECK(hem_scene_parse_json(txt, &s, err, sizeof err) != 0);
    }
}

static void test_run(void) {
    HemScene s;
    char err[256] = "";
    CHECK(hem_scene_parse_json(DETECTOR_SCENE, &s, err, sizeof err) == 0);
    if (err[0]) {
        fprintf(stderr, "scene: %s\n", err);
        return;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_CPU;
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    hem_scene_free(&s);
    CHECK(sv != NULL);
    if (!sv) {
        fprintf(stderr, "solver: %s\n", err);
        return;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    CHECK(info.n_detectors == 1);
    CHECK(info.n_monitors == 0); /* detectors are not DFT plane monitors */
    double none[2];
    CHECK(hem_solver_detector_hits(sv, 0, 1, 1u, none, 2) != 0); /* no light yet */
    CHECK(hem_solver_run(sv, NULL, NULL) == 0);

    HemDetectorInfo di;
    CHECK(hem_solver_detector_info(sv, 0, &di) == 0);
    CHECK(hem_solver_detector_info(sv, 1, &di) != 0);
    CHECK(hem_solver_detector_info(sv, 0, &di) == 0);
    CHECK(strcmp(di.name, "screen") == 0);
    CHECK(di.axis == 2 && di.width == 60 && di.height == 2);
    CHECK_NEAR(di.position, 0.045, 1e-9);
    CHECK(di.photons == 5000 && di.seed == 3u);
    CHECK(di.energy_per_hz > 0.0);
    CHECK_NEAR(di.photons_per_hz / (di.energy_per_hz / (HEM_PLANCK * 20e9)), 1.0, 1e-12);

    const size_t cells = (size_t)di.width * (size_t)di.height;
    double *flux = (double *)malloc(cells * sizeof(double));
    const long n = 50000;
    double *hits = (double *)malloc(2 * (size_t)n * sizeof(double));
    double *again = (double *)malloc(2 * (size_t)n * sizeof(double));
    CHECK(flux && hits && again);
    if (flux && hits && again) {
        CHECK(hem_solver_read_detector_flux(sv, 0, flux, cells) == 0);
        /* the wave leaves the source along +z: the net flux through the plane is positive */
        double net = 0.0, peak = 0.0;
        for (size_t i = 0; i < cells; ++i) {
            net += flux[i];
            peak = fmax(peak, fabs(flux[i]));
        }
        CHECK(net > 0.0);
        /* the source sits on the plane's centre line: the flux is mirror-symmetric in u */
        double asym = 0.0;
        for (int v = 0; v < di.height; ++v) {
            for (int u = 0; u < di.width; ++u) {
                const double a = flux[u + (size_t)di.width * v];
                const double b = flux[(di.width - 1 - u) + (size_t)di.width * v];
                asym = fmax(asym, fabs(a - b));
            }
        }
        printf("flux: peak %.3e J/(m^2 Hz), asymmetry %.2e of peak\n", peak, asym / peak);
        CHECK(asym < 1e-3 * peak);

        CHECK(hem_solver_detector_hits(sv, 0, n, 11u, hits, 2 * (size_t)n) == 0);
        CHECK(hem_solver_detector_hits(sv, 0, n, 11u, again, 2 * (size_t)n) == 0);
        CHECK(memcmp(hits, again, 2 * (size_t)n * sizeof(double)) == 0);
        int inside = 1;
        const double u0 = di.origin[0], v0 = di.origin[1];
        const double u1 = u0 + di.cell[0] * di.width, v1 = v0 + di.cell[1] * di.height;
        for (long k = 0; k < n; ++k) {
            inside &= hits[2 * k] >= u0 && hits[2 * k] <= u1 && hits[2 * k + 1] >= v0 &&
                      hits[2 * k + 1] <= v1;
            hits[2 * k] = (hits[2 * k] - u0) / di.cell[0]; /* to cell units */
            hits[2 * k + 1] = (hits[2 * k + 1] - v0) / di.cell[1];
        }
        CHECK(inside);
        enum { BINS = 20 };
        double count[BINS], expect[BINS];
        hem_photon_histogram(hits, n, di.width, BINS, count);
        hem_photon_expected(flux, di.width, di.height, BINS, n, expect);
        int dof;
        const double chi2 = chi_square(count, expect, BINS, &dof);
        printf("detector: chi2 %.1f, %d degrees of freedom\n", chi2, dof);
        CHECK(dof >= 10);
        CHECK(chi2 < dof + 6.0 * sqrt(2.0 * dof));

        char path[1024];
        snprintf(path, sizeof path, "%s/photons_test.csv", g_out);
        CHECK(hem_solver_write_photons_csv(sv, 0, path) == 0);
        FILE *f = fopen(path, "r");
        CHECK(f != NULL);
        if (f) {
            char line[256];
            int rows = 0, header = 0;
            while (fgets(line, sizeof line, f)) {
                header |= strncmp(line, "index,x_m,y_m", 13) == 0;
                rows += line[0] >= '0' && line[0] <= '9';
            }
            fclose(f);
            CHECK(header);
            CHECK(rows == 5000);
        }
    }
    free(flux);
    free(hits);
    free(again);
    hem_solver_destroy(sv);
}

int main(int argc, char **argv) {
    if (argc > 1) {
        g_out = argv[1];
    }
    RUN_TEST(test_sampler);
    RUN_TEST(test_format);
    RUN_TEST(test_run);
    return TEST_EXIT();
}
