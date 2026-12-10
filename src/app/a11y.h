/*
 * Accessibility checks on the app's controls, as plain geometry and colour so they can be
 * tested on their own (tests/unit/test_a11y.c) and run on the live app (`hem --a11y-test`,
 * which reads the widgets' audit from ui_widgets.h). Each check follows the procedure of one
 * WCAG 2.2 success criterion (W3C Recommendation, 12 December 2024 update), as DESIGN.md
 * ("Accessibility") lists:
 *
 *   - contrast ratio: the WCAG 2.x relative-luminance formula (1.4.3, 1.4.11, 2.4.13);
 *   - target size (minimum), 2.5.8: a target at least 24 x 24 CSS px, or one whose 24 px
 *     circle, centred on it, meets no other target nor another undersized target's circle;
 *   - focus not obscured (minimum), 2.4.11: the focused control is not entirely hidden by
 *     content drawn over it;
 *   - focus order, 2.4.3: Tab moves in reading order within a column (down, or across a row).
 *
 * Rectangles are in logical pixels (the app's pixels divided by its scale), which play the
 * part of CSS pixels.
 */
#ifndef HEM_APP_A11Y_H
#define HEM_APP_A11Y_H

typedef struct HemA11yRect {
    float x, y, w, h;
} HemA11yRect;

#define HEM_A11Y_TARGET_MIN 24.0f /* WCAG 2.2 SC 2.5.8, CSS px */
#define HEM_A11Y_FOCUS_MIN  3.0   /* focus ring against what it sits on (1.4.11, 2.4.13) */

/** WCAG 2.x contrast ratio of two 0xRRGGBB colours (1 to 21). */
double hem_a11y_contrast(unsigned a, unsigned b);

/** 1 when target i of `t` (n of them) passes SC 2.5.8 by size or by spacing. */
int hem_a11y_target_ok(const HemA11yRect *t, int n, int i, float min);

/** 1 when `r` is entirely covered by the union of `over` (n rectangles): SC 2.4.11 fails. */
int hem_a11y_hidden(HemA11yRect r, const HemA11yRect *over, int n);

/** 1 when Tab going from `a` to `b` keeps reading order: either they are in different columns
 *  (no horizontal overlap) or `b` is not above `a` (by more than `slack`). */
int hem_a11y_order_ok(HemA11yRect a, HemA11yRect b, float slack);

/** 1 when `a` and `b` overlap by more than a pixel without one containing the other: two
 *  controls drawn over each other (a layout that broke at a larger interface size). */
int hem_a11y_collide(HemA11yRect a, HemA11yRect b);

#endif
