/* The batched far-field transform (hem_nf2ff_rcs_many: matrix products, cblas_zgemm on macOS)
 * against the one-direction transform, on a sphere scene's far-field box with random DFT data;
 * "unit.nf2ff bench" times a 362-direction pattern both ways (the bench label). */
#include "fdtd/fdtd.h"
#include "fdtd/nf2ff.h"
#include "hem/hem.h"
#include "hem_test.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char scene_json[] =
    "{\"schema_version\":1,\"domain\":{\"min\":-0.05,\"max\":0.05,\"cell\":0.001},"
    "\"time\":{\"steps\":400},\"boundaries\":\"cpml\",\"pml\":{\"cells\":10},"
    "\"plane_wave\":{\"direction\":\"+x\",\"polarization\":\"z\","
    "\"box\":{\"min\":-0.035,\"max\":0.035},\"waveform\":{\"type\":\"modulated_gaussian\","
    "\"f0\":6e9,\"bandwidth\":6e9,\"amplitude\":1.0}},"
    "\"far_field\":{\"box\":{\"min\":-0.042,\"max\":0.042},"
    "\"frequencies\":[4e9,6e9,8e9,9e10]}}";

static double now_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

static int setup(HemScene *sc, HemFdtdSetup *s, float **dft) {
    char err[256];
    if (hem_scene_parse_json(scene_json, sc, err, sizeof err) != 0) {
        fprintf(stderr, "scene: %s\n", err);
        return -1;
    }
    if (hem_fdtd_setup_build(sc, s, err, sizeof err) != 0) {
        fprintf(stderr, "setup: %s\n", err);
        hem_scene_free(sc);
        return -1;
    }
    *dft = (float *)malloc(s->dft_count * sizeof(float));
    if (!*dft) {
        hem_fdtd_setup_free(s);
        hem_scene_free(sc);
        return -1;
    }
    unsigned r = 12345u;
    for (uint64_t i = 0; i < s->dft_count; ++i) {
        r = r * 1664525u + 1013904223u;
        (*dft)[i] = (float)((double)(r >> 8) / 16777216.0 - 0.5);
    }
    return 0;
}

static void test_many_matches_single(void) {
    HemScene sc;
    HemFdtdSetup s;
    float *dft = NULL;
    if (setup(&sc, &s, &dft) != 0) {
        CHECK(0);
        return;
    }
    CHECK(s.nf2ff == 1);
    enum { N = 300 }; /* more than one batch of 256 */
    static double th[N], ph[N], many[N][3];
    for (int q = 0; q < N; ++q) {
        th[q] = 3.14159265358979 * (double)(q % 61) / 60.0;
        ph[q] = 0.37 * (double)(q / 61) + 0.01 * (double)q;
    }
    int compared = 0;
    for (uint32_t fi = 0; fi < 4; ++fi) {
        double one[3];
        const int r1 = hem_nf2ff_rcs(&s, dft, fi, th[0], ph[0], one);
        const int rn = hem_nf2ff_rcs_many(&s, dft, fi, N, th, ph, many);
        CHECK(r1 == rn);
        if (rn == -2) { /* outside the plane wave's spectrum: zeros */
            CHECK(many[N - 1][0] == 0.0);
            continue;
        }
        CHECK(rn == 0);
        double peak = 0.0, worst = 0.0;
        for (int q = 0; q < N; ++q) {
            CHECK(hem_nf2ff_rcs(&s, dft, fi, th[q], ph[q], one) == 0);
            for (int c = 0; c < 3; ++c) {
                peak = fmax(peak, fabs(one[c]));
                worst = fmax(worst, fabs(one[c] - many[q][c]) / fmax(fabs(one[c]), 1e-300));
            }
        }
        printf("frequency %u: largest relative difference %.3g (peak %.3g m^2)\n", fi, worst, peak);
        CHECK(peak > 0.0);
        CHECK(worst < 1e-9);
        ++compared;
    }
    CHECK(compared >= 3);
    CHECK(hem_nf2ff_rcs_many(&s, dft, 9, 1, th, ph, many) == -1);
    CHECK(hem_nf2ff_rcs_many(&s, dft, 1, 0, th, ph, many) == 0);
    /* no incident energy at all: -2 from both, zeros */
    memset(s.inc_wave, 0, s.steps * sizeof(float));
    double one[3];
    many[N - 1][0] = 1.0;
    CHECK(hem_nf2ff_rcs(&s, dft, 1, th[0], ph[0], one) == -2);
    CHECK(hem_nf2ff_rcs_many(&s, dft, 1, N, th, ph, many) == -2);
    CHECK(many[N - 1][0] == 0.0);
    free(dft);
    hem_fdtd_setup_free(&s);
    hem_scene_free(&sc);
}

static int bench(void) {
    HemScene sc;
    HemFdtdSetup s;
    float *dft = NULL;
    if (setup(&sc, &s, &dft) != 0) {
        return 1;
    }
    static double th[362], ph[362], out[362][3];
    for (int q = 0; q < 362; ++q) {
        th[q] = (q % 181) * 3.14159265358979323846 / 180.0;
        ph[q] = (q / 181) * 3.14159265358979323846 / 2.0;
    }
    double best[2] = {1e30, 1e30};
    for (int rep = 0; rep < 5; ++rep) {
        double t0 = now_s();
        for (int q = 0; q < 362; ++q) {
            hem_nf2ff_rcs(&s, dft, 2, th[q], ph[q], out[q]);
        }
        best[0] = fmin(best[0], now_s() - t0);
        t0 = now_s();
        hem_nf2ff_rcs_many(&s, dft, 2, 362, th, ph, out);
        best[1] = fmin(best[1], now_s() - t0);
    }
    printf("BENCH nf2ff 362 directions, %ux%ux%u box: one at a time %.1f ms, batched %.1f ms "
           "(%.1fx)\n",
           s.mon[s.ff_mon[0]].w, s.mon[s.ff_mon[0]].h, s.mon[s.ff_mon[2]].h, 1e3 * best[0],
           1e3 * best[1], best[0] / best[1]);
    free(dft);
    hem_fdtd_setup_free(&s);
    hem_scene_free(&sc);
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "bench") == 0) {
        return bench();
    }
    RUN_TEST(test_many_matches_single);
    return TEST_EXIT();
}
