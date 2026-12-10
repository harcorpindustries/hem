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

/* U+2212 MINUS SIGN: the SI Brochure writes negative numbers with it, not with a hyphen */
static const char k_minus[] = "\xe2\x88\x92";

const char *hem_unit_space(const char *unit) {
    if (!unit || !unit[0]) {
        return "";
    }
    /* plane angle: 30°, 5′, 2″ take no space; the degree Celsius does: 20 °C */
    if (strncmp(unit, "\xc2\xb0", 2) == 0 && unit[2] != 'C' && unit[2] != 'F') {
        return "";
    }
    if (strncmp(unit, "\xe2\x80\xb2", 3) == 0 || strncmp(unit, "\xe2\x80\xb3", 3) == 0) {
        return "";
    }
    return " ";
}

/* `num` as printed by printf, with a leading '-' turned into the minus sign; "-0" (and
 * "-0.00") loses its sign. `plus` puts '+' in front of a positive value. */
static void signed_text(const char *num, int plus, char *out, size_t size) {
    int zero = 1;
    for (const char *c = num; *c; ++c) {
        if (*c >= '1' && *c <= '9') {
            zero = 0;
        }
    }
    if (num[0] == '-') {
        snprintf(out, size, "%s%s", zero ? "" : k_minus, num + 1);
    } else {
        snprintf(out, size, "%s%s", plus && !zero ? "+" : "", num);
    }
}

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

static void format_si(double v, const char *unit, int sig, int compact, int plus, char *out,
                      size_t size) {
    if (!out || size == 0) {
        return;
    }
    unit = unit ? unit : "";
    if (!isfinite(v)) {
        snprintf(out, size, "%s%s%s",
                 v != v ? "NaN" : (v > 0 ? "\xe2\x88\x9e" : "\xe2\x88\x92\xe2\x88\x9e"),
                 hem_unit_space(unit), unit);
        return;
    }
    if (v == 0.0) {
        /* no prefix and no false precision for zero */
        snprintf(out, size, "0%s%s", hem_unit_space(unit), unit);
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
    char text[72];
    signed_text(num, plus, text, sizeof text);
    snprintf(out, size, "%s%s%s%s", text, unit[0] ? hem_unit_space(unit) : (p[0] ? " " : ""), p,
             unit);
}

void hem_format_si(double v, const char *unit, int sig, int compact, char *out, size_t size) {
    format_si(v, unit, sig, compact, 0, out, size);
}

void hem_format_si_signed(double v, const char *unit, int sig, char *out, size_t size) {
    format_si(v, unit, sig, 0, 1, out, size);
}

void hem_format_fixed(double v, int decimals, const char *unit, int plus, char *out,
                      size_t size) {
    if (!out || size == 0) {
        return;
    }
    unit = unit ? unit : "";
    if (!isfinite(v)) {
        format_si(v, unit, 4, 0, 0, out, size);
        return;
    }
    decimals = decimals < 0 ? 0 : (decimals > 9 ? 9 : decimals);
    char num[64], text[72];
    snprintf(num, sizeof num, "%.*f", decimals, v);
    signed_text(num, plus, text, sizeof text);
    snprintf(out, size, "%s%s%s", text, hem_unit_space(unit), unit);
}

/* UTF-8 superscript of an exponent: ⁻³, ¹², ⁰ */
static void superscript(int e, char *out, size_t size) {
    static const char *const k_sup[10] = {"\xe2\x81\xb0", "\xc2\xb9",     "\xc2\xb2",
                                          "\xc2\xb3",     "\xe2\x81\xb4", "\xe2\x81\xb5",
                                          "\xe2\x81\xb6", "\xe2\x81\xb7", "\xe2\x81\xb8",
                                          "\xe2\x81\xb9"};
    char digits[16];
    snprintf(digits, sizeof digits, "%d", e < 0 ? -e : e);
    size_t n = 0;
    out[0] = '\0';
    if (e < 0 && n + 4 < size) {
        memcpy(out, "\xe2\x81\xbb", 4); /* superscript minus, with the terminator */
        n = 3;
    }
    for (const char *d = digits; *d; ++d) {
        const char *g = k_sup[*d - '0'];
        const size_t gl = strlen(g);
        if (n + gl + 1 > size) {
            break;
        }
        memcpy(out + n, g, gl + 1);
        n += gl;
    }
}

void hem_format_sci(double v, int sig, const char *unit, char *out, size_t size) {
    if (!out || size == 0) {
        return;
    }
    unit = unit ? unit : "";
    if (!isfinite(v) || v == 0.0) {
        format_si(v, unit, 4, 0, 0, out, size); /* "0 J/Hz", "∞ J/Hz" */
        return;
    }
    sig = sig < 3 ? 3 : (sig > 6 ? 6 : sig);
    int e = (int)floor(log10(fabs(v)));
    double m = v / pow(10.0, e);
    const double r = pow(10.0, sig - 1);
    if (fabs(round(m * r) / r) >= 10.0) { /* 9.9996 -> 10.00: carry into the exponent */
        ++e;
        m /= 10.0;
    }
    char num[64], text[72];
    if (e >= 0 && e <= 3) {
        snprintf(num, sizeof num, "%.*f", sig - 1 - e > 0 ? sig - 1 - e : 0, v);
        signed_text(num, 0, text, sizeof text);
        snprintf(out, size, "%s%s%s", text, hem_unit_space(unit), unit);
        return;
    }
    char sup[32];
    snprintf(num, sizeof num, "%.*f", sig - 1, m);
    signed_text(num, 0, text, sizeof text);
    superscript(e, sup, sizeof sup);
    snprintf(out, size, "%s \xc3\x97 10%s%s%s", text, sup, hem_unit_space(unit), unit);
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

void hem_format_number(double v, int sig, char *out, size_t size) {
    if (!out || size == 0) {
        return;
    }
    sig = sig < 3 ? 3 : (sig > 6 ? 6 : sig);
    if (!isfinite(v) || v == 0.0) {
        format_si(v, "", 4, 0, 0, out, size);
        return;
    }
    const int e = (int)floor(log10(fabs(v)));
    if (e < -3 || e >= 6) {
        hem_format_sci(v, sig, "", out, size);
        return;
    }
    char num[64];
    snprintf(num, sizeof num, "%.*f", sig - 1 - e > 0 ? sig - 1 - e : 0, v);
    if (strchr(num, '.')) {
        size_t n = strlen(num);
        while (n > 0 && num[n - 1] == '0') {
            num[--n] = '\0';
        }
        if (n > 0 && num[n - 1] == '.') {
            num[--n] = '\0';
        }
    }
    signed_text(num, 0, out, size);
}

void hem_text_pad_left(char *s, size_t size, int glyphs) {
    if (!s || size == 0) {
        return;
    }
    int count = 0;
    for (const char *c = s; *c; ++c) {
        count += ((unsigned char)*c & 0xC0) != 0x80; /* lead bytes only */
    }
    const size_t len = strlen(s);
    const int pad = glyphs - count;
    if (pad <= 0 || len + (size_t)pad + 1 > size) {
        return;
    }
    memmove(s + pad, s, len + 1);
    memset(s, ' ', (size_t)pad);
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
    char ascii[64];
    if (strncmp(text, k_minus, 3) == 0) { /* what the app shows: the minus sign */
        snprintf(ascii, sizeof ascii, "-%s", text + 3);
        text = ascii;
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
