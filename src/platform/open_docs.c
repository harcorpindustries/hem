/* The queue of files the system asked HEM to open (open_docs.h). The platform's side is in
 * open_docs_macos.c and open_docs_win32.c; Linux has none (the stubs at the end). */
#include "platform/open_docs.h"

#include <string.h>

static char g_paths[HEM_OPEN_DOCS_QUEUE][HEM_OPEN_DOCS_PATH_MAX];
static int g_count;
static void (*g_wake)(void);

int hem_open_docs_push(const char *path) {
    if (!path || !path[0] || g_count >= HEM_OPEN_DOCS_QUEUE) {
        return -1;
    }
    const size_t n = strlen(path);
    if (n >= HEM_OPEN_DOCS_PATH_MAX) {
        return -1;
    }
    memcpy(g_paths[g_count], path, n + 1);
    ++g_count;
    if (g_wake) {
        g_wake();
    }
    return 0;
}

int hem_open_docs_take(char *out, size_t size, int *skipped) {
    if (skipped) {
        *skipped = 0;
    }
    if (g_count == 0 || !out) {
        return 0;
    }
    const char *last = g_paths[g_count - 1];
    const size_t n = strlen(last);
    if (n + 1 > size) {
        return 0;
    }
    memcpy(out, last, n + 1);
    if (skipped) {
        *skipped = g_count - 1;
    }
    g_count = 0;
    return 1;
}

int hem_open_docs_pending(void) {
    return g_count;
}

void hem_open_docs_clear(void) {
    g_count = 0;
}

void hem_open_docs_set_wake(void (*wake)(void)) {
    g_wake = wake;
}

const char *hem_open_docs_lone_path(int argc, char **argv) {
    const char *path = NULL;
    for (int i = 1; i < argc; ++i) {
        const char *s = argv[i];
        if (!s || !s[0]) {
            return NULL;
        }
        if (strncmp(s, "-psn_", 5) == 0) {
            continue;
        }
        if (s[0] == '-' || path) {
            return NULL; /* an option, or a second path: not a file manager's launch */
        }
        path = s;
    }
    return path;
}

#if !defined(__APPLE__) && !defined(_WIN32)
/* Linux and the other Unix systems: the file manager starts `hem <path>`; nothing to catch,
 * forward or listen to. */
void hem_open_docs_install(void) {}

int hem_open_docs_forward(const char *path) {
    (void)path;
    return 0;
}

int hem_open_docs_listen(void) {
    return -1;
}

void hem_open_docs_shutdown(void) {}
#endif
