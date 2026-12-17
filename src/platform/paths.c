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
#include <process.h>
#include <windows.h>
#else
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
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

/* ------------------------------------------------------------------ recovery (projects) */

int hem_path_recovery_dir(char *out, size_t size) {
    char base[4096];
    if (hem_path_config_dir(base, sizeof base) != 0) {
        return -1;
    }
    const int n = snprintf(out, size, "%s/recovery", base); /* Windows takes "/" too */
    if (n < 0 || (size_t)n >= size) {
        return -1;
    }
    make_dir(out);
    return 0;
}

long hem_process_id(void) {
#ifdef _WIN32
    return (long)_getpid();
#else
    return (long)getpid();
#endif
}

int hem_process_alive(long pid) {
    if (pid <= 0) {
        return 0;
    }
#ifdef _WIN32
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if (!h) {
        return 0;
    }
    DWORD code = 0;
    const int alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    CloseHandle(h);
    return alive;
#else
    return kill((pid_t)pid, 0) == 0 || errno == EPERM;
#endif
}

int hem_path_list(const char *dir, const char *suffix, char (*out)[1024], int max) {
    int n = 0;
    const size_t sl = strlen(suffix);
#ifdef _WIN32
    char pattern[1100];
    snprintf(pattern, sizeof pattern, "%s\\*%s", dir, suffix);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && n < max) {
            /* "/" as the recovery folder's other paths have it (Windows takes both) */
            snprintf(out[n++], 1024, "%s/%s", dir, fd.cFileName);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    (void)sl;
#else
    DIR *d = opendir(dir);
    if (!d) {
        return 0;
    }
    const struct dirent *e;
    while ((e = readdir(d)) != NULL && n < max) {
        const size_t len = strlen(e->d_name);
        if (len > sl && strcmp(e->d_name + len - sl, suffix) == 0 && e->d_name[0] != '.') {
            if (snprintf(out[n], 1024, "%s/%s", dir, e->d_name) < 1024) {
                ++n;
            }
        }
    }
    (void)closedir(d);
#endif
    return n;
}
