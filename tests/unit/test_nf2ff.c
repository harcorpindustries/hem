/* The batched far-field transform (hem_nf2ff_rcs_many: matrix products, cblas_zgemm on macOS)
 * against the one-direction transform, on a sphere scene's far-field box with random DFT data;
 * the app's far-field cuts (91 directions a cut, as dBsm in floats, src/app/sim.c) the same
 * both ways; "unit.nf2ff bench" times a 362-direction pattern and the app's cuts both ways
 * (the bench label). */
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

/* The app's far-field view (src/app/sim.c far_field_step): each cut of each frequency, theta 0
 * to 180 deg in HEM_FF_POINTS steps at phi = cut x 90 deg, stored as dBsm in a float. Batched
 * (a whole cut, or the runs the app's time budget allows), it gives the same floats as one
 * direction at a time. */
enum { APP_FF_POINTS = 91, APP_FF_CUTS = 4 }; /* HEM_FF_POINTS, HEM_FF_CUTS (src/app/sim.h) */

static void app_cut_dirs(int cut, double *th, double *ph) {
    const double pi = 3.14159265358979323846;
    for (int t = 0; t < APP_FF_POINTS; ++t) {
        th[t] = pi * (double)t / (double)(APP_FF_POINTS - 1);
        ph[t] = cut * pi * 0.5;
    }
}

static void test_app_cuts_identical(void) {
    HemScene sc;
    HemFdtdSetup s;
    float *dft = NULL;
    if (setup(&sc, &s, &dft) != 0) {
        CHECK(0);
        return;
    }
    int differ = 0, compared = 0;
    double worst_db = 0.0;
    for (uint32_t fi = 0; fi < 4; ++fi) {
        for (int cut = 0; cut < APP_FF_CUTS; ++cut) {
            double th[APP_FF_POINTS], ph[APP_FF_POINTS], many[APP_FF_POINTS][3];
            app_cut_dirs(cut, th, ph);
            /* the app sizes its batches to its time budget: whole cuts, and runs of 4 and 13
             * directions, give the same values */
            const int rn = hem_nf2ff_rcs_many(&s, dft, fi, APP_FF_POINTS, th, ph, many);
            static const int chunk[2] = {4, 13};
            double part[APP_FF_POINTS][3];
            for (int c = 0; c < 2; ++c) {
                for (int t = 0; t < APP_FF_POINTS; t += chunk[c]) {
                    const int n = APP_FF_POINTS - t < chunk[c] ? APP_FF_POINTS - t : chunk[c];
                    CHECK(hem_nf2ff_rcs_many(&s, dft, fi, (size_t)n, th + t, ph + t, part + t) ==
                          rn);
                }
                for (int t = 0; t < APP_FF_POINTS; ++t) {
                    differ += (float)(10.0 * log10(part[t][0] + 1e-30)) !=
                              (float)(10.0 * log10(many[t][0] + 1e-30));
                }
            }
            for (int t = 0; t < APP_FF_POINTS; ++t) {
                double one[3] = {0.0, 0.0, 0.0};
                const int r1 = hem_nf2ff_rcs(&s, dft, fi, th[t], ph[t], one);
                CHECK(r1 == rn);
                const float a = (float)(10.0 * log10(one[0] + 1e-30));
                const float b = (float)(10.0 * log10(many[t][0] + 1e-30));
                differ += a != b;
                worst_db = fmax(worst_db, fabs((double)a - (double)b));
                ++compared;
            }
        }
    }
    printf("app cuts: %d of %d dBsm values differ (largest %.3g dB)\n", differ, compared, worst_db);
    CHECK(compared == 4 * APP_FF_CUTS * APP_FF_POINTS);
    CHECK(differ == 0);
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
    /* the app's view: four frequencies x four cuts of 91 directions, a cut per call */
    double app[2] = {1e30, 1e30};
    for (int rep = 0; rep < 5; ++rep) {
        double t0 = now_s();
        for (uint32_t fi = 0; fi < 4; ++fi) {
            for (int cut = 0; cut < APP_FF_CUTS; ++cut) {
                app_cut_dirs(cut, th, ph);
                for (int t = 0; t < APP_FF_POINTS; ++t) {
                    hem_nf2ff_rcs(&s, dft, fi, th[t], ph[t], out[t]);
                }
            }
        }
        app[0] = fmin(app[0], now_s() - t0);
        t0 = now_s();
        for (uint32_t fi = 0; fi < 4; ++fi) {
            for (int cut = 0; cut < APP_FF_CUTS; ++cut) {
                app_cut_dirs(cut, th, ph);
                hem_nf2ff_rcs_many(&s, dft, fi, APP_FF_POINTS, th, ph, out);
            }
        }
        app[1] = fmin(app[1], now_s() - t0);
    }
    printf("BENCH nf2ff app view (4 frequencies x 4 cuts x 91 directions): one at a time %.1f ms, "
           "a cut per batch %.1f ms (%.1fx)\n",
           1e3 * app[0], 1e3 * app[1], app[0] / app[1]);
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
    RUN_TEST(test_app_cuts_identical);
    return TEST_EXIT();
}
