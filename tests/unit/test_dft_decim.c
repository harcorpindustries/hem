/* DFT decimation: the spectrum measurement, the choice of N and the accumulation steps. */
#include "hem_test.h"

#include "fdtd/dft_decim.h"
#include "fdtd/fdtd.h"
#include "hem/scene.h"

#include <math.h>
#include <stdlib.h>

static void test_gaussian_top(void) {
    /* exp(-((t - t0) / tau)^2) has the spectrum exp(-(pi f tau)^2): 120 dB down at
     * pi f tau = sqrt(6 ln 10), f = 1.1831 / tau */
    const double dt = 1e-12, tau = 40e-12, t0 = 6.0 * tau;
    const size_t n = 4096;
    float *x = (float *)malloc(n * sizeof(float));
    for (size_t i = 0; i < n; ++i) {
        const double u = ((double)i * dt - t0) / tau;
        x[i] = (float)exp(-u * u);
    }
    const double top = hem_dft_spectrum_top(x, 1, n, dt, 120.0);
    const double want = sqrt(6.0 * log(10.0)) / (3.14159265358979323846 * tau);
    printf("gaussian: top %.4g Hz, expected %.4g Hz\n", top, want);
    CHECK(top > 0.9 * want && top < 1.1 * want);
    /* a weaker threshold gives a lower top */
    CHECK(hem_dft_spectrum_top(x, 1, n, dt, 20.0) < 0.5 * top);
    /* strided columns (the source table) */
    float *y = (float *)calloc(3 * n, sizeof(float));
    for (size_t i = 0; i < n; ++i) {
        y[3 * i + 1] = -2.5f * x[i]; /* scale and sign do not matter */
    }
    CHECK_NEAR(hem_dft_spectrum_top(y + 1, 3, n, dt, 120.0), top, 1e-3 * top);
    CHECK(hem_dft_spectrum_top(y + 1, 3, n, dt, 120.0) > 0.0);
    CHECK(hem_dft_spectrum_top(y + 0, 3, n, dt, 120.0) == 0.0); /* all zero */
    free(x);
    free(y);
}

static void test_sine_top(void) {
    /* a continuous wave with a smooth ramp: content well above f0 is not claimed absent */
    const double dt = 1e-12, f0 = 5e9;
    const size_t n = 8192;
    float *x = (float *)malloc(n * sizeof(float));
    for (size_t i = 0; i < n; ++i) {
        const double t = (double)i * dt,
                     ramp = t < 1e-9 ? 0.5 - 0.5 * cos(3.14159265 * t / 1e-9) : 1.0;
        x[i] = (float)(ramp * sin(6.283185307179586 * f0 * t));
    }
    const double top = hem_dft_spectrum_top(x, 1, n, dt, 120.0);
    printf("sine: top %.4g Hz (f0 %.4g Hz)\n", top, f0);
    CHECK(top > f0);
    free(x);
}

static void test_choice(void) {
    CHECK(hem_dft_decimation_for(25e9, 1e-12) == 10u); /* 1 / (4 * 0.025) */
    CHECK(hem_dft_decimation_for(300e9, 1e-12) == 1u);
    CHECK(hem_dft_decimation_for(0.0, 1e-12) == 1u);
    CHECK(hem_dft_decimation_for(NAN, 1e-12) == 1u);
    CHECK(hem_dft_decimation_for(1e3, 1e-12) == HEM_DFT_DECIM_MAX);
    /* the sampling rate is always at least 4 f_hi: twice Nyquist for the DFT summand */
    for (double f = 1e9; f < 200e9; f *= 1.37) {
        const uint32_t n = hem_dft_decimation_for(f, 1e-12);
        CHECK(n == 1u || 1.0 / (n * 1e-12) >= 4.0 * f);
    }
    CHECK(hem_dft_spectrum_top(NULL, 1, HEM_DFT_DECIM_FFT_MAX + 1u, 1e-12, 120.0) < 0.0);
}

