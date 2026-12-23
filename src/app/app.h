/* Shared state of the desktop application. */
#ifndef HEM_APP_APP_H
#define HEM_APP_APP_H

#include "app/backdrop.h"
#include "app/design_ui.h"
#include "doc/doc.h"
#include "app/brand.h"
#include "scene/checks.h"
#include "app/history.h"
#include "app/live_resize.h"
#include "app/logbuf.h"
#include "app/nk.h"
#include "app/particles_view.h"
#include "app/photons_view.h"
#include "app/flow_view.h"
#include "app/sound_view.h"
#include "app/struct_view.h"
#include "app/world_run.h"
#include "app/prefs.h"
#include "app/sim.h"
#include "app/slice.h"
#include "app/timeline.h"
#include "app/tour.h"
#include "app/ui_render.h"
#include "app/ui_scale.h"
#include "app/ui_widgets.h"
#include "app/view3d.h"
#include "app/volume.h"
#include "io/click_queue.h"
#include "io/scroll_input.h"
#include "platform/os_prefs.h"
#include "platform/surface_glfw.h"

typedef struct HemRect {
    float x, y, w, h;
} HemRect;

#define HEM_MAX_PLOT_PROBES 6

/** One OS window's state: its surface, UI context, fonts and renderer, views, input and
 *  layout. The main window's is App.main_w; each view window has its own (windows.h). The
 *  app's code reaches the window it is building through App.w, which the frame loop points at
 *  each window in turn; everything else in App (the document, selection, history, simulation,
 *  prefs) is shared by all windows, so every window shows every edit and undo at once. */
typedef struct HemWindow {
    GLFWwindow *window;
    WGPUSurface surface;
    WGPUTextureFormat format;
    int fb_w, fb_h, win_w, win_h;
    int configured;
    float scale;
    struct nk_context *nk;
    HemUiRenderer ui;
    HemBackdrop backdrop;
    HemGlass glass;          /* glass for its containers (app/glass.h) */
    HemScaleInfo scale_info; /* how its scale was worked out (app/ui_scale.h) */
    int scale_source_logged; /* the HEM_SCALE_* last logged, + 1 */
    int layout_class;        /* HEM_LAYOUT_* (main window; valid once layout_seen) */
    int layout_seen;
    int compact_closed; /* what compact closed (bit 0 left, 1 right, 2 the log): reopened when
                           the window widens again */
    int glass_blur;     /* this frame has glass to blur: it is drawn through glass's frame copy */
    double glass_last;  /* when its last frame was drawn (glfwGetTime), for the tint's easing */
    double scale_changed_at; /* when its scale last changed (glfwGetTime): fonts wait */
    int vol_menu_open;       /* the 3D view's Volume popover is open */
    HemRect r_toolbar;       /* the 3D view's navigation column as drawn, or empty */
    HemRect r_gizmo;         /* the 3D view's navigation gizmo as drawn, or empty */
    int gizmo_drag;          /* a press on the gizmo: dragging it orbits */
    int gizmo_press;         /* the end (view 0..5) the press was on, or -1 */
    double gizmo_travel;     /* how far the pointer moved since (framebuffer px) */
    int gizmo_ring;          /* the end (view 0..5) the keyboard ring was on last frame, or -1 */
    float gizmo_x[6], gizmo_y[6]; /* each end's centre as drawn, by view (tests) */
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
    int mouse_fake; /* a scripted pointer (tests): fake_x, fake_y in window coords */
    double fake_x, fake_y;
    HemRect r_size_slider, r_glass_combo; /* Settings > Appearance, as drawn (tests) */
    HemRect r_slice_slider;               /* the Display section's Slice slider, as drawn (tests) */
    int slice_dragging;                   /* that slider is being dragged */
    HemRect r_focus_btn;   /* the focus button beside the view tabs, as drawn (tests) */
    HemRect r_colour_chip; /* the colour bar's chip above the playback bar, as drawn (tests) */
    HemRect r_plot;        /* the Probes panel's plot, as drawn (tests) */
    HemClickQueue clicks[3];
    int cursor_u, cursor_v;
    HemRect r_status, r_left, r_right, r_log, r_view, r_slice, r_timeline;
    HemRect r_canvas; /* where the view is drawn: the whole window under the header, with the
                         side columns and the log floating over it as glass; r_view is its
                         safe area, the part they leave clear (fit, framing, overlays) */
    HemRect r_scene, r_props, r_sim, r_probes, r_agent;
    int narrow_head;
    int slice_glyphs, slice_dots, slice_names; /* the slice's last markers: glyphs, faint dots
                                                  and names drawn (DESIGN.md "View markers") */
    int menu_open, menu_hot, menu_sub_hot, menu_sub, menu_keyboard, menu_alt_armed;
    HemRect menu_title[10];
    int menu_count;
    HemRect menu_drop, menu_subr;
    int split_drag, split_hover;
    HemUiFocus focus;            /* its keyboard focus ring (Tab) */
    struct HemA11yUi *a11y_ui;   /* its accessibility tree for screen readers */
    struct HemA11yAdapter *a11y; /* the platform adapter that hands it on, or NULL */
    HemUiFocus modal_focus;      /* the ring of the sheet or dialog in front of the panels: Tab
                                    stays in it while it is up, and the panels' ring comes back
                                    where it was when it closes */
    /* the slice position last under the pointer in this window (metres) and the field there:
     * Probe at the pointer, Cut across here, Copy value at the pointer */
    int point_valid;
    double point[3];
    int point_value_valid;
    float point_value;
    HemLayout *layout; /* main: &App.prefs.layout (saved); a view window: its own */
    int ff_freq;
    HemLiveMark live; /* the frame its resize callbacks last drew (live_resize.h) */
} HemWindow;

