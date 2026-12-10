/*
 * View windows: their titles and their input queue (see windows.h). Creating,
 * drawing and closing windows is in main_app.c, next to the main window's frame.
 */
#include "app/windows.h"

#include <string.h>

const char *hem_win_kind_title(HemWinKind kind) {
    switch (kind) {
    case HEM_WIN_VIEW:
        return "View";
    case HEM_WIN_SCENE:
        return "Scene";
    case HEM_WIN_SIM:
        return "Simulation";
    case HEM_WIN_LOG:
        return "Log";
    case HEM_WIN_KINDS:
        break;
    }
    return "";
}

void hem_win_push(HemWin *w, const HemWinEvent *e) {
    if (w->n_ev < HEM_WIN_EVENTS) {
        w->ev[w->n_ev++] = *e;
    }
}
