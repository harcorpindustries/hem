/*
 * Room acoustics and auralisation (src/acoustics/acoustics_room.c), and a reverberant room
 * simulated by the acoustics module against Sabine's and Eyring's predictions:
 *
 *   - Schroeder decay, EDT / T20 / T30 of synthetic exponential decays (broadband and in
 *     octave bands), C50 / C80 / D50 / centre time against their closed forms
 *   - the FFT, band-limited resampling and convolution of auralisation
 *   - a rectangular room with absorbing walls: T20 in the 500 Hz octave against Eyring's
 *     formula with the walls' random-incidence absorption (Paris)
 *
 * Tolerances are stated with each check; they are not to be loosened.
 */
#include "acoustics_cases.h"

#include "acoustics/acoustics_room.h"
#include "numerics/philox.h"

/* An exponential decay of T60 `t60` sampled at rate fs for `len` seconds, times white noise
 * (noise) or not. */
static double *decay(double t60, double fs, double len, int noise, size_t *n) {
    *n = (size_t)(len * fs);
    double *x = (double *)malloc(*n * sizeof(double));
    for (size_t i = 0; x && i < *n; ++i) {
        const double t = (double)(i + 1) / fs;
        double g = 1.0;
        if (noise) {
            HemPhilox4 c = {{(uint32_t)i, 7u, 0u, 0u}};
            const HemPhilox4 r = hem_philox4x32_10(c, 11u, 13u);
            const double u1 = ((double)(r.v[0] >> 8) + 1.0) / 16777217.0;
            const double u2 = (double)(r.v[1] >> 8) / 16777216.0;
            g = sqrt(-2.0 * log(u1)) * cos(2.0 * AC_PI * u2);
        }
        x[i] = g * pow(10.0, -3.0 * t / t60);
    }
    return x;
}

static void test_decays(void) {
    size_t n = 0;
    const double fs = 48000.0, t60 = 0.8;
    double *x = decay(t60, fs, 1.5, 0, &n);
    AcRoomMetrics m;
    CHECK(ac_room_metrics(x, n, 1.0 / fs, 0.0, 1, &m) == 0);
    /* a pure exponential: the closed forms, k = 6 ln 10 / T60 per second in energy */
    const double k = 6.0 * log(10.0) / t60;
    const double d50 = 1.0 - exp(-k * 0.05), c80 = 10.0 * log10(exp(k * 0.08) - 1.0);
    const double ts = 1.0 / k;
    printf("  exponential, T60 %.2f s: EDT %.4f, T20 %.4f, T30 %.4f s; D50 %.4f (%.4f), C80 "
           "%.3f dB (%.3f), Ts %.4f s (%.4f)\n",
           t60, m.edt, m.t20, m.t30, m.d50, d50, m.c80, c80, m.ts, ts);
    CHECK(fabs(m.edt - t60) < 0.005 * t60 && fabs(m.t20 - t60) < 0.005 * t60);
    CHECK(fabs(m.t30 - t60) < 0.005 * t60);
    CHECK(fabs(m.d50 - d50) < 2e-3 && fabs(m.c80 - c80) < 0.02 && fabs(m.ts - ts) < 1e-3);
    free(x);
    /* noise under the decay, in octave bands: the band filters keep the decay rate */
    x = decay(t60, fs, 2.0, 1, &n);
    static const double bands[4] = {125.0, 500.0, 1000.0, 4000.0};
    double worst = 0.0;
    for (int b = 0; x && b < 4; ++b) {
        CHECK(ac_room_metrics(x, n, 1.0 / fs, bands[b], 1, &m) == 0);
        worst = fmax(worst, fabs(m.t30 - t60) / t60);
        printf("  noise decay, %4.0f Hz octave (%.0f to %.0f Hz): T30 %.4f s\n", bands[b], m.lo,
               m.hi, m.t30);
    }
    /* a single noise record: the decay's own fluctuation is a few per cent */
    CHECK(worst < 0.05);
    CHECK(ac_room_metrics(x, n, 1.0 / fs, 30000.0, 1, &m) != 0); /* above Nyquist */
    /* base-ten bands (IEC 61260-1:2014): G = 10^(3/10), f_m = 1000 G^(x/b); the nominal
     * frequencies (ISO 266) name them */
    const double G = pow(10.0, 0.3);
    CHECK_NEAR(ac_band_midband(1000.0, 1), 1000.0, 1e-9);
    CHECK_NEAR(ac_band_midband(125.0, 1), 1000.0 * pow(G, -3.0), 1e-9);
    CHECK_NEAR(ac_band_midband(31.5, 1), 1000.0 * pow(G, -5.0), 1e-9);
    CHECK_NEAR(ac_band_midband(1250.0, 3), 1000.0 * pow(G, 1.0 / 3.0), 1e-9);
    CHECK_NEAR(ac_band_midband(20.0, 3), 1000.0 * pow(G, -17.0 / 3.0), 1e-9);
    CHECK_NEAR(ac_band_midband(700.0, 1), 700.0, 0.0); /* not a nominal octave frequency */
    CHECK(ac_room_metrics(x, n, 1.0 / fs, 125.0, 1, &m) == 0);
    CHECK(m.centre == 125.0 && fabs(m.midband - 1000.0 * pow(G, -3.0)) < 1e-9);
    CHECK_NEAR(m.lo, m.midband / sqrt(G), 1e-9);
    CHECK_NEAR(m.hi, m.midband * sqrt(G), 1e-9);
    free(x);
    CHECK_NEAR(ac_sabine(100.0, 130.0, 0.2, 343.0, 0.0), 24.0 * log(10.0) * 100.0 / (343.0 * 26.0),
               1e-12);
    CHECK(ac_eyring(100.0, 130.0, 0.2, 343.0, 0.0) < ac_sabine(100.0, 130.0, 0.2, 343.0, 0.0));
}

