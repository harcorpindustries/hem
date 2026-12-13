/*
 * HEM - GPU 3D FDTD electromagnetic simulator
 * Public C API. Including this header gives the whole API: version and logging (here), the
 * scene model (hem/scene.h) and the solver (hem/solver.h).
 *
 * Copyright (c) 2026 Harcorp Industries. All rights reserved.
 */
#ifndef HEM_HEM_H
#define HEM_HEM_H

#include "hem/export.h"

#include <stdarg.h>
#include <stddef.h>

#include "hem/version.h"

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__) || defined(__clang__)
#define HEM_PRINTF_LIKE(fmt_idx, arg_idx) __attribute__((format(printf, fmt_idx, arg_idx)))
#else
#define HEM_PRINTF_LIKE(fmt_idx, arg_idx)
#endif

/* ------------------------------------------------------------------ version */

/** "MAJOR.MINOR.PATCH" */
HEM_API const char *hem_version_string(void);
/** Short git commit hash the library was built from, or "unknown". */
HEM_API const char *hem_git_sha(void);

/* ------------------------------------------------------------------ logging */

typedef enum HemLogLevel {
    HEM_LOG_DEBUG = 0,
    HEM_LOG_INFO = 1,
    HEM_LOG_WARN = 2,
    HEM_LOG_FAIL = 3
} HemLogLevel;

/** Receives every log line at or above the active level.
 *  `t_seconds` is the time since the first log call (mission clock). */
typedef void (*HemLogSink)(HemLogLevel level, double t_seconds, const char *message, void *user);

HEM_API void hem_log_set_level(HemLogLevel level);
HEM_API HemLogLevel hem_log_get_level(void);
/** Install an additional sink (e.g. GUI log panel). NULL removes it. stderr output is kept. */
HEM_API void hem_log_set_sink(HemLogSink sink, void *user);
HEM_API void hem_log(HemLogLevel level, const char *fmt, ...) HEM_PRINTF_LIKE(2, 3);
HEM_API void hem_logv(HemLogLevel level, const char *fmt, va_list ap);
HEM_API const char *hem_log_level_tag(HemLogLevel level);
/** Seconds since the log clock started (monotonic enough for display). The first call, from
 *  any thread, starts the clock; any number of threads may call it at the same time. */
HEM_API double hem_clock_seconds(void);

#define HEM_DEBUG(...) hem_log(HEM_LOG_DEBUG, __VA_ARGS__)
#define HEM_INFO(...)  hem_log(HEM_LOG_INFO, __VA_ARGS__)
#define HEM_WARN(...)  hem_log(HEM_LOG_WARN, __VA_ARGS__)
#define HEM_FAIL(...)  hem_log(HEM_LOG_FAIL, __VA_ARGS__)

#ifdef __cplusplus
}
#endif

#include "hem/scene.h"
#include "hem/solver.h"

#endif /* HEM_HEM_H */
