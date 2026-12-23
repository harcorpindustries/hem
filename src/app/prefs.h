/*
 * Per-user app settings kept between sessions: recent scene files, whether the start
 * screen opens at launch, the panel layout and the volume view settings. Stored as plain
 * "key=value" lines in prefs.txt in the settings folder (src/platform/paths.h).
 */
#ifndef HEM_APP_PREFS_H
#define HEM_APP_PREFS_H

#define HEM_RECENT_MAX 8
#define HEM_PREFS_WINS 6
/* objects hidden in the views (View > Hide, Isolate), by name; a view setting, not the scene's */
#define HEM_HIDDEN_MAX  64
#define HEM_HIDDEN_NAME 48 /* HEM_NAME_MAX */

/* the Tools tab's Favourites: operator names the person pinned */
#define HEM_FAV_MAX  16
#define HEM_FAV_NAME 48

/* the person's own layouts (Layout > Save current layout), by name */
#define HEM_USER_LAYOUTS 8
#define HEM_LAYOUT_NAME  32

/* interface size (View > Interface size, Settings > General), percent */
#define HEM_UI_SIZE_MIN  75
#define HEM_UI_SIZE_MAX  200 /* WCAG 2.2 1.4.4: text to 200 % */
#define HEM_UI_SIZE_STEP 5

/** `pct` on the interface-size steps, within HEM_UI_SIZE_MIN..MAX. */
int hem_ui_size_clamp(int pct);

/** An accessibility display setting: follow the system's, or HEM's own on or off
 *  (EN 301 549 clause 11.7: the user's preferences). DESIGN.md, "OS preferences". */
enum { HEM_PREF_SYSTEM = 0, HEM_PREF_ON = 1, HEM_PREF_OFF = 2 };

/** "system", "on" or "off" for a HEM_PREF_* value; -1 from the name when it is none of them. */
const char *hem_pref_mode_name(int mode);
int hem_pref_mode_from_name(const char *name);

/** How a side column or the log is shown. */
enum { HEM_PANEL_OPEN = 0, HEM_PANEL_COLLAPSED = 1, HEM_PANEL_HIDDEN = 2 };

/** The window's layout (logical px; 0 = the default size). */
typedef struct HemLayout {
    float left_w, right_w, log_h; /* column widths and the log's height */
    float split_left;             /* Scene tree's share of the left column (0..1) */
    float split_right;            /* Simulation's share of the right column (0..1) */
    int left, right, log;         /* HEM_PANEL_* */
} HemLayout;

/** What the 3D view shows of the field inside the domain. */
enum { HEM_VOLUME_OFF = 0, HEM_VOLUME_CLOUD = 1, HEM_VOLUME_ISO = 2, HEM_VOLUME_BOTH = 3 };
enum { HEM_VOLUME_LOW = 0, HEM_VOLUME_MEDIUM = 1, HEM_VOLUME_HIGH = 2 };

/** Volume view settings (shaders/volume.wgsl): the cloud's threshold and opacity are on the
 *  shaped scale of the slice view (0..1); isosurface levels are in dB below the display
 *  range, the second one off when two_levels is 0. */
typedef struct HemVolumeSettings {
    int mode;        /* HEM_VOLUME_* */
    float threshold; /* cloud: shaped values below this are clear */
    float opacity;   /* cloud: opacity per texel at full strength */
    float iso_db;    /* first isosurface, dB below the range */
    float iso2_db;   /* second isosurface */
    int two_levels;
    int quality; /* HEM_VOLUME_LOW / MEDIUM / HIGH */
} HemVolumeSettings;

/** Default volume settings. */
void hem_volume_settings_default(HemVolumeSettings *v);

/** 1 when every member of `a` equals that of `b`. */
int hem_volume_settings_equal(const HemVolumeSettings *a, const HemVolumeSettings *b);

