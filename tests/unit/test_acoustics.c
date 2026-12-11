/*
 * Linear acoustics (src/acoustics) on the CPU reference, through scenes and the world engine:
 *
 *   - signals and WAV files (read back what was written, every sample format; the RIFF/WAVE
 *     chunk rules for PCM, IEEE float and WAVE_FORMAT_EXTENSIBLE)
 *   - a point source in free field against p = rho Q'(t - r / c) / (4 pi r)
 *   - rectangular room modes against the analytic frequencies and the scheme's own dispersion
 *     relation
 *   - plane-wave reflection from absorbing and mass-spring-damper walls against the analytic
 *     reflection coefficient
 *   - a Helmholtz resonator against Rayleigh's formula with end corrections
 *   - relaxation: attenuation of a plane wave against the dispersion relation; ISO 9613-1
 *   - the speed of sound of the Mars atmosphere from the environment alone
 *   - the energy budget (closed boxes, rigid and periodic, monopole and dipole) to round-off,
 *     and the decay of a lossy medium
 *   - checkpoint / restore and repeated runs bit for bit
 *   - one tool: a heated region (a heat module coupled through c(T)) shifts a room mode by the
 *     amount a Sturm-Liouville solution predicts
 *   - set-up errors
 *
 * Tolerances come from the physics and the discretisation, stated with each check; they are
 * not to be loosened.
 */
#include "acoustics_cases.h"

#include <cJSON.h>

/* ------------------------------------------------------------------ signals and WAV */

static void test_signals(void) {
    AcSignalDef s;
    memset(&s, 0, sizeof s);
    s.kind = AC_SIG_GAUSSIAN;
    s.f = 1000.0;
    ac_signal_prepare(&s);
    CHECK_NEAR(ac_signal_value(&s, s.t0, 1e-5), 1.0, 1e-15);
    CHECK(ac_signal_value(&s, 0.0, 1e-5) < 1e-6);
    s.kind = AC_SIG_GAUSSIAN_DERIVATIVE;
    ac_signal_prepare(&s);
    CHECK_NEAR(ac_signal_value(&s, s.t0 - s.tau / sqrt(2.0), 1e-5), 1.0, 1e-12);
    s.kind = AC_SIG_RICKER;
    ac_signal_prepare(&s);
    CHECK_NEAR(ac_signal_value(&s, s.t0, 1e-5), 1.0, 1e-15);
    s.kind = AC_SIG_IMPULSE;
    s.delay = 0.0;
    CHECK(ac_signal_value(&s, 0.5e-5, 1e-5) == 1.0);
    CHECK(ac_signal_value(&s, 1.5e-5, 1e-5) == 0.0);
    s.kind = AC_SIG_NOISE;
    s.duration = 1.0;
    s.seed = 7;
    double m = 0.0, v = 0.0;
    const int n = 20000;
    for (int i = 0; i < n; ++i) {
        const double x = ac_signal_value(&s, i * 1e-5, 1e-5);
        m += x;
        v += x * x;
    }
    m /= n;
    v = v / n - m * m;
    printf("  noise: mean %.4f, standard deviation %.4f (1/3 asked)\n", m, sqrt(v));
    CHECK(fabs(m) < 0.01);
    CHECK(fabs(sqrt(v) - 1.0 / 3.0) < 0.01);
    CHECK(ac_signal_value(&s, 0.123, 1e-5) == ac_signal_value(&s, 0.123, 1e-5));
}

static void test_wav(const char *dir) {
    char path[512];
    snprintf(path, sizeof path, "%s/ac_test.wav", dir);
    const size_t n = 1000;
    float *x = (float *)malloc(2 * n * sizeof(float));
    for (size_t i = 0; i < n; ++i) {
        x[2 * i] = (float)sin(0.01 * (double)i);
        x[2 * i + 1] = (float)(0.5 * cos(0.02 * (double)i));
    }
    char err[256] = "";
    for (int pcm = 0; pcm < 2; ++pcm) {
        CHECK(ac_wav_write(path, x, n, 2, 48000.0, pcm, err, sizeof err) == 0);
        for (int ch = 0; ch < 2; ++ch) {
            float *y = NULL;
            size_t cnt = 0;
            double rate = 0.0;
            CHECK(ac_wav_read(path, ch, &y, &cnt, &rate, err, sizeof err) == 0);
            CHECK(cnt == n && rate == 48000.0);
            double e = 0.0;
            for (size_t i = 0; y && i < cnt && i < n; ++i) {
                e = fmax(e, fabs(y[i] - x[2 * i + (size_t)ch]));
            }
            CHECK(e <= (pcm ? 2.0 / 32767.0 : 0.0));
            free(y);
        }
    }
    float *y = NULL;
    size_t cnt = 0;
    double rate = 0.0;
    CHECK(ac_wav_read(path, 2, &y, &cnt, &rate, err, sizeof err) != 0); /* no third channel */
    FILE *f = fopen(path, "wb");
    if (f) {
        fputs("not a wav file", f);
        fclose(f);
    }
    CHECK(ac_wav_read(path, 0, &y, &cnt, &rate, err, sizeof err) != 0);
    /* a WAV signal through the module: the samples, resampled */
    AcSignalDef s;
    memset(&s, 0, sizeof s);
    s.kind = AC_SIG_WAV;
    s.gain = 2.0;
    CHECK(ac_wav_write(path, x, n, 2, 8000.0, 0, err, sizeof err) == 0);
    CHECK(ac_wav_read(path, 1, &s.samples, &s.nsamples, &s.rate, err, sizeof err) == 0);
    CHECK_NEAR(ac_signal_value(&s, 10.0 / 8000.0, 1e-5), 2.0 * x[21], 1e-7);
    CHECK_NEAR(ac_signal_value(&s, 10.5 / 8000.0, 1e-5), x[21] + x[23], 1e-7);
    CHECK(ac_signal_value(&s, 1.0, 1e-5) == 0.0);
    ac_signal_free(&s);
    remove(path);
    free(x);
}

