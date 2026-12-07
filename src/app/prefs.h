/*
 * Per-user app settings kept between sessions: recent scene files and whether the start
 * screen opens at launch. Stored as plain "key=value" lines in prefs.txt in the settings
 * folder (src/platform/paths.h).
 */
#ifndef HEM_APP_PREFS_H
#define HEM_APP_PREFS_H

#define HEM_RECENT_MAX 8

typedef struct HemPrefs {
    int show_start; /* open the start screen at launch */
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
