/*
 * Acoustics cases shared by the CPU tests (tests/unit/test_acoustics.c) and the GPU tests
 * (tests/gpu/test_gpu_acoustics.c): scenes run through the world engine, the analytic
 * solutions they are checked against, and spectral analysis of probe series. Each case takes
 * the device ("cpu" or "gpu").
 */
#ifndef HEM_TEST_ACOUSTICS_CASES_H
#define HEM_TEST_ACOUSTICS_CASES_H

#include "hem_test.h"

#include "acoustics/acoustics.h"
#include "hem/hem.h"
#include "hem/world.h"
#include "world/modules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AC_PI 3.14159265358979323846
#define AC_R  8.314462618
#define AC_M  0.0289647 /* dry air */
#define AC_T0 293.15
#define AC_P0 101325.0

/* Air at 293.15 K and 1 atm as the module's gas law gives it. */
static inline double ac_c0(void) {
    return sqrt(1.4 * AC_R * AC_T0 / AC_M);
}

static inline double ac_rho0(void) {
    return AC_P0 * AC_M / (AC_R * AC_T0);
}

static inline HemWorld *ac_build(const char *json, char *err, size_t n) {
    HemScene s;
    if (hem_scene_parse_json(json, &s, err, n) != 0) {
        return NULL;
    }
    HemWorld *w = hem_world_from_scene(&s, err, n);
    hem_scene_free(&s);
    return w;
}

static inline HemWorld *ac_must_build(const char *json) {
    char err[1024] = "";
    HemWorld *w = ac_build(json, err, sizeof err);
    if (!w) {
        printf("  world refused: %s\n", err);
    }
    CHECK(w != NULL);
    return w;
}

static inline int ac_find_module(HemWorld *w, const char *field) {
    const int f = hem_world_find_field(w, field);
    HemFieldInfo fi;
    if (f < 0 || hem_world_field_info(w, f, &fi) != 0) {
        return -1;
    }
    return fi.module;
}

/* The acoustics module named `name` (its state). */
static inline void *ac_state(HemWorld *w, const char *name) {
    char f[96];
    snprintf(f, sizeof f, "%s.p", name);
    const int m = ac_find_module(w, f);
    return m >= 0 ? hem_world_module_state(w, m) : NULL;
}

/* Run until time t in windows of `window` seconds. 0 on success. */
static inline int ac_run(HemWorld *w, double t, double window) {
    while (hem_world_time(w) < t * (1.0 - 1e-12)) {
        const double left = t - hem_world_time(w);
        if (hem_world_step(w, left < window ? left : window) != 0) {
            printf("  step failed: %s\n", hem_world_error(w));
            return -1;
        }
    }
    return 0;
}

/* A copy of a probe's series (caller frees). */
static inline double *ac_series(HemWorld *w, const char *module, const char *probe, size_t *n,
                                double *dt) {
    void *st = ac_state(w, module);
    const double *s =
        st ? ac_module_probe_series(st, ac_module_probe_find(st, probe), n, dt) : NULL;
    if (!s || *n == 0) {
        *n = 0;
        return NULL;
    }
    double *c = (double *)malloc(*n * sizeof(double));
    if (c) {
        memcpy(c, s, *n * sizeof(double));
    }
    return c;
}

/* ------------------------------------------------------------------ spectra */

/* X(f) = sum x_i w_i exp(-2 pi i f t_i) dt with t_i = (i + 1) dt and window w (Hann when
 * hann, else 1). */
static inline void ac_dtft(const double *x, size_t n, double dt, double f, int hann, double *re,
                           double *im) {
    double sr = 0.0, si = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double w = hann ? 0.5 * (1.0 - cos(2.0 * AC_PI * (double)i / (double)(n - 1))) : 1.0;
        const double ph = 2.0 * AC_PI * f * (double)(i + 1) * dt;
        sr += w * x[i] * cos(ph);
        si -= w * x[i] * sin(ph);
    }
    *re = sr * dt;
    *im = si * dt;
}

