/*
 * GPU layout of the per-node material indices.
 *
 * The setup keeps one 32-bit word per node for E and one for H, with the coefficient index of
 * the x, y and z component in bytes 0, 1 and 2 (fdtd.h). Byte 3 is unused and most scenes have
 * only a few coefficient entries (materials, port loads, thin-wire entries), so most of each
 * word is zero. On the GPU the three indices of a node are stored with only as many bits as
 * the scene's entries need, and 2, 4 or 8 nodes share a word:
 *
 *   entries   bits per index   nodes per word   bytes per node (E and H)
 *   <= 2      1                8                1
 *   <= 4      2                4                2
 *   <= 32     5                2                4
 *   <= 256    8                1                8 (the setup's own words, unchanged)
 *
 * The node count per word is a power of two, so the kernels find a node's word with a shift
 * (fdtd.wgsl mat_e_at, mat_h_at). The setup allows at most 256 entries (HEM_MAX_MATERIALS
 * plus ports and thin-wire entries are checked against 256), so no scene loses capacity.
 * Unpacking gives back the setup's word exactly, so the solver reads the same coefficients.
 */
#include "fdtd/fdtd.h"

#include <string.h>

HemMatPack hem_mat_pack_for(uint32_t n_coef, uint32_t force_bits) {
    static const uint32_t bits[4] = {1u, 2u, 5u, 8u}, shift[4] = {3u, 2u, 1u, 0u};
    HemMatPack f = {8u, 0u};
    if (force_bits != 1u && force_bits != 2u && force_bits != 5u && force_bits != 8u) {
        force_bits = 0u; /* not a width: choose */
    }
    for (int k = 0; k < 4; ++k) {
        if (force_bits ? force_bits == bits[k] : n_coef <= (1u << bits[k])) {
            f.bits = bits[k];
            f.log2 = shift[k];
            break;
        }
    }
    if (force_bits && n_coef > (1u << f.bits)) {
        /* a forced width that cannot hold the entries: the widest */
        f.bits = 8u;
        f.log2 = 0u;
    }
    return f;
}

uint64_t hem_mat_pack_words(HemMatPack f, uint64_t n) {
    const uint64_t per = 1ull << f.log2;
    return (n + per - 1u) / per;
}

int hem_mat_pack(HemMatPack f, const uint32_t *ids, uint64_t n, uint32_t *out) {
    const uint64_t words = hem_mat_pack_words(f, n);
    if (f.bits == 8u) {
        memcpy(out, ids, (size_t)n * sizeof(uint32_t));
        return 0;
    }
    memset(out, 0, (size_t)words * sizeof(uint32_t));
    const uint32_t mask = (1u << f.bits) - 1u, per = 1u << f.log2;
    for (uint64_t c = 0; c < n; ++c) {
        const uint32_t w = ids[c];
        const uint32_t x = w & 0xFFu, y = (w >> 8) & 0xFFu, z = (w >> 16) & 0xFFu;
        if ((w >> 24) || x > mask || y > mask || z > mask) {
            return -1;
        }
        const uint32_t field = x | (y << f.bits) | (z << (2u * f.bits));
        out[c >> f.log2] |= field << ((uint32_t)(c & (per - 1u)) * 3u * f.bits);
    }
    return 0;
}

uint32_t hem_mat_unpack(HemMatPack f, const uint32_t *words, uint64_t c) {
    const uint32_t w = words[c >> f.log2];
    if (f.bits == 8u) {
        return w;
    }
    const uint32_t field = w >> ((uint32_t)(c & ((1u << f.log2) - 1u)) * 3u * f.bits);
    const uint32_t mask = (1u << f.bits) - 1u;
    return (field & mask) | (((field >> f.bits) & mask) << 8) |
           (((field >> (2u * f.bits)) & mask) << 16);
}
