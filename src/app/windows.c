/*
 * View windows: the per-window state swap and the input queue (see windows.h). Creating,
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

static void swap_bytes(void *a, void *b, size_t n) {
    unsigned char t[256];
    unsigned char *pa = (unsigned char *)a, *pb = (unsigned char *)b;
    while (n > 0) {
        const size_t k = n < sizeof t ? n : sizeof t;
        memcpy(t, pa, k);
        memcpy(pa, pb, k);
        memcpy(pb, t, k);
        pa += k;
        pb += k;
        n -= k;
    }
}

/* both sides have the same type: the sizes are the same */
#define SWAP(f) swap_bytes(&app->f, &st->f, sizeof app->f)

void hem_win_swap(App *app, HemWinState *st) {
    SWAP(window);
    SWAP(surface);
    SWAP(format);
    SWAP(fb_w);
    SWAP(fb_h);
    SWAP(win_w);
    SWAP(win_h);
    SWAP(configured);
    SWAP(scale);
    SWAP(nk);
    SWAP(ui);
    SWAP(backdrop);
    SWAP(slice);
    SWAP(v3d);
    SWAP(view);
    SWAP(view_mode);
    SWAP(zoom);
    SWAP(pan_x);
    SWAP(pan_y);
    SWAP(panning);
    SWAP(pan_last_x);
    SWAP(pan_last_y);
    SWAP(orbiting);
    SWAP(scroll_cls);
    SWAP(scroll_px_y);
    SWAP(scrub_carry);
    SWAP(nav_until);
    SWAP(pinch);
    SWAP(press_x);
    SWAP(press_y);
    SWAP(orbit_travel);
    SWAP(mouse_x);
    SWAP(mouse_y);
    SWAP(clicks);
    SWAP(cursor_u);
    SWAP(cursor_v);
    SWAP(r_status);
    SWAP(r_left);
    SWAP(r_right);
    SWAP(r_log);
    SWAP(r_view);
    SWAP(r_slice);
    SWAP(r_timeline);
    SWAP(r_scene);
    SWAP(r_props);
    SWAP(r_sim);
    SWAP(r_probes);
    SWAP(r_agent);
    SWAP(narrow_head);
    SWAP(narrow_bottom);
    SWAP(menu_open);
    SWAP(menu_hot);
    SWAP(menu_sub_hot);
    SWAP(menu_sub);
    SWAP(menu_keyboard);
    SWAP(menu_alt_armed);
    SWAP(menu_title);
    SWAP(menu_count);
    SWAP(menu_drop);
    SWAP(menu_subr);
    SWAP(split_drag);
    SWAP(split_hover);
    SWAP(ff_freq);
    swap_bytes(&app->prefs.layout, &st->layout, sizeof st->layout);
}

void hem_win_push(HemWin *w, const HemWinEvent *e) {
    if (w->n_ev < HEM_WIN_EVENTS) {
        w->ev[w->n_ev++] = *e;
    }
}
