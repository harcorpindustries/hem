/*
 * macOS: the "open documents" Apple event (a double click in Finder, Open With, a file dropped
 * on the Dock icon, `open file.hem`), through the Objective-C runtime from C (open_docs.h).
 *
 * GLFW owns the NSApplication delegate (GLFWApplicationDelegate in GLFW 3.4). AppKit hands the
 * event to the delegate's application:openURLs:, which GLFW does not implement, so it is added
 * to GLFW's class here with class_addMethod. That adds and never replaces: GLFW's own methods
 * stay as they are. It is added before glfwInit, because a launch to open a file delivers the
 * event inside glfwInit (in the [NSApp run] that finishes launching), before any window exists.
 * The method only queues the paths; the app's frame loop opens them.
 */
#include "platform/open_docs.h"

#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>

typedef unsigned long NSUInteger;
typedef id (*MsgId)(id, SEL);
typedef id (*MsgIdUInt)(id, SEL, NSUInteger);
typedef NSUInteger (*MsgUInt)(id, SEL);
typedef signed char (*MsgBool)(id, SEL);
typedef const char *(*MsgStr)(id, SEL);

#define SEL_OPEN_URLS "application:openURLs:"

static id send(id obj, const char *s) {
    return ((MsgId)objc_msgSend)(obj, sel_registerName(s));
}

/* -[delegate application:(NSApplication *)app openURLs:(NSArray<NSURL *> *)urls] */
static void open_urls(id self, SEL cmd, id app, id urls) {
    (void)self;
    (void)cmd;
    (void)app;
    if (!urls) {
        return;
    }
    const NSUInteger n = ((MsgUInt)objc_msgSend)(urls, sel_registerName("count"));
    for (NSUInteger i = 0; i < n; ++i) {
        id url = ((MsgIdUInt)objc_msgSend)(urls, sel_registerName("objectAtIndex:"), i);
        if (!url || !((MsgBool)objc_msgSend)(url, sel_registerName("isFileURL"))) {
            continue; /* only files: HEM opens no other URL */
        }
        const char *p = ((MsgStr)objc_msgSend)(url, sel_registerName("fileSystemRepresentation"));
        if (hem_open_docs_push(p) != 0) {
            fprintf(stderr, "open: not taken (too long, or too many at once): %s\n", p ? p : "");
        }
    }
}

/* 1 when `c` answers application:openURLs: (ours, added now if it was missing) */
static int add_to(Class c) {
    if (!c) {
        return 0;
    }
    SEL s = sel_registerName(SEL_OPEN_URLS);
    if (class_getInstanceMethod(c, s)) {
        return 1;
    }
    /* v@:@@ : returns void; self, _cmd, the application and the array of URLs */
    return class_addMethod(c, s, (IMP)open_urls, "v@:@@") ? 1 : 0;
}

void hem_open_docs_install(void) {
    add_to(objc_getClass("GLFWApplicationDelegate"));
}

int hem_open_docs_forward(const char *path) {
    (void)path;
    return 0; /* LaunchServices sends the file to the HEM that runs */
}

int hem_open_docs_listen(void) {
    /* the delegate GLFW installed, whatever its class is called in this GLFW: catches the
     * events after launch even if the class was not found before glfwInit */
    id app = send((id)objc_getClass("NSApplication"), "sharedApplication");
    id delegate = app ? send(app, "delegate") : NULL;
    return delegate && add_to(object_getClass(delegate)) ? 0 : -1;
}

void hem_open_docs_shutdown(void) {
    hem_open_docs_set_wake(NULL);
}
