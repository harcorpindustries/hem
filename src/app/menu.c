/*
 * Menu bar: File, Edit, Insert, Simulation, View, Display, Agent and Help, drawn in the top
 * bar and opened
 * over the window. The same on every system. Menus open on a press over their title (or
 * Alt / F10 and the arrow keys), switch while the pointer moves along the bar, show
 * shortcuts on the right, check marks for settings, and submenus to the side. Every item
 * only raises the same request flag a panel button or a shortcut raises, so the main loop
 * does the work in one place.
 */
#include "app/a11y_ui.h"
#include "app/agent.h"
#include "app/app.h"
#include "app/keys.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "app/windows.h"
#include "app/layouts.h"
#include "app/sketch_view.h"
#include "doc/tools.h"
#include "io/si_units.h"
#include "io/text_safe.h"
#include "platform/menubar.h"
#include "platform/paths.h"
#include "struct/struct.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(x) ((x) * app->w->scale)

/* MOD, KEY_*, LABEL_QUIT and ELLIPSIS per platform: app/keys.h */

/* ------------------------------------------------------------------ system */

int hem_open_url(const char *url) {
    /* fixed http(s) addresses only: nothing typed by a user reaches the shell */
    if (!url || (strncmp(url, "https://", 8) != 0 && strncmp(url, "http://", 7) != 0) ||
        strpbrk(url, "\"'`$\\ ;&|<>")) {
        return -1;
    }
    char cmd[1200];
#if defined(_WIN32)
    snprintf(cmd, sizeof cmd, "start \"\" \"%s\"", url);
#elif defined(__APPLE__)
    snprintf(cmd, sizeof cmd, "open \"%s\"", url);
#else
    snprintf(cmd, sizeof cmd, "xdg-open \"%s\" >/dev/null 2>&1 &", url);
#endif
    /* D3 (docs/coding-standard.md): the address is checked above for shell characters */
    return system(cmd) == 0 ? 0 : -1; // NOLINT(cert-env33-c)
}

/* ------------------------------------------------------------------ the model */

/* MI_HEAD: a dim caption that names the group of items under it (not selectable) */
typedef enum MiKind { MI_ACTION = 0, MI_CHECK, MI_RADIO, MI_SUB, MI_SEP, MI_HEAD } MiKind;

/* Rows that are not commands: separators and group captions. */
static int inert(MiKind k) {
    return k == MI_SEP || k == MI_HEAD;
}

typedef struct MItem {
    MiKind kind;
    int id; /* action id, or the submenu id for MI_SUB */
    int enabled, checked;
    char label[96];
    char key[24];
    const char *cap; /* the capability it belongs to (NULL: every project's) */
} MItem;

#define MAX_ITEMS 40
typedef struct MList {
    MItem it[MAX_ITEMS];
    int n;
} MList;

enum {
    M_NONE = 0,
    M_NEW,
    M_OPEN,
    M_RELOAD,
    M_SAVE,
    M_SAVE_AS,
    M_EXP_FIELDS,
    M_EXP_SCENE,
    M_EXP_PROBES,
    M_EXP_TOUCHSTONE,
    M_EXP_SP_CSV,
    M_EXP_FF,
    M_EXP_SHOT,
    M_WELCOME,
    M_QUIT,
    M_UNDO,
    M_REDO,
    M_DUPLICATE,
    M_DELETE,
    M_APPLY,
    M_REVERT,
    M_FIX_ALL,
    M_RUN,
    M_STEP,
    M_RESET,
    M_SWEEP,
    M_AUTO_SPEED,
    M_VIEW_SLICE,
    M_VIEW_3D,
    M_VIEW_FF,
    M_VIEW_SP,
    M_VIEW_PHOTONS,
    M_EXP_PHOTONS,
    M_AUTO_RANGE,
    M_LOG_SCALE,
    M_MATERIALS,
    M_PML,
    M_EFFECTS,
    M_SMOOTH,
    M_PANEL_SCENE,
    M_PANEL_SIM,
    M_PANEL_LOG,
    M_FOCUS,
    M_FULLSCREEN,
    M_RESET_LAYOUT,
    M_FIT,
    M_SCROLL_ZOOM,
    M_UI_LARGER,
    M_UI_SMALLER,
    M_UI_ACTUAL,
    M_PREV_SLICE,
    M_NEXT_SLICE,
    M_AGENT_LINK,
    M_AGENT_CARD,
    M_AGENT_COPY,
    M_SHORTCUTS,
    M_DOCS,
    M_VALIDATION,
    M_ABOUT,
    M_PALETTE,
    M_RENAME,
    M_HIDE,
    M_ISOLATE,
    M_SHOW_ALL,
    M_PROBE_AT,
    M_SLICE_SEL,
    M_SLICE_CROSS,
    M_COPY_VALUE,
    M_COPY_PROBES,
    M_TL_START,
    M_TL_PLANE,
    M_TL_LIVE,
    M_TL_IN, /* the loop and markers, at the frame on screen */
    M_TL_OUT,
    M_TL_CLEAR_IN,
    M_TL_CLEAR_OUT,
    M_TL_CLEAR_LOOP,
    M_TL_MARK_ADD,
    M_TL_MARK_REMOVE,
    M_TL_MARK_PREV,
    M_TL_MARK_NEXT,
    M_TL_MARK_CLEAR,
    M_LOG_COPY_LINE,
    M_LOG_COPY_ALL,
    M_LOG_CLEAR,
    M_COLLAPSE_SCENE, /* + 0 Scene, 1 Simulation, 2 the log */
    M_COLLAPSE_SIM,
    M_COLLAPSE_LOG,
    M_SETTINGS,
    M_WIN_SCENE,
    M_WIN_SIM,
    M_WIN_LOG,
    M_WIN_DOCK,
    M_VIEW_SOUND,
    M_WORLD_RUN,
    M_WORLD_BUILD,
    M_EXP_SOUND_CSV,
    M_EXP_SOUND_WAV,
    M_EXP_SOUND_ROOM,
    M_SOUND_SHOW0, /* + 0 both, 1 the pressure over time, 2 the spectrum */
    M_SOUND_SHOW1,
    M_SOUND_SHOW2,
    M_SOUND_DB,
    M_VIEW_FLOW,
    M_EXP_FLOW,
    M_FLOW_ARROWS,
    M_FLOW_RANGE_AUTO,
    M_VIEW_STRUCT,
    M_EXP_STRUCT,
    M_STRUCT_DEFORMED,
    M_STRUCT_MAG_AUTO,
    M_STRUCT_RANGE_AUTO,
    M_ORTHO,       /* the 3D view: orthographic */
    M_FRAME_SEL,   /* ... frame the selection */
    M_GRID3D,      /* ... the ground grid */
    M_LAYOUT_SAVE, /* Layout > Save current layout */
    M_CAPS_PAGE,   /* File > Project capabilities…: the project home's Capabilities page */
    M_NEW_PROJECT, /* File > New project…: "What are you making?" */
    M_NEW_SKETCH,  /* Insert > New sketch: on XY, opened in the Sketch view (Modelling) */
    M_ACTIONS_END, /* the actions above stay below every range (a static check below) */
    /* ranges */
    M_RECENT0 = 180,
    M_EXAMPLE0 = 200,
    M_ADD0 = 300,
    M_SPF0 = 400,
    M_PLANE0 = 500,
    M_COMP0 = 600,
    M_CMAP0 = 700,
    M_FIX0 = 800,
    M_PART0 = 900,         /* particles: 900 show, 901 - 903, 907 - 909 and 920 - 921 colour,
                            * 904 - 906 frame, 910 + k slab */
    M_VOL0 = 1000,         /* volume: + mode, 10 + threshold, 20 + opacity, 30 + iso, 40 second
                            * level, 50 + quality */
    M_WINVIEW0 = 1100,     /* a new view window showing view mode + k */
    M_WINFOCUS0 = 1200,    /* bring view window k to the front */
    M_WINMAIN = 1300,      /* bring the main window to the front */
    M_DOCK = 1301,         /* a panel window: put the panel back in the main window */
    M_SOUND_PROBE0 = 1400, /* the Sound view shows probe k */
    M_FLOW_QTY0 = 1500,    /* the Flow view shows quantity k */
    M_FLOW_AXIS0 = 1600,   /* the Flow view's plane: + 0 x, 1 y, 2 z, 3 the thinnest */
    M_STRUCT_QTY0 = 1700,  /* the Structures view shows quantity k */
    M_STRUCT_AXIS0 = 1800, /* the Structures view's plane: + 0 x, 1 y, 2 z, 3 the thinnest */
    M_STRUCT_MODE0 = 1900, /* the Structures view shows mode k + 1 (the scene's mode_shown) */
    M_TL_MARKER0 = 2000,   /* the timeline shows marker k (Go to marker) */
    M_LOOK0 = 2100,        /* the 3D view looks from side k (0..5: +x, -x, +y, -y, +z, -z) */
    M_CAP0 = 2200,         /* File > Capabilities: turn capability k (registry index) on or off */
    M_TOOL0 = 3000,        /* the command search: pick tool k (operator registry index) */
    M_LAYOUT0 = 3600,      /* Layout: preset k */
    M_ULAYOUT0 = 3700,     /* Layout: the person's layout k */
    M_ULAYOUT_RM0 = 3800   /* Layout > Remove: the person's layout k */
};
/* before 1.13 the actions ran past 100 into the Open recent range, so View > Flow, Structures
 * and the 3D view's items did nothing from the menus */
_Static_assert(M_ACTIONS_END <= M_RECENT0, "menu actions overlap the Open recent range");

enum {
    SUB_RECENT = 1,
    SUB_EXAMPLES,
    SUB_EXPORT,
    SUB_FIXES,
    SUB_SPEED,
    SUB_PLANE,
    SUB_FIELD,
    SUB_CMAP,
    SUB_PARTICLES,
    SUB_VOLUME,
    SUB_INSERT, /* the Insert menu as a submenu (context menus) */
    SUB_COLLAPSE,
    SUB_LOG,
    SUB_NEWVIEW,
    SUB_WINDOWS,
    SUB_TL_LOOP,    /* Simulation > Loop and markers */
    SUB_TL_MARKERS, /* ... > Go to marker */
    SUB_LOOK,       /* View > Look from: the 3D view's six sides */
    SUB_CAPS,       /* File > Capabilities: the project's capabilities */
    SUB_LAYOUT_RM   /* Layout > Remove: the person's own layouts */
};

static float g_scroll_main, g_scroll_sub; /* px the open menu and submenu are scrolled */
static int g_scroll_sub_at = -1;          /* item whose submenu g_scroll_sub belongs to */

/* Every title starts with its own letter: Alt + that letter opens it. */
static const char *const k_titles[] = {"File",   "Edit",    "Insert", "Simulation", "View",
                                       "Layout", "Display", "Agent",  "Help"};
enum {
    MENU_FILE = 0,
    MENU_EDIT,
    MENU_INSERT,
    MENU_SIM,
    MENU_VIEW,
    MENU_LAYOUT, /* workspaces as layout presets (DESIGN.md "One tool, not a bundle", C.1) */
    MENU_DISPLAY,
    MENU_AGENT,
    MENU_HELP
};
#define N_MENUS ((int)(sizeof k_titles / sizeof k_titles[0]))
/* the context menu (right click): opened by the pointer, with no title in the bar */
#define MENU_CONTEXT N_MENUS

static const int k_spf[] = {1, 2, 5, 10, 20, 50, 100, 200, 500, 1000};
#define N_SPF ((int)(sizeof k_spf / sizeof k_spf[0]))

static const char *const k_add_items[] = {"Box",
                                          "Sphere",
                                          "Cylinder",
                                          "Thin wire",
                                          "Sheet",
                                          "Point source",
                                          "Probe",
                                          "Material",
                                          "Mesh (STL)\xe2\x80\xa6",
                                          "Particle species",
                                          "Particle beam",
                                          "Plasma",
                                          "Cathode (emission)",
                                          "Plane wave",
                                          "Port",
                                          "Field monitor",
                                          "Photon detector",
                                          "Far-field box"};
static const int k_add_kind[] = {HEM_ADD_BOX,
                                 HEM_ADD_SPHERE,
                                 HEM_ADD_CYLINDER,
                                 HEM_ADD_WIRE,
                                 HEM_ADD_SHEET,
                                 HEM_ADD_SOURCE,
                                 HEM_ADD_PROBE,
                                 HEM_ADD_MATERIAL,
                                 -1,
                                 HEM_ADD_SPECIES,
                                 HEM_ADD_BEAM,
                                 HEM_ADD_PLASMA,
                                 HEM_ADD_EMISSION,
                                 HEM_ADD_PLANE_WAVE,
                                 HEM_ADD_PORT,
                                 HEM_ADD_MONITOR,
                                 HEM_ADD_PHOTON_DETECTOR,
                                 HEM_ADD_FAR_FIELD};

/* The Insert menu: groups of k_add_items, each under a caption (-1 ends a group). */
static const char *const k_insert_heads[] = {"Geometry", "Sources", "Measurement", "Materials",
                                             "Charged particles"};
static const int k_insert_groups[] = {0, 1,  2,  3,  4,  8, -1, 5, 13, 14, -1,
                                      6, 15, 16, 17, -1, 7, -1, 9, 10, 11, 12};
/* ... and last, the Design group (Modelling): New sketch */
static const char k_insert_design[] = "Design";
static const char k_new_sketch[] = "New sketch";

static const int k_slab[] = {1, 2, 4, 8, 0}; /* cells across the slab; 0 all */
#define N_SLAB ((int)(sizeof k_slab / sizeof k_slab[0]))

static const char *const k_vol_mode[4] = {"Off", "Cloud", "Isosurface", "Cloud and isosurface"};
static const float k_vol_threshold[4] = {0.2f, 0.35f, 0.5f, 0.65f};
static const float k_vol_opacity[4] = {0.05f, 0.12f, 0.25f, 0.5f};
static const float k_vol_iso[5] = {6.0f, 12.0f, 20.0f, 30.0f, 40.0f};
static const char *const k_vol_quality[3] = {"Fast", "Balanced", "Fine"};

static const char *const k_comp[8] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz", "|E|", "|H|"};
static const char *const k_cmap[HEM_CMAP_COUNT] = {"Auto", "Night vision", "Diverging", "Viridis",
                                                   "Cividis"};

/* The capability a menu item belongs to (DESIGN.md "One tool, not a bundle", rule A.1): an item
 * of a capability that is off leaves no trace in the menus. NULL: every project has it. */
static const char *item_cap(MiKind kind, int id) {
    if (kind == MI_HEAD || kind == MI_SEP) {
        return NULL;
    }
    if (kind == MI_SUB) {
        return id == SUB_PARTICLES ? "physics.particles" : id == SUB_FIELD ? "physics.em" : NULL;
    }
    switch (id) {
    case M_VIEW_FF:
    case M_VIEW_SP:
    case M_EXP_TOUCHSTONE:
    case M_EXP_SP_CSV:
    case M_EXP_FF:
    case M_EXP_PROBES:
    case M_COPY_PROBES:
    case M_PROBE_AT:
    case M_SWEEP:
    case M_PML:
        return "physics.em";
    case M_NEW_SKETCH:
        return "modelling";
    case M_VIEW_PHOTONS:
    case M_EXP_PHOTONS:
        return "physics.particles";
    case M_VIEW_SOUND:
    case M_EXP_SOUND_CSV:
    case M_EXP_SOUND_WAV:
    case M_EXP_SOUND_ROOM:
    case M_SOUND_SHOW0:
    case M_SOUND_SHOW1:
    case M_SOUND_SHOW2:
    case M_SOUND_DB:
        return "physics.acoustics";
    case M_VIEW_FLOW:
    case M_EXP_FLOW:
    case M_FLOW_ARROWS:
    case M_FLOW_RANGE_AUTO:
        return "physics.fluid";
    case M_VIEW_STRUCT:
    case M_EXP_STRUCT:
    case M_STRUCT_DEFORMED:
    case M_STRUCT_MAG_AUTO:
    case M_STRUCT_RANGE_AUTO:
        return "physics.structures";
    default:
        break;
    }
    const int n_add = (int)(sizeof k_add_kind / sizeof k_add_kind[0]);
    if (id >= M_ADD0 && id < M_ADD0 + n_add) {
        const char *c = hem_add_kind_capability(k_add_kind[id - M_ADD0]);
        return strcmp(c, "core") == 0 ? NULL : c;
    }
    if (id >= M_WINVIEW0 && id < M_WINVIEW0 + 8) {
        const char *c = hem_view_mode_capability(id - M_WINVIEW0);
        return strcmp(c, "core") == 0 ? NULL : c;
    }
    if (id >= M_COMP0 && id < M_COMP0 + 8) {
        return "physics.em";
    }
    if (id >= M_PART0 && id < M_PART0 + 100) {
        return "physics.particles";
    }
    if (id >= M_SOUND_PROBE0 && id < M_SOUND_PROBE0 + 100) {
        return "physics.acoustics";
    }
    if (id >= M_FLOW_QTY0 && id < M_FLOW_AXIS0 + 100) {
        return "physics.fluid";
    }
    if (id >= M_STRUCT_QTY0 && id < M_STRUCT_MODE0 + 100) {
        return "physics.structures";
    }
    return NULL;
}

