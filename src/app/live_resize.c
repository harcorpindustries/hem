/* Frames drawn while a window is being resized: the rules (live_resize.h). */
#include "app/live_resize.h"

#include <string.h>

void hem_live_init(HemLive *l) {
    memset(l, 0, sizeof *l);
}

void hem_live_mark_init(HemLiveMark *m) {
    memset(m, 0, sizeof *m);
    m->wait = -1;
}

void hem_live_wait_begin(HemLive *l) {
    ++l->wait;
    l->waiting = 1;
}

void hem_live_wait_end(HemLive *l) {
    l->waiting = 0;
}

void hem_live_handler_begin(HemLive *l) {
    ++l->handling;
}

void hem_live_handler_end(HemLive *l) {
    if (l->handling > 0) {
        --l->handling;
    }
}

HemLiveAction hem_live_decide(const HemLive *l, const HemLiveMark *m, int fb_w, int fb_h) {
    if (l->drawing > 0) {
        return HEM_LIVE_BUSY;
    }
    if (!l->waiting || l->handling > 0) {
        return HEM_LIVE_DEFER;
    }
    if (fb_w <= 0 || fb_h <= 0) {
        return HEM_LIVE_MINIMISED;
    }
    if (m && m->wait == l->wait && m->w == fb_w && m->h == fb_h) {
        return HEM_LIVE_CURRENT;
    }
    return HEM_LIVE_DRAW;
}

HemLiveAction hem_live_ask(HemLive *l, const HemLiveMark *m, int fb_w, int fb_h) {
    const HemLiveAction a = hem_live_decide(l, m, fb_w, fb_h);
    ++l->asked[a];
    return a;
}

void hem_live_frame_begin(HemLive *l) {
    if (l->drawing > 0) {
        ++l->nested;
    }
    ++l->drawing;
}

void hem_live_frame_end(HemLive *l) {
    if (l->drawing > 0) {
        --l->drawing;
    }
}

void hem_live_drawn(HemLive *l, HemLiveMark *m, HemLiveCause cause, int w, int h) {
    if (cause >= 0 && cause < HEM_LIVE_CAUSES) {
        ++l->drawn[cause];
    }
    if (m) {
        m->wait = l->wait;
        m->w = w;
        m->h = h;
    }
}

const char *hem_live_action_name(HemLiveAction a) {
    static const char *const names[HEM_LIVE_ACTIONS] = {"draw", "busy", "defer", "minimised",
                                                        "current"};
    return a >= 0 && a < HEM_LIVE_ACTIONS ? names[a] : "?";
}
