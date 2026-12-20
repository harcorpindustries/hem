/*
 * HEM projects (.hem): what a project file holds and how the app, hem-cli and the MCP server
 * save and open one (docs/hem-format.md, "Project contents"). The container itself is
 * src/io/hemfile.h; this layer decides which chunks a project has and checks them:
 *
 *   scene.json      the scene document (required): the same JSON as a scene file
 *   settings.json   view and run settings (option set project.settings)
 *   layout.json     the workspace layout: panels and windows (option set project.layout)
 *   thumbnail.png   a small picture of the view (optional)
 *   history.json    the undo history (optional, off by default: Save's `history`)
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
#define HEM_PROJECT_HISTORY   "history.json"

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
    char origin[1024];     /* autosave: the file the work belongs to ("" when it has none) */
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
    struct cJSON *history;    /* the undo history (hem_doc_history_save), or NULL: none */
    unsigned char *thumbnail; /* PNG, or NULL */
    size_t thumbnail_size;
    int reference_meshes; /* save: mesh files referred to by path, not embedded */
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
/** Check the outline of a saved undo history (version, position, steps); its steps are checked
 *  against the scene when it is taken (hem_doc_history_load). 0, or -1 with the reason. */
int hem_project_check_history(const struct cJSON *history, char *err, size_t err_size);

/* ------------------------------------------------------------------ the run's state (run.c)
 *
 *   run/state.json  what the run is: engine (em, world, or both), backend, step and steps,
 *                   world time, and the SHA-256 of the scene it ran (a resume is refused when
 *                   the scene was changed since)
 *   run/em/<part>   the electromagnetic solver's state: fields (binary32, shuffled), particles
 *                   and counters (bytes)
 *   run/world       the world's checkpoint (src/world/checkpoint.c), every module included
 */

struct HemState;
struct HemScene;

#define HEM_PROJECT_RUN_INFO  "run/state.json"
#define HEM_PROJECT_RUN_EM    "run/em/"
#define HEM_PROJECT_RUN_WORLD "run/world"

/** The digest of a scene as it runs (its normalised JSON), as 64 hexadecimal digits. */
int hem_project_scene_digest(const struct HemScene *s, char hex[65]);
/** Add a solver state's parts as chunks `prefix` + name (binary32 parts shuffled and checked
 *  finite: a run that has gone unstable cannot be saved). 0, or -1 with the reason. */
int hem_project_put_state(HemFileWriter *w, const char *prefix, const struct HemState *st,
                          char *err, size_t err_size);
/** Read every chunk under `prefix` into `st` (names without the prefix), refusing more than
 *  `max_bytes` in all. 0, or -1 with the reason. */
int hem_project_get_state(HemFile *f, const char *prefix, struct HemState *st, uint64_t max_bytes,
                          char *err, size_t err_size);
/* The run of a project as its front ends save and resume it. A run is described by
 * run/state.json: {"scene_sha256", "em": {"backend", "step", "steps"}, "world": {"time"}}.
 * Saving: hem_project_run_info_new(), then hem_project_put_em() and/or
 * hem_project_put_world(), then hem_project_put_run_info(). Resuming:
 * hem_project_get_run_info(), hem_project_check_scene(), then hem_project_get_em() (into a
 * state the solver takes back) and/or hem_project_get_world(). */
struct HemWorld;
/** A new run description for `scene` (its digest). NULL when out of memory. */
struct cJSON *hem_project_run_info_new(const struct HemScene *scene);
/** The scene to resume on is the one the run was saved from. 0, or -1 with the reason. */
int hem_project_check_scene(const struct cJSON *info, const struct HemScene *scene, char *err,
                            size_t err_size);
/** The electromagnetic solver's state, saved from `backend` ("cpu", "gpu", "multi_gpu") at
 *  `step` of `steps`. 0, or -1 with the reason. */
int hem_project_put_em(HemFileWriter *w, struct cJSON *info, const struct HemState *st,
                       const char *backend, long step, long steps, char *err, size_t err_size);
/** Read the saved electromagnetic state for a solver on `backend` (refused when it was saved
 *  on another one: resuming is bit for bit only on the backend that saved it). 0; 1 when the
 *  project has no electromagnetic run; -1 with the reason. */
int hem_project_get_em(HemFile *f, const struct cJSON *info, const char *backend,
                       struct HemState *st, char *err, size_t err_size);
/** The world's checkpoint (every module, field and coupling). 0, or -1 with the reason. */
int hem_project_put_world(HemFileWriter *w, struct cJSON *info, struct HemWorld *world, char *err,
                          size_t err_size);
/** Load the saved world into `world`, built from the same scene. 0; 1 when the project has no
 *  world run; -1 with the reason. */
int hem_project_get_world(HemFile *f, const struct cJSON *info, struct HemWorld *world, char *err,
                          size_t err_size);
/** Write run/state.json (an object) and read it back (NULL when the file has none, with
 *  `err` set when it is there but not valid). */
int hem_project_put_run_info(HemFileWriter *w, const struct cJSON *info, char *err,
                             size_t err_size);
