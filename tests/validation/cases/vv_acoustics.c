/*
 * V&V report cases: acoustics. Room-acoustic measures (ISO 3382-1/-2) on synthetic decays
 * with known answers, the band filters against IEC 61260-1:2014, Sabine and Eyring (ISO 354),
 * room modes on three grids (order of accuracy) and a reverberant room. The authoritative
 * ctests are unit.acoustics_room and unit.acoustics.
 */
#include "acoustics_cases.h"
#include "validation/vv.h"

#include "acoustics/acoustics_room.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* x_i = 10^(-3 t / T60), t = (i + 1) / fs: a pure exponential energy decay of T60. */
static double *pure_decay(double t60, double fs, double len, size_t *n) {
    *n = (size_t)(len * fs);
    double *x = (double *)malloc(*n * sizeof(double));
    for (size_t i = 0; x && i < *n; ++i) {
        x[i] = pow(10.0, -3.0 * (double)(i + 1) / fs / t60);
    }
    return x;
}

/* The same decay times gaussian noise from a fixed linear congruential sequence (Box-Muller),
 * so the case is reproducible on every platform. */
static double *noise_decay(double t60, double fs, double len, size_t *n) {
    double *x = pure_decay(t60, fs, len, n);
    unsigned long long st = 0x2545F4914F6CDD1DULL;
    for (size_t i = 0; x && i < *n; ++i) {
        st = st * 6364136223846793005ULL + 1442695040888963407ULL;
        const double u1 = ((double)(st >> 11) + 0.5) / 9007199254740992.0;
        st = st * 6364136223846793005ULL + 1442695040888963407ULL;
        const double u2 = (double)(st >> 11) / 9007199254740992.0;
        x[i] *= sqrt(-2.0 * log(u1)) * cos(2.0 * AC_PI * u2);
    }
    return x;
}

static int run_decay(const VvContext *ctx, VvResult *r) {
    (void)ctx;
    const double fs = 48000.0, t60 = 0.8, len = 1.5;
    size_t n = 0;
    double *x = pure_decay(t60, fs, len, &n);
    AcRoomMetrics m;
    if (!x || ac_room_metrics(x, n, 1.0 / fs, 0.0, 1, &m) != 0) {
        free(x);
        return vv_error(r, "metrics of the exponential decay failed");
    }
    const double k = 6.0 * log(10.0) / t60; /* energy decay rate, 1/s */
    const double d50 = 1.0 - exp(-k * 0.05), c80 = 10.0 * log10(exp(k * 0.08) - 1.0);
    const char *ctest = "unit.acoustics_room tolerance: least-squares fit over a sampled curve";
    vv_check(r, "EDT of an exponential decay", "s", m.edt, t60, VV_ERR_REL, 0.005, ctest);
    vv_check(r, "T20 of an exponential decay", "s", m.t20, t60, VV_ERR_REL, 0.005, ctest);
    vv_check(r, "T30 of an exponential decay", "s", m.t30, t60, VV_ERR_REL, 0.005, ctest);
    vv_check(r, "D50", "1", m.d50, d50, VV_ERR_ABS, 2e-3, "unit.acoustics_room; sampling at fs");
    vv_check(r, "C80", "dB", m.c80, c80, VV_ERR_ABS, 0.02, "unit.acoustics_room; sampling at fs");
    vv_check(r, "centre time Ts", "s", m.ts, 1.0 / k, VV_ERR_ABS, 1e-3,
             "unit.acoustics_room; sampling at fs");
    /* Schroeder's curve against its closed form for a finite record:
     * L(t) = 10 log10((e^{-kt} - e^{-kT}) / (1 - e^{-kT})) */
    double *edc = (double *)malloc(n * sizeof(double));
    if (edc) {
        ac_schroeder(x, n, 0, edc);
        enum { NP = 120 };
        double tx[NP], got[NP], want[NP];
        const double T = (double)n / fs;
        for (int i = 0; i < NP; ++i) {
            const size_t j = (size_t)((double)i / NP * 1.0 * fs); /* the first second */
            const double t = (double)j / fs;
            tx[i] = t;
            got[i] = edc[j];
            want[i] = 10.0 * log10((exp(-k * t) - exp(-k * T)) / (1.0 - exp(-k * T)));
        }
        vv_series(r, "Schroeder decay curve of an exponential decay", "t (s)", "level (dB)", tx,
                  got, want, NP, 1);
        vv_check(r, "Schroeder curve, largest difference over the first second", "dB",
                 vv_max_abs(got, want, NP), 0.0, VV_ERR_ABS, 0.05,
                 "sampling of the integral: 1/fs steps are 0.04 % of T60 (HEM bound)");
        free(edc);
    }
    free(x);
    /* noise under the decay, in octave bands */
    x = noise_decay(t60, fs, 2.0, &n);
    static const double bands[4] = {125.0, 500.0, 1000.0, 4000.0};
    for (int b = 0; x && b < 4; ++b) {
        if (ac_room_metrics(x, n, 1.0 / fs, bands[b], 1, &m) != 0) {
            free(x);
            return vv_error(r, "band metrics failed at %g Hz", bands[b]);
        }
        char q[112];
        snprintf(q, sizeof q, "T30 of a noise decay, %g Hz octave (%.2f to %.2f Hz)", bands[b],
                 m.lo, m.hi);
        vv_check(r, q, "s", m.t30, t60, VV_ERR_REL, 0.05,
                 "unit.acoustics_room: one noise record fluctuates by a few per cent");
    }
    free(x);
    vv_note(r, "ISO 3382-1 evaluation ranges: EDT 0 to -10 dB, T20 -5 to -25 dB, T30 -5 to -35 dB, "
               "C50/C80 and D50 at 50/80 ms, centre time as the first moment of the energy.");
    return 0;
}

