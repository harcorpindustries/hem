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
