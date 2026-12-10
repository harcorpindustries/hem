/*
 * WCAG AA contrast of the theme (src/app/theme.h): every colour used for text is at least 4.5:1
 * on every surface it can sit on, by the WCAG 2.x relative-luminance formula. A palette change
 * that breaks a pair fails here, with the pair and its ratio.
 */
#include "hem_test.h"

#include "app/theme.h"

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

typedef struct Named {
    const char *name;
    unsigned hex;
} Named;

static void test_text_on_surfaces(void) {
    static const Named text[] = {
        {"TITLE", HEM_COL_TITLE},   {"TEXT", HEM_COL_TEXT}, {"TEXT_DIM", HEM_COL_TEXT_DIM},
        {"ACCENT", HEM_COL_ACCENT}, {"WARN", HEM_COL_WARN}, {"ALERT", HEM_COL_ALERT},
    };
    static const Named surface[] = {
        {"BG", HEM_COL_BG},       {"PANEL", HEM_COL_PANEL},     {"HEADER", HEM_COL_HEADER},
        {"HOVER", HEM_COL_HOVER}, {"PRESSED", HEM_COL_PRESSED},
    };
    double lowest = 100.0;
    for (size_t t = 0; t < sizeof text / sizeof text[0]; ++t) {
        for (size_t s = 0; s < sizeof surface / sizeof surface[0]; ++s) {
            const double r = ratio(text[t].hex, surface[s].hex);
            if (r < 4.5) {
                fprintf(stderr, "  %s on %s: %.2f:1, below AA (4.5:1)\n", text[t].name,
                        surface[s].name, r);
            }
            CHECK(r >= 4.5);
            lowest = r < lowest ? r : lowest;
        }
    }
    printf("  lowest text contrast %.2f:1\n", lowest);
}

static void test_formula(void) {
    /* black on white is 21:1, a colour on itself 1:1 */
    CHECK(fabs(ratio(0x000000u, 0xFFFFFFu) - 21.0) < 1e-9);
    CHECK(fabs(ratio(0x777777u, 0x777777u) - 1.0) < 1e-12);
}

int main(void) {
    RUN_TEST(test_formula);
    RUN_TEST(test_text_on_surfaces);
    return TEST_EXIT();
}