typedef struct App {
    HemWindow *w;     /* the window being built and drawn: &main_w, or a view window's */
    HemWindow main_w; /* the main window */
    HemGpu gpu;

    /* The main window's UI context and slice: its HemWindow points at them (they hold
     * pointers to themselves, or a pending GPU readback does, so they never move). */
    struct nk_context nk_main;
    HemBrand brand; /* the company mark and wordmark, as images in `ui` */
    HemSlice slice_main;
    int win_index; /* the window App.w is: 0 the main window, i + 1 view window i */
    HemTimeline tl;
    HemVolume volume; /* the field as a volume in the 3D view */
    HemTour tour;
    HemSim sim;
    HemLogBuf log;
    HemLogView log_view; /* the log's lines this frame (a snapshot: the UI reads only this) */

    char path_edit[512];
    int sel_kind; /* HemSel: what the scene tree and Properties show */
    int sel_index;
    char inspect_error[256];  /* why the last edit of a JSON-kept setting was refused, or "" */
    char inspect_new_key[16]; /* the name being typed for a new map entry (a composition) */
    int plot_hidden[HEM_MAX_PLOT_PROBES];
    int plot_db;
    int log_follow;
    unsigned log_seen;

    double t_start;
    long frame;
    /* waiting for input while nothing changes (see wait_or_poll in main_app.c) */
    int idle_ok;         /* 0: always draw frames (smoke tests, tour, recording) */
    double t_active;     /* glfwGetTime of the last input or wake-up */
    double t_wait;       /* glfwGetTime the frame loop last began its wait for events */
    long modal_frames;   /* frames drawn by the modal tick while the loop was held */
    double t_live_drawn; /* glfwGetTime a resize callback last drew a frame */
    /* view pacing while a run goes on (DESIGN.md "Frame pacing during a run"): frames whose
     * picture would only show more steps are left out above the pacing rate */
    unsigned long input_serial; /* grows with every input event of the main window */
    unsigned long input_drawn;  /* input_serial when the last frame was drawn */
    double mouse_drawn[2];      /* the pointer when the last frame was drawn */
    double t_drawn;             /* glfwGetTime of the last frame drawn */
    double frame_ms;            /* the last drawn frame's work, start to presented (ms) */
    double frame_ms_max;        /* the longest since the agent's state was last read (ms) */
    double display_hz;          /* refresh rate of the window's display (0: unknown) */
    double t_display_hz;        /* when display_hz was read */
    long view_frames;           /* frames drawn (the loop's, not the resize callbacks') */
    int request_reload, request_demo, request_load;
    int request_apply, request_revert, request_save;
    int request_export_fields, request_export_probes;
    int request_open_dialog, request_save_as;
    int request_add; /* HemAddKind + 1, 0 = none */
    int request_add_mesh;
    int request_duplicate, request_delete;
    unsigned sp_hidden; /* bit i*nports+j: S_ij trace hidden */
    int request_sweep, request_sweep_cancel;
    int request_export_ff, request_export_sp; /* sp: 1 Touchstone, 2 CSV */
    int request_export_photons;
    HemPhotonView pv;         /* Photons view (photons_view.c) */
    HemWorldRun world;        /* the scene's world: acoustics, heat, ... (world_run.c) */
    HemSoundView sv;          /* Sound view (sound_view.c) */
    int request_world_run;    /* Run / Pause the world (builds it first when needed) */
    int request_world_build;  /* build the world again from the scene */
    int request_export_sound; /* 1 the probe's series (CSV), 2 WAV, 3 room acoustics */
    HemFlowView fv;           /* Flow view (flow_view.c) */
    int request_export_flow;  /* the Flow view's plane (CSV) */
    HemStructView stv;        /* Structures view (struct_view.c) */
    int request_export_stv;   /* the Structures view's plane (CSV) */
    HemParticleView part;     /* charged particles read back from the solver */
    int show_particles;       /* draw them on the slice and in 3D */
    int particle_color;       /* HemParticleColor */
    int particle_slab;        /* slice: cells across the slab shown around the plane (0 all) */
    int particle_frame;       /* particle modules: the recorded frame shown (-1: the latest) */
    int scene_dirty;          /* in-memory scene edited since the grid was last built */

    HemPrefs prefs;                /* recent files, start screen setting */
    HemOsPrefs os_prefs;           /* the system's display settings, last read */
    double os_prefs_at;            /* when (glfwGetTime) */
    int force_reduce_transparency; /* --reduce-transparency and the others: on for */
    int force_increase_contrast;   /* this run, whatever the settings say */
    int force_reduce_motion;
    int contrast_on;          /* Increase Contrast is in effect (settings, the system or forced) */
    int force_welcome_motion; /* --welcome-motion: the welcome background moves unfocused too */
    int start_open;           /* start screen covers the middle columns */
    int welcome_moving;       /* its background moves this frame (app/welcome_bg.h) */
    double welcome_last;      /* glfwGetTime of the main window's last frame, for its clock */
    int start_view;           /* view to show after the pending load, + 1 */
    char examples_dir[1024];  /* bundled examples, empty if not found */
    unsigned char recent_ok[HEM_RECENT_MAX]; /* recent file still exists */
    /* the welcome screen's recent projects: what each says about itself (read from its
     * manifest when the screen opens), and whether it is one */
    struct HemProjectInfo *recent_info; /* [HEM_RECENT_MAX] */
    unsigned char recent_project[HEM_RECENT_MAX];
    int load_mode; /* the next load_path of a project: 0 open, 1 resume, 2 replay */
    /* mesh files a document names outside its folder (scene/mesh_gate.h): what the next
     * load_path does with them (HemMeshAsk), and the document the "Load mesh files from
     * outside?" dialog asks about */
    int mesh_next;
    char mesh_doc[512];    /* "" while the dialog is a test's, with nothing to open */
    int mesh_doc_mode;     /* its load_mode */
    HemMeshGate mesh_gate; /* the files: how many, and the resolved paths */
    int mesh_answer;       /* the dialog's last answer: 1 load once, 3 don't load */
    long mesh_frame;       /* frame the dialog opened on */

    HemCheckReport checks; /* pre-run checks on the in-memory scene */
    long checks_frame;     /* frame they were last computed; -1 forces a refresh */
    int request_fix;       /* checks item + 1 whose fix to apply, 0 = none */

    HemHistory hist; /* undo / redo, saved and applied states */
    /* the project's capabilities (DESIGN.md "One tool, not a bundle", rule A): what is off
     * leaves no trace; refreshed from the scene as last tracked (hem_app_caps_refresh) */
    HemCapabilitySet caps;
    char *caps_src; /* the scene text they were worked out from (NULL: no scene) */
    int caps_ready;
    /* the Tools tab (tools_tab.c; DESIGN.md "One tool, not a bundle", rule B): the tool whose
     * settings are open in the panel (NULL: the lists), its parameters, why the last OK was
     * refused, the tools used this session (most recent first) and the All tools groups open */
    const struct HemOperator *tool_op;
    struct cJSON *tool_params;
    char tool_error[256];
    char tool_recent[8][48];
    int n_tool_recent;
    unsigned tools_open;     /* bit per All tools group, in their order */
    int request_tool_ok;     /* Enter while a tool's settings are open */
    char layout_current[32]; /* the layout last applied from Layout ("" none) */
    int caps_page_open;      /* the project home's Capabilities page covers the working area */
    int new_choice;          /* File > New project: the row chosen (0 empty, 1 + template) */
    char new_template[24];   /* the template the next new project starts from ("": none) */
    char current_path[512];  /* file the scene was loaded from or saved to; "" = none */
    int request_undo, request_redo;
    int confirm_open;       /* "Save changes?" dialog is up */
    int confirm_choice;     /* 1 save, 2 don't save, 3 cancel; 0 = not answered */
    int pending;            /* HemPending: what waits for the answer */
    char pending_path[512]; /* file for HEM_PENDING_LOAD */
    int quit_confirmed;     /* the window may close */
    char title_shown[256];  /* window title last set */

    int agent_card;    /* the agent link card is open */
    int a11y_on;       /* the accessibility trees are built (the switch, or a check) */
    int a11y_adapters; /* each window gets a screen-reader adapter (the switch) */
    int request_agent; /* 1 start the link, 2 stop it */

    int confirm_kind;   /* HemConfirmKind of the open dialog */
    int request_run;    /* Run / Pause (Space): applies pending edits before running */
    int request_step;   /* Step once (applies pending edits first) */
    int request_reset;  /* Reset fields (R): asks first when a run would be lost */
    int run_activity;   /* the run activity is held (platform/activity.h) */
    float forced_scale; /* > 0: UI scale from --scale instead of the display's */

    char notice[192];       /* short message over the viewport (exports, warnings) */
    unsigned notice_color;  /* palette colour of its dot */
    double notice_until;    /* clock time it disappears */
    unsigned notice_serial; /* log lines already looked at for warnings */

    /* menu bar (src/app/menu.c) */
    int ctx_where;        /* the context menu's place (HemContext) */
    float ctx_x, ctx_y;   /* where it opens (the pointer) */
    float ctx_px, ctx_py; /* where the right button went down */
    int ctx_tree_hit;     /* a scene tree row took the right click this frame */
    int ctrl_click;       /* macOS: a Control + click, handled as a right click */
    int native_menu;      /* macOS: the menus are in the system menu bar, not the window */

    /* commands at a place (src/app/commands.c) */
    /* the panel a context menu opened on (0 Scene, 1 Simulation, 2 the log), the log line it
     * opened on (-1 none), and the log line that took this frame's right click (line + 1) */
    int ctx_panel;
    int ctx_log_line;
    int log_line_hit;
    /* the item being renamed (its selection kind; 0 none) and the name typed so far */
    int rename_kind;
    int rename_index;
    int rename_focus;
    char rename_buf[HEM_HIDDEN_NAME];
    /* per object of the scene: hidden in the 3D view (from prefs.hidden, by name) */
    unsigned char *hidden;
    int hidden_n;

    /* sheets: shortcuts, about, and the path prompt when no file dialog exists */
    int sheet;            /* HemSheet */
    char sheet_path[512]; /* path prompt text */
    int sheet_focus;      /* focus the prompt's field on its first frame */

    /* layout: each window's sizes and panel states are its HemWindow.layout (the main
     * window's is prefs.layout, saved); a splitter being dragged: */
    double split_x0, split_y0;        /* where the drag started (framebuffer px) */
    HemLayout split_start;            /* the layout when it started */
    int split_last;                   /* splitter of the last press, for double-click */
    double split_last_t;              /* when */
    int focus;                        /* working area maximised */
    HemLayout focus_saved;            /* layout to restore when leaving focus */
    int fullscreen;                   /* window covers its monitor */
    int win_x, win_y, win_w0, win_h0; /* windowed position and size to go back to */
    unsigned tree_closed;             /* scene tree groups folded: bit per group */
    int modelling_seen;               /* Modelling was on when the capabilities were last read */

    /* viewport layout of this frame: overlays share these (compute_layout) */

    int request_new;          /* File > New scene */
    int request_quit;         /* File > Quit */
    int request_screenshot;   /* frames until the screenshot export (menu gone) */
    int request_fix_all;      /* Edit > Fixes > Apply all */
    int request_load_direct;  /* path prompt: load path_edit (already confirmed) */
    int request_save_path;    /* path prompt: save to sheet_path */
    int request_export_scene; /* File > Export > Scene (.json) */

    /* projects (.hem; src/project, app/project_state.h) */
    char project_created[32]; /* the open project's creation time, kept when it is saved */
    int pending_wins[6][6];   /* windows a project's layout lists: kind, view, x, y, w, h */
    int n_pending_wins;
    int request_wins_restore; /* close the open windows and open pending_wins */

    /* autosave and crash recovery (app/recovery.h) */
    char autosave_path[1024]; /* this session's recovery project ("": none) */
    char autosave_lock[1024]; /* its lock */
    double autosave_at;       /* glfwGetTime of the last autosave or change of what is saved */
    long autosave_step;       /* solver step at the last autosave */
    double autosave_wtime;    /* world time then */
    char *autosave_scene;     /* the scene as last autosaved (or saved) */
    char recover_path[1024];  /* a recovery project waiting for the user's answer */
    char recover_lock[1024];
    int recover_in_scripted; /* --offer-recovery: offer it in a scripted run too (CI) */
    int recover_scanned;     /* recovery projects were looked for at this start */

    /* command palette (Help > Find a command, Cmd/Ctrl+K): every menu command, searchable */
    char palette_query[96]; /* what was typed */
    int palette_hot;        /* highlighted match, -1 none */
    int palette_count;      /* matches shown last frame */
    int palette_run;        /* keys this frame: 1 Enter (run), 2 down, 3 up, 0 none */
    float palette_scroll;   /* px the list is scrolled */
    int settings_tab;       /* Settings: the category shown */
    int sheet_scroll;       /* Keyboard shortcuts: rows to scroll by on the next frame (the
                               arrow and page keys) */

    /* view windows (src/app/windows.c) */
    struct HemWin *wins[6]; /* open windows, HEM_MAX_WINS at most */
    int n_wins;
    int request_window;       /* open a window: HemWinKind + 1 */
    int request_window_view;  /* its view mode (HEM_WIN_VIEW) */
    int request_windows_dock; /* close every view window (panels go back) */
    int request_window_focus; /* bring view window i + 1 to the front; -1 the main window */
    int request_window_close; /* close view window i + 1 (a panel goes back) */
    int request_dock_current; /* the view window being drawn asked to be put back */

    /* frames drawn from GLFW's size and refresh callbacks while a window is resized
     * (live_resize.h, DESIGN.md "Resizing a window") */
    HemLive live;
    int live_callback; /* the frame being drawn is a callback's */
    double t_ui_last;  /* glfwGetTime of the last frame's UI clock */

    HemDesignUi design; /* the Design group, its pages and tools (design_ui.h) */
} App;

