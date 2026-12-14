/*
 * Colour maps and categorical colours under colour-vision deficiency.
 *
 * Each colour is simulated for protanopia, deuteranopia and tritanopia with the severity-1.0
 * matrices of Machado, Oliveira and Fernandes (2009, IEEE TVCG 15(6)), applied to linear sRGB
 * (IEC 61966-2-1), and compared in CIELAB with CIEDE2000 (CIE 015:2018, Colorimetry, 4th ed.;
 * the formula as given by Sharma, Wu and Dalal 2005). There is no formal standard for
 * scientific colour maps; the checks follow the published design criteria of viridis (van der
 * Walt and Smith 2015) and cividis (Nunez, Anderton and Renslow 2018):
 *
 * - the default sequential maps (viridis, cividis) get lighter at every step for normal vision
 *   and all three deficiencies, over at least 60 units of L*;
 * - they are perceptually even: the largest CIEDE2000 step is at most 2.6 times the smallest
 *   for normal vision, and for cividis also for all three deficiencies;
 * - the diverging map gets lighter away from zero on both sides, and its two sides stay apart
 *   (CIEDE2000 >= 20 from a quarter of full scale on) for every kind of vision;
 * - every pair of trace colours, of species colours and of the semantic set (primary white,
 *   warning orange, error red: docs/design/harc-tokens.json) is at least 10 apart (CIEDE2000)
 *   for every kind of vision, and trace colours used as text keep 4.5:1 on the panel.
 */
#include "hem_test.h"

#include "app/theme.h"
#include "io/slice_image.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define PI 3.14159265358979323846

enum { NORMAL = 0, PROTAN, DEUTAN, TRITAN, VISIONS };
static const char *const k_vision[VISIONS] = {"normal", "protanopia", "deuteranopia", "tritanopia"};

