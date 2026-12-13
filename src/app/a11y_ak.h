/*
 * The accessibility tree (a11y_tree.h) in AccessKit's terms, and the platform adapter that
 * hands it to the system: NSAccessibility (macOS), UI Automation (Windows) or AT-SPI (Linux).
 * Each platform has its own adapter file (a11y_adapter_*.c); a11y_adapter_none.c stands in
 * where there is none, or when the app is built without AccessKit.
 */
#ifndef HEM_APP_A11Y_AK_H
#define HEM_APP_A11Y_AK_H

#include "app/a11y_tree.h"

#include <stddef.h>

typedef struct GLFWwindow GLFWwindow;

/* ------------------------------------------------------------------ the platform adapter */

typedef struct HemA11yAdapter HemA11yAdapter;

/** Create the adapter for the main window. Call before the window is first shown (UI
 *  Automation needs that). NULL when this platform has none, or it could not start (the
 *  reason is logged). `wake` is called (from any thread) when a screen reader asks for an
 *  action, so a waiting event loop runs a frame. `hub` is the window's tree and action queue
 *  (hem_a11y_main_hub() for the main window). */
HemA11yAdapter *hem_a11y_adapter_new(GLFWwindow *window, void (*wake)(void), HemA11yHub *hub);
void hem_a11y_adapter_free(HemA11yAdapter *a);
/** The published tree changed: pass it on (no work while no screen reader is listening). */
void hem_a11y_adapter_update(HemA11yAdapter *a);
/** The window gained or lost the keyboard focus, or moved. */
void hem_a11y_adapter_window_focus(HemA11yAdapter *a, int focused);
void hem_a11y_adapter_window_moved(HemA11yAdapter *a, GLFWwindow *window);
/** The interface this build talks to: "NSAccessibility", "UI Automation", "AT-SPI" or
 *  "none". */
const char *hem_a11y_adapter_platform(void);
/** CI: ask the platform for the window's accessibility tree in this process, as a screen
 *  reader would, and describe what came back in `report`. 0 when the platform answered with
 *  the app's nodes; 1 when it cannot be asked here (report says why); -1 on a failure. */
int hem_a11y_adapter_probe(HemA11yAdapter *a, GLFWwindow *window, char *report, size_t n);

/* ------------------------------------------------------------------ AccessKit (when built in) */

#if defined(HEM_HAVE_ACCESSKIT)
struct accesskit_tree_update;
struct accesskit_action_request;

/** The whole tree `t` as an AccessKit tree update (the caller owns it). */
struct accesskit_tree_update *hem_a11y_ak_build(const HemA11yTree *t);
/** AccessKit callbacks (their userdata is the window's HemA11yHub, NULL for the main one):
 *  the published tree as an update (activation and update factory), an action request queued
 *  for the UI thread, and the screen reader going away. */
struct accesskit_tree_update *hem_a11y_ak_factory(void *userdata);
void hem_a11y_ak_action(struct accesskit_action_request *request, void *userdata);
void hem_a11y_ak_deactivate(void *userdata);
/** How many times a screen reader (or the CI probe) asked for the tree. */
int hem_a11y_ak_activations(void);
/** The function hem_a11y_ak_action calls after queueing (wakes the event loop). */
void hem_a11y_ak_set_wake(void (*wake)(void));
#endif

#endif
