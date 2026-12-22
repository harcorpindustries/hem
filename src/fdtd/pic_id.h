/*
 * Permanent particle ids of the particle-in-cell solver: every macro-particle carries an id that
 * never changes while it lives, on the CPU (HemPic.id) and on the GPU (the fourth word of its
 * momentum, pu.w, shaders/fdtd.wgsl). The ids key the random numbers of the collisions with the
 * gas (pic/mcc_setup.h), so a run repeats bit for bit on the GPU whatever order its threads store
 * new particles in, and the CPU and the GPU draw the same random stream for the same particle.
 *
 * Every id comes from one counter, in an order that is the same on every run and on both
 * devices, so no two particles ever share one:
 *   - a plasma at the start: in the order it is loaded;
 *   - particles added through the API: when they are added (before the next step);
 *   - each step, after the push: the electrons secondary emission releases, in the order of the
 *     impacting particles' ids and, within an impact, in release order; then the pairs
 *     ionisation makes, in the order of their parents' ids
 *     (electron then ion: ids next + 2 r and next + 2 r + 1 for the r-th smallest parent id);
 *     then the beams' particles of the step, in the order the host makes them; then cathode
 *     emission, cell by cell in the emitters' order and in release order within a cell.
 * A particle that is not stored (the store is full, or an emitted particle lands in metal on the
 * CPU) still takes its id. The counter is 64-bit on the host; a run that would make more than
 * HEM_PIC_ID_LIMIT particles stops with an error instead of reusing ids.
 *
 * On the GPU the id is kept in a float word as a normal number (exponent 1 to 254, no zero,
 * subnormal, infinity or NaN), so loads and stores keep its bits on every GPU:
 *   bits = sign << 31 | ((r >> 23) + 1) << 23 | (r & 0x7FFFFF), with sign = id >= H and
 *   r = id mod H, H = 254 * 2^23; for id < HEM_PIC_ID_LIMIT = 2 H = 4,261,412,864.
 * shaders/fdtd.wgsl (pic_id_enc) and shaders/pic_mcc.wgsl (id_enc, id_dec) have the same
 * functions; unit.pic checks these.
 */
#ifndef HEM_FDTD_PIC_ID_H
#define HEM_FDTD_PIC_ID_H

#include <stdint.h>
#include <string.h>

#define HEM_PIC_ID_HALF  (254u << 23)
#define HEM_PIC_ID_LIMIT ((uint64_t)HEM_PIC_ID_HALF * 2u)

static inline uint32_t hem_pic_id_enc(uint32_t id) {
    const uint32_t sign = id >= HEM_PIC_ID_HALF ? 0x80000000u : 0u;
    const uint32_t r = id >= HEM_PIC_ID_HALF ? id - HEM_PIC_ID_HALF : id;
    return sign | (((r >> 23) + 1u) << 23) | (r & 0x7FFFFFu);
}

static inline uint32_t hem_pic_id_dec(uint32_t bits) {
    const uint32_t r = ((((bits >> 23) & 0xFFu) - 1u) << 23) | (bits & 0x7FFFFFu);
    return (bits & 0x80000000u) ? r + HEM_PIC_ID_HALF : r;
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
