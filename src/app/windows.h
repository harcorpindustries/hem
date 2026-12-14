/*
 * View windows: more OS windows on the same simulation, in the same theme. Each shows one
 * thing: a second working area (its own view, plane and camera, so a slice and the 3D view
 * can be side by side), or a panel moved out of the main window (the Scene panel, the
 * Simulation panel or the log; closing the window puts the panel back).
 *
 * Every window has its own GLFW window, surface, UI context, fonts (baked at its display
 * scale), backdrop, slice and 3D view on the one GPU device, in its own HemWindow (app.h).
 * The app's code reaches the window it is building through App.w, which the frame loop points
 * at each window in turn; the document, selection, undo history and simulation are shared, so
 * an edit or an undo in one window shows in all of them at once. Its input arrives through its
 * own callbacks into a queue, replayed when its frame runs.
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

typedef struct HemWin {
    HemWinKind kind;
    HemWindow st;          /* its state (App.w points here while it is built and drawn) */
    HemLayout layout;      /* its layout (st.layout points here) */
    struct nk_context ctx; /* its UI context (st.nk points here) */
    HemSlice slice;        /* its slice (st.slice points here) */
    int nk_ready, ui_ready, slice_ready, v3d_ready, backdrop_ready, glass_ready;
    HemWinEvent ev[HEM_WIN_EVENTS];
    int n_ev;
    int closing;            /* its close button was pressed: closed after this frame */
    int title_mode;         /* the view its title names */
    struct HemA11yHub *hub; /* its screen readers' tree and actions (st.a11y_ui, st.a11y) */
    App *app;
} HemWin;

/** Queue an input event for a window (from its GLFW callbacks). */
void hem_win_push(HemWin *w, const HemWinEvent *e);

#endif