/* |H(f)| of the zero-phase band filter, from its response to an impulse in the middle of a
 * long record. */
static double band_gain(const double *y, size_t n, double fs, double f) {
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double ph = 2.0 * AC_PI * f * ((double)i - (double)(n / 2)) / fs;
        re += y[i] * cos(ph);
        im -= y[i] * sin(ph);
    }
    return sqrt(re * re + im * im);
}

static int run_filters(const VvContext *ctx, VvResult *r) {
    (void)ctx;
    const double G = pow(10.0, 0.3);
    const char *exact =
        "the base-ten definition f_m = 1000 G^(x/b), G = 10^(3/10) (double rounding)";
    /* the mid-band frequencies HEM uses for the ISO 266 nominal ones */
    static const double oct[10] = {31.5, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
    for (int i = 0; i < 10; ++i) {
        char q[112];
        snprintf(q, sizeof q, "octave mid-band frequency, nominal %g Hz", oct[i]);
        vv_check(r, q, "Hz", ac_band_midband(oct[i], 1), 1000.0 * pow(G, i - 5.0), VV_ERR_REL,
                 1e-12, exact);
    }
    static const double third[6] = {20, 25, 31.5, 1000, 1250, 20000};
    static const int third_x[6] = {-17, -16, -15, 0, 1, 13};
    for (int i = 0; i < 6; ++i) {
        char q[112];
        snprintf(q, sizeof q, "one-third-octave mid-band frequency, nominal %g Hz", third[i]);
        vv_check(r, q, "Hz", ac_band_midband(third[i], 3), 1000.0 * pow(G, third_x[i] / 3.0),
                 VV_ERR_REL, 1e-12, exact);
    }
    /* the relative attenuation of the 1 kHz octave and one-third-octave filters against the
     * normalised frequency Omega = f / f_m */
    const double fs = 48000.0;
    const size_t n = 1u << 16;
    double *x = (double *)calloc(2 * n, sizeof(double));
    if (!x) {
        return vv_error(r, "out of memory");
    }
    double *y = x + n;
    x[n / 2] = 1.0;
    for (int b = 1; b <= 3; b += 2) {
        const double half = pow(G, 1.0 / (2.0 * b));
        const double fm = 1000.0;
        if (ac_band_filter(x, n, 1.0 / fs, fm / half, fm * half, y) != 0) {
            free(x);
            return vv_error(r, "band filter refused");
        }
        enum { NO = 41 };
        double om[NO], att[NO];
        const double g0 = band_gain(y, n, fs, fm);
        for (int i = 0; i < NO; ++i) {
            /* Omega from G^-2 to G^2 for octaves, G^(-2/3) to G^(2/3) for third octaves */
            const double e = (-2.0 + 4.0 * i / (NO - 1)) / b;
            om[i] = pow(G, e);
            att[i] = -20.0 * log10(band_gain(y, n, fs, fm * om[i]) / g0);
        }
        char name[112];
        snprintf(name, sizeof name, "relative attenuation of the 1 kHz %s filter",
                 b == 1 ? "octave" : "one-third-octave");
        VvSeries *s = vv_series(r, name, "Omega = f / f_m", "relative attenuation (dB)", om, att,
                                NULL, NO, 0);
        if (s) {
            s->log_x = 1;
        }
        /* the class 1 acceptance limits at each limit frequency, both sides */
        static const double rel[9] = {0.0, 0.125, 0.25, 0.375, 0.5, 1.0, 2.0, 3.0, 4.0};
        static const double lower[9] = {-0.4, -0.5, -0.7, -1.4, -5.3, -1e9, -1e9, -1e9, -1e9};
        static const double upper[9] = {0.4, 0.4, 0.4, 0.4, -1.2, -16.6, -40.5, -60.0, -70.0};
        const char *mask = "IEC 61260-1:2014 class 1 (Table 1; values as reproduced in pyfar's "
                           "fractional_octave_filter_tolerance)";
        for (int i = 0; i < 9; ++i) {
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                if (i == 0 && sgn < 0) {
                    continue;
                }
                const double f = fm * pow(G, sgn * rel[i] / b);
                const double gdb = 20.0 * log10(band_gain(y, n, fs, f) / g0 + 1e-300);
                char q[112];
                snprintf(q, sizeof q, "%s, gain at Omega = G^(%+.3f/%d)",
                         b == 1 ? "octave" : "one-third octave", sgn * rel[i], b);
                vv_check_range(r, q, "dB", gdb, 0.0, lower[i] < -1e8 ? -INFINITY : lower[i],
                               upper[i], mask);
            }
        }
        /* the normalised effective bandwidth: integral of |H|^2 df over the nominal width */
        double *re = (double *)malloc(2 * n * sizeof(double));
        double bw = NAN;
        if (re) {
            double *im = re + n;
            memcpy(re, y, n * sizeof(double));
            memset(im, 0, n * sizeof(double));
            if (ac_fft(re, im, n, -1) == 0) {
                double num = 0.0;
                for (size_t k = 1; k < n / 2; ++k) {
                    num += (re[k] * re[k] + im[k] * im[k]) / (g0 * g0) * fs / (double)n;
                }
                bw = num / (fm * half - fm / half);
            }
            free(re);
        }
        char q[112];
        snprintf(q, sizeof q, "%s, normalised effective bandwidth",
                 b == 1 ? "octave" : "one-third octave");
        vv_check(r, q, "dB", 10.0 * log10(bw), 0.0, VV_ERR_ABS, 0.2,
                 "unit.acoustics_room (the design gives about 0.05 dB)");
    }
    free(x);
    vv_note(r, "Sixth-order Butterworth band-pass run forwards and backwards, 3 dB down at the "
               "band edges. Before v1.7 the filters failed class 1: at 1 kHz the octave filter "
               "was 10.3 dB down one octave away and the one-third-octave filter 1.7 dB down one "
               "band away, with 3.06 times the nominal band energy.");
    return 0;
}

