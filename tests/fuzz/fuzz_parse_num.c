/*
 * Fuzz target: strict number parsing (src/io/parse_num.c), used for command lines, environment
 * variables, preference files and agent requests. Every function gets the input as text; what
 * one accepts must lie in its range, and a refused call leaves its output alone.
 */
#include "fuzz.h"

#include "io/parse_num.h"

#include <float.h>
#include <limits.h>
#include <math.h>

#define CHECK_FUZZ(cond)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "check failed: %s\n", #cond);                                          \
            abort();                                                                               \
        }                                                                                          \
    } while (0)

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char *s = fuzz_text(data, size);
    if (!s) {
        return 0;
    }
    long l = 7;
    if (hem_parse_long(s, LONG_MIN, LONG_MAX, &l) != 0) {
        CHECK_FUZZ(l == 7);
    }
    if (hem_parse_long(s, -1000, 1000, &l) == 0) {
        CHECK_FUZZ(l >= -1000 && l <= 1000);
    }
    int i = 7;
    if (hem_parse_int(s, INT_MIN, INT_MAX, &i) != 0) {
        CHECK_FUZZ(i == 7);
    }
    if (hem_parse_int(s, 1, 64, &i) == 0) {
        CHECK_FUZZ(i >= 1 && i <= 64);
    }
    double d = 7.0;
    if (hem_parse_double(s, -DBL_MAX, DBL_MAX, &d) == 0) {
        CHECK_FUZZ(isfinite(d));
    } else {
        CHECK_FUZZ(d == 7.0);
    }
    if (hem_parse_double(s, 0.0, 1.0, &d) == 0) {
        CHECK_FUZZ(d >= 0.0 && d <= 1.0);
    }
    float f = 7.0f;
    if (hem_parse_float(s, -FLT_MAX, FLT_MAX, &f) == 0) {
        CHECK_FUZZ(isfinite(f));
    } else {
        CHECK_FUZZ(f == 7.0f);
    }
    double v[8];
    const int n = hem_parse_doubles(s, ',', -1e6, 1e6, v, 1, 8);
    CHECK_FUZZ(n == -1 || (n >= 1 && n <= 8));
    for (int k = 0; k < n; ++k) {
        CHECK_FUZZ(v[k] >= -1e6 && v[k] <= 1e6);
    }
    int wh[2];
    if (hem_parse_ints(s, 'x', 1, 16384, wh, 2) == 0) {
        CHECK_FUZZ(wh[0] >= 1 && wh[0] <= 16384 && wh[1] >= 1 && wh[1] <= 16384);
    }
    free(s);
    return 0;
}
