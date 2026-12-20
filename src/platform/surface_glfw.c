/*
 * WebGPU surface creation for GLFW windows, in plain C.
 * Native handle getters are declared here directly (instead of including
 * glfw3native.h) to avoid pulling platform SDK headers into the build.
 */
#include "platform/surface_glfw.h"

#include "hem/hem.h"

#include <stddef.h>

#if defined(__APPLE__)
#include <objc/message.h>
#include <objc/runtime.h>
id glfwGetCocoaWindow(GLFWwindow *window);
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
HWND glfwGetWin32Window(GLFWwindow *window);
#else
struct _XDisplay;
struct wl_display;
struct wl_surface;
struct _XDisplay *glfwGetX11Display(void);
unsigned long glfwGetX11Window(GLFWwindow *window);
struct wl_display *glfwGetWaylandDisplay(void);
struct wl_surface *glfwGetWaylandWindow(GLFWwindow *window);
#endif

#if defined(__APPLE__)
/* The layer shows one drawable pixel per 1/contentsScale point. With kCAGravityTopLeft nothing
 * rescales a frame to fit, so contentsScale must equal the window's backingScaleFactor (2 on a
 * Retina display) or every frame shows magnified and cropped at the top left. */
static void sync_layer_scale(id ns_window, id layer) {
    typedef double (*MsgSendRetDouble)(id, SEL);
    typedef void (*MsgSendDouble)(id, SEL, double);
    if (!ns_window || !layer) {
        return;
    }
    const double want =
        ((MsgSendRetDouble)objc_msgSend)(ns_window, sel_registerName("backingScaleFactor"));
    const double have = ((MsgSendRetDouble)objc_msgSend)(layer, sel_registerName("contentsScale"));
    if (want > 0.0 && (want - have > 1e-3 || have - want > 1e-3)) {
        ((MsgSendDouble)objc_msgSend)(layer, sel_registerName("setContentsScale:"), want);
    }
}
#endif

