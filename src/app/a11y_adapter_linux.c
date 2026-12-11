/*
 * The Linux screen-reader adapter: AccessKit's AT-SPI adapter offers the app's accessibility
 * tree on the accessibility bus (Orca). It is lazy: it does nothing until the desktop's
 * accessibility is on and a reader asks, and without a session bus it simply stays idle, so
 * the app runs the same with or without one. Its handlers run on AccessKit's own thread; the
 * tree they read is the published copy and the actions they queue are taken by the UI thread.
 */
#include "app/a11y_ak.h"
#include "app/a11y_ak_api.h"
#include "hem/hem.h"
#include "platform/thread.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <stdio.h>
#include <stdlib.h>

struct HemA11yAdapter {
    HemA11yHub *hub; /* the window's tree and actions */
    struct accesskit_unix_adapter *ak;
};

static void set_bounds(HemA11yAdapter *a, GLFWwindow *window) {
    int x = 0, y = 0, w = 0, h = 0, l = 0, t = 0, r = 0, b = 0;
    glfwGetWindowPos(window, &x, &y); /* X11; Wayland gives no position (0, 0) */
    glfwGetWindowSize(window, &w, &h);
    glfwGetWindowFrameSize(window, &l, &t, &r, &b);
    const struct accesskit_rect outer = {
        .x0 = x - l, .y0 = y - t, .x1 = x + w + r, .y1 = y + h + b};
    const struct accesskit_rect inner = {.x0 = x, .y0 = y, .x1 = x + w, .y1 = y + h};
    hem_ak.accesskit_unix_adapter_set_root_window_bounds(a->ak, outer, inner);
}

HemA11yAdapter *hem_a11y_adapter_new(GLFWwindow *window, void (*wake)(void), HemA11yHub *hub) {
    if (!window) {
        return NULL;
    }
    char err[300];
    if (hem_ak_load(err, sizeof err) != 0) {
        HEM_WARN("screen readers: %s; HEM runs without screen-reader support", err);
        return NULL;
    }
    HemA11yAdapter *a = (HemA11yAdapter *)calloc(1, sizeof *a);
    if (!a) {
        return NULL;
    }
    hem_a11y_ak_set_wake(wake);
    a->hub = hub;
    a->ak = hem_ak.accesskit_unix_adapter_new(hem_a11y_ak_factory, hub, hem_a11y_ak_action, hub,
                                              hem_a11y_ak_deactivate, NULL);
    if (!a->ak) {
        free(a);
        return NULL;
    }
    set_bounds(a, window);
    return a;
}

void hem_a11y_adapter_free(HemA11yAdapter *a) {
    if (a) {
        hem_ak.accesskit_unix_adapter_free(a->ak);
        free(a);
    }
}

void hem_a11y_adapter_update(HemA11yAdapter *a) {
    if (a) {
        hem_ak.accesskit_unix_adapter_update_if_active(a->ak, hem_a11y_ak_factory, a->hub);
    }
}

void hem_a11y_adapter_window_focus(HemA11yAdapter *a, int focused) {
    if (a) {
        hem_ak.accesskit_unix_adapter_update_window_focus_state(a->ak, focused != 0);
    }
}

void hem_a11y_adapter_window_moved(HemA11yAdapter *a, GLFWwindow *window) {
    if (a && window) {
        set_bounds(a, window);
    }
}

const char *hem_a11y_adapter_platform(void) {
    return "AT-SPI";
}

/* AT-SPI is asked over D-Bus from another process, so the check here is whether the adapter
 * built the tree for the bus: with the desktop's accessibility on (CI turns it on), AccessKit
 * asks for the tree within a moment; with no session bus it waits, which is fine too. */
int hem_a11y_adapter_probe(HemA11yAdapter *a, GLFWwindow *window, char *report, size_t n) {
    (void)window;
    if (!a) {
        snprintf(report, n, "no adapter");
        return -1;
    }
    if (!getenv("DBUS_SESSION_BUS_ADDRESS")) {
        snprintf(report, n, "no session bus: the adapter waits for one (lazy)");
        return 1;
    }
    for (int i = 0; i < 100 && hem_a11y_ak_activations() == 0; ++i) {
        glfwPollEvents();
        hem_sleep_ms(50);
    }
    const int built = hem_a11y_ak_activations();
    if (built == 0) {
        snprintf(report, n, "on the session bus; accessibility is off there, so it waits (lazy)");
        return 1;
    }
    snprintf(report, n, "the tree was built for the accessibility bus %d time%s", built,
             built == 1 ? "" : "s");
    return 0;
}
