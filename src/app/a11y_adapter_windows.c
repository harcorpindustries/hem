/*
 * The Windows screen-reader adapter: AccessKit's subclassing adapter on the main window's
 * HWND answers UI Automation (Narrator, NVDA, JAWS) with the app's accessibility tree. It
 * must be made before the window is first shown, which is why the app creates its window
 * hidden and shows it afterwards.
 */
#include "app/a11y_ak.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "app/a11y_ak_api.h"
#include "hem/hem.h"

#include <stdio.h>
#include <stdlib.h>

HWND glfwGetWin32Window(GLFWwindow *window);

/* UI Automation's object id in WM_GETOBJECT (UiaRootObjectId in uiautomationcore.h) */
#define HEM_UIA_ROOT_OBJECT_ID ((LPARAM) - 25)

struct HemA11yAdapter {
    HemA11yHub *hub; /* the window's tree and actions */
    struct accesskit_windows_subclassing_adapter *ak;
    HWND hwnd;
};

HemA11yAdapter *hem_a11y_adapter_new(GLFWwindow *window, void (*wake)(void), HemA11yHub *hub) {
    HWND hwnd = window ? glfwGetWin32Window(window) : NULL;
    if (!hwnd) {
        return NULL;
    }
    if (IsWindowVisible(hwnd)) { /* the adapter must come first; AccessKit stops otherwise */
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
    a->hwnd = hwnd;
    a->ak = hem_ak.accesskit_windows_subclassing_adapter_new(hwnd, hem_a11y_ak_factory, hub,
                                                             hem_a11y_ak_action, hub);
    if (!a->ak) {
        free(a);
        return NULL;
    }
    return a;
}

void hem_a11y_adapter_free(HemA11yAdapter *a) {
    if (a) {
        hem_ak.accesskit_windows_subclassing_adapter_free(a->ak);
        free(a);
    }
}

void hem_a11y_adapter_update(HemA11yAdapter *a) {
    if (!a) {
        return;
    }
    struct accesskit_windows_queued_events *ev =
        hem_ak.accesskit_windows_subclassing_adapter_update_if_active(a->ak, hem_a11y_ak_factory,
                                                                      a->hub);
    if (ev) {
        hem_ak.accesskit_windows_queued_events_raise(ev);
    }
}

void hem_a11y_adapter_window_focus(HemA11yAdapter *a, int focused) {
    (void)a; /* the subclassed window follows its own focus */
    (void)focused;
}

void hem_a11y_adapter_window_moved(HemA11yAdapter *a, GLFWwindow *window) {
    (void)a; /* UI Automation asks the window where things are */
    (void)window;
}

const char *hem_a11y_adapter_platform(void) {
    return "UI Automation";
}

/* Ask the window for its UI Automation provider the way a client does (WM_GETOBJECT with
 * UiaRootObjectId); answering builds the tree from the published one. */
int hem_a11y_adapter_probe(HemA11yAdapter *a, GLFWwindow *window, char *report, size_t n) {
    (void)window;
    if (!a) {
        snprintf(report, n, "no adapter");
        return -1;
    }
    const int before = hem_a11y_ak_activations();
    const LRESULT r = SendMessageW(a->hwnd, WM_GETOBJECT, 0, HEM_UIA_ROOT_OBJECT_ID);
    const int built = hem_a11y_ak_activations() - before;
    snprintf(report, n, "WM_GETOBJECT for UI Automation answered %s; the tree was built %d time%s",
             r ? "with a provider" : "with nothing", built, built == 1 ? "" : "s");
    return r && hem_a11y_ak_activations() > 0 ? 0 : -1;
}
