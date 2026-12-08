#include "platform/gestures.h"

#include <stddef.h>

#if defined(__APPLE__)

#include <objc/message.h>
#include <objc/runtime.h>
id glfwGetCocoaWindow(GLFWwindow *window);

static HemGestureHandlers g_handlers;
static int g_installed;
static HemScrollInfo g_scroll = {-1, 0};
static IMP g_scroll_original; /* GLFW's scrollWheel: */

typedef id (*MsgId)(id, SEL);
typedef double (*MsgDouble)(id, SEL);
typedef float (*MsgFloat)(id, SEL);
typedef BOOL (*MsgBool)(id, SEL);
typedef unsigned long (*MsgUInt)(id, SEL);
typedef void (*EventHandler)(id, SEL, id);

static void on_magnify(id self, SEL cmd, id event) {
    (void)self;
    (void)cmd;
    if (g_handlers.magnify && event) {
        const double m = ((MsgDouble)objc_msgSend)(event, sel_registerName("magnification"));
        g_handlers.magnify(g_handlers.user, m);
    }
}

static void on_rotate(id self, SEL cmd, id event) {
    (void)self;
    (void)cmd;
    if (g_handlers.rotate && event) {
        const float deg = ((MsgFloat)objc_msgSend)(event, sel_registerName("rotation"));
        g_handlers.rotate(g_handlers.user, (double)deg);
    }
}

static void on_smart_magnify(id self, SEL cmd, id event) {
    (void)self;
    (void)cmd;
    (void)event;
    if (g_handlers.smart_zoom) {
        g_handlers.smart_zoom(g_handlers.user);
    }
}

/* Note where the scroll came from, then let GLFW report it (its callback runs inside). */
static void on_scroll_wheel(id self, SEL cmd, id event) {
    if (event) {
        const BOOL precise =
            ((MsgBool)objc_msgSend)(event, sel_registerName("hasPreciseScrollingDeltas"));
        const unsigned long momentum =
            ((MsgUInt)objc_msgSend)(event, sel_registerName("momentumPhase"));
        g_scroll.precise = precise ? 1 : 0;
        g_scroll.momentum = momentum != 0;
    }
    if (g_scroll_original) {
        ((EventHandler)g_scroll_original)(self, cmd, event);
    }
    g_scroll.precise = -1;
    g_scroll.momentum = 0;
}

int hem_gestures_install(GLFWwindow *window, const HemGestureHandlers *h) {
    if (h) {
        g_handlers = *h;
    }
    if (g_installed) {
        return 1;
    }
    id ns_window = window ? glfwGetCocoaWindow(window) : NULL;
    id view = ns_window ? ((MsgId)objc_msgSend)(ns_window, sel_registerName("contentView")) : NULL;
    if (!view) {
        return 0;
    }
    Class cls = object_getClass(view);
    const SEL scroll = sel_registerName("scrollWheel:");
    Method m = class_getInstanceMethod(cls, scroll);
    if (m) {
        g_scroll_original = method_getImplementation(m);
        class_replaceMethod(cls, scroll, (IMP)on_scroll_wheel, "v@:@");
    }
    class_replaceMethod(cls, sel_registerName("magnifyWithEvent:"), (IMP)on_magnify, "v@:@");
    class_replaceMethod(cls, sel_registerName("rotateWithEvent:"), (IMP)on_rotate, "v@:@");
    class_replaceMethod(cls, sel_registerName("smartMagnifyWithEvent:"), (IMP)on_smart_magnify,
                        "v@:@");
    g_installed = 1;
    return 1;
}

HemScrollInfo hem_gestures_scroll_info(void) {
    return g_scroll;
}

int hem_gestures_zoom_modifier(GLFWwindow *window) {
    return glfwGetKey(window, GLFW_KEY_LEFT_SUPER) == GLFW_PRESS ||
           glfwGetKey(window, GLFW_KEY_RIGHT_SUPER) == GLFW_PRESS ||
           glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
           glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;
}

#else /* Windows, X11, Wayland */

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

int hem_gestures_install(GLFWwindow *window, const HemGestureHandlers *h) {
    (void)window;
    (void)h;
    return 0;
}

HemScrollInfo hem_gestures_scroll_info(void) {
    const HemScrollInfo none = {-1, 0};
    return none;
}

int hem_gestures_zoom_modifier(GLFWwindow *window) {
    int down = glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
               glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;
#if defined(_WIN32)
    /* a precision touchpad's pinch: Ctrl + wheel, with Ctrl injected while it lasts */
    down = down || (GetKeyState(VK_CONTROL) & 0x8000) != 0;
#endif
    return down;
}

#endif