/* While set, items of capabilities that are off stay in the lists, marked by their `cap`
 * (hem_menu_commands_all: the command search lists them dimmed). */
static int g_keep_off;

/* Take out what belongs to a capability that is off, then the captions left with nothing under
 * them and the separators left doubled or at an end. */
static void hide_off(const App *app, MList *l) {
    int w = 0;
    for (int i = 0; i < l->n; ++i) {
        const MItem *it = &l->it[i];
        if (!g_keep_off && it->cap && !hem_app_cap_on(app, it->cap)) {
            continue;
        }
        l->it[w++] = *it;
    }
    l->n = w;
    w = 0;
    for (int i = 0; i < l->n; ++i) {
        const MItem *it = &l->it[i];
        if (it->kind == MI_HEAD) {
            int j = i + 1;
            while (j < l->n && !inert(l->it[j].kind)) {
                ++j;
            }
            if (j == i + 1) {
                continue; /* a caption with nothing under it */
            }
        }
        if (it->kind == MI_SEP && (w == 0 || l->it[w - 1].kind == MI_SEP || i == l->n - 1)) {
            continue;
        }
        l->it[w++] = *it;
    }
    while (w > 0 && l->it[w - 1].kind == MI_SEP) {
        --w;
    }
    l->n = w;
}

static MItem *add(MList *l, MiKind kind, int id, const char *label, const char *key, int enabled,
                  int checked) {
    if (l->n >= MAX_ITEMS) {
        return NULL;
    }
    MItem *it = &l->it[l->n++];
    memset(it, 0, sizeof *it);
    it->kind = kind;
    it->id = id;
    it->enabled = enabled;
    it->checked = checked;
    hem_utf8_copy(it->label, sizeof it->label, label ? label : ""); /* long file names */
    snprintf(it->key, sizeof it->key, "%s", key ? key : "");
    it->cap = item_cap(kind, id);
    return it;
}

static void sep(MList *l) {
    add(l, MI_SEP, 0, "", "", 0, 0);
}

static const char *base_name(const char *p) {
    const char *b = p;
    for (; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            b = p + 1;
        }
    }
    return b;
}

static int any_fix(const App *app) {
    for (int i = 0; i < app->checks.n; ++i) {
        if (app->checks.items[i].fix != HEM_FIX_NONE) {
            return 1;
        }
    }
    return 0;
}

/* The Insert menu's rows: everything a scene holds, grouped by what it is. */
static void insert_items(const App *app, MList *l) {
    const int ok = app->sim.has_scene && !app->sim.sweep_active;
    const int nheads = (int)(sizeof k_insert_heads / sizeof k_insert_heads[0]);
    int head = 0;
    add(l, MI_HEAD, 0, k_insert_heads[head++], "", 0, 0);
    for (int i = 0; i < (int)(sizeof k_insert_groups / sizeof k_insert_groups[0]); ++i) {
        const int k = k_insert_groups[i];
        if (k >= 0) {
            add(l, MI_ACTION, M_ADD0 + k, k_add_items[k], "", ok, 0);
            if (k_add_kind[k] == HEM_ADD_PROBE) { /* where the pointer was on the slice */
                add(l, MI_ACTION, M_PROBE_AT, "Probe at the pointer", "",
                    ok && app->w->point_valid && app->sim.has_setup, 0);
            }
        } else if (head < nheads) {
            add(l, MI_HEAD, 0, k_insert_heads[head++], "", 0, 0);
        }
    }
    add(l, MI_HEAD, 0, k_insert_design, "", 0, 0);
    add(l, MI_ACTION, M_NEW_SKETCH, k_new_sketch, "", ok, 0);
}

/* Rows shared by the menus and the context menus, so both offer a command the same way. */
static int object_selected(const App *app) {
    return app->sim.has_scene && app->sel_kind == HEM_SEL_OBJECT && app->sel_index >= 0 &&
           app->sel_index < app->sim.scene.n_shapes;
}

static void add_selection_rows(App *app, MList *l) {
    const int ok = app->sim.has_scene && !app->sim.sweep_active;
    add(l, MI_ACTION, M_DUPLICATE, "Duplicate", MOD "D", ok && hem_sel_can_duplicate(app->sel_kind),
        0);
    add(l, MI_ACTION, M_DELETE, "Delete", "Delete", ok && hem_sel_can_delete(app->sel_kind), 0);
    add(l, MI_ACTION, M_RENAME, "Rename", "F2", hem_app_can_rename(app), 0);
}

static void add_visibility_rows(App *app, MList *l) {
    const int obj = object_selected(app);
    add(l, MI_CHECK, M_HIDE, "Hide", "H", obj, obj && hem_app_object_hidden(app, app->sel_index));
    add(l, MI_ACTION, M_ISOLATE, "Isolate", "I", obj, 0);
    add(l, MI_ACTION, M_SHOW_ALL, "Show all", "", hem_app_hidden_count(app) > 0, 0);
}

static int point_ok(const App *app) {
    return app->w->point_valid && app->sim.has_setup && app->w->view_mode == 0;
}

static void add_slice_rows(App *app, MList *l) {
    double c[3];
    add(l, MI_ACTION, M_SLICE_SEL, "Slice through the selection", "",
        app->sim.has_setup && hem_app_selection_centre(app, c), 0);
    add(l, MI_ACTION, M_SLICE_CROSS, "Cut across here", "", point_ok(app), 0);
}

static void add_copy_rows(App *app, MList *l) {
    const HemSim *sim = &app->sim;
    add(l, MI_ACTION, M_COPY_VALUE, "Copy value at the pointer", "",
        point_ok(app) && app->w->point_value_valid, 0);
    add(l, MI_ACTION, M_COPY_PROBES, "Copy probe values", "",
        sim->has_setup && sim->setup.nprobe > 0 && sim->probe_upto > 0, 0);
}

static void add_timeline_rows(App *app, MList *l) {
    add(l, MI_ACTION, M_TL_START, "Replay from the start", "", app->tl.count > 0, 0);
    add(l, MI_ACTION, M_TL_LIVE, "Back to live", "Esc", app->tl.reviewing, 0);
    add(l, MI_ACTION, M_TL_PLANE, "Show recorded plane", "", hem_app_off_recorded_plane(app), 0);
}

/* The loop and the markers (DESIGN.md, "Timeline"): in the Simulation menu's Loop and markers,
 * the timeline's context menu and the bar's Loop and markers button. */
static void add_loop_rows(App *app, MList *l, int with_markers_sub) {
    const HemTimeline *tl = &app->tl;
    const int rec = tl->count > 1;
    const int at = hem_timeline_at(tl);
    const HemTlMarks *m = &tl->marks;
    add(l, MI_ACTION, M_TL_IN, "Set loop in", "I", rec, 0);
    add(l, MI_ACTION, M_TL_OUT, "Set loop out", "O", rec, 0);
    add(l, MI_ACTION, M_TL_CLEAR_IN, "Clear loop in", "Shift+I", rec && m->has_in, 0);
    add(l, MI_ACTION, M_TL_CLEAR_OUT, "Clear loop out", "Shift+O", rec && m->has_out, 0);
    add(l, MI_ACTION, M_TL_CLEAR_LOOP, "Clear loop", "", rec && hem_tl_loop_on(m), 0);
    sep(l);
    const int here = rec && at >= 0 && hem_tl_marker_at(m, tl->step[at]);
    add(l, MI_ACTION, M_TL_MARK_ADD, "Add marker", "M", rec && !here && m->n < HEM_TL_MAX_MARKERS,
        0);
    add(l, MI_ACTION, M_TL_MARK_REMOVE, "Remove marker", "Shift+M", here, 0);
    uint32_t to;
    add(l, MI_ACTION, M_TL_MARK_PREV, "Previous marker", "Up",
        rec && at >= 0 && hem_tl_marker_near(m, tl->step[at], -1, &to), 0);
    add(l, MI_ACTION, M_TL_MARK_NEXT, "Next marker", "Down",
        rec && at >= 0 && hem_tl_marker_near(m, tl->step[at], 1, &to), 0);
    if (with_markers_sub) {
        add(l, MI_SUB, SUB_TL_MARKERS, "Go to marker", "", rec && m->n > 0, 0);
    }
    add(l, MI_ACTION, M_TL_MARK_CLEAR, "Clear markers", "", rec && m->n > 0, 0);
}

static void add_log_rows(App *app, MList *l) {
    add(l, MI_ACTION, M_LOG_COPY_LINE, "Copy line", "", app->log_view.count > 0, 0);
    add(l, MI_ACTION, M_LOG_COPY_ALL, "Copy all", "", app->log_view.count > 0, 0);
    add(l, MI_ACTION, M_LOG_CLEAR, "Clear", "", app->log_view.count > 0, 0);
}

/* Collapse panel `which` (0 Scene, 1 Simulation, 2 the log): checked while collapsed. */
static void add_collapse_row(App *app, MList *l, int which) {
    static const char *const names[3] = {"Scene panel", "Simulation panel", "Log"};
    const HemLayout *L = app->w->layout;
    const int cur = which == 0 ? L->left : (which == 1 ? L->right : L->log);
    add(l, MI_CHECK, M_COLLAPSE_SCENE + which, names[which], "", 1, cur == HEM_PANEL_COLLAPSED);
}

static void add_layout_rows(App *app, MList *l) {
    add(l, MI_CHECK, M_PANEL_SCENE, "Scene panel", MOD "1", 1,
        app->w->layout->left != HEM_PANEL_HIDDEN);
    add(l, MI_CHECK, M_PANEL_SIM, "Simulation panel", MOD "2", 1,
        app->w->layout->right != HEM_PANEL_HIDDEN);
    add(l, MI_CHECK, M_PANEL_LOG, "Log", MOD "3", 1, app->w->layout->log != HEM_PANEL_HIDDEN);
    add(l, MI_CHECK, M_FOCUS, "Focus on the working area", MOD "Shift+F", 1, app->focus);
    add(l, MI_ACTION, M_RESET_LAYOUT, "Reset layout", "", 1, 0);
    add(l, MI_CHECK, M_FULLSCREEN, "Full screen", KEY_FULLSCREEN, 1, app->fullscreen);
}

/* The context menu of the place that was right-clicked (app->ctx_where): a few commands of
 * the menus, with the same ids, names and shortcuts. */
static int inside(HemRect r, float x, float y);

