/*
 * HEM projects (.hem): what a project file holds and how the app, hem-cli and the MCP server
 * save and open one (docs/hem-format.md, "Project contents"). The container itself is
 * src/io/hemfile.h; this layer decides which chunks a project has and checks them:
 *
 *   scene.json      the scene document (required): the same JSON as a scene file
 *   settings.json   view and run settings (option set project.settings)
 *   layout.json     the workspace layout: panels and windows (option set project.layout)
 *   thumbnail.png   a small picture of the view (optional)
 *
 * and the manifest's "meta" object, read without opening any chunk (the welcome screen's
 * recent projects): the title, the run's state (new, running, paused, done, failed), how far
 * it got, and what else the file holds.
 *
 * The settings and the layout belong to the app; hem-cli and the MCP server keep them as
 * they are when they save a project they opened, so nothing is lost on the way.
 */
#ifndef HEM_PROJECT_PROJECT_H
#define HEM_PROJECT_PROJECT_H

#include "io/hemfile.h"

#include <stddef.h>

struct cJSON;
struct HemOptionSet;

#define HEM_PROJECT_SCENE     "scene.json"
#define HEM_PROJECT_SETTINGS  "settings.json"
#define HEM_PROJECT_LAYOUT    "layout.json"
#define HEM_PROJECT_THUMBNAIL "thumbnail.png"

#define HEM_PROJECT_MAX_SCENE     ((uint64_t)64 << 20) /* bytes: as a scene file */
#define HEM_PROJECT_MAX_THUMBNAIL ((uint64_t)4 << 20)

/** Where a project's run stands (meta "state"). */
typedef enum HemProjectState {
    HEM_PROJECT_NEW = 0, /* never run, or reset */
    HEM_PROJECT_RUNNING, /* saved while running (autosave) */
    HEM_PROJECT_PAUSED,  /* stopped part way: it can resume */
    HEM_PROJECT_DONE,    /* ran to its end */
    HEM_PROJECT_FAILED,  /* stopped by an error (the message is in `error`) */
    HEM_PROJECT_STATE_COUNT
} HemProjectState;

/** "new", "running", "paused", "done", "failed"; -1 from a name that is none of them. */
const char *hem_project_state_name(HemProjectState s);
int hem_project_state_from_name(const char *name);

/** What a project file says about itself (the manifest's meta), read without its chunks. */
typedef struct HemProjectInfo {
    char title[96];        /* the scene's name */
    HemProjectState state; /* the run's state */
    char error[256];       /* why it failed, or "" */
    long step, steps;      /* electromagnetic run: steps done and in all (0 when none) */
    double time, end_time; /* world run: simulated seconds done and to run (0 when none) */
    int has_run;           /* the file holds the run's state (it can resume) */
    int has_recording;     /* the file holds a recording (it can replay) */
    int autosave;          /* written by autosave or crash recovery, not by Save */
    char saved_by[16];     /* "app", "cli" or "mcp" */
    /* from the manifest */
    char created[32], modified[32];
    char writer[96];
    int version[3];
} HemProjectInfo;

/** A project in memory: what Save writes and Open reads. */
typedef struct HemProject {
    char *scene;              /* the scene document as JSON text (required) */
    struct cJSON *settings;   /* NULL: none */
    struct cJSON *layout;     /* NULL: none */
    unsigned char *thumbnail; /* PNG, or NULL */
    size_t thumbnail_size;
    HemProjectInfo info;
} HemProject;

void hem_project_init(HemProject *p);
void hem_project_free(HemProject *p);

/** 1 when `path` names a project file (by its first bytes, else its extension). */
int hem_project_is_file(const char *path);

/** Start saving `p` to `path`: the scene, settings, layout and thumbnail are written; the
 *  caller may add the run's state and recording to the returned writer, then calls
 *  hem_project_finish(). NULL with the reason. `created`: keep this creation time (the file
 *  being replaced), or NULL. */
HemFileWriter *hem_project_begin(const char *path, const HemProject *p, const char *created,
                                 char *err, size_t err_size);
/** The same into memory (tests, MCP answers). */
HemFileWriter *hem_project_begin_memory(const HemProject *p, char *err, size_t err_size);
/** Write the meta from `info` and finish the file (hem_file_writer_finish). 0, or -1. */
int hem_project_finish(HemFileWriter *w, const HemProjectInfo *info, char *err, size_t err_size);
/** Save `p` with nothing else (no run, no recording). 0, or -1 with the reason. */
int hem_project_save(const char *path, const HemProject *p, char *err, size_t err_size);

/** Open `path` and read its scene, settings, layout, thumbnail and info into `out` (which is
 *  initialised first). The settings and layout are checked against their option sets; one
 *  that does not pass is dropped and `warning` says why (the project still opens). With
 *  `file`, the open HemFile is handed back for the run's state and recording (close it with
 *  hem_file_close); else it is closed. 0, or -1 with the reason. */
int hem_project_load(const char *path, HemProject *out, HemFile **file, char *warning,
                     size_t warning_size, char *err, size_t err_size);
/** The same from an open file (borrowed). */
int hem_project_read(HemFile *f, HemProject *out, char *warning, size_t warning_size, char *err,
                     size_t err_size);
/** Only the info, from the manifest (fast: no chunk is read). 0, or -1 with the reason. */
int hem_project_peek(const char *path, HemProjectInfo *info, char *err, size_t err_size);
/** The info of an open file. */
int hem_project_info(HemFile *f, HemProjectInfo *info, char *err, size_t err_size);

/** The info as JSON (MCP and hem-cli answers; caller deletes). */
struct cJSON *hem_project_info_json(const HemProjectInfo *info);

/** Check settings or layout JSON against its option set (project.settings, project.layout),
 *  including the parts the sets keep free-form. 0, or -1 with the reason. */
int hem_project_check_settings(const struct cJSON *settings, char *err, size_t err_size);
int hem_project_check_layout(const struct cJSON *layout, char *err, size_t err_size);

/** The project option sets (src/project/project_options.c), for the schema registry. */
const struct HemOptionSet *hem_project_option_sets(int *count);

#endif
