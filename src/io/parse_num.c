#include "io/parse_num.h"

#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *skip_blanks(const char *s) {
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    return s;
}

/* One integer at the start of s; *end is set past it (and past trailing blanks). */
static int long_at(const char *s, const char **end, long lo, long hi, long *out) {
    if (!s) {
        return -1;
    }
    s = skip_blanks(s);
    /* strtol skips other white space and accepts a leading '+'; plain digits and '-' only */
    if (!(*s == '-' || (*s >= '0' && *s <= '9'))) {
        return -1;
    }
    char *e = NULL;
    errno = 0;
    const long v = strtol(s, &e, 10);
    if (e == s || errno == ERANGE || v < lo || v > hi) {
        return -1;
    }
    *end = skip_blanks(e);
    *out = v;
    return 0;
}

/* One finite number at the start of s; *end is set past it (and past trailing blanks). */
static int double_at(const char *s, const char **end, double lo, double hi, double *out) {
    if (!s) {
        return -1;
    }
    s = skip_blanks(s);
    if (!(*s == '-' || *s == '+' || *s == '.' || (*s >= '0' && *s <= '9'))) {
        return -1; /* refuses "nan" and "inf" */
    }
    char *e = NULL;
    errno = 0;
    const double v = strtod(s, &e);
    /* ERANGE on underflow still gives a usable value (0 or a subnormal); overflow does not */
    if (e == s || !isfinite(v) || (errno == ERANGE && fabs(v) > 1.0) || !(v >= lo) ||
        !(v <= hi)) {
        return -1;
    }
    *end = skip_blanks(e);
    *out = v;
    return 0;
}

int hem_parse_long(const char *s, long lo, long hi, long *out) {
    const char *end = NULL;
    long v = 0;
    if (!out || long_at(s, &end, lo, hi, &v) != 0 || *end) {
        return -1;
    }
    *out = v;
    return 0;
}

int hem_parse_int(const char *s, int lo, int hi, int *out) {
    long v = 0;
    if (!out || hem_parse_long(s, lo, hi, &v) != 0) {
        return -1;
    }
    *out = (int)v;
    return 0;
}

int hem_parse_double(const char *s, double lo, double hi, double *out) {
    const char *end = NULL;
    double v = 0.0;
    if (!out || double_at(s, &end, lo, hi, &v) != 0 || *end) {
        return -1;
    }
    *out = v;
    return 0;
}

int hem_parse_float(const char *s, float lo, float hi, float *out) {
    double v = 0.0;
    if (!out || hem_parse_double(s, lo, hi, &v) != 0 || fabs(v) > FLT_MAX) {
        return -1;
    }
    *out = (float)v;
    return 0;
}

int hem_parse_doubles(const char *s, char sep, double lo, double hi, double *out, int min_n,
                      int max_n) {
    if (!s || !out || min_n < 1 || max_n < min_n) {
        return -1;
    }
    double tmp[16];
    if (max_n > (int)(sizeof tmp / sizeof tmp[0])) {
        return -1;
    }
    int n = 0;
    const char *p = s;
    for (;;) {
        const char *end = NULL;
        if (n == max_n || double_at(p, &end, lo, hi, &tmp[n]) != 0) {
            return -1;
        }
        ++n;
        if (*end == '\0') {
            break;
        }
        if (*end != sep) {
            return -1;
        }
        p = end + 1;
    }
    if (n < min_n) {
        return -1;
    }
    memcpy(out, tmp, (size_t)n * sizeof tmp[0]);
    return n;
}

int hem_parse_ints(const char *s, char sep, int lo, int hi, int *out, int n) {
    if (!s || !out || n < 1 || n > 16) {
        return -1;
    }
    int tmp[16];
    const char *p = s;
    for (int k = 0; k < n; ++k) {
        const char *end = NULL;
        long v = 0;
        if (long_at(p, &end, lo, hi, &v) != 0) {
            return -1;
        }
        tmp[k] = (int)v;
        if (k + 1 < n) {
            if (*end != sep) {
                return -1;
            }
            p = end + 1;
        } else if (*end) {
            return -1;
        }
    }
    memcpy(out, tmp, (size_t)n * sizeof tmp[0]);
    return 0;
}
