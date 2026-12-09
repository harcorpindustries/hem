/* Ring buffer of recent log lines for the UI log panel. */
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
    unsigned serial; /* increments on every append */
} HemLogBuf;

/** Install as the global log sink. */
void hem_logbuf_attach(HemLogBuf *b);
/** i-th oldest valid line (0 <= i < count). */
const HemLogLine *hem_logbuf_line(const HemLogBuf *b, unsigned i);
/** Forget every line (the log panel's Clear). */
void hem_logbuf_clear(HemLogBuf *b);

#endif
