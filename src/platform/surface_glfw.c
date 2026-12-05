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

WGPUSurface hem_glfw_create_surface(WGPUInstance instance, GLFWwindow *window) {
    WGPUSurfaceDescriptor desc = WGPU_SURFACE_DESCRIPTOR_INIT;
    desc.label = (WGPUStringView){"hem-surface", WGPU_STRLEN};

#if defined(__APPLE__)
    typedef id (*MsgSendId)(id, SEL);
    typedef void (*MsgSendBool)(id, SEL, BOOL);
    typedef void (*MsgSendObj)(id, SEL, id);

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
