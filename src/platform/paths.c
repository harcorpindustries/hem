#if defined(__linux__)
#define _XOPEN_SOURCE 700 /* realpath, readlink */
#endif
#include "platform/paths.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <direct.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

static int is_sep(char c) {
    return c == '/' || c == '\\';
}

static void strip_last(char *p) {
    size_t n = strlen(p);
    while (n > 0 && !is_sep(p[n - 1])) {
        --n;
    }
    while (n > 1 && is_sep(p[n - 1])) {
        --n;
    }
    p[n] = '\0';
}

int hem_path_is_file(const char *path) {
    FILE *f = path && path[0] ? fopen(path, "rb") : NULL;
    if (!f) {
        return 0;
    }
    (void)fclose(f); /* only opened to see that it exists */
    return 1;
}

int hem_path_absolute(const char *path, char *out, size_t size) {
#ifdef _WIN32
    return _fullpath(out, path, size) ? 0 : -1;
#else
    char abs[4096];
    if (!realpath(path, abs) || strlen(abs) + 1 > size) {
        return -1;
    }
    snprintf(out, size, "%s", abs);
    return 0;
#endif
}

int hem_path_exe_dir(char *out, size_t size) {
    char buf[4096];
#if defined(_WIN32)
    const DWORD n = GetModuleFileNameA(NULL, buf, (DWORD)sizeof buf);
    if (n == 0 || n >= sizeof buf) {
        return -1;
    }
#elif defined(__APPLE__)
    uint32_t n = (uint32_t)sizeof buf;
    char raw[4096];
    if (_NSGetExecutablePath(raw, &n) != 0 || !realpath(raw, buf)) {
        return -1;
    }
#else
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) {
        return -1;
    }
    buf[n] = '\0';
#endif
    strip_last(buf);
    if (strlen(buf) + 1 > size) {
        return -1;
    }
    snprintf(out, size, "%s", buf);
    return 0;
}

int hem_path_examples_dir(char *out, size_t size) {
    char exe[4096];
    const int have_exe = hem_path_exe_dir(exe, sizeof exe) == 0;
    const char *rel[] = {"/examples", "/../Resources/examples", "/../share/hem/examples"};
    char cand[4400], probe[4500];
    for (int i = 0; have_exe && i < 3; ++i) {
        snprintf(cand, sizeof cand, "%s%s", exe, rel[i]);
        snprintf(probe, sizeof probe, "%s/demo_tactical.json", cand);
        if (hem_path_is_file(probe)) {
            return hem_path_absolute(cand, out, size);
        }
    }
#ifdef HEM_SOURCE_EXAMPLES_DIR
    snprintf(probe, sizeof probe, "%s/demo_tactical.json", HEM_SOURCE_EXAMPLES_DIR);
    if (hem_path_is_file(probe)) {
        snprintf(out, size, "%s", HEM_SOURCE_EXAMPLES_DIR);
        return 0;
    }
#endif
    return -1;
}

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
