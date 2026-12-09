/*
 * Philox4x32-10 counter-based random numbers (Salmon et al., "Parallel random numbers: as
 * easy as 1, 2, 3", SC11). A counter and a key give four 32-bit words with no state, so every
 * GPU thread and the CPU make the same numbers for the same (counter, key): runs are
 * reproducible whatever the thread count. shaders/numerics/linalg.wgsl has the same function.
 */
#ifndef HEM_NUMERICS_PHILOX_H
#define HEM_NUMERICS_PHILOX_H

#include <stddef.h>
#include <stdint.h>

typedef struct HemPhilox4 {
    uint32_t v[4];
} HemPhilox4;

static inline HemPhilox4 hem_philox4x32_10(HemPhilox4 ctr, uint32_t k0, uint32_t k1) {
    for (int r = 0; r < 10; ++r) {
        if (r > 0) {
            k0 += 0x9E3779B9u;
            k1 += 0xBB67AE85u;
        }
        const uint64_t p0 = (uint64_t)0xD2511F53u * ctr.v[0];
        const uint64_t p1 = (uint64_t)0xCD9E8D57u * ctr.v[2];
        const uint32_t hi0 = (uint32_t)(p0 >> 32), lo0 = (uint32_t)p0;
        const uint32_t hi1 = (uint32_t)(p1 >> 32), lo1 = (uint32_t)p1;
        HemPhilox4 o;
        o.v[0] = hi1 ^ ctr.v[1] ^ k0;
        o.v[1] = lo1;
        o.v[2] = hi0 ^ ctr.v[3] ^ k1;
        o.v[3] = lo0;
        ctr = o;
    }
    return ctr;
}

/* n words: word w comes from block b = w / 4 with counter (b, c0, c1, 0) and key (seed low,
 * seed high), output word w % 4. The GPU fill (hem_gpu_num_rng_fill) gives the same words. */
static inline void hem_philox_fill(uint64_t seed, uint32_t c0, uint32_t c1, size_t n,
                                   uint32_t *out) {
    for (size_t b = 0; b * 4 < n; ++b) {
        HemPhilox4 c = {{(uint32_t)b, c0, c1, 0u}};
        const HemPhilox4 r = hem_philox4x32_10(c, (uint32_t)seed, (uint32_t)(seed >> 32));
        for (size_t w = 0; w < 4 && b * 4 + w < n; ++w) {
            out[b * 4 + w] = r.v[w];
        }
    }
}

/* A 32-bit word to a float in [0, 1) with 24 random bits (exact in f32, as on the GPU). */
static inline float hem_u01(uint32_t x) {
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}

#endif
