#include "io/si_units.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Prefix {
    const char *text;
    double scale;
} Prefix;

/* display prefixes, small to large */
static const Prefix k_prefix[] = {{"a", 1e-18},       {"f", 1e-15}, {"p", 1e-12}, {"n", 1e-9},
                                  {"\xc2\xb5", 1e-6}, {"m", 1e-3},  {"", 1.0},    {"k", 1e3},
                                  {"M", 1e6},         {"G", 1e9},   {"T", 1e12},  {"P", 1e15},
                                  {"E", 1e18}};
#define N_PREFIX ((int)(sizeof k_prefix / sizeof k_prefix[0]))

double hem_si_prefix(double v, const char **prefix) {
    const double a = fabs(v);
    int best = 6; /* none */
    if (a > 0.0 && isfinite(a)) {
        best = 0;
        for (int i = 0; i < N_PREFIX; ++i) {
            if (a >= k_prefix[i].scale * (1.0 - 1e-9)) {
                best = i;
            }
        }
    }
    if (prefix) {
        *prefix = k_prefix[best].text;
    }
    return k_prefix[best].scale;
}

void hem_format_si(double v, const char *unit, int sig, int compact, char *out, size_t size) {
    if (!out || size == 0) {
        return;
    }
    if (!isfinite(v)) {
        snprintf(out, size, "%s %s", v != v ? "NaN" : (v > 0 ? "inf" : "-inf"), unit);
        return;
    }
    if (v == 0.0) {
        snprintf(out, size, "0 %s", unit); /* no prefix and no false precision for zero */
        return;
    }
    sig = sig < 3 ? 3 : (sig > 6 ? 6 : sig);
    const char *p = "";
    const double scale = hem_si_prefix(v, &p);
    double m = v / scale;
    const int whole = fabs(m) >= 100.0 ? 3 : (fabs(m) >= 10.0 ? 2 : 1);
    int dec = sig - whole;
    dec = dec < 0 ? 0 : dec;
    /* rounding can carry into the next prefix: 999.96 mm -> 1000.0 mm -> 1.000 m */
    const double r = pow(10.0, dec);
    if (fabs(round(m * r) / r) >= 1000.0) {
        for (int i = 0; i + 1 < N_PREFIX; ++i) {
            if (k_prefix[i].scale == scale) {
                p = k_prefix[i + 1].text;
                m = v / k_prefix[i + 1].scale;
                dec = sig - 1;
                break;
            }
        }
    }
    char num[64];
    snprintf(num, sizeof num, "%.*f", dec, m);
    if (compact && strchr(num, '.')) {
        size_t n = strlen(num);
        while (n > 0 && num[n - 1] == '0') {
            num[--n] = '\0';
        }
        if (n > 0 && num[n - 1] == '.') {
            num[--n] = '\0';
        }
    }
    if (strcmp(num, "-0") == 0) {
        snprintf(num, sizeof num, "0");
    }
    snprintf(out, size, "%s %s%s", num, p, unit);
}

void hem_format_length(double metres, char *out, size_t size) {
    hem_format_si(metres, "m", 4, 0, out, size);
}

void hem_format_time(double seconds, char *out, size_t size) {
    hem_format_si(seconds, "s", 4, 0, out, size);
}

void hem_format_freq(double hertz, char *out, size_t size) {
    hem_format_si(hertz, "Hz", 4, 0, out, size);
}

/* Prefix at the start of `s` followed by exactly `unit`; returns its scale or 0. */
static double prefixed_unit(const char *s, const char *unit) {
    static const Prefix k_read[] = {
        {"a", 1e-18},       {"f", 1e-15},       {"p", 1e-12}, {"n", 1e-9}, {"u", 1e-6},
        {"\xc2\xb5", 1e-6}, {"\xce\xbc", 1e-6}, {"m", 1e-3},  {"c", 1e-2}, {"k", 1e3},
        {"M", 1e6},         {"G", 1e9},         {"T", 1e12},  {"P", 1e15}, {"E", 1e18}};
    if (strcmp(s, unit) == 0) {
        return 1.0;
    }
    for (size_t i = 0; i < sizeof k_read / sizeof k_read[0]; ++i) {
        const size_t n = strlen(k_read[i].text);
        if (strncmp(s, k_read[i].text, n) == 0 && strcmp(s + n, unit) == 0) {
            return k_read[i].scale;
        }
    }
    /* "Hz" typed as "hz", "ghz", "THZ": prefixes keep their case rule except for Hz */
    if (strcmp(unit, "Hz") == 0) {
        const size_t n = strlen(s);
        if (n >= 2 && tolower((unsigned char)s[n - 2]) == 'h' &&
            tolower((unsigned char)s[n - 1]) == 'z') {
            char pre[8];
            if (n - 2 >= sizeof pre) {
                return 0.0;
            }
            memcpy(pre, s, n - 2);
            pre[n - 2] = '\0';
            if (!pre[0]) {
                return 1.0;
            }
            static const char *const big[] = {"k", "M", "G", "T", "P"};
            static const double big_scale[] = {1e3, 1e6, 1e9, 1e12, 1e15};
            for (int i = 0; i < 5; ++i) {
                if (strlen(pre) == 1 &&
                    toupper((unsigned char)pre[0]) == toupper((unsigned char)big[i][0])) {
                    return big_scale[i];
                }
            }
        }
    }
    return 0.0;
}

int hem_parse_si(const char *text, const char *unit, double bare_scale, double *out) {
    if (!text || !out) {
        return -1;
    }
    while (isspace((unsigned char)*text)) {
        ++text;
    }
    char *end = NULL;
    const double v = strtod(text, &end);
    if (end == text || !isfinite(v)) {
        return -1;
    }
    char rest[32];
    size_t n = 0;
    for (const char *p = end; *p; ++p) {
        if (isspace((unsigned char)*p)) {
            continue;
        }
        if (n + 1 >= sizeof rest) {
            return -1;
        }
        rest[n++] = *p;
    }
    rest[n] = '\0';
    if (!rest[0]) {
        *out = v * bare_scale;
        return 0;
    }
    const double scale = prefixed_unit(rest, unit);
    if (scale == 0.0) {
        return -1;
    }
    *out = v * scale;
    return 0;
}

double hem_si_step(double v) {
    const double a = fabs(v);
    if (!(a > 0.0) || !isfinite(a)) {
        return 1.0;
    }
    return hem_si_tick(a, 100);
}

double hem_si_tick(double span, int count) {
    if (!(span > 0.0) || !isfinite(span) || count < 1) {
        return 1.0;
    }
    const double raw = span / (double)count;
    const double p = pow(10.0, floor(log10(raw)));
    const double m = raw / p;
    return (m < 1.5 ? 1.0 : (m < 3.5 ? 2.0 : (m < 7.5 ? 5.0 : 10.0))) * p;
}
