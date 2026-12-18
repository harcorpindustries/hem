/* The command line as UTF-8 (cmdline_utf8.h). */
#include "platform/cmdline_utf8.h"

#include <stdlib.h>
#include <string.h>

/* The next code point of `w` at *i (advanced past it), or -1 for an unpaired surrogate. */
static long next_cp(const uint16_t *w, size_t n, size_t *i) {
    const uint32_t u = w[*i];
    *i += 1;
    if (u < 0xD800u || u > 0xDFFFu) {
        return (long)u;
    }
    if (u > 0xDBFFu || *i >= n) {
        return -1; /* a low surrogate first, or a high one at the end */
    }
    const uint32_t lo = w[*i];
    if (lo < 0xDC00u || lo > 0xDFFFu) {
        return -1; /* a high surrogate without its low one */
    }
    *i += 1;
    return (long)(0x10000u + ((u - 0xD800u) << 10) + (lo - 0xDC00u));
}

static size_t units(const uint16_t *w, size_t n) {
    if (n != (size_t)-1) {
        return n;
    }
    size_t k = 0;
    while (w[k]) {
        ++k;
    }
    return k;
}

static int cp_bytes(long cp) {
    return cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
}

long hem_utf16_utf8_len(const uint16_t *w, size_t n) {
    if (!w) {
        return -1;
    }
    n = units(w, n);
    long len = 0;
    for (size_t i = 0; i < n;) {
        const long cp = next_cp(w, n, &i);
        if (cp < 0) {
            return -1;
        }
        len += cp_bytes(cp);
    }
    return len;
}