static void context_items(App *app, MList *l) {
    const HemSim *sim = &app->sim;
    const int scene = sim->has_scene, locked = sim->sweep_active;
    switch (app->ctx_where) {
    case HEM_CTX_VIEW:
    case HEM_CTX_TREE: {
        const int tree = app->ctx_where == HEM_CTX_TREE;
        if (scene && hem_sel_item(app->sel_kind) >= 0) { /* the selection */
            add_selection_rows(app, l);
        }
        if (object_selected(app)) {
            add(l, MI_CHECK, M_HIDE, "Hide", "H", 1, hem_app_object_hidden(app, app->sel_index));
            add(l, MI_ACTION, M_ISOLATE, "Isolate", "I", 1, 0);
        }
        if (hem_app_hidden_count(app) > 0) {
            add(l, MI_ACTION, M_SHOW_ALL, "Show all", "", 1, 0);
        }
        if (l->n > 0) {
            sep(l);
        }
        if (!tree && point_ok(app)) { /* at the point that was clicked on the slice */
            add(l, MI_ACTION, M_PROBE_AT, "Probe at the pointer", "", scene && !locked, 0);
            add(l, MI_ACTION, M_SLICE_CROSS, "Cut across here", "", 1, 0);
            add(l, MI_ACTION, M_COPY_VALUE, "Copy value at the pointer", "",
                app->w->point_value_valid, 0);
        }
        double c[3];
        if ((tree || app->w->view_mode == 3) && sim->has_setup &&
            hem_app_selection_centre(app, c)) {
            add(l, MI_ACTION, M_SLICE_SEL, "Slice through the selection", "", 1, 0);
        }
        add(l, MI_SUB, SUB_INSERT, "Insert", "", scene && !locked, 0);
        add(l, MI_ACTION, M_FIT, "Fit view", "F", 1, 0);
        if (tree) {
            break;
        }
        add(l, MI_HEAD, 0, "Working area", "", 0, 0);
        add(l, MI_RADIO, M_VIEW_SLICE, "Slice", "", 1, app->w->view_mode == 0);
        add(l, MI_RADIO, M_VIEW_3D, "3D", "V", 1, app->w->view_mode == 3);
        if (app->w->view_mode == 0) {
            add(l, MI_HEAD, 0, "Field", "", 0, 0);
            add(l, MI_SUB, SUB_PLANE, "Plane", "", 1, 0);
            add(l, MI_SUB, SUB_FIELD, "Component", "", 1, 0);
            add(l, MI_SUB, SUB_CMAP, "Colour map", "", 1, 0);
            add(l, MI_CHECK, M_AUTO_RANGE, "Auto range", "", 1, app->w->view.auto_range);
            add(l, MI_CHECK, M_LOG_SCALE, "Log scale", "", 1, app->w->view.log_scale);
        } else if (app->w->view_mode == 3) {
            add(l, MI_HEAD, 0, "Display", "", 0, 0);
            add(l, MI_SUB, SUB_VOLUME, "Volume (3D)", "", 1, 0);
            add(l, MI_SUB, SUB_PARTICLES, "Particles", "", 1, 0);
        }
        break;
    }
    case HEM_CTX_PLOT: {
        /* the probe plot, or a results view (far field, S-parameters, photons) */
        const int mode = inside(app->w->r_view, app->ctx_x, app->ctx_y) ? app->w->view_mode : -1;
        if (mode < 0) {
            add(l, MI_ACTION, M_COPY_PROBES, "Copy probe values", "",
                sim->has_setup && sim->setup.nprobe > 0 && sim->probe_upto > 0, 0);
        }
        add(l, MI_HEAD, 0, "Export", "", 0, 0);
        if (mode < 0) {
            add(l, MI_ACTION, M_EXP_PROBES, "Probe signals (.csv)", "",
                sim->has_setup && sim->setup.nprobe > 0, 0);
        }
        if (mode < 0 || mode == 2) {
            add(l, MI_ACTION, M_EXP_SP_CSV, "S-parameters (.csv)", "", sim->sp_ready, 0);
        }
        if (mode == 2) {
            add(l, MI_ACTION, M_EXP_TOUCHSTONE, "S-parameters (Touchstone)", "", sim->sp_ready, 0);
        }
        if (mode < 0 || mode == 1) {
            add(l, MI_ACTION, M_EXP_FF, "Far field (.csv)", "", sim->ff_ready, 0);
        }
        if (mode == 4) {
            add(l, MI_ACTION, M_EXP_PHOTONS, "Photons (.csv)", "", app->pv.n > 0, 0);
        }
        if (mode == 5) {
            const char *names[16];
            const int np = hem_sound_probes(app, names, 16);
            add(l, MI_ACTION, M_EXP_SOUND_CSV, "Sound at the probe (.csv)", "", np > 0, 0);
            add(l, MI_ACTION, M_EXP_SOUND_WAV, "What the probe hears (.wav)", "", np > 0, 0);
            add(l, MI_ACTION, M_EXP_SOUND_ROOM, "Room acoustics (.csv)", "", np > 0, 0);
            if (np > 0) {
                add(l, MI_HEAD, 0, "Probe", "", 0, 0);
                for (int k = 0; k < np && k < 16; ++k) {
                    add(l, MI_RADIO, M_SOUND_PROBE0 + k, names[k], "", 1, app->sv.probe == k);
                }
            }
            add(l, MI_HEAD, 0, "Show", "", 0, 0);
            add(l, MI_RADIO, M_SOUND_SHOW0, "Pressure and spectrum", "", 1, app->sv.show == 0);
            add(l, MI_RADIO, M_SOUND_SHOW1, "Pressure over time", "", 1, app->sv.show == 1);
            add(l, MI_RADIO, M_SOUND_SHOW2, "Spectrum", "", 1, app->sv.show == 2);
            add(l, MI_CHECK, M_SOUND_DB, "Pressure in dB", "", 1, app->sv.log_time);
            add(l, MI_HEAD, 0, "World", "", 0, 0);
            add(l, MI_ACTION, M_WORLD_RUN,
                app->world.state == HEM_WR_RUNNING ? "Pause world" : "Run world", "",
                app->sim.has_scene, 0);
            add(l, MI_ACTION, M_WORLD_BUILD, "Rebuild world", "", app->sim.has_scene, 0);
        }
        if (mode == 6) {
            const char *keys[HEM_FV_QTY_MAX], *labels[HEM_FV_QTY_MAX];
            const int nq = hem_flow_quantities(app, keys, labels, HEM_FV_QTY_MAX);
            add(l, MI_ACTION, M_EXP_FLOW, "Flow plane (.csv)", "", nq > 0, 0);
            if (nq > 0) {
                add(l, MI_HEAD, 0, "Show", "", 0, 0);
                for (int k = 0; k < nq; ++k) {
                    add(l, MI_RADIO, M_FLOW_QTY0 + k, labels[k], "", 1,
                        strcmp(app->fv.quantity, keys[k]) == 0);
                }
            }
            add(l, MI_CHECK, M_FLOW_ARROWS, "Velocity arrows", "", 1, app->fv.arrows);
            add(l, MI_ACTION, M_FLOW_RANGE_AUTO, "Automatic colour range", "",
                app->fv.range[1] > app->fv.range[0], 0);
            add(l, MI_HEAD, 0, "Plane", "", 0, 0);
            add(l, MI_RADIO, M_FLOW_AXIS0 + 3, "Thinnest axis (2D runs)", "", 1, app->fv.axis < 0);
            add(l, MI_RADIO, M_FLOW_AXIS0 + 0, "Across x", "", 1, app->fv.axis == 0);
            add(l, MI_RADIO, M_FLOW_AXIS0 + 1, "Across y", "", 1, app->fv.axis == 1);
            add(l, MI_RADIO, M_FLOW_AXIS0 + 2, "Across z", "", 1, app->fv.axis == 2);
            add(l, MI_HEAD, 0, "World", "", 0, 0);
            add(l, MI_ACTION, M_WORLD_RUN,
                app->world.state == HEM_WR_RUNNING ? "Pause world" : "Run world", "",
                app->sim.has_scene, 0);
            add(l, MI_ACTION, M_WORLD_BUILD, "Rebuild world", "", app->sim.has_scene, 0);
        }
        if (mode == 7) {
            void *st = hem_struct_module_state(app);
            add(l, MI_ACTION, M_EXP_STRUCT, "Structures plane (.csv)", "", st != NULL, 0);
            add(l, MI_HEAD, 0, "Show", "", 0, 0);
            for (int k = 0; k < hem_struct_qty_count(); ++k) {
                add(l, MI_RADIO, M_STRUCT_QTY0 + k, hem_struct_qty(k)->label, "", 1,
                    strcmp(app->stv.quantity, hem_struct_qty(k)->key) == 0);
            }
            add(l, MI_CHECK, M_STRUCT_DEFORMED, "Deformed shape", "", 1, app->stv.deformed);
            add(l, MI_ACTION, M_STRUCT_MAG_AUTO, "Automatic deformation scale", "",
                app->stv.magnification > 0.0, 0);
            add(l, MI_ACTION, M_STRUCT_RANGE_AUTO, "Automatic colour range", "",
                app->stv.range[1] > app->stv.range[0], 0);
            add(l, MI_HEAD, 0, "Plane", "", 0, 0);
            add(l, MI_RADIO, M_STRUCT_AXIS0 + 3, "Thinnest axis", "", 1, app->stv.axis < 0);
            add(l, MI_RADIO, M_STRUCT_AXIS0 + 0, "Across x", "", 1, app->stv.axis == 0);
            add(l, MI_RADIO, M_STRUCT_AXIS0 + 1, "Across y", "", 1, app->stv.axis == 1);
            add(l, MI_RADIO, M_STRUCT_AXIS0 + 2, "Across z", "", 1, app->stv.axis == 2);
            int nm = 0;
            const double *f = st ? sm_module_frequencies(st, &nm) : NULL;
            if (f && nm > 0) {
                const int shown = sm_module_config(st)->mode_shown;
                add(l, MI_HEAD, 0, "Mode shown", "", 0, 0);
                for (int k = 0; k < nm && k < HEM_STV_MODES; ++k) {
                    char fr[32], label[64];
                    hem_format_si(f[k], "Hz", 4, 0, fr, sizeof fr);
                    snprintf(label, sizeof label, "Mode %d  \xc2\xb7  %s", k + 1, fr);
                    add(l, MI_RADIO, M_STRUCT_MODE0 + k, label, "", 1, shown == k + 1);
                }
            }
            add(l, MI_HEAD, 0, "World", "", 0, 0);
            add(l, MI_ACTION, M_WORLD_RUN,
                app->world.state == HEM_WR_RUNNING ? "Pause world" : "Run world", "",
                app->sim.has_scene, 0);
            add(l, MI_ACTION, M_WORLD_BUILD, "Rebuild world", "", app->sim.has_scene, 0);
        }
        if (mode >= 0) {
            add(l, MI_HEAD, 0, "Working area", "", 0, 0);
            add(l, MI_RADIO, M_VIEW_SLICE, "Slice", "", 1, mode == 0);
            add(l, MI_RADIO, M_VIEW_3D, "3D", "V", 1, mode == 3);
            add(l, MI_RADIO, M_VIEW_FF, "Far field", "", 1, mode == 1);
            add(l, MI_RADIO, M_VIEW_SP, "S-parameters", "", 1, mode == 2);
            add(l, MI_RADIO, M_VIEW_PHOTONS, "Photons", "", 1, mode == 4);
            add(l, MI_RADIO, M_VIEW_SOUND, "Sound", "", 1, mode == 5);
            add(l, MI_RADIO, M_VIEW_FLOW, "Flow", "", 1, mode == 6);
            add(l, MI_RADIO, M_VIEW_STRUCT, "Structures", "", 1, mode == 7);
        }
        break;
    }
    case HEM_CTX_TIMELINE: {
        const int running = sim->state == HEM_SIM_RUNNING;
        add(l, MI_ACTION, M_RUN, running ? "Pause" : "Run", "Space", scene, 0);
        add(l, MI_ACTION, M_STEP, "Step once", ".", scene && !running, 0);
        add(l, MI_ACTION, M_RESET, "Reset fields", "R", sim->has_setup, 0);
        sep(l);
        add_timeline_rows(app, l);
        sep(l);
        add_loop_rows(app, l, 1);
        break;
    }
    case HEM_CTX_LOG:
        add_log_rows(app, l);
        if (app->win_index > 0) {
            sep(l);
            add(l, MI_ACTION, M_DOCK, "Put back in the main window", "", 1, 0);
            break;
        }
        add(l, MI_HEAD, 0, "Collapse", "", 0, 0);
        add_collapse_row(app, l, 2);
        add(l, MI_HEAD, 0, "Panels", "", 0, 0);
        add_layout_rows(app, l);
        break;
    default: /* the side panels: the layout */
        if (app->win_index > 0) {
            add(l, MI_ACTION, M_DOCK, "Put back in the main window", "", 1, 0);
            break;
        }
        add(l, MI_HEAD, 0, "Collapse", "", 0, 0);
        add_collapse_row(app, l, app->ctx_panel == 1 ? 1 : 0);
        add(l, MI_HEAD, 0, "Panels", "", 0, 0);
        add_layout_rows(app, l);
        break;
    }
}

/* The open view window of `kind`, or -1. */
static int window_of(const App *app, HemWinKind kind) {
    for (int i = 0; i < app->n_wins; ++i) {
        if (app->wins[i] && app->wins[i]->kind == kind) {
            return i;
        }
    }
    return -1;
}

static void menu_items_raw(App *app, int menu, MList *l) {
    const HemSim *sim = &app->sim;
    const int scene = sim->has_scene, locked = sim->sweep_active;
    l->n = 0;
    switch (menu) {
    case MENU_FILE:
        add(l, MI_ACTION, M_NEW, "New scene", MOD "N", 1, 0);
        add(l, MI_ACTION, M_NEW_PROJECT, "New project" ELLIPSIS, "", 1, 0);
        add(l, MI_ACTION, M_OPEN, "Open" ELLIPSIS, MOD "O", 1, 0);
        add(l, MI_SUB, SUB_RECENT, "Open recent", "", app->prefs.n_recent > 0, 0);
        add(l, MI_SUB, SUB_EXAMPLES, "Examples", "", 1, 0);
        add(l, MI_ACTION, M_RELOAD, "Reload from disk", "", scene, 0);
        sep(l);
        add(l, MI_ACTION, M_SAVE, "Save", MOD "S", scene, 0);
        add(l, MI_ACTION, M_SAVE_AS, "Save as" ELLIPSIS, MOD "Shift+S", scene, 0);
        add(l, MI_SUB, SUB_EXPORT, "Export", "", 1, 0);
        sep(l);
        add(l, MI_ACTION, M_CAPS_PAGE, "Project capabilities" ELLIPSIS, "", scene, 0);
        add(l, MI_SUB, SUB_CAPS, "Capabilities", "", scene, 0);
        add(l, MI_ACTION, M_SETTINGS, "Settings" ELLIPSIS, MOD ",", 1, 0);
        sep(l);
        add(l, MI_ACTION, M_QUIT, LABEL_QUIT, KEY_QUIT, 1, 0);
        break;
    case MENU_EDIT: {
        /* "Undo Add object plate": the step it takes, by name */
        char undo_l[112], redo_l[112];
        const char *ul = hem_history_undo_label(&app->hist),
                   *rl = hem_history_redo_label(&app->hist);
        snprintf(undo_l, sizeof undo_l, "Undo%s%s", ul ? " " : "", ul ? ul : "");
        snprintf(redo_l, sizeof redo_l, "Redo%s%s", rl ? " " : "", rl ? rl : "");
        add(l, MI_ACTION, M_UNDO, undo_l, MOD "Z", hem_history_can_undo(&app->hist) && !locked, 0);
        add(l, MI_ACTION, M_REDO, redo_l, KEY_REDO, hem_history_can_redo(&app->hist) && !locked, 0);
        sep(l);
        add_selection_rows(app, l);
        sep(l);
        add_copy_rows(app, l);
        sep(l);
        add(l, MI_ACTION, M_APPLY, "Apply edits", MOD "Enter", app->scene_dirty, 0);
        add(l, MI_ACTION, M_REVERT, "Revert edits", "", app->scene_dirty, 0);
        add(l, MI_SUB, SUB_FIXES, "Fixes", "", scene && !locked && any_fix(app), 0);
        break;
    }
    case MENU_INSERT: /* (the Scene panel's Insert button shows the same rows) */
        insert_items(app, l);
        break;
    case MENU_CONTEXT:
        context_items(app, l);
        break;
    case MENU_SIM: {
        const int running = sim->state == HEM_SIM_RUNNING;
        add(l, MI_ACTION, M_RUN, running ? "Pause" : "Run", "Space", scene, 0);
        add(l, MI_ACTION, M_STEP, "Step once", ".", scene && !running, 0);
        add(l, MI_ACTION, M_RESET, "Reset fields", "R", sim->has_setup, 0);
        add_timeline_rows(app, l);
        add(l, MI_SUB, SUB_TL_LOOP, "Loop and markers", "", app->tl.count > 1, 0);
        add(l, MI_SUB, SUB_TL_MARKERS, "Go to marker", "", app->tl.count > 1 && app->tl.marks.n > 0,
            0);
        sep(l);
        add(l, MI_ACTION, M_SWEEP, locked ? "Cancel S-parameter sweep" : "Run S-parameter sweep",
            "", scene && sim->scene.n_ports > 0, 0);
        add(l, MI_ACTION, M_WORLD_RUN,
            app->world.state == HEM_WR_RUNNING ? "Pause world" : "Run world (acoustics, heat)", "",
            scene, 0);
        add(l, MI_ACTION, M_WORLD_BUILD, "Rebuild world", "", scene, 0);
        sep(l);
        add(l, MI_CHECK, M_AUTO_SPEED, "Auto speed", "", 1, sim->auto_speed);
        add(l, MI_SUB, SUB_SPEED, "Steps per frame", "", 1, 0);
        break;
    }
    case MENU_VIEW: /* what the working area shows, and the panels around it */
        add(l, MI_HEAD, 0, "Working area", "", 0, 0);
        add(l, MI_RADIO, M_VIEW_SLICE, "Slice", "", 1, app->w->view_mode == 0);
        add(l, MI_RADIO, M_VIEW_3D, "3D", "V", 1, app->w->view_mode == 3);
        add(l, MI_RADIO, M_VIEW_FF, "Far field", "", 1, app->w->view_mode == 1);
        add(l, MI_RADIO, M_VIEW_SP, "S-parameters", "", 1, app->w->view_mode == 2);
        add(l, MI_RADIO, M_VIEW_PHOTONS, "Photons", "", 1, app->w->view_mode == 4);
        add(l, MI_RADIO, M_VIEW_SOUND, "Sound", "", 1, app->w->view_mode == 5);
        add(l, MI_RADIO, M_VIEW_FLOW, "Flow", "", 1, app->w->view_mode == 6);
        add(l, MI_RADIO, M_VIEW_STRUCT, "Structures", "", 1, app->w->view_mode == 7);
        add(l, MI_ACTION, M_FIT, "Fit view", "F", 1, 0);
        add(l, MI_HEAD, 0, "3D view", "", 0, 0);
        add(l, MI_SUB, SUB_LOOK, "Look from", "", 1, 0);
        add(l, MI_CHECK, M_ORTHO, "Orthographic", "Alt+5", 1, app->w->v3d.ortho);
        add(l, MI_ACTION, M_FRAME_SEL, "Frame selected", "Shift+F",
            app->sim.has_scene && app->sel_kind >= 2 && app->sel_kind <= 4, 0);
        add(l, MI_CHECK, M_GRID3D, "Ground grid", "Alt+G", 1, app->prefs.grid3d);
        add(l, MI_HEAD, 0, "Objects", "", 0, 0);
        add_visibility_rows(app, l);
        add(l, MI_HEAD, 0, "Panels", "", 0, 0);
        add_layout_rows(app, l);
        add(l, MI_SUB, SUB_COLLAPSE, "Collapse", "", 1, 0);
        add(l, MI_SUB, SUB_LOG, "Log lines", "", app->log_view.count > 0, 0);
        add(l, MI_HEAD, 0, "Windows", "", 0, 0);
        add(l, MI_SUB, SUB_NEWVIEW, "New view window", "", app->n_wins < HEM_MAX_WINS, 0);
        add(l, MI_CHECK, M_WIN_SCENE, "Scene panel in a window", "", 1,
            window_of(app, HEM_WIN_SCENE) >= 0);
        add(l, MI_CHECK, M_WIN_SIM, "Simulation panel in a window", "", 1,
            window_of(app, HEM_WIN_SIM) >= 0);
        add(l, MI_CHECK, M_WIN_LOG, "Log in a window", "", 1, window_of(app, HEM_WIN_LOG) >= 0);
        add(l, MI_SUB, SUB_WINDOWS, "Open windows", "", app->n_wins > 0, 0);
        add(l, MI_ACTION, M_WIN_DOCK, "Put everything back", "", app->n_wins > 0, 0);
        add(l, MI_HEAD, 0, "Navigation", "", 0, 0);
        add(l, MI_CHECK, M_SCROLL_ZOOM, "Trackpad scroll zooms", "", 1, app->prefs.scroll_zoom);
        add(l, MI_HEAD, 0, "Interface size", "", 0, 0);
        add(l, MI_ACTION, M_UI_LARGER, "Larger text and controls", MOD "=", 1, 0);
        add(l, MI_ACTION, M_UI_SMALLER, "Smaller text and controls", MOD "-", 1, 0);
        add(l, MI_ACTION, M_UI_ACTUAL, "Automatic size", MOD "0", 1, 0);
        break;
    case MENU_LAYOUT: { /* arranges the panels and the view; never the document */
        hem_app_caps_refresh(app);
        add(l, MI_HEAD, 0, "Presets", "", 0, 0);
        for (int i = 0; i < hem_layout_preset_count(); ++i) {
            const HemLayoutPreset *p = hem_layout_preset_at(i);
            if (hem_layout_preset_offered(p, &app->caps)) {
                add(l, MI_RADIO, M_LAYOUT0 + i, p->name, "", 1,
                    strcmp(app->layout_current, p->name) == 0);
            }
        }
        if (app->prefs.n_layouts > 0) {
            add(l, MI_HEAD, 0, "Yours", "", 0, 0);
            for (int i = 0; i < app->prefs.n_layouts; ++i) {
                add(l, MI_RADIO, M_ULAYOUT0 + i, app->prefs.layouts[i].name, "", 1,
                    strcmp(app->layout_current, app->prefs.layouts[i].name) == 0);
            }
        }
        sep(l);
        add(l, MI_ACTION, M_LAYOUT_SAVE, "Save current layout", "", 1, 0);
        add(l, MI_SUB, SUB_LAYOUT_RM, "Remove", "", app->prefs.n_layouts > 0, 0);
        break;
    }
    case MENU_DISPLAY: /* how the field, and what moves in it, is drawn */
        add(l, MI_HEAD, 0, "Slice", "", 0, 0);
        add(l, MI_SUB, SUB_PLANE, "Plane", "", 1, 0);
        add(l, MI_ACTION, M_PREV_SLICE, "Previous slice", "[", sim->has_setup, 0);
        add(l, MI_ACTION, M_NEXT_SLICE, "Next slice", "]", sim->has_setup, 0);
        add_slice_rows(app, l);
        add(l, MI_HEAD, 0, "Field", "", 0, 0);
        add(l, MI_SUB, SUB_FIELD, "Component", "", 1, 0);
        add(l, MI_SUB, SUB_CMAP, "Colour map", "", 1, 0);
        add(l, MI_CHECK, M_AUTO_RANGE, "Auto range", "", 1, app->w->view.auto_range);
        add(l, MI_CHECK, M_LOG_SCALE, "Log scale", "", 1, app->w->view.log_scale);
        add(l, MI_CHECK, M_SMOOTH, "Smooth field", "", 1, app->w->view.smooth);
        add(l, MI_HEAD, 0, "Overlays", "", 0, 0);
        add(l, MI_CHECK, M_MATERIALS, "Materials", "", 1, app->w->view.show_materials);
        add(l, MI_CHECK, M_PML, "Absorbing boundary (PML)", "", 1, app->w->view.show_pml);
        add(l, MI_CHECK, M_EFFECTS, "Scanlines and vignette", "", 1, app->w->view.effects);
        add(l, MI_SUB, SUB_PARTICLES, "Particles", "", 1, 0);
        add(l, MI_SUB, SUB_VOLUME, "Volume (3D)", "", 1, 0);
        break;
    case MENU_AGENT: {
        const int on = hem_agent_running(app);
        add(l, MI_ACTION, M_AGENT_LINK, on ? "Stop link" : "Start link", "", 1, 0);
        add(l, MI_CHECK, M_AGENT_CARD, "Show link details", "", 1, app->agent_card);
        add(l, MI_ACTION, M_AGENT_COPY, "Copy client config", "", on, 0);
        break;
    }
    case MENU_HELP:
        add(l, MI_ACTION, M_PALETTE, "Find a command" ELLIPSIS, MOD "K", 1, 0);
        add(l, MI_ACTION, M_SHORTCUTS, "Keyboard shortcuts", "F1", 1, 0);
        add(l, MI_ACTION, M_DOCS, "Documentation", "", 1, 0);
        add(l, MI_ACTION, M_VALIDATION, "Validation report", "", 1, 0);
        add(l, MI_ACTION, M_WELCOME, "Welcome screen", "", 1, app->start_open);
        sep(l);
        add(l, MI_ACTION, M_ABOUT, "About HEM", "", 1, 0);
        break;
    default:
        break;
    }
}

