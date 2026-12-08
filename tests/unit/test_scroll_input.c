/* Trackpad navigation: telling wheels from trackpads, zoom and scrub arithmetic. */
#include "hem_test.h"

#include "io/scroll_input.h"

#include <math.h>

static void test_classify_system_hint(void) {
    HemScrollClassifier c;
    hem_scroll_classifier_init(&c);
    /* what the system says wins, whatever the amounts look like */
    CHECK(hem_scroll_classify(&c, 0.0, 0.0, 1.0, 1) == HEM_SCROLL_TRACKPAD);
    CHECK(hem_scroll_classify(&c, 0.01, 0.0, 0.37, 0) == HEM_SCROLL_WHEEL);
}

static void test_classify_amounts(void) {
    HemScrollClassifier c;
    hem_scroll_classifier_init(&c);
    /* a notched wheel: whole vertical steps */
    CHECK(hem_scroll_classify(&c, 0.0, 0.0, 1.0, -1) == HEM_SCROLL_WHEEL);
    CHECK(hem_scroll_classify(&c, 0.05, 0.0, -2.0, -1) == HEM_SCROLL_WHEEL);
    /* fractional amounts: a trackpad or precision touchpad */
    CHECK(hem_scroll_classify(&c, 1.0, 0.0, 0.35, -1) == HEM_SCROLL_TRACKPAD);
    /* a whole step inside the same gesture stays a trackpad */
    CHECK(hem_scroll_classify(&c, 1.02, 0.0, 1.0, -1) == HEM_SCROLL_TRACKPAD);
    /* after a pause, a whole step is a wheel again */
    CHECK(hem_scroll_classify(&c, 2.0, 0.0, 1.0, -1) == HEM_SCROLL_WHEEL);
    /* any sideways part: a trackpad (wheels scroll vertically) */
    CHECK(hem_scroll_classify(&c, 3.0, 1.0, 0.0, -1) == HEM_SCROLL_TRACKPAD);
}

static void test_zoom(void) {
    /* proportional: two half steps zoom as much as one whole step */
    const double half = hem_scroll_zoom_factor(0.5, 0);
    CHECK_NEAR(half * half, hem_scroll_zoom_factor(1.0, 0), 1e-12);
    CHECK_NEAR(hem_scroll_zoom_factor(1.0, 0), 1.15, 1e-12);
    /* momentum does not zoom; huge events are capped */
    CHECK_NEAR(hem_scroll_zoom_factor(3.0, 1), 1.0, 0.0);
    CHECK_NEAR(hem_scroll_zoom_factor(50.0, 0), 2.0, 0.0);
    CHECK_NEAR(hem_scroll_zoom_factor(-50.0, 0), 0.5, 0.0);
    CHECK_NEAR(hem_scroll_zoom_factor(NAN, 0), 1.0, 0.0);
    /* pinching out and back in returns to the start */
    CHECK_NEAR(hem_pinch_zoom_factor(0.1) * hem_pinch_zoom_factor(-0.1), 1.0, 1e-12);
    CHECK_NEAR(hem_pinch_zoom_factor(5.0), 2.0, 0.0);
}

static void test_zoom_about(void) {
    float zoom = 1.0f, px = 0.0f, py = 0.0f;
    /* the point under the cursor stays put: (100, -40) from the centre, zoom 2x */
    const double cx = 100.0, cy = -40.0;
    const double before_x = (cx - px) / zoom, before_y = (cy - py) / zoom;
    CHECK_NEAR(hem_zoom_about(&zoom, &px, &py, 2.0, cx, cy, 0.25, 40.0), 2.0, 1e-9);
    CHECK_NEAR(zoom, 2.0, 1e-6);
    CHECK_NEAR((cx - px) / zoom, before_x, 1e-4);
    CHECK_NEAR((cy - py) / zoom, before_y, 1e-4);
    /* clamped at the limits; the applied factor says so */
    zoom = 39.0f;
    CHECK_NEAR(hem_zoom_about(&zoom, &px, &py, 2.0, 0.0, 0.0, 0.25, 40.0), 40.0 / 39.0, 1e-6);
    CHECK_NEAR(zoom, 40.0, 1e-5);
}

static void test_pixels_and_scrub(void) {
    /* macOS: 10 points per unit, 2 pixels per point */
    CHECK_NEAR(hem_scroll_pixels(1.5, 10.0, 2.0), 30.0, 1e-12);
    CHECK_NEAR(hem_scroll_pixels(NAN, 10.0, 2.0), 0.0, 0.0);
    /* 101 frames on a 500 px bar: 5 px per frame -> 6 px minimum */
    double carry = 0.0;
    CHECK(hem_scroll_scrub_frames(4.0, 500.0, 101, &carry) == 0);
    CHECK(hem_scroll_scrub_frames(4.0, 500.0, 101, &carry) == 1); /* 8 px so far */
    CHECK_NEAR(carry, 2.0 / 6.0, 1e-9);
    CHECK(hem_scroll_scrub_frames(-20.0, 500.0, 101, &carry) == -3);
    /* 11 frames on 500 px: 50 px per frame */
    carry = 0.0;
    CHECK(hem_scroll_scrub_frames(120.0, 500.0, 11, &carry) == 2);
    CHECK(hem_scroll_scrub_frames(10.0, 500.0, 1, &carry) == 0);
    CHECK_NEAR(carry, 0.0, 0.0);
}

int main(void) {
    RUN_TEST(test_classify_system_hint);
    RUN_TEST(test_classify_amounts);
    RUN_TEST(test_zoom);
    RUN_TEST(test_zoom_about);
    RUN_TEST(test_pixels_and_scrub);
    return TEST_EXIT();
}
