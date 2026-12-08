#include "io/scroll_input.h"

#include <math.h>

void hem_scroll_classifier_init(HemScrollClassifier *c) {
    c->last_t = -1.0;
    c->device = HEM_SCROLL_WHEEL;
}

static int fractional(double v) {
    return fabs(v - floor(v + 0.5)) > 1e-3;
}

HemScrollDevice hem_scroll_classify(HemScrollClassifier *c, double t, double dx, double dy,
                                    int precise) {
    const int in_gesture =
        c->last_t >= 0.0 && t - c->last_t >= 0.0 && t - c->last_t < HEM_SCROLL_GESTURE_GAP;
    HemScrollDevice d;
    if (precise >= 0) {
        d = precise ? HEM_SCROLL_TRACKPAD : HEM_SCROLL_WHEEL;
    } else if (fractional(dx) || fractional(dy) || dx != 0.0) {
        d = HEM_SCROLL_TRACKPAD; /* fractional or sideways: not a notched wheel */
    } else if (in_gesture && c->device == HEM_SCROLL_TRACKPAD) {
        d = HEM_SCROLL_TRACKPAD; /* a whole step in the middle of a trackpad gesture */
    } else {
        d = HEM_SCROLL_WHEEL;
    }
    c->last_t = t;
    c->device = d;
    return d;
}

static double clamp(double x, double lo, double hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

double hem_scroll_zoom_factor(double units, int momentum) {
    if (momentum || !isfinite(units)) {
        return 1.0;
    }
    return clamp(pow(1.15, units), 0.5, 2.0);
}

double hem_pinch_zoom_factor(double magnification) {
    if (!isfinite(magnification)) {
        return 1.0;
    }
    return clamp(exp(magnification), 0.5, 2.0);
}

double hem_zoom_about(float *zoom, float *pan_x, float *pan_y, double factor, double cx, double cy,
                      double zmin, double zmax) {
    const double z0 = *zoom > 0.0f ? (double)*zoom : 1.0;
    const double z1 = clamp(z0 * (isfinite(factor) && factor > 0.0 ? factor : 1.0), zmin, zmax);
    const double f = z1 / z0;
    /* the point under the cursor sits at pan + p * z from the centre; keep it there */
    const double px = cx - (double)*pan_x, py = cy - (double)*pan_y;
    *pan_x = (float)((double)*pan_x - px * (f - 1.0));
    *pan_y = (float)((double)*pan_y - py * (f - 1.0));
    *zoom = (float)z1;
    return f;
}

double hem_scroll_pixels(double units, double px_per_unit, double scale) {
    if (!isfinite(units)) {
        return 0.0;
    }
    return units * px_per_unit * (scale > 0.0 ? scale : 1.0);
}

int hem_scroll_scrub_frames(double px, double bar_w, int count, double *carry) {
    if (count < 2 || !(bar_w > 0.0) || !isfinite(px)) {
        *carry = 0.0;
        return 0;
    }
    /* the whole recording across the bar, but never less than 6 px per frame */
    double per = bar_w / (double)(count - 1);
    per = per < 6.0 ? 6.0 : per;
    const double total = *carry + px / per;
    const double whole = total < 0.0 ? ceil(total) : floor(total);
    *carry = total - whole;
    return (int)whole;
}