static void sub_items_raw(App *app, int sub, MList *l) {
    const HemSim *sim = &app->sim;
    char key[8];
    l->n = 0;
    switch (sub) {
    case SUB_RECENT:
        for (int i = 0; i < app->prefs.n_recent && i < HEM_RECENT_MAX; ++i) {
            add(l, MI_ACTION, M_RECENT0 + i, base_name(app->prefs.recent[i]), "", app->recent_ok[i],
                0);
        }
        if (l->n == 0) {
            add(l, MI_ACTION, M_NONE, "No recent projects or scenes", "", 0, 0);
        }
        break;
    case SUB_EXAMPLES:
        for (int i = 0; i < hem_start_example_count(); ++i) {
            add(l, MI_ACTION, M_EXAMPLE0 + i, hem_start_example_title(i), "",
                hem_start_example_available(app, i), 0);
        }
        break;
    case SUB_EXPORT:
        add(l, MI_ACTION, M_EXP_SCENE, "Scene (.json)" ELLIPSIS, "", sim->has_scene, 0);
        add(l, MI_ACTION, M_EXP_FIELDS, "Fields (.vti)", "", sim->has_solver, 0);
        add(l, MI_ACTION, M_EXP_PROBES, "Probe signals (.csv)", "",
            sim->has_setup && sim->setup.nprobe > 0, 0);
        add(l, MI_ACTION, M_EXP_TOUCHSTONE, "S-parameters (Touchstone)", "", sim->sp_ready, 0);
        add(l, MI_ACTION, M_EXP_SP_CSV, "S-parameters (.csv)", "", sim->sp_ready, 0);
        add(l, MI_ACTION, M_EXP_FF, "Far field (.csv)", "", sim->ff_ready, 0);
        add(l, MI_ACTION, M_EXP_PHOTONS, "Photons (.csv)", "", app->pv.n > 0, 0);
        add(l, MI_ACTION, M_EXP_SOUND_CSV, "Sound at a probe (.csv)", "",
            app->world.state != HEM_WR_NONE, 0);
        add(l, MI_ACTION, M_EXP_SOUND_WAV, "What a probe hears (.wav)", "",
            app->world.state != HEM_WR_NONE, 0);
        add(l, MI_ACTION, M_EXP_SOUND_ROOM, "Room acoustics (.csv)", "",
            app->world.state != HEM_WR_NONE, 0);
        add(l, MI_ACTION, M_EXP_FLOW, "Flow plane (.csv)", "", hem_flow_module_name(app) != NULL,
            0);
        add(l, MI_ACTION, M_EXP_STRUCT, "Structures plane (.csv)", "",
            hem_struct_module_name(app) != NULL, 0);
        sep(l);
        add(l, MI_ACTION, M_EXP_SHOT, "Screenshot (.png)", "", 1, 0);
        break;
    case SUB_INSERT:
        insert_items(app, l);
        break;
    case SUB_COLLAPSE:
        for (int k = 0; k < 3; ++k) {
            add_collapse_row(app, l, k);
        }
        break;
    case SUB_LOG:
        add_log_rows(app, l);
        break;
    case SUB_NEWVIEW: {
        static const int modes[8] = {0, 3, 1, 2, 4, 5, 6, 7};
        static const char *const labels[8] = {"Slice",   "3D",    "Far field", "S-parameters",
                                              "Photons", "Sound", "Flow",      "Structures"};
        for (int k = 0; k < 8; ++k) {
            add(l, MI_ACTION, M_WINVIEW0 + modes[k], labels[k], "", 1, 0);
        }
        break;
    }
    case SUB_WINDOWS:
        add(l, MI_ACTION, M_WINMAIN, "Main window", "", 1, 0);
        for (int i = 0; i < app->n_wins; ++i) {
            const HemWin *w = app->wins[i];
            static const char *const modes[8] = {"Slice", "Far field", "S-parameters",
                                                 "3D",    "Photons",   "Sound",
                                                 "Flow",  "Structures"};
            char label[64];
            if (w->kind == HEM_WIN_VIEW) {
                snprintf(label, sizeof label, "View %d  \xc2\xb7  %s", i + 1,
                         w->st.view_mode >= 0 && w->st.view_mode < 8 ? modes[w->st.view_mode] : "");
            } else {
                snprintf(label, sizeof label, "%s", hem_win_kind_title(w->kind));
            }
            add(l, MI_ACTION, M_WINFOCUS0 + i, label, "", 1, 0);
        }
        break;
    case SUB_FIXES: {
        int n = 0;
        for (int i = 0; i < app->checks.n && i < 4; ++i) {
            const HemCheck *c = &app->checks.items[i];
            if (c->fix != HEM_FIX_NONE) {
                add(l, MI_ACTION, M_FIX0 + i, c->fix_label, "", 1, 0);
                ++n;
            }
        }
        if (n > 1) {
            sep(l);
            add(l, MI_ACTION, M_FIX_ALL, "Apply all fixes", "", 1, 0);
        }
        break;
    }
    case SUB_TL_LOOP: /* (a submenu holds no submenu: Go to marker is beside it) */
        add_loop_rows(app, l, 0);
        break;
    case SUB_TL_MARKERS:
        for (int i = 0; i < app->tl.marks.n; ++i) {
            char label[64], t[32];
            const uint32_t step = app->tl.marks.marker[i];
            hem_format_time(app->sim.has_setup ? step * app->sim.setup.dt : 0.0, t, sizeof t);
            snprintf(label, sizeof label, "Step %u \xc2\xb7 %s", step, t);
            add(l, MI_ACTION, M_TL_MARKER0 + i, label, "", 1, 0);
        }
        break;
    case SUB_SPEED:
        for (int i = 0; i < N_SPF; ++i) {
            char label[32];
            snprintf(label, sizeof label, "%d", k_spf[i]);
            add(l, MI_RADIO, M_SPF0 + i, label, "", 1,
                !sim->auto_speed && sim->steps_per_frame == k_spf[i]);
        }
        break;
    case SUB_PLANE: {
        static const char *const planes[3] = {"YZ (normal X)", "XZ (normal Y)", "XY (normal Z)"};
        for (int a = 0; a < 3; ++a) {
            snprintf(key, sizeof key, "%d", a + 1);
            add(l, MI_RADIO, M_PLANE0 + a, planes[a], key, 1, app->w->view.axis == a);
        }
        break;
    }
    case SUB_LAYOUT_RM:
        for (int i = 0; i < app->prefs.n_layouts; ++i) {
            add(l, MI_ACTION, M_ULAYOUT_RM0 + i, app->prefs.layouts[i].name, "", 1, 0);
        }
        break;
    case SUB_CAPS: {
        /* every capability but core, in the groups of DESIGN.md ("One tool, not a bundle",
         * rule A); a check mark for each that is on. Turning one off deletes nothing. */
        static const char *const heads[3] = {"Design", "Simulation", "Further"};
        for (int g = 0; g < 3; ++g) {
            add(l, MI_HEAD, 0, heads[g], "", 0, 0);
            for (int i = 1; i < hem_capability_count(); ++i) {
                const HemCapability *c = hem_capability_at(i);
                const int sim_cap = strncmp(c->id, "physics.", 8) == 0;
                const int design = strcmp(c->id, "modelling") == 0 ||
                                   strcmp(c->id, "electronics") == 0 ||
                                   strcmp(c->id, "drawings") == 0;
                if ((g == 0 && design) || (g == 1 && sim_cap) || (g == 2 && !design && !sim_cap)) {
                    add(l, MI_CHECK, M_CAP0 + i, c->title, "", sim->has_scene,
                        hem_app_cap_on(app, c->id));
                }
            }
        }
        break;
    }
    case SUB_LOOK: {
        /* in the order of the keypad keys: front, back, right, left, top, bottom */
        static const int order[6] = {3, 2, 0, 1, 4, 5};
        static const char *const keys[6] = {"Alt+3", MOD "Alt+3", MOD "Alt+1",
                                            "Alt+1", "Alt+7",     MOD "Alt+7"};
        const int at = app->w->view_mode == 3 ? hem_view3d_view(&app->w->v3d) : -1;
        for (int k = 0; k < 6; ++k) {
            const int v = order[k];
            add(l, MI_RADIO, M_LOOK0 + v, hem_cam3d_view_name(v), keys[v], 1, at == v);
        }
        break;
    }
    case SUB_FIELD:
        for (int c = 0; c < 8; ++c) {
            add(l, MI_RADIO, M_COMP0 + c, k_comp[c], "", 1, app->w->view.component == c);
        }
        break;
    case SUB_CMAP:
        for (int c = 0; c < HEM_CMAP_COUNT; ++c) {
            add(l, MI_RADIO, M_CMAP0 + c, k_cmap[c], "", 1, app->w->view.colormap == c);
        }
        break;
    case SUB_VOLUME: {
        const HemVolumeSettings *vs = &app->prefs.volume;
        char label[48];
        for (int k = 0; k < 4; ++k) {
            add(l, MI_RADIO, M_VOL0 + k, k_vol_mode[k], k == 0 ? "B" : "", 1, vs->mode == k);
        }
        sep(l);
        for (int k = 0; k < 4; ++k) {
            snprintf(label, sizeof label, "Cloud threshold %d %%",
                     (int)lroundf(100.0f * k_vol_threshold[k]));
            add(l, MI_RADIO, M_VOL0 + 10 + k, label, "", 1,
                fabsf(vs->threshold - k_vol_threshold[k]) < 1e-3f);
        }
        for (int k = 0; k < 4; ++k) {
            snprintf(label, sizeof label, "Cloud opacity %d %%",
                     (int)lroundf(100.0f * k_vol_opacity[k]));
            add(l, MI_RADIO, M_VOL0 + 20 + k, label, "", 1,
                fabsf(vs->opacity - k_vol_opacity[k]) < 1e-3f);
        }
        sep(l);
        for (int k = 0; k < 5; ++k) {
            snprintf(label, sizeof label, "Isosurface at \xe2\x88\x92%d dB",
                     (int)lroundf(k_vol_iso[k]));
            add(l, MI_RADIO, M_VOL0 + 30 + k, label, "", 1,
                fabsf(vs->iso_db - k_vol_iso[k]) < 0.05f);
        }
        snprintf(label, sizeof label, "Second isosurface (\xe2\x88\x92%d dB)",
                 (int)lroundf(vs->iso2_db > 999.0f ? 999.0f : vs->iso2_db));
        add(l, MI_CHECK, M_VOL0 + 40, label, "", 1, vs->two_levels);
        sep(l);
        for (int k = 0; k < 3; ++k) {
            snprintf(label, sizeof label, "Quality: %s", k_vol_quality[k]);
            add(l, MI_RADIO, M_VOL0 + 50 + k, label, "", 1, vs->quality == k);
        }
        break;
    }
    case SUB_PARTICLES: {
        add(l, MI_CHECK, M_PART0, "Show particles", "", 1, app->show_particles);
        sep(l);
        add(l, MI_RADIO, M_PART0 + 1, "Colour by energy", "", 1,
            app->particle_color == HEM_PART_COLOR_ENERGY);
        add(l, MI_RADIO, M_PART0 + 2, "Colour by species", "", 1,
            app->particle_color == HEM_PART_COLOR_SPECIES);
        add(l, MI_RADIO, M_PART0 + 3, "Colour by particle", "", 1,
            app->particle_color == HEM_PART_COLOR_ID);
        add(l, MI_RADIO, M_PART0 + 7, "Colour by plastic strain", "", 1,
            app->particle_color == HEM_PART_COLOR_PLASTIC);
        add(l, MI_RADIO, M_PART0 + 8, "Colour by stress", "", 1,
            app->particle_color == HEM_PART_COLOR_STRESS);
        add(l, MI_RADIO, M_PART0 + 9, "Colour by pressure", "", 1,
            app->particle_color == HEM_PART_COLOR_PRESSURE);
        add(l, MI_RADIO, M_PART0 + 20, "Colour by rotation (grains)", "", 1,
            app->particle_color == HEM_PART_COLOR_ROTATION);
        add(l, MI_RADIO, M_PART0 + 21, "Colour by contacts (grains)", "", 1,
            app->particle_color == HEM_PART_COLOR_CONTACTS);
        if (hem_particles_module_count(app) > 0) {
            /* the particle modules' recorded frames (replay) */
            sep(l);
            add(l, MI_CHECK, M_PART0 + 4, "Follow the latest frame", "", 1,
                app->particle_frame < 0);
            add(l, MI_ACTION, M_PART0 + 5, "Earlier frame", "", 1, 0);
            add(l, MI_ACTION, M_PART0 + 6, "Later frame", "", app->particle_frame >= 0, 0);
        }
        sep(l);
        for (int k = 0; k < N_SLAB; ++k) {
            char label[48];
            if (k_slab[k] == 0) {
                snprintf(label, sizeof label, "On the slice: all");
            } else {
                snprintf(label, sizeof label, "On the slice: within %d cell%s", k_slab[k],
                         k_slab[k] == 1 ? "" : "s");
            }
            add(l, MI_RADIO, M_PART0 + 10 + k, label, "", 1, app->particle_slab == k_slab[k]);
        }
        break;
    }
    default:
        break;
    }
}

/* A menu's or submenu's items as shown: nothing of a capability that is off. */
static void menu_items(App *app, int menu, MList *l) {
    menu_items_raw(app, menu, l);
    hide_off(app, l);
}

static void sub_items(App *app, int sub, MList *l) {
    sub_items_raw(app, sub, l);
    hide_off(app, l);
}

/* ------------------------------------------------------------------ actions */

