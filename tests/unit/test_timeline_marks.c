/*
 * The timeline's loop and markers (src/app/timeline_marks.c; DESIGN.md, "Timeline"):
 *
 *   - an in point after the out point clears the out point, and the other way round;
 *   - markers stay ascending with no two alike, up to HEM_TL_MAX_MARKERS, and the next and
 *     previous one are found from any step;
 *   - loop points and markers map to recorded frames (the last at or before their step);
 *   - playback loops between the loop's frames, starts inside the loop, and without a loop
 *     stops on the last frame and starts again from the first.
 */
#include "hem_test.h"

#include "app/timeline_marks.h"

static void test_loop_points(void) {
    HemTlMarks m;
    hem_tl_marks_clear(&m);
    CHECK(!hem_tl_loop_on(&m));
    hem_tl_set_in(&m, 100);
    CHECK(hem_tl_loop_on(&m) && m.has_in && m.in == 100 && !m.has_out);
    hem_tl_set_out(&m, 300);
    CHECK(m.has_in && m.has_out && m.out == 300);
    hem_tl_set_in(&m, 400); /* after the out point: the out point goes */
    CHECK(m.has_in && m.in == 400 && !m.has_out);
    hem_tl_set_out(&m, 200); /* before the in point: the in point goes */
    CHECK(!m.has_in && m.has_out && m.out == 200);
    hem_tl_set_in(&m, 200); /* the same frame: a loop of one frame */
    CHECK(m.has_in && m.has_out);
    hem_tl_clear_in(&m);
    CHECK(!m.has_in && m.has_out && hem_tl_loop_on(&m));
    hem_tl_clear_out(&m);
    CHECK(!hem_tl_loop_on(&m));
    hem_tl_set_in(&m, 5);
    hem_tl_set_out(&m, 9);
    hem_tl_clear_loop(&m);
    CHECK(!hem_tl_loop_on(&m));
}

static void test_markers(void) {
    HemTlMarks m;
    hem_tl_marks_clear(&m);
    CHECK(hem_tl_marker_add(&m, 50) == 0);
    CHECK(hem_tl_marker_add(&m, 10) == 0);
    CHECK(hem_tl_marker_add(&m, 30) == 0);
    CHECK(hem_tl_marker_add(&m, 30) == 1); /* already there */
    CHECK(m.n == 3 && m.marker[0] == 10 && m.marker[1] == 30 && m.marker[2] == 50);
    CHECK(hem_tl_marker_at(&m, 30) && !hem_tl_marker_at(&m, 31));
    uint32_t to = 0;
    CHECK(hem_tl_marker_near(&m, 30, 1, &to) && to == 50);
    CHECK(hem_tl_marker_near(&m, 30, -1, &to) && to == 10);
    CHECK(hem_tl_marker_near(&m, 0, 1, &to) && to == 10);
    CHECK(!hem_tl_marker_near(&m, 50, 1, &to));
    CHECK(!hem_tl_marker_near(&m, 10, -1, &to));
    CHECK(hem_tl_marker_near(&m, 1000, -1, &to) && to == 50);
    CHECK(hem_tl_marker_remove(&m, 30) == 0);
    CHECK(hem_tl_marker_remove(&m, 30) == -1);
    CHECK(m.n == 2 && m.marker[0] == 10 && m.marker[1] == 50);
    hem_tl_marks_clear(&m);
    for (uint32_t i = 0; i < HEM_TL_MAX_MARKERS; ++i) {
        CHECK(hem_tl_marker_add(&m, (HEM_TL_MAX_MARKERS - i) * 7u) == 0); /* descending */
    }
    CHECK(hem_tl_marker_add(&m, 1) == -1); /* full */
    for (int i = 1; i < m.n; ++i) {
        CHECK(m.marker[i - 1] < m.marker[i]);
    }
}

static void test_frames(void) {
    const uint32_t steps[6] = {0, 10, 20, 30, 40, 50};
    CHECK(hem_tl_frame_at_step(steps, 6, 0) == 0);
    CHECK(hem_tl_frame_at_step(steps, 6, 25) == 2);
    CHECK(hem_tl_frame_at_step(steps, 6, 30) == 3);
    CHECK(hem_tl_frame_at_step(steps, 6, 999) == 5);
    CHECK(hem_tl_frame_at_step(steps, 0, 5) == 0);
    HemTlMarks m;
    hem_tl_marks_clear(&m);
    int first = -1, last = -1;
    CHECK(hem_tl_loop_frames(&m, steps, 6, &first, &last) == 0 && first == 0 && last == 5);
    hem_tl_set_in(&m, 20);
    CHECK(hem_tl_loop_frames(&m, steps, 6, &first, &last) == 1 && first == 2 && last == 5);
    hem_tl_set_out(&m, 35);
    CHECK(hem_tl_loop_frames(&m, steps, 6, &first, &last) == 1 && first == 2 && last == 3);
    hem_tl_clear_in(&m);
    CHECK(hem_tl_loop_frames(&m, steps, 6, &first, &last) == 1 && first == 0 && last == 3);
}

static void test_playback(void) {
    /* without a loop: on to the last frame, then stop; Play from live or the end restarts */
    CHECK(hem_tl_play_next(3, 6, 0, 0, 5) == 4);
    CHECK(hem_tl_play_next(5, 6, 0, 0, 5) == -1);
    CHECK(hem_tl_play_from(5, 1, 6, 0, 0, 5) == 0);
    CHECK(hem_tl_play_from(5, 0, 6, 0, 0, 5) == 0);
    CHECK(hem_tl_play_from(2, 1, 6, 0, 0, 5) == 2);
    /* a loop over frames 2..4: round and round, from inside it */
    int at = 2, seen[6] = {0};
    for (int k = 0; k < 12; ++k) {
        at = hem_tl_play_next(at, 6, 1, 2, 4);
        CHECK(at >= 2 && at <= 4);
        if (at >= 0 && at < 6) {
            seen[at]++;
        }
    }
    CHECK(seen[2] == 4 && seen[3] == 4 && seen[4] == 4 && !seen[0] && !seen[5]);
    CHECK(hem_tl_play_next(5, 6, 1, 2, 4) == 2); /* outside the loop: into it */
    CHECK(hem_tl_play_from(0, 1, 6, 1, 2, 4) == 2);
    CHECK(hem_tl_play_from(3, 1, 6, 1, 2, 4) == 3);
    CHECK(hem_tl_play_from(4, 1, 6, 1, 2, 4) == 2); /* on its last frame: from its first */
    CHECK(hem_tl_play_from(3, 0, 6, 1, 2, 4) == 2); /* live */
    CHECK(hem_tl_play_next(3, 6, 1, 3, 3) == 3);    /* a loop of one frame holds it */
}

int main(void) {
    test_loop_points();
    test_markers();
    test_frames();
    test_playback();
    printf("timeline marks: %d checks, %d failed\n", hem_test_checks, hem_test_failures);
    return hem_test_failures ? 1 : 0;
}