/** Collapsible sections of the Simulation panel (HemPrefs.folded bits). */
typedef enum HemFold { HEM_FOLD_GRID = 0, HEM_FOLD_DISPLAY = 1 } HemFold;

/** Splitters between panels (the 8 px gaps), dragged to resize. */
typedef enum HemSplit {
    HEM_SPLIT_NONE = 0,
    HEM_SPLIT_LEFT,       /* left column | viewport */
    HEM_SPLIT_RIGHT,      /* viewport | right column */
    HEM_SPLIT_LOG,        /* body / log */
    HEM_SPLIT_LEFT_INNER, /* Scene tree / Properties */
    HEM_SPLIT_RIGHT_INNER /* Simulation / Probes */
} HemSplit;

/** Layout actions shared by the menus, keys and panel buttons (src/app/main_app.c). */
void hem_app_toggle_focus(App *app);
/** End the focus mode where it is, the panels as they are now (a panel changed by hand,
 *  Reset layout, a project's layout applied). */
void hem_app_focus_drop(App *app);
/** Interface size in percent (View > Interface size; Cmd/Ctrl +, -, 0): clamped to the 5 %
 *  steps from HEM_UI_SIZE_MIN to HEM_UI_SIZE_MAX, saved, applied on the next frame. */
void hem_app_set_ui_size(App *app, int pct);
/** The slice shows another plane than the one the timeline recorded. */
int hem_app_off_recorded_plane(const App *app);
/** The slice back on the recorded plane (the playback bar's Recorded plane, Simulation >
 *  Show recorded plane, MCP timeline_seek recorded_plane). */
