#include "app/brand_fit.h"

#include "app/theme.h"

#include <math.h>

float hem_brand_header_h(float view_w) {
    /* one logical px taller for every 80 px of width past 1280 */
    const float h = HEM_UI_BRAND_HEADER_H + floorf((view_w - 1280.0f) / 80.0f);
    return h < HEM_UI_BRAND_HEADER_H       ? HEM_UI_BRAND_HEADER_H
           : h > HEM_UI_BRAND_HEADER_MAX_H ? HEM_UI_BRAND_HEADER_MAX_H
                                           : h;
}

static float width_of(float h, float aspect) {
    return roundf(h * aspect);
}

HemBrandFit hem_brand_fit(float pref_h, float min_h, float aspect, float room, float lead,
                          float lead_tight, float scale) {
    HemBrandFit f = {0, 0, 0.0f, 0.0f};
    if (!(scale > 0.0f) || !(aspect > 0.0f)) {
        return f;
    }
    const float least = ceilf(min_h * scale - 0.001f); /* never fewer px than this */
    float h = roundf(pref_h * scale);
    h = h < least ? least : h;
    const float pad = roundf(lead * scale), pad_tight = roundf(lead_tight * scale);
    /* 1. as it should be; 2. less padding, same size */
    for (int tight = 0; tight < 2; ++tight) {
        if (pad_tight < pad || tight == 0) {
            if (width_of(h, aspect) + (tight ? pad_tight : pad) <= room) {
                f.show = 1;
                f.tight = tight;
                f.h = h;
                f.w = width_of(h, aspect);
                return f;
            }
        }
    }
    /* 3. less padding and a smaller wordmark, down to the least size */
    float s = floorf((room - pad_tight) / aspect) + 1.0f; /* the width rounds: try one more */
    s = s > h ? h : s;
    while (s >= least && width_of(s, aspect) + pad_tight > room) {
        s -= 1.0f;
    }
    if (s >= least) {
        f.show = 1;
        f.tight = 1;
        f.h = s;
        f.w = width_of(s, aspect);
    }
    return f; /* 4. no room: left out */
}
