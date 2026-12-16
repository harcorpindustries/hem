/*
 * A tick that keeps coming while the system runs a modal loop of its own (DESIGN.md, "Frames
 * during system loops").
 *
 * While a menu of the system menu bar is open, a window is moved or resized, or the system's
 * open and save panels are up, macOS and Windows run their own event loop inside
 * glfwPollEvents, and the app's frame loop, which steps the solver, stops until it returns.
 * This tick is a timer the system's loop runs too: on macOS a CFRunLoop timer in the common
 * modes (the menu-tracking and resize modes included), on Windows a window timer, whose
 * message the menu and size loops dispatch. The app's callback decides whether to do
 * anything: it only steps and draws when the frame loop is stuck in such a loop (on Windows the
 * tick also checks the system runs one, since the frame loop dispatches WM_TIMER too). Elsewhere
 * (Linux, where GLFW has no such loops) it never fires.
 */
#ifndef HEM_PLATFORM_MODAL_TICK_H
#define HEM_PLATFORM_MODAL_TICK_H

typedef struct GLFWwindow GLFWwindow;

typedef void (*HemModalTickFn)(void *user);

/** Start the tick every `interval_s` seconds for `window`. 0 when started, -1 where the
 *  platform has no modal loops to tick through (or it could not be made). */
int hem_modal_tick_start(GLFWwindow *window, double interval_s, HemModalTickFn fn, void *user);

/** Stop it. */
void hem_modal_tick_stop(void);

/** macOS: open the system menu bar's menu `title` (as a click on it would) and close it again
 *  after `seconds`, from inside its tracking loop: for the GUI test that the solver keeps
 *  running while a menu is open. 0 when it ran, -1 where there is no such menu. */
int hem_modal_tick_track_menu(const char *title, double seconds);

#endif