static inline double ac_dtft_abs(const double *x, size_t n, double dt, double f) {
    double re, im;
    ac_dtft(x, n, dt, f, 1, &re, &im);
    return sqrt(re * re + im * im);
}

/* The frequency of the largest Hann-windowed spectral peak in [lo, hi]: a scan, then golden
 * sections around the best point. */
static inline double ac_peak(const double *x, size_t n, double dt, double lo, double hi) {
    const int scan = 400;
    double best = lo, bv = -1.0;
    for (int i = 0; i <= scan; ++i) {
        const double f = lo + (hi - lo) * i / scan;
        const double v = ac_dtft_abs(x, n, dt, f);
        if (v > bv) {
            bv = v;
            best = f;
        }
    }
    double a = best - (hi - lo) / scan, b = best + (hi - lo) / scan;
    const double g = 0.5 * (sqrt(5.0) - 1.0);
    double c = b - g * (b - a), d = a + g * (b - a);
    double fc = ac_dtft_abs(x, n, dt, c), fd = ac_dtft_abs(x, n, dt, d);
    for (int it = 0; it < 80; ++it) {
        if (fc > fd) {
            b = d;
            d = c;
            fd = fc;
            c = b - g * (b - a);
            fc = ac_dtft_abs(x, n, dt, c);
        } else {
            a = c;
            c = d;
            fc = fd;
            d = a + g * (b - a);
            fd = ac_dtft_abs(x, n, dt, d);
        }
    }
    return 0.5 * (a + b);
}

/* ------------------------------------------------------------------ scenes */

/* A closed rigid room of size L (m) in cells of h, air at 293.15 K: a gaussian monopole near
 * one corner, a probe near the other. */
static inline void ac_room_scene(char *buf, size_t size, const double L[3], double h,
                                 const char *device, const char *extra) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"room\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"regions\":[{\"name\":\"room\",\"min\":[0,0,0],\"max\":[%.17g,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"room\","
             "\"device\":\"%s\",\"speed_margin\":1%s,"
             "\"sources\":[{\"kind\":\"monopole\",\"position\":[%.17g,%.17g,%.17g],"
             "\"flow\":1e-3,\"signal\":\"gaussian\",\"frequency\":1500}],"
             "\"probes\":[{\"name\":\"mic\",\"position\":[%.17g,%.17g,%.17g]}]}]}",
             L[0], L[1], L[2], h, device, extra ? extra : "", 3.5 * h, 2.5 * h, 2.5 * h,
             L[0] - 3.5 * h, L[1] - 2.5 * h, L[2] - 2.5 * h);
}

/* Mode (l, m, n) of a rigid box: the continuum frequency and the scheme's own (the leapfrog
 * dispersion relation, exact for the discrete problem). */
static inline double ac_mode(const double L[3], const int lmn[3], double c) {
    double s = 0.0;
    for (int a = 0; a < 3; ++a) {
        s += (lmn[a] / L[a]) * (lmn[a] / L[a]);
    }
    return 0.5 * c * sqrt(s);
}

static inline double ac_mode_discrete(const double L[3], const int lmn[3], double c, double h,
                                      double dt) {
    double s = 0.0;
    for (int a = 0; a < 3; ++a) {
        const double x = sin(0.5 * lmn[a] * AC_PI * h / L[a]) / h;
        s += x * x;
    }
    return asin(c * dt * sqrt(s)) / (AC_PI * dt);
}

/* A free-field monopole (CPML on every face of an n^3 box of cells h); probes along an axis
 * and a diagonal. */
static inline void ac_free_field_scene(char *buf, size_t size, int n, double h, double f,
                                       const char *device) {
    const double c = (n / 2 + 0.5) * h;
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"free\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[%.17g,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"box\","
             "\"device\":\"%s\",\"speed_margin\":1,"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"cpml\",\"cells\":10}],"
             "\"sources\":[{\"kind\":\"monopole\",\"position\":[%.17g,%.17g,%.17g],"
             "\"flow\":1e-4,\"signal\":\"gaussian\",\"frequency\":%.17g}],"
             "\"probes\":[{\"name\":\"axis\",\"position\":[%.17g,%.17g,%.17g]},"
             "{\"name\":\"diag\",\"position\":[%.17g,%.17g,%.17g]}]}]}",
             n * h, n * h, n * h, h, device, c, c, c, f, c + 14 * h, c, c, c + 8 * h, c + 8 * h,
             c + 8 * h);
}

