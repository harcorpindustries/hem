/*
 * The interface size (src/app/ui_scale.c; DESIGN.md, "Interface size"): 100 % is exactly the
 * system's scale; the 5 % steps; the density from a monitor's physical size; the comfortable
 * mode's fine-tuning toward a 21 arcminute capital height at 600 mm within its bounds; the
 * fallbacks when the size is missing or implausible; the floors (a 24 px row at least 24 CSS
 * reference pixels; 16 arcminutes in the comfortable mode); the work-area cap; and the layout
 * classes' hysteresis.
 */
#include "hem_test.h"

#include "app/theme.h"
#include "app/ui_scale.h"

#include <math.h>
#include <stdio.h>

static HemScreen screen(int w, int h, int mm_w, int mm_h, float os) {
    HemScreen s = {os, w, h, 0, mm_w, mm_h, 0, 0};
    return s;
}

static void test_density(void) {
    int src = -1;
    const HemScreen d24 = screen(1920, 1080, 531, 299, 1.0f);
    const double ppi = hem_screen_ppi(&d24, &src);
    CHECK(src == HEM_SCALE_PHYSICAL);
    CHECK(fabs(ppi - 91.8) < 0.5);
    /* macOS reports points: physical = points x scale */
    HemScreen mac = screen(1280, 800, 286, 179, 2.0f);
    mac.mode_in_points = 1;
    CHECK(fabs(hem_screen_ppi(&mac, &src) - 227.0) < 1.5 && src == HEM_SCALE_PHYSICAL);
    /* missing, a size in cm, a projector, a non-square aspect */
    const HemScreen none = screen(1920, 1080, 0, 0, 1.0f);
    CHECK(hem_screen_ppi(&none, &src) == 0.0 && src == HEM_SCALE_NO_SIZE);
    const HemScreen cm = screen(1920, 1080, 53, 30, 1.0f);
    CHECK(hem_screen_ppi(&cm, &src) == 0.0 && src == HEM_SCALE_IMPLAUSIBLE);
    const HemScreen proj = screen(1920, 1080, 2656, 1494, 1.0f);
    CHECK(hem_screen_ppi(&proj, &src) == 0.0 && src == HEM_SCALE_IMPLAUSIBLE);
    const HemScreen aspect = screen(1920, 1080, 160, 90 * 3, 1.0f);
    CHECK(hem_screen_ppi(&aspect, &src) == 0.0 && src == HEM_SCALE_IMPLAUSIBLE);
}

static void test_comfortable(void) {
    static const struct {
        const char *name;
        int w, h, mm_w, mm_h;
        float os;
    } k[] = {
        {"13 in laptop 2560 x 1600 @2x", 2560, 1600, 286, 179, 2.0f},
        {"24 in 1920 x 1080 @1x", 1920, 1080, 531, 299, 1.0f},
        {"27 in 2560 x 1440 @1x", 2560, 1440, 597, 336, 1.0f},
        {"32 in 3840 x 2160 @1.5x", 3840, 2160, 708, 399, 1.5f},
        {"32 in 3840 x 2160 @2x", 3840, 2160, 708, 399, 2.0f},
    };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; ++i) {
        const HemScreen s = screen(k[i].w, k[i].h, k[i].mm_w, k[i].mm_h, k[i].os);
        HemScaleInfo info;
        /* 100 %: exactly the system's scale, as HEM 1.8 drew */
        CHECK(hem_ui_scale_compute(&s, 100, 0, NULL) == k[i].os);
        /* comfortable for this screen */
        const float sc = hem_ui_scale_compute(&s, 100, 1, &info);
        printf("  %-30s %4.0f ppi: scale %.3f (x%.2f of the system's), capital %.1f'\n", k[i].name,
               info.ppi, sc, info.factor, info.cap_arcmin);
        CHECK(info.source == HEM_SCALE_PHYSICAL);
        /* within Auto's bounds of the system's scale (a sixteenth for the rounding), unless
         * the 16' floor raised it */
        CHECK(info.factor >= HEM_UI_AUTO_MIN - 1e-6);
        CHECK(info.floored || info.factor <= HEM_UI_AUTO_MAX + 0.0625);
        CHECK(info.cap_arcmin >= HEM_UI_ARCMIN_MIN);
        CHECK(fmodf(sc * 16.0f, 1.0f) == 0.0f);
    }
    /* a dense display where the system's scale is already large: Auto brings it toward 21' */
    const HemScreen big = screen(2560, 1600, 286, 179, 4.0f);
    HemScaleInfo bi;
    hem_ui_scale_compute(&big, 100, 1, &bi);
    CHECK(bi.factor < 1.0f);
    CHECK(fabs(bi.cap_arcmin - HEM_UI_ARCMIN_TARGET) < 2.5);
}

