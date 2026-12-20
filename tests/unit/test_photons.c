/*
 * Photon detectors on the CPU path: the sampler follows the flux it is given (chi-square),
 * the same seed gives the same photons, the scene format round-trips, and a short run gives
 * a flux that travels away from the source, is symmetric about it, and whose sampled photons
 * agree with it. The sampler, the histogram and the CSV writer give exactly what the first,
 * single-threaded versions gave (reference copies below, and recorded digests).
 *
 * usage: test_photons OUT_DIR
 */
#include "hem/hem.h"
#include "hem_test.h"

#include "fdtd/photons.h"

#include <float.h>
#include <math.h>
#include <stdint.h>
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

/* ------------------------------------------------------------------ the first versions
 * Copies of the single-threaded sampler, histogram and CSV writer as they were before the
 * speed-up (v1.12.0). The current ones must give the same bits. */

static uint64_t ref_next_u64(uint64_t *x) {
    uint64_t z = (*x += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

static double ref_next_unit(uint64_t *x) {
    return (double)(ref_next_u64(x) >> 11) * (1.0 / 9007199254740992.0);
}

static int ref_sample(const double *flux, int nu, int nv, long n, uint32_t seed, double *out) {
    const size_t cells = (size_t)nu * (size_t)nv;
    if (nu < 1 || nv < 1 || n < 0) {
        return -1;
    }
    double *cdf = (double *)malloc(cells * sizeof(double));
    if (!cdf) {
        return -1;
    }
    double total = 0.0;
    for (size_t i = 0; i < cells; ++i) {
        const double w = fabs(flux[i]);
        total += isfinite(w) ? w : 0.0;
        cdf[i] = total;
    }
    if (!(total > 0.0)) {
        free(cdf);
        return -1;
    }
    uint64_t state = 0x6A09E667F3BCC909ull ^ (((uint64_t)seed << 32) | seed);
    for (long k = 0; k < n; ++k) {
        const double r = ref_next_unit(&state) * total;
        size_t lo = 0, hi = cells - 1;
        while (lo < hi) {
            const size_t mid = lo + (hi - lo) / 2;
            if (cdf[mid] > r) {
                hi = mid;
            } else {
                lo = mid + 1;
            }
        }
        const int iu = (int)(lo % (size_t)nu), iv = (int)(lo / (size_t)nu);
        out[2 * k] = (double)iu + ref_next_unit(&state);
        out[2 * k + 1] = (double)iv + ref_next_unit(&state);
    }
    free(cdf);
    return 0;
}

static void ref_histogram(const double *hits, long n, int nu, int bins, double *out) {
    for (int b = 0; b < bins; ++b) {
        out[b] = 0.0;
    }
    for (long k = 0; k < n; ++k) {
        int b = (int)floor(hits[2 * k] / nu * bins);
        b = b < 0 ? 0 : (b >= bins ? bins - 1 : b);
        out[b] += 1.0;
    }
}

static int ref_write_csv(const char *path, const char *name, int axis, double frequency,
                         double energy_per_hz, const double *hits_m, long n) {
    FILE *f = fopen(path, "w");
    if (!f) {
        return -1;
    }
    static const char *const k_axis[3] = {"x", "y", "z"};
    const int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
    const double photon_j = HEM_PLANCK * frequency;
    fprintf(f, "# photon detector %s, normal %s, frequency %.9g Hz\n", name, k_axis[axis % 3],
            frequency);
    fprintf(f, "# energy through the detector %.6e J/Hz, photon energy %.6e J, %.6e photons/Hz\n",
            energy_per_hz, photon_j, photon_j > 0.0 ? energy_per_hz / photon_j : 0.0);
    fprintf(f, "index,%s_m,%s_m\n", k_axis[ua], k_axis[va]);
    for (long k = 0; k < n; ++k) {
        fprintf(f, "%ld,%.9g,%.9g\n", k, hits_m[2 * k], hits_m[2 * k + 1]);
    }
    const int bad = ferror(f);
    return (fclose(f) != 0 || bad) ? -1 : 0;
}

/* FNV-1a */
static uint64_t fnv(const void *p, size_t bytes) {
    const unsigned char *b = (const unsigned char *)p;
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < bytes; ++i) {
        h = (h ^ b[i]) * 1099511628211ull;
    }
    return h;
}

static int same_file(const char *a, const char *b) {
    FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
    int same = fa && fb;
    while (same) {
        const int ca = fgetc(fa), cb = fgetc(fb);
        same = ca == cb;
        if (ca == EOF || cb == EOF) {
            break;
        }
    }
    if (fa) {
        fclose(fa);
    }
    if (fb) {
        fclose(fb);
    }
    return same;
}

/* Test maps: kind 0 smooth fringes with dark cells, 1 one bright cell, 2 non-finite and
 * negative values among the cells, 3 a huge dynamic range, 4 long dark runs between a few
 * bright cells. */
static void make_map(int kind, int nu, int nv, double *flux) {
    for (int v = 0; v < nv; ++v) {
        for (int u = 0; u < nu; ++u) {
            const size_t i = (size_t)u + (size_t)nu * v;
            const double c = cos(0.37 * u) * cos(0.11 * v);
            double w = c * c * (u % 13 == 0 ? 0.0 : 1.0);
            switch (kind) {
            case 1:
                w = i == (size_t)nu * nv / 3 ? 2.5 : 0.0;
                break;
            case 2:
                w = i % 7 == 0 ? NAN : (i % 11 == 0 ? INFINITY : -w);
                break;
            case 3:
                w = pow(10.0, (double)((int)(i % 41) - 20) * 7.0) * (0.5 + c * c);
                break;
            case 4:
                w = i % 997 == 5 ? 1.0 + (double)(i % 3) : 0.0;
                break;
            default:
                break;
            }
            flux[i] = w;
        }
    }
}

/* The sampler gives the events of the first version for the same seed, on any map, any
 * count (including counts split across threads) and any seed. */
static void test_sampler_identical(void) {
    static const struct {
        int kind, nu, nv;
        long n;
        uint32_t seed;
    } cases[] = {
        {0, 8, 3, 1000, 5u},          {0, 300, 4, 0, 1u},
        {0, 300, 4, 1, 1u},           {0, 300, 4, 300000, 1u},
        {1, 300, 4, 70000, 2u},       {2, 61, 17, 250000, 3u},
        {3, 50, 40, 200000, 4u},      {4, 1000, 300, 300000, 9u},
        {1, 1, 1, 5000, 4294967295u}, {0, 1024, 1024, 400000, 12345u},
    };
    for (size_t c = 0; c < sizeof cases / sizeof cases[0]; ++c) {
        const size_t cells = (size_t)cases[c].nu * (size_t)cases[c].nv;
        const long n = cases[c].n;
        double *flux = (double *)malloc(cells * sizeof(double));
        double *a = (double *)malloc((2 * (size_t)n + 1) * sizeof(double));
        double *b = (double *)malloc((2 * (size_t)n + 1) * sizeof(double));
        CHECK(flux && a && b);
        if (flux && a && b) {
            make_map(cases[c].kind, cases[c].nu, cases[c].nv, flux);
            const int ra = ref_sample(flux, cases[c].nu, cases[c].nv, n, cases[c].seed, a);
            const int rb = hem_photon_sample(flux, cases[c].nu, cases[c].nv, n, cases[c].seed, b);
            CHECK(ra == 0 && rb == 0);
            const int same = memcmp(a, b, 2 * (size_t)n * sizeof(double)) == 0;
            if (!same) {
                fprintf(stderr, "case %zu: events differ from the first version\n", c);
            }
            CHECK(same);
        }
        free(flux);
        free(a);
        free(b);
    }
}

/* Events mapped to metres in the sampler's pass equal the first version's events mapped
 * afterwards (as the API did), across threads too. */
static void test_sample_at_identical(void) {
    enum { NU = 300, NV = 4 };
    const long n = 300000;
    const double place[4] = {-0.15, 0.001, 0.0005, 0.001};
    double *flux = (double *)malloc((size_t)NU * NV * sizeof(double));
    double *a = (double *)malloc(2 * (size_t)n * sizeof(double));
    double *b = (double *)malloc(2 * (size_t)n * sizeof(double));
    CHECK(flux && a && b);
    if (flux && a && b) {
        make_map(0, NU, NV, flux);
        CHECK(ref_sample(flux, NU, NV, n, 17u, a) == 0);
        for (long k = 0; k < n; ++k) {
            a[2 * k] = place[0] + a[2 * k] * place[1];
            a[2 * k + 1] = place[2] + a[2 * k + 1] * place[3];
        }
        CHECK(hem_photon_sample_at(flux, NU, NV, n, 17u, place, b) == 0);
        CHECK(memcmp(a, b, 2 * (size_t)n * sizeof(double)) == 0);
    }
    free(flux);
    free(a);
    free(b);
}

/* Recorded digests of the first version's output (v1.12.0): the reference copy above can
 * not drift either. */
static void test_recorded_digests(void) {
    enum { NU = 300, NV = 4, N = 200000, BINS = 60 };
    double *flux = (double *)malloc((size_t)NU * NV * sizeof(double));
    double *hits = (double *)malloc(2 * (size_t)N * sizeof(double));
    CHECK(flux && hits);
    if (flux && hits) {
        make_map(0, NU, NV, flux);
        CHECK(hem_photon_sample(flux, NU, NV, N, 7u, hits) == 0);
        const uint64_t he = fnv(hits, 2 * (size_t)N * sizeof(double));
        double count[BINS];
        hem_photon_histogram(hits, N, NU, BINS, count);
        const uint64_t hh = fnv(count, sizeof count);
        printf("digests: events %016llx, histogram %016llx\n", (unsigned long long)he,
               (unsigned long long)hh);
        CHECK(he == 0x395a0bd0291c8d6dull);
        CHECK(hh == 0x2b50e2a7bf38e376ull);
    }
    free(flux);
    free(hits);
}

/* The histogram counts the first version's way, also for hits outside the detector. */
static void test_histogram_identical(void) {
    enum { NU = 300, NV = 4 };
    const long n = 300000;
    double *flux = (double *)malloc((size_t)NU * NV * sizeof(double));
    double *hits = (double *)malloc(2 * (size_t)n * sizeof(double));
    CHECK(flux && hits);
    if (flux && hits) {
        make_map(0, NU, NV, flux);
        CHECK(hem_photon_sample(flux, NU, NV, n, 21u, hits) == 0);
        hits[0] = -3.5; /* outside: clamped into the first and last bins */
        hits[2] = 1e6;  /* far past the end (the bin index still fits an int) */
        hits[4] = (double)NU;
        static const int bins[] = {1, 7, 60, 299, 300, 1000};
        for (size_t i = 0; i < sizeof bins / sizeof bins[0]; ++i) {
            double a[1000], b[1000];
            ref_histogram(hits, n, NU, bins[i], a);
            hem_photon_histogram(hits, n, NU, bins[i], b);
            CHECK(memcmp(a, b, (size_t)bins[i] * sizeof(double)) == 0);
        }
        double a[60], b[60];
        ref_histogram(hits, 1000, NU, 60, a); /* a count below the thread threshold */
        hem_photon_histogram(hits, 1000, NU, 60, b);
        CHECK(memcmp(a, b, sizeof a) == 0);
    }
    free(flux);
    free(hits);
}

/* The fast "%.9g" gives printf's text: random bit patterns, random values in every decade,
 * values next to roundings at a half and to powers of ten, and special values. */
static int g9_mismatches;
static void check_g9(double x) {
    char a[64], b[64];
    snprintf(a, sizeof a, "%.9g", x);
    const int n = hem_photon_format_g9(x, b);
    if (strcmp(a, b) != 0 || n != (int)strlen(a)) {
        if (g9_mismatches++ < 10) {
            fprintf(stderr, "%%.9g of %a: printf '%s', fast '%s'\n", x, a, b);
        }
    }
}

static void test_format_g9(void) {
    uint64_t st = 0x1234567ull;
    g9_mismatches = 0;
    for (long i = 0; i < 500000; ++i) {
        uint64_t bits = ref_next_u64(&st);
        double x;
        memcpy(&x, &bits, sizeof x);
        check_g9(x); /* any bit pattern */
        /* a value in a random decade from 1e-20 to 1e35 */
        const double u = ref_next_unit(&st);
        const int dec = (int)(ref_next_u64(&st) % 56u) - 20;
        check_g9((1.0 + 9.0 * u) * pow(10.0, dec) * (i % 2 ? -1.0 : 1.0));
        /* positions in metres, as the detector writes them */
        check_g9(-0.15 + 0.3 * u);
        check_g9(0.004 * u);
    }
    /* next to a half at the 9th digit, and next to powers of ten */
    for (int dec = -16; dec <= 32; ++dec) {
        for (long m = 100000000; m < 1000000000; m += 7654321) {
            const double h = ((double)m + 0.5) * pow(10.0, dec - 8);
            double x = h;
            for (int k = 0; k < 4; ++k) {
                x = nextafter(x, 0.0);
            }
            for (int k = 0; k < 9; ++k, x = nextafter(x, INFINITY)) {
                check_g9(x);
                check_g9(-x);
            }
        }
        const double p = pow(10.0, dec);
        double x = p;
        for (int k = 0; k < 4; ++k) {
            x = nextafter(x, 0.0);
        }
        for (int k = 0; k < 9; ++k, x = nextafter(x, INFINITY)) {
            check_g9(x);
            check_g9(x * 0.9999999995);
            check_g9(x * 0.99999999949999);
        }
    }
    static const double special[] = {
        0.0,         -0.0,         1.0,         -1.0,    0.1,         0.5,
        1e-5,        1e-4,         1e-15,       99999.5, 999999999.0, 1e9,
        1e300,       1e-300,       5e-324,      1.5,     2.5e-12,     0.30000000000000004,
        123456789.5, 1234567885.0, 1.0000000005};
    for (size_t i = 0; i < sizeof special / sizeof special[0]; ++i) {
        check_g9(special[i]);
        check_g9(-special[i]);
    }
    check_g9(NAN);
    check_g9(INFINITY);
    check_g9(-INFINITY);
    check_g9(DBL_MAX);
    check_g9(DBL_MIN);
    CHECK(g9_mismatches == 0);
}

/* The CSV file has the first version's bytes. */
static void test_csv_identical(void) {
    const long n = 300000;
    double *hits = (double *)malloc(2 * (size_t)n * sizeof(double));
    CHECK(hits != NULL);
    if (!hits) {
        return;
    }
    for (long k = 0; k < n; ++k) {
        /* metres around an origin, and the odd awkward value */
        hits[2 * k] = -0.15 + 0.3 * (double)((k * 7919) % 100003) / 100003.0;
        hits[2 * k + 1] = 1e-3 * (double)(k % 4) + 1e-12 * (double)k;
    }
    hits[2] = 0.0;
    hits[3] = -0.0;
    hits[4] = 1e300;
    hits[5] = -1e-300;
    hits[6] = NAN;
    hits[7] = INFINITY;
    hits[8] = 123456789.0;
    hits[9] = 0.1;
    static const long counts[] = {0, 1, 5, 300000};
    for (size_t i = 0; i < sizeof counts / sizeof counts[0]; ++i) {
        char pa[1024], pb[1024];
        snprintf(pa, sizeof pa, "%s/photons_ref.csv", g_out);
        snprintf(pb, sizeof pb, "%s/photons_new.csv", g_out);
        CHECK(ref_write_csv(pa, "screen", 2, 10e9, 1.25e-20, hits, counts[i]) == 0);
        CHECK(hem_photon_write_csv(pb, "screen", 2, 10e9, 1.25e-20, hits, counts[i]) == 0);
        CHECK(same_file(pa, pb));
        remove(pa);
        remove(pb);
    }
    char bad[1024];
    snprintf(bad, sizeof bad, "%s/no_such_dir/photons.csv", g_out);
    CHECK(hem_photon_write_csv(bad, "screen", 2, 10e9, 1.0, hits, 10) != 0);
    free(hits);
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
        /* the first version's events, mapped to metres the way the API did it before */
        CHECK(ref_sample(flux, di.width, di.height, n, 11u, again) == 0);
        const double ou = di.origin[0], du = di.cell[0], ov = di.origin[1], dv = di.cell[1];
        for (long k = 0; k < n; ++k) {
            again[2 * k] = ou + again[2 * k] * du;
            again[2 * k + 1] = ov + again[2 * k + 1] * dv;
        }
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
    RUN_TEST(test_sampler_identical);
    RUN_TEST(test_sample_at_identical);
    RUN_TEST(test_recorded_digests);
    RUN_TEST(test_histogram_identical);
    RUN_TEST(test_format_g9);
    RUN_TEST(test_csv_identical);
    RUN_TEST(test_format);
    RUN_TEST(test_run);
    return TEST_EXIT();
}