void hem_app_show_recorded_plane(App *app);
/** One 5 % step larger (+1) or smaller (-1), or back to 100 % (0). */
void hem_app_step_ui_size(App *app, int dir);
/** The interface size in effect, percent of the system's scale (after the work-area cap). */
int hem_app_ui_size_now(const App *app);
/** Work out this frame's display settings (glass solid, reduced motion) from HEM's own
 *  settings, the system's and the command line, and hand them to the widgets. */
void hem_app_update_display(App *app);
void hem_app_toggle_fullscreen(App *app);
/** Cycle or set a panel's state: which 0 left, 1 right, 2 log; state HEM_PANEL_*. */
void hem_app_set_panel(App *app, int which, int state);

/** Modal sheets over the window. */
typedef enum HemSheet {
    HEM_SHEET_NONE = 0,
    HEM_SHEET_SHORTCUTS,
    HEM_SHEET_ABOUT,
    HEM_SHEET_OPEN_PATH,  /* type the path of a scene to open */
    HEM_SHEET_SAVE_PATH,  /* type the path to save the scene to */
    HEM_SHEET_PALETTE,    /* the command palette */
    HEM_SHEET_SETTINGS,   /* File > Settings */
    HEM_SHEET_VALIDATION, /* Help > Validation report (validation_sheet.c) */
    HEM_SHEET_NEW_PROJECT /* File > New project: "What are you making?" */
} HemSheet;

/** Keys a menu reacts to. */
typedef enum HemMenuKey {
    HEM_MENU_KEY_UP = 0,
    HEM_MENU_KEY_DOWN,
    HEM_MENU_KEY_LEFT,
    HEM_MENU_KEY_RIGHT,
    HEM_MENU_KEY_ENTER,
    HEM_MENU_KEY_ESCAPE
} HemMenuKey;

/** Menu bar (src/app/menu.c). Width the titles take, drawing them into `r` of the current
 *  window (the top bar), the open menus with the real input after the panels, keys. */