static void fit_view(App *app) {
    if (app->w->view_mode == 3 && app->sim.has_scene) {
        hem_view3d_frame_all(&app->w->v3d, &app->sim.scene); /* the same direction */
    } else {
        app->w->zoom = 1.0f;
        app->w->pan_x = app->w->pan_y = 0.0f;
    }
}

static void menu_do(App *app, int menu, int id) {
    HemSim *sim = &app->sim;
    if (id >= M_LAYOUT0 && id < M_ULAYOUT_RM0 + HEM_USER_LAYOUTS) {
        char err[160];
        const int k = id >= M_ULAYOUT_RM0 ? id - M_ULAYOUT_RM0
                      : id >= M_ULAYOUT0  ? id - M_ULAYOUT0
                                          : id - M_LAYOUT0;
        const char *name = id >= M_ULAYOUT0
                               ? (k < app->prefs.n_layouts ? app->prefs.layouts[k].name : NULL)
                           : hem_layout_preset_at(k) ? hem_layout_preset_at(k)->name
                                                     : NULL;
        char copy[HEM_LAYOUT_NAME];
        snprintf(copy, sizeof copy, "%s", name ? name : "");
        const int rc = id >= M_ULAYOUT_RM0 ? hem_app_layout_remove(app, copy, err, sizeof err)
                                           : hem_app_layout_use(app, copy, err, sizeof err);
        if (rc != 0) {
            hem_app_notice(app, HEM_COL_WARN, "%s", err);
        }
        return;
    }
    if (id == M_LAYOUT_SAVE) {
        char err[160];
        if (hem_app_layout_save(app, NULL, err, sizeof err) != 0) {
            hem_app_notice(app, HEM_COL_WARN, "%s", err);
        } else {
            hem_app_notice(app, HEM_COL_ACCENT, "Layout saved as %s", app->layout_current);
        }
        return;
    }
    if (id >= M_TOOL0 && id < M_TOOL0 + hem_operator_count()) {
        hem_app_tool_pick(app, hem_operator_at(id - M_TOOL0)->name);
        return;
    }
    if (id >= M_CAP0 && id < M_CAP0 + hem_capability_count()) {
        const HemCapability *c = hem_capability_at(id - M_CAP0);
        char err[256];
        const int on = !hem_app_cap_on(app, c->id);
        if (hem_app_set_capability(app, c->id, on, err, sizeof err) != 0) {
            hem_app_notice(app, HEM_COL_WARN, "%s", err);
        } else {
            hem_app_notice(app, HEM_COL_ACCENT, "%s turned %s", c->title,
                           on ? "on" : "off: hidden, nothing deleted");
        }
        return;
    }
    if (id >= M_LOOK0 && id < M_LOOK0 + 6) {
        const int v = id - M_LOOK0; /* exactly that side, no flip (the gizmo flips) */
        app->w->view_mode = 3;
        hem_view3d_look_along(&app->w->v3d, v / 2, (v & 1) ? -1 : 1);
        return;
    }
    if (id >= M_TL_MARKER0) {
        const int k = id - M_TL_MARKER0;
        if (k < app->tl.marks.n) {
            app->tl.playing = 0;
            hem_timeline_seek(&app->tl,
                              hem_timeline_frame_at_step(&app->tl, app->tl.marks.marker[k]));
        }
        return;
    }
    if (id >= M_STRUCT_MODE0) {
        char err[256] = "";
        if (hem_struct_pick_mode(app, id - M_STRUCT_MODE0 + 1, err, sizeof err) != 0) {
            hem_app_notice(app, HEM_COL_WARN, "%s", err);
        }
        return;
    }
    if (id >= M_STRUCT_AXIS0) {
        app->stv.axis = id - M_STRUCT_AXIS0 > 2 ? -1 : id - M_STRUCT_AXIS0;
        app->stv.position = NAN; /* the middle of the new plane */
        return;
    }
    if (id >= M_STRUCT_QTY0) {
        const HemStructQty *q = hem_struct_qty(id - M_STRUCT_QTY0);
        if (q) {
            snprintf(app->stv.quantity, sizeof app->stv.quantity, "%s", q->key);
        }
        return;
    }
    if (id >= M_FLOW_AXIS0) {
        app->fv.axis = id - M_FLOW_AXIS0 > 2 ? -1 : id - M_FLOW_AXIS0;
        app->fv.position = NAN; /* the middle of the new plane */
        return;
    }
    if (id >= M_FLOW_QTY0) {
        const char *keys[HEM_FV_QTY_MAX], *labels[HEM_FV_QTY_MAX];
        const int n = hem_flow_quantities(app, keys, labels, HEM_FV_QTY_MAX);
        if (id - M_FLOW_QTY0 < n) {
            snprintf(app->fv.quantity, sizeof app->fv.quantity, "%s", keys[id - M_FLOW_QTY0]);
        }
        return;
    }
    if (id >= M_SOUND_PROBE0) {
        app->sv.probe = id - M_SOUND_PROBE0;
        return;
    }
    if (id == M_WINMAIN) {
        app->request_window_focus = -1;
        return;
    }
    if (id == M_DOCK) {
        app->request_dock_current = 1; /* this window's frame closes it after it is built */
        return;
    }
    if (id >= M_WINFOCUS0) {
        app->request_window_focus = id - M_WINFOCUS0 + 1;
        return;
    }
    if (id >= M_WINVIEW0) {
        app->request_window = HEM_WIN_VIEW + 1;
        app->request_window_view = id - M_WINVIEW0;
        app->start_open = 0;
        return;
    }
    /* editing, running and viewing happen in the editor: leave the start screen */
    if (menu >= MENU_EDIT && menu <= MENU_DISPLAY && app->start_open) {
        app->start_open = 0;
    }
    if (id >= M_VOL0) {
        HemVolumeSettings *vs = &app->prefs.volume;
        const int k = id - M_VOL0;
        if (k < 4) {
            vs->mode = k;
            if (k != HEM_VOLUME_OFF) {
                app->w->view_mode = 3; /* the volume shows in the 3D view */
            }
        } else if (k >= 10 && k < 14) {
            vs->threshold = k_vol_threshold[k - 10];
        } else if (k >= 20 && k < 24) {
            vs->opacity = k_vol_opacity[k - 20];
        } else if (k >= 30 && k < 35) {
            vs->iso_db = k_vol_iso[k - 30];
            if (vs->iso2_db <= vs->iso_db) {
                vs->iso2_db = vs->iso_db + 12.0f;
            }
        } else if (k == 40) {
            vs->two_levels = !vs->two_levels;
        } else if (k >= 50 && k < 53) {
            vs->quality = k - 50;
        }
        hem_prefs_save(&app->prefs);
        return;
    }
    if (id >= M_PART0) {
        const int k = id - M_PART0;
        if (k == 0) {
            app->show_particles = !app->show_particles;
        } else if (k == 1 || k == 2 || k == 3) {
            app->particle_color = k == 1   ? HEM_PART_COLOR_ENERGY
                                  : k == 2 ? HEM_PART_COLOR_SPECIES
                                           : HEM_PART_COLOR_ID;
        } else if (k == 7 || k == 8) {
            app->particle_color = k == 7 ? HEM_PART_COLOR_PLASTIC : HEM_PART_COLOR_STRESS;
        } else if (k == 9) {
            app->particle_color = HEM_PART_COLOR_PRESSURE;
        } else if (k == 20 || k == 21) {
            app->particle_color = k == 20 ? HEM_PART_COLOR_ROTATION : HEM_PART_COLOR_CONTACTS;
        } else if (k == 4) {
            hem_particles_step_frame(app, 0);
        } else if (k == 5 || k == 6) {
            hem_particles_step_frame(app, k == 5 ? -1 : 1);
        } else if (k >= 10 && k < 10 + N_SLAB) {
            app->particle_slab = k_slab[k - 10];
        }
        return;
    }
    if (id >= M_FIX0) {
        app->request_fix = id - M_FIX0 + 1;
        return;
    }
    if (id >= M_CMAP0) {
        app->w->view.colormap = id - M_CMAP0;
        return;
    }
    if (id >= M_COMP0) {
        app->w->view.component = id - M_COMP0;
        return;
    }
    if (id >= M_PLANE0) {
        app->w->view.axis = id - M_PLANE0;
        hem_app_default_view(app);
        return;
    }
    if (id >= M_SPF0) {
        const int k = id - M_SPF0; /* ids come only from the list below, but stay in range */
        if (k < (int)(sizeof k_spf / sizeof k_spf[0])) {
            sim->steps_per_frame = k_spf[k];
            sim->auto_speed = 0;
        }
        return;
    }
    if (id >= M_ADD0) {
        if (id - M_ADD0 >= (int)(sizeof k_add_kind / sizeof k_add_kind[0])) {
            return;
        }
        const int k = k_add_kind[id - M_ADD0];
        if (k < 0) {
            app->request_add_mesh = 1;
        } else {
            app->request_add = k + 1;
        }
        app->start_open = 0;
        return;
    }
    if (id >= M_EXAMPLE0) {
        hem_start_open_example(app, id - M_EXAMPLE0);
        return;
    }
    if (id >= M_RECENT0) {
        const int i = id - M_RECENT0;
        if (i < app->prefs.n_recent) {
            snprintf(app->path_edit, sizeof app->path_edit, "%s", app->prefs.recent[i]);
            app->request_load = 1;
        }
        return;
    }
    switch (id) {
    case M_NEW:
        app->request_new = 1;
        break;
    case M_OPEN:
        app->request_open_dialog = 1;
        break;
    case M_RELOAD:
        app->request_reload = 1;
        break;
    case M_SAVE:
        app->request_save = 1;
        break;
    case M_SAVE_AS:
        app->request_save_as = 1;
        break;
    case M_EXP_SCENE:
        app->request_export_scene = 1;
        break;
    case M_EXP_FIELDS:
        app->request_export_fields = 1;
        break;
    case M_EXP_PROBES:
        app->request_export_probes = 1;
        break;
    case M_EXP_TOUCHSTONE:
        app->request_export_sp = 1;
        break;
    case M_EXP_SP_CSV:
        app->request_export_sp = 2;
        break;
    case M_EXP_FF:
        app->request_export_ff = 1;
        break;
    case M_EXP_SHOT:
        app->request_screenshot = 3; /* after the menu is gone from the frame */
        break;
    case M_WELCOME:
        if (app->start_open) {
            app->start_open = 0;
        } else {
            hem_start_show(app);
        }
        break;
    case M_QUIT:
        app->request_quit = 1;
        break;
    case M_UNDO:
        app->request_undo = 1;
        break;
    case M_REDO:
        app->request_redo = 1;
        break;
    case M_DUPLICATE:
        app->request_duplicate = 1;
        break;
    case M_DELETE:
        app->request_delete = 1;
        break;
    case M_APPLY:
        app->request_apply = 1;
        break;
    case M_REVERT:
        app->request_revert = 1;
        break;
    case M_FIX_ALL:
        app->request_fix_all = 1;
        break;
    case M_RUN:
        app->request_run = 1;
        break;
    case M_STEP:
        app->request_step = 1;
        break;
    case M_RESET:
        app->request_reset = 1;
        break;
    case M_SWEEP:
        if (sim->sweep_active) {
            app->request_sweep_cancel = 1;
        } else {
            app->request_sweep = 1;
            app->w->view_mode = 2;
        }
        break;
    case M_AUTO_SPEED:
        sim->auto_speed = !sim->auto_speed;
        break;
    case M_VIEW_SLICE:
        app->w->view_mode = 0;
        break;
    case M_VIEW_3D:
        app->w->view_mode = 3;
        break;
    case M_VIEW_FF:
        app->w->view_mode = 1;
        break;
    case M_VIEW_SP:
        app->w->view_mode = 2;
        break;
    case M_VIEW_PHOTONS:
        app->w->view_mode = 4;
        break;
    case M_VIEW_SOUND:
        app->w->view_mode = 5;
        break;
    case M_VIEW_FLOW:
        app->w->view_mode = 6;
        if (app->world.state == HEM_WR_READY) {
            app->request_world_run = 1; /* the flow shows while it runs */
        }
        break;
    case M_EXP_FLOW:
        app->request_export_flow = 1;
        break;
    case M_VIEW_STRUCT:
        app->w->view_mode = 7;
        if (app->world.state == HEM_WR_READY) {
            app->request_world_run = 1; /* elastic waves show while they run */
        }
        break;
    case M_EXP_STRUCT:
        app->request_export_stv = 1;
        break;
    case M_STRUCT_DEFORMED:
        app->stv.deformed = !app->stv.deformed;
        break;
    case M_STRUCT_MAG_AUTO:
        app->stv.magnification = 0.0;
        break;
    case M_STRUCT_RANGE_AUTO:
        app->stv.range[0] = app->stv.range[1] = 0.0;
        break;
    case M_FLOW_ARROWS:
        app->fv.arrows = !app->fv.arrows;
        break;
    case M_FLOW_RANGE_AUTO:
        app->fv.range[0] = app->fv.range[1] = 0.0;
        break;
    case M_WORLD_RUN:
        app->request_world_run = 1;
        break;
    case M_WORLD_BUILD:
        app->request_world_build = 1;
        break;
    case M_EXP_SOUND_CSV:
    case M_EXP_SOUND_WAV:
    case M_EXP_SOUND_ROOM:
        app->request_export_sound = id - M_EXP_SOUND_CSV + 1;
        break;
    case M_SOUND_SHOW0:
    case M_SOUND_SHOW1:
    case M_SOUND_SHOW2:
        app->sv.show = id - M_SOUND_SHOW0;
        break;
    case M_SOUND_DB:
        app->sv.log_time = !app->sv.log_time;
        break;
    case M_EXP_PHOTONS:
        app->request_export_photons = 1;
        break;
    case M_AUTO_RANGE:
        if (app->w->view.auto_range) {
            app->w->view.range = app->w->slice->display_range; /* manual starts where auto was */
        }
        app->w->view.auto_range = !app->w->view.auto_range;
        break;
    case M_LOG_SCALE:
        app->w->view.log_scale = !app->w->view.log_scale;
        break;
    case M_MATERIALS:
        app->w->view.show_materials = !app->w->view.show_materials;
        break;
    case M_PML:
        app->w->view.show_pml = !app->w->view.show_pml;
        break;
    case M_EFFECTS:
        app->w->view.effects = !app->w->view.effects;
        break;
    case M_SMOOTH:
        app->w->view.smooth = !app->w->view.smooth;
        break;
    case M_PANEL_SCENE:
    case M_PANEL_SIM:
    case M_PANEL_LOG: {
        const int which = id - M_PANEL_SCENE;
        const HemLayout *L = app->w->layout;
        const int cur = which == 0 ? L->left : (which == 1 ? L->right : L->log);
        hem_app_set_panel(app, which, cur == HEM_PANEL_HIDDEN ? HEM_PANEL_OPEN : HEM_PANEL_HIDDEN);
        break;
    }
    case M_FOCUS:
        hem_app_toggle_focus(app);
        break;
    case M_FULLSCREEN:
        hem_app_toggle_fullscreen(app);
        break;
    case M_RESET_LAYOUT:
        memset(app->w->layout, 0, sizeof *app->w->layout);
        hem_app_focus_drop(app);
        hem_prefs_save(&app->prefs);
        break;
    case M_FIT:
        fit_view(app);
        break;
    case M_ORTHO:
        hem_app_set_projection(app, !app->w->v3d.ortho);
        break;
    case M_FRAME_SEL:
        hem_app_frame3d(app, 1);
        break;
    case M_NEW_PROJECT:
        app->new_choice = 0;
        hem_sheet_open(app, HEM_SHEET_NEW_PROJECT);
        break;
    case M_CAPS_PAGE:
        app->caps_page_open = 1;
        app->start_open = 0;
        break;
    case M_GRID3D:
        app->prefs.grid3d = !app->prefs.grid3d;
        hem_prefs_save(&app->prefs);
        break;
    case M_SCROLL_ZOOM: /* trackpads: zoom like a wheel instead of pan / orbit */
        app->prefs.scroll_zoom = !app->prefs.scroll_zoom;
        hem_prefs_save(&app->prefs);
        break;
    case M_UI_LARGER: /* the interface size, in 25 % steps from 75 % up to 200 % */
        hem_app_step_ui_size(app, 1);
        break;
    case M_UI_SMALLER:
        hem_app_step_ui_size(app, -1);
        break;
    case M_UI_ACTUAL:
        hem_app_step_ui_size(app, 0);
        break;
    case M_PREV_SLICE:
        app->w->view.index = app->w->view.index > 0 ? app->w->view.index - 1 : 0;
        break;
    case M_NEXT_SLICE:
        if (sim->has_setup) {
            const uint32_t nmax[3] = {sim->setup.nx, sim->setup.ny, sim->setup.nz};
            if ((uint32_t)app->w->view.index + 1 < nmax[app->w->view.axis]) {
                app->w->view.index++;
            }
        }
        break;
    case M_AGENT_LINK:
        if (hem_agent_running(app)) {
            app->request_agent = 2;
        } else {
            app->request_agent = 1;
            app->agent_card = 1; /* show where to connect */
        }
        break;
    case M_AGENT_CARD:
        app->agent_card = !app->agent_card;
        break;
    case M_AGENT_COPY:
        if (hem_agent_running(app)) {
            char cfg[512];
            hem_agent_config(app, cfg, sizeof cfg);
            glfwSetClipboardString(app->w->window, cfg);
            hem_app_notice(app, HEM_COL_ACCENT, "Client configuration copied");
        }
        break;
    case M_SHORTCUTS:
        hem_sheet_open(app, HEM_SHEET_SHORTCUTS);
        break;
    case M_DOCS:
        if (hem_open_url(HEM_DOCS_URL) != 0) {
            HEM_WARN("cannot open a browser; the documentation is at %s", HEM_DOCS_URL);
        }
        break;
    case M_VALIDATION:
        hem_sheet_open(app, HEM_SHEET_VALIDATION);
        break;
    case M_ABOUT:
        hem_sheet_open(app, HEM_SHEET_ABOUT);
        break;
    case M_PALETTE:
        hem_sheet_open(app, HEM_SHEET_PALETTE);
        break;
    case M_RENAME:
        hem_app_rename_start(app);
        break;
    case M_HIDE:
        hem_app_visibility(app,
                           hem_app_object_hidden(app, app->sel_index) ? HEM_VIS_SHOW : HEM_VIS_HIDE,
                           app->sel_index);
        break;
    case M_ISOLATE:
        hem_app_visibility(app, HEM_VIS_ISOLATE, app->sel_index);
        break;
    case M_SHOW_ALL:
        hem_app_visibility(app, HEM_VIS_SHOW_ALL, -1);
        break;
    case M_NEW_SKETCH:
        (void)hem_sketch_new(app, "XY");
        break;
    case M_PROBE_AT:
        if (app->w->point_valid) {
            hem_app_probe_at(app, app->w->point);
        }
        break;
    case M_SLICE_SEL:
        hem_app_slice_through_selection(app);
        break;
    case M_SLICE_CROSS:
        if (app->w->point_valid) {
            hem_app_slice_across(app, app->w->point);
        }
        break;
    case M_COPY_VALUE:
        hem_app_copy_value(app);
        break;
    case M_COPY_PROBES:
        hem_app_copy_probes(app);
        break;
    case M_TL_START:
        if (app->tl.count > 0) {
            app->tl.playing = 0;
            hem_timeline_seek(&app->tl, 0);
        }
        break;
    case M_TL_LIVE:
        hem_timeline_live(&app->tl);
        break;
    case M_TL_PLANE:
        hem_app_show_recorded_plane(app);
        break;
    case M_TL_IN:
        hem_timeline_set_in_here(&app->tl);
        break;
    case M_TL_OUT:
        hem_timeline_set_out_here(&app->tl);
        break;
    case M_TL_CLEAR_IN:
        hem_tl_clear_in(&app->tl.marks);
        break;
    case M_TL_CLEAR_OUT:
        hem_tl_clear_out(&app->tl.marks);
        break;
    case M_TL_CLEAR_LOOP:
        hem_tl_clear_loop(&app->tl.marks);
        break;
    case M_TL_MARK_ADD:
        hem_timeline_marker_here(&app->tl, 1);
        break;
    case M_TL_MARK_REMOVE:
        hem_timeline_marker_here(&app->tl, 0);
        break;
    case M_TL_MARK_PREV:
    case M_TL_MARK_NEXT:
        hem_timeline_go_marker(&app->tl, id == M_TL_MARK_NEXT ? 1 : -1);
        break;
    case M_TL_MARK_CLEAR:
        app->tl.marks.n = 0;
        break;
    case M_LOG_COPY_LINE: /* the line the menu was opened on, else the latest */
        hem_app_copy_log(app,
                         app->ctx_log_line >= 0 ? app->ctx_log_line : (int)app->log_view.count - 1);
        break;
    case M_LOG_COPY_ALL:
        hem_app_copy_log(app, -1);
        break;
    case M_LOG_CLEAR:
        hem_app_clear_log(app);
        break;
    case M_COLLAPSE_SCENE:
    case M_COLLAPSE_SIM:
    case M_COLLAPSE_LOG:
        hem_app_toggle_collapsed(app, id - M_COLLAPSE_SCENE);
        break;
    case M_SETTINGS:
        hem_sheet_open(app, HEM_SHEET_SETTINGS);
        break;
    case M_WIN_SCENE:
    case M_WIN_SIM:
    case M_WIN_LOG:
        app->request_window = (id == M_WIN_SCENE ? HEM_WIN_SCENE
                               : id == M_WIN_SIM ? HEM_WIN_SIM
                                                 : HEM_WIN_LOG) +
                              1;
        break;
    case M_WIN_DOCK:
        app->request_windows_dock = 1;
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ geometry */

typedef struct Geo {
    float item_h, sep_h, pad, check_x, text_x, right_pad, key_gap, arrow_w;
} Geo;

static Geo geo(const App *app) {
    Geo g;
    g.item_h = S(HEM_UI_MENU_ROW);
    g.sep_h = S(HEM_UI_MENU_SEP_H);
    g.pad = S(HEM_UI_S1);
    g.check_x = S(HEM_UI_S3);
    g.text_x = S(HEM_UI_S8);
    g.right_pad = S(HEM_UI_S4);
    g.key_gap = S(HEM_UI_S6);
    g.arrow_w = S(HEM_UI_S3);
    return g;
}

static float list_height(const App *app, const MList *l) {
    const Geo g = geo(app);
    float h = 2 * g.pad;
    for (int i = 0; i < l->n; ++i) {
        h += l->it[i].kind == MI_SEP ? g.sep_h : g.item_h;
    }
    return h;
}

static float list_width(App *app, const MList *l) {
    const Geo g = geo(app);
    const struct nk_user_font *f = app->w->nk->style.font;
    float lw = 0, kw = 0;
    int subs = 0;
    for (int i = 0; i < l->n; ++i) {
        const MItem *it = &l->it[i];
        lw = fmaxf(lw, f->width(f->userdata, f->height, it->label, (int)strlen(it->label)));
        if (it->key[0]) {
            kw = fmaxf(kw, f->width(f->userdata, f->height, it->key, (int)strlen(it->key)));
        }
        subs |= it->kind == MI_SUB;
    }
    float w = g.text_x + lw + (kw > 0 ? g.key_gap + kw : 0) + (subs ? g.key_gap + g.arrow_w : 0) +
              g.right_pad;
    w = fmaxf(w, S(HEM_UI_MENU_MIN_W));
    return fminf(w, S(HEM_UI_MENU_MAX_W));
}

/* y of item i inside a list starting at y0 */
static float item_y(const App *app, const MList *l, float y0, int i) {
    const Geo g = geo(app);
    float y = y0 + g.pad;
    for (int k = 0; k < i; ++k) {
        y += l->it[k].kind == MI_SEP ? g.sep_h : g.item_h;
    }
    return y;
}

/* Item under (mx, my) in a list drawn in r and scrolled by `scroll` px, or -1. */
static int item_at(const App *app, const MList *l, struct nk_rect r, float scroll, float mx,
                   float my) {
    if (mx < r.x || mx >= r.x + r.w || my < r.y || my >= r.y + r.h) {
        return -1;
    }
    const Geo g = geo(app);
    float y = r.y + g.pad - scroll;
    for (int i = 0; i < l->n; ++i) {
        const float h = l->it[i].kind == MI_SEP ? g.sep_h : g.item_h;
        if (my >= y && my < y + h) {
            return inert(l->it[i].kind) ? -1 : i;
        }
        y += h;
    }
    return -1;
}

static int first_item(const MList *l) {
    for (int i = 0; i < l->n; ++i) {
        if (!inert(l->it[i].kind)) {
            return i;
        }
    }
    return -1;
}

static int next_item(const MList *l, int from, int dir) {
    if (l->n == 0) {
        return -1;
    }
    int i = from;
    for (int k = 0; k < l->n; ++k) {
        i = i < 0 ? (dir > 0 ? 0 : l->n - 1) : (i + dir + l->n) % l->n;
        if (!inert(l->it[i].kind)) {
            return i;
        }
    }
    return from;
}

/* ------------------------------------------------------------------ bar */

static float title_width(App *app, int i) {
    const struct nk_user_font *f = app->w->nk->style.font;
    return f->width(f->userdata, f->height, k_titles[i], (int)strlen(k_titles[i])) + S(HEM_UI_S5);
}

float hem_menu_bar_width(App *app) {
    if (app->native_menu) {
        return 0.0f; /* the titles are in the system menu bar */
    }
    float w = 0;
    for (int i = 0; i < N_MENUS; ++i) {
        w += title_width(app, i);
    }
    return w;
}

/* The menu bar in the accessibility tree only (macOS, where the menus are in the system menu
 * bar): a menu item per title, at no width, that opens and closes the menu in the window. */
static void menu_bar_tree(App *app, struct nk_rect r, float h) {
    struct nk_context *ctx = app->w->nk;
    HemA11yNode *bar = hem_a11y_ui_add(ctx, HEM_A11Y_MENU_BAR, "Menus", nk_rect(r.x, r.y, 0, r.h));
    if (!bar) {
        return;
    }
    hem_a11y_ui_enter(bar);
    int open_at = -1;
    for (int i = 0; i < N_MENUS; ++i) {
        const struct nk_rect t = nk_rect(r.x, r.y + (r.h - h) * 0.5f, 0, h);
        app->w->menu_title[i] = (HemRect){t.x, t.y, t.w, t.h}; /* where its menu opens */
        const int open = app->w->menu_open == i + 1;
        HemA11yNode *mi = hem_a11y_ui_add(ctx, HEM_A11Y_MENU_ITEM, k_titles[i], t);
        if (mi) {
            mi->expanded = (signed char)open;
            mi->actions = HEM_A11Y_ACT_CLICK | (open ? HEM_A11Y_ACT_COLLAPSE : HEM_A11Y_ACT_EXPAND);
            if (hem_a11y_ui_take(
                    mi, HEM_A11Y_ACT_CLICK | HEM_A11Y_ACT_EXPAND | HEM_A11Y_ACT_COLLAPSE, NULL)) {
                open_at = open ? N_MENUS : i;
            }
        }
    }
    hem_a11y_ui_close();
    if (open_at == N_MENUS) {
        hem_menu_close(app);
    } else if (open_at >= 0) {
        hem_menu_open(app, open_at, 1);
    }
}

void hem_menu_bar_draw(App *app, struct nk_rect r) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const float h = S(HEM_UI_MENU_ROW);
    float x = r.x;
    if (app->native_menu) {
        /* the titles are in the system menu bar; the window draws none and takes no pointer
         * on them, but the tree keeps the same menu bar as elsewhere, so agents and tree
         * readers find the same menus on every platform: a title used there opens its menu
         * in the window, from the bar's place, as from the keyboard */
        app->w->menu_count = 0;
        menu_bar_tree(app, r, h);
        return;
    }
    app->w->menu_count = N_MENUS;
    /* for screen readers: a menu bar of menu items that open their menus */
    HemA11yNode *bar = hem_a11y_ui_add(ctx, HEM_A11Y_MENU_BAR, "Menus", r);
    hem_a11y_ui_enter(bar);
    int open_at = -1;
    for (int i = 0; i < N_MENUS; ++i) {
        const float w = title_width(app, i);
        const struct nk_rect t = nk_rect(x, r.y + (r.h - h) * 0.5f, w, h);
        app->w->menu_title[i] = (HemRect){t.x, t.y, t.w, t.h};
        const int open = app->w->menu_open == i + 1;
        HemA11yNode *mi = hem_a11y_ui_add(ctx, HEM_A11Y_MENU_ITEM, k_titles[i], t);
        if (mi) {
            mi->expanded = (signed char)open;
            mi->actions = HEM_A11Y_ACT_CLICK | (open ? HEM_A11Y_ACT_COLLAPSE : HEM_A11Y_ACT_EXPAND);
            if (hem_a11y_ui_take(
                    mi, HEM_A11Y_ACT_CLICK | HEM_A11Y_ACT_EXPAND | HEM_A11Y_ACT_COLLAPSE, NULL)) {
                open_at = open ? N_MENUS : i; /* N_MENUS: close the open one */
            }
        }
        const int hover = !app->w->menu_open && !app->sheet && !app->confirm_open &&
                          nk_input_is_mouse_hovering_rect(&ctx->input, t);
        if (open || hover) {
            nk_fill_rect(cv, t, hem_theme_radius(HEM_UI_R_SM) * app->w->scale,
                         hem_nk(open ? HEM_COL_PRESSED : HEM_COL_HOVER, 255));
        }
        const int n = (int)strlen(k_titles[i]);
        const float tw = f->width(f->userdata, f->height, k_titles[i], n);
        nk_draw_text(
            cv, nk_rect(t.x + (w - tw) * 0.5f, t.y + (h - f->height) * 0.5f, tw + 2, f->height),
            k_titles[i], n, f, hem_nk(HEM_COL_NONE, 0),
            hem_nk(open || hover ? HEM_COL_TITLE : HEM_COL_TEXT, 255));
        x += w;
    }
    if (bar) {
        hem_a11y_ui_close();
    }
    if (open_at == N_MENUS) {
        hem_menu_close(app);
    } else if (open_at >= 0) {
        hem_menu_open(app, open_at, 1); /* as from the keyboard: the first item is hot */
    }
}

int hem_menu_for_letter(int letter) {
    const int c = toupper(letter);
    for (int i = 0; i < N_MENUS; ++i) {
        if (k_titles[i][0] == c) {
            return i;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ open / close */

static void refresh_recent(App *app) {
    if (!app->examples_dir[0]) {
        (void)hem_path_examples_dir(app->examples_dir, sizeof app->examples_dir);
    }
    for (int i = 0; i < app->prefs.n_recent && i < HEM_RECENT_MAX; ++i) {
        app->recent_ok[i] = (unsigned char)hem_path_is_file(app->prefs.recent[i]);
    }
}

/* Bring up to date what menu `index` shows as it opens. */
static void menu_refresh(App *app, int index) {
    if (index == MENU_FILE) {
        refresh_recent(app);
    }
    if (index == MENU_EDIT && app->sim.has_scene) {
        hem_checks_run(&app->sim.scene, &app->checks);
        if (!hem_app_cap_on(app, "physics.em")) {
            app->checks.n = 0; /* the pre-run checks are the electromagnetic run's */
        } /* Fixes lists what is wrong now */
        app->checks_frame = app->frame;
    }
}

void hem_menu_open(App *app, int index, int keyboard) {
    if (index < 0 || index >= N_MENUS) {
        return;
    }
    menu_refresh(app, index);
    app->ctx_log_line = -1; /* Copy line from the bar copies the latest line */
    app->w->menu_open = index + 1;
    app->w->menu_keyboard = keyboard;
    g_scroll_main = g_scroll_sub = 0.0f;
    app->w->menu_sub = 0;
    app->w->menu_sub_hot = -1;
    MList l;
    menu_items(app, index, &l);
    app->w->menu_hot = keyboard ? first_item(&l) : -1;
}

void hem_menu_close(App *app) {
    app->w->menu_open = 0;
    app->w->menu_sub = 0;
    app->w->menu_hot = app->w->menu_sub_hot = -1;
    app->w->menu_keyboard = 0;
}

void hem_menu_open_at(App *app, int index, const char *item) {
    hem_menu_open(app, index, 1);
    MList l;
    menu_items(app, index, &l);
    for (int i = 0; item && i < l.n; ++i) {
        if (inert(l.it[i].kind)) {
            continue;
        }
        const size_t n = strlen(item);
        int same = n > 0;
        for (size_t k = 0; k < n && same; ++k) {
            same = tolower((unsigned char)l.it[i].label[k]) == tolower((unsigned char)item[k]);
        }
        if (same) {
            app->w->menu_hot = i;
            if (l.it[i].kind == MI_SUB && l.it[i].enabled) {
                app->w->menu_sub = i + 1;
                MList s;
                sub_items(app, l.it[i].id, &s);
                app->w->menu_sub_hot = first_item(&s);
            }
            break;
        }
    }
}

/* Activate item `i` of the open menu (or of its submenu when `in_sub`). */
static void activate(App *app, const MList *top, const MList *sub, int i, int in_sub) {
    const int menu = app->w->menu_open - 1;
    const MItem *it = in_sub ? &sub->it[i] : &top->it[i];
    if (!it->enabled || inert(it->kind)) {
        return;
    }
    if (it->kind == MI_SUB) {
        app->w->menu_sub = i + 1;
        MList s;
        sub_items(app, it->id, &s);
        app->w->menu_sub_hot = app->w->menu_keyboard ? first_item(&s) : -1;
        return;
    }
    const int id = it->id;
    hem_menu_close(app);
    hem_ui_cancel_press();
    if (id != M_NONE) {
        menu_do(app, menu, id);
    }
}

int hem_menu_key(App *app, HemMenuKey key) {
    if (!app->w->menu_open) {
        return 0;
    }
    MList top, sub;
    menu_items(app, app->w->menu_open - 1, &top);
    sub.n = 0;
    const int sub_at = app->w->menu_sub - 1;
    if (sub_at >= 0 && sub_at < top.n && top.it[sub_at].kind == MI_SUB) {
        sub_items(app, top.it[sub_at].id, &sub);
    }
    const int in_sub = sub.n > 0 && app->w->menu_sub_hot >= 0;
    const int context = app->w->menu_open == MENU_CONTEXT + 1; /* no menus beside it */
    app->w->menu_keyboard = 1;
    switch (key) {
    case HEM_MENU_KEY_UP:
    case HEM_MENU_KEY_DOWN: {
        const int dir = key == HEM_MENU_KEY_DOWN ? 1 : -1;
        if (in_sub) {
            app->w->menu_sub_hot = next_item(&sub, app->w->menu_sub_hot, dir);
        } else {
            app->w->menu_hot = next_item(&top, app->w->menu_hot, dir);
            app->w->menu_sub = 0;
        }
        break;
    }
    case HEM_MENU_KEY_RIGHT:
        if (!in_sub && app->w->menu_hot >= 0 && top.it[app->w->menu_hot].kind == MI_SUB &&
            top.it[app->w->menu_hot].enabled) {
            activate(app, &top, &sub, app->w->menu_hot, 0);
        } else if (!context) {
            hem_menu_open(app, (app->w->menu_open) % N_MENUS, 1);
        }
        break;
    case HEM_MENU_KEY_LEFT:
        if (in_sub || app->w->menu_sub) {
            app->w->menu_sub = 0;
            app->w->menu_sub_hot = -1;
        } else if (!context) {
            hem_menu_open(app, (app->w->menu_open - 2 + N_MENUS) % N_MENUS, 1);
        }
        break;
    case HEM_MENU_KEY_ENTER:
        if (in_sub) {
            activate(app, &top, &sub, app->w->menu_sub_hot, 1);
        } else if (app->w->menu_hot >= 0) {
            activate(app, &top, &sub, app->w->menu_hot, 0);
        }
        break;
    case HEM_MENU_KEY_ESCAPE:
        if (app->w->menu_sub) {
            app->w->menu_sub = 0;
            app->w->menu_sub_hot = -1;
        } else {
            hem_menu_close(app);
        }
        break;
    }
    return 1;
}

/* ------------------------------------------------------------------ scrolling */

/* Scroll a list drawn in r (content px tall): the wheel or trackpad over it (`px` pixels this
 * frame, positive: towards the top), and in keyboard use keep item `hot` in view. */
static void scroll_list(App *app, const MList *l, struct nk_rect r, float content, float *scroll,
                        int hot, float px, int hovered) {
    const float max = fmaxf(0.0f, content - r.h);
    if (hovered && px != 0.0f) {
        *scroll -= px;
    }
    if (app->w->menu_keyboard && hot >= 0) {
        const Geo g = geo(app);
        const float y = item_y(app, l, 0.0f, hot);
        if (y - g.pad < *scroll) {
            *scroll = y - g.pad;
        } else if (y + g.item_h + g.pad > *scroll + r.h) {
            *scroll = y + g.item_h + g.pad - r.h;
        }
    }
    *scroll = *scroll < 0.0f ? 0.0f : (*scroll > max ? max : *scroll);
}

/* ------------------------------------------------------------------ drawing */

/* Why most items are greyed out, shown in place of the shortcut while the pointer or the
 * keyboard is on a disabled item (ISO 9241-110: self-descriptiveness). NULL: no common reason. */
static const char *disabled_reason(const App *app) {
    if (!app->sim.has_scene) {
        return "Open a scene first";
    }
    if (app->sim.sweep_active) {
        return "Not during a port sweep";
    }
    return NULL;
}

/* Draw a menu's list. For screen readers each row is a menu item (checked, disabled, its
 * shortcut, the hot one focused); returns the row a screen reader pressed, or -1. */
static int draw_list(App *app, const MList *l, struct nk_rect r, float scroll, int hot,
                     int open_sub) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const Geo g = geo(app);
    int pressed_row = -1;
    hem_a11y_ui_pane(ctx, HEM_A11Y_MENU, NULL);
    /* a floating layer: glass with the drop shadow, no outline (DESIGN.md, "Glass" and "No
     * rims, no borders"); its text keeps to label and label-2 */
    hem_ui_glass(cv, r, hem_theme_radius(HEM_UI_R_MD) * app->w->scale, HEM_GLASS_SHADOW);
    hem_ui_glass_text(1);
    /* a list taller than the window scrolls: clip to the card, and show where we are */
    const float content = list_height(app, l);
    nk_push_scissor(cv, nk_rect(r.x, r.y + 1, r.w, r.h - 2));
    if (content > r.h + 0.5f) {
        const float th = fmaxf(S(HEM_UI_S6), r.h * r.h / content);
        const float ty = r.y + (r.h - th) * (scroll / (content - r.h));
        nk_fill_rect(cv,
                     nk_rect(r.x + r.w - S(HEM_UI_MENU_SCROLL_X), ty + S(HEM_UI_NUDGE),
                             S(HEM_UI_MENU_SCROLL_W), th - 2 * S(HEM_UI_NUDGE)),
                     S(HEM_UI_R_SCROLL), hem_nk(HEM_COL_SCROLL_DRAG, 255));
    }
    float y = r.y + g.pad - scroll;
    for (int i = 0; i < l->n; ++i) {
        const MItem *it = &l->it[i];
        if (it->kind == MI_SEP) { /* groups are kept apart by space, not a rule */
            y += g.sep_h;
            continue;
        }
        if (it->kind == MI_HEAD) { /* a caption over its group */
            const int hn = (int)strlen(it->label);
            nk_draw_text(cv,
                         nk_rect(r.x + S(HEM_UI_S3),
                                 y + (g.item_h - f->height) * 0.5f + S(HEM_UI_NUDGE),
                                 f->width(f->userdata, f->height, it->label, hn) + 2, f->height),
                         it->label, hn, f, hem_nk(HEM_COL_NONE, 0),
                         hem_nk(hem_ui_text_color(HEM_COL_TEXT_DIM), 255));
            y += g.item_h;
            continue;
        }
        const struct nk_rect row = nk_rect(r.x + S(HEM_UI_S1), y, r.w - S(HEM_UI_S2), g.item_h);
        const int lit = (i == hot || i == open_sub - 1) && it->enabled;
        HemA11yNode *ak = hem_a11y_ui_add(ctx,
                                          it->kind == MI_CHECK   ? HEM_A11Y_MENU_ITEM_CHECK
                                          : it->kind == MI_RADIO ? HEM_A11Y_MENU_ITEM_RADIO
                                                                 : HEM_A11Y_MENU_ITEM,
                                          it->label, row);
        if (ak) {
            /* its shortcut, or why it is greyed out (the same words the menu shows) */
            const char *reason = it->enabled ? NULL : disabled_reason(app);
            snprintf(ak->description, sizeof ak->description, "%s", reason ? reason : it->key);
            ak->disabled = (unsigned char)!it->enabled;
            ak->focused = i == hot;
            if (it->kind == MI_CHECK || it->kind == MI_RADIO) {
                ak->toggled = (signed char)(it->checked != 0);
            }
            if (it->kind == MI_SUB) {
                ak->expanded = (signed char)(i == open_sub - 1);
            }
            if (it->enabled) {
                ak->actions = HEM_A11Y_ACT_CLICK;
                if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL)) {
                    pressed_row = i;
                }
            }
        }
        if (lit) {
            nk_fill_rect(cv, row, hem_theme_radius(HEM_UI_R_SM) * app->w->scale,
                         hem_nk(i == hot ? HEM_COL_PRESSED : HEM_COL_HOVER, 255));
        }
        /* on glass a disabled item is label-2 and an enabled one label (label-3 is never on
         * glass); on the solid fallback, label-3 and label-2 as elsewhere */
        const unsigned col = !it->enabled               ? hem_ui_text_color(HEM_COL_TEXT_DIM)
                             : lit || hem_ui_on_glass() ? HEM_COL_TITLE
                                                        : HEM_COL_TEXT;
        const float cy = y + g.item_h * 0.5f;
        if (it->checked && it->kind == MI_CHECK) {
            const float cx = r.x + g.check_x;
            const float pts[6] = {cx,
                                  cy,
                                  cx + S(HEM_UI_CHECK_ELBOW),
                                  cy + S(HEM_UI_CHECK_ELBOW),
                                  cx + S(HEM_UI_CHECK_W),
                                  cy - S(HEM_UI_S1)};
            nk_stroke_polyline(cv, pts, 3, S(HEM_UI_STROKE_EMPH), hem_nk(HEM_COL_ACCENT, 255));
        } else if (it->checked && it->kind == MI_RADIO) {
            const float d = S(HEM_UI_MENU_DOT);
            nk_fill_rect(cv, nk_rect(r.x + g.check_x + S(HEM_UI_NUDGE), cy - d * 0.5f, d, d),
                         d * 0.5f, hem_nk(HEM_COL_ACCENT, 255));
        } else if (it->checked) { /* an action that is "on" (e.g. the welcome screen) */
            const float d = S(HEM_UI_MENU_DOT);
            nk_fill_rect(cv, nk_rect(r.x + g.check_x + S(HEM_UI_NUDGE), cy - d * 0.5f, d, d),
                         d * 0.5f, hem_nk(hem_ui_text_color(HEM_COL_TEXT_DIM), 255));
        }
        float right = r.x + r.w - g.right_pad;
        if (it->kind == MI_SUB) {
            const float ax = right - S(HEM_UI_S1), s = S(HEM_UI_S1);
            nk_fill_triangle(
                cv, ax - s, cy - s, ax + S(HEM_UI_NUDGE_SM), cy, ax - s, cy + s,
                hem_nk(it->enabled ? HEM_COL_TEXT : hem_ui_text_color(HEM_COL_TEXT_DIM), 255));
            right -= g.arrow_w + S(HEM_UI_S2);
        }
        const float lw = right - (r.x + g.text_x);
        char label[96];
        snprintf(label, sizeof label, "%s", it->label);
        const char *why = !it->enabled && i == hot ? disabled_reason(app) : NULL;
        const char *key = why ? why : it->key;
        if (key[0]) {
            const int kn = (int)strlen(key);
            const float kw = f->width(f->userdata, f->height, key, kn);
            /* label-3 is below 4.5:1 on a fill: on a lit row the shortcut steps up to label-2 */
            nk_draw_text(cv, nk_rect(right - kw, cy - f->height * 0.5f, kw + 2, f->height), key, kn,
                         f, hem_nk(HEM_COL_NONE, 0),
                         hem_nk(lit ? HEM_COL_TEXT : hem_ui_text_color(HEM_COL_TEXT_DIM), 255));
            hem_ui_fit_text(f, label, sizeof label, lw - kw - g.key_gap);
        } else {
            hem_ui_fit_text(f, label, sizeof label, lw);
        }
        const int ln = (int)strlen(label);
        nk_draw_text(cv,
                     nk_rect(r.x + g.text_x, cy - f->height * 0.5f,
                             f->width(f->userdata, f->height, label, ln) + 2, f->height),
                     label, ln, f, hem_nk(HEM_COL_NONE, 0), hem_nk(col, 255));
        y += g.item_h;
    }
    nk_push_scissor(cv, r);
    hem_ui_glass_text(0);
    return pressed_row;
}

static void begin_popup(App *app, const char *name, struct nk_rect r) {
    struct nk_context *ctx = app->w->nk;
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    if (nk_begin(ctx, name, r, NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT)) {
        nk_window_set_focus(ctx, name); /* above the panels */
    }
}

static void end_popup(App *app) {
    struct nk_context *ctx = app->w->nk;
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}

static int over(HemRect r, float x, float y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

void hem_menu_frame(App *app) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_input *in = &ctx->input;
    const float mx = in->mouse.pos.x, my = in->mouse.pos.y;
    const int pressed = nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT);
    const int released = nk_input_is_mouse_released(in, NK_BUTTON_LEFT);
    const int moved = in->mouse.delta.x != 0.0f || in->mouse.delta.y != 0.0f;
    if (app->confirm_open || app->sheet) {
        hem_menu_close(app);
        return;
    }
    /* titles: a press opens or closes a menu; moving along the bar switches */
    int title = -1;
    for (int i = 0; i < app->w->menu_count; ++i) {
        if (over(app->w->menu_title[i], mx, my)) {
            title = i;
        }
    }
    if (pressed && title >= 0) {
        if (app->w->menu_open == title + 1) {
            hem_menu_close(app);
        } else {
            hem_menu_open(app, title, 0);
        }
        return;
    }
    if (!app->w->menu_open) {
        return;
    }
    const int context = app->w->menu_open == MENU_CONTEXT + 1;
    if (title >= 0 && moved && app->w->menu_open != title + 1 && !context) {
        hem_menu_open(app, title, 0);
    }

    const int menu = app->w->menu_open - 1;
    MList top, sub;
    menu_items(app, menu, &top);
    sub.n = 0;
    const Geo g = geo(app);
    const float W = (float)app->w->fb_w, H = (float)app->w->fb_h;
    struct nk_rect mr = nk_rect(0, app->w->r_status.y + app->w->r_status.h + S(HEM_UI_S1),
                                list_width(app, &top), list_height(app, &top));
    if (context) { /* at the pointer; above it when there is no room below */
        mr.x = app->ctx_x;
        mr.y = app->ctx_y;
        if (mr.y + mr.h > H - S(HEM_UI_S2) && app->ctx_y - mr.h >= S(HEM_UI_S2)) {
            mr.y = app->ctx_y - mr.h;
        }
        mr.y = fmaxf(S(HEM_UI_S2), mr.y);
    } else {
        mr.x = app->w->menu_title[menu].x;
    }
    if (mr.x + mr.w > W - S(HEM_UI_S2)) {
        mr.x = W - S(HEM_UI_S2) - mr.w;
    }
    /* no taller than the window: the rest scrolls (wheel, or the keys keep the item in view) */
    const float main_content = mr.h;
    mr.h = fminf(mr.h, H - S(HEM_UI_S2) - mr.y);
    scroll_list(app, &top, mr, main_content, &g_scroll_main, app->w->menu_hot,
                (float)app->w->scroll_px_y, over((HemRect){mr.x, mr.y, mr.w, mr.h}, mx, my));
    app->w->menu_drop = (HemRect){mr.x, mr.y, mr.w, mr.h};

    /* the submenu beside the item it belongs to */
    struct nk_rect sr = nk_rect(0, 0, 0, 0);
    const int sub_at = app->w->menu_sub - 1;
    if (sub_at >= 0 && sub_at < top.n && top.it[sub_at].kind == MI_SUB && top.it[sub_at].enabled) {
        sub_items(app, top.it[sub_at].id, &sub);
        if (sub_at != g_scroll_sub_at) {
            g_scroll_sub = 0.0f;
            g_scroll_sub_at = sub_at;
        }
        sr.w = list_width(app, &sub);
        sr.h = list_height(app, &sub);
        sr.x = mr.x + mr.w - S(HEM_UI_S1);
        if (sr.x + sr.w > W - S(HEM_UI_S2)) {
            sr.x = mr.x - sr.w + S(HEM_UI_S1); /* no room on the right: open to the left */
        }
        sr.y = item_y(app, &top, mr.y - g_scroll_main, sub_at) - g.pad;
        const float sub_content = sr.h;
        if (sr.y + sr.h > H - S(HEM_UI_S2)) {
            sr.y = fmaxf(S(HEM_UI_S2), H - S(HEM_UI_S2) - sr.h);
        }
        sr.h = fminf(sr.h, H - S(HEM_UI_S2) - sr.y);
        scroll_list(app, &sub, sr, sub_content, &g_scroll_sub, app->w->menu_sub_hot,
                    (float)app->w->scroll_px_y, over((HemRect){sr.x, sr.y, sr.w, sr.h}, mx, my));
    } else {
        app->w->menu_sub = 0;
    }
    app->w->menu_subr = (HemRect){sr.x, sr.y, sr.w, sr.h};

    /* pointer */
    const int in_sub = sub.n > 0 ? item_at(app, &sub, sr, g_scroll_sub, mx, my) : -1;
    const int in_main = item_at(app, &top, mr, g_scroll_main, mx, my);
    const int on_sub = sub.n > 0 && over(app->w->menu_subr, mx, my);
    const int on_main = over(app->w->menu_drop, mx, my);
    if (moved && (on_sub || on_main)) {
        app->w->menu_keyboard = 0;
    }
    if (!app->w->menu_keyboard) {
        if (in_sub >= 0) {
            app->w->menu_sub_hot = in_sub;
            app->w->menu_hot = sub_at;
        } else if (in_main >= 0) {
            app->w->menu_hot = in_main;
            if (top.it[in_main].kind == MI_SUB && top.it[in_main].enabled) {
                if (app->w->menu_sub != in_main + 1) {
                    app->w->menu_sub = in_main + 1;
                    app->w->menu_sub_hot = -1;
                }
            } else {
                app->w->menu_sub = 0;
                app->w->menu_sub_hot = -1;
            }
        } else if (!on_sub) {
            app->w->menu_sub_hot = -1;
            if (!app->w->menu_sub) {
                app->w->menu_hot = -1;
            }
        }
    }
    if (released && in_sub >= 0) {
        activate(app, &top, &sub, in_sub, 1);
        return;
    }
    if (released && in_main >= 0 && top.it[in_main].kind != MI_SUB) {
        activate(app, &top, &sub, in_main, 0);
        return;
    }
    const int right = nk_input_is_mouse_pressed(in, NK_BUTTON_RIGHT);
    if ((pressed || right) && !on_main && !on_sub && title < 0) {
        app->ctx_px = mx; /* a right click elsewhere opens the menu of that place */
        app->ctx_py = my;
        hem_menu_close(app); /* a press anywhere else closes the menu (and goes no further) */
        hem_ui_cancel_press();
        return;
    }

    begin_popup(app, "menu_drop", mr);
    const int sr_main = draw_list(app, &top, mr, g_scroll_main,
                                  app->w->menu_sub ? -1 : app->w->menu_hot, app->w->menu_sub);
    end_popup(app);
    int sr_sub = -1;
    if (sub.n > 0) {
        begin_popup(app, "menu_sub", sr);
        sr_sub = draw_list(app, &sub, sr, g_scroll_sub, app->w->menu_sub_hot, 0);
        end_popup(app);
    }
    /* a screen reader pressed an item: as a click would */
    if (sr_sub >= 0) {
        activate(app, &top, &sub, sr_sub, 1);
    } else if (sr_main >= 0) {
        activate(app, &top, &sub, sr_main, 0);
    }
}

