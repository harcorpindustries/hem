#include "app/logbuf.h"
#include "platform/thread.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void lock(HemLogBuf *b) {
    if (b->lock) {
        hem_mutex_lock((HemMutex *)b->lock);
    }
}

static void unlock(HemLogBuf *b) {
    if (b->lock) {
        hem_mutex_unlock((HemMutex *)b->lock);
    }
}

int hem_logbuf_init(HemLogBuf *b) {
    memset(b, 0, sizeof *b);
    HemMutex *m = (HemMutex *)malloc(sizeof *m);
    if (!m) {
        return -1;
    }
    hem_mutex_init(m);
    b->lock = m;
    return 0;
}

void hem_logbuf_free(HemLogBuf *b) {
    if (b->lock) {
        hem_mutex_destroy((HemMutex *)b->lock);
        free(b->lock);
        b->lock = NULL;
    }
}

void hem_logbuf_append(HemLogBuf *b, HemLogLevel level, double t, const char *text) {
    lock(b);
    HemLogLine *l = &b->lines[b->head];
    l->level = level;
    l->t = t;
    snprintf(l->text, sizeof l->text, "%s", text ? text : "");
    b->head = (b->head + 1u) % HEM_LOGBUF_LINES;
    if (b->count < HEM_LOGBUF_LINES) {
        b->count++;
    }
    b->serial++;
    unlock(b);
}

static void sink(HemLogLevel level, double t, const char *message, void *user) {
    hem_logbuf_append((HemLogBuf *)user, level, t, message);
}

void hem_logbuf_attach(HemLogBuf *b) {
    (void)hem_logbuf_init(b); /* without a lock the buffer still works, unguarded */
    hem_log_set_sink(sink, b);
}

void hem_logbuf_snapshot(HemLogBuf *b, HemLogView *v) {
    lock(b);
    const unsigned start = (b->head + HEM_LOGBUF_LINES - b->count) % HEM_LOGBUF_LINES;
    for (unsigned i = 0; i < b->count; ++i) {
        v->lines[i] = b->lines[(start + i) % HEM_LOGBUF_LINES];
    }
    v->count = b->count;
    v->serial = b->serial;
    unlock(b);
}

void hem_logbuf_clear(HemLogBuf *b) {
    lock(b);
    b->count = 0;
    b->serial++;
    unlock(b);
}
