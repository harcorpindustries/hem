/*
 * Fuzz target: the .hem container reader (hem_file_open_memory and hem_file_read,
 * src/io/hemfile.c): header, trailer, manifest validation, Zstandard decoding, the byte
 * shuffle, digests and the binary32 check.
 *
 * The first byte picks how the rest of the input is used:
 *   even: the rest is a whole file;
 *   odd:  the rest is a manifest and a chunk area: a 2-byte little-endian length L, L bytes
 *         of chunks, then the manifest's JSON text. The file is built around them with a real
 *         header, the manifest compressed and the trailer's digest right, so the fuzzer gets
 *         past the checksums to the manifest checks and the chunk decoding.
 * Every usable chunk of a file that opens is read (at most 4 MiB each).
 */
#include "fuzz.h"

#include "io/hemfile.h"
#include "io/sha256.h"

#include <zstd.h>

static unsigned char *build(const uint8_t *in, size_t n, size_t *size) {
    if (n < 2) {
        return NULL;
    }
    size_t area = (size_t)in[0] | ((size_t)in[1] << 8);
    if (area > n - 2) {
        area = n - 2;
    }
    const uint8_t *chunks = in + 2;
    const char *manifest = (const char *)(in + 2 + area);
    const size_t mn = n - 2 - area;
    const size_t bound = ZSTD_compressBound(mn);
    unsigned char *b = (unsigned char *)malloc(16 + area + bound + 64);
    if (!b) {
        return NULL;
    }
    static const unsigned char sig[8] = {0x89u, 'H', 'E', 'M', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    memcpy(b, sig, 8);
    memset(b + 8, 0, 8);
    b[8] = HEM_FILE_MAJOR;
    if (area) {
        memcpy(b + 16, chunks, area);
    }
    const size_t z = ZSTD_compress(b + 16 + area, bound, manifest, mn, 1);
    if (ZSTD_isError(z)) {
        free(b);
        return NULL;
    }
    unsigned char *t = b + 16 + area + z;
    const uint64_t moff = 16 + area;
    for (int i = 0; i < 8; ++i) {
        t[i] = (unsigned char)(moff >> (8 * i));
        t[8 + i] = (unsigned char)((uint64_t)z >> (8 * i));
        t[16 + i] = (unsigned char)((uint64_t)mn >> (8 * i));
    }
    hem_sha256(manifest, mn, t + 24);
    memcpy(t + 56, "HEM-END\x1a", 8);
    *size = 16 + area + z + 64;
    return b;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size == 0) {
        return 0;
    }
    unsigned char *owned = NULL;
    const unsigned char *file = data + 1;
    size_t n = size - 1;
    if (data[0] & 1u) {
        owned = build(data + 1, size - 1, &n);
        if (!owned) {
            return 0;
        }
        file = owned;
    }
    char err[512];
    HemFile *f = hem_file_open_memory(file, n, err, sizeof err);
    for (int i = 0; f && i < hem_file_chunk_count(f); ++i) {
        size_t got = 0;
        void *p = hem_file_read_alloc(f, i, (uint64_t)4 << 20, &got, err, sizeof err);
        free(p);
    }
    if (f) {
        (void)hem_file_find(f, "scene.json");
        (void)hem_file_meta(f);
    }
    hem_file_close(f);
    free(owned);
    return 0;
}