/* ------------------------------------------------------------------ commands */

/* " › " between the parts of a command's path */
#define PATH_SEP " \xe2\x80\xba "

static void command_at(HemCommand *c, int menu, const char *parent, const MItem *it) {
    memset(c, 0, sizeof *c);
    c->menu = menu;
    c->id = it->id;
    c->enabled = it->enabled;
    c->checked = it->checked && (it->kind == MI_CHECK || it->kind == MI_RADIO);
    if (parent) {
        snprintf(c->path, sizeof c->path, "%s" PATH_SEP "%s" PATH_SEP "%s", k_titles[menu], parent,
                 it->label);
    } else {
        snprintf(c->path, sizeof c->path, "%s" PATH_SEP "%s", k_titles[menu], it->label);
    }
    snprintf(c->key, sizeof c->key, "%s", it->key);
}

/* The capability of an item that is off, into c->off (its parent's when the parent is off). */
static void mark_off(const App *app, HemCommand *c, const MItem *parent, const MItem *it) {
    const char *cap = parent && parent->cap && !hem_app_cap_on(app, parent->cap) ? parent->cap
                      : it->cap && !hem_app_cap_on(app, it->cap)                 ? it->cap
                                                                                 : NULL;
    snprintf(c->off, sizeof c->off, "%s", cap ? cap : "");
}

