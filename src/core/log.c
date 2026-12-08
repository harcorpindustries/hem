#include "hem/hem.h"

#include <stdio.h>
#include <time.h>

static HemLogLevel g_level = HEM_LOG_INFO;
static HemLogSink g_sink = NULL;
static void *g_sink_user = NULL;
static int g_clock_started = 0;
static struct timespec g_clock_t0;

double hem_clock_seconds(void) {
    struct timespec now;
    if (timespec_get(&now, TIME_UTC) != TIME_UTC) {
        now.tv_sec = 0; /* no clock: time stands still rather than reading garbage */
        now.tv_nsec = 0;
    }
    if (!g_clock_started) {
        g_clock_t0 = now;
        g_clock_started = 1;
    }
    return (double)(now.tv_sec - g_clock_t0.tv_sec) +
           (double)(now.tv_nsec - g_clock_t0.tv_nsec) * 1e-9;
}

void hem_log_set_level(HemLogLevel level) {
    g_level = level;
}

HemLogLevel hem_log_get_level(void) {
    return g_level;
}

void hem_log_set_sink(HemLogSink sink, void *user) {
    g_sink = sink;
    g_sink_user = user;
}

const char *hem_log_level_tag(HemLogLevel level) {
    switch (level) {
    case HEM_LOG_DEBUG:
        return "DBUG";
    case HEM_LOG_INFO:
        return "INFO";
    case HEM_LOG_WARN:
        return "WARN";
    case HEM_LOG_FAIL:
        return "FAIL";
    }
    return "????";
}

void hem_logv(HemLogLevel level, const char *fmt, va_list ap) {
    if (level < g_level) {
        return;
    }
    char msg[2048];
    vsnprintf(msg, sizeof msg, fmt, ap);
    double t = hem_clock_seconds();
    int minutes = (int)(t / 60.0);
    double seconds = t - 60.0 * minutes;
    fprintf(stderr, "[T+%02d:%06.3f] %s  %s\n", minutes, seconds, hem_log_level_tag(level), msg);
    if (g_sink) {
        g_sink(level, t, msg, g_sink_user);
    }
}

void hem_log(HemLogLevel level, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    hem_logv(level, fmt, ap);
    va_end(ap);
}
