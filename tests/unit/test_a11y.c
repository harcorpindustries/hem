/*
 * Accessibility checks that need no window (the live app is checked by gui.a11y and
 * gui.a11y_size, `hem --a11y-test`). Each follows the procedure of a WCAG 2.2 success
 * criterion; DESIGN.md ("Accessibility") maps them.
 *
 *   - 2.4.7 / 2.4.13 / 1.4.11: the focus ring (70 % white, 3 px, 2 px outside the control) is
 *     at least 3:1 against every surface it can be drawn on, and so are the selected-item fill
 *     and the switch track (unit.contrast checks every pair of the design-token map);
 *   - 2.5.8: the target-size rule, its spacing exception included;
 *   - 2.4.11: "entirely hidden" against overlays;
 *   - 2.4.3: the reading-order rule the Tab walk uses;
 *   - 1.4.4: the interface size steps from 100 % to 200 %.
 */
#include "hem_test.h"

#include "app/a11y.h"
#include "app/prefs.h"
#include "app/theme.h"

#include <math.h>
#include <stdio.h>

typedef struct Named {
    const char *name;
    unsigned hex;
} Named;

static const Named k_surfaces[] = {
    {"BG", HEM_COL_BG},         {"PANEL", HEM_COL_PANEL}, {"RAISED", HEM_COL_RAISED},
    {"HEADER", HEM_COL_HEADER}, {"HOVER", HEM_COL_HOVER}, {"PRESSED", HEM_COL_PRESSED},
    {"FIELD", HEM_COL_FIELD},
};
#define N_SURFACES ((int)(sizeof k_surfaces / sizeof k_surfaces[0]))

/* fg at alpha a over bg, 8 bits per channel */
static unsigned over(unsigned fg, unsigned a, unsigned bg) {
    unsigned out = 0;
    for (int shift = 16; shift >= 0; shift -= 8) {
        const unsigned f = (fg >> shift) & 0xFFu, b = (bg >> shift) & 0xFFu;
        out |= ((f * a + b * (255u - a) + 127u) / 255u) << shift;
    }
    return out;
}

/* fg drawn at alpha a (255: opaque) on every surface: at least min against that surface */
static void at_least(const char *what, unsigned fg, unsigned a, double min) {
    for (int s = 0; s < N_SURFACES; ++s) {
        const double r = hem_a11y_contrast(over(fg, a, k_surfaces[s].hex), k_surfaces[s].hex);
        if (r < min) {
            fprintf(stderr, "  %s on %s: %.2f:1, below %.1f:1\n", what, k_surfaces[s].name, r, min);
        }
        CHECK(r >= min);
    }
}

static void test_contrast_formula(void) {
    CHECK(fabs(hem_a11y_contrast(0x000000u, 0xFFFFFFu) - 21.0) < 1e-9);
    CHECK(fabs(hem_a11y_contrast(0x777777u, 0x777777u) - 1.0) < 1e-12);
}

static void test_focus_visible(void) {
    /* the ring is 70 % white, 3 px wide and 2 px outside the control, on whatever surface is
     * around it: at least 3:1 against each, so it is seen against what it replaces */
    CHECK(HEM_UI_FOCUS_W >= 2.0f); /* 2.4.13: at least 2 px thick */
    at_least("focus ring", HEM_COL_FOCUS, HEM_A_FOCUS, HEM_A11Y_FOCUS_MIN);
    /* a primary button is white: its ring sits on the surface around it, with a 2 px gap of
     * that surface, so the ring never touches the fill */
    printf("  focus ring: >= %.1f:1 on every surface\n", HEM_A11Y_FOCUS_MIN);
}

static void test_states_not_colour_only(void) {
    /* a selected item is a white fill with black text; the switch's track on and off */
    at_least("selected item (PRIMARY)", HEM_COL_PRIMARY, 255u, 3.0);
    CHECK(hem_a11y_contrast(HEM_COL_ON_PRIMARY, HEM_COL_PRIMARY) >= 4.5);
    CHECK(hem_a11y_contrast(HEM_COL_PRIMARY, HEM_COL_PANEL) >= 3.0);
    CHECK(hem_a11y_contrast(HEM_COL_TOGGLE_OFF, HEM_COL_PANEL) >= 3.0); /* switch track, off */
    CHECK(hem_a11y_contrast(HEM_COL_TOGGLE_OFF, HEM_COL_RAISED) >= 3.0);
}

/* The Sketch view's state colours (DESIGN.md "Sketcher"): each stands out from the view's
 * well and from the glass cards' solid patch at 3:1 or more (WCAG 2.2 SC 1.4.11), and the
 * hint and value text at 4.5:1 (SC 1.4.3); the states also differ by more than colour
 * (clashing curves are dashed, the legend and the conflict card say it in words). */
