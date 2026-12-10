#include "io/slice_image.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* colours of shaders/slice.wgsl */
static const float k_bg[3] = {0.027f, 0.035f, 0.039f};
static const float k_green[3] = {0.357f, 1.0f, 0.561f};
static const float k_amber[3] = {1.0f, 0.690f, 0.0f};
static const float k_cyan[3] = {0.0f, 0.85f, 1.0f};
static const float k_deep[3] = {0.035f, 0.22f, 0.11f};
static const float k_white[3] = {0.92f, 1.0f, 0.94f};

static float clamp01(float x) {
    return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
}

static void mix(const float a[3], const float b[3], float t, float out[3]) {
    for (int i = 0; i < 3; ++i) {
        out[i] = a[i] + (b[i] - a[i]) * t;
    }
}

static float shape(float t, float log_db) {
    if (log_db > 0.0f) {
        if (t <= 0.0f) {
            return 0.0f;
        }
        return clamp01(1.0f + 20.0f * log10f(t) / log_db);
    }
    return powf(clamp01(t), 0.6f);
}

static void night_vision(float x, float out[3]) {
    if (x < 0.4f) {
        mix(k_bg, k_deep, x / 0.4f, out);
    } else if (x < 0.85f) {
        mix(k_deep, k_green, (x - 0.4f) / 0.45f, out);
    } else {
        mix(k_green, k_white, (x - 0.85f) / 0.15f, out);
    }
}

static void diverging(float s, float out[3]) {
    const float a = clamp01(fabsf(s));
    mix(k_bg, s < 0.0f ? k_cyan : k_amber, a, out);
}

static void viridis(float t, float out[3]) {
    static const float c[7][3] = {
        {0.2777f, 0.0054f, 0.3341f},   {0.1050f, 1.4046f, 1.3846f},
        {-0.3309f, 0.2148f, 0.0951f},  {-4.6342f, -5.7991f, -19.3324f},
        {6.2283f, 14.1799f, 56.6906f}, {4.7764f, -13.7451f, -65.3530f},
        {-5.4355f, 4.6459f, 26.3124f},
    };
    const float x = clamp01(t);
    for (int i = 0; i < 3; ++i) {
        float v = c[6][i];
        for (int k = 5; k >= 0; --k) {
            v = c[k][i] + x * v;
        }
        out[i] = clamp01(v);
    }
}

/* cividis (Nunez, Anderton and Renslow 2018), 33 samples of matplotlib's 256-entry table,
 * linearly interpolated (within 0.021 of the table); shaders/slice.wgsl and volume.wgsl hold
 * the same samples */
static void cividis(float t, float out[3]) {
    static const float c[33][3] = {
        {0.0000f, 0.1351f, 0.3048f},
        {0.0000f, 0.1579f, 0.3573f},
        {0.0000f, 0.1786f, 0.4143f},
        {0.0165f, 0.1983f, 0.4413f},
        {0.1024f, 0.2201f, 0.4359f},
        {0.1534f, 0.2420f, 0.4302f},
        {0.1942f, 0.2639f, 0.4260f},
        {0.2299f, 0.2855f, 0.4235f},
        {0.2627f, 0.3072f, 0.4228f},
        {0.2936f, 0.3288f, 0.4237f},
        {0.3231f, 0.3504f, 0.4261f},
        {0.3517f, 0.3722f, 0.4300f},
        {0.3795f, 0.3941f, 0.4354f},
        {0.4068f, 0.4162f, 0.4422f},
        {0.4337f, 0.4385f, 0.4506f},
        {0.4601f, 0.4611f, 0.4613f},
        {0.4869f, 0.4839f, 0.4707f},
        {0.5160f, 0.5069f, 0.4727f},
        {0.5457f, 0.5302f, 0.4718f},
        {0.5760f, 0.5539f, 0.4690f},
        {0.6067f, 0.5779f, 0.4641f},
        {0.6378f, 0.6023f, 0.4575f},
        {0.6693f, 0.6272f, 0.4489f},
        {0.7011f, 0.6524f, 0.4382f},
        {0.7334f, 0.6782f, 0.4253f},
        {0.7661f, 0.7044f, 0.4101f},
        {0.7993f, 0.7312f, 0.3921f},
        {0.8329f, 0.7586f, 0.3711f},
        {0.8670f, 0.7865f, 0.3462f},
        {0.9016f, 0.8150f, 0.3166f},
        {0.9369f, 0.8441f, 0.2806f},
        {0.9733f, 0.8737f, 0.2345f},
        {0.9957f, 0.9093f, 0.2178f}};
    const float x = clamp01(t) * 32.0f;
    int i = (int)x;
    i = i > 31 ? 31 : i;
    mix(c[i], c[i + 1], x - (float)i, out);
}