static int run_sabine(const VvContext *ctx, VvResult *r) {
    (void)ctx;
    const double V = 200.0, S = 210.0, c = 343.0;
    const char *closed = "closed form, double rounding";
    vv_check(r, "Sabine T for V 200 m^3, S 210 m^2, alpha 0.2", "s", ac_sabine(V, S, 0.2, c, 0.0),
             24.0 * log(10.0) * V / (c * S * 0.2), VV_ERR_REL, 1e-12, closed);
    vv_check(r, "Eyring T for the same room", "s", ac_eyring(V, S, 0.2, c, 0.0),
             24.0 * log(10.0) * V / (-c * S * log(1.0 - 0.2)), VV_ERR_REL, 1e-12, closed);
    /* ISO 354: A = 55.3 V / (c T) recovers the equivalent absorption area S alpha */
    const double T = ac_sabine(V, S, 0.2, c, 0.0);
    vv_check(r, "ISO 354 equivalent absorption area from Sabine's T", "m^2", 55.3 * V / (c * T),
             S * 0.2, VV_ERR_REL, 1e-3, "ISO 354 rounds 24 ln 10 = 55.26 to 55.3 (0.07 %)");
    const double a = 1e-3;
    vv_check(r, "Eyring tends to Sabine as alpha -> 0 (alpha 0.001)", "s",
             ac_eyring(V, S, a, c, 0.0), ac_sabine(V, S, a, c, 0.0), VV_ERR_REL, 1e-3,
             "-ln(1 - a) = a (1 + a/2 + ...): relative difference a/2");
    /* air absorption: 4 m V in the denominator (m in Np/m of pressure, so 8 m V in energy) */
    const double m = 0.001;
    vv_check(r, "Sabine with air absorption m 0.001 Np/m", "s", ac_sabine(V, S, 0.2, c, m),
             24.0 * log(10.0) * V / (c * (S * 0.2 + 8.0 * m * V)), VV_ERR_REL, 1e-12, closed);
    return 0;
}