static void test_weights(void) {
    /* every step: weight 1 */
    for (uint32_t st = 0; st < 10; ++st) {
        CHECK(hem_dft_weight(st, 10, 1) == 1.0 && hem_dft_weight(st, 10, 0) == 1.0);
    }
    CHECK(hem_dft_tail_sigma(3) == 15u);
    CHECK(hem_dft_min_steps(1) == 0u && hem_dft_min_steps(3) == 600u);
    /* every 3 steps, ending on the last, then a smooth hand-over to every step */
    const uint32_t total = 1000, n = 3, zone = 10u * hem_dft_tail_sigma(n);
    double sum = 0.0;
    int pattern = 1, zone_all = 1;
    for (uint32_t st = 0; st < total; ++st) {
        const double w = hem_dft_weight(st, total, n);
        sum += w;
        if (st + 1u + zone < total) {
            pattern &= w == ((total - 1u - st) % n == 0u ? 3.0 : 0.0);
        } else {
            zone_all &= w > 0.0;
        }
    }
    printf("weights: sum %.6f over %u steps, last %.9f\n", sum, total,
           hem_dft_weight(total - 1u, total, n));
    CHECK(pattern);
    CHECK(zone_all);
    CHECK_NEAR(hem_dft_weight(total - 1u, total, n), 1.0, 1e-6);
    CHECK_NEAR(sum, (double)total, (double)n); /* the first sample covers up to n steps */
}

static const char *scene_txt(const char *extra_time, int particles) {
    static char buf[2048];
    snprintf(buf, sizeof buf,
             "{\"schema_version\":1,\"domain\":{\"min\":-0.01,\"max\":0.01,\"cell\":0.001},"
             "\"time\":{\"steps\":3000%s},\"boundaries\":\"cpml\",\"pml\":{\"cells\":4},"
             "\"sources\":[{\"name\":\"d\",\"type\":\"current\",\"component\":\"Ez\","
             "\"position\":[0,0,0],\"waveform\":{\"type\":\"modulated_gaussian\",\"f0\":10e9,"
             "\"bandwidth\":10e9,\"amplitude\":0.001}}],"
             "\"monitors\":[{\"name\":\"m\",\"type\":\"dft_plane\",\"normal\":\"z\","
             "\"position\":0.002,\"frequencies\":[8e9,12e9]}]%s}",
             extra_time,
             particles ? ",\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1}],"
                         "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\","
                         "\"box\":{\"min\":[-0.002,-0.002,-0.002],\"max\":[0.002,0.002,0.002]},"
                         "\"density\":1e12,"
                         "\"temperature_ev\":1}]"
                       : "");
    return buf;
}

static uint32_t every_for(const char *txt, int *ok) {
    HemScene s;
    char err[256] = "";
    *ok = 0;
    if (hem_scene_parse_json(txt, &s, err, sizeof err) != 0) {
        printf("parse: %s\n", err);
        return 0;
    }
    HemFdtdSetup g;
    uint32_t n = 0;
    if (hem_fdtd_setup_build(&s, &g, err, sizeof err) == 0) {
        n = g.dft_every;
        *ok = 1;
        hem_fdtd_setup_free(&g);
    } else {
        printf("setup: %s\n", err);
    }
    hem_scene_free(&s);
    return n;
}

static void test_setup(void) {
    int ok;
    const uint32_t a = every_for(scene_txt("", 0), &ok);
    printf("auto: every %u steps\n", a);
    CHECK(ok && a > 1u && a <= HEM_DFT_DECIM_MAX);
    CHECK(every_for(scene_txt(",\"dft_decimation\":\"auto\"", 0), &ok) == a && ok);
    CHECK(every_for(scene_txt(",\"dft_decimation\":1", 0), &ok) == 1u && ok);
    CHECK(every_for(scene_txt(",\"dft_decimation\":7", 0), &ok) == 7u && ok);
    /* particles: never automatically */
    CHECK(every_for(scene_txt("", 1), &ok) == 1u && ok);
    /* bad values */
    HemScene s;
    char err[256];
    static const char *const bad[] = {",\"dft_decimation\":0", ",\"dft_decimation\":2.5",
                                      ",\"dft_decimation\":\"often\"", ",\"dft_decimation\":5000"};
    for (int i = 0; i < 4; ++i) {
        const int rc = hem_scene_parse_json(scene_txt(bad[i], 0), &s, err, sizeof err);
        CHECK(rc != 0);
        if (rc == 0) {
            hem_scene_free(&s);
        }
    }
}

int main(void) {
    RUN_TEST(test_gaussian_top);
    RUN_TEST(test_sine_top);
    RUN_TEST(test_choice);
    RUN_TEST(test_weights);
    RUN_TEST(test_setup);
    return TEST_EXIT();
}