void hem_image_cmap_eval(HemImageCmap cmap, float t, float out[3]) {
    switch (cmap) {
    case HEM_IMAGE_CMAP_NIGHT:
        night_vision(clamp01(t), out);
        break;
    case HEM_IMAGE_CMAP_DIVERGING:
        diverging(2.0f * clamp01(t) - 1.0f, out);
        break;
    case HEM_IMAGE_CMAP_CIVIDIS:
        cividis(t, out);
        break;
    default:
        viridis(t, out);
        break;
    }
}

int hem_image_cmap_from_name(const char *name) {
    static const char *const names[] = {"auto", "night", "diverging", "viridis", "cividis"};
    for (int i = 0; name && i < 5; ++i) {
        if (strcmp(name, names[i]) == 0) {
            return i;
        }
    }
    return -1;
}

float hem_slice_to_rgba(const float *values, int w, int h, const HemSliceStyle *style,
                        uint8_t **rgba) {
    *rgba = NULL;
    const int scale = style->scale > 1 ? style->scale : 1;
    if (w <= 0 || h <= 0 || (size_t)w * scale > 16384u || (size_t)h * scale > 16384u) {
        return -1.0f;
    }
    const size_t n = (size_t)w * (size_t)h;
    float range = style->range;
    if (range <= 0.0f) {
        range = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const float a = fabsf(values[i]);
            if (isfinite(a) && a > range) {
                range = a;
            }
        }
        if (range <= 0.0f) {
            range = 1.0f;
        }
    }
    HemImageCmap cmap = style->cmap;
    if (cmap == HEM_IMAGE_CMAP_AUTO) {
        cmap = style->is_signed ? HEM_IMAGE_CMAP_DIVERGING : HEM_IMAGE_CMAP_VIRIDIS;
    }
    const size_t W = (size_t)w * scale, H = (size_t)h * scale;
    uint8_t *img = (uint8_t *)malloc(W * H * 4u);
    if (!img) {
        return -1.0f;
    }
    for (int v = 0; v < h; ++v) {
        for (int u = 0; u < w; ++u) {
            const float x = values[(size_t)u + (size_t)w * v] / range;
            float c[3];
            if (!isfinite(x)) {
                c[0] = 1.0f, c[1] = 0.231f, c[2] = 0.188f; /* alert red */
            } else if (cmap == HEM_IMAGE_CMAP_DIVERGING) {
                const float m = shape(fabsf(x), style->log_db);
                diverging(x < 0.0f ? -m : m, c);
            } else if (cmap == HEM_IMAGE_CMAP_VIRIDIS || cmap == HEM_IMAGE_CMAP_CIVIDIS) {
                const float m = shape(fabsf(x), style->log_db);
                const float t = style->is_signed ? 0.5f + 0.5f * (x < 0.0f ? -m : m) : m;
                if (cmap == HEM_IMAGE_CMAP_VIRIDIS) {
                    viridis(t, c);
                } else {
                    cividis(t, c);
                }
            } else {
                night_vision(shape(fabsf(x), style->log_db), c);
            }
            const uint8_t px[4] = {(uint8_t)lroundf(clamp01(c[0]) * 255.0f),
                                   (uint8_t)lroundf(clamp01(c[1]) * 255.0f),
                                   (uint8_t)lroundf(clamp01(c[2]) * 255.0f), 255};
            const size_t row0 = (size_t)(h - 1 - v) * scale; /* +v up */
            for (int dy = 0; dy < scale; ++dy) {
                uint8_t *row = img + ((row0 + dy) * W + (size_t)u * scale) * 4u;
                for (int dx = 0; dx < scale; ++dx) {
                    memcpy(row + dx * 4, px, 4);
                }
            }
        }
    }
    *rgba = img;
    return range;
}
