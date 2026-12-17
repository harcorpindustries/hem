/*
 * Crash recovery (Phase 11b, 12d): each running HEM autosaves its work to a project of its own
 * in the recovery folder (src/platform/paths.h), beside a lock file with its process id, and
 * removes both when it closes normally. A project whose lock names a process that is no longer
 * running (or that has no lock) was left by a session that did not close: the next start
 * offers to recover it. Another HEM that is running keeps its files.
 */
#ifndef HEM_APP_RECOVERY_H
#define HEM_APP_RECOVERY_H

#include <stddef.h>

typedef struct HemRecovery {
    char path[1024]; /* the autosaved project */
    char lock[1024]; /* its lock file, or "" */
    long pid;        /* the session that wrote it (0: unknown) */
} HemRecovery;

/** Projects in `dir` left by sessions that are not running (not `own_pid`), at most `max`.
 *  Stale locks without a project are removed. Returns how many. */
int hem_recovery_scan(const char *dir, long own_pid, HemRecovery *out, int max);
/** This session's project and lock paths in `dir`, the lock written now. 0, or -1. */
int hem_recovery_begin(const char *dir, long pid, char *project, size_t project_size, char *lock,
                       size_t lock_size);
/** Remove a recovery project and its lock (either may be ""). */
void hem_recovery_remove(const char *project, const char *lock);

#endif