WGPUSurface hem_glfw_create_surface(WGPUInstance instance, GLFWwindow *window) {
    WGPUSurfaceDescriptor desc = WGPU_SURFACE_DESCRIPTOR_INIT;
    desc.label = (WGPUStringView){"hem-surface", WGPU_STRLEN};

#if defined(__APPLE__)
    typedef id (*MsgSendId)(id, SEL);
    typedef void (*MsgSendBool)(id, SEL, BOOL);
    typedef void (*MsgSendObj)(id, SEL, id);
    typedef id (*MsgSendStr)(id, SEL, const char *);
    typedef void (*MsgSendLong)(id, SEL, long);

    id ns_window = glfwGetCocoaWindow(window);
    if (!ns_window) {
        HEM_FAIL("surface: no Cocoa window");
        return NULL;
    }
    id view = ((MsgSendId)objc_msgSend)(ns_window, sel_registerName("contentView"));
    id layer =
        ((MsgSendId)objc_msgSend)((id)objc_getClass("CAMetalLayer"), sel_registerName("layer"));
    if (!view || !layer) {
        HEM_FAIL("surface: could not create CAMetalLayer");
        return NULL;
    }
    ((MsgSendBool)objc_msgSend)(view, sel_registerName("setWantsLayer:"), YES);
    ((MsgSendObj)objc_msgSend)(view, sel_registerName("setLayer:"), layer);
    /* A resized window never stretches its last frame: the layer keeps it at its pixel size at
     * the top left (kCAGravityTopLeft) until the next frame arrives, and the view asks to be
     * drawn again during a live resize (NSViewLayerContentsRedrawDuringViewResize = 2), which
     * reaches the app as GLFW's refresh callback. */
    id gravity = ((MsgSendStr)objc_msgSend)((id)objc_getClass("NSString"),
                                            sel_registerName("stringWithUTF8String:"), "topLeft");
    ((MsgSendObj)objc_msgSend)(layer, sel_registerName("setContentsGravity:"), gravity);
    ((MsgSendBool)objc_msgSend)(layer, sel_registerName("setNeedsDisplayOnBoundsChange:"), NO);
    ((MsgSendLong)objc_msgSend)(view, sel_registerName("setLayerContentsRedrawPolicy:"), 2L);
    sync_layer_scale(ns_window, layer);

    WGPUSurfaceSourceMetalLayer src = WGPU_SURFACE_SOURCE_METAL_LAYER_INIT;
    src.layer = (void *)layer;
    desc.nextInChain = &src.chain;
    return wgpuInstanceCreateSurface(instance, &desc);

#elif defined(_WIN32)
    WGPUSurfaceSourceWindowsHWND src = WGPU_SURFACE_SOURCE_WINDOWS_HWND_INIT;
    src.hinstance = (void *)GetModuleHandleW(NULL);
    src.hwnd = (void *)glfwGetWin32Window(window);
    desc.nextInChain = &src.chain;
    return wgpuInstanceCreateSurface(instance, &desc);

#else
    int platform = glfwGetPlatform();
    if (platform == GLFW_PLATFORM_WAYLAND) {
        WGPUSurfaceSourceWaylandSurface src = WGPU_SURFACE_SOURCE_WAYLAND_SURFACE_INIT;
        src.display = (void *)glfwGetWaylandDisplay();
        src.surface = (void *)glfwGetWaylandWindow(window);
        desc.nextInChain = &src.chain;
        return wgpuInstanceCreateSurface(instance, &desc);
    }
    if (platform == GLFW_PLATFORM_X11) {
        WGPUSurfaceSourceXlibWindow src = WGPU_SURFACE_SOURCE_XLIB_WINDOW_INIT;
        src.display = (void *)glfwGetX11Display();
        src.window = (uint64_t)glfwGetX11Window(window);
        desc.nextInChain = &src.chain;
        return wgpuInstanceCreateSurface(instance, &desc);
    }
    HEM_FAIL("surface: unsupported GLFW platform %d", platform);
    return NULL;
#endif
}

#if defined(__APPLE__)
/* The CAMetalLayer hem_glfw_create_surface put on the window's content view, or NULL. */
static id metal_layer(GLFWwindow *window) {
    typedef id (*MsgSendId)(id, SEL);
    typedef BOOL (*MsgSendIsKind)(id, SEL, Class);
    id ns_window = window ? glfwGetCocoaWindow(window) : NULL;
    id view =
        ns_window ? ((MsgSendId)objc_msgSend)(ns_window, sel_registerName("contentView")) : NULL;
    id layer = view ? ((MsgSendId)objc_msgSend)(view, sel_registerName("layer")) : NULL;
    Class metal = objc_getClass("CAMetalLayer");
    if (!layer || !metal ||
        !((MsgSendIsKind)objc_msgSend)(layer, sel_registerName("isKindOfClass:"), metal)) {
        return NULL;
    }
    return layer;
}
#endif

int hem_glfw_toggle_native_fullscreen(GLFWwindow *window) {
#if defined(__APPLE__)
    typedef unsigned long (*MsgSendRetUL)(id, SEL);
    typedef void (*MsgSendUL)(id, SEL, unsigned long);
    typedef void (*MsgSendObj)(id, SEL, id);
    id ns_window = window ? glfwGetCocoaWindow(window) : NULL;
    if (!ns_window) {
        return 0;
    }
    /* NSWindowCollectionBehaviorFullScreenPrimary: the window may take a Space of its own */
    const unsigned long primary = 1ul << 7;
    const unsigned long cb =
        ((MsgSendRetUL)objc_msgSend)(ns_window, sel_registerName("collectionBehavior"));
    if (!(cb & primary)) {
        ((MsgSendUL)objc_msgSend)(ns_window, sel_registerName("setCollectionBehavior:"),
                                  cb | primary);
    }
    ((MsgSendObj)objc_msgSend)(ns_window, sel_registerName("toggleFullScreen:"), (id)NULL);
    return 1;
#else
    (void)window;
    return 0;
#endif
}