/* Largest error of the free-field probes against p = rho Q'(t - r / c) / (4 pi r), relative
 * to the peak. */
static inline double ac_free_field_error(const char *device, double *peak_out) {
    const int n = 56;
    const double h = 0.01, f = 2000.0, Q = 1e-4;
    static char json[4096];
    ac_free_field_scene(json, sizeof json, n, h, f, device);
    HemWorld *w = ac_must_build(json);
    if (!w) {
        return INFINITY;
    }
    double worst = 0.0;
    if (ac_run(w, 4.5e-3, 1e-3) == 0) {
        const double c = ac_c0(), rho = ac_rho0();
        const double tau = sqrt(log(1000.0)) / (AC_PI * f), t0 = 4.0 * tau;
        const double r[2] = {14 * h, sqrt(3.0) * 8 * h};
        const char *names[2] = {"axis", "diag"};
        for (int k = 0; k < 2; ++k) {
            size_t cnt = 0;
            double dt = 0.0;
            double *s = ac_series(w, "ac", names[k], &cnt, &dt);
            double peak = 0.0, err = 0.0;
            for (size_t i = 0; s && i < cnt; ++i) {
                const double t = (double)(i + 1) * dt - r[k] / c;
                const double x = (t - t0) / tau;
                const double gp = -2.0 * x / tau * exp(-x * x);
                const double an = rho * Q * gp / (4.0 * AC_PI * r[k]);
                peak = fmax(peak, fabs(an));
                err = fmax(err, fabs(s[i] - an));
            }
            free(s);
            worst = fmax(worst, cnt ? err / peak : INFINITY);
            if (peak_out && k == 0) {
                *peak_out = peak;
            }
        }
    } else {
        worst = INFINITY;
    }
    hem_world_destroy(w);
    return worst;
}

/* A one-dimensional column along x (one cell across, rigid sides): plane waves. The wall at
 * xmin is `wall` (a boundary entry's JSON body); CPML at xmax; a plane source at x = 1.5 m and
 * a probe at x = 0.5 m. */
static inline void ac_column_scene(char *buf, size_t size, const char *wall, const char *device,
                                   const char *extra) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"column\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"regions\":[{\"name\":\"col\",\"min\":[0,0,0],\"max\":[3,0.01,0.01],"
             "\"cell\":0.01}],"
             "\"physics\":[{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"col\","
             "\"device\":\"%s\",\"speed_margin\":1%s,"
             "\"boundaries\":[{\"where\":\"xmin\",%s},{\"where\":\"xmax\",\"type\":\"cpml\","
             "\"cells\":30}],"
             "\"sources\":[{\"kind\":\"plane\",\"axis\":\"x\",\"position\":[1.505,0.005,0.005],"
             "\"velocity\":1e-4,\"signal\":\"gaussian\",\"frequency\":2500}],"
             "\"probes\":[{\"name\":\"mic\",\"position\":[0.505,0.005,0.005]}]}]}",
             device, extra ? extra : "", wall);
}

/* |R(f)| of the wall at xmin, from the column run with that wall and with an absorbing one. */
static inline int ac_reflection(const char *wall, const char *device, const double *f, int nf,
                                double *mag) {
    static char json[4096];
    double *s[2] = {NULL, NULL};
    size_t cnt[2] = {0, 0};
    double dt = 0.0;
    const char *walls[2] = {wall, "\"type\":\"cpml\",\"cells\":30"};
    for (int k = 0; k < 2; ++k) {
        ac_column_scene(json, sizeof json, walls[k], device, NULL);
        HemWorld *w = ac_must_build(json);
        if (!w) {
            return -1;
        }
        if (ac_run(w, 0.0125, 2.5e-3) == 0) {
            s[k] = ac_series(w, "ac", "mic", &cnt[k], &dt);
        }
        hem_world_destroy(w);
    }
    int rc = s[0] && s[1] && cnt[0] == cnt[1] ? 0 : -1;
    for (size_t i = 0; rc == 0 && i < cnt[0]; ++i) {
        s[0][i] -= s[1][i]; /* the reflected wave alone */
    }
    for (int k = 0; rc == 0 && k < nf; ++k) {
        double rr, ri, ir, ii;
        ac_dtft(s[0], cnt[0], dt, f[k], 0, &rr, &ri);
        ac_dtft(s[1], cnt[1], dt, f[k], 0, &ir, &ii);
        mag[k] = sqrt((rr * rr + ri * ri) / (ir * ir + ii * ii));
    }
    free(s[0]);
    free(s[1]);
    return rc;
}