float hem_menu_bar_width(App *app);
void hem_menu_bar_draw(App *app, struct nk_rect r);
void hem_menu_frame(App *app);
void hem_menu_open(App *app, int index, int keyboard);
/** Open menu `index` with the item labelled `item` highlighted and its submenu open (smoke
 *  screenshots). */
void hem_menu_open_at(App *app, int index, const char *item);
void hem_menu_close(App *app);
int hem_menu_key(App *app, HemMenuKey key);
/** Menu index for Alt + `letter` (F, E, I, S, V, D, A, H), or -1. */
int hem_menu_for_letter(int letter);

/** Places with a context menu (right click, Control + click on macOS, Shift+F10). */
typedef enum HemContext {
    HEM_CTX_VIEW = 0, /* the working area: the selection, Insert, view and display */
    HEM_CTX_TREE,     /* a scene tree row: the selection, Insert, Fit view */
    HEM_CTX_PLOT,     /* the probe plot: exports */
    HEM_CTX_TIMELINE, /* the timeline: run, step, reset, replay */
    HEM_CTX_PANELS,   /* the side panels: collapse, the layout */
    HEM_CTX_LOG       /* the log: copy, clear, collapse, the layout */
} HemContext;

/** Open the context menu of `where` at (x, y) (framebuffer px); `keyboard`: highlight the
 *  first item. Its items are commands of the menus (the same ids, names and shortcuts). */
void hem_menu_context_open(App *app, HemContext where, float x, float y, int keyboard);
/** After the panels: a right click (press and release in place) opens the menu of the place
 *  under the pointer; in 3D it first selects the object there. */
void hem_menu_context_frame(App *app);
/** Shift+F10 / the Menu key: the menu of the place under the pointer, else the working
 *  area's. */
void hem_menu_context_key(App *app);

/** Commands at a place (src/app/commands.c): the menus, the context menus, the keys and the
 *  agent link (app_control) use the same functions. */
typedef enum HemVisibility {
    HEM_VIS_HIDE = 0, /* hide one object */
    HEM_VIS_SHOW,     /* show one object again */
    HEM_VIS_ISOLATE,  /* hide every object but one */
    HEM_VIS_SHOW_ALL  /* show every object */
} HemVisibility;

/** The selection can be renamed (an item with a name of its own; not a built-in material). */
int hem_app_can_rename(const App *app);
/** Rename the selection in place: its Name row in Properties becomes a text field. */
void hem_app_rename_start(App *app);
/** The name field was left: keep the typed name if it is not empty and not taken. */
void hem_app_rename_commit(App *app);
/** Rows of the scene tree, for groups drawn outside panels.c (the Design group): a group
 *  header (1 while open; `bit` of App.tree_closed) and a selectable row. */
int hem_panels_tree_group(App *app, int bit, const char *label, int count);
#define HEM_TREE_GROUP_DESIGN 6 /* the Design group's bit: opened when Modelling turns on */
int hem_panels_tree_row(App *app, int kind, int index, const char *text, unsigned color);
/** Rename item `index` of selection kind `sel_kind`. 0, or -1 with `err`. */
int hem_app_rename(App *app, int sel_kind, int index, const char *name, char *err, size_t err_size);
/** Change which objects the 3D view shows (a view setting kept in prefs, not in the scene).
 *  `object` is an object index (ignored by HEM_VIS_SHOW_ALL). 0, or -1 for no such object. */
int hem_app_visibility(App *app, HemVisibility op, int object);
/** Object `i` is hidden in the views. */
int hem_app_object_hidden(const App *app, int i);
/** Hidden objects of the open scene. */
int hem_app_hidden_count(const App *app);
/** Bring app->hidden up to date with the scene (each frame, before the 3D view). */
void hem_app_hidden_sync(App *app);
/** Add a probe at `pos` (metres), selected. 0, or -1 when there is no scene. */
int hem_app_probe_at(App *app, const double pos[3]);
/** The centre of the selection (an object, source or probe): 1, or 0 when it has none. */
int hem_app_selection_centre(const App *app, double c[3]);
/** Slice through the selection's centre along the current plane's normal. */
int hem_app_slice_through_selection(App *app);
/** Turn the slice to the plane across the current one through `pos` (its horizontal axis
 *  becomes the normal). */
void hem_app_slice_across(App *app, const double pos[3]);
/** Set the slice plane: `axis` 0..2 and the position along it (metres). */
void hem_app_slice_set(App *app, int axis, double position);
/** The clipboard: the field at the point, the probes' latest values, log lines. */
void hem_app_copy_value(App *app);
void hem_app_copy_probes(App *app);
void hem_app_copy_log(App *app, int line); /* -1: every line */
void hem_app_clear_log(App *app);
/** Collapse a side column or the log (0 Scene, 1 Simulation, 2 the log), or open it again. */
void hem_app_toggle_collapsed(App *app, int which);

/*
 * The command model. Every command the app offers lives in the menu model of menu.c (one
 * list per menu, submenus beside their item); everything that shows commands is built from
 * it, never from a list of its own:
 *   - the in-window menu bar (hem_menu_bar_draw / hem_menu_frame),
 *   - the command palette (hem_menu_commands: a flat list with paths and shortcuts),
 *   - a native menu bar or an operator registry: call hem_menu_commands for the commands
 *     (the path's first part is the menu, the parts between are submenus, `key` is the
 *     shortcut written as "Cmd+Shift+S" / "Ctrl+Shift+S", "Space", "F1"...), show `enabled`
 *     and `checked` as they come (call again before showing: they follow the app's state),
 *     and run one with hem_menu_run. Group captions and separators are not commands.
 * Adding a command = adding a menu item (and its case in menu_do); it then appears in the
 * menus, the palette and anything else built on this.
 */

