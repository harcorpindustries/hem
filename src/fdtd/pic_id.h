/*
 * Permanent particle ids of the particle-in-cell solver: every macro-particle carries a 31-bit
 * id that never changes while it lives, on the CPU (HemPic.id) and on the GPU (the fourth word
 * of its momentum, pu.w, shaders/fdtd.wgsl). The ids key the random numbers of the collisions
 * with the gas (pic/mcc_setup.h), so a run repeats bit for bit on the GPU whatever order the
 * threads store new particles in, and the CPU and the GPU draw the same random streams for the
 * same particle.
 *
 *   - particles made on the host (a plasma at the start, beams, particles added through the
 *     API) take the next value of a counter, below 2^30, in the order they are made (the same
 *     order on both devices);
 *   - particles made on the GPU or in parallel (cathode emission, the pairs ionisation makes)
 *     take an id derived from where and when they are made: a hash of a tag, the step and two
 *     more numbers, between 2^30 and HEM_PIC_ID_LIMIT. Two particles alive at once share a
 *     derived id with a probability of about n^2 / 2^32 for n such particles; they then draw the
 *     same numbers, which is harmless for the statistics.
 *
 * On the GPU the id is kept in a float word as a normal number (exponent 1 to 254, no zero,
 * subnormal, infinity or NaN), so loads and stores keep its bits on every GPU:
 *   bits = ((id >> 23) + 1) << 23 | (id & 0x7FFFFF), for id < HEM_PIC_ID_LIMIT = 254 * 2^23.
 * shaders/fdtd.wgsl and shaders/pic_mcc.wgsl have the same functions (pic_id_enc,
 * pic_id_dec, pic_id_derive); unit.pic checks them against these.
 */
#ifndef HEM_FDTD_PIC_ID_H
#define HEM_FDTD_PIC_ID_H

#include <stdint.h>
#include <string.h>

#define HEM_PIC_ID_LIMIT   (254u << 23)
#define HEM_PIC_ID_DERIVED (1u << 30)

/* tags of derived ids */
#define HEM_PIC_ID_EMIT 0x454D4954u /* "EMIT" */
#define HEM_PIC_ID_PAIR 0x50414952u /* "PAIR" */

/* The PCG output hash of fdtd.wgsl (pic_hash). */
static inline uint32_t hem_pic_hash(uint32_t v) {
    const uint32_t st = v * 747796405u + 2891336453u;
    const uint32_t w = ((st >> ((st >> 28u) + 4u)) ^ st) * 277803737u;
    return (w >> 22u) ^ w;
}

static inline uint32_t hem_pic_id_derive(uint32_t tag, uint32_t a, uint32_t b, uint32_t c) {
    const uint32_t h = hem_pic_hash(tag ^ hem_pic_hash(a ^ hem_pic_hash(b ^ hem_pic_hash(c))));
    return HEM_PIC_ID_DERIVED + h % (HEM_PIC_ID_LIMIT - HEM_PIC_ID_DERIVED);
}

/* The counter's id: below 2^30, wrapping after 2^30 particles. */
static inline uint32_t hem_pic_id_counter(uint64_t n) {
    return (uint32_t)(n & (HEM_PIC_ID_DERIVED - 1u));
}

static inline uint32_t hem_pic_id_enc(uint32_t id) {
    return (((id >> 23) + 1u) << 23) | (id & 0x7FFFFFu);
}

static inline uint32_t hem_pic_id_dec(uint32_t bits) {
    return (((bits >> 23) - 1u) << 23) | (bits & 0x7FFFFFu);
}

static inline float hem_pic_id_float(uint32_t id) {
    const uint32_t b = hem_pic_id_enc(id);
    float f;
    memcpy(&f, &b, sizeof f);
    return f;
}

static inline uint32_t hem_pic_id_of_float(float f) {
    uint32_t b;
    memcpy(&b, &f, sizeof b);
    return hem_pic_id_dec(b);
}

#endif