static void test_auralise(void) {
    /* FFT round trip */
    const size_t n = 1024;
    double *re = (double *)calloc(4 * n, sizeof(double));
    double *im = re + n, *r0 = im + n, *i0 = r0 + n;
    for (size_t i = 0; i < n; ++i) {
        re[i] = r0[i] = sin(0.3 * (double)i) + 0.1 * (double)(i % 7);
        im[i] = i0[i] = cos(0.07 * (double)i);
    }
    CHECK(ac_fft(re, im, n, -1) == 0 && ac_fft(re, im, n, 1) == 0);
    double e = 0.0;
    for (size_t i = 0; i < n; ++i) {
        e = fmax(e, fabs(re[i] / (double)n - r0[i]) + fabs(im[i] / (double)n - i0[i]));
    }
    CHECK(e < 1e-12);
    CHECK(ac_fft(re, im, 1000, -1) != 0); /* not a power of two */
    free(re);
    /* a 1 kHz sine at 50 kHz resampled to 48 kHz keeps its amplitude away from the ends */
    const double fs = 50000.0;
    const size_t m = 5000;
    double *x = (double *)malloc(m * sizeof(double));
    for (size_t i = 0; i < m; ++i) {
        x[i] = sin(2.0 * AC_PI * 1000.0 * (double)i / fs);
    }
    double *y = NULL;
    size_t ny = 0;
    CHECK(ac_resample(x, m, fs, 48000.0, &y, &ny) == 0);
    double err = 0.0;
    for (size_t j = 500; y && j + 500 < ny; ++j) {
        err = fmax(err, fabs(y[j] - sin(2.0 * AC_PI * 1000.0 * (double)j / 48000.0)));
    }
    printf("  resampling 50 kHz -> 48 kHz: %zu samples, largest error %.2e\n", ny, err);
    CHECK(ny == 4800 && err < 2e-3);
    free(y);
    /* auralisation: an impulse response that is one delayed impulse returns the recording,
     * delayed */
    double *ir = (double *)calloc(2000, sizeof(double));
    ir[99] = 1.0; /* at t = 100 dt */
    float *dry = (float *)malloc(m * sizeof(float));
    for (size_t i = 0; i < m; ++i) {
        dry[i] = (float)x[i];
    }
    double *out = NULL;
    size_t nout = 0;
    char msg[256] = "";
    CHECK(ac_auralise(ir, 2000, 1.0 / fs, fs, dry, m, fs, &out, &nout, msg, sizeof msg) == 0);
    double peak = 0.0;
    for (size_t i = 0; out && i < nout; ++i) {
        peak = fmax(peak, fabs(out[i]));
    }
    /* the delayed recording, scaled by the resampled impulse's area (one sample) */
    err = 0.0;
    for (size_t j = 600; out && j + 600 < m; ++j) {
        err = fmax(err, fabs(out[j + 100] / peak - x[j]));
    }
    printf("  convolution with a delayed impulse: %zu samples, largest error %.2e\n", nout, err);
    CHECK(out && nout == 2001 + m - 1 && err < 0.02);
    free(out);
    free(ir);
    free(dry);
    free(x);
}