typedef struct HemPrefs {
    HemLayout layout;             /* panel sizes and states, restored at launch */
    const HemLayout *layout_kept; /* not saved: while the focus mode hides the panels, the
                                     states saved in their place (NULL otherwise) */
    HemVolumeSettings volume;     /* the 3D view's volume display */
    int show_start;               /* open the start screen at launch */
    int screen_reader;        /* hand the interface to screen readers (on unless switched off) */
    unsigned folded;          /* panel sections folded closed: bit per HemFold (app.h) */
    int grid3d;               /* the 3D view's ground grid (View > Ground grid) */
    int scroll_zoom;          /* trackpad scrolling zooms the view (as a wheel does) instead of
                                 panning the slice and orbiting the 3D view */
    int ui_size;              /* interface size, percent of the display's own scale
                                 (HEM_UI_SIZE_MIN..MAX; 100 the system's): text and controls */
    int ui_comfortable;       /* "Comfortable for this screen": the scale fine-tuned to the
                                 monitor's physical size first (ui_scale.h) */
    int reduce_transparency;  /* HEM_PREF_*: glass drawn solid */
    int increase_contrast;    /* HEM_PREF_*: glass drawn solid */
    int reduce_motion;        /* HEM_PREF_*: no springs, no glass bend, no pulse */
    float glass_transparency; /* 1 the lightest contrast-safe glass tint, 0 the most solid */
    int refraction_bend;      /* glass bends what is behind it (over static backdrops only) */
    int welcome_motion;       /* the welcome screen's background moves (its Pause background) */
    int sketch_tip_done;      /* the Sketch view's first-use tip was dismissed (shown once) */
    int n_recent;
    char recent[HEM_RECENT_MAX][1024]; /* absolute paths, most recent first */
    int n_wins;                        /* view windows open at the last exit */
    int wins[HEM_PREFS_WINS][6];       /* each: kind, view mode, x, y, width, height */
    int read_only;                     /* scripted runs (smoke, tour): never write */
    /* Settings > Projects: what Save keeps (op.project.save: run, recording,
     * recording_error_e, recording_error_h) */
    int save_run, save_recording;
    int autosave_minutes;    /* Settings > Projects: every so many minutes (0: off) */
    int reference_meshes;    /* Settings > Projects: mesh files referred to by path, not embedded */
    int save_history;        /* Settings > Projects: Save keeps the undo history (op.project.save
                                history; off by default, so a shared project holds no past edits) */
    long long history_bytes; /* Settings > Projects: the undo history's memory budget, bytes
                                (HEM_HISTORY_BYTES_MIN..MAX) */
    double rec_error_e, rec_error_h; /* V/m, A/m; 0: the recording is exact */
    /* the person's own layouts: name, panel states and sizes, the side tab and the view */
    int n_layouts;
    struct {
        char name[HEM_LAYOUT_NAME];
        HemLayout layout;
        int side_tab, view_mode;
    } layouts[HEM_USER_LAYOUTS];
    int side_tab; /* the left panel's tab: 0 Project, 1 Tools (DESIGN.md "One tool, not a
                     bundle", rule B) */
    int n_fav;    /* the Tools tab's Favourites, in the order pinned */
    char fav[HEM_FAV_MAX][HEM_FAV_NAME];
    /* names of the objects hidden in the views */
    int n_hidden;
    char hidden[HEM_HIDDEN_MAX][HEM_HIDDEN_NAME];
} HemPrefs;

/* the undo history's memory budget (Settings > Projects), bytes */
#define HEM_HISTORY_BYTES_MIN     (16LL << 20)
#define HEM_HISTORY_BYTES_MAX     (4096LL << 20)
#define HEM_HISTORY_BYTES_DEFAULT (256LL << 20)

/** The defaults, without reading the saved file (`read_only` is kept). */
void hem_prefs_defaults(HemPrefs *p);
/** Defaults, then whatever the settings file holds. */
void hem_prefs_load(HemPrefs *p);
void hem_prefs_save(const HemPrefs *p);
/** Move `path` to the top of the recent list (made absolute) and save. */
void hem_prefs_add_recent(HemPrefs *p, const char *path);

#endif
