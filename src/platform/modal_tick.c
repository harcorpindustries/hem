#include "platform/modal_tick.h"

#include <stddef.h>

#if defined(__APPLE__) || defined(_WIN32)
static HemModalTickFn g_fn;
static void *g_user;
#endif

#if defined(__APPLE__)

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CGGeometry.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

static CFRunLoopTimerRef g_timer;

static void on_timer(CFRunLoopTimerRef t, void *info) {
    (void)t;
    (void)info;
    if (g_fn) {
        g_fn(g_user);
    }
}

int hem_modal_tick_start(GLFWwindow *window, double interval_s, HemModalTickFn fn, void *user) {
    (void)window;
    hem_modal_tick_stop();
    g_fn = fn;
    g_user = user;
    /* the common modes: the default one and the menu-tracking and resize modes too */
    g_timer = CFRunLoopTimerCreate(kCFAllocatorDefault, CFAbsoluteTimeGetCurrent() + interval_s,
                                   interval_s, 0, 0, on_timer, NULL);
    if (!g_timer) {
        return -1;
    }
    CFRunLoopAddTimer(CFRunLoopGetMain(), g_timer, kCFRunLoopCommonModes);
    return 0;
}

void hem_modal_tick_stop(void) {
    if (g_timer) {
        CFRunLoopTimerInvalidate(g_timer);
        CFRelease(g_timer);
        g_timer = NULL;
    }
    g_fn = NULL;
    g_user = NULL;
}

typedef id (*MsgId)(id, SEL);
typedef id (*MsgIdInt)(id, SEL, long);
typedef long (*MsgInt)(id, SEL);
typedef void (*MsgPerform)(id, SEL, SEL, id, double, id);
typedef signed char (*MsgPopUp)(id, SEL, id, CGPoint, id);

int hem_modal_tick_track_menu(const char *title, double seconds) {
    SEL sel_shared = sel_registerName("sharedApplication");
    id app = ((MsgId)objc_msgSend)((id)objc_getClass("NSApplication"), sel_shared);
    id bar = app ? ((MsgId)objc_msgSend)(app, sel_registerName("mainMenu")) : NULL;
    if (!bar) {
        return -1;
    }
    const long n = ((MsgInt)objc_msgSend)(bar, sel_registerName("numberOfItems"));
    id menu = NULL;
    for (long i = 0; i < n && !menu; ++i) {
        id item = ((MsgIdInt)objc_msgSend)(bar, sel_registerName("itemAtIndex:"), i);
        id t = ((MsgId)objc_msgSend)(item, sel_registerName("title"));
        const char *s =
            t ? ((const char *(*)(id, SEL))objc_msgSend)(t, sel_registerName("UTF8String")) : NULL;
        if (s && title && strcmp(s, title) == 0) {
            menu = ((MsgId)objc_msgSend)(item, sel_registerName("submenu"));
        }
    }
    if (!menu) {
        return -1;
    }
    /* cancelTracking after `seconds`, in the tracking mode the menu runs in */
    id modes = ((MsgId)objc_msgSend)((id)objc_getClass("NSMutableArray"), sel_registerName("new"));
    id mode = ((id(*)(id, SEL, const char *))objc_msgSend)(
        (id)objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"),
        "NSEventTrackingRunLoopMode");
    ((void (*)(id, SEL, id))objc_msgSend)(modes, sel_registerName("addObject:"), mode);
    ((MsgPerform)objc_msgSend)(menu,
                               sel_registerName("performSelector:withObject:afterDelay:inModes:"),
                               sel_registerName("cancelTracking"), NULL, seconds, modes);
    /* the menu opens and tracks here until it is cancelled: the app's loop is stuck in it */
    ((MsgPopUp)objc_msgSend)(menu, sel_registerName("popUpMenuPositioningItem:atLocation:inView:"),
                             NULL, CGPointMake(200.0, 200.0), NULL);
    return 0;
}

#elif defined(_WIN32)

#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#include <windows.h>
#include <string.h>

static HWND g_hwnd;
static UINT_PTR g_id;

/* Whether the system runs a loop of its own on this thread: a menu open, a window moved or
 * resized, or a dialog the window owns (the open and save panels). Outside these the frame
 * loop dispatches WM_TIMER itself from glfwPollEvents, and a tick there could keep it from
 * returning: with frames slower than the timer, a new WM_TIMER is always due. */
static int system_loop_running(void) {
    GUITHREADINFO gti;
    memset(&gti, 0, sizeof gti);
    gti.cbSize = sizeof gti;
    if (GetGUIThreadInfo(GetCurrentThreadId(), &gti) &&
        (gti.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE | GUI_INMOVESIZE))) {
        return 1;
    }
    const HWND active = GetActiveWindow();
    return active && active != g_hwnd && GetWindow(active, GW_OWNER) == g_hwnd;
}

static VOID CALLBACK on_timer(HWND hwnd, UINT msg, UINT_PTR id, DWORD time) {
    (void)hwnd;
    (void)msg;
    (void)id;
    (void)time;
    if (g_fn && system_loop_running()) {
        g_fn(g_user);
    }
}

int hem_modal_tick_start(GLFWwindow *window, double interval_s, HemModalTickFn fn, void *user) {
    hem_modal_tick_stop();
    g_hwnd = window ? glfwGetWin32Window(window) : NULL;
    if (!g_hwnd) {
        return -1;
    }
    g_fn = fn;
    g_user = user;
    /* a window timer: the system's menu and size loops dispatch its WM_TIMER to on_timer */
    const UINT ms = (UINT)(interval_s * 1000.0 + 0.5);
    g_id = SetTimer(g_hwnd, 0x48454D, ms > 0 ? ms : 1, on_timer);
    return g_id ? 0 : -1;
}

void hem_modal_tick_stop(void) {
    if (g_hwnd && g_id) {
        KillTimer(g_hwnd, g_id);
    }
    g_hwnd = NULL;
    g_id = 0;
    g_fn = NULL;
    g_user = NULL;
}

int hem_modal_tick_track_menu(const char *title, double seconds) {
    (void)title;
    (void)seconds;
    return -1;
}

#else

int hem_modal_tick_start(GLFWwindow *window, double interval_s, HemModalTickFn fn, void *user) {
    (void)window;
    (void)interval_s;
    (void)fn;
    (void)user;
    return -1; /* GLFW runs no modal loops here: the frame loop never stops */
}

void hem_modal_tick_stop(void) {}

int hem_modal_tick_track_menu(const char *title, double seconds) {
    (void)title;
    (void)seconds;
    return -1;
}

#endif
