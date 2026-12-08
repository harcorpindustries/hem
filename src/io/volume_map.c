#include "io/volume_map.h"

#include <math.h>

int hem_volume_map(const uint32_t n[3], const uint32_t pml_lo[3], const uint32_t pml_hi[3],
                   int include_pml, uint32_t max_axis, uint32_t max_total, HemVolumeMap *m) {
    if (max_axis < 2u) {
        max_axis = 2u;
    }
    for (int a = 0; a < 3; ++a) {
        uint32_t lo = 0u, hi = n[a];
        if (!include_pml) {
            lo = pml_lo[a];
            hi = n[a] > pml_hi[a] ? n[a] - pml_hi[a] : 0u;
        }
        if (hi <= lo) {
            return -1;
        }
        m->lo[a] = lo;
        m->count[a] = hi - lo;
    }
    /* one stride for all axes, so the texture keeps the grid's proportions */
    uint32_t s = 1u;
    for (;;) {
        uint64_t total = 1u;
        int fits = 1;
        for (int a = 0; a < 3; ++a) {
            const uint32_t d = (m->count[a] - 1u) / s + 1u;
            fits &= d <= max_axis;
            total *= d;
        }
        if (fits && total <= (uint64_t)max_total) {
            break;
        }
        ++s;
    }
    for (int a = 0; a < 3; ++a) {
        m->stride[a] = s;
        m->dim[a] = (m->count[a] - 1u) / s + 1u;
    }
    return 0;
}

uint32_t hem_volume_node(const HemVolumeMap *m, int axis, uint32_t t) {
    const uint32_t k = t * m->stride[axis];
    return m->lo[axis] + (k < m->count[axis] ? k : m->count[axis] - 1u);
}

float hem_volume_shape(float t, float log_db) {
    if (log_db > 0.0f) {
        if (!(t > 0.0f)) {
            return 0.0f;
        }
        const float s = 1.0f + 20.0f * log10f(t) / log_db;
        return s < 0.0f ? 0.0f : (s > 1.0f ? 1.0f : s);
    }
    const float c = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return powf(c, 0.6f);
}

static float smoothstepf(float e0, float e1, float x) {
    float t = (x - e0) / (e1 - e0);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

float hem_volume_alpha(float s, float threshold, float opacity, float step_texels) {
    const float a = opacity * smoothstepf(threshold, threshold + 0.15f, s);
    if (!(a > 0.0f)) {
        return 0.0f;
    }
    const float clamped = a > 0.999f ? 0.999f : a;
    return 1.0f - powf(1.0f - clamped, step_texels);
}

float hem_volume_iso_level(float db_below_max, float log_db) {
    const float db = db_below_max > 0.0f ? -db_below_max : db_below_max;
    return hem_volume_shape(powf(10.0f, db / 20.0f), log_db);
}
