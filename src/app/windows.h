/*
 * View windows: more OS windows on the same simulation, in the same theme. Each shows one
 * thing: a second working area (its own view, plane and camera, so a slice and the 3D view
 * can be side by side), or a panel moved out of the main window (the Scene panel, the
 * Simulation panel or the log; closing the window puts the panel back).
 *
 * Every window has its own GLFW window, surface, UI context, fonts (baked at its display
 * scale), backdrop, slice and 3D view on the one GPU device. The app's code draws one window
 * at a time from the App fields, so a window's state is swapped into App while it is built
 * and drawn (hem_win_swap) and back out after. Its input arrives through its own callbacks
 * into a queue, replayed when its frame runs.
 *
 * A future module opens its own kind of window by adding a HemWinKind and its build case.
 */
#ifndef HEM_APP_WINDOWS_H
#define HEM_APP_WINDOWS_H

#include "app/app.h"

#define HEM_MAX_WINS   6
#define HEM_WIN_EVENTS 256

typedef enum HemWinKind {
    HEM_WIN_VIEW = 0, /* a working area: slice, 3D, far field, S-parameters or photons */
    HEM_WIN_SCENE,    /* the Scene panel (tree over Properties) */
    HEM_WIN_SIM,      /* the Simulation panel (run controls over the probes) */
    HEM_WIN_LOG,      /* the log */
    HEM_WIN_KINDS
} HemWinKind;

/** Title of a kind ("View", "Scene", "Simulation", "Log"). */
const char *hem_win_kind_title(HemWinKind kind);

typedef enum HemWinEventType {
    HEM_WE_CHAR = 0,
    HEM_WE_KEY,
    HEM_WE_BUTTON,
    HEM_WE_SCROLL,
    HEM_WE_MAGNIFY,
    HEM_WE_ROTATE,
    HEM_WE_SMART_ZOOM
} HemWinEventType;

typedef struct HemWinEvent {
    int type;
    int a, b, c, d; /* char: a; key: key, scancode, action, mods; button: button, action, mods */
    double x, y;    /* scroll: dx, dy; magnify / rotate: x */
    int precise;    /* scroll: what the system said about the device (-1 unknown) */
    int momentum;
} HemWinEvent;

/** The per-window fields of App (see app.h), kept here while another window is drawn. */
typedef struct HemWinState {
    GLFWwindow *window;
    WGPUSurface surface;
    WGPUTextureFormat format;
    int fb_w, fb_h, win_w, win_h;
    int configured;
    float scale;
    struct nk_context *nk;
    HemUiRenderer ui;
    HemBackdrop backdrop;
    HemSlice *slice;
    HemView3D v3d;
    HemSliceSettings view;
    int view_mode;
    float zoom, pan_x, pan_y;
    int panning;
    double pan_last_x, pan_last_y;
    int orbiting;
    HemScrollClassifier scroll_cls;
    double scroll_px_y, scrub_carry, nav_until;
    int pinch;
    double press_x, press_y, orbit_travel;
    double mouse_x, mouse_y;
    HemClickQueue clicks[3];
    int cursor_u, cursor_v;
    HemRect r_status, r_left, r_right, r_log, r_view, r_slice, r_timeline;
    HemRect r_scene, r_props, r_sim, r_probes, r_agent;
    int narrow_head, narrow_bottom;
    int menu_open, menu_hot, menu_sub_hot, menu_sub, menu_keyboard, menu_alt_armed;
    HemRect menu_title[10];
    int menu_count;
    HemRect menu_drop, menu_subr;
    int split_drag, split_hover;
    HemLayout layout; /* App.prefs.layout */
    int ff_freq;
} HemWinState;

typedef struct HemWin {
    HemWinKind kind;
    HemWinState st;        /* its fields while it is not the one in App */
    struct nk_context ctx; /* its UI context (st.nk points here) */
    HemSlice slice;        /* its slice (st.slice points here) */
    int nk_ready, ui_ready, slice_ready, v3d_ready, backdrop_ready;
    HemWinEvent ev[HEM_WIN_EVENTS];
    int n_ev;
    int closing;    /* its close button was pressed: closed after this frame */
    int title_mode; /* the view its title names */
    App *app;
} HemWin;

/** Swap the per-window fields of App with `st` (twice puts everything back). */
void hem_win_swap(App *app, HemWinState *st);

/** Queue an input event for a window (from its GLFW callbacks). */
void hem_win_push(HemWin *w, const HemWinEvent *e);

#endif
