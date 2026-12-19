#ifndef HEM_PLATFORM_SURFACE_GLFW_H
#define HEM_PLATFORM_SURFACE_GLFW_H

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <webgpu/webgpu.h>

/** Create a WebGPU surface for a GLFW window (Cocoa/Metal, Win32, X11, Wayland). */
WGPUSurface hem_glfw_create_surface(WGPUInstance instance, GLFWwindow *window);

/** True while the user drags the window's edge (macOS: NSWindow inLiveResize). Elsewhere 0:
 *  there the frames drawn from GLFW's size and refresh callbacks are the live resize. */
int hem_glfw_in_live_resize(GLFWwindow *window);

/** macOS: the system's own full screen (the window in a Space of its own, as the green
 *  button does: NSWindow toggleFullScreen:), entered or left with its animation. The change
 *  is asynchronous: hem_glfw_native_fullscreen says when it has happened. Returns 1, or 0
 *  elsewhere (the caller uses glfwSetWindowMonitor there). */
int hem_glfw_toggle_native_fullscreen(GLFWwindow *window);
/** macOS: 1 while the window is in the system's full screen; -1 elsewhere. */
int hem_glfw_native_fullscreen(GLFWwindow *window);

/** macOS: present the window's frames inside Core Animation's transaction (CAMetalLayer
 *  presentsWithTransaction), so a frame drawn during a live resize appears together with the
 *  window's new edge, and fill area no frame has reached yet with `bg_rgb` (0xRRGGBB). Only
 *  for live resizes: it waits for the GPU to schedule each frame. Elsewhere it does nothing. */
void hem_glfw_surface_transaction(GLFWwindow *window, int on, unsigned bg_rgb);

/** macOS: keep the window's CAMetalLayer contentsScale equal to its backingScaleFactor, so a
 *  frame shows at its real size on Retina and 1x displays alike; cheap, call once per frame.
 *  Elsewhere it does nothing. */
void hem_glfw_surface_sync_scale(GLFWwindow *window);

/** macOS: the window's backingScaleFactor and its CAMetalLayer's contentsScale, as the system
 *  has them now (for --layout-out and the HiDPI checks). Returns 0, or -1 (both 0) without a
 *  Metal layer or elsewhere. */
int hem_glfw_surface_scales(GLFWwindow *window, double *backing_scale, double *contents_scale);

#endif
