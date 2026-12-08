/*
 * Scroll and gesture arithmetic for the app's navigation, kept free of any window system so
 * it can be tested: telling a mouse wheel from a trackpad, turning scroll amounts into
 * pixels, and zooming about a point.
 *
 * A mouse wheel moves in whole notches (GLFW reports +-1 per notch, vertical only). Trackpads,
 * smooth-scrolling mice and precision touchpads report fractional amounts, often with a
 * sideways part, many times a second. macOS says which one an event came from; elsewhere the
 * amounts decide, and a gesture that started on a trackpad stays one until it pauses.
 */
#ifndef HEM_IO_SCROLL_INPUT_H
#define HEM_IO_SCROLL_INPUT_H

typedef enum HemScrollDevice { HEM_SCROLL_WHEEL = 0, HEM_SCROLL_TRACKPAD = 1 } HemScrollDevice;

typedef struct HemScrollClassifier {
    double last_t;          /* time of the previous event (s), negative before the first */
    HemScrollDevice device; /* what the previous event was */
} HemScrollClassifier;

/** Seconds without scroll events after which a trackpad gesture counts as over. */
#define HEM_SCROLL_GESTURE_GAP 0.25

void hem_scroll_classifier_init(HemScrollClassifier *c);

/** Which device a scroll event of (dx, dy) at time t (s) came from. `precise` is what the
 *  system says (1: trackpad or other precise device, 0: notched wheel) or -1 when unknown. */
HemScrollDevice hem_scroll_classify(HemScrollClassifier *c, double t, double dx, double dy,
                                    int precise);

/** Zoom factor for a scroll of `units` (positive: zoom in). Wheels and trackpads use the same
 *  curve, 1.15 per unit, so a trackpad zooms in proportion to how far the fingers moved;
 *  one event never zooms by more than 2x either way. Momentum (the glide after the fingers
 *  lift) does not zoom: it would overshoot. */
double hem_scroll_zoom_factor(double units, int momentum);

/** Zoom factor for a pinch whose magnification changed by `magnification` (macOS reports
 *  about +-0.01 per event): exp(m), so pinching out and back in returns to the start; at most
 *  2x per event. */
double hem_pinch_zoom_factor(double magnification);

/** Zoom by `factor` about a point (cx, cy) given relative to the view's centre, keeping that
 *  point still: updates *zoom (clamped to [zmin, zmax]) and the pan offsets. Returns the
 *  factor actually applied after clamping. */
double hem_zoom_about(float *zoom, float *pan_x, float *pan_y, double factor, double cx, double cy,
                      double zmin, double zmax);

/** Pixels a trackpad scroll of `units` moves content, for a system that reports
 *  `px_per_unit` points per unit and a framebuffer `scale` pixels per point. */
double hem_scroll_pixels(double units, double px_per_unit, double scale);

/** How many recording frames a timeline scrub of `px` pixels moves, for a bar `bar_w` px
 *  wide holding `count` frames; *carry keeps the part of a frame not yet moved. */
int hem_scroll_scrub_frames(double px, double bar_w, int count, double *carry);

#endif