static void test_sketch_colours(void) {
    const unsigned state[5] = {HEM_COL_SK_UNDER, HEM_COL_SK_DEFINED, HEM_COL_SK_CONFLICT,
                               HEM_COL_SK_SNAP, HEM_COL_SK_INFO};
    for (int i = 0; i < 5; ++i) {
        CHECK(hem_a11y_contrast(state[i], HEM_COL_PLOT_WELL) >= 3.0);
        CHECK(hem_a11y_contrast(state[i], HEM_COL_RAISED) >= 3.0);
    }
    CHECK(hem_a11y_contrast(HEM_COL_TEXT, HEM_COL_RAISED) >= 4.5);
    CHECK(hem_a11y_contrast(HEM_COL_TITLE, HEM_COL_SK_KBD) >= 4.5);
    CHECK(hem_a11y_contrast(HEM_COL_ON_PRIMARY, HEM_COL_PRIMARY) >= 4.5); /* the active tool */
}

static void test_target_size(void) {
    /* big enough */
    const HemA11yRect big[2] = {{0, 0, 24, 24}, {24, 0, 100, 24}};
    CHECK(hem_a11y_target_ok(big, 2, 0, HEM_A11Y_TARGET_MIN));
    CHECK(hem_a11y_target_ok(big, 2, 1, HEM_A11Y_TARGET_MIN));
    /* 16 x 16 alone: the spacing exception holds */
    const HemA11yRect lone[2] = {{0, 0, 16, 16}, {40, 0, 24, 24}};
    CHECK(hem_a11y_target_ok(lone, 2, 0, HEM_A11Y_TARGET_MIN));
    /* 16 x 16 next to another target: the 24 px circle meets it */
    const HemA11yRect tight[2] = {{0, 0, 16, 16}, {18, 0, 24, 24}};
    CHECK(!hem_a11y_target_ok(tight, 2, 0, HEM_A11Y_TARGET_MIN));
    /* two small ones whose circles overlap (centres 20 px apart) */
    const HemA11yRect pair[2] = {{0, 0, 16, 16}, {20, 0, 16, 16}};
    CHECK(!hem_a11y_target_ok(pair, 2, 0, HEM_A11Y_TARGET_MIN));
    /* ... and 24 px apart: allowed */
    const HemA11yRect spaced[2] = {{0, 0, 16, 16}, {24, 0, 16, 16}};
    CHECK(hem_a11y_target_ok(spaced, 2, 0, HEM_A11Y_TARGET_MIN));
}

static void test_hidden(void) {
    const HemA11yRect r = {10, 10, 20, 20};
    const HemA11yRect cover = {0, 0, 100, 100};
    const HemA11yRect half = {0, 0, 20, 100};
    CHECK(hem_a11y_hidden(r, &cover, 1));
    CHECK(!hem_a11y_hidden(r, &half, 1));
    const HemA11yRect two[2] = {{0, 0, 20, 100}, {20, 0, 20, 100}};
    CHECK(hem_a11y_hidden(r, two, 2)); /* covered by the two together */
    CHECK(!hem_a11y_hidden(r, NULL, 0));
}

static void test_order(void) {
    const HemA11yRect top = {0, 0, 100, 24}, below = {0, 32, 100, 24};
    const HemA11yRect right = {120, 0, 50, 24};
    CHECK(hem_a11y_order_ok(top, below, 4.0f));
    CHECK(!hem_a11y_order_ok(below, top, 4.0f));  /* up within a column */
    CHECK(hem_a11y_order_ok(top, right, 4.0f));   /* across a row */
    CHECK(hem_a11y_order_ok(below, right, 4.0f)); /* to the next column */
}

static void test_collide(void) {
    const HemA11yRect a = {0, 0, 50, 24}, b = {40, 0, 50, 24}, in = {5, 5, 10, 10};
    CHECK(hem_a11y_collide(a, b));
    CHECK(!hem_a11y_collide(a, in)); /* a control inside a row is not a collision */
    const HemA11yRect touch = {50, 0, 50, 24};
    CHECK(!hem_a11y_collide(a, touch));
}

static void test_interface_size(void) {
    /* text and controls go from 75 % to 200 % (1.4.4) in 5 % steps */
    CHECK(hem_ui_size_clamp(50) == HEM_UI_SIZE_MIN);
    CHECK(hem_ui_size_clamp(100) == 100);
    CHECK(hem_ui_size_clamp(132) == 130); /* 5 % steps */
    CHECK(hem_ui_size_clamp(133) == 135);
    CHECK(hem_ui_size_clamp(200) == 200);
    CHECK(hem_ui_size_clamp(400) == HEM_UI_SIZE_MAX);
    CHECK(HEM_UI_SIZE_MAX >= 200);
}

int main(void) {
    RUN_TEST(test_contrast_formula);
    RUN_TEST(test_focus_visible);
    RUN_TEST(test_states_not_colour_only);
    RUN_TEST(test_target_size);
    RUN_TEST(test_sketch_colours);
    RUN_TEST(test_hidden);
    RUN_TEST(test_order);
    RUN_TEST(test_collide);
    RUN_TEST(test_interface_size);
    return TEST_EXIT();
}