struct cJSON *hem_project_get_run_info(HemFile *f, char *err, size_t err_size);

/* ------------------------------------------------------------------ the recording (recording.c)
 *
 *   recording/index.json   the recorded plane (axis, index, width, height), the solver step of
 *                          every frame, the time step, the error bounds (0: exact), and the
 *                          probes' extent
 *   recording/e/<frame>    Ex, Ey, Ez on the plane (binary32; within error_bound_e if > 0)
 *   recording/h/<frame>    Hx, Hy, Hz on the plane (within error_bound_h if > 0)
 *   recording/materials    the plane's material indices (u32)
 *   recording/probes       every probe at every step recorded (binary32, always exact)
 */
#define HEM_PROJECT_REC_INDEX      "recording/index.json"
#define HEM_PROJECT_REC_MATERIALS  "recording/materials"
#define HEM_PROJECT_REC_PROBES     "recording/probes"
#define HEM_PROJECT_REC_MAX_FRAMES 100000
#define HEM_PROJECT_REC_MAX_PLANE  ((uint64_t)1 << 26) /* nodes in the plane */

typedef struct HemRecordingInfo {
    int axis;                /* plane normal 0..2 */
    int index;               /* node along it */
    uint32_t width, height;  /* the plane */
    int count;               /* frames */
    uint32_t *steps;         /* [count] solver step of each frame (malloc'd) */
    uint32_t interval;       /* steps between frames as recorded */
    double dt;               /* s per step */
    double bound_e, bound_h; /* absolute error bounds, V/m and A/m (0: exact) */
    int has_materials;
    uint32_t nprobe, probe_steps; /* probes recorded: how many, and steps of each */
} HemRecordingInfo;

void hem_recording_info_free(HemRecordingInfo *info);
/** Write one frame (3 * width * height floats each of E and H) as frame `i`, within the
 *  bounds (0: exact). 0, or -1 with the reason. */
int hem_project_put_frame(HemFileWriter *w, int i, const float *e, const float *h, size_t plane,
                          double bound_e, double bound_h, char *err, size_t err_size);
/** Write the index (after the frames), the materials (may be NULL) and the probes (may be
 *  NULL: nprobe * probe_steps floats). 0, or -1 with the reason. */
int hem_project_put_recording(HemFileWriter *w, const HemRecordingInfo *info, const uint32_t *mat,
                              const float *probes, char *err, size_t err_size);
/** Read and check the index: 0 (info filled), 1 when the project has no recording, -1 with the
 *  reason. Every frame the index names must be in the file with its size. */
int hem_project_recording(HemFile *f, HemRecordingInfo *info, char *err, size_t err_size);
/** Read frame `i` (3 * width * height floats each). 0, or -1 with the reason. */
int hem_project_read_frame(HemFile *f, const HemRecordingInfo *info, int i, float *e, float *h,
                           char *err, size_t err_size);
/** Read the materials (width * height) or the probes (nprobe * probe_steps). 0, or -1. */
int hem_project_read_rec_materials(HemFile *f, const HemRecordingInfo *info, uint32_t *mat,
                                   char *err, size_t err_size);
int hem_project_read_rec_probes(HemFile *f, const HemRecordingInfo *info, float *probes, char *err,
                                size_t err_size);

/** One quantity of a frame on the plane (`plane` = width * height values into `out`):
 *  `component` 0..5 Ex..Hz, 6 |E|, 7 |H|; -1 from an unknown name ("Ex".."Hz", "E", "H"). */
void hem_recording_component(const float *e, const float *h, size_t plane, int component,
                             float *out);
int hem_recording_component_from_name(const char *name);
/** Index of the recorded frame at or before solver step `step` (0 when none is). */
int hem_recording_frame_at(const HemRecordingInfo *info, uint32_t step);

/* ------------------------------------------------------------------ meshes (meshes.c)
 *
 *   meshes.json   [{"file", "chunk", "sha256"}]: the mesh files the scene names, embedded
 *   meshes/<n>    each file's bytes
 */
#define HEM_PROJECT_MESHES "meshes.json"

/** Embed every mesh file the scene names (each once). Only a file this process loaded as a
 *  mesh, with permission (scene/mesh_gate.h), is embedded; any other path the scene text
 *  names fails the save. The number embedded, or -1 with the reason. */
int hem_project_put_meshes(HemFileWriter *w, const char *scene_json, char *err, size_t err_size);
/** Write the embedded meshes to the cache folder (HEM_MESH_CACHE, else hem-meshes in the
 *  temporary folder), checked against their digests, and point the scene at them (the text is
 *  replaced). The number of objects pointed, 0 when the project embeds none, -1 with the
 *  reason. hem_project_read does this itself. */
int hem_project_get_meshes(HemFile *f, char **scene_json, char *err, size_t err_size);
/** The digest of a scene document with each mesh file named by its contents' SHA-256, so the
 *  same scene from another folder or machine has the same digest. 0, or -1. */
int hem_project_scene_digest_json(const char *scene_json, char hex[65]);

/** The project option sets (src/project/project_options.c), for the schema registry. */
const struct HemOptionSet *hem_project_option_sets(int *count);

#endif