/* The (1,1,0) mode of a rigid 0.5 x 0.4 x 0.3 m room on three grids. */
static int run_modes(const VvContext *ctx, VvResult *r) {
    const double L[3] = {0.5, 0.4, 0.3};
    const int quick = ctx->level == VV_QUICK;
    const double hs[3] = {0.0125, 0.025, 0.05};
    const int lmn[3] = {1, 1, 0};
    const double c = ac_c0(), fa = ac_mode(L, lmn, c);
    double phi[3] = {NAN, NAN, NAN};
    const int ng = quick ? 1 : 3;
    static char json[4096];
    for (int g = 0; g < ng; ++g) {
        const double h = quick ? 0.025 : hs[g];
        vv_progress(ctx, "room modes on %g mm cells", h * 1e3);
        ac_room_scene(json, sizeof json, L, h, ctx->use_gpu ? "gpu" : "cpu", NULL);
        char err[1024] = "";
        HemWorld *w = ac_build(json, err, sizeof err);
        if (!w) {
            return vv_error(r, "world refused: %s", err);
        }
        if (ac_run(w, 1.0, 0.05) != 0) {
            hem_world_destroy(w);
            return vv_error(r, "run failed");
        }
        size_t n = 0;
        double dt = 0.0;
        double *s = ac_series(w, "ac", "mic", &n, &dt);
        hem_world_destroy(w);
        if (!s) {
            return vv_error(r, "no probe series");
        }
        const double fm = ac_peak(s, n, dt, fa - 10.0, fa + 10.0);
        const double fd = ac_mode_discrete(L, lmn, c, h, dt);
        free(s);
        phi[g] = fm;
        char q[112];
        snprintf(q, sizeof q, "(1,1,0) mode on %g mm cells against the scheme's own", h * 1e3);
        vv_check(r, q, "Hz", fm, fd, VV_ERR_REL, 2e-4,
                 "unit.acoustics: the measurement finds the scheme's modes to 0.02 %");
        snprintf(q, sizeof q, "(1,1,0) mode on %g mm cells against the continuum", h * 1e3);
        const double kh = 2.0 * AC_PI * fa / c * h;
        vv_check(r, q, "Hz", fm, fa, VV_ERR_REL, kh * kh / 12.0,
                 "twice the leading dispersion term (k h)^2 / 24 of the second-order scheme");
    }
    if (!quick) {
        VvStudy *st = vv_study(r, "(1,1,0) mode frequency", "Hz", hs, phi, 3, fa, 2.0, 1.7,
                               "second-order leapfrog scheme; the heat ctests' bound (ratio "
                               "> 3.3 on halving, p > 1.7)");
        if (st) {
            snprintf(st->h_label, sizeof st->h_label, "cell (mm)");
            st->h_scale = 1e3;
            if (st->gci.ok) {
                vv_validation(r, "(1,1,0) mode frequency", "Hz", phi[0], fa,
                              st->gci.gci21 * fabs(phi[0]) / 1.25, 0.0, 0.0,
                              "GCI fine / 1.25 (Celik 2008; standard uncertainty)");
            }
        }
    }
    return 0;
}

static int run_reverberant(const VvContext *ctx, VvResult *r) {
    const double L[3] = {2.0, 1.6, 1.2}, h = 0.04, alpha_n = 0.1;
    static char json[4096];
    char extra[256];
    snprintf(extra, sizeof extra,
             ",\"boundaries\":[{\"where\":\"all\",\"type\":\"absorption\",\"absorption\":%g}]",
             alpha_n);
    ac_room_scene(json, sizeof json, L, h, ctx->use_gpu ? "gpu" : "cpu", extra);
    char err[1024] = "";
    HemWorld *w = ac_build(json, err, sizeof err);
    if (!w) {
        return vv_error(r, "world refused: %s", err);
    }
    if (ac_run(w, 0.45, 0.05) != 0) {
        hem_world_destroy(w);
        return vv_error(r, "run failed");
    }
    size_t n = 0;
    double dt = 0.0;
    double *s = ac_series(w, "ac", "mic", &n, &dt);
    hem_world_destroy(w);
    AcRoomMetrics m;
    if (!s || ac_room_metrics(s, n, dt, 500.0, 1, &m) != 0) {
        free(s);
        return vv_error(r, "no metrics");
    }
    free(s);
    const double V = L[0] * L[1] * L[2];
    const double S = 2.0 * (L[0] * L[1] + L[0] * L[2] + L[1] * L[2]);
    const double z = (1.0 + sqrt(1.0 - alpha_n)) / (1.0 - sqrt(1.0 - alpha_n));
    const double a = ac_random_incidence_absorption(z);
    const double te = ac_eyring(V, S, a, ac_c0(), 0.0);
    vv_check(r, "500 Hz octave T20 against Eyring", "s", m.t20, te, VV_ERR_REL, 0.15,
             "unit.acoustics_room: a rectangular room is not perfectly diffuse (about 15 %)");
    vv_note(r,
            "T30 %.3f s, EDT %.3f s, Sabine %.3f s; random-incidence absorption %.3f from the "
            "normal-incidence %.2f (Paris).",
            m.t30, m.edt, ac_sabine(V, S, a, ac_c0(), 0.0), a, alpha_n);
    return 0;
}