static int commands(App *app, HemCommand *out, int max) {
    int n = 0;
    for (int m = 0; m < N_MENUS && n < max; ++m) {
        MList top;
        menu_items(app, m, &top);
        for (int i = 0; i < top.n && n < max; ++i) {
            const MItem *it = &top.it[i];
            if (inert(it->kind)) {
                continue;
            }
            if (it->kind != MI_SUB) {
                if (it->id != M_NONE) {
                    command_at(&out[n], m, NULL, it);
                    mark_off(app, &out[n++], NULL, it);
                }
                continue;
            }
            MList sub;
            sub_items(app, it->id, &sub);
            for (int k = 0; k < sub.n && n < max; ++k) {
                const MItem *si = &sub.it[k];
                if (!inert(si->kind) && si->id != M_NONE) {
                    command_at(&out[n], m, it->label, si);
                    mark_off(app, &out[n], it, si);
                    out[n].enabled = out[n].enabled && it->enabled;
                    ++n;
                }
            }
        }
    }
    /* every tool (the Tools tab's, by its title and one line), those of capabilities that are
     * off only when they are kept: picking one opens it in the Tools tab */
    for (int i = 0; i < hem_operator_count() && n < max; ++i) {
        const HemOperator *op = hem_operator_at(i);
        if (!hem_tool_listed(op)) {
            continue;
        }
        const char *cap = hem_operator_capability(op);
        const int on = hem_app_cap_on(app, cap);
        if (!on && !g_keep_off) {
            continue;
        }
        HemCommand *c = &out[n++];
        memset(c, 0, sizeof *c);
        c->menu = MENU_HELP;
        c->id = M_TOOL0 + i;
        c->enabled = app->sim.has_scene && !app->sim.sweep_active;
        snprintf(c->path, sizeof c->path, "Tools" PATH_SEP "%s", op->title);
        snprintf(c->key, sizeof c->key, "%s", hem_operator_shortcut(op));
        snprintf(c->off, sizeof c->off, "%s", on ? "" : cap);
    }
    /* the view's navigation, findable by its words: the view no longer draws a hint line, so
     * the palette lists each gesture (WCAG 2.2 3.3.2); picking one opens the shortcuts list */
    static const char *const nav[][2] = {
        {"Orbit the 3D view, pan the slice", "Drag or two fingers"},
        {"Pan the view", "Shift+drag"},
        {"Zoom about the pointer", "Pinch or " MOD "scroll"},
        {"Select an object in the 3D view", "Click"},
        {"Fit the view", "F"},
    };
    for (size_t k = 0; k < sizeof nav / sizeof nav[0] && n < max; ++k) {
        HemCommand *c = &out[n++];
        memset(c, 0, sizeof *c);
        c->menu = MENU_HELP;
        c->id = M_SHORTCUTS;
        c->enabled = 1;
        snprintf(c->path, sizeof c->path, "Navigate" PATH_SEP "%s", nav[k][0]);
        snprintf(c->key, sizeof c->key, "%s", nav[k][1]);
    }
    return n;
}