/* |R| of a locally reacting impedance Z = R + i (w M - K / w) at normal incidence. */
static inline double ac_impedance_r(double R, double M, double K, double f) {
    const double z0 = ac_rho0() * ac_c0(), w = 2.0 * AC_PI * f;
    const double zr = R, zi = w * M - K / w;
    const double nr = zr - z0, dr = zr + z0;
    return sqrt((nr * nr + zi * zi) / (dr * dr + zi * zi));
}

/* A scene for checkpoints and device comparisons: every part of the module at once (CPML,
 * an impedance with a spring, a soft wall, relaxation, attenuation, a monopole, a dipole, a
 * piston, probes with velocity, both kinds of maps). */
static inline void ac_busy_scene(char *buf, size_t size, const char *device) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"busy\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"foam\",\"eps_r\":1,\"acoustic\":{\"density\":30,"
             "\"sound_speed\":200,\"attenuation\":2,\"relaxation_frequency\":[800],"
             "\"relaxation_strength\":[0.2]}},{\"name\":\"panel\",\"eps_r\":1,\"acoustic\":{"
             "\"absorption\":0.4}}],"
             "\"objects\":[{\"name\":\"block\",\"type\":\"box\",\"material\":\"foam\","
             "\"min\":[0.3,0.1,0.1],\"max\":[0.4,0.3,0.2]},{\"name\":\"plate\",\"type\":\"box\","
             "\"material\":\"panel\",\"min\":[0.1,0.25,0],\"max\":[0.2,0.3,0.1]}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.6,0.4,0.3],\"cell\":0.02}],"
             "\"physics\":[{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"r\","
             "\"device\":\"%s\",\"air_absorption\":\"iso9613\",\"spl_start\":1e-3,"
             "\"boundaries\":[{\"where\":\"xmax\",\"type\":\"cpml\",\"cells\":6},"
             "{\"where\":\"ymin\",\"type\":\"impedance\",\"resistance\":800,\"mass\":0.02,"
             "\"stiffness\":2e5},{\"where\":\"zmax\",\"type\":\"soft\"},"
             "{\"where\":\"zmin\",\"type\":\"absorption\",\"absorption\":0.3}],"
             "\"sources\":[{\"kind\":\"monopole\",\"position\":[0.15,0.15,0.15],\"flow\":1e-3,"
             "\"signal\":\"ricker\",\"frequency\":600},{\"kind\":\"dipole\",\"axis\":\"y\","
             "\"position\":[0.25,0.2,0.15],\"force\":0.01,\"signal\":\"tone_burst\","
             "\"frequency\":400,\"cycles\":3},{\"kind\":\"piston\",\"axis\":\"x\","
             "\"position\":[0,0.2,0.15],\"radius\":0.05,\"velocity\":1e-3,\"signal\":\"sine\","
             "\"frequency\":300}],"
             "\"probes\":[{\"name\":\"a\",\"position\":[0.45,0.31,0.21],\"velocity\":true},"
             "{\"name\":\"b\",\"entity\":\"block\",\"position\":[-0.1,0,0]}],"
             "\"monitors\":[{\"name\":\"map\",\"axis\":\"z\",\"position\":0.15,"
             "\"frequencies\":[300,600]},{\"name\":\"level\",\"kind\":\"spl\","
             "\"extent\":\"volume\",\"start\":2e-3}]}]}",
             device);
}

#endif
