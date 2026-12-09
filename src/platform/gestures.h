/*
 * Trackpad gestures GLFW does not report.
 *
 * macOS: pinch (magnify), two-finger rotate and smart zoom (two-finger double tap) arrive as
 * NSEvents that GLFW's content view ignores; the view's class is given handlers for them
 * through the Objective-C runtime. Its scroll handler is wrapped to note whether each scroll
 * came from a precise device (trackpad, Magic Mouse) and whether it is momentum (the glide
 * after the fingers lift), then GLFW's own handler runs as before.
 *
 * Windows: precision touchpads send a pinch as Ctrl + wheel, with the Ctrl key reported
 * down for the duration; hem_gestures_zoom_modifier sees it.
 *
 * Elsewhere (X11, Wayland) nothing is installed: pinch is not available through GLFW 3.4, and
 * Ctrl + scroll zooms instead.
 */
#ifndef HEM_PLATFORM_GESTURES_H
#define HEM_PLATFORM_GESTURES_H

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

typedef struct HemGestureHandlers {
    void (*magnify)(void *user, double magnification); /* pinch: change in scale, ~+-0.01 */
    void (*rotate)(void *user, double degrees);        /* two-finger rotation, counter-clockwise */
    void (*smart_zoom)(void *user);                    /* two-finger double tap */
    void *user;
} HemGestureHandlers;

/** What the system said about the most recent scroll event. */
typedef struct HemScrollInfo {
    int precise;  /* 1: trackpad or other precise device, 0: notched wheel, -1: unknown */
    int momentum; /* 1: momentum (inertial) phase */
} HemScrollInfo;

/** Install the handlers for `window` (up to 8 windows, each with its own handlers). Returns 1
 *  when the system delivers pinch gestures to them, 0 when it cannot (then Ctrl + scroll
 *  zooms). */
int hem_gestures_install(GLFWwindow *window, const HemGestureHandlers *h);
/** Forget `window`'s handlers (before destroying it). */
void hem_gestures_remove(GLFWwindow *window);

/** Details of the scroll event GLFW is reporting right now (call from the scroll callback). */
HemScrollInfo hem_gestures_scroll_info(void);

/** Ctrl (or Cmd on macOS) is held, including the Ctrl a Windows touchpad reports while
 *  pinching. */
int hem_gestures_zoom_modifier(GLFWwindow *window);

#endif
