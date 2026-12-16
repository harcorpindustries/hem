/* The timeline's loop and markers: see timeline_marks.h. */
#include "app/timeline_marks.h"

#include <string.h>

void hem_tl_marks_clear(HemTlMarks *m) {
    memset(m, 0, sizeof *m);
}

void hem_tl_set_in(HemTlMarks *m, uint32_t step) {
    m->in = step;
    m->has_in = 1;
    if (m->has_out && m->out < step) {
        m->has_out = 0;
    }
}

void hem_tl_set_out(HemTlMarks *m, uint32_t step) {
    m->out = step;
    m->has_out = 1;
    if (m->has_in && m->in > step) {
        m->has_in = 0;
    }
}

void hem_tl_clear_in(HemTlMarks *m) {
    m->has_in = 0;
}

void hem_tl_clear_out(HemTlMarks *m) {
    m->has_out = 0;
}

void hem_tl_clear_loop(HemTlMarks *m) {
    m->has_in = m->has_out = 0;
}

int hem_tl_loop_on(const HemTlMarks *m) {
    return m->has_in || m->has_out;
}

int hem_tl_marker_at(const HemTlMarks *m, uint32_t step) {
    for (int i = 0; i < m->n; ++i) {
        if (m->marker[i] == step) {
            return 1;
        }
    }
    return 0;
}

int hem_tl_marker_add(HemTlMarks *m, uint32_t step) {
    if (hem_tl_marker_at(m, step)) {
        return 1;
    }
    if (m->n >= HEM_TL_MAX_MARKERS) {
        return -1;
    }
    int i = m->n;
    while (i > 0 && m->marker[i - 1] > step) {
        m->marker[i] = m->marker[i - 1];
        --i;
    }
    m->marker[i] = step;
    m->n++;
    return 0;
}

int hem_tl_marker_remove(HemTlMarks *m, uint32_t step) {
    for (int i = 0; i < m->n; ++i) {
        if (m->marker[i] == step) {
            memmove(&m->marker[i], &m->marker[i + 1], (size_t)(m->n - i - 1) * sizeof m->marker[0]);
            m->n--;
            return 0;
        }
    }
    return -1;
}

int hem_tl_marker_near(const HemTlMarks *m, uint32_t step, int dir, uint32_t *out) {
    if (dir > 0) {
        for (int i = 0; i < m->n; ++i) {
            if (m->marker[i] > step) {
                *out = m->marker[i];
                return 1;
            }
        }
    } else {
        for (int i = m->n - 1; i >= 0; --i) {
            if (m->marker[i] < step) {
                *out = m->marker[i];
                return 1;
            }
        }
    }
    return 0;
}

int hem_tl_frame_at_step(const uint32_t *steps, int count, uint32_t step) {
    int best = 0;
    for (int i = 0; i < count; ++i) {
        if (steps[i] <= step) {
            best = i;
        }
    }
    return best;
}

int hem_tl_loop_frames(const HemTlMarks *m, const uint32_t *steps, int count, int *first,
                       int *last) {
    *first = 0;
    *last = count > 0 ? count - 1 : 0;
    if (count < 1) {
        return 0;
    }
    if (m->has_in) {
        *first = hem_tl_frame_at_step(steps, count, m->in);
    }
    if (m->has_out) {
        *last = hem_tl_frame_at_step(steps, count, m->out);
    }
    if (*last < *first) {
        *last = *first;
    }
    return hem_tl_loop_on(m);
}

int hem_tl_play_next(int cursor, int count, int looping, int first, int last) {
    if (looping) {
        return cursor >= last || cursor < first ? first : cursor + 1;
    }
    return cursor + 1 >= count ? -1 : cursor + 1;
}

int hem_tl_play_from(int cursor, int reviewing, int count, int looping, int first, int last) {
    if (looping) {
        return !reviewing || cursor < first || cursor >= last ? first : cursor;
    }
    return !reviewing || cursor >= count - 1 ? 0 : cursor;
}
