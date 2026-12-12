/*
 * The macOS screen-reader adapter: AccessKit's subclassing adapter on the main window's
 * content view answers NSAccessibility (VoiceOver) with the app's accessibility tree, and
 * GLFW's window class forwards the focused element to that view. Written in C through the
 * Objective-C runtime, like the menu bar and the gestures.
 */
#include "app/a11y_ak.h"
#include "app/a11y_ak_api.h"
#include "hem/hem.h"

#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

id glfwGetCocoaWindow(GLFWwindow *window);

struct HemA11yAdapter {
    HemA11yHub *hub; /* the window's tree and actions */
    struct accesskit_macos_subclassing_adapter *ak;
    id ns_window;
};

typedef id (*MsgId)(id, SEL);
typedef id (*MsgIdIndex)(id, SEL, unsigned long);
typedef unsigned long (*MsgCount)(id, SEL);
typedef const char *(*MsgUtf8)(id, SEL);

HemA11yAdapter *hem_a11y_adapter_new(GLFWwindow *window, void (*wake)(void), HemA11yHub *hub) {
    id ns_window = window ? glfwGetCocoaWindow(window) : NULL;
    if (!ns_window || !((MsgId)objc_msgSend)(ns_window, sel_registerName("contentView"))) {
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
    /* GLFW gives the keyboard focus to the window, not the view: the window class asks the
     * view for the focused element (once for the process; the class is GLFW's) */
    static int forwarded;
    if (!forwarded) {
        hem_ak.accesskit_macos_add_focus_forwarder_to_window_class("GLFWWindow");
        forwarded = 1;
    }
    a->ns_window = ns_window;
    a->ak = hem_ak.accesskit_macos_subclassing_adapter_for_window(
        (void *)ns_window, hem_a11y_ak_factory, hub, hem_a11y_ak_action, hub);
    if (!a->ak) {
        free(a);
        return NULL;
    }
    return a;
}

void hem_a11y_adapter_free(HemA11yAdapter *a) {
    if (a) {
        hem_ak.accesskit_macos_subclassing_adapter_free(a->ak);
        free(a);
    }
}

void hem_a11y_adapter_update(HemA11yAdapter *a) {
    if (!a) {
        return;
    }
    struct accesskit_macos_queued_events *ev =
        hem_ak.accesskit_macos_subclassing_adapter_update_if_active(a->ak, hem_a11y_ak_factory,
                                                                    a->hub);
    if (ev) {
        hem_ak.accesskit_macos_queued_events_raise(ev);
    }
}

void hem_a11y_adapter_window_focus(HemA11yAdapter *a, int focused) {
    if (!a) {
        return;
    }
    struct accesskit_macos_queued_events *ev =
        hem_ak.accesskit_macos_subclassing_adapter_update_view_focus_state(a->ak, focused != 0);
    if (ev) {
        hem_ak.accesskit_macos_queued_events_raise(ev);
    }
}

void hem_a11y_adapter_window_moved(HemA11yAdapter *a, GLFWwindow *window) {
    (void)a; /* macOS asks the view where things are */
    (void)window;
}

const char *hem_a11y_adapter_platform(void) {
    return "NSAccessibility";
}

/* An NSString as C text ("" for nil). */
static const char *text_of(id s) {
    const char *t = s ? ((MsgUtf8)objc_msgSend)(s, sel_registerName("UTF8String")) : NULL;
    return t ? t : "";
}

/* The element's name: its label, or its title. */
static const char *name_of(id e) {
    const char *l = text_of(((MsgId)objc_msgSend)(e, sel_registerName("accessibilityLabel")));
    return l[0] ? l : text_of(((MsgId)objc_msgSend)(e, sel_registerName("accessibilityTitle")));
}

/* Depth-first through accessibilityChildren for an element named `want`; its role and the
 * number of elements seen go to the caller. */
static id find_named(id e, const char *want, int depth, int *seen) {
    if (!e || depth > 8) {
        return NULL;
    }
    ++*seen;
    if (strcmp(name_of(e), want) == 0) {
        return e;
    }
    id kids = ((MsgId)objc_msgSend)(e, sel_registerName("accessibilityChildren"));
    const unsigned long n = kids ? ((MsgCount)objc_msgSend)(kids, sel_registerName("count")) : 0;
    for (unsigned long i = 0; i < n && i < 256; ++i) {
        id k = ((MsgIdIndex)objc_msgSend)(kids, sel_registerName("objectAtIndex:"), i);
        id hit = find_named(k, want, depth + 1, seen);
        if (hit) {
            return hit;
        }
    }
    return NULL;
}

/* Ask the content view for its accessibility children the way VoiceOver does (in this
 * process, so no accessibility permission is needed), and look for the "Run" button of the
 * check's tree (or the app's). */
int hem_a11y_adapter_probe(HemA11yAdapter *a, GLFWwindow *window, char *report, size_t n) {
    (void)window;
    if (!a) {
        snprintf(report, n, "no adapter");
        return -1;
    }
    id view = ((MsgId)objc_msgSend)(a->ns_window, sel_registerName("contentView"));
    int seen = 0;
    id run = find_named(view, "Run", 0, &seen);
    if (!run) {
        snprintf(report, n,
                 "the content view's accessibility tree has no \"Run\" (%d elements, "
                 "%d activations)",
                 seen, hem_a11y_ak_activations());
        return -1;
    }
    const char *role = text_of(((MsgId)objc_msgSend)(run, sel_registerName("accessibilityRole")));
    snprintf(report, n, "VoiceOver's view: %d elements; \"Run\" is %s", seen, role);
    return strcmp(role, "AXButton") == 0 ? 0 : -1;
}
