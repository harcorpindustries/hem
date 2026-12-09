#include "app/logbuf.h"

#include <stdio.h>
#include <string.h>

static void sink(HemLogLevel level, double t, const char *message, void *user) {
    HemLogBuf *b = (HemLogBuf *)user;
    HemLogLine *l = &b->lines[b->head];
    l->level = level;
    l->t = t;
    snprintf(l->text, sizeof l->text, "%s", message);
    b->head = (b->head + 1u) % HEM_LOGBUF_LINES;
    if (b->count < HEM_LOGBUF_LINES) {
        b->count++;
    }
    b->serial++;
}

void hem_logbuf_attach(HemLogBuf *b) {
    memset(b, 0, sizeof *b);
    hem_log_set_sink(sink, b);
}

void hem_logbuf_clear(HemLogBuf *b) {
    b->count = 0;
    b->serial++;
}

const HemLogLine *hem_logbuf_line(const HemLogBuf *b, unsigned i) {
    unsigned start = (b->head + HEM_LOGBUF_LINES - b->count) % HEM_LOGBUF_LINES;
    return &b->lines[(start + i) % HEM_LOGBUF_LINES];
}
