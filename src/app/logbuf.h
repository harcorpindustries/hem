/* Ring buffer of recent log lines for the UI log panel.
 *
 * Lines arrive from any thread (the solver's workers, the agent link), so the buffer is
 * guarded by a lock: writers append under it, and readers never look at the ring itself but
 * take a snapshot (hem_logbuf_snapshot) and read that. */
#ifndef HEM_APP_LOGBUF_H
#define HEM_APP_LOGBUF_H

#include "hem/hem.h"

#define HEM_LOGBUF_LINES 256
#define HEM_LOGBUF_TEXT  192

typedef struct HemLogLine {
    HemLogLevel level;
    double t;
    char text[HEM_LOGBUF_TEXT];
} HemLogLine;

typedef struct HemLogBuf {
    HemLogLine lines[HEM_LOGBUF_LINES];
    unsigned head;   /* next write slot */
    unsigned count;  /* valid lines */
    unsigned serial; /* increments on every append and clear */
    void *lock;      /* HemMutex (src/platform/thread.h), made by hem_logbuf_init */
} HemLogBuf;

/** The lines at one moment, oldest first: lines[0 .. count). */
typedef struct HemLogView {
    HemLogLine lines[HEM_LOGBUF_LINES];
    unsigned count;
    unsigned serial;
} HemLogView;

/** An empty buffer with its lock. 0, or -1 when out of memory. */
int hem_logbuf_init(HemLogBuf *b);
/** Free the lock (no other thread may use the buffer any more). */
void hem_logbuf_free(HemLogBuf *b);
/** hem_logbuf_init, then install the buffer as the global log sink. */
void hem_logbuf_attach(HemLogBuf *b);
/** Add a line (what the log sink does), from any thread. */
void hem_logbuf_append(HemLogBuf *b, HemLogLevel level, double t, const char *text);
/** Copy the lines as they are now into `v`, from any thread. */
void hem_logbuf_snapshot(HemLogBuf *b, HemLogView *v);
/** Forget every line (the log's Clear), from any thread. */
void hem_logbuf_clear(HemLogBuf *b);

#endif
