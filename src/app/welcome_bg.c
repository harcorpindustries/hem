#include "app/welcome_bg.h"

#include "app/theme.h"

#include <math.h>

/* Every number here is the same in shaders/backdrop.wgsl (welcome()). Positions and sizes
 * are fractions of the area; the ripples' spacing is in logical px. */

static void hex_rgb(unsigned hex, float a, float out[4]) {
    out[0] = (float)((hex >> 16) & 0xFFu) / 255.0f;
    out[1] = (float)((hex >> 8) & 0xFFu) / 255.0f;
    out[2] = (float)(hex & 0xFFu) / 255.0f;
    out[3] = a;
}

void hem_welcome_palette(float out[HEM_WELCOME_PALETTE][4]) {
    hex_rgb(HEM_COL_WELCOME_TOP, 1.0f, out[0]);
    hex_rgb(HEM_COL_WELCOME_BASE, 1.0f, out[1]);
    hex_rgb(HEM_COL_WELCOME_WARM, HEM_A_WELCOME_WARM, out[2]);
    hex_rgb(HEM_COL_WELCOME_WARM_EDGE, HEM_A_WELCOME_WARM_EDGE, out[3]);
    hex_rgb(HEM_COL_WELCOME_COOL, HEM_A_WELCOME_COOL, out[4]);
    hex_rgb(HEM_COL_WELCOME_COOL_EDGE, HEM_A_WELCOME_COOL_EDGE, out[5]);
    hex_rgb(HEM_COL_WELCOME_DEEP, HEM_A_WELCOME_DEEP, out[6]);
    hex_rgb(HEM_COL_WELCOME_RING, HEM_A_WELCOME_RING, out[7]);
}

static float clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static void blend(float col[3], const float c[4], float a) {
    for (int k = 0; k < 3; ++k) {
        col[k] += (c[k] - col[k]) * a;
    }
}

/* 0 at the start of a cycle, 1 halfway, back to 0: a smooth ease in and out */
static float ease(double t, double period) {
    const double pi = 3.14159265358979323846;
    return (float)(0.5 - 0.5 * cos(2.0 * pi * fmod(t, period) / period));
}

/* a light: its centre and radii (fractions of the area), moved by `off` and grown by `grow`;
 * its colour from the centre to 60 % of the radius, then its edge colour fading out */
static void light(float col[3], float u, float v, float cx, float cy, float rx, float ry,
                  float grow, const float in[4], const float edge[4], int fade_only) {
    const float dx = (u - cx) / (rx * grow), dy = (v - cy) / (ry * grow);
    const float q = sqrtf(dx * dx + dy * dy);
    if (q >= 1.0f) {
        return;
    }
    if (fade_only) { /* one colour fading from the centre to the rim */
        blend(col, in, in[3] * (1.0f - q));
        return;
    }
    float c[4];
    float a;
    if (q < 0.6f) {
        const float k = q / 0.6f;
        for (int i = 0; i < 3; ++i) {
            c[i] = in[i] + (edge[i] - in[i]) * k;
        }
        a = in[3] + (edge[3] - in[3]) * k;
    } else {
        for (int i = 0; i < 3; ++i) {
            c[i] = edge[i];
        }
        a = edge[3] * (1.0f - (q - 0.6f) / 0.4f);
    }
    c[3] = 1.0f;
    blend(col, c, a);
}

/* a ripple: rings HEM_UI_WELCOME_RING_GAP apart and _W wide inside a circle of _R, growing from
 * 0.55 to 1.5 times and fading out over its cycle */
static void ripple(float col[3], float x, float y, float cx, float cy, float scale, double t,
                   double delay, float alpha, const float c[4]) {
    const float ph = (float)(fmod(t + delay, HEM_WELCOME_RING_S) / HEM_WELCOME_RING_S);
    const float k = 0.55f + 0.95f * ph, op = 0.5f * (1.0f - ph);
    const float rho = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) / (k * scale);
    if (rho >= HEM_UI_WELCOME_RING_R) {
        return;
    }
    const float m = fmodf(rho, HEM_UI_WELCOME_RING_GAP);
    /* the ring's coverage, antialiased over about a device pixel */
    const float aa = 1.0f / (k * scale);
    const float cov =
        clamp01((HEM_UI_WELCOME_RING_W - m) / aa + 0.5f) * clamp01((m + aa * 0.5f) / aa);
    blend(col, c, alpha * op * cov);
}

void hem_welcome_color(float x, float y, float w, float h, float scale, double t, float rgb[3]) {
    float pal[HEM_WELCOME_PALETTE][4];
    hem_welcome_palette(pal);
    w = w > 1.0f ? w : 1.0f;
    h = h > 1.0f ? h : 1.0f;
    const float u = x / w, v = y / h;
    /* the sky: an ellipse 120 % x 90 % around the top centre, top colour to base at 70 % */
    {
        const float dx = (u - 0.5f) / 1.2f, dy = v / 0.9f;
        const float k = clamp01(sqrtf(dx * dx + dy * dy) / 0.7f);
        for (int i = 0; i < 3; ++i) {
            rgb[i] = pal[0][i] + (pal[1][i] - pal[0][i]) * k;
        }
    }
    const float e1 = ease(t, HEM_WELCOME_WARM_S), e2 = ease(t, HEM_WELCOME_COOL_S),
                e3 = ease(t, HEM_WELCOME_DEEP_S);
    light(rgb, u, v, 0.30f + 0.070f * e1, 0.325f + 0.051f * e1, 0.35f, 0.425f, 1.0f + 0.12f * e1,
          pal[2], pal[3], 0);
    light(rgb, u, v, 0.75f - 0.084f * e2, 0.60f - 0.045f * e2, 0.35f, 0.45f, 1.08f - 0.12f * e2,
          pal[4], pal[5], 0);
    light(rgb, u, v, 0.55f + 0.048f * e3, 0.95f - 0.070f * e3, 0.30f, 0.35f, 1.0f, pal[6], pal[6],
          1);
    ripple(rgb, x, y, 0.40f * w, 0.38f * h, scale, t, 0.0, pal[7][3], pal[7]);
    ripple(rgb, x, y, 0.72f * w, 0.68f * h, scale, t, 0.5 * HEM_WELCOME_RING_S, 0.8f * pal[7][3],
           pal[7]);
    for (int i = 0; i < 3; ++i) {
        rgb[i] = clamp01(rgb[i]);
    }
}

int hem_welcome_moving(int open, int main_window, int focused, int glass_solid, int reduce_motion,
                       int motion_pref) {
    return open && main_window && focused && !glass_solid && !reduce_motion && motion_pref;
}
