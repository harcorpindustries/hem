/*
 * The HARCORP wordmark's sizing rules (src/app/brand_fit.h): across the desktop window sizes,
 * display scales and interface sizes HEM supports, the wordmark is never under its least
 * height, never wider than its room, shrinks its padding before itself, and is left out only
 * when even its least size does not fit.
 */
#include "hem_test.h"

#include "app/brand_fit.h"
#include "app/theme.h"

#include <math.h>
#include <stdio.h>

#define ASPECT (1035.0f / 147.0f) /* the artwork's viewBox */

static void test_header_height(void) {
    CHECK_NEAR(hem_brand_header_h(1024.0f), HEM_UI_BRAND_HEADER_H, 0.0);
    CHECK_NEAR(hem_brand_header_h(1280.0f), 16.0, 0.0);
    CHECK_NEAR(hem_brand_header_h(1440.0f), 18.0, 0.0);
    CHECK_NEAR(hem_brand_header_h(1600.0f), 20.0, 0.0);
    CHECK_NEAR(hem_brand_header_h(3840.0f), HEM_UI_BRAND_HEADER_MAX_H, 0.0);
    float last = 0.0f;
    for (int k = 60; k <= 400; ++k) {
        const float h = hem_brand_header_h((float)k * 10.0f);
        CHECK(h >= HEM_UI_BRAND_MIN_H && h <= HEM_UI_BRAND_HEADER_MAX_H);
        CHECK(h >= last); /* grows with the window, never shrinks */
        last = h;
    }
}

/* every combination: the wordmark fits its room, is whole pixels and never under the least */
static void test_never_below_least(void) {
    static const float scales[] = {1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f, 3.0f};
    static const float ui[] = {1.0f, 1.25f, 1.5f, 2.0f};
    int shown = 0, tight = 0, hidden = 0;
    for (size_t i = 0; i < sizeof scales / sizeof scales[0]; ++i) {
        for (size_t j = 0; j < sizeof ui / sizeof ui[0]; ++j) {
            const float s = scales[i] * ui[j];
            for (int k = 0; k <= 172; ++k) {
                const float room = (float)k * 7.0f;
                const float lead = HEM_UI_BRAND_GAP + HEM_UI_BRAND_PAD + 1.0f;
                const float lead_t = HEM_UI_BRAND_GAP_TIGHT + HEM_UI_BRAND_PAD_TIGHT + 1.0f;
                const HemBrandFit f = hem_brand_fit(HEM_UI_BRAND_HEADER_MAX_H, HEM_UI_BRAND_MIN_H,
                                                    ASPECT, room * s, lead, lead_t, s);
                if (!f.show) {
                    /* left out only when the least size does not fit with the tight padding */
                    const float least = ceilf(HEM_UI_BRAND_MIN_H * s - 0.001f);
                    CHECK(roundf(least * ASPECT) + roundf(lead_t * s) > room * s);
                    ++hidden;
                    continue;
                }
                ++shown;
                tight += f.tight;
                CHECK(f.h >= HEM_UI_BRAND_MIN_H * s - 0.5f);
                CHECK(f.h <= roundf(HEM_UI_BRAND_HEADER_MAX_H * s));
                CHECK(f.h == floorf(f.h) && f.w == floorf(f.w));
                CHECK(fabsf(f.w - roundf(f.h * ASPECT)) < 0.5f);
                CHECK(f.w + roundf((f.tight ? lead_t : lead) * s) <= room * s + 0.01f);
                if (f.h < roundf(HEM_UI_BRAND_HEADER_MAX_H * s)) {
                    CHECK(f.tight); /* the padding shrank before the wordmark did */
                }
            }
        }
    }
    printf("  %d fits (%d with tight padding), %d left out\n", shown, tight, hidden);
    CHECK(shown > 0 && tight > 0 && hidden > 0);
}

/* the About sheet's card (480 logical px, 432 for the wordmark) holds the full 24 px size */
static void test_about(void) {
    for (int k = 4; k <= 24; ++k) {
        const float s = (float)k * 0.25f;
        const HemBrandFit f = hem_brand_fit(HEM_UI_BRAND_ABOUT_H, HEM_UI_BRAND_MIN_H, ASPECT,
                                            432.0f * s, 0.0f, 0.0f, s);
        CHECK(f.show && !f.tight);
        CHECK_NEAR(f.h, roundf(HEM_UI_BRAND_ABOUT_H * s), 0.0);
    }
}

static void test_degenerate(void) {
    CHECK(!hem_brand_fit(16.0f, 16.0f, ASPECT, 1000.0f, 0.0f, 0.0f, 0.0f).show);
    CHECK(!hem_brand_fit(16.0f, 16.0f, 0.0f, 1000.0f, 0.0f, 0.0f, 1.0f).show);
    CHECK(!hem_brand_fit(16.0f, 16.0f, ASPECT, -5.0f, 0.0f, 0.0f, 1.0f).show);
}

int main(void) {
    RUN_TEST(test_header_height);
    RUN_TEST(test_never_below_least);
    RUN_TEST(test_about);
    RUN_TEST(test_degenerate);
    return TEST_EXIT();
}
