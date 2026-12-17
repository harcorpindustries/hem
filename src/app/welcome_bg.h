/*
 * The welcome screen's background (DESIGN.md, "Start screen"; PLAN.md Phase 12b item 6): a
 * bright, slow light under the page's glass. Three soft lights drift on cycles of 32, 40 and
 * 36 s and two faint ripples grow on a 20 s cycle, over a dark sky. Nothing flashes (WCAG 2.2
 * 2.3.1): no pixel's luminance changes by a tenth within a third of a second. It is drawn only
 * under the welcome page's glass, so the page's text keeps 4.5:1 through the adaptive tint
 * (unit.welcome_bg).
 *
 * It moves only while the welcome screen is open on the main window, the window has the focus,
 * glass is drawn (not solid) and motion is not reduced (the system's or HEM's own setting), and
 * the user hasn't paused it (the page's Pause background button, Settings > Appearance, MCP
 * `welcome_motion`). Then frames come at HEM_WELCOME_FPS at most; otherwise it holds still
 * where it is and the app goes idle as usual.
 *
 * This file is the background's colour, computed on the CPU the same way shaders/backdrop.wgsl
 * computes it on the GPU, so the tests can check it without a GPU.
 */
#ifndef HEM_APP_WELCOME_BG_H
#define HEM_APP_WELCOME_BG_H

/* frames a second while the background is the only thing that moves: at its fastest a light
 * edge moves about 1 px a frame, and the page's glass blurs it by 28 px */
#define HEM_WELCOME_FPS 15.0

/** The cycles, in seconds (WCAG 2.2 2.3.1; the plan asks for 20 s or more). */
#define HEM_WELCOME_WARM_S 32.0
#define HEM_WELCOME_COOL_S 40.0
#define HEM_WELCOME_DEEP_S 36.0
#define HEM_WELCOME_RING_S 20.0

/** The uniform palette the shader takes: 8 colours (sRGB 0..1 and alpha), in this order:
 *  sky top, sky base, warm, warm edge, cool, cool edge, deep, ripple. */
#define HEM_WELCOME_PALETTE 8
void hem_welcome_palette(float out[HEM_WELCOME_PALETTE][4]);

/** The background's colour (sRGB, 0..1) at (x, y) px of a w x h px area at display scale
 *  `scale`, `t` seconds into its animation. */
void hem_welcome_color(float x, float y, float w, float h, float scale, double t, float rgb[3]);

/** Whether it moves this frame (see above). */
int hem_welcome_moving(int open, int main_window, int focused, int glass_solid, int reduce_motion,
                       int motion_pref);

#endif
