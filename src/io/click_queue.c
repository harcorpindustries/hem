#include "io/click_queue.h"

#include <string.h>

void hem_click_queue_init(HemClickQueue *q) {
    memset(q, 0, sizeof *q);
}

void hem_click_queue_push(HemClickQueue *q, int down) {
    down = down != 0;
    const int last = q->count > 0 ? q->ev[q->count - 1] : q->down;
    if (down == last) {
        return;
    }
    if (q->count == HEM_CLICK_QUEUE_LEN) {
        /* full: the newest state wins over the last queued one; drop that one, and the one
         * before it too when the newest only cancels it out */
        --q->count;
        const int prev = q->count > 0 ? q->ev[q->count - 1] : q->down;
        if (down == prev) {
            return;
        }
    }
    q->ev[q->count++] = (unsigned char)down;
}

int hem_click_queue_next(HemClickQueue *q) {
    if (q->count > 0) {
        q->down = q->ev[0];
        memmove(q->ev, q->ev + 1, (size_t)(q->count - 1));
        --q->count;
    }
    return q->down;
}

int hem_click_queue_pending(const HemClickQueue *q) {
    return q->count;
}
