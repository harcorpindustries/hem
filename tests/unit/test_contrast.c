/*
 * WCAG 2.2 contrast of the theme (src/app/theme_tokens.h, generated from the design-token map
 * docs/design/harc-tokens.json), by the relative-luminance formula:
 *
 *   - every text / surface pair of the map (theme_pairs.h, generated with it): a pair the UI
 *     draws is at least 4.5:1 (1.4.3), and every ratio matches the one the map records, so the
 *     map, DESIGN.md's tables and the app can't disagree;
 *   - every non-text check of the map (1.4.11, 2.4.13): switch and slider tracks, fields,
 *     selected items, the focus ring, status icons; a drawn one is at least 3:1;
 *   - the worst case of glass (DESIGN.md, "Glass", rule (a)): glass built here from the
 *     tokens over a pure white backdrop still carries label and label-2 at 4.5:1.
 *
 * A palette change that breaks a pair fails here, with the pair and its ratio.
 */
#include "hem_test.h"

#include "app/glass_tint.h"
#include "app/theme.h"
#include "theme_pairs.h"

#include <math.h>
#include <stdio.h>

static double channel(unsigned v) {
    const double c = (double)v / 255.0;
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double luminance(unsigned hex) {
    return 0.2126 * channel((hex >> 16) & 0xFFu) + 0.7152 * channel((hex >> 8) & 0xFFu) +
           0.0722 * channel(hex & 0xFFu);
}

static double ratio(unsigned a, unsigned b) {
    const double la = luminance(a), lb = luminance(b);
    const double hi = la > lb ? la : lb, lo = la > lb ? lb : la;
    return (hi + 0.05) / (lo + 0.05);
}

/* fg at alpha a over bg, rounded to 8 bits per channel as the frame buffer holds it */
static unsigned over(unsigned fg, double a, unsigned bg) {
    unsigned out = 0;
    for (int shift = 16; shift >= 0; shift -= 8) {
        const double f = (double)((fg >> shift) & 0xFFu), b = (double)((bg >> shift) & 0xFFu);
        out |= (unsigned)floor(f * a + b * (1.0 - a) + 0.5) << shift;
    }
    return out;
}

static double check_pairs(const char *kind, const HemThemePair *p, size_t n) {
    double lowest = 100.0;
    int used = 0;
    for (size_t i = 0; i < n; ++i) {
        const double r = ratio(p[i].fg, p[i].bg);
        if (fabs(r - p[i].ratio) > 0.006) {
            fprintf(stderr, "  %s: %.2f:1 here, %.2f:1 in the map\n", p[i].what, r, p[i].ratio);
        }
        CHECK(fabs(r - p[i].ratio) <= 0.006);
        if (!p[i].used) {
            continue;
        }
        ++used;
        if (r < p[i].min) {
            fprintf(stderr, "  %s: %.2f:1, below %.1f:1\n", p[i].what, r, p[i].min);
        }
        CHECK(r >= p[i].min);
        lowest = r < lowest ? r : lowest;
    }
    printf("  %s: %d pairs drawn of %d, lowest %.2f:1\n", kind, used, (int)n, lowest);
    return lowest;
}

static void test_text_pairs(void) {
    CHECK(check_pairs("text", k_theme_text_pairs,
                      sizeof k_theme_text_pairs / sizeof k_theme_text_pairs[0]) >= 4.5);
}

static void test_non_text_pairs(void) {
    CHECK(check_pairs("non-text", k_theme_nontext_pairs,
                      sizeof k_theme_nontext_pairs / sizeof k_theme_nontext_pairs[0]) >= 3.0);
}

static void test_glass_over_white(void) {
    /* rule (a): over a pure white backdrop, only label and label-2 sit on glass */
    const unsigned tinted = over(HEM_COL_BLACK, HEM_UI_GLASS_TINT, 0xFFFFFFu);
    const unsigned glass = over(HEM_COL_WHITE, HEM_UI_GLASS_FILL, tinted);
    const double label = ratio(HEM_COL_TITLE, glass), label2 = ratio(HEM_COL_TEXT, glass);
    printf("  glass over white #%06X: label %.2f:1, label-2 %.2f:1\n", glass, label, label2);
    CHECK(label >= 4.5);
    CHECK(label2 >= 4.5);
    /* and the dim and status colours would not, which is why they take a solid patch */
    CHECK(ratio(HEM_COL_TEXT_DIM, glass) < 4.5);
    /* a hovered row on it: its text is label */
    CHECK(ratio(HEM_COL_TITLE, over(HEM_COL_GLASS_HOVER, HEM_A_GLASS_HOVER / 255.0, glass)) >= 4.5);
    /* sheets and dialogs: glass over the scrim over white keeps fields and switches at 3:1 */
    const unsigned scrim = over(HEM_COL_SCRIM, HEM_A_SCRIM / 255.0, 0xFFFFFFu);
    const unsigned sheet =
        over(HEM_COL_WHITE, HEM_UI_GLASS_FILL, over(HEM_COL_BLACK, HEM_UI_GLASS_TINT, scrim));
    printf("  sheet glass over white #%06X: field %.2f:1, switch track %.2f:1\n", sheet,
           ratio(HEM_COL_FIELD, sheet), ratio(HEM_COL_TOGGLE_OFF, sheet));
    CHECK(ratio(HEM_COL_FIELD, sheet) >= 3.0);
    CHECK(ratio(HEM_COL_TOGGLE_OFF, sheet) >= 3.0);
}

static void test_adaptive_tint(void) {
    /* the tint the glass renderer picks for the brightest backdrop under a container keeps
     * label and label-2 at 4.5:1 over every backdrop as bright as that, from black to white,
     * within its bounds, and the solidness bias only adds tint */
    double lowest = 100.0;
    for (unsigned b = 0; b <= 255; ++b) {
        const double t = hem_glass_tint_for(b / 255.0, 0.0);
        CHECK(t >= HEM_UI_GLASS_TINT_MIN - 1e-9 && t <= HEM_UI_GLASS_TINT + 1e-9);
        CHECK(hem_glass_tint_for(b / 255.0, 0.5) >= t);
        CHECK(fabs(hem_glass_tint_for(b / 255.0, 1.0) - HEM_UI_GLASS_TINT) < 1e-9);
        const unsigned back = b << 16 | b << 8 | b;
        const unsigned glass = over(HEM_COL_WHITE, HEM_UI_GLASS_FILL, over(HEM_COL_BLACK, t, back));
        const double l1 = ratio(HEM_COL_TITLE, glass), l2 = ratio(HEM_COL_TEXT, glass);
        if (l2 < 4.5) {
            fprintf(stderr, "  backdrop %u: tint %.3f leaves label-2 at %.2f:1\n", b, t, l2);
        }
        CHECK(l1 >= 4.5 && l2 >= 4.5);
        lowest = l2 < lowest ? l2 : lowest;
    }
    printf("  adaptive tint: label-2 at least %.2f:1 over any backdrop; %.2f over black, %.3f over "
           "white\n",
           lowest, hem_glass_tint_for(0.0, 0.0), hem_glass_tint_for(1.0, 0.0));
}

static void test_glass_panels(void) {
    /* the side panels and the log on glass over the view (DESIGN.md, "Glass"): over any grey
     * backdrop, with the tint the renderer picks for it, label and label-2 keep 4.5:1 (as
     * above); the probe plot keeps its opaque well, so every trace keeps 3:1 on it whatever is
     * behind the panel (WCAG 2.2 1.4.11), and the well itself stands apart from the glass */
    static const unsigned traces[HEM_TRACE_COUNT] = HEM_TRACE_COLORS;
    double worst = 100.0;
    for (int i = 0; i < HEM_TRACE_COUNT; ++i) {
        const double r = ratio(traces[i], HEM_COL_WELL);
        worst = r < worst ? r : worst;
        CHECK(r >= 3.0);
    }
    printf("  probe traces on the plot's well: at least %.2f:1\n", worst);
    for (unsigned b = 0; b <= 255; b += 51) {
        const double t = hem_glass_tint_for(b / 255.0, 0.0);
        const unsigned back = b << 16 | b << 8 | b;
        const unsigned glass = over(HEM_COL_WHITE, HEM_UI_GLASS_FILL, over(HEM_COL_BLACK, t, back));
        CHECK(ratio(HEM_COL_TEXT, glass) >= 4.5);
        printf("  panel glass over #%06X: #%06X, label-2 %.2f:1, plot well %.2f:1\n", back, glass,
               ratio(HEM_COL_TEXT, glass), ratio(HEM_COL_WELL, glass));
    }
}

static void test_formula(void) {
    /* black on white is 21:1, a colour on itself 1:1 */
    CHECK(fabs(ratio(0x000000u, 0xFFFFFFu) - 21.0) < 1e-9);
    CHECK(fabs(ratio(0x777777u, 0x777777u) - 1.0) < 1e-12);
    CHECK(over(0xFFFFFFu, 0.5, 0x000000u) == 0x808080u);
}

int main(void) {
    RUN_TEST(test_formula);
    RUN_TEST(test_text_pairs);
    RUN_TEST(test_non_text_pairs);
    RUN_TEST(test_glass_over_white);
    RUN_TEST(test_adaptive_tint);
    RUN_TEST(test_glass_panels);
    return TEST_EXIT();
}
