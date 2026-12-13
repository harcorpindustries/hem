/*
 * Shared pieces of the fuzz targets (docs/testing.md, "Fuzzing"). Every target defines the
 * libFuzzer entry point LLVMFuzzerTestOneInput. The ClusterFuzzLite build (HEM_FUZZ) links it
 * with the fuzzing engine; the ordinary build links fuzz_main.c, which replays the seed corpus
 * and the regression inputs through the same entry point as a unit test.
 *
 * Include this header first: it asks for the POSIX declarations the helpers use.
 */
#ifndef HEM_TESTS_FUZZ_H
#define HEM_TESTS_FUZZ_H

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* getpid, mkdir, rmdir */
#endif

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#include <process.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

/* A path in the system's temporary folder, unique to this process: <tmp>/hem-fuzz-<pid>-<name>. */
static inline void fuzz_temp_path(char *out, size_t size, const char *name) {
#if defined(_WIN32)
    const char *dir = getenv("TEMP");
    const char *sep = "\\";
    const long pid = (long)_getpid();
#else
    const char *dir = getenv("TMPDIR");
    const char *sep = "/";
    const long pid = (long)getpid();
#endif
    if (!dir || !dir[0]) {
        dir = ".";
    }
    snprintf(out, size, "%s%shem-fuzz-%ld-%s", dir, sep, pid, name);
}

/* Write the input to `path`; 0 on success. */
static inline int fuzz_write_file(const char *path, const uint8_t *data, size_t size) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        return -1;
    }
    const size_t put = size ? fwrite(data, 1, size, f) : 0;
    const int closed = fclose(f);
    return put == size && closed == 0 ? 0 : -1;
}

/* A folder for a target's files (created if missing); 0 on success. */
static inline int fuzz_make_dir(const char *path) {
#if defined(_WIN32)
    return _mkdir(path) == 0 || _access(path, 2) == 0 ? 0 : -1;
#else
    return mkdir(path, 0700) == 0 || access(path, W_OK) == 0 ? 0 : -1;
#endif
}

/* The input as a NUL-terminated string (malloc'd; NULL when out of memory). */
static inline char *fuzz_text(const uint8_t *data, size_t size) {
    char *s = (char *)malloc(size + 1);
    if (s) {
        if (size) {
            memcpy(s, data, size);
        }
        s[size] = '\0';
    }
    return s;
}

#endif
