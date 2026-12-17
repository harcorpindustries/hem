/*
 * The welcome screen's background (src/app/welcome_bg.c, the same sums as shaders/backdrop.wgsl;
 * DESIGN.md, "Start screen"):
 *
 *   - the page's text keeps 4.5:1 over every frame (WCAG 2.2 1.4.3): the page is one glass
 *     layer, whose adaptive tint follows the brightest channel anywhere under it; over every
 *     sampled point of every sampled frame, with that tint, label and label-2 keep 4.5:1, while
 *     label-3 would not (so it stays off glass, rule (a));
 *   - nothing flashes (WCAG 2.2 2.3.1): no point's relative luminance changes by 0.1 or more
 *     within a third of a second, even before the glass's blur and tint, and every cycle is
 *     20 s or longer;
 *   - it is bright: its lights reach most of full brightness;
 *   - it moves only when it may: the welcome screen open on the main window, focused, glass
 *     drawn, motion not reduced and not paused.
 */
#include "hem_test.h"

#include "app/glass_tint.h"
#include "app/theme.h"
#include "app/welcome_bg.h"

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

static unsigned hex_of(const float rgb[3]) {
    unsigned out = 0;
    for (int i = 0; i < 3; ++i) {
        out = out << 8 | (unsigned)floor(rgb[i] * 255.0f + 0.5f);
    }
    return out;
}

static unsigned max_channel(unsigned hex) {
    const unsigned r = (hex >> 16) & 0xFFu, g = (hex >> 8) & 0xFFu, b = hex & 0xFFu;
    const unsigned m = r > g ? r : g;
    return m > b ? m : b;
}

/* a 1600 x 900 window at 1x and a 1440 x 900 one at 2x, sampled on a 48 x 27 grid */
#define NX 48
#define NY 27
static const float k_sizes[2][3] = {{1600.0f, 900.0f, 1.0f}, {2880.0f, 1800.0f, 2.0f}};

static void test_text_on_every_frame(void) {
    double worst1 = 100.0, worst2 = 100.0, best3 = 0.0;
    unsigned brightest = 0;
    static unsigned frame[NY][NX];
    for (int s = 0; s < 2; ++s) {
        const float w = k_sizes[s][0], h = k_sizes[s][1], sc = k_sizes[s][2];
        /* every 0.5 s over 400 s: past the longest cycle and many of the others */
        for (double t = 0.0; t < 400.0; t += 0.5) {
            unsigned top = 0;
            for (int j = 0; j < NY; ++j) {
                for (int i = 0; i < NX; ++i) {
                    float rgb[3];
                    hem_welcome_color(((float)i + 0.5f) * w / NX, ((float)j + 0.5f) * h / NY, w, h,
                                      sc, t, rgb);
                    frame[j][i] = hex_of(rgb);
                    const unsigned m = max_channel(frame[j][i]);
                    top = m > top ? m : top;
                }
            }
            brightest = top > brightest ? top : brightest;
            /* the glass measures the brightest channel of its blurred backdrop: never more
             * than the brightest point, so this tint is the least it can take */
            const double tint = hem_glass_tint_for(top / 255.0, 0.0);
            for (int j = 0; j < NY; ++j) {
                for (int i = 0; i < NX; ++i) {
                    const unsigned glass = over(HEM_COL_WHITE, HEM_UI_GLASS_FILL,
                                                over(HEM_COL_BLACK, tint, frame[j][i]));
                    const double l1 = ratio(HEM_COL_TITLE, glass), l2 = ratio(HEM_COL_TEXT, glass),
                                 l3 = ratio(HEM_COL_TEXT_DIM, glass);
                    worst1 = l1 < worst1 ? l1 : worst1;
                    worst2 = l2 < worst2 ? l2 : worst2;
                    best3 = l3 > best3 ? l3 : best3;
                }
            }
        }
    }
    printf("  brightest channel %u / 255; on the page's glass label at least %.2f:1, label-2 "
           "%.2f:1; label-3 at most %.2f:1 (kept off glass)\n",
           brightest, worst1, worst2, best3);
    CHECK(worst1 >= 4.5);
    CHECK(worst2 >= 4.5);
    CHECK(brightest >= 200); /* a bright background, as designed */
}

static void test_no_flashing(void) {
    /* WCAG 2.2 2.3.1 (general flash threshold): a flash is a pair of opposing changes in
     * relative luminance of 0.1 or more. Checked at the frame rate, over a third of a second,
     * before the glass (which only blurs and darkens it) */
    CHECK(HEM_WELCOME_WARM_S >= 20.0 && HEM_WELCOME_COOL_S >= 20.0);
    CHECK(HEM_WELCOME_DEEP_S >= 20.0 && HEM_WELCOME_RING_S >= 20.0);
    const double step = 1.0 / HEM_WELCOME_FPS, third = 1.0 / 3.0;
    double worst = 0.0;
    for (int s = 0; s < 2; ++s) {
        const float w = k_sizes[s][0], h = k_sizes[s][1], sc = k_sizes[s][2];
        for (int j = 0; j < NY; ++j) {
            for (int i = 0; i < NX; ++i) {
                /* a finer grid near the ripples' rings would see the same: a ring is 0.05 of
                 * white at most */
                const float x = ((float)i + 0.37f) * w / NX, y = ((float)j + 0.61f) * h / NY;
                for (double t = 0.0; t < 40.0; t += step) {
                    float a[3], b[3];
                    hem_welcome_color(x, y, w, h, sc, t, a);
                    hem_welcome_color(x, y, w, h, sc, t + third, b);
                    const double d = fabs(luminance(hex_of(a)) - luminance(hex_of(b)));
                    worst = d > worst ? d : worst;
                }
            }
        }
    }
    printf("  the largest change of relative luminance within 1/3 s: %.4f (a flash needs 0.1)\n",
           worst);
    CHECK(worst < 0.1);
}

static void test_moving(void) {
    CHECK(hem_welcome_moving(1, 1, 1, 0, 0, 1));
    CHECK(!hem_welcome_moving(0, 1, 1, 0, 0, 1)); /* the welcome screen closed */
    CHECK(!hem_welcome_moving(1, 0, 1, 0, 0, 1)); /* another window */
    CHECK(!hem_welcome_moving(1, 1, 0, 0, 0, 1)); /* in the background */
    CHECK(!hem_welcome_moving(1, 1, 1, 1, 0, 1)); /* glass solid: not seen */
    CHECK(!hem_welcome_moving(1, 1, 1, 0, 1, 1)); /* Reduce motion */
    CHECK(!hem_welcome_moving(1, 1, 1, 0, 0, 0)); /* paused */
}

static void test_still_is_still(void) {
    /* the same time gives the same picture: held still, it doesn't change */
    float a[3], b[3];
    hem_welcome_color(400.0f, 300.0f, 1600.0f, 900.0f, 1.0f, 12.5, a);
    hem_welcome_color(400.0f, 300.0f, 1600.0f, 900.0f, 1.0f, 12.5, b);
    CHECK(a[0] == b[0] && a[1] == b[1] && a[2] == b[2]);
}

int main(void) {
    RUN_TEST(test_text_on_every_frame);
    RUN_TEST(test_no_flashing);
    RUN_TEST(test_moving);
    RUN_TEST(test_still_is_still);
    return TEST_EXIT();
}
