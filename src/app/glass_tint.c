#include "app/glass_tint.h"

#include "app/theme.h"

#include <math.h>

static double linear(double c) {
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double encode(double l) {
    return l <= 0.0031308 ? l * 12.92 : 1.055 * pow(l, 1.0 / 2.4) - 0.055;
}

double hem_glass_grey_max(void) {
    const unsigned t = HEM_COL_TEXT;
    const double lum = 0.2126 * linear(((t >> 16) & 0xFFu) / 255.0) +
                       0.7152 * linear(((t >> 8) & 0xFFu) / 255.0) +
                       0.0722 * linear((t & 0xFFu) / 255.0);
    /* (lum + 0.05) / (g + 0.05) = aim, for the glass's luminance g */
    return encode((lum + 0.05) / HEM_GLASS_TINT_AIM - 0.05);
}

double hem_glass_tint_for(double backdrop, double solidness) {
    const double f = HEM_UI_GLASS_FILL, lo = HEM_UI_GLASS_TINT_MIN, hi = HEM_UI_GLASS_TINT;
    const double b = backdrop > 1e-4 ? (backdrop < 1.0 ? backdrop : 1.0) : 1e-4;
    /* glass = f + (1 - f) (1 - t) b, per channel in sRGB: at most grey_max */
    double t = 1.0 - (hem_glass_grey_max() - f) / ((1.0 - f) * b);
    t = t < lo ? lo : (t > hi ? hi : t);
    const double s = solidness < 0.0 ? 0.0 : (solidness > 1.0 ? 1.0 : solidness);
    return t + (hi - t) * s;
}