/* A reverberant room: absorption `alpha_n` at normal incidence on every wall; the decay in the
 * 500 Hz octave against Eyring with the random-incidence absorption. */
static void test_diffuse_room(void) {
    const double L[3] = {2.0, 1.6, 1.2}, h = 0.04, alpha_n = 0.1;
    static char json[4096];
    char extra[256];
    snprintf(extra, sizeof extra,
             ",\"boundaries\":[{\"where\":\"all\",\"type\":\"absorption\",\"absorption\":%g}]",
             alpha_n);
    ac_room_scene(json, sizeof json, L, h, "cpu", extra);
    HemWorld *w = ac_must_build(json);
    if (!w) {
        return;
    }
    CHECK(ac_run(w, 0.45, 0.05) == 0);
    size_t n = 0;
    double dt = 0.0;
    double *s = ac_series(w, "ac", "mic", &n, &dt);
    AcRoomMetrics m;
    memset(&m, 0, sizeof m);
    CHECK(s && ac_room_metrics(s, n, dt, 500.0, 1, &m) == 0);
    const double V = L[0] * L[1] * L[2];
    const double S = 2.0 * (L[0] * L[1] + L[0] * L[2] + L[1] * L[2]);
    const double z = (1.0 + sqrt(1.0 - alpha_n)) / (1.0 - sqrt(1.0 - alpha_n));
    const double a = ac_random_incidence_absorption(z);
    const double te = ac_eyring(V, S, a, ac_c0(), 0.0), ts = ac_sabine(V, S, a, ac_c0(), 0.0);
    printf("  room %.1f x %.1f x %.1f m, walls absorbing %.2f (random incidence %.3f): 500 Hz "
           "T20 %.3f s, T30 %.3f s, EDT %.3f s; Eyring %.3f s, Sabine %.3f s\n",
           L[0], L[1], L[2], alpha_n, a, m.t20, m.t30, m.edt, te, ts);
    /* a rectangular room is not perfectly diffuse; with the same absorption on every wall the
     * classical formulas hold to about 15 % */
    CHECK(fabs(m.t20 - te) < 0.15 * te);
    free(s);
    hem_world_destroy(w);
}

/* The band filters against the class 1 acceptance limits of IEC 61260-1:2014 (Table 1 for
 * octaves; the same limits at Omega = G^(e/b) for one-third octaves, the stricter of the
 * public mappings). The mask values are those reproduced in pyfar's
 * fractional_octave_filter_tolerance (pyfar, MIT licence): relative attenuation, as gain in
 * dB, within [-0.4, +0.4] at the mid-band frequency, >= -0.5, -0.7, -1.4 dB at 1/8, 1/4, 3/8 of
 * a band from it, within [-5.3, -1.2] at the band edges and <= -16.6, -40.5, -60, -70 dB one
 * to four bands away. Also the band energy: the normalised effective bandwidth (the integral
 * of the squared response over the nominal width) within 0.2 dB of 1 (the design gives about
 * 0.05 dB; the filters before this design were 0.72 dB (octave) and 4.86 dB (third octave)). */
static double filter_gain(const double *y, size_t n, double fs, double f) {
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double ph = 2.0 * AC_PI * f * ((double)i - (double)(n / 2)) / fs;
        re += y[i] * cos(ph);
        im -= y[i] * sin(ph);
    }
    return sqrt(re * re + im * im);
}

