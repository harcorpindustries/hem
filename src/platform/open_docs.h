/*
 * Files the operating system asks HEM to open: a double click on a .hem project in Finder,
 * Explorer or a Linux file manager, Open With > HEM, or a file dropped on the Dock icon
 * (docs/hem-format.md, "How the operating system recognises a .hem file").
 *
 * Every way in ends in one queue of paths, which the app's frame loop empties through the same
 * code as File > Open (with its "Save changes?" question). A path from here is untrusted input,
 * exactly like one chosen in the Open dialog: the loaders check it as they check any file, and
 * nothing in it is ever run.
 *
 *   - macOS: the system sends an "open documents" Apple event, at launch and while HEM runs.
 *     hem_open_docs_install() gives GLFW's application delegate an application:openURLs:
 *     method (GLFW 3.4 has none) before glfwInit, so the event at launch, which AppKit hands
 *     over inside glfwInit, is caught too. LaunchServices keeps one HEM per user.
 *   - Windows: Explorer starts `hem.exe "<path>"`. When the command line is that one path and
 *     a HEM is already running, hem_open_docs_forward() hands the path to it (a named mutex
 *     orders launches; WM_COPYDATA to the running HEM's message-only window) and the new
 *     process exits.
 *   - Linux: the file manager starts `hem <path>` (the desktop entry's %f). A second HEM
 *     window opens; there is no forwarding.
 *
 * The queue is used from the main thread only (Apple events and window messages arrive there).
 */
#ifndef HEM_PLATFORM_OPEN_DOCS_H
#define HEM_PLATFORM_OPEN_DOCS_H

#include <stddef.h>

/** Longest path taken, with its terminating NUL (the app's path fields hold 512 bytes). A
 *  longer path is refused, never cut short: a shortened path could name another file. */
#define HEM_OPEN_DOCS_PATH_MAX 512
/** Paths kept at once; more are refused until the app takes them. */
#define HEM_OPEN_DOCS_QUEUE 16

/** Queue a path the system asked to open. 0 when queued, -1 when refused (NULL, empty, too
 *  long, or the queue is full). Calls the wake function, if one is set. */
int hem_open_docs_push(const char *path);

/** Take what the system asked for: 1 with the latest path in `out` (HEM holds one project, so
 *  the last one asked for is the one opened), and in `*skipped` (if not NULL) how many earlier
 *  ones were dropped; 0 when nothing waits or `size` is too small for the path, which then
 *  stays queued. */
int hem_open_docs_take(char *out, size_t size, int *skipped);

/** How many paths wait. */
int hem_open_docs_pending(void);

/** Forget every queued path (tests). */
void hem_open_docs_clear(void);

/** Called after each push, to wake a frame loop that waits for events (glfwPostEmptyEvent).
 *  NULL: none. */
void hem_open_docs_set_wake(void (*wake)(void));

/** The path when the command line is exactly one path and nothing else, as a file manager
 *  starts the app (`hem <path>`, `hem.exe "<path>"`); NULL otherwise (no argument, options,
 *  or several). A process serial number (`-psn_...`) that older macOS adds is ignored. */
const char *hem_open_docs_lone_path(int argc, char **argv);

/* ------------------------------------------------------------------ the platform's side */

/** macOS: catch the system's "open documents" events. Call once, before glfwInit. Elsewhere
 *  it does nothing. */
void hem_open_docs_install(void);

/** Windows: hand `path` to a HEM that is already running. 1 when it took it (this process
 *  should exit); 0 to open it here (no HEM runs, or it did not answer). Until
 *  hem_open_docs_listen(), this process then holds the launch lock, so a second launch
 *  waits for it rather than opening a third window. Elsewhere it returns 0. */
int hem_open_docs_forward(const char *path);

/** Start taking paths from later launches (Windows: the message-only window; macOS: makes sure
 *  the delegate method is there), and let other launches go on. Call once the main window
 *  exists, right before the frame loop. Returns 0 when listening, -1 where nothing listens
 *  (Linux) or it could not be set up. */
int hem_open_docs_listen(void);

/** Stop listening (before the process exits). */
void hem_open_docs_shutdown(void);

#endif
