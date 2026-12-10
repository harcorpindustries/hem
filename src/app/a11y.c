#include "app/a11y.h"

#include <math.h>

static double channel(unsigned v) {
    const double c = (double)v / 255.0;
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double luminance(unsigned hex) {
    return 0.2126 * channel((hex >> 16) & 0xFFu) + 0.7152 * channel((hex >> 8) & 0xFFu) +
           0.0722 * channel(hex & 0xFFu);
}

double hem_a11y_contrast(unsigned a, unsigned b) {
    const double la = luminance(a), lb = luminance(b);
    const double hi = la > lb ? la : lb, lo = la > lb ? lb : la;
    return (hi + 0.05) / (lo + 0.05);
}

static int undersized(HemA11yRect r, float min) {
    return r.w < min - 0.01f || r.h < min - 0.01f;
}

/* Does a circle of radius `rad` at (cx, cy) meet rectangle `r`? */
static int circle_meets(float cx, float cy, float rad, HemA11yRect r) {
    const float nx = cx < r.x ? r.x : (cx > r.x + r.w ? r.x + r.w : cx);
    const float ny = cy < r.y ? r.y : (cy > r.y + r.h ? r.y + r.h : cy);
    const float dx = cx - nx, dy = cy - ny;
    return dx * dx + dy * dy < rad * rad;
}

int hem_a11y_target_ok(const HemA11yRect *t, int n, int i, float min) {
    const HemA11yRect r = t[i];
    if (!undersized(r, min)) {
        return 1;
    }
    /* the spacing exception: a min-diameter circle centred on the target's box */
    const float rad = min * 0.5f;
    const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
    for (int j = 0; j < n; ++j) {
        if (j == i || t[j].w <= 0.0f || t[j].h <= 0.0f) {
            continue;
        }
        if (circle_meets(cx, cy, rad, t[j])) {
            return 0;
        }
        if (undersized(t[j], min)) {
            const float dx = cx - (t[j].x + t[j].w * 0.5f), dy = cy - (t[j].y + t[j].h * 0.5f);
            if (dx * dx + dy * dy < min * min) {
                return 0;
            }
        }
    }
    return 1;
}

static int inside(float x, float y, HemA11yRect r) {
    return x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h;
}

int hem_a11y_hidden(HemA11yRect r, const HemA11yRect *over, int n) {
    if (r.w <= 0.0f || r.h <= 0.0f) {
        return 1;
    }
    /* sample the rectangle: hidden when no sample is left uncovered */
    enum { K = 8 };
    for (int a = 0; a < K; ++a) {
        for (int b = 0; b < K; ++b) {
            const float x = r.x + r.w * ((float)a + 0.5f) / (float)K;
            const float y = r.y + r.h * ((float)b + 0.5f) / (float)K;
            int covered = 0;
            for (int k = 0; k < n && !covered; ++k) {
                covered = inside(x, y, over[k]);
            }
            if (!covered) {
                return 0;
            }
        }
    }
    return 1;
}

int hem_a11y_order_ok(HemA11yRect a, HemA11yRect b, float slack) {
    const int same_column = a.x < b.x + b.w && b.x < a.x + a.w;
    return !same_column || b.y >= a.y - slack;
}

int hem_a11y_collide(HemA11yRect a, HemA11yRect b) {
    const float x0 = fmaxf(a.x, b.x), x1 = fminf(a.x + a.w, b.x + b.w);
    const float y0 = fmaxf(a.y, b.y), y1 = fminf(a.y + a.h, b.y + b.h);
    if (x1 - x0 <= 1.0f || y1 - y0 <= 1.0f) {
        return 0;
    }
    const int a_in_b =
        a.x >= b.x && a.y >= b.y && a.x + a.w <= b.x + b.w && a.y + a.h <= b.y + b.h;
    const int b_in_a =
        b.x >= a.x && b.y >= a.y && b.x + b.w <= a.x + a.w && b.y + b.h <= a.y + a.h;
    return !a_in_b && !b_in_a;
}