/** One menu command, as the command palette lists it. */
typedef struct HemCommand {
    int menu, id;   /* menu index and item id: hem_menu_run runs it */
    int enabled;    /* the menu would let it run now */
    int checked;    /* a setting that is on, or the current choice */
    char path[160]; /* "View > Panels > Log" style path (with the menu's names) */
    char key[24];   /* its shortcut, or "" */
    /* hem_menu_commands_all: the capability it belongs to when that is off in the project
     * ("physics.fluid"), else "" */
    char off[32];
} HemCommand;

/** Every command of every menu and submenu, in menu order (`max` at most): what the menus show,
 *  so nothing of a capability that is off. */
int hem_menu_commands(App *app, HemCommand *out, int max);
/** The same with the commands of capabilities that are off as well, each with `off` set (the
 *  command search lists them dimmed: "Turn on Fluids to use this"). */
int hem_menu_commands_all(App *app, HemCommand *out, int max);
/** Run a command of a capability that is off: turn the capability on (one undo step), then run
 *  it as its menu would. 0, or -1 (a notice says why). */
int hem_menu_run_off(App *app, const HemCommand *cmd);
/** Run a command (as picking it from its menu would). */
void hem_menu_run(App *app, const HemCommand *cmd);
/** The Insert menu's rows for the Scene panel's Insert list: `labels[i]` with `kinds[i]` a
 *  HemAddKind, -1 for an STL mesh (file picker), -2 for a group caption or -3 for New sketch
 *  (hem_sketch_new on XY); only the rows of
 *  capabilities that are on. Returns the count. */
int hem_menu_insert_rows(const App *app, const char **labels, int *kinds, int max);
/** macOS: put the menus in the system menu bar (and take their titles out of the top bar).
 *  Returns 1 when done (app->native_menu); elsewhere 0, and the menus stay in the window. */
int hem_menu_native_install(App *app);

/** Sheets (src/app/sheets.c): draw the open one; Esc closes it, and so does a click on the
 *  dimmed backdrop for the sheets hem_sheet_light_dismiss() names. */
void hem_sheet_frame(App *app);
void hem_sheet_open(App *app, HemSheet sheet);
/** 1 when a click outside the card closes `sheet`: About, the shortcuts and the command
 *  palette. Never Settings, the validation report or the path prompt. */
int hem_sheet_light_dismiss(HemSheet sheet);
/** Dim the window and draw a sheet's card, `w` x `h` (less on a small window); returns it. */
struct nk_rect hem_sheet_card(App *app, float w, float h);
/** Draw a sheet's title at the top of card `c` and name the dialog with it; returns the
 *  title's bottom. */
float hem_sheet_title(App *app, struct nk_rect c, const char *title);
/* Help > Validation report (validation_sheet.c): drawn as a sheet; the worker is joined and
 * the results freed at exit. */
void hem_validation_sheet(App *app);
void hem_validation_sheet_shutdown(void);

/** Examples on the start screen and in File > Examples (src/app/start.c). */
int hem_start_example_count(void);
const char *hem_start_example_title(int i);
int hem_start_example_available(const App *app, int i);
void hem_start_open_example(App *app, int i);

/** Open a web page or folder with the system's handler. 0 when started. */
int hem_open_url(const char *url);

#define HEM_DOCS_URL "https://github.com/harcorpindustries/hem/tree/main/docs"

/** What the confirmation dialog asks. */
typedef enum HemConfirmKind {
    HEM_CONFIRM_SAVE = 0, /* "Save changes?": Save / Don't save / Cancel */
    HEM_CONFIRM_RESET,    /* "Discard this run?": Reset / Cancel */
    HEM_CONFIRM_RECOVER,  /* "Recover unsaved work?": Recover / Discard / Not now */
    HEM_CONFIRM_MESHES    /* "Load mesh files from outside?": Don't load (default) / Load once */
} HemConfirmKind;

/** What opening a document does with mesh files it names outside its own folder. */
typedef enum HemMeshAsk {
    HEM_MESHES_ASK = 0, /* the user opened it: the dialog asks */
    HEM_MESHES_REFUSE,  /* an agent opened it without allow_outside_meshes: an error */
    HEM_MESHES_ALLOW,   /* "Load once", or an agent's allow_outside_meshes */
    HEM_MESHES_SKIP     /* "Don't load": the document opens without them */
} HemMeshAsk;

/** Actions that discard the current scene (or run) and so ask first. */
typedef enum HemPending {
    HEM_PENDING_NONE = 0,
    HEM_PENDING_QUIT,
    HEM_PENDING_LOAD,
    HEM_PENDING_DEMO,
    HEM_PENDING_OPEN_DIALOG,
    HEM_PENDING_RELOAD,
    HEM_PENDING_RESET, /* reset the fields (after HEM_CONFIRM_RESET) */
    HEM_PENDING_RERUN, /* apply edits / reset, then run from the start */
    HEM_PENDING_STEP,  /* apply edits, then step once */
    HEM_PENDING_NEW    /* start a new, empty scene */
} HemPending;

typedef enum HemAddKind {
    HEM_ADD_BOX = 0,
    HEM_ADD_SPHERE,
    HEM_ADD_CYLINDER,
    HEM_ADD_SOURCE,
    HEM_ADD_PROBE,
    HEM_ADD_MATERIAL,
    HEM_ADD_WIRE,
    HEM_ADD_SHEET,
    HEM_ADD_SPECIES,  /* an electron species */
    HEM_ADD_BEAM,     /* a particle beam (adds an electron species when there is none) */
    HEM_ADD_PLASMA,   /* a plasma box (likewise) */
    HEM_ADD_EMISSION, /* an emitting cathode plane (likewise) */
    HEM_ADD_PLANE_WAVE,
    HEM_ADD_PORT,
    HEM_ADD_MONITOR,         /* a DFT field monitor plane */
    HEM_ADD_PHOTON_DETECTOR, /* a photon detector plane */
    HEM_ADD_FAR_FIELD        /* the far-field box */
} HemAddKind;

