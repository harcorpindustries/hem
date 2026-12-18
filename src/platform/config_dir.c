/* The per-user settings folder (platform/paths.h). In the core library: the app, the CLI, the
 * MCP server and the SDK all keep their per-user files (preferences, the GPU tuning cache)
 * there. */
#include "platform/paths.h"

#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

static void make_dir(const char *p) {
#ifdef _WIN32
    (void)_mkdir(p);
#else
    (void)mkdir(p, 0755);
#endif
}

int hem_path_config_dir(char *out, size_t size) {
    const char *over = getenv("HEM_CONFIG_DIR");
    if (over && over[0]) {
        make_dir(over);
        snprintf(out, size, "%s", over);
        return 0;
    }
#if defined(_WIN32)
    const char *base = getenv("APPDATA");
    if (!base || !base[0]) {
        return -1;
    }
    snprintf(out, size, "%s\\HEM", base);
#elif defined(__APPLE__)
    const char *home = getenv("HOME");
    if (!home || !home[0]) {
        return -1;
    }
    snprintf(out, size, "%s/Library/Application Support/HEM", home);
#else
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    char base[4096];
    if (xdg && xdg[0]) {
        snprintf(base, sizeof base, "%s", xdg);
    } else if (home && home[0]) {
        snprintf(base, sizeof base, "%s/.config", home);
    } else {
        return -1;
    }
    make_dir(base);
    snprintf(out, size, "%s/hem", base);
#endif
    make_dir(out);
    return 0;
}
