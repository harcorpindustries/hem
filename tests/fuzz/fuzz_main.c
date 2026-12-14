/*
 * Replay driver for the fuzz targets in the ordinary build (no fuzzing engine): every file
 * named on the command line goes through LLVMFuzzerTestOneInput once. CTest passes the seed
 * corpus and the regression inputs (tests/fuzz/CMakeLists.txt), so a crash the fuzzers found
 * once fails the unit tests, under the sanitizers in the sanitize job.
 *
 * usage: fuzz_<target> FILE...
 */
#include "fuzz.h"

/* Reads a whole file (malloc'd, *size bytes); NULL on failure. */
static uint8_t *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    size_t cap = 4096, n = 0;
    uint8_t *buf = (uint8_t *)malloc(cap);
    while (buf) {
        if (n == cap) {
            uint8_t *grown = (uint8_t *)realloc(buf, cap * 2);
            if (!grown) {
                free(buf);
                buf = NULL;
                break;
            }
            buf = grown;
            cap *= 2;
        }
        const size_t got = fread(buf + n, 1, cap - n, f);
        n += got;
        if (got == 0) {
            break;
        }
    }
    const int failed = ferror(f);
    (void)fclose(f); /* read only */
    if (failed) {
        free(buf);
        return NULL;
    }
    *size = n;
    return buf;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s FILE...\n", argv[0]);
        return 2;
    }
    int bad = 0;
    for (int i = 1; i < argc; ++i) {
        size_t size = 0;
        uint8_t *data = read_file(argv[i], &size);
        if (!data) {
            fprintf(stderr, "cannot read %s\n", argv[i]);
            bad = 1;
            continue;
        }
        printf("%s (%zu bytes)\n", argv[i], size);
        (void)fflush(stdout); /* the last name printed is the input that crashed */
        (void)LLVMFuzzerTestOneInput(data, size);
        free(data);
    }
    printf("%d input(s) replayed\n", argc - 1);
    return bad;
}