int hem_menu_commands(App *app, HemCommand *out, int max) {
    return commands(app, out, max);
}

int hem_menu_commands_all(App *app, HemCommand *out, int max) {
    g_keep_off = 1;
    const int n = commands(app, out, max);
    g_keep_off = 0;
    return n;
}

int hem_menu_run_off(App *app, const HemCommand *cmd) {
    if (!cmd || !cmd->off[0]) {
        hem_menu_run(app, cmd);
        return 0;
    }
    const HemCapability *c = hem_capability_find(cmd->off);
    char err[256];
    if (hem_app_set_capability(app, cmd->off, 1, err, sizeof err) != 0) {
        hem_app_notice(app, HEM_COL_WARN, "%s", err);
        return -1;
    }
    /* the command as the menus show it now that its capability is on */
    static HemCommand now[512];
    const int n = commands(app, now, 512);
    for (int i = 0; i < n; ++i) {
        if (now[i].menu == cmd->menu && now[i].id == cmd->id &&
            strcmp(now[i].path, cmd->path) == 0) {
            if (now[i].enabled) {
                hem_menu_run(app, &now[i]);
                return 0;
            }
            break;
        }
    }
    hem_app_notice(app, HEM_COL_ACCENT, "%s turned on", c ? c->title : cmd->off);
    return 0;
}
void hem_menu_run(App *app, const HemCommand *cmd) {
    app->ctx_log_line = -1;
    if (cmd && cmd->enabled && cmd->id != M_NONE) {
        menu_do(app, cmd->menu, cmd->id);
    }
}

int hem_menu_insert_rows(const App *app, const char **labels, int *kinds, int max) {
    /* the Insert menu's rows as shown (captions with nothing under them are dropped) */
    MList l;
    l.n = 0;
    insert_items(app, &l);
    hide_off(app, &l);
    int n = 0;
    for (int i = 0; i < l.n && n < max; ++i) {
        const MItem *it = &l.it[i];
        if (it->kind == MI_HEAD) {
            labels[n] = strcmp(it->label, k_insert_design) == 0 ? k_insert_design : NULL;
            for (size_t h = 0; h < sizeof k_insert_heads / sizeof k_insert_heads[0]; ++h) {
                if (strcmp(k_insert_heads[h], it->label) == 0) {
                    labels[n] = k_insert_heads[h];
                }
            }
            kinds[n++] = -2;
        } else if (it->id == M_NEW_SKETCH) {
            labels[n] = k_new_sketch;
            kinds[n++] = -3;
        } else if (it->id >= M_ADD0 &&
                   it->id < M_ADD0 + (int)(sizeof k_add_kind / sizeof k_add_kind[0])) {
            labels[n] = k_add_items[it->id - M_ADD0];
            kinds[n++] = k_add_kind[it->id - M_ADD0];
        }
    }
    return n;
}

/* ------------------------------------------------------------------ context menus */

static int inside(HemRect r, float x, float y) {
    return r.w > 0.0f && r.h > 0.0f && over(r, x, y);
}

/* The place under (x, y), or -1 for none. `tree`: a scene tree row is under it. */
static int context_at(const App *app, float x, float y, int tree) {
    if (inside(app->w->r_timeline, x, y)) {
        return HEM_CTX_TIMELINE;
    }
    if (inside(app->w->r_view, x, y)) {
        const int mode = app->w->view_mode;
        return mode == 1 || mode == 2 || mode >= 4 ? HEM_CTX_PLOT : HEM_CTX_VIEW;
    }
    if (inside(app->w->r_scene, x, y) && tree) {
        return HEM_CTX_TREE;
    }
    if (inside(app->w->r_probes, x, y) &&
        (app->win_index > 0 || app->w->layout->right == HEM_PANEL_OPEN)) {
        return HEM_CTX_PLOT;
    }
    if (inside(app->w->r_log, x, y)) {
        return HEM_CTX_LOG;
    }
    if (inside(app->w->r_left, x, y) || inside(app->w->r_right, x, y)) {
        return HEM_CTX_PANELS;
    }
    return -1;
}

void hem_menu_context_open(App *app, HemContext where, float x, float y, int keyboard) {
    if (app->confirm_open || app->sheet || (app->start_open && app->win_index == 0)) {
        return; /* the start screen covers the main window's middle only */
    }
    hem_menu_close(app);
    app->ctx_where = (int)where;
    app->ctx_x = x;
    app->ctx_y = y;
    app->ctx_panel = inside(app->w->r_right, x, y) ? 1 : (inside(app->w->r_log, x, y) ? 2 : 0);
    app->ctx_log_line = where == HEM_CTX_LOG ? app->log_line_hit - 1 : -1;
    app->w->menu_open = MENU_CONTEXT + 1;
    app->w->menu_keyboard = keyboard;
    g_scroll_main = g_scroll_sub = 0.0f;
    MList l;
    menu_items(app, MENU_CONTEXT, &l);
    app->w->menu_hot = keyboard ? first_item(&l) : -1;
}

void hem_menu_context_frame(App *app) {
    const struct nk_input *in = &app->w->nk->input;
    const struct nk_mouse_button *b = &in->mouse.buttons[NK_BUTTON_RIGHT];
    const float mx = in->mouse.pos.x, my = in->mouse.pos.y;
    const int tree = app->ctx_tree_hit;
    app->ctx_tree_hit = 0;
    const int log_line = app->log_line_hit;
    app->log_line_hit = 0;
    if (!b->clicked) {
        return;
    }
    if (b->down) { /* the press: where a click must end to count (a right drag pans) */
        app->ctx_px = mx;
        app->ctx_py = my;
        return;
    }
    if (fabsf(mx - app->ctx_px) + fabsf(my - app->ctx_py) >= S(HEM_UI_S1) || app->w->menu_open) {
        return;
    }
    const int where = context_at(app, mx, my, tree);
    if (where < 0) {
        return;
    }
    if (where == HEM_CTX_VIEW && app->w->view_mode == 3 && app->sim.has_scene) {
        /* on an object: it is selected (and its commands lead the menu) */
        const HemPick pk = hem_view3d_pick(&app->w->v3d, &app->sim.scene, mx, my);
        app->sel_kind = pk.kind;
        app->sel_index = pk.index;
    }
    app->log_line_hit = log_line; /* the line the menu is about */
    hem_menu_context_open(app, (HemContext)where, mx, my, 0);
    app->log_line_hit = 0;
}

void hem_menu_context_key(App *app) {
    const float mx = (float)app->w->mouse_x, my = (float)app->w->mouse_y;
    const int selected = hem_sel_item(app->sel_kind) >= 0;
    int where = context_at(app, mx, my, selected);
    float x = mx, y = my;
    if (where < 0) { /* the pointer is elsewhere: the working area's menu, in its middle */
        where = HEM_CTX_VIEW;
        x = app->w->r_view.x + app->w->r_view.w * 0.5f;
        y = app->w->r_view.y + app->w->r_view.h * 0.5f;
    }
    hem_menu_context_open(app, (HemContext)where, x, y, 1);
}

/* ------------------------------------------------------------------ system menu bar */

/* The same menus in the macOS menu bar (src/platform/menubar_macos.c): its rows come from
 * menu_items / sub_items each time a menu opens and its items run through menu_do, so both
 * bars always hold the same commands. */

static int native_kind(MiKind k) {
    switch (k) {
    case MI_CHECK:
        return HEM_MENUBAR_CHECK;
    case MI_RADIO:
        return HEM_MENUBAR_RADIO;
    case MI_SUB:
        return HEM_MENUBAR_SUB;
    case MI_SEP:
        return HEM_MENUBAR_SEP;
    case MI_HEAD:
        return HEM_MENUBAR_HEAD;
    default:
        return HEM_MENUBAR_ACTION;
    }
}

static const char *native_title(void *user, int menu) {
    (void)user;
    return menu >= 0 && menu < N_MENUS ? k_titles[menu] : "";
}

static int native_rows(void *user, int menu, int sub, HemMenubarRow *out, int max) {
    App *app = (App *)user;
    MList l;
    if (sub) {
        sub_items(app, sub, &l);
    } else {
        menu_items(app, menu, &l);
    }
    /* the in-window menus close while a question is asked; these do nothing meanwhile */
    const int blocked = app->confirm_open;
    int n = 0;
    for (int i = 0; i < l.n && n < max; ++i) {
        const MItem *it = &l.it[i];
        HemMenubarRow *r = &out[n++];
        r->kind = native_kind(it->kind);
        r->item = it->id;
        r->enabled = it->enabled && !blocked;
        r->checked = it->checked;
        snprintf(r->label, sizeof r->label, "%s", it->label);
        snprintf(r->key, sizeof r->key, "%s", it->key);
    }
    return n;
}

static void native_prepare(void *user, int menu) {
    menu_refresh((App *)user, menu);
}

static void native_run(void *user, int menu, int id) {
    App *app = (App *)user;
    if (app->confirm_open || id == M_NONE || menu < 0 || menu >= N_MENUS) {
        return;
    }
    app->sheet = HEM_SHEET_NONE; /* as from the palette: the command may open a sheet */
    hem_menu_close(app);
    hem_ui_cancel_press();
    menu_do(app, menu, id);
    app->t_active = glfwGetTime(); /* a frame now, even when the loop was idle */
    glfwPostEmptyEvent();
}

int hem_menu_native_install(App *app) {
    HemMenubarModel m;
    memset(&m, 0, sizeof m);
    m.app_name = "HEM";
    m.n_menus = N_MENUS;
    m.title = native_title;
    m.rows = native_rows;
    m.prepare = native_prepare;
    m.run = native_run;
    m.about_menu = MENU_HELP;
    m.about_id = M_ABOUT;
    m.settings_menu = MENU_FILE; /* File > Settings... becomes HEM > Settings... */
    m.settings_id = M_SETTINGS;
    m.quit_menu = MENU_FILE;
    m.quit_id = M_QUIT;
    m.help_menu = MENU_HELP;
    m.user = app;
    app->native_menu = hem_menubar_install(&m);
    if (app->native_menu) {
        hem_menu_close(app);
    }
    return app->native_menu;
}
