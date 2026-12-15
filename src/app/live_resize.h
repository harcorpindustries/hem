/*
 * Frames drawn while a window is being resized (DESIGN.md "Resizing a window").
 *
 * While the user drags a window's edge, macOS and Windows run their own event loop inside
 * glfwPollEvents, so the app's frame loop stops until the mouse is let go, and the system
 * stretches the last frame to the new size. HEM draws from GLFW's framebuffer-size and
 * window-refresh callbacks instead: each one asks hem_live_decide whether a whole frame may
 * be drawn now, at the new size.
 *
 * The rules:
 *   - a frame is never started inside another (a callback that arrives while a frame is
 *     being drawn is refused, and counted);
 *   - callbacks draw only inside the frame loop's wait for events, and not inside the app's
 *     own input handlers (a key that toggles full screen resizes the window halfway through
 *     its handler): elsewhere they leave it to the loop's next frame;
 *   - a minimised window (0 x 0) is neither configured nor drawn;
 *   - a window that already shows a frame at this size from this wait is not drawn again
 *     (a size change and the refresh that follows it draw once).
 *
 * Plain data, no GLFW and no GPU: tested on its own (tests/unit/test_live_resize.c).
 */
#ifndef HEM_APP_LIVE_RESIZE_H
#define HEM_APP_LIVE_RESIZE_H

/** What asked for the frame. */
typedef enum HemLiveCause {
    HEM_LIVE_CAUSE_SIZE = 0, /* the framebuffer changed size */
    HEM_LIVE_CAUSE_REFRESH,  /* the system asked for the window's contents again */
    HEM_LIVE_CAUSES
} HemLiveCause;

/** What a callback does. */
typedef enum HemLiveAction {
    HEM_LIVE_DRAW = 0,  /* draw a whole frame now, at this size */
    HEM_LIVE_BUSY,      /* a frame is being drawn: never start another inside it */
    HEM_LIVE_DEFER,     /* outside the loop's wait for events: the loop draws next */
    HEM_LIVE_MINIMISED, /* 0 x 0: nothing to configure or draw */
    HEM_LIVE_CURRENT,   /* the window already shows a frame at this size from this wait */
    HEM_LIVE_ACTIONS
} HemLiveAction;

/** The frame loop's side: shared by every window of the app. */
typedef struct HemLive {
    int drawing;  /* frames being drawn now (0 or 1; more would be a nested frame) */
    int waiting;  /* inside the frame loop's wait for events */
    int handling; /* inside one of the app's own input handlers */
    long wait;    /* the loop's waits for events so far */
    long asked[HEM_LIVE_ACTIONS];
    long drawn[HEM_LIVE_CAUSES]; /* frames drawn from callbacks, by cause */
    long nested;                 /* frames started inside another: must stay 0 */
} HemLive;

/** One window's side: the size of the frame a callback last drew, and in which wait. */
typedef struct HemLiveMark {
    long wait;
    int w, h;
    int transaction; /* macOS: the layer presents in step with the window's edge */
} HemLiveMark;

void hem_live_init(HemLive *l);
void hem_live_mark_init(HemLiveMark *m);

/** The loop's wait for events starts and ends (callbacks may draw between the two). */
void hem_live_wait_begin(HemLive *l);
void hem_live_wait_end(HemLive *l);

/** One of the app's input handlers starts and ends (callbacks inside it defer). */
void hem_live_handler_begin(HemLive *l);
void hem_live_handler_end(HemLive *l);

/** May a callback for a window with mark `m` and framebuffer `fb_w` x `fb_h` draw now? */
HemLiveAction hem_live_decide(const HemLive *l, const HemLiveMark *m, int fb_w, int fb_h);

/** hem_live_decide, counted. */
HemLiveAction hem_live_ask(HemLive *l, const HemLiveMark *m, int fb_w, int fb_h);

/** A frame (from the loop or a callback) starts and ends. Begin counts a nested frame. */
void hem_live_frame_begin(HemLive *l);
void hem_live_frame_end(HemLive *l);

/** A callback drew a frame of `w` x `h` for `cause` into the window with mark `m`. */
void hem_live_drawn(HemLive *l, HemLiveMark *m, HemLiveCause cause, int w, int h);

/** A short name of an action, for the log. */
const char *hem_live_action_name(HemLiveAction a);

#endif
