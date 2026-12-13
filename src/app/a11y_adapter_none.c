/*
 * No platform accessibility adapter: the tree is still built (and tested), but nothing hands
 * it to a screen reader. Used where this build has no adapter for the platform.
 */
#include "app/a11y_ak.h"

#include <stdio.h>

HemA11yAdapter *hem_a11y_adapter_new(GLFWwindow *window, void (*wake)(void), HemA11yHub *hub) {
    (void)window;
    (void)wake;
    (void)hub;
    return NULL;
}

void hem_a11y_adapter_free(HemA11yAdapter *a) {
    (void)a;
}

void hem_a11y_adapter_update(HemA11yAdapter *a) {
    (void)a;
}

void hem_a11y_adapter_window_focus(HemA11yAdapter *a, int focused) {
    (void)a;
    (void)focused;
}

void hem_a11y_adapter_window_moved(HemA11yAdapter *a, GLFWwindow *window) {
    (void)a;
    (void)window;
}

const char *hem_a11y_adapter_platform(void) {
    return "none";
}

int hem_a11y_adapter_probe(HemA11yAdapter *a, GLFWwindow *window, char *report, size_t n) {
    (void)a;
    (void)window;
    snprintf(report, n, "no accessibility adapter in this build for this platform");
    return 1;
}
