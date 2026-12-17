/*
 * The timeline's loop and markers (DESIGN.md, "Timeline"): a loop between an in and an out
 * point, and markers on the recording, all held as solver steps of recorded frames so they
 * stay put while the recording grows. Pure functions, no GPU: unit.timeline_marks tests them.
 */
#ifndef HEM_APP_TIMELINE_MARKS_H
#define HEM_APP_TIMELINE_MARKS_H

#include <stdint.h>

#define HEM_TL_MAX_MARKERS 32

typedef struct HemTlMarks {
    int has_in, has_out;
    uint32_t in, out; /* the loop's first and last step (in <= out when both are set) */
    int n;
    uint32_t marker[HEM_TL_MAX_MARKERS]; /* steps, ascending, no two alike */
} HemTlMarks;

/** No loop and no markers. */
void hem_tl_marks_clear(HemTlMarks *m);
/** The loop starts at `step`; an out point before it is cleared. */
void hem_tl_set_in(HemTlMarks *m, uint32_t step);
/** The loop ends at `step`; an in point after it is cleared. */
void hem_tl_set_out(HemTlMarks *m, uint32_t step);
void hem_tl_clear_in(HemTlMarks *m);
void hem_tl_clear_out(HemTlMarks *m);
/** Both points. */
void hem_tl_clear_loop(HemTlMarks *m);
/** A loop is set when either point is: it runs from the in point (or the first frame) to the
 *  out point (or the last). */
int hem_tl_loop_on(const HemTlMarks *m);

/** Add a marker at `step`: 0 added, 1 one was there already, -1 no room. */
int hem_tl_marker_add(HemTlMarks *m, uint32_t step);
/** Remove the marker at `step`: 0 removed, -1 none there. */
int hem_tl_marker_remove(HemTlMarks *m, uint32_t step);
/** Is there a marker at `step`? */
int hem_tl_marker_at(const HemTlMarks *m, uint32_t step);
/** The first marker after `step` (dir > 0) or the last before it (dir < 0) into *out:
 *  1 found, 0 none. */
int hem_tl_marker_near(const HemTlMarks *m, uint32_t step, int dir, uint32_t *out);

/** The recorded frame for `step` among `count` frames recorded at ascending `steps`: the last
 *  one at or before it (0 if none). */
int hem_tl_frame_at_step(const uint32_t *steps, int count, uint32_t step);
/** The loop as recorded frames, first and last (the whole recording when no loop is set);
 *  returns hem_tl_loop_on(). */
int hem_tl_loop_frames(const HemTlMarks *m, const uint32_t *steps, int count, int *first,
                       int *last);
/** The frame playback shows after `cursor`: the next one, back to `first` after `last` when
 *  `looping`, or -1 to stop on the last frame. */
int hem_tl_play_next(int cursor, int count, int looping, int first, int last);
/** Where Play starts from `cursor` (`reviewing` 0: live): the loop's first frame when the
 *  cursor is outside the loop or on its last frame; without a loop the first frame when live
 *  or at the end; else the cursor. */
int hem_tl_play_from(int cursor, int reviewing, int count, int looping, int first, int last);

#endif