/** What is selected (App.sel_kind). The scene items map to HemSceneItem with hem_sel_item. */
typedef enum HemSel {
    HEM_SEL_NONE = 0,
    HEM_SEL_MATERIAL = 1,
    HEM_SEL_OBJECT = 2,
    HEM_SEL_SOURCE = 3,
    HEM_SEL_PROBE = 4,
    HEM_SEL_GRID = 5,      /* grid and time */
    HEM_SEL_SPECIES = 6,   /* a particle species */
    HEM_SEL_PSOURCE = 7,   /* a particle source */
    HEM_SEL_PARTICLES = 8, /* the particle settings */
    HEM_SEL_PLANE_WAVE = 9,
    HEM_SEL_PORT = 10,
    HEM_SEL_MONITOR = 11,   /* a field monitor or a photon detector (HemScene.monitors) */
    HEM_SEL_FAR_FIELD = 12, /* the far-field box */
    HEM_SEL_BOUNDARY = 13,  /* boundaries and the PML */
    HEM_SEL_SWEEP = 14,     /* the S-parameter sweep */
    HEM_SEL_WORLD = 15,     /* a world page or one of its entries (hem_world_sel) */
    HEM_SEL_DESIGN = 16     /* a design list or item: variable, datum, sketch (hem_design_sel) */
} HemSel;

/** sel_index of HEM_SEL_WORLD: a page of the World group (HemWorldPage), and its entry
 *  (-1: the page itself, for World and Environment and for a list's overview). */
static inline int hem_world_sel(int page, int entry) {
    return page * 65536 + (entry + 1);
}
static inline int hem_world_sel_page(int index) {
    return index / 65536;
}
static inline int hem_world_sel_entry(int index) {
    return index % 65536 - 1;
}

/** The scene item kind of a selection, or -1 (grid, particle settings, nothing). */
static inline int hem_sel_item(int sel) {
    switch (sel) {
    case HEM_SEL_MATERIAL:
        return HEM_ITEM_MATERIAL;
    case HEM_SEL_OBJECT:
        return HEM_ITEM_SHAPE;
    case HEM_SEL_SOURCE:
        return HEM_ITEM_SOURCE;
    case HEM_SEL_PROBE:
        return HEM_ITEM_PROBE;
    case HEM_SEL_SPECIES:
        return HEM_ITEM_SPECIES;
    case HEM_SEL_PSOURCE:
        return HEM_ITEM_PARTICLE_SOURCE;
    default:
        return -1;
    }
}

/** The selection can be deleted / duplicated (Edit menu, Delete, Cmd/Ctrl+D). */
static inline int hem_sel_can_delete(int sel) {
    return hem_sel_item(sel) >= 0 || sel == HEM_SEL_PLANE_WAVE || sel == HEM_SEL_PORT ||
           sel == HEM_SEL_MONITOR || sel == HEM_SEL_FAR_FIELD;
}
static inline int hem_sel_can_duplicate(int sel) {
    return hem_sel_item(sel) >= 0 || sel == HEM_SEL_PORT || sel == HEM_SEL_MONITOR;
}

/** The selection kind showing a scene item kind. */
static inline int hem_item_sel(HemSceneItem kind) {
    switch (kind) {
    case HEM_ITEM_MATERIAL:
        return HEM_SEL_MATERIAL;
    case HEM_ITEM_SHAPE:
        return HEM_SEL_OBJECT;
    case HEM_ITEM_SOURCE:
        return HEM_SEL_SOURCE;
    case HEM_ITEM_PROBE:
        return HEM_SEL_PROBE;
    case HEM_ITEM_SPECIES:
        return HEM_SEL_SPECIES;
    case HEM_ITEM_PARTICLE_SOURCE:
        return HEM_SEL_PSOURCE;
    }
    return HEM_SEL_NONE;
}

/** Structural scene edits (src/app/edit.c); they mark the scene dirty and select the result. */
void hem_app_add_item(App *app, HemAddKind what);
/** Add an STL mesh object, centred in the domain (mm units assumed for large files). */
void hem_app_add_mesh(App *app, const char *stl_path);
void hem_app_duplicate_selected(App *app);
void hem_app_delete_selected(App *app);
/** The selection still points at something in the scene (after undo, reload...). */
int hem_app_selection_valid(const App *app);

/** Results views (src/app/results.c): the Field / Far field / S-parameters switch and the
 *  plots drawn in place of the field viewport. */
void hem_results_tabs(App *app);
/** Where the view tabs are (top right of the viewport); other overlays keep clear of it. */
HemRect hem_results_tabs_rect(const App *app);
/** Rows the view tabs take: 1, or 2 when the view is too narrow for all eight names. */
int hem_results_tabs_rows(const App *app);
/** The view tabs' names and each one's rectangle, as hem_results_tabs draws them (the layout
 *  checks, --layout-out); returns how many (8), or 0 before the font is there. */
int hem_results_tabs_layout(const App *app, const char *const **names, struct nk_rect seg[9]);
void hem_results_view(App *app);
/** The texts drawn over the main window's view in its last frame, with where (the layout
 *  checks: gui.view_clear). Returns how many (at most `max`). */
int hem_view_texts(const char **texts, struct nk_rect *rects, int max);

/** Default slice placement for the loaded scene (plane through the first source). */
void hem_app_default_view(App *app);
/** Next volume display in the 3D view (off, cloud, isosurface, both); saved in the prefs. */
void hem_app_cycle_volume(App *app);
/** The 3D view's projection: 1 orthographic, 0 perspective (View menu, Alt+5, the column). */
void hem_app_set_projection(App *app, int ortho);
/** Frame the 3D view on everything (selected 0) or on the selection (1; a notice when nothing
 *  is selected); shows the 3D view. */
void hem_app_frame3d(App *app, int selected);
/** Look from axis view 0..5 (+x, -x, +y, -y, +z, -z) in the 3D view, which it shows; from the
 *  other side when already there. */
