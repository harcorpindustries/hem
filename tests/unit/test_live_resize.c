/* The rules for frames drawn while a window is resized (src/app/live_resize.h): a frame is
 * never drawn inside another, callbacks draw only in the loop's wait for events and not in
 * the app's input handlers, a minimised window is not drawn, and a size change with the
 * refresh after it draws once. */
#include "app/live_resize.h"

#include <stdio.h>

static int g_fail;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond);               \
            ++g_fail;                                                                              \
        }                                                                                          \
    } while (0)

/* Outside the wait, every callback leaves the frame to the loop. */
static void test_outside_wait(void) {
    HemLive l;
    HemLiveMark m;
    hem_live_init(&l);
    hem_live_mark_init(&m);
    CHECK(hem_live_decide(&l, &m, 800, 600) == HEM_LIVE_DEFER);
    hem_live_wait_begin(&l);
    CHECK(hem_live_decide(&l, &m, 800, 600) == HEM_LIVE_DRAW);
    hem_live_wait_end(&l);
    CHECK(hem_live_decide(&l, &m, 800, 600) == HEM_LIVE_DEFER);
}

/* In a frame (the loop's or a callback's), callbacks are refused and nothing nests. */
static void test_busy(void) {
    HemLive l;
    HemLiveMark m;
    hem_live_init(&l);
    hem_live_mark_init(&m);
    hem_live_wait_begin(&l);
    hem_live_frame_begin(&l);
    CHECK(hem_live_ask(&l, &m, 800, 600) == HEM_LIVE_BUSY);
    CHECK(hem_live_ask(&l, NULL, 0, 0) == HEM_LIVE_BUSY); /* busy wins over minimised */
    CHECK(l.asked[HEM_LIVE_BUSY] == 2);
    CHECK(l.nested == 0);
    hem_live_frame_end(&l);
    CHECK(l.drawing == 0);
    CHECK(hem_live_decide(&l, &m, 800, 600) == HEM_LIVE_DRAW);
    /* a frame begun inside a frame is counted, so a test can fail on it */
    hem_live_frame_begin(&l);
    hem_live_frame_begin(&l);
    CHECK(l.nested == 1);
    hem_live_frame_end(&l);
    hem_live_frame_end(&l);
    hem_live_frame_end(&l); /* one end too many does not go below zero */
    CHECK(l.drawing == 0);
}

/* Inside the app's own input handler (a key that resizes the window): defer. */
static void test_handler(void) {
    HemLive l;
    hem_live_init(&l);
    hem_live_wait_begin(&l);
    hem_live_handler_begin(&l);
    CHECK(hem_live_decide(&l, NULL, 800, 600) == HEM_LIVE_DEFER);
    hem_live_handler_begin(&l);
    hem_live_handler_end(&l);
    CHECK(hem_live_decide(&l, NULL, 800, 600) == HEM_LIVE_DEFER);
    hem_live_handler_end(&l);
    hem_live_handler_end(&l);
    CHECK(l.handling == 0);
    CHECK(hem_live_decide(&l, NULL, 800, 600) == HEM_LIVE_DRAW);
}

/* Minimised: a 0 x 0 framebuffer (or one side 0) is not configured or drawn. */
static void test_minimised(void) {
    HemLive l;
    hem_live_init(&l);
    hem_live_wait_begin(&l);
    CHECK(hem_live_decide(&l, NULL, 0, 0) == HEM_LIVE_MINIMISED);
    CHECK(hem_live_decide(&l, NULL, 0, 600) == HEM_LIVE_MINIMISED);
    CHECK(hem_live_decide(&l, NULL, 800, -1) == HEM_LIVE_MINIMISED);
}

/* A size change, then the refresh at the same size in the same wait: one frame. A new size,
 * or the same size in a later wait, draws again. */
static void test_current(void) {
    HemLive l;
    HemLiveMark m;
    hem_live_init(&l);
    hem_live_mark_init(&m);
    hem_live_wait_begin(&l);
    CHECK(hem_live_ask(&l, &m, 1200, 800) == HEM_LIVE_DRAW);
    hem_live_frame_begin(&l);
    hem_live_drawn(&l, &m, HEM_LIVE_CAUSE_SIZE, 1200, 800);
    hem_live_frame_end(&l);
    CHECK(hem_live_ask(&l, &m, 1200, 800) == HEM_LIVE_CURRENT);
    CHECK(hem_live_ask(&l, &m, 1180, 800) == HEM_LIVE_DRAW);
    hem_live_drawn(&l, &m, HEM_LIVE_CAUSE_REFRESH, 1180, 800);
    CHECK(l.drawn[HEM_LIVE_CAUSE_SIZE] == 1 && l.drawn[HEM_LIVE_CAUSE_REFRESH] == 1);
    hem_live_wait_end(&l);
    hem_live_wait_begin(&l);
    CHECK(hem_live_decide(&l, &m, 1180, 800) == HEM_LIVE_DRAW);
    /* another window's mark is its own */
    HemLiveMark other;
    hem_live_mark_init(&other);
    CHECK(hem_live_decide(&l, &other, 1180, 800) == HEM_LIVE_DRAW);
    /* a fresh mark never matches the first wait */
    HemLive l2;
    HemLiveMark m2;
    hem_live_init(&l2);
    hem_live_mark_init(&m2);
    hem_live_wait_begin(&l2);
    CHECK(hem_live_decide(&l2, &m2, 1, 1) == HEM_LIVE_DRAW);
}

static void test_names(void) {
    CHECK(hem_live_action_name(HEM_LIVE_DRAW)[0] == 'd');
    CHECK(hem_live_action_name(HEM_LIVE_CURRENT)[0] == 'c');
    CHECK(hem_live_action_name((HemLiveAction)99)[0] == '?');
}

int main(void) {
    test_outside_wait();
    test_busy();
    test_handler();
    test_minimised();
    test_current();
    test_names();
    if (g_fail) {
        fprintf(stderr, "%d check(s) failed\n", g_fail);
        return 1;
    }
    printf("live resize: all checks passed\n");
    return 0;
}
