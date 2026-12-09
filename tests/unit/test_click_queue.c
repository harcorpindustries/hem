/* Mouse button transitions handed to the UI one per frame, so taps are never lost. */
#include "hem_test.h"

#include "io/click_queue.h"

static void test_tap_spans_two_frames(void) {
    HemClickQueue q;
    hem_click_queue_init(&q);
    /* a tap: pressed and released between two frames */
    hem_click_queue_push(&q, 1);
    hem_click_queue_push(&q, 0);
    CHECK(hem_click_queue_pending(&q) == 2);
    CHECK(hem_click_queue_next(&q) == 1); /* this frame: pressed */
    CHECK(hem_click_queue_pending(&q) == 1);
    CHECK(hem_click_queue_next(&q) == 0); /* next frame: released */
    CHECK(hem_click_queue_pending(&q) == 0);
    CHECK(hem_click_queue_next(&q) == 0); /* and it stays released */
}

static void test_hold_and_repeats(void) {
    HemClickQueue q;
    hem_click_queue_init(&q);
    CHECK(hem_click_queue_next(&q) == 0);
    hem_click_queue_push(&q, 1);
    hem_click_queue_push(&q, 1); /* repeats change nothing */
    CHECK(hem_click_queue_pending(&q) == 1);
    CHECK(hem_click_queue_next(&q) == 1);
    CHECK(hem_click_queue_next(&q) == 1); /* held across frames */
    hem_click_queue_push(&q, 1);          /* already down */
    CHECK(hem_click_queue_pending(&q) == 0);
    hem_click_queue_push(&q, 0);
    CHECK(hem_click_queue_next(&q) == 0);
}

static void test_double_tap(void) {
    HemClickQueue q;
    hem_click_queue_init(&q);
    for (int i = 0; i < 2; ++i) {
        hem_click_queue_push(&q, 1);
        hem_click_queue_push(&q, 0);
    }
    const int want[] = {1, 0, 1, 0, 0};
    for (int i = 0; i < 5; ++i) {
        CHECK(hem_click_queue_next(&q) == want[i]);
    }
}

static void test_full_keeps_newest(void) {
    HemClickQueue q;
    hem_click_queue_init(&q);
    for (int i = 0; i < 100; ++i) {
        hem_click_queue_push(&q, (i & 1) == 0); /* ends on a release */
    }
    CHECK(hem_click_queue_pending(&q) <= HEM_CLICK_QUEUE_LEN);
    int last = -1, n = 0, prev = 0;
    while (hem_click_queue_pending(&q) > 0) {
        last = hem_click_queue_next(&q);
        CHECK(last != prev); /* every frame is a real transition */
        prev = last;
        ++n;
    }
    CHECK(n > 0);
    CHECK(last == 0);
    /* ending on a press */
    hem_click_queue_init(&q);
    for (int i = 0; i < 101; ++i) {
        hem_click_queue_push(&q, (i & 1) == 0);
    }
    while (hem_click_queue_pending(&q) > 0) {
        last = hem_click_queue_next(&q);
    }
    CHECK(last == 1);
}

int main(void) {
    RUN_TEST(test_tap_spans_two_frames);
    RUN_TEST(test_hold_and_repeats);
    RUN_TEST(test_double_tap);
    RUN_TEST(test_full_keeps_newest);
    return TEST_EXIT();
}
