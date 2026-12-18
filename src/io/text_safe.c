#include "io/text_safe.h"

#include <string.h>

size_t hem_utf8_fit(const char *s, size_t max_bytes) {
    const size_t len = strlen(s);
    if (len <= max_bytes) {
        return len;
    }
    size_t n = max_bytes;
    /* back off over continuation bytes (10xxxxxx) to the lead byte of the cut character,
     * which is then left out */
    while (n > 0 && ((unsigned char)s[n] & 0xC0u) == 0x80u) {
        --n;
    }
    return n;
}

void hem_utf8_copy(char *dst, size_t size, const char *src) {
    if (!dst || size == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    const size_t n = hem_utf8_fit(src, size - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
}

int hem_utf8_valid(const char *s, size_t len, size_t *bad_at) {
    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0;
    while (i < len) {
        const unsigned c = p[i];
        size_t n = 0;                    /* continuation bytes that follow */
        unsigned lo = 0x80u, hi = 0xBFu; /* allowed range of the first continuation byte */
        if (c < 0x80u) {
            ++i;
            continue;
        } else if (c >= 0xC2u && c <= 0xDFu) {
            n = 1;
        } else if (c >= 0xE0u && c <= 0xEFu) {
            n = 2;
            lo = c == 0xE0u ? 0xA0u : 0x80u; /* no overlong forms */
            hi = c == 0xEDu ? 0x9Fu : 0xBFu; /* no surrogates U+D800..U+DFFF */
        } else if (c >= 0xF0u && c <= 0xF4u) {
            n = 3;
            lo = c == 0xF0u ? 0x90u : 0x80u; /* no overlong forms */
            hi = c == 0xF4u ? 0x8Fu : 0xBFu; /* nothing above U+10FFFF */
        } else {
            break; /* a continuation byte without a lead, C0, C1 or F5..FF */
        }
        if (n >= len - i) {
            break; /* the text ends inside the character */
        }
        if (p[i + 1] < lo || p[i + 1] > hi) {
            break;
        }
        size_t k = 2;
        for (; k <= n; ++k) {
            if ((p[i + k] & 0xC0u) != 0x80u) {
                break;
            }
        }
        if (k <= n) {
            break;
        }
        i += n + 1;
    }
    if (i < len && bad_at) {
        *bad_at = i;
    }
    return i >= len;
}

int hem_csv_formula_start(const char *s) {
    return s && (s[0] == '=' || s[0] == '+' || s[0] == '-' || s[0] == '@' || s[0] == '\t' ||
                 s[0] == '\r');
}

void hem_csv_write_cell(FILE *f, const char *s) {
    if (!s) {
        s = "";
    }
    const int formula = hem_csv_formula_start(s);
    const int quote = strpbrk(s, ",\"\r\n") != NULL;
    if (quote) {
        fputc('"', f);
    }
    if (formula) {
        fputc('\'', f);
    }
    for (const char *p = s; *p; ++p) {
        if (*p == '"') {
            fputc('"', f);
        }
        fputc(*p, f);
    }
    if (quote) {
        fputc('"', f);
    }
}
