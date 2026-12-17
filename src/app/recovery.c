/*
 * Crash recovery (recovery.h).
 */
#include "app/recovery.h"

#include "io/parse_num.h"
#include "platform/paths.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FILES 64

static long read_pid(const char *lock) {
    FILE *f = fopen(lock, "rb");
    if (!f) {
        return 0;
    }
    char line[64] = "";
    const int got = fgets(line, sizeof line, f) != NULL;
    (void)fclose(f); /* read only */
    line[strcspn(line, "\r\n")] = '\0';
    long pid = 0;
    if (!got || strncmp(line, "pid=", 4) != 0 ||
        hem_parse_long(line + 4, 1, 2147483647L, &pid) != 0) {
        return 0;
    }
    return pid;
}

/* `path` with its last extension replaced by `ext` (".hem"), into out */
static int with_ext(const char *path, const char *ext, char *out, size_t n) {
    const char *dot = strrchr(path, '.');
    const size_t stem = dot ? (size_t)(dot - path) : strlen(path);
    const int w = snprintf(out, n, "%.*s%s", (int)stem, path, ext);
    return w > 0 && (size_t)w < n ? 0 : -1;
}

int hem_recovery_scan(const char *dir, long own_pid, HemRecovery *out, int max) {
    static char locks[MAX_FILES][1024], projects[MAX_FILES][1024];
    const int nl = hem_path_list(dir, ".lock", locks, MAX_FILES);
    const int np = hem_path_list(dir, ".hem", projects, MAX_FILES);
    int n = 0;
    unsigned char claimed[MAX_FILES];
    memset(claimed, 0, sizeof claimed);
    for (int i = 0; i < nl; ++i) {
        const long pid = read_pid(locks[i]);
        char hem[1024];
        if (with_ext(locks[i], ".hem", hem, sizeof hem) != 0) {
            continue;
        }
        int k = -1;
        for (int j = 0; j < np; ++j) {
            k = strcmp(projects[j], hem) == 0 ? j : k;
        }
        if (pid == own_pid || (pid > 0 && hem_process_alive(pid))) {
            if (k >= 0) {
                claimed[k] = 1; /* a running session's: not ours to touch */
            }
            continue;
        }
        if (k < 0) {
            (void)remove(locks[i]); /* stale lock, nothing to recover */
            continue;
        }
        claimed[k] = 1;
        if (n < max) {
            snprintf(out[n].path, sizeof out[n].path, "%s", projects[k]);
            snprintf(out[n].lock, sizeof out[n].lock, "%s", locks[i]);
            out[n].pid = pid;
            ++n;
        }
    }
    for (int j = 0; j < np && n < max; ++j) {
        if (!claimed[j]) { /* a project without a lock: its session is gone */
            snprintf(out[n].path, sizeof out[n].path, "%s", projects[j]);
            out[n].lock[0] = '\0';
            out[n].pid = 0;
            ++n;
        }
    }
    return n;
}

int hem_recovery_begin(const char *dir, long pid, char *project, size_t project_size, char *lock,
                       size_t lock_size) {
    const int a = snprintf(project, project_size, "%s/session-%ld.hem", dir, pid);
    const int b = snprintf(lock, lock_size, "%s/session-%ld.lock", dir, pid);
    if (a <= 0 || (size_t)a >= project_size || b <= 0 || (size_t)b >= lock_size) {
        return -1;
    }
    FILE *f = fopen(lock, "wb");
    if (!f) {
        return -1;
    }
    fprintf(f, "pid=%ld\n", pid);
    return fclose(f) == 0 ? 0 : -1;
}

void hem_recovery_remove(const char *project, const char *lock) {
    if (project && project[0]) {
        (void)remove(project);
    }
    if (lock && lock[0]) {
        (void)remove(lock);
    }
}
