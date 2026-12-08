/*
 * Per-user app settings kept between sessions: recent scene files and whether the start
 * screen opens at launch. Stored as plain "key=value" lines in prefs.txt in the settings
 * folder (src/platform/paths.h).
 */
#ifndef HEM_APP_PREFS_H
#define HEM_APP_PREFS_H

#define HEM_RECENT_MAX 8

/** How a side column or the log is shown. */
enum { HEM_PANEL_OPEN = 0, HEM_PANEL_COLLAPSED = 1, HEM_PANEL_HIDDEN = 2 };

/** The window's layout (logical px; 0 = the default size). */
typedef struct HemLayout {
    float left_w, right_w, log_h; /* column widths and the log's height */
    float split_left;             /* Scene tree's share of the left column (0..1) */
    float split_right;            /* Simulation's share of the right column (0..1) */
    int left, right, log;         /* HEM_PANEL_* */
} HemLayout;

typedef struct HemPrefs {
    HemLayout layout; /* panel sizes and states, restored at launch */
    int show_start;   /* open the start screen at launch */
    int n_recent;
    char recent[HEM_RECENT_MAX][1024]; /* absolute paths, most recent first */
    int read_only;                     /* scripted runs (smoke, tour): never write */
} HemPrefs;

/** Defaults, then whatever the settings file holds. */
void hem_prefs_load(HemPrefs *p);
void hem_prefs_save(const HemPrefs *p);
/** Move `path` to the top of the recent list (made absolute) and save. */
void hem_prefs_add_recent(HemPrefs *p, const char *path);

#endif
