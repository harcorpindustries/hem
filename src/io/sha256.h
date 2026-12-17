/*
 * SHA-256 (FIPS 180-4, section 6.2): the digest of every chunk of a project file (hemfile.h).
 * Incremental, so a chunk is hashed while it streams.
 */
#ifndef HEM_IO_SHA256_H
#define HEM_IO_SHA256_H

#include <stddef.h>
#include <stdint.h>

#define HEM_SHA256_BYTES 32

typedef struct HemSha256 {
    uint32_t h[8];
    uint64_t bytes; /* message length so far */
    unsigned char block[64];
    size_t used; /* bytes in `block` */
} HemSha256;

void hem_sha256_init(HemSha256 *s);
void hem_sha256_update(HemSha256 *s, const void *data, size_t n);
void hem_sha256_final(HemSha256 *s, unsigned char out[HEM_SHA256_BYTES]);
/** The digest of `n` bytes in one call. */
void hem_sha256(const void *data, size_t n, unsigned char out[HEM_SHA256_BYTES]);
/** The digest as 64 lowercase hexadecimal digits and a NUL. */
void hem_sha256_hex(const unsigned char d[HEM_SHA256_BYTES], char out[2 * HEM_SHA256_BYTES + 1]);
/** Parse 64 hexadecimal digits (either case) into a digest: 0, or -1 when `hex` is not one. */
int hem_sha256_parse(const char *hex, unsigned char out[HEM_SHA256_BYTES]);

#endif
