#ifndef HEM_PLATFORM_SURFACE_GLFW_H
#define HEM_PLATFORM_SURFACE_GLFW_H

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <webgpu/webgpu.h>

/** Create a WebGPU surface for a GLFW window (Cocoa/Metal, Win32, X11, Wayland). */
WGPUSurface hem_glfw_create_surface(WGPUInstance instance, GLFWwindow *window);

#endif
