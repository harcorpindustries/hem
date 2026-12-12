/*
 * Bearer tokens for the HTTP transport, from the operating system's random source.
 */
#if defined(_WIN32)
#define _CRT_RAND_S /* rand_s */
#endif

#include "mcp/http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int mcp_random_token(char *out, size_t size) {
    unsigned char b[16];
    int ok = 0;
    if (!out || size < 2 * sizeof b + 1) {
        return -1;
    }
#if defined(_WIN32)
    ok = 1;
    for (size_t i = 0; i < sizeof b; i += 4) {
        unsigned int v = 0;
        if (rand_s(&v) != 0) {
            ok = 0;
            break;
        }
        memcpy(b + i, &v, 4);
    }
#else
    FILE *f = fopen("/dev/urandom", "rb");
    if (f) {
        ok = fread(b, 1, sizeof b, f) == sizeof b;
        (void)fclose(f); /* read only */
    }
#endif
    if (!ok) {
        out[0] = '\0';
        return -1; /* no guessable fallback: the caller refuses to serve */
    }
    static const char hex[] = "0123456789abcdef";
    size_t o = 0;
    for (size_t i = 0; i < sizeof b; ++i) {
        out[o++] = hex[b[i] >> 4];
        out[o++] = hex[b[i] & 15];
    }
    out[o] = '\0';
    return 0;
}