int hem_glfw_native_fullscreen(GLFWwindow *window) {
#if defined(__APPLE__)
    typedef unsigned long (*MsgSendRetUL)(id, SEL);
    id ns_window = window ? glfwGetCocoaWindow(window) : NULL;
    if (!ns_window) {
        return 0;
    }
    /* NSWindowStyleMaskFullScreen */
    return (((MsgSendRetUL)objc_msgSend)(ns_window, sel_registerName("styleMask")) & (1ul << 14)) !=
                   0
               ? 1
               : 0;
#else
    (void)window;
    return -1;
#endif
}

int hem_glfw_in_live_resize(GLFWwindow *window) {
#if defined(__APPLE__)
    typedef BOOL (*MsgSendRetBool)(id, SEL);
    id ns_window = window ? glfwGetCocoaWindow(window) : NULL;
    return ns_window && ((MsgSendRetBool)objc_msgSend)(ns_window, sel_registerName("inLiveResize"))
               ? 1
               : 0;
#else
    (void)window;
    return 0;
#endif
}

void hem_glfw_surface_transaction(GLFWwindow *window, int on, unsigned bg_rgb) {
#if defined(__APPLE__)
    typedef void (*MsgSendBool)(id, SEL, BOOL);
    typedef void (*MsgSendPtr)(id, SEL, void *);
    typedef void *(*MsgSendRetPtr)(id, SEL);
    typedef id (*MsgSendRgba)(id, SEL, double, double, double, double);
    id layer = metal_layer(window);
    if (!layer) {
        return;
    }
    /* wgpu reads presentsWithTransaction when it takes the next drawable: from then on each
     * frame waits until it is scheduled and presents inside the current transaction */
    ((MsgSendBool)objc_msgSend)(layer, sel_registerName("setPresentsWithTransaction:"),
                                on ? YES : NO);
    if (on) {
        id color = ((MsgSendRgba)objc_msgSend)(
            (id)objc_getClass("NSColor"), sel_registerName("colorWithSRGBRed:green:blue:alpha:"),
            (double)((bg_rgb >> 16) & 0xFFu) / 255.0, (double)((bg_rgb >> 8) & 0xFFu) / 255.0,
            (double)(bg_rgb & 0xFFu) / 255.0, 1.0);
        void *cg = color ? ((MsgSendRetPtr)objc_msgSend)(color, sel_registerName("CGColor")) : NULL;
        if (cg) {
            ((MsgSendPtr)objc_msgSend)(layer, sel_registerName("setBackgroundColor:"), cg);
        }
    }
#else
    (void)window;
    (void)on;
    (void)bg_rgb;
#endif
}

void hem_glfw_surface_sync_scale(GLFWwindow *window) {
#if defined(__APPLE__)
    sync_layer_scale(window ? glfwGetCocoaWindow(window) : NULL, metal_layer(window));
#else
    (void)window;
#endif
}

int hem_glfw_surface_scales(GLFWwindow *window, double *backing_scale, double *contents_scale) {
    *backing_scale = *contents_scale = 0.0;
#if defined(__APPLE__)
    typedef double (*MsgSendRetDouble)(id, SEL);
    id ns_window = window ? glfwGetCocoaWindow(window) : NULL;
    id layer = metal_layer(window);
    if (!ns_window || !layer) {
        return -1;
    }
    *backing_scale =
        ((MsgSendRetDouble)objc_msgSend)(ns_window, sel_registerName("backingScaleFactor"));
    *contents_scale = ((MsgSendRetDouble)objc_msgSend)(layer, sel_registerName("contentsScale"));
    return 0;
#else
    (void)window;
    return -1;
#endif
}