long hem_utf16_to_utf8(const uint16_t *w, size_t n, char *out, size_t size) {
    if (!out || size == 0) {
        return -1;
    }
    out[0] = '\0';
    if (!w) {
        return -1;
    }
    n = units(w, n);
    size_t k = 0;
    for (size_t i = 0; i < n;) {
        const long cp = next_cp(w, n, &i);
        if (cp < 0) {
            out[0] = '\0';
            return -1;
        }
        const int b = cp_bytes(cp);
        if (k + (size_t)b >= size) {
            out[0] = '\0';
            return -1; /* no room for it and the NUL */
        }
        unsigned char *o = (unsigned char *)out + k;
        if (b == 1) {
            o[0] = (unsigned char)cp;
        } else if (b == 2) {
            o[0] = (unsigned char)(0xC0 | (cp >> 6));
            o[1] = (unsigned char)(0x80 | (cp & 0x3F));
        } else if (b == 3) {
            o[0] = (unsigned char)(0xE0 | (cp >> 12));
            o[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
            o[2] = (unsigned char)(0x80 | (cp & 0x3F));
        } else {
            o[0] = (unsigned char)(0xF0 | (cp >> 18));
            o[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
            o[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
            o[3] = (unsigned char)(0x80 | (cp & 0x3F));
        }
        k += (size_t)b;
    }
    out[k] = '\0';
    return (long)k;
}

long hem_utf8_to_utf16(const char *s, uint16_t *out, size_t size) {
    if (!out || size == 0) {
        return -1;
    }
    out[0] = 0;
    if (!s) {
        return -1;
    }
    const unsigned char *p = (const unsigned char *)s;
    size_t k = 0;
    while (*p) {
        const unsigned c = *p;
        size_t n;
        uint32_t cp, lo = 0x80u, hi = 0xBFu;
        if (c < 0x80u) {
            n = 0;
            cp = c;
        } else if (c >= 0xC2u && c <= 0xDFu) {
            n = 1;
            cp = c & 0x1Fu;
        } else if (c >= 0xE0u && c <= 0xEFu) {
            n = 2;
            cp = c & 0x0Fu;
            lo = c == 0xE0u ? 0xA0u : 0x80u; /* shortest form only */
            hi = c == 0xEDu ? 0x9Fu : 0xBFu; /* no surrogates */
        } else if (c >= 0xF0u && c <= 0xF4u) {
            n = 3;
            cp = c & 0x07u;
            lo = c == 0xF0u ? 0x90u : 0x80u;
            hi = c == 0xF4u ? 0x8Fu : 0xBFu; /* up to U+10FFFF */
        } else {
            out[0] = 0;
            return -1;
        }
        for (size_t j = 1; j <= n; ++j) {
            const unsigned d = p[j]; /* the NUL ends the loop: it is not a continuation byte */
            if (j == 1 ? (d < lo || d > hi) : (d & 0xC0u) != 0x80u) {
                out[0] = 0;
                return -1;
            }
            cp = (cp << 6) | (d & 0x3Fu);
        }
        p += n + 1;
        const size_t need = cp >= 0x10000u ? 2 : 1;
        if (k + need >= size) {
            out[0] = 0;
            return -1;
        }
        if (need == 2) {
            out[k++] = (uint16_t)(0xD800u + ((cp - 0x10000u) >> 10));
            out[k++] = (uint16_t)(0xDC00u + ((cp - 0x10000u) & 0x3FFu));
        } else {
            out[k++] = (uint16_t)cp;
        }
    }
    out[k] = 0;
    return (long)k;
}

long hem_utf16_message_to_utf8(const void *data, size_t bytes, char *out, size_t size) {
    if (!out || size == 0) {
        return -1;
    }
    out[0] = '\0';
    /* the string can be no longer in UTF-16 units than in UTF-8 bytes */
    if (!data || bytes < 4 || bytes % 2 != 0 || bytes / 2 > size) {
        return -1;
    }
    const size_t n = bytes / 2;
    uint16_t *w = (uint16_t *)malloc(bytes);
    if (!w) {
        return -1;
    }
    memcpy(w, data, bytes); /* read as 16-bit units whatever the sender's alignment */
    long rc = -1;
    if (w[n - 1] == 0) {
        size_t i = 0;
        while (i + 1 < n && w[i] != 0) {
            ++i;
        }
        if (i + 1 == n) { /* no 0 before the last unit */
            rc = hem_utf16_to_utf8(w, n - 1, out, size);
        }
    }
    free(w);
    return rc;
}

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <shellapi.h>

char **hem_cmdline_utf8_split(const wchar_t *cmdline, int *argc) {
    if (!cmdline || !argc) {
        return NULL;
    }
    int wc = 0;
    LPWSTR *wv = CommandLineToArgvW(cmdline, &wc);
    if (!wv || wc < 0) {
        if (wv) {
            LocalFree(wv);
        }
        return NULL;
    }
    /* one block: the pointers, then the strings */
    size_t bytes = (size_t)(wc + 1) * sizeof(char *);
    uint16_t *tmp = NULL;
    size_t tmp_n = 0;
    char **out = NULL;
    for (int pass = 0; pass < 2; ++pass) {
        char *dst = out ? (char *)(out + wc + 1) : NULL;
        for (int i = 0; i < wc; ++i) {
            const size_t len = wcslen(wv[i]);
            if (len + 1 > tmp_n) {
                uint16_t *t = (uint16_t *)realloc(tmp, (len + 1) * sizeof *t);
                if (!t) {
                    goto fail;
                }
                tmp = t;
                tmp_n = len + 1;
            }
            for (size_t j = 0; j <= len; ++j) {
                tmp[j] = (uint16_t)wv[i][j];
            }
            const long u8 = hem_utf16_utf8_len(tmp, len);
            if (u8 < 0) {
                goto fail; /* an unpaired surrogate: no UTF-8 name for it */
            }
            if (!out) {
                bytes += (size_t)u8 + 1;
                continue;
            }
            hem_utf16_to_utf8(tmp, len, dst, (size_t)u8 + 1);
            out[i] = dst;
            dst += u8 + 1;
        }
        if (!out) {
            out = (char **)malloc(bytes);
            if (!out) {
                goto fail;
            }
            out[wc] = NULL;
        }
    }
    free(tmp);
    LocalFree(wv);
    *argc = wc;
    return out;
fail:
    free(tmp);
    free(out);
    LocalFree(wv);
    return NULL;
}

int hem_cmdline_utf8(int *argc, char ***argv) {
    if (GetACP() != CP_UTF8) {
        return 0; /* the manifest did not take effect (before Windows 10 1903) */
    }
    int n = 0;
    char **v = hem_cmdline_utf8_split(GetCommandLineW(), &n);
    if (!v) {
        return 0;
    }
    if (n < 1) {
        free(v);
        return 0;
    }
    *argc = n;
    *argv = v; /* kept until the process ends */
    return 1;
}
#endif