void hem_app_look_from(App *app, int view);
/** Load a scene file (same as Open). */
void hem_app_load(App *app, const char *path);
/** Start screen (src/app/start.c): open it, and build it for this frame. */
void hem_start_show(App *app);
void hem_start_screen(App *app);
/** The welcome screen's background (app/welcome_bg.h) is drawn on this window this frame:
 *  the welcome screen is open on the main window and glass is not drawn solid (panels.c). */
int hem_start_bg_shown(const App *app);
/** Its Pause background button and the button's width (0: not shown), panels.c. */
float hem_start_bg_button_width(App *app);
void hem_start_bg_button(App *app);

/** The confirmation dialog (src/app/panels.c): "Save changes?" or "Discard this run?"
 *  (app->confirm_kind); sets app->confirm_choice. */
void hem_confirm_dialog(App *app);
/** What the open dialog asks, in a few words (for an agent told to wait). */
const char *hem_confirm_question(const App *app);

/** Show a short message over the viewport for a few seconds; warnings and errors from the
 *  log show up here too. `color` is a palette colour. */
void hem_app_notice(App *app, unsigned color, const char *fmt, ...);

/* ------------------------------------------------------------------ capabilities (capabilities.c)
 */

/** Work the project's capabilities out again if the scene changed since (cheap otherwise). */
void hem_app_caps_refresh(App *app);
/** 1 when capability `id` is on in the open project ("core": always). */
int hem_app_cap_on(const App *app, const char *id);
/** Turn a capability on or off through the operator project.capability.set: one undo step,
 *  the same as MCP. A view of a capability turned off goes back to the Slice. 0, or -1 with a
 *  message. */
int hem_app_set_capability(App *app, const char *id, int on, char *err, size_t err_size);
/** The capability a view mode belongs to (0 Slice, 1 Far field, ... 7 Structures). */
const char *hem_view_mode_capability(int mode);
/** The capability an Insert row (a HemAddKind, -1 a mesh) belongs to. */
const char *hem_add_kind_capability(int kind);
/** The project home's Capabilities page (capabilities_page.c), drawn over the working area. */
void hem_capabilities_page(App *app);
/** A view mode that is on: `mode` itself, or the Slice. */
int hem_app_view_allowed(const App *app, int mode);

/* ------------------------------------------------------------------ layouts (workspaces.c) */

/** Apply a layout preset (Simulate, Model, Results: app/layouts.h) or one of the person's own,
 *  by name: panels, the left panel's tab and the view; never the document. 0, or -1. */
int hem_app_layout_use(App *app, const char *name, char *err, size_t err_size);
/** Save the current layout under `name` (NULL or "": "My layout N"), replacing one of that name;
 *  kept in prefs.txt. 0, or -1. */
int hem_app_layout_save(App *app, const char *name, char *err, size_t err_size);
/** Remove one of the person's own layouts. 0, or -1. */
int hem_app_layout_remove(App *app, const char *name, char *err, size_t err_size);

/* ------------------------------------------------------------------ the Tools tab (tools_tab.c) */

/** An app tool: how picking an operator in the Tools tab starts it. Without one, the Tools tab
 *  shows the operator's option set in the panel with OK and Cancel and runs it on OK. An
 *  interactive tool (HEM_OPF_MODAL: drawing a line in the Sketcher) registers start, and
 *  optionally preview and cancel; it ends in one operator call through hem_app_tool_run. */
typedef struct HemAppTool {
    const char *op; /* the operator's name */
    /* picked: start the interactive tool (it takes the pointer in its view); 0, or -1 */
    int (*start)(App *app, const struct HemOperator *op);
    /* the settings changed: show the result in the view, changing no document (NULL: none) */
    void (*preview)(App *app, const struct cJSON *params);
    /* Esc or Cancel: drop the preview; the document stays as it was (NULL: nothing to do) */
    void (*cancel)(App *app);
    /* OK ran the operator: `result` is its report (NULL: nothing to do) */
    void (*done)(App *app, const struct cJSON *result);
} HemAppTool;

/** The hook registered for an operator, or NULL (tools_tab.c's list of domain tables). */
const HemAppTool *hem_app_tool_find(const char *op);
/** What is selected, as document paths ("objects/plate"): the Tools tab's context. Returns
 *  the count (0 or 1 today); `buf` holds the text the paths point into. */
int hem_app_selection_paths(const App *app, const char **paths, int max, char *buf, size_t size);
/** Pick a tool: its hook starts it, or its settings open in the Tools tab (the left panel and
 *  its Tools tab are shown), filled from the selection. 0, or -1 (a notice says why). */
int hem_app_tool_pick(App *app, const char *op);
/** OK: run the open tool with its settings, one undo step; the panel goes back to the lists. */
int hem_app_tool_ok(App *app);
/** Cancel (Esc): close the open tool; the document is unchanged. */
void hem_app_tool_cancel(App *app);
/** Run an operator from the app (a tool's OK, an interactive tool's end): one undo step, the
 *  capabilities' gate, Recent tools. 0, or -1 with a message. `result` (may be NULL) gets
 *  the operator's report, the caller's to delete. */
int hem_app_tool_run(App *app, const char *op, const struct cJSON *params, struct cJSON **result,
                     char *err, size_t err_size);
/** The Tools tab's content (panels.c calls it in the left panel). */
void hem_tools_tab(App *app);
/** 1 when operator `op` is in the Favourites; toggle pins or unpins it (kept in prefs.txt). */
int hem_app_tool_favourite(const App *app, const char *op);
void hem_app_tool_favourite_toggle(App *app, const char *op);

/** Build all panels for this frame. */
void hem_panels_build(App *app);
/** Build a view window's contents (its state is in App; `kind` is a HemWinKind). */
void hem_panels_build_window(App *app, int kind);

#endif