static uint32_t le32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* The chunks of a written WAV against the Microsoft RIFF/WAVE rules: the RIFF size is the file
 * size less 8; 16-bit PCM has a 16-byte fmt; IEEE float has cbSize = 0 (18 bytes) and a fact
 * chunk with the sample frames; more than two channels use WAVE_FORMAT_EXTENSIBLE (40 bytes,
 * cbSize 22, the sub-format GUID of PCM or float). */
static void test_wav_header(const char *dir) {
    char path[512];
    snprintf(path, sizeof path, "%s/ac_header.wav", dir);
    enum { FRAMES = 37 };
    float x[3 * FRAMES];
    for (int i = 0; i < 3 * FRAMES; ++i) {
        x[i] = (float)(0.1 * sin(0.3 * i));
    }
    static const unsigned char guid_tail[14] = {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80,
                                                0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
    char err[256] = "";
    for (int c = 0; c < 4; ++c) {
        const int pcm = c & 1, channels = c < 2 ? 1 : 3;
        const uint32_t bytes = pcm ? 2u : 4u;
        CHECK(ac_wav_write(path, x, FRAMES, channels, 44100.0, pcm, err, sizeof err) == 0);
        unsigned char buf[1024];
        FILE *f = fopen(path, "rb");
        const size_t len = f ? fread(buf, 1, sizeof buf, f) : 0;
        if (f) {
            fclose(f);
        }
        CHECK(len > 44 && memcmp(buf, "RIFF", 4) == 0 && memcmp(buf + 8, "WAVE", 4) == 0);
        CHECK(le32(buf + 4) == len - 8);
        /* walk the chunks */
        uint32_t fmt_len = 0, fact_frames = 0, data_len = 0;
        int have_fact = 0, fmt_at = 0;
        size_t o = 12;
        while (o + 8 <= len) {
            const uint32_t cl = le32(buf + o + 4);
            if (memcmp(buf + o, "fmt ", 4) == 0) {
                fmt_len = cl;
                fmt_at = (int)o + 8;
            } else if (memcmp(buf + o, "fact", 4) == 0) {
                have_fact = 1;
                fact_frames = cl >= 4 ? le32(buf + o + 8) : 0;
            } else if (memcmp(buf + o, "data", 4) == 0) {
                data_len = cl;
            }
            o += 8u + cl + (cl & 1u);
        }
        CHECK(o == len); /* the chunks fill the file exactly */
        CHECK(data_len == FRAMES * (uint32_t)channels * bytes);
        if (fmt_at == 0) {
            CHECK(0);
            continue;
        }
        const unsigned char *fm = buf + fmt_at;
        const unsigned tag = (unsigned)(fm[0] | fm[1] << 8);
        const unsigned block = (unsigned)(fm[12] | fm[13] << 8);
        CHECK(block == (unsigned)channels * bytes);
        CHECK(le32(fm + 8) == 44100u * block);
        if (channels > 2) {
            CHECK(tag == 0xFFFEu && fmt_len == 40);
            CHECK((fm[16] | fm[17] << 8) == 22);                  /* cbSize */
            CHECK((unsigned)(fm[18] | fm[19] << 8) == bytes * 8); /* valid bits */
            CHECK((unsigned)(fm[24] | fm[25] << 8) == (pcm ? 1u : 3u));
            CHECK(memcmp(fm + 26, guid_tail, sizeof guid_tail) == 0);
        } else {
            CHECK(tag == (pcm ? 1u : 3u));
            CHECK(fmt_len == (pcm ? 16u : 18u));
            if (!pcm) {
                CHECK((fm[16] | fm[17] << 8) == 0); /* cbSize */
            }
        }
        CHECK(have_fact == !pcm);
        CHECK(pcm || fact_frames == (uint32_t)FRAMES);
        /* and it reads back */
        float *y = NULL;
        size_t cnt = 0;
        double rate = 0.0;
        CHECK(ac_wav_read(path, channels - 1, &y, &cnt, &rate, err, sizeof err) == 0);
        CHECK(cnt == (size_t)FRAMES && rate == 44100.0);
        CHECK(y && fabs(y[5] - x[5 * channels + channels - 1]) <= (pcm ? 2.0 / 32767.0 : 0.0));
        free(y);
    }
    remove(path);
}

/* ------------------------------------------------------------------ free field */

static void test_free_field(void) {
    const double e = ac_free_field_error("cpu", NULL);
    printf("  point source in free field, 1 cm cells, 60 dB down at 2 kHz: largest error %.2f %% "
           "of the peak\n",
           100.0 * e);
    /* a point source on a grid at 8 to 14 cells: O(h^2 / r^2) and the phase error of the
     * shortest waves stay below 2 % */
    CHECK(e < 0.02);
}

/* ------------------------------------------------------------------ room modes */

static void test_room_modes(void) {
    const double L[3] = {0.5, 0.4, 0.3}, h = 0.02;
    static char json[4096];
    ac_room_scene(json, sizeof json, L, h, "cpu", NULL);
    HemWorld *w = ac_must_build(json);
    if (!w) {
        return;
    }
    CHECK(ac_run(w, 0.4, 0.05) == 0);
    size_t n = 0;
    double dt = 0.0;
    double *s = ac_series(w, "ac", "mic", &n, &dt);
    const double c = ac_c0();
    static const int modes[5][3] = {{1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {0, 0, 1}, {0, 1, 1}};
    double worst = 0.0, worst_d = 0.0;
    for (int k = 0; s && k < 5; ++k) {
        const double fa = ac_mode(L, modes[k], c);
        const double fd = ac_mode_discrete(L, modes[k], c, h, dt);
        const double fm = ac_peak(s, n, dt, fa - 10.0, fa + 10.0);
        printf("  mode (%d,%d,%d): analytic %.3f Hz, scheme %.3f Hz, measured %.3f Hz\n",
               modes[k][0], modes[k][1], modes[k][2], fa, fd, fm);
        worst = fmax(worst, fabs(fm - fa) / fa);
        worst_d = fmax(worst_d, fabs(fm - fd) / fd);
    }
    printf("  room modes: within %.3f %% of the analytic, %.4f %% of the scheme's own\n",
           100.0 * worst, 100.0 * worst_d);
    CHECK(s != NULL);
    /* 2 cm cells are 25 to 50 per wavelength here: the dispersion error is below 0.3 %; the
     * measurement itself (a 0.4 s record) finds the scheme's modes to 0.02 % */
    CHECK(worst < 0.003);
    CHECK(worst_d < 2e-4);
    free(s);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ impedance walls */

static void test_reflection(void) {
    const double f[4] = {200.0, 400.0, 700.0, 1000.0};
    double mag[4];
    /* a real impedance absorbing half the energy: |R| = sqrt(1 - alpha) */
    double worst = 0.0;
    if (ac_reflection("\"type\":\"absorption\",\"absorption\":0.5", "cpu", f, 4, mag) == 0) {
        for (int k = 0; k < 4; ++k) {
            printf("  absorption 0.5 at %4.0f Hz: |R| %.4f (analytic %.4f)\n", f[k], mag[k],
                   sqrt(0.5));
            worst = fmax(worst, fabs(mag[k] - sqrt(0.5)));
        }
    } else {
        worst = INFINITY;
    }
    /* a resonant panel: mass 0.05 kg/m^2 on a spring tuned to 500 Hz, resistance rho c */
    const double M = 0.05, K = M * pow(2.0 * AC_PI * 500.0, 2.0), R = 413.0;
    char wall[256];
    snprintf(wall, sizeof wall,
             "\"type\":\"impedance\",\"resistance\":%.17g,\"mass\":%.17g,\"stiffness\":%.17g", R, M,
             K);
    double worst2 = 0.0;
    if (ac_reflection(wall, "cpu", f, 4, mag) == 0) {
        for (int k = 0; k < 4; ++k) {
            const double an = ac_impedance_r(R, M, K, f[k]);
            printf("  mass-spring-damper at %4.0f Hz: |R| %.4f (analytic %.4f)\n", f[k], mag[k],
                   an);
            worst2 = fmax(worst2, fabs(mag[k] - an));
        }
    } else {
        worst2 = INFINITY;
    }
    /* the wall's half-cell discretisation is first order in k h (0.18 at 1 kHz): |R| within
     * 0.02 */
    CHECK(worst < 0.02);
    CHECK(worst2 < 0.02);
    /* rigid and soft walls reflect everything */
    if (ac_reflection("\"type\":\"rigid\"", "cpu", f, 4, mag) == 0) {
        for (int k = 0; k < 4; ++k) {
            CHECK(fabs(mag[k] - 1.0) < 0.005);
        }
    }
    if (ac_reflection("\"type\":\"soft\"", "cpu", f, 4, mag) == 0) {
        for (int k = 0; k < 4; ++k) {
            CHECK(fabs(mag[k] - 1.0) < 0.005);
        }
    }
}

/* ------------------------------------------------------------------ Helmholtz resonator */

static void test_helmholtz(void) {
    /* a quarter model (rigid symmetry planes x = 0, y = 0): a 10 cm cube cavity in a rigid
     * shell, a 2 x 2 cm neck 4 cm long through its top, open air around it */
    static const char *json =
        "{\"schema_version\":2,\"name\":\"helmholtz\",\"domain\":{\"min\":0,\"max\":1,"
        "\"cell\":0.1},\"time\":{\"steps\":1},"
        "\"materials\":[{\"name\":\"rigid\",\"eps_r\":1},{\"name\":\"air\","
        "\"library\":\"air\"}],"
        "\"objects\":[{\"name\":\"shell\",\"type\":\"box\",\"material\":\"rigid\","
        "\"min\":[-0.06,-0.06,-0.11],\"max\":[0.06,0.06,0.04]},"
        "{\"name\":\"cavity\",\"type\":\"box\",\"material\":\"air\","
        "\"min\":[-0.05,-0.05,-0.1],\"max\":[0.05,0.05,0]},"
        "{\"name\":\"neck\",\"type\":\"box\",\"material\":\"air\","
        "\"min\":[-0.01,-0.01,-0.001],\"max\":[0.01,0.01,0.041]}],"
        "\"regions\":[{\"name\":\"r\",\"min\":[0,0,-0.18],\"max\":[0.15,0.15,0.17],"
        "\"cell\":0.005}],"
        "\"physics\":[{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"r\",\"device\":"
        "\"cpu\",\"speed_margin\":1,"
        "\"boundaries\":[{\"where\":\"xmax\",\"type\":\"cpml\",\"cells\":8},"
        "{\"where\":\"ymax\",\"type\":\"cpml\",\"cells\":8},"
        "{\"where\":\"zmin\",\"type\":\"cpml\",\"cells\":8},"
        "{\"where\":\"zmax\",\"type\":\"cpml\",\"cells\":8},"
        "{\"where\":\"xmin\",\"type\":\"symmetry\"},{\"where\":\"ymin\",\"type\":\"symmetry\"}],"
        "\"sources\":[{\"kind\":\"monopole\",\"position\":[0.0325,0.0325,-0.0725],"
        "\"flow\":1e-4,\"signal\":\"gaussian\",\"frequency\":800}],"
        "\"probes\":[{\"name\":\"in\",\"position\":[0.0225,0.0225,-0.0275]}]}]}";
    HemWorld *w = ac_must_build(json);
    if (!w) {
        return;
    }
    CHECK(ac_run(w, 0.08, 0.01) == 0);
    size_t n = 0;
    double dt = 0.0;
    double *s = ac_series(w, "ac", "in", &n, &dt);
    const double c = ac_c0(), S = 0.02 * 0.02, V = 0.1 * 0.1 * 0.1, L = 0.04;
    const double r = sqrt(S / AC_PI), Leff = L + 2.0 * 0.85 * r; /* flanged at both ends */
    const double fa = c / (2.0 * AC_PI) * sqrt(S / (V * Leff));
    const double fm = s ? ac_peak(s, n, dt, 80.0, 250.0) : 0.0;
    printf("  Helmholtz resonator: measured %.2f Hz, Rayleigh with end corrections %.2f Hz "
           "(%.2f %%)\n",
           fm, fa, 100.0 * (fm - fa) / fa);
    /* the lumped model itself is good to a few per cent for these proportions */
    CHECK(fabs(fm - fa) / fa < 0.05);
    free(s);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ relaxation */

static void test_iso9613(void) {
    /* the relaxation processes reproduce the standard's absorption over the audio band */
    const double T = 293.15, p = 101325.0, rh = 0.5, c = ac_c0(), fc = 343.2 / 0.01;
    double fr[3], eps[3];
    ac_iso9613_poles(T, p, rh, c, fc, fr, eps);
    double worst = 0.0;
    const double fs[5] = {125.0, 500.0, 1000.0, 2000.0, 4000.0};
    for (int k = 0; k < 5; ++k) {
        const double a = ac_relaxation_alpha(3, fr, eps, c, fs[k]);
        const double b = ac_iso9613_alpha(T, p, rh, fs[k]);
        worst = fmax(worst, fabs(a - b) / b);
    }
    /* ISO 9613-1 Table 1 at 20 C, 50 %: 4.66 dB/km at 1 kHz (8.686 dB per neper) */
    printf("  ISO 9613-1, 20 C, 50 %%: %.3f dB/km at 1 kHz (table: 4.66); relaxation fit within "
           "%.2f %%\n",
           8686.0 * ac_iso9613_alpha(T, p, rh, 1000.0), 100.0 * worst);
    CHECK(fabs(8686.0 * ac_iso9613_alpha(T, p, rh, 1000.0) - 4.66) < 0.05);
    CHECK(worst < 0.01);
    CHECK_NEAR(ac_absorption_impedance(0.5, 413.0), 413.0 * (1 + sqrt(0.5)) / (1 - sqrt(0.5)),
               1e-9);
    /* Paris: a matched impedance absorbs 8 (3/2 - 2 ln 2) = 0.9096 of a diffuse field, and
     * the classic maximum 0.951 is at z = 1.567 */
    CHECK(fabs(ac_random_incidence_absorption(1.0) - 8.0 * (1.5 - 2.0 * log(2.0))) < 1e-6);
    CHECK(fabs(ac_random_incidence_absorption(1.567) - 0.9512) < 1e-3);
}

static void test_relaxation(void) {
    /* a plane wave in a medium with one relaxation process; two probes 1 m apart */
    static char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"relax\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"gel\",\"eps_r\":1,\"acoustic\":{\"density\":1.2,"
             "\"sound_speed\":343,\"relaxation_frequency\":[1000],\"relaxation_strength\":"
             "[0.1]}}],"
             "\"regions\":[{\"name\":\"col\",\"min\":[0,0,0],\"max\":[4,0.01,0.01],"
             "\"cell\":0.01}],"
             "\"physics\":[{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"col\","
             "\"device\":\"cpu\",\"background\":\"gel\",\"speed_margin\":1,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"cpml\",\"cells\":30},"
             "{\"where\":\"xmax\",\"type\":\"cpml\",\"cells\":30}],"
             "\"sources\":[{\"kind\":\"plane\",\"axis\":\"x\",\"position\":[0.505,0.005,0.005],"
             "\"velocity\":1e-4,\"signal\":\"gaussian\",\"frequency\":4000}],"
             "\"probes\":[{\"name\":\"a\",\"position\":[1.005,0.005,0.005]},"
             "{\"name\":\"b\",\"position\":[2.005,0.005,0.005]}]}]}");
    HemWorld *w = ac_must_build(json);
    if (!w) {
        return;
    }
    CHECK(ac_run(w, 0.012, 2e-3) == 0);
    size_t na = 0, nb = 0;
    double dt = 0.0;
    double *a = ac_series(w, "ac", "a", &na, &dt);
    double *b = ac_series(w, "ac", "b", &nb, &dt);
    const double fr = 1000.0, eps = 0.1;
    double worst = 0.0;
    const double fs[4] = {300.0, 700.0, 1000.0, 1500.0};
    for (int k = 0; a && b && k < 4; ++k) {
        double ar, ai, br, bi;
        ac_dtft(a, na, dt, fs[k], 0, &ar, &ai);
        ac_dtft(b, nb, dt, fs[k], 0, &br, &bi);
        const double meas = log(sqrt((ar * ar + ai * ai) / (br * br + bi * bi))) / 1.0;
        const double an = ac_relaxation_alpha(1, &fr, &eps, 343.0, fs[k]);
        printf("  relaxation at %4.0f Hz: attenuation %.4f Np/m (analytic %.4f)\n", fs[k], meas,
               an);
        worst = fmax(worst, fabs(meas - an) / an);
    }
    /* exact integration of the memory variable; the grid's dispersion at 23+ cells per
     * wavelength: within 3 % */
    CHECK(a && b && worst < 0.03);
    free(a);
    free(b);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ Mars */

static void test_mars(void) {
    /* the ambient medium from the environment: Mars' composition, 610 Pa, 210 K */
    static const char *json =
        "{\"schema_version\":2,\"name\":\"mars\",\"domain\":{\"min\":0,\"max\":1,"
        "\"cell\":0.1},\"time\":{\"steps\":1},"
        "\"environment\":{\"ambient\":{\"pressure\":610,\"temperature\":210,\"composition\":"
        "{\"CO2\":0.9532,\"N2\":0.027,\"Ar\":0.016}}},"
        "\"regions\":[{\"name\":\"col\",\"min\":[0,0,0],\"max\":[3,0.01,0.01],\"cell\":0.01}],"
        "\"physics\":[{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"col\","
        "\"device\":\"cpu\",\"speed_margin\":1,"
        "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"cpml\",\"cells\":40},"
        "{\"where\":\"xmax\",\"type\":\"cpml\",\"cells\":40}],"
        "\"sources\":[{\"kind\":\"plane\",\"axis\":\"x\",\"position\":[0.705,0.005,0.005],"
        "\"velocity\":1e-4,\"signal\":\"gaussian\",\"frequency\":1500}],"
        "\"probes\":[{\"name\":\"a\",\"position\":[1.005,0.005,0.005]},"
        "{\"name\":\"b\",\"position\":[1.505,0.005,0.005]}]}]}";
    HemWorld *w = ac_must_build(json);
    if (!w) {
        return;
    }
    CHECK(ac_run(w, 0.02, 5e-3) == 0);
    size_t na = 0, nb = 0;
    double dt = 0.0;
    double *a = ac_series(w, "ac", "a", &na, &dt);
    double *b = ac_series(w, "ac", "b", &nb, &dt);
    /* the mixture: molar mass and cp averaged by mole fraction (ideal gases) */
    const double x[3] = {0.9532, 0.027, 0.016}, M[3] = {0.0440095, 0.0280134, 0.039948};
    const double g[3] = {1.289, 1.4, 5.0 / 3.0};
    double sx = 0, sm = 0, scp = 0;
    for (int k = 0; k < 3; ++k) {
        sx += x[k];
        sm += x[k] * M[k];
        scp += x[k] * g[k] * AC_R / (g[k] - 1.0);
    }
    const double cp = scp / sx, gam = cp / (cp - AC_R), Mm = sm / sx;
    const double c_an = sqrt(gam * AC_R * 210.0 / Mm);
    double c_meas = 0.0;
    if (a && b) {
        const double f = 150.0;
        double ar, ai, br, bi;
        ac_dtft(a, na, dt, f, 0, &ar, &ai);
        ac_dtft(b, nb, dt, f, 0, &br, &bi);
        double dphi = atan2(ai, ar) - atan2(bi, br);
        while (dphi < 0.0) {
            dphi += 2.0 * AC_PI;
        }
        c_meas = 2.0 * AC_PI * f * 0.5 / dphi;
    }
    void *st = ac_state(w, "ac");
    AcReport rep;
    memset(&rep, 0, sizeof rep);
    CHECK(st && ac_module_report(st, &rep) == 0);
    printf("  Mars (CO2 95 %%, 610 Pa, 210 K): sound at %.2f m/s (gas law %.2f m/s); the module "
           "holds %.2f m/s\n",
           c_meas, c_an, rep.c_max);
    CHECK(fabs(c_meas - c_an) / c_an < 0.002);
    CHECK(fabs(rep.c_max - c_an) / c_an < 1e-9);
    CHECK(fabs(rep.temperature_max - 210.0) < 1e-9);
    free(a);
    free(b);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ energy */

static double module_energy(HemWorld *w, double *in) {
    void *st = ac_state(w, "ac");
    AcReport r;
    memset(&r, 0, sizeof r);
    if (!st || ac_module_report(st, &r) != 0) {
        return NAN;
    }
    *in = r.energy_in;
    return r.energy_stored;
}

static void energy_case(const char *label, const char *bounds, const char *source) {
    static char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"energy\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.6,0.5,0.4],\"cell\":0.05}],"
             "\"physics\":[{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"r\","
             "\"device\":\"cpu\",\"boundaries\":[%s],\"sources\":[%s]}]}",
             bounds, source);
    HemWorld *w = ac_must_build(json);
    if (!w) {
        return;
    }
    double in1 = 0, in2 = 0;
    /* the sources are over (to 1e-27 of their peak) by 20 ms */
    CHECK(ac_run(w, 0.02, 1e-3) == 0);
    const double e1 = module_energy(w, &in1);
    CHECK(ac_run(w, 0.04, 1e-3) == 0);
    const double e2 = module_energy(w, &in2);
    HemModuleStats ms;
    memset(&ms, 0, sizeof ms);
    hem_world_module_stats(w, ac_find_module(w, "ac.p"), &ms);
    printf("  energy, %s: put in %.6e J, stored %.6e J then %.6e J (budget closes to %.1e)\n",
           label, in1, e1, e2, fabs(e1 - in1) / in1);
    /* the scheme's discrete energy is conserved exactly; only round-off remains */
    CHECK(in1 > 0.0 && fabs(e1 - in1) < 1e-10 * in1);
    CHECK(fabs(e2 - e1) < 1e-11 * e1);
    CHECK(fabs(in2 - in1) <= 1e-12 * in1);
    CHECK(fabs(ms.energy_lost) < 1e-10 * in1);
    hem_world_destroy(w);
}

static void test_energy(void) {
    static const char *mono = "{\"kind\":\"monopole\",\"position\":[0.17,0.22,0.13],\"flow\":"
                              "1e-3,\"signal\":\"gaussian\",\"frequency\":500}";
    static const char *dip = "{\"kind\":\"dipole\",\"axis\":\"y\",\"position\":[0.33,0.2,0.27],"
                             "\"force\":0.1,\"signal\":\"ricker\",\"frequency\":400}";
    energy_case("rigid box, monopole", "", mono);
    energy_case("rigid box, dipole", "", dip);
    energy_case("periodic box, both",
                "{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":\"xmax\",\"type\":"
                "\"periodic\"},{\"where\":\"ymin\",\"type\":\"periodic\"},{\"where\":\"ymax\","
                "\"type\":\"periodic\"}",
                "{\"kind\":\"monopole\",\"position\":[0.17,0.22,0.13],\"flow\":1e-3,\"signal\":"
                "\"gaussian\",\"frequency\":500},{\"kind\":\"dipole\",\"axis\":\"x\",\"position\":"
                "[0.42,0.3,0.27],\"force\":0.1,\"signal\":\"ricker\",\"frequency\":400}");
    /* a lossy medium (matched damping sigma = c alpha on both equations): the energy decays as
     * exp(-2 c alpha t) */
    static const char *lossy =
        "{\"schema_version\":2,\"name\":\"lossy\",\"domain\":{\"min\":0,\"max\":1,"
        "\"cell\":0.1},\"time\":{\"steps\":1},"
        "\"materials\":[{\"name\":\"m\",\"eps_r\":1,\"acoustic\":{\"density\":1.2,"
        "\"sound_speed\":340,\"attenuation\":0.05}}],"
        "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.6,0.5,0.4],\"cell\":0.05}],"
        "\"physics\":[{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"r\",\"device\":"
        "\"cpu\",\"background\":\"m\",\"sources\":[{\"kind\":\"monopole\",\"position\":"
        "[0.17,0.22,0.13],\"flow\":1e-3,\"signal\":\"gaussian\",\"frequency\":500}]}]}";
    HemWorld *w = ac_must_build(lossy);
    if (w) {
        double in = 0;
        CHECK(ac_run(w, 0.02, 1e-3) == 0);
        const double t1 = hem_world_time(w), e1 = module_energy(w, &in);
        CHECK(ac_run(w, 0.05, 1e-3) == 0);
        const double t2 = hem_world_time(w), e2 = module_energy(w, &in);
        const double want = exp(-2.0 * 340.0 * 0.05 * (t2 - t1));
        printf("  lossy medium: energy ratio %.6f over %.0f ms (exp(-2 c alpha t) %.6f)\n", e2 / e1,
               1e3 * (t2 - t1), want);
        /* the module time lags the world by under a step: the ratio within 0.5 % */
        CHECK(fabs(e2 / e1 - want) < 5e-3 * want);
        hem_world_destroy(w);
    }
}

/* ------------------------------------------------------------------ checkpoints */

static int same_series(HemWorld *a, HemWorld *b, const char *probe) {
    size_t na = 0, nb = 0;
    double dt;
    double *x = ac_series(a, "ac", probe, &na, &dt);
    double *y = ac_series(b, "ac", probe, &nb, &dt);
    const int same = x && y && na == nb && memcmp(x, y, na * sizeof(double)) == 0;
    free(x);
    free(y);
    return same;
}

static int same_field(HemWorld *a, HemWorld *b, const char *name) {
    const int fa = hem_world_find_field(a, name), fb = hem_world_find_field(b, name);
    HemFieldInfo ia, ib;
    if (fa < 0 || fb < 0 || hem_world_field_info(a, fa, &ia) != 0 ||
        hem_world_field_info(b, fb, &ib) != 0 || ia.values != ib.values) {
        return 0;
    }
    return memcmp(hem_world_field_data(a, fa), hem_world_field_data(b, fb),
                  ia.values * sizeof(float)) == 0;
}

static int same_monitor(HemWorld *a, HemWorld *b, int m) {
    double *x = NULL, *y = NULL;
    size_t nx = 0, ny = 0;
    uint32_t d[3];
    const int ok = ac_module_monitor(ac_state(a, "ac"), m, &x, &nx, d) == 0 &&
                   ac_module_monitor(ac_state(b, "ac"), m, &y, &ny, d) == 0 && nx == ny &&
                   memcmp(x, y, nx * sizeof(double)) == 0;
    free(x);
    free(y);
    return ok;
}

static void test_checkpoint(void) {
    static char json[8192];
    ac_busy_scene(json, sizeof json, "cpu");
    HemWorld *a = ac_must_build(json);
    HemWorld *b = ac_must_build(json);
    HemWorld *c = ac_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(ac_run(a, 4e-3, 7e-4) == 0);
    void *blob = NULL;
    size_t size = 0;
    CHECK(hem_world_save_memory(a, &blob, &size) == 0);
    CHECK(ac_run(a, 9e-3, 7e-4) == 0);
    CHECK(hem_world_load_memory(b, blob, size) == 0);
    CHECK(ac_run(b, 9e-3, 7e-4) == 0);
    CHECK(ac_run(c, 9e-3, 7e-4) == 0);
    const int bit = same_field(a, b, "ac.p") && same_field(a, b, "ac.v") &&
                    same_field(a, b, "ac.spl") && same_series(a, b, "a") &&
                    same_series(a, b, "b") && same_monitor(a, b, 0) && same_monitor(a, b, 1);
    const int repeat = same_field(a, c, "ac.p") && same_series(a, c, "a") && same_monitor(a, c, 0);
    printf("  checkpoint / restore bit for bit: %s; a repeated run: %s\n", bit ? "yes" : "no",
           repeat ? "the same" : "different");
    CHECK(bit);
    CHECK(repeat);
    /* a damaged blob is refused and changes nothing */
    if (blob && size > 100) {
        unsigned char *bad = (unsigned char *)malloc(size);
        memcpy(bad, blob, size);
        bad[size / 2] ^= 0x5a;
        CHECK(hem_world_load_memory(b, bad, size) != 0);
        CHECK(same_field(a, b, "ac.p"));
        free(bad);
    }
    /* the maps hold something sensible */
    double *m = NULL;
    size_t nm = 0;
    uint32_t d[3];
    CHECK(ac_module_monitor(ac_state(a, "ac"), 1, &m, &nm, d) == 0);
    double lmax = -1e9;
    for (size_t i = 0; m && i < nm; ++i) {
        lmax = fmax(lmax, m[i]);
    }
    printf("  loudest Leq of the volume map: %.1f dB\n", lmax);
    CHECK(lmax > 40.0 && lmax < 200.0);
    free(m);
    hem_world_free(blob);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

/* ------------------------------------------------------------------ heat -> acoustics */

/* Lowest mu of -(T g')' + kx^2 T g = mu g on [0, Ly], g' = 0 at both ends (finite volumes,
 * inverse iteration). */
static double sturm_liouville(double Ly, double y_hot, double T_hot, double T_cold, double kx) {
    const int n = 4000;
    const double h = Ly / n;
    double *a = (double *)calloc(4 * (size_t)n, sizeof(double));
    double *d = a + n, *g = d + n, *r = g + n;
    for (int i = 0; i < n; ++i) {
        const double y = (i + 0.5) * h;
        const double T = y < y_hot ? T_hot : T_cold;
        d[i] = kx * kx * T;
        g[i] = 1.0;
    }
    /* face conductances: harmonic means of the cells' T */
    for (int i = 0; i + 1 < n; ++i) {
        const double ya = (i + 0.5) * h, yb = (i + 1.5) * h;
        const double t0 = ya < y_hot ? T_hot : T_cold, t1 = yb < y_hot ? T_hot : T_cold;
        a[i] = 2.0 / (1.0 / t0 + 1.0 / t1) / (h * h);
        d[i] += a[i];
        d[i + 1] += a[i];
    }
    double mu = 0.0;
    for (int it = 0; it < 200; ++it) {
        /* solve (A) x = g by the Thomas algorithm (A is diagonally dominant) */
        double *cp = r;
        double prev_c = 0.0, prev_x = 0.0;
        for (int i = 0; i < n; ++i) {
            const double lo = i > 0 ? -a[i - 1] : 0.0;
            const double up = i + 1 < n ? -a[i] : 0.0;
            const double den = d[i] - lo * prev_c;
            cp[i] = up / den;
            g[i] = (g[i] - lo * prev_x) / den;
            prev_c = cp[i];
            prev_x = g[i];
        }
        for (int i = n - 2; i >= 0; --i) {
            g[i] -= cp[i] * g[i + 1];
        }
        double num = 0.0, den = 0.0, norm = 0.0;
        for (int i = 0; i < n; ++i) {
            double ag = d[i] * g[i];
            ag -= i > 0 ? a[i - 1] * g[i - 1] : 0.0;
            ag -= i + 1 < n ? a[i] * g[i + 1] : 0.0;
            num += g[i] * ag;
            den += g[i] * g[i];
        }
        mu = num / den;
        norm = sqrt(den);
        for (int i = 0; i < n; ++i) {
            g[i] /= norm;
        }
    }
    free(a);
    return mu;
}

static double heated_mode(double T_hot, double *dt_out) {
    static char json[8192];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"heated\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"regions\":[{\"name\":\"room\",\"min\":[0,0,0],\"max\":[0.5,0.2,0.02],"
             "\"cell\":0.02},{\"name\":\"hot\",\"min\":[0,0,0],\"max\":[0.5,0.1,0.02],"
             "\"cell\":0.02}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"hot\","
             "\"background\":\"air\",\"initial_temperature\":%.17g,\"device\":\"cpu\"},"
             "{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"room\",\"device\":\"cpu\","
             "\"speed_margin\":1.2,\"temperature\":293.15,"
             "\"sources\":[{\"kind\":\"plane\",\"axis\":\"x\",\"position\":[0.05,0.1,0.01],"
             "\"velocity\":1e-4,\"signal\":\"gaussian\",\"frequency\":1200}],"
             "\"probes\":[{\"name\":\"mic\",\"position\":[0.01,0.05,0.01]}]}],"
             "\"couplings\":[{\"from\":\"heat.T\",\"to\":\"ac.temperature\",\"fill\":293.15}]}",
             T_hot);
    HemWorld *w = ac_must_build(json);
    if (!w) {
        return NAN;
    }
    double f = NAN;
    if (ac_run(w, 0.5, 1e-2) == 0) {
        size_t n = 0;
        double dt = 0.0;
        double *s = ac_series(w, "ac", "mic", &n, &dt);
        f = s ? ac_peak(s, n, dt, 320.0, 380.0) : NAN;
        *dt_out = dt;
        void *st = ac_state(w, "ac");
        AcReport r;
        memset(&r, 0, sizeof r);
        if (st && ac_module_report(st, &r) == 0) {
            CHECK(fabs(r.temperature_max - fmax(T_hot, 293.15)) < 1e-3);
        }
        free(s);
    }
    hem_world_destroy(w);
    return f;
}

static void test_heat_coupling(void) {
    /* half of a rigid duct heated to 330 K by a heat module; its T reaches the acoustics
     * module through a coupling, and the first longitudinal mode rises */
    double dt0 = 0, dt1 = 0;
    const double f0 = heated_mode(293.15, &dt0);
    const double f1 = heated_mode(330.0, &dt1);
    const double c0 = ac_c0(), Lx = 0.5, kx = AC_PI / Lx;
    /* rho = p M / (R T) and K = gamma p: the mode of -div(T grad p) = (w^2 T0 / c0^2) p */
    const double mu0 = sturm_liouville(0.2, 0.1, 293.15, 293.15, kx);
    const double mu1 = sturm_liouville(0.2, 0.1, 330.0, 293.15, kx);
    const double p0 = c0 / (2.0 * AC_PI) * sqrt(mu0 / AC_T0);
    const double p1 = c0 / (2.0 * AC_PI) * sqrt(mu1 / AC_T0);
    printf("  heated duct: mode %.3f Hz -> %.3f Hz (shift %.3f Hz); predicted %.3f -> %.3f Hz "
           "(shift %.3f Hz)\n",
           f0, f1, f1 - f0, p0, p1, p1 - p0);
    /* the shift within 1.5 % of the prediction: both runs share the grid's dispersion */
    CHECK(fabs((f1 - f0) - (p1 - p0)) < 0.015 * (p1 - p0));
    CHECK(fabs(f0 - p0) / p0 < 0.002);
}

/* ------------------------------------------------------------------ errors */

static void refuse(const char *what, const char *physics_extra, const char *expect) {
    static char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"bad\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"rigid\",\"eps_r\":1}],"
             "\"objects\":[{\"name\":\"wall\",\"type\":\"box\",\"material\":\"rigid\","
             "\"min\":[0.4,0.4,0.4],\"max\":[0.6,0.6,0.6]}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[1,1,1],\"cell\":0.1}],"
             "\"physics\":[{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"r\"%s}]}",
             physics_extra);
    char err[1024] = "";
    HemWorld *w = ac_build(json, err, sizeof err);
    const int ok = w == NULL && strstr(err, expect) != NULL;
    if (!ok) {
        printf("  %s: %s (wanted '%s')\n", what, w ? "accepted" : err, expect);
    }
    CHECK(ok);
    hem_world_destroy(w);
}

static void test_errors(void) {
    refuse("source outside", ",\"sources\":[{\"kind\":\"monopole\",\"position\":[2,0,0]}]",
           "outside the region");
    refuse("source in a wall", ",\"sources\":[{\"kind\":\"monopole\",\"position\":[0.5,0.5,0.5]}]",
           "touches no cell");
    refuse("probe in a wall", ",\"probes\":[{\"name\":\"p\",\"position\":[0.5,0.5,0.5]}]",
           "inside a wall");
    refuse("periodic on one side", ",\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"}]",
           "periodic");
    refuse("CPML too thick", ",\"boundaries\":[{\"where\":\"all\",\"type\":\"cpml\",\"cells\":5}]",
           "fill the region");
    refuse("unknown background", ",\"background\":\"unobtainium\"", "no material");
    refuse("no medium", ",\"background\":\"none\"", "carries sound");
    refuse("time step too long", ",\"time_step\":1", "stability limit");
    refuse("coupling missing", ",\"temperature_source\":\"coupling\"", "no coupling");
    refuse("environment missing", ",\"temperature_source\":\"environment\"", "environment");
    refuse("wav missing",
           ",\"sources\":[{\"kind\":\"monopole\",\"position\":[0.1,0.1,0.1],"
           "\"signal\":\"wav\",\"file\":\"no/such/file.wav\"}]",
           "cannot open");
    refuse("units", ",\"units\":{\"length\":1e-3}", "SI");
    refuse("dft without frequencies", ",\"monitors\":[{\"name\":\"m\",\"kind\":\"dft\"}]",
           "frequencies");
}

/* ------------------------------------------------------------------ examples */

static void test_examples(const char *dir) {
    static const char *const files[] = {"world/acoustics_room.json", "world/acoustics_mars.json",
                                        "world/acoustics_heated_duct.json"};
    for (size_t i = 0; dir && i < sizeof files / sizeof files[0]; ++i) {
        char path[1024], err[1024] = "";
        snprintf(path, sizeof path, "%s/%s", dir, files[i]);
        /* on the CPU: unit tests keep the GPU driver out of their leak checks */
        char *text = NULL;
        FILE *f = fopen(path, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            const long len = ftell(f);
            fseek(f, 0, SEEK_SET);
            text = (char *)calloc((size_t)(len > 0 ? len : 0) + 1, 1);
            if (text && len > 0 && fread(text, 1, (size_t)len, f) != (size_t)len) {
                text[0] = '\0';
            }
            fclose(f);
        }
        cJSON *doc = text ? cJSON_Parse(text) : NULL;
        free(text);
        cJSON *ph;
        cJSON_ArrayForEach(ph, cJSON_GetObjectItemCaseSensitive(doc, "physics")) {
            const cJSON *kind = cJSON_GetObjectItemCaseSensitive(ph, "kind");
            if (cJSON_IsString(kind) && strcmp(kind->valuestring, "acoustics") == 0) {
                cJSON_DeleteItemFromObjectCaseSensitive(ph, "device");
                cJSON_AddStringToObject(ph, "device", "cpu");
            }
        }
        char *json = doc ? cJSON_PrintUnformatted(doc) : NULL;
        cJSON_Delete(doc);
        HemScene s;
        const int loaded = json && hem_scene_parse_json(json, &s, err, sizeof err) == 0;
        free(json);
        if (!loaded) {
            printf("  %s: %s\n", files[i], err);
        }
        CHECK(loaded);
        if (!loaded) {
            continue;
        }
        HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
        hem_scene_free(&s);
        if (!w) {
            printf("  %s: %s\n", files[i], err);
        }
        CHECK(w != NULL);
        CHECK(w && ac_run(w, 1e-3, 1e-3) == 0);
        hem_world_destroy(w);
    }
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    const char *examples = argc > 2 ? argv[2] : NULL;
    RUN_TEST(test_signals);
    test_wav(dir);
    printf("[ -- ] test_wav\n");
    test_wav_header(dir);
    printf("[ -- ] test_wav_header\n");
    RUN_TEST(test_iso9613);
    RUN_TEST(test_free_field);
    RUN_TEST(test_room_modes);
    RUN_TEST(test_reflection);
    RUN_TEST(test_relaxation);
    RUN_TEST(test_mars);
    RUN_TEST(test_energy);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_heat_coupling);
    RUN_TEST(test_helmholtz);
    RUN_TEST(test_errors);
    test_examples(examples);
    printf("[ -- ] test_examples\n");
    return TEST_EXIT();
}