static void test_fallback(void) {
    /* no physical size: the system's scale, nothing finer */
    const HemScreen none = screen(1920, 1080, 0, 0, 1.5f);
    HemScaleInfo info;
    CHECK(hem_ui_scale_compute(&none, 100, 1, &info) == 1.5f);
    CHECK(info.source == HEM_SCALE_NO_SIZE && info.ppi == 0.0f);
    const HemScreen junk = screen(1920, 1080, 16, 9, 1.0f);
    CHECK(hem_ui_scale_compute(&junk, 100, 1, &info) == 1.0f &&
          info.source == HEM_SCALE_IMPLAUSIBLE);
    /* a chosen size: that share of the system's scale */
    CHECK(hem_ui_scale_compute(&none, 200, 0, NULL) == 3.0f);
    /* every 5 % step, exactly */
    CHECK(fabsf(hem_ui_scale_compute(&none, 115, 0, NULL) - 1.725f) < 1e-5f);
    /* below the system's scale with no density to check: as asked */
    CHECK(fabsf(hem_ui_scale_compute(&none, 75, 0, &info) - 1.125f) < 1e-5f && !info.floored);
}

static void test_floors(void) {
    /* a chosen size is the system's scale times the percentage, never floored: 75 % on a
     * 92 ppi monitor is 0.75 (2.5.8's 24 CSS px are the system's logical px) */
    const HemScreen d24 = screen(1920, 1080, 531, 299, 1.0f);
    HemScaleInfo info;
    CHECK(hem_ui_scale_compute(&d24, 75, 0, &info) == 0.75f && !info.floored);
    /* comfortable, 75 %: the floors hold there, the capital at 16' or more and a row at
     * least 24 CSS reference pixels */
    hem_ui_scale_compute(&d24, 75, 1, &info);
    CHECK(info.floored && info.cap_arcmin >= HEM_UI_ARCMIN_MIN);
    const double row_mm = HEM_UI_ROW * info.scale * 25.4 / info.ppi;
    const double ref_mm = HEM_UI_TARGET_CSS_PX * HEM_UI_VIEW_MM *
                          tan(HEM_UI_REF_PX_DEG * 3.14159265358979323846 / 180.0);
    CHECK(row_mm >= ref_mm - 1e-4); /* (the scale is a float) */
    /* the platform's own size (100 %) is never raised by a floor */
    hem_ui_scale_compute(&d24, 100, 0, &info);
    CHECK(info.scale == 1.0f && !info.floored);
}

static void test_macbook(void) {
    /* a 14 in MacBook Pro (M3 Pro): a 3024 x 1964 panel, 302 x 196 mm. macOS gives the mode in
     * points; at the default "1512 x 982" the backing store is the panel, 254 px per inch */
    HemScreen mbp = screen(1512, 982, 302, 196, 2.0f);
    mbp.mode_in_points = 1;
    mbp.work_w = 3024;
    mbp.work_h = 1900;
    int src = -1;
    CHECK(fabs(hem_screen_ppi(&mbp, &src) - 254.3) < 1.0 && src == HEM_SCALE_PHYSICAL);
    /* at "More Space", 1800 x 1169 points, HEM draws a 3600 x 2338 backing store that macOS
     * scales down onto the panel: 304 of the px HEM draws per inch, which is what sizes them */
    HemScreen more = screen(1800, 1169, 302, 196, 2.0f);
    more.mode_in_points = 1;
    more.work_w = 3600;
    more.work_h = 2276;
    CHECK(fabs(hem_screen_ppi(&more, &src) - 302.8) < 1.5);
    /* every choice its own size: 75, 100 and 125 % are 1.5, 2.0 and 2.5, on both settings */
    const HemScreen *both[2] = {&mbp, &more};
    for (int k = 0; k < 2; ++k) {
        HemScaleInfo i75, i100, i125;
        const float s75 = hem_ui_scale_compute(both[k], 75, 0, &i75);
        const float s100 = hem_ui_scale_compute(both[k], 100, 0, &i100);
        const float s125 = hem_ui_scale_compute(both[k], 125, 0, &i125);
        printf("  MacBook Pro 14 in (%s): 75 %% %.3f, 100 %% %.3f, 125 %% %.3f, at most %d %%\n",
               k ? "More Space" : "default", s75, s100, s125, i100.max_pct);
        CHECK(s75 == 1.5f && s100 == 2.0f && s125 == 2.5f);
        CHECK(s75 < s100 && s100 < s125);
        CHECK(i75.pct == 75 && i100.pct == 100 && i125.pct == 125);
    }
    /* the work area's end: 200 % on the default setting would leave 756 x 475 points, so the
     * slider ends at the largest 5 % step that leaves 960 x 540 (155 %), and 200 % is held at
     * the cap, which the size in effect reports (156 %) */
    HemScaleInfo top;
    hem_ui_scale_compute(&mbp, 200, 0, &top);
    CHECK(top.capped && top.max_pct == 155 && top.pct >= top.max_pct && top.pct < 160);
}