const VvCase vv_cases_acoustics[] = {
    {.id = "acoustics.iso3382_decay",
     .title = "Room-acoustic measures of synthetic decays with known answers",
     .domain = "Acoustics",
     .standard = "ISO 3382-1",
     .clause = "decay curves by backward integration; EDT, T20, T30, C50, C80, D50, Ts",
     .reference = "closed forms for an exponential energy decay e^{-kt}, k = 6 ln10 / T60",
     .quantity = "EDT, T20, T30, D50, C80, Ts; the Schroeder curve (FSV); band T30",
     .tolerance = "0.5 % on decay times, 5 % with noise (one record), as in unit.acoustics_room",
     .grids = "none (48 kHz synthetic records)",
     .ctest = "unit.acoustics_room",
     .quick = 1,
     .run = run_decay},
    {.id = "acoustics.iec61260_filters",
     .title = "Octave and one-third-octave band filters",
     .domain = "Acoustics",
     .standard = "IEC 61260-1",
     .clause = "base-ten mid-band frequencies and band edges; relative attenuation vs Omega",
     .reference = "IEC 61260-1:2014 definitions (G = 10^(3/10)); ISO 266 nominal frequencies",
     .quantity = "mid-band frequencies; gain at every class 1 limit frequency; effective "
                 "bandwidth",
     .tolerance = "frequencies to double rounding; the class 1 acceptance limits (values as "
                  "reproduced in pyfar); effective bandwidth within 0.2 dB",
     .grids = "none (impulse response at 48 kHz, 65536 samples)",
     .ctest = "unit.acoustics_room",
     .quick = 1,
     .run = run_filters},
    {.id = "acoustics.sabine_eyring",
     .title = "Sabine, Eyring and the ISO 354 absorption area",
     .domain = "Acoustics",
     .standard = "ISO 354",
     .clause = "equivalent sound absorption area A = 55.3 V / (c T)",
     .reference = "Sabine's and Eyring's formulas",
     .quantity = "reverberation times; A from T",
     .tolerance = "double rounding; 0.1 % for the rounded constant 55.3",
     .grids = "none",
     .ctest = "unit.acoustics_room",
     .quick = 1,
     .run = run_sabine},
    {.id = "acoustics.room_modes",
     .title = "Rigid rectangular room: (1,1,0) mode on three grids",
     .domain = "Acoustics",
     .standard = "ASME V&V 20",
     .clause = "code verification by the observed order of accuracy (applied to acoustics)",
     .reference = "f = c/2 sqrt((l/Lx)^2 + (m/Ly)^2 + (n/Lz)^2) and the leapfrog dispersion",
     .quantity = "mode frequency from a 1 s probe record",
     .tolerance = "0.02 % against the scheme's own mode (measurement); order >= 1.7",
     .grids = "quick: 25 mm; full: 12.5, 25, 50 mm",
     .ctest = "unit.acoustics",
     .quick = 1,
     .gpu = 1,
     .run = run_modes},
    {.id = "acoustics.reverberant_room",
     .title = "Reverberant room against Eyring",
     .domain = "Acoustics",
     .standard = "ISO 3382-2",
     .clause = "reverberation time T20 in an ordinary room (engineering method)",
     .reference = "Eyring's formula with Paris' random-incidence absorption",
     .quantity = "500 Hz octave T20",
     .tolerance = "15 %: a rectangular room is not perfectly diffuse (unit.acoustics_room)",
     .grids = "40 mm cells, 2.0 x 1.6 x 1.2 m",
     .ctest = "unit.acoustics_room",
     .quick = 0,
     .gpu = 1,
     .run = run_reverberant},
};

const int vv_cases_acoustics_count =
    (int)(sizeof vv_cases_acoustics / sizeof vv_cases_acoustics[0]);
