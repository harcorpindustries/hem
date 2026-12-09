/*
 * The system menu bar (macOS): the app's menus shown in the bar at the top of the screen.
 *
 * The menus are built from a model the app hands over (titles, rows, submenus, shortcuts,
 * enabled and checked state) and rebuilt from it each time one is about to open, so they
 * always show the app's current state. Picking an item calls the model's `run` with the
 * menu and the item, exactly as the in-window menus do. Around the app's own menus
 * come the standard ones: the application menu (About, Services, Hide, Hide Others, Show
 * All, Quit), Window (Minimize, Zoom, Bring All to Front) and Help (with the system's search
 * field).
 *
 * Shortcuts are shown next to the items but the menus do not take the key presses: they
 * reach the window and the app's one keyboard handler as before (so shortcuts still wait
 * while a text field has focus, a sheet or a dialog is open). Only the application and
 * Window menus' own keys (Cmd+Q, Cmd+H, Option+Cmd+H, Cmd+M) are handled by the menus;
 * Quit goes through the model's quit item, so unsaved changes are still asked about.
 *
 * Built with the Objective-C runtime from C (no Objective-C sources). Elsewhere (Windows,
 * Linux) there is no system menu bar: the functions below do nothing and the app keeps its
 * menus in the window.
 */
#ifndef HEM_PLATFORM_MENUBAR_H
#define HEM_PLATFORM_MENUBAR_H

#include <stddef.h>

/** Kinds of rows (the same order as the app's menu model). */
typedef enum HemMenubarKind {
    HEM_MENUBAR_ACTION = 0,
    HEM_MENUBAR_CHECK,  /* a setting: a check mark while on */
    HEM_MENUBAR_RADIO,  /* one of a group: a check mark on the chosen one */
    HEM_MENUBAR_SUB,    /* opens a submenu; `id` names it */
    HEM_MENUBAR_SEP,    /* separator */
    HEM_MENUBAR_HEAD    /* a caption over a group (not selectable) */
} HemMenubarKind;

/** One row of a menu. `key` is the shortcut as the app writes it ("Cmd+Shift+S", "F1",
 *  "Space", "["); "" for none. */
typedef struct HemMenubarRow {
    int kind, item; /* item: the action id, or the submenu id of a HEM_MENUBAR_SUB row */
    int enabled, checked;
    char label[96];
    char key[24];
} HemMenubarRow;

#define HEM_MENUBAR_MAX_MENUS 12
#define HEM_MENUBAR_MAX_ROWS  64

/** What the app's menus hold, and how to run their items. */
typedef struct HemMenubarModel {
    const char *app_name; /* the application menu's items: "About HEM", "Hide HEM", ... */
    int n_menus;          /* the app's own menus, in order (at most HEM_MENUBAR_MAX_MENUS) */
    const char *(*title)(void *user, int menu);
    /** Rows of menu `menu` (`sub` 0) or of its submenu `sub` (the `item` of a HEM_MENUBAR_SUB
     *  row of that menu), `max` at most. Returns how many. */
    int (*rows)(void *user, int menu, int sub, HemMenubarRow *out, int max);
    /** Menu `menu` is about to open: bring up to date what its rows depend on. May be NULL. */
    void (*prepare)(void *user, int menu);
    /** Run `item` of menu `menu` (as picking it in the in-window menus would). */
    void (*run)(void *user, int menu, int item);
    /* Items that move to the application menu (and out of their own menu): -1 for none. */
    int about_menu, about_id;       /* "About <app>" */
    int settings_menu, settings_id; /* "Settings..." (Cmd+,) */
    int quit_menu, quit_id;         /* "Quit <app>" (Cmd+Q) */
    int help_menu;                  /* the model menu that becomes the system Help menu, or -1 */
    void *user;
} HemMenubarModel;

#if defined(__APPLE__)

/** Replace the application's menu bar with one built from `m` (copied; `m->user` must stay
 *  valid). Call after glfwInit (with GLFW_COCOA_MENUBAR off). Returns 1 when installed. */
int hem_menubar_install(const HemMenubarModel *m);
/** Rebuild every menu from the model now (they also rebuild each time one opens). */
void hem_menubar_refresh(void);
/** The tag the native item for `item` of menu `menu` carries (tests). */
long hem_menubar_tag(int menu, int item);
/** A shortcut as the app writes it ("Cmd+Shift+S", "F1", "Space") as a key equivalent:
 *  the key as UTF-8 (lower case for letters) into `equiv` and the modifier mask (Cocoa's
 *  NSEventModifierFlag values). Returns 0 when there is no key ("", or one Cocoa cannot
 *  show). */
int hem_menubar_key(const char *key, char *equiv, size_t n, unsigned long *mask);

#else

static inline int hem_menubar_install(const HemMenubarModel *m) {
    (void)m;
    return 0;
}
static inline void hem_menubar_refresh(void) {}

#endif

#endif