static void test_band_filters(void) {
    const double fs = 48000.0, G = pow(10.0, 0.3);
    const size_t n = (size_t)1 << 17;
    double *x = (double *)calloc(2 * n, sizeof(double));
    CHECK(x != NULL);
    if (!x) {
        return;
    }
    double *y = x + n;
    x[n / 2] = 1.0;
    static const double rel[9] = {0.0, 0.125, 0.25, 0.375, 0.5, 1.0, 2.0, 3.0, 4.0};
    static const double lower[9] = {-0.4, -0.5, -0.7, -1.4, -5.3, -1e9, -1e9, -1e9, -1e9};
    static const double upper[9] = {0.4, 0.4, 0.4, 0.4, -1.2, -16.6, -40.5, -60.0, -70.0};
    static const double oct[6] = {63, 125, 500, 1000, 4000, 8000};
    static const double third[6] = {100, 250, 1000, 1250, 5000, 10000};
    double worst = 1e9, edge_oct = 0.0, edge_third = 0.0, bw_oct = 0.0, bw_third = 0.0;
    for (int b = 1; b <= 3; b += 2) {
        for (int k = 0; k < 6; ++k) {
            const double fm = ac_band_midband(b == 1 ? oct[k] : third[k], b);
            const double half = pow(G, 1.0 / (2.0 * b));
            CHECK(ac_band_filter(x, n, 1.0 / fs, fm / half, fm * half, y) == 0);
            const double g0 = filter_gain(y, n, fs, fm);
            for (int i = 0; i < 9; ++i) {
                for (int sgn = -1; sgn <= 1; sgn += 2) {
                    const double f = fm * pow(G, sgn * rel[i] / b);
                    if (f >= 0.5 * fs || (i == 0 && sgn < 0)) {
                        continue;
                    }
                    const double gdb = 20.0 * log10(filter_gain(y, n, fs, f) / g0 + 1e-300);
                    const double margin = fmin(upper[i] - gdb, gdb - lower[i]);
                    if (margin < 0.0) {
                        printf("  %g Hz 1/%d-octave band: %.3f dB at %+.3f band (limits %.1f, "
                               "%.1f)\n",
                               fm, b, gdb, sgn * rel[i], lower[i], upper[i]);
                    }
                    CHECK(margin >= 0.0);
                    worst = fmin(worst, margin);
                    if (i == 4 && fabs(fm - 1000.0) < 1e-6) {
                        if (b == 1) {
                            edge_oct = gdb;
                        } else {
                            edge_third = gdb;
                        }
                    }
                }
            }
            /* the band energy: the squared response integrated through an FFT of y */
            double *re = (double *)malloc(2 * n * sizeof(double));
            CHECK(re != NULL);
            if (re) {
                double *im = re + n;
                memcpy(re, y, n * sizeof(double));
                memset(im, 0, n * sizeof(double));
                CHECK(ac_fft(re, im, n, -1) == 0);
                double e = 0.0;
                for (size_t j = 1; j < n / 2; ++j) {
                    e += (re[j] * re[j] + im[j] * im[j]) / (g0 * g0) * fs / (double)n;
                }
                const double bw = 10.0 * log10(e / (fm * half - fm / half));
                CHECK(fabs(bw) < 0.2);
                if (fabs(fm - 1000.0) < 1e-6) {
                    if (b == 1) {
                        bw_oct = bw;
                    } else {
                        bw_third = bw;
                    }
                }
                free(re);
            }
        }
    }
    printf("  band filters, class 1 of IEC 61260-1: smallest margin %.3f dB; 1 kHz band edges "
           "%.2f dB (octave), %.2f dB (third octave); effective bandwidth %+.3f dB, %+.3f dB\n",
           worst, edge_oct, edge_third, bw_oct, bw_third);
    free(x);
}

int main(void) {
    RUN_TEST(test_band_filters);
    RUN_TEST(test_decays);
    RUN_TEST(test_auralise);
    RUN_TEST(test_diffuse_room);
    return TEST_EXIT();
}