static void test_work_area_cap(void) {
    /* 200 % on a 13 in laptop at 2x would leave 640 x 400 logical px: held at the largest
     * scale that leaves the 960 x 540 the layout is proven at */
    HemScreen lap = screen(2560, 1600, 286, 179, 2.0f);
    lap.work_w = 2560;
    lap.work_h = 1600;
    HemScaleInfo info;
    const float s = hem_ui_scale_compute(&lap, 200, 0, &info);
    CHECK(info.capped);
    CHECK(2560.0f / s >= (float)HEM_UI_LEAST_W && 1600.0f / s >= (float)HEM_UI_LEAST_H - 1.0f);
    CHECK(s < 4.0f);
    /* a 1920 x 1080 monitor at 200 %: exactly 960 x 540, not held */
    HemScreen fhd = screen(1920, 1080, 0, 0, 1.0f);
    fhd.work_w = 1920;
    fhd.work_h = 1080;
    CHECK(hem_ui_scale_compute(&fhd, 200, 0, &info) == 2.0f && !info.capped);
}

static void test_layout_class(void) {
    CHECK(hem_layout_class(1000.0f, -1) == HEM_LAYOUT_COMPACT);
    CHECK(hem_layout_class(1600.0f, -1) == HEM_LAYOUT_REGULAR);
    CHECK(hem_layout_class(2560.0f, -1) == HEM_LAYOUT_WIDE);
    /* hysteresis: a class holds within 40 px past its breakpoint */
    CHECK(hem_layout_class(1220.0f, HEM_LAYOUT_COMPACT) == HEM_LAYOUT_COMPACT);
    CHECK(hem_layout_class(1250.0f, HEM_LAYOUT_COMPACT) == HEM_LAYOUT_REGULAR);
    CHECK(hem_layout_class(1180.0f, HEM_LAYOUT_REGULAR) == HEM_LAYOUT_REGULAR);
    CHECK(hem_layout_class(1150.0f, HEM_LAYOUT_REGULAR) == HEM_LAYOUT_COMPACT);
    CHECK(hem_layout_class(2220.0f, HEM_LAYOUT_REGULAR) == HEM_LAYOUT_REGULAR);
    CHECK(hem_layout_class(2250.0f, HEM_LAYOUT_REGULAR) == HEM_LAYOUT_WIDE);
    CHECK(hem_layout_class(2170.0f, HEM_LAYOUT_WIDE) == HEM_LAYOUT_WIDE);
    CHECK(hem_layout_class(2150.0f, HEM_LAYOUT_WIDE) == HEM_LAYOUT_REGULAR);
    /* a jump across both: no hysteresis to hold it */
    CHECK(hem_layout_class(900.0f, HEM_LAYOUT_WIDE) == HEM_LAYOUT_COMPACT);
}

int main(void) {
    RUN_TEST(test_density);
    RUN_TEST(test_comfortable);
    RUN_TEST(test_fallback);
    RUN_TEST(test_floors);
    RUN_TEST(test_macbook);
    RUN_TEST(test_work_area_cap);
    RUN_TEST(test_layout_class);
    return TEST_EXIT();
}