/* Machado et al. 2009, severity 1.0 */
static const double k_cvd[VISIONS][3][3] = {
    {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
    {{0.152286, 1.052583, -0.204868},
     {0.114503, 0.786281, 0.099216},
     {-0.003882, -0.048116, 1.051998}},
    {{0.367322, 0.860646, -0.227968},
     {0.280085, 0.672501, 0.047413},
     {-0.011820, 0.042940, 0.968881}},
    {{1.255528, -0.076749, -0.178779},
     {-0.078411, 0.930809, 0.147602},
     {0.004733, 0.691367, 0.303900}},
};

static double to_linear(double c) {
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double lab_f(double r) {
    const double d = 6.0 / 29.0;
    return r > d * d * d ? cbrt(r) : r / (3.0 * d * d) + 4.0 / 29.0;
}

/* sRGB in [0, 1] as seen with `vision`, in CIELAB (D65) */
static void to_lab(const double rgb[3], int vision, double lab[3]) {
    double lin[3], sim[3];
    for (int i = 0; i < 3; ++i) {
        lin[i] = to_linear(rgb[i]);
    }
    for (int i = 0; i < 3; ++i) {
        double v = 0.0;
        for (int j = 0; j < 3; ++j) {
            v += k_cvd[vision][i][j] * lin[j];
        }
        sim[i] = v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v);
    }
    const double X = 0.4124 * sim[0] + 0.3576 * sim[1] + 0.1805 * sim[2];
    const double Y = 0.2126 * sim[0] + 0.7152 * sim[1] + 0.0722 * sim[2];
    const double Z = 0.0193 * sim[0] + 0.1192 * sim[1] + 0.9505 * sim[2];
    const double fx = lab_f(X / 0.95047), fy = lab_f(Y), fz = lab_f(Z / 1.08883);
    lab[0] = 116.0 * fy - 16.0;
    lab[1] = 500.0 * (fx - fy);
    lab[2] = 200.0 * (fy - fz);
}

static double deg(double r) {
    return r * 180.0 / PI;
}

static double rad(double d) {
    return d * PI / 180.0;
}

/* CIEDE2000 colour difference (kL = kC = kH = 1) */
static double de2000(const double a[3], const double b[3]) {
    const double c1 = hypot(a[1], a[2]), c2 = hypot(b[1], b[2]);
    const double cb7 = pow((c1 + c2) / 2.0, 7.0);
    const double g = 0.5 * (1.0 - sqrt(cb7 / (cb7 + pow(25.0, 7.0))));
    const double a1 = (1.0 + g) * a[1], a2 = (1.0 + g) * b[1];
    const double c1p = hypot(a1, a[2]), c2p = hypot(a2, b[2]);
    double h1 = c1p == 0.0 ? 0.0 : fmod(deg(atan2(a[2], a1)) + 360.0, 360.0);
    double h2 = c2p == 0.0 ? 0.0 : fmod(deg(atan2(b[2], a2)) + 360.0, 360.0);
    const double dl = b[0] - a[0], dc = c2p - c1p;
    double dh = 0.0;
    if (c1p * c2p != 0.0) {
        dh = h2 - h1;
        dh = dh > 180.0 ? dh - 360.0 : (dh < -180.0 ? dh + 360.0 : dh);
    }
    const double dhh = 2.0 * sqrt(c1p * c2p) * sin(rad(dh / 2.0));
    const double lb = (a[0] + b[0]) / 2.0, cbp = (c1p + c2p) / 2.0;
    double hb = h1 + h2;
    if (c1p * c2p != 0.0) {
        hb = fabs(h1 - h2) <= 180.0
                 ? (h1 + h2) / 2.0
                 : (h1 + h2 < 360.0 ? (h1 + h2 + 360.0) / 2.0 : (h1 + h2 - 360.0) / 2.0);
    }
    const double t = 1.0 - 0.17 * cos(rad(hb - 30.0)) + 0.24 * cos(rad(2.0 * hb)) +
                     0.32 * cos(rad(3.0 * hb + 6.0)) - 0.20 * cos(rad(4.0 * hb - 63.0));
    const double dth = 30.0 * exp(-pow((hb - 275.0) / 25.0, 2.0));
    const double cbp7 = pow(cbp, 7.0);
    const double rc = 2.0 * sqrt(cbp7 / (cbp7 + pow(25.0, 7.0)));
    const double sl =
        1.0 + 0.015 * (lb - 50.0) * (lb - 50.0) / sqrt(20.0 + (lb - 50.0) * (lb - 50.0));
    const double sc = 1.0 + 0.045 * cbp, sh = 1.0 + 0.015 * cbp * t;
    const double rt = -sin(rad(2.0 * dth)) * rc;
    const double x = dl / sl, y = dc / sc, z = dhh / sh;
    return sqrt(x * x + y * y + z * z + rt * y * z);
}

static void cmap_lab(HemImageCmap m, double t, int vision, double lab[3]) {
    float c[3];
    hem_image_cmap_eval(m, (float)t, c);
    const double rgb[3] = {c[0], c[1], c[2]};
    to_lab(rgb, vision, lab);
}

static void hex_lab(unsigned hex, int vision, double lab[3]) {
    const double rgb[3] = {((hex >> 16) & 0xFFu) / 255.0, ((hex >> 8) & 0xFFu) / 255.0,
                           (hex & 0xFFu) / 255.0};
    to_lab(rgb, vision, lab);
}

/* largest / smallest CIEDE2000 step over n samples, and the smallest L* step and L* span */
static double evenness(HemImageCmap m, int vision, int n, double *min_dl, double *span) {
    double prev[3], lo = 1e9, hi = 0.0;
    *min_dl = 1e9;
    cmap_lab(m, 0.0, vision, prev);
    const double first_l = prev[0];
    for (int i = 1; i < n; ++i) {
        double cur[3];
        cmap_lab(m, (double)i / (n - 1), vision, cur);
        const double d = de2000(prev, cur);
        lo = d < lo ? d : lo;
        hi = d > hi ? d : hi;
        *min_dl = cur[0] - prev[0] < *min_dl ? cur[0] - prev[0] : *min_dl;
        for (int k = 0; k < 3; ++k) {
            prev[k] = cur[k];
        }
    }
    *span = prev[0] - first_l;
    return lo > 0.0 ? hi / lo : 1e9;
}

static void test_sequential(void) {
    static const struct {
        HemImageCmap map;
        const char *name;
        int even_for_cvd;
    } maps[] = {{HEM_IMAGE_CMAP_VIRIDIS, "viridis", 0}, {HEM_IMAGE_CMAP_CIVIDIS, "cividis", 1}};
    for (size_t m = 0; m < sizeof maps / sizeof maps[0]; ++m) {
        for (int v = 0; v < VISIONS; ++v) {
            double min_dl = 0.0, span = 0.0;
            const double ratio = evenness(maps[m].map, v, 64, &min_dl, &span);
            printf("  %-8s %-13s L* span %5.1f, smallest L* step %.3f, step ratio %.2f\n",
                   maps[m].name, k_vision[v], span, min_dl, ratio);
            CHECK(min_dl > 0.05); /* lighter at every step */
            CHECK(span >= 60.0);
            if (v == NORMAL || maps[m].even_for_cvd) {
                CHECK(ratio <= 2.6);
            }
        }
    }
    /* for the record: why night vision is not a default */
    double min_dl = 0.0, span = 0.0;
    printf("  night vision step ratio (normal vision) %.2f\n",
           evenness(HEM_IMAGE_CMAP_NIGHT, NORMAL, 64, &min_dl, &span));
}

static void test_diverging(void) {
    for (int v = 0; v < VISIONS; ++v) {
        double prev_n = -1.0, prev_p = -1.0, sep = 1e9;
        for (int i = 0; i <= 32; ++i) {
            const double a = (double)i / 32.0;
            double n[3], p[3];
            cmap_lab(HEM_IMAGE_CMAP_DIVERGING, 0.5 - 0.5 * a, v, n);
            cmap_lab(HEM_IMAGE_CMAP_DIVERGING, 0.5 + 0.5 * a, v, p);
            if (i > 0) {
                CHECK(n[0] > prev_n && p[0] > prev_p);
            }
            prev_n = n[0];
            prev_p = p[0];
            if (a >= 0.25) {
                const double d = de2000(n, p);
                sep = d < sep ? d : sep;
            }
        }
        printf("  diverging %-13s sides at least %.1f apart\n", k_vision[v], sep);
        CHECK(sep >= 20.0);
    }
}

static void check_palette(const char *name, const unsigned *pal, int n) {
    for (int v = 0; v < VISIONS; ++v) {
        double worst = 1e9;
        int wi = 0, wj = 0;
        for (int i = 0; i < n; ++i) {
            for (int j = i + 1; j < n; ++j) {
                double a[3], b[3];
                hex_lab(pal[i], v, a);
                hex_lab(pal[j], v, b);
                const double d = de2000(a, b);
                if (d < worst) {
                    worst = d;
                    wi = i;
                    wj = j;
                }
            }
        }
        printf("  %s %-13s closest pair #%06X / #%06X: %.1f\n", name, k_vision[v], pal[wi], pal[wj],
               worst);
        CHECK(worst >= 10.0);
    }
}

static double luminance(unsigned hex) {
    return 0.2126 * to_linear(((hex >> 16) & 0xFFu) / 255.0) +
           0.7152 * to_linear(((hex >> 8) & 0xFFu) / 255.0) +
           0.0722 * to_linear((hex & 0xFFu) / 255.0);
}

static void test_categorical(void) {
    static const unsigned traces[HEM_TRACE_COUNT] = HEM_TRACE_COLORS;
    static const unsigned species[6] = HEM_SPECIES_COLORS;
    check_palette("traces ", traces, HEM_TRACE_COUNT);
    check_palette("species", species, 6);
    /* the semantic set of the design-token map: no green, so white, orange and red */
    static const unsigned semantic[HEM_COL_SEMANTIC_N] = HEM_COL_SEMANTIC;
    check_palette("semantic", semantic, HEM_COL_SEMANTIC_N);
    const double panel = luminance(HEM_COL_PANEL);
    for (int i = 0; i < HEM_TRACE_COUNT; ++i) {
        const double r = (luminance(traces[i]) + 0.05) / (panel + 0.05);
        CHECK(r >= 4.5);
    }
}

static void test_defaults(void) {
    CHECK(hem_image_cmap_from_name("cividis") == HEM_IMAGE_CMAP_CIVIDIS);
    /* a magnitude with the automatic map is drawn in viridis */
    const float v[1] = {1.0f};
    HemSliceStyle st = {.cmap = HEM_IMAGE_CMAP_AUTO, .is_signed = 0, .range = 1.0f, .scale = 1};
    uint8_t *img = NULL;
    CHECK(hem_slice_to_rgba(v, 1, 1, &st, &img) >= 0.0f);
    if (img) {
        float c[3];
        hem_image_cmap_eval(HEM_IMAGE_CMAP_VIRIDIS, 1.0f, c);
        for (int k = 0; k < 3; ++k) {
            CHECK(abs((int)img[k] - (int)lroundf(c[k] * 255.0f)) <= 1);
        }
        free(img);
    }
}

int main(void) {
    RUN_TEST(test_sequential);
    RUN_TEST(test_diverging);
    RUN_TEST(test_categorical);
    RUN_TEST(test_defaults);
    return TEST_EXIT();
}
