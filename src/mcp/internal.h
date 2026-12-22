/* MCP server internals shared by the protocol layer and the tool groups. */
#ifndef HEM_MCP_INTERNAL_H
#define HEM_MCP_INTERNAL_H

#include <cJSON.h>
#include <stddef.h>

#include "hem/hem.h"
#include "hem/world.h"
#include "mcp/mcp.h"
#include "platform/thread.h"

#define MCP_PATH_MAX 1024

/* ------------------------------------------------------------------ results */

typedef struct McpResult {
    cJSON *data;    /* structured result (object), also sent as text */
    cJSON *content; /* extra content blocks: images, resource links */
    int is_error;
    char error[2048];
} McpResult;

/** Mark the call failed with a message; returns -1. */
int mcp_fail(McpResult *r, const char *fmt, ...) HEM_PRINTF_LIKE(2, 3);
/** Add a PNG image block. */
void mcp_add_png(McpResult *r, const unsigned char *png, size_t size);
/** Add a resource link to a file written by the call. */
void mcp_add_file_link(McpResult *r, const char *path, const char *mime, const char *about);

/* ------------------------------------------------------------------ calls */

typedef struct McpCall McpCall;
struct McpCall {
    McpServer *srv;
    McpChannel *ch;
    cJSON *id;             /* request id */
    cJSON *progress_token; /* NULL when the client asked for no progress */
    volatile int cancelled;
    char tool[64];
    cJSON *args;
    McpCall *next;
    /* jobs this call has looked up or created: each stays allocated until the call ends,
     * even if another call closes it meanwhile (srv->lock guards the counts) */
    struct McpJob *held[8];
    int n_held;
    int modern;    /* the request used revision 2026-07-28 or later (per-request metadata) */
    int log_level; /* io.modelcontextprotocol/logLevel of the request (rank), or -1 for none */
};

/** Progress notification for the call (no-op without a progress token). */
void mcp_progress(McpCall *c, double progress, double total, const char *message);

/* ------------------------------------------------------------------ tools */

enum {
    MCP_READ_ONLY = 1,   /* no change to scenes, jobs or files */
    MCP_DESTRUCTIVE = 2, /* may overwrite or delete */
    MCP_IDEMPOTENT = 4,  /* same call twice, same effect */
    MCP_FILES = 8,       /* reads or writes files named by the caller */
    MCP_HOST_ONLY = 16   /* only when the desktop app hosts the server */
};

typedef int (*McpToolFn)(McpCall *c, const cJSON *args, McpResult *r);

typedef struct McpTool {
    const char *name;
    const char *title;
    const char *description;
    const char *input_schema; /* JSON Schema text, with ' for " */
    int hints;
    McpToolFn fn;
} McpTool;

extern const McpTool mcp_tools_scene[];
/* options_schema (tools_options.c), listed with the scene tools */
int mcp_tool_options_schema(McpCall *c, const cJSON *args, McpResult *r);
extern const int mcp_tools_scene_count;
extern const McpTool mcp_tools_run[];
extern const int mcp_tools_run_count;
extern const McpTool mcp_tools_results[];
extern const int mcp_tools_results_count;
extern const McpTool mcp_tools_app[];
extern const int mcp_tools_app_count;
extern const McpTool mcp_tools_particles[];
extern const int mcp_tools_particles_count;
extern const McpTool mcp_tools_world[];
extern const int mcp_tools_world_count;
extern const McpTool mcp_tools_couplings[];
extern const int mcp_tools_couplings_count;
extern const McpTool mcp_tools_validity[];
extern const int mcp_tools_validity_count;
/** A tool's input schema as JSON (caller deletes): written out, or made from an option set
 *  ("@<set id>|<extra properties>"). NULL when it does not parse. */
cJSON *mcp_tool_schema(const McpTool *t);
extern const McpTool mcp_tools_project[];
extern const int mcp_tools_project_count;
extern const McpTool mcp_tools_acoustics[];
extern const int mcp_tools_acoustics_count;
extern const McpTool mcp_tools_fluid[];
extern const int mcp_tools_fluid_count;
extern const McpTool mcp_tools_struct[];
extern const int mcp_tools_struct_count;
extern const McpTool mcp_tools_rigid[];
extern const int mcp_tools_rigid_count;
extern const McpTool mcp_tools_lagrangian[];
extern const int mcp_tools_lagrangian_count;
extern const McpTool mcp_tools_validation[];
extern const int mcp_tools_validation_count;
extern const McpTool mcp_tools_doc[];
extern const int mcp_tools_doc_count;
extern const McpTool mcp_tools_design[];
extern const int mcp_tools_design_count;

/* ------------------------------------------------------------------ session state */

/* A subscriptions/listen request (revision 2026-07-28): an open stream of the change
 * notifications the client asked for, tagged with the request id. */
typedef struct McpListener {
    cJSON *id;      /* JSON-RPC id of the listen request = the subscription id */
    McpChannel *ch; /* where its notifications go; done() is called when it ends */
    char **uris;    /* resourceSubscriptions */
    int n_uris;
    int busy; /* notifications being sent right now (srv->lock) */
    int gone; /* ending: no new notifications (srv->lock) */
} McpListener;

typedef struct McpScene {
    char id[64];
    char *json; /* normalised scene JSON (hem_scene_to_json output) */
    char path[MCP_PATH_MAX];
    int dirty;
    int host;                   /* backed by the hosting app */
    struct HemDocHistory *hist; /* undo history (doc/doc.h), made on the first edit */
    /* opened from a project (.hem): its settings and layout (JSON text or NULL), kept and
     * written back by project_save; and the project's creation time */
    char *project_settings, *project_layout;
    char project_created[32];
} McpScene;

typedef enum McpJobState {
    MCP_JOB_QUEUED = 0,
    MCP_JOB_RUNNING,
    MCP_JOB_PAUSED, /* stopped at the requested step; can continue */
    MCP_JOB_DONE,
    MCP_JOB_FAILED,
    MCP_JOB_CANCELLED
} McpJobState;

typedef enum McpJobKind { MCP_JOB_RUN = 0, MCP_JOB_SPARAMS } McpJobKind;

/* Particle totals recorded while a job runs (rows of MCP_PH_COLS + nobj doubles: step, time,
 * count, injected, removed, dropped, kinetic and field energy, escaped charge, then the charge
 * collected by each object). Thinned to at most MCP_PH_MAX rows. */
enum {
    MCP_PH_STEP = 0,
    MCP_PH_TIME,
    MCP_PH_COUNT,
    MCP_PH_INJECTED,
    MCP_PH_REMOVED,
    MCP_PH_DROPPED,
    MCP_PH_KINETIC,
    MCP_PH_FIELD,
    MCP_PH_ESCAPED,
    MCP_PH_IONISATIONS, /* collisions with a gas: ionisations so far */
    MCP_PH_SECONDARY,   /* secondary electrons released so far (macro-particles) */
    MCP_PH_COLS
};
#define MCP_PH_MAX 2048
typedef struct McpPartHist {
    int nobj;     /* objects whose collected charge is kept (at most 64) */
    int n;        /* rows */
    long gap;     /* fewest steps between rows (doubles when the table is thinned) */
    double last;  /* clock time of the last row, s */
    double *rows; /* [MCP_PH_MAX][MCP_PH_COLS + nobj] */
} McpPartHist;

struct HemRecorder;
typedef struct McpJob {
    McpServer *srv;
    int id;
    McpJobKind kind;
    char scene_id[64];
    char scene_name[96];
    HemScene scene; /* the scene as it was run */
    HemMutex lock;  /* held while the solver is in use */
    HemSolver *sv;
    HemSolverInfo info;
    HemSParamResult *sp;
    HemSolverOptions opt;
    volatile long done, total, stop_at;
    volatile int state;
    volatile int cancel;
    volatile int worker; /* a worker thread is attached */
    int users;           /* tool calls holding the job (srv->lock) */
    int closing;         /* job_close has removed it from the list (srv->lock) */
    double t_start, t_end;
    McpPartHist *ph;          /* particle totals over time (scenes with particles), or NULL */
    struct HemRecorder *rec;  /* a field plane recorded while the run goes on, or NULL */
    int rec_axis, rec_frames; /* run's record argument (rec_axis -1: none) */
    double rec_pos, rec_e, rec_h;
    char error[1024];
} McpJob;

/* Limits live in McpServer.limits (configurable: mcp.h). */
cJSON *mcp_limits_json(const McpLimits *l);
/** A cursor argument (an offset given back by an earlier answer) into *out; 0 when absent. */
int mcp_cursor(const cJSON *args, const char *key, long long *out, McpResult *r);
/** Add `key` with the next cursor when next < total. */
void mcp_next_cursor(cJSON *obj, const char *key, long long next, long long total);
/** Tell subscribers that a resource changed (notifications/resources/updated). */
void mcp_notify_updated(McpServer *srv, const char *uri);
/** The same pieces: is anyone subscribed (srv->lock held), and send the notification. */
int mcp_subscribed_locked(const McpServer *srv, const char *uri);
void mcp_send_updated(McpServer *srv, const char *uri);

struct McpServer {
    HemMutex send_lock; /* one message at a time to the clients */
    char root[MCP_PATH_MAX];
    char out_dir[MCP_PATH_MAX];
    char examples_dir[MCP_PATH_MAX];
    HemBackend backend;
    int max_jobs;
    McpHostScene host;
    int has_host;
    McpChannel *def;

    HemMutex lock; /* everything below */
    HemCond cond;
    McpCall *calls;
    int n_calls; /* tool calls in progress (at most limits.max_calls) */
    int threads; /* call and job threads alive */
    McpScene *scenes;
    int n_scenes, cap_scenes, next_scene;
    McpJob **jobs;
    int n_jobs, cap_jobs, next_job, running;
    int log_level;           /* HemLogLevel forwarded to the client, or -1 for none */
    McpLimits limits;        /* resolved */
    char **subs;             /* subscribed resource URIs (resources/subscribe) */
    McpListener **listeners; /* subscriptions/listen streams */
    int n_listeners;
    int n_subs;
    struct McpWorld **worlds; /* open worlds (tools_world.c) */
    int n_worlds, next_world;
    cJSON *library; /* the session material library: an array of material entries */
    int initialized;
    char protocol[32];
    char client[128];
    volatile int closing;
};

/* scenes (tools_scene.c) */
/** Parse scene `id` (NULL or "": the only or most recent scene) into `out` (hem_scene_free it).
 *  Fills the resolved id. */
int mcp_scene_read(McpServer *srv, const char *id, HemScene *out, char resolved[64], McpResult *r);
/** Normalised JSON of a scene (malloc'd). */
char *mcp_scene_json(McpServer *srv, const char *id, char resolved[64], McpResult *r);
/** Open a new scene `doc` (checked by the scene loader) under `id` (NULL or "": the next free
 *  one), with `path` as its file (NULL: none). Returns the stored scene (caller deletes), or
 *  NULL with r failed. */
cJSON *mcp_scene_add(McpServer *srv, const char *id, cJSON *doc, const char *path,
                     char resolved[64], McpResult *r);
/** Open the project at `abs` (a checked path) as a new scene `id` (tools_project.c); fills r
 *  as scene_open does, plus the project's info. 0, or -1. */
int mcp_project_open_into(McpCall *c, const char *abs, const char *id, const cJSON *args,
                          McpResult *r);
/** Keep a project's settings and layout (JSON text, NULL: none) and creation time with scene
 *  `id`; and read them back (copies to free, "" when none), with the scene's file. */
void mcp_scene_set_project(McpServer *srv, const char *id, const char *settings, const char *layout,
                           const char *created);
int mcp_scene_get_project(McpServer *srv, const char *id, char **settings, char **layout,
                          char created[32], char path[MCP_PATH_MAX]);
/** The scene was saved to `path` (it becomes its file; not dirty any more). */
void mcp_scene_saved(McpServer *srv, const char *id, const char *path);
/** Free a scene's own memory (not the entry). */
void mcp_scene_free(McpScene *sc);
/** 1 when scene `id` is the hosting app's. */
int mcp_scene_is_host(McpServer *srv, const char *id);

/** Read-modify-store of a scene document: `edit` changes the parsed document (0, or fails r),
 *  then the scene loader checks and normalises it. `list` names the list whose edited item
 *  (index in *item_out) is returned; NULL returns the whole scene. */
typedef int (*McpEditFn)(cJSON *doc, const cJSON *args, McpResult *r, cJSON **item_out);
int mcp_scene_edit(McpCall *c, const cJSON *args, McpResult *r, McpEditFn edit, const char *list);
/** Store an edited document of scene `id` (checked by the scene loader) and record the step
 *  (before -> stored) in its undo history: `label` (NULL: named by what changed) and the
 *  operator `calls` that made it ([{op, params}] or NULL). The app's scene is recorded by the
 *  app, in its own history. Returns the stored scene (caller deletes). */
cJSON *mcp_scene_commit(McpServer *srv, const char *id, cJSON *doc, const cJSON *before,
                        const char *label, const cJSON *calls, char resolved[64], McpResult *r);
/** Undo (undo = 1) or redo `steps` steps of scene `id`; fills r with what was done. */
int mcp_scene_undo(McpCall *c, const char *id, int undo, int steps, McpResult *r);
/** The undo history of scene `id` as JSON, or NULL. */
cJSON *mcp_scene_history(McpServer *srv, const char *id);
/** Scene id's undo history as the .hem chunk keeps it (NULL: none; caller deletes). */
cJSON *mcp_scene_history_save(McpServer *srv, const char *id);
/** Take a saved undo history for scene id (a project just opened). 0, or -1 with the reason. */
int mcp_scene_history_load(McpServer *srv, const char *id, const cJSON *saved, char *err,
                           size_t err_size);
void mcp_scene_history_free(McpServer *srv);
/** Apply operator calls [{op, params}] to scene `scene` as one transaction (all or nothing,
 *  one undo step labelled `label`); fills r with the results and the history (tools_doc.c). */
int mcp_run_ops(McpCall *c, const char *scene, const cJSON *calls, const char *label, McpResult *r);
/** An open world (args.world, default the most recent) held for this call: its HemWorld,
 *  with a handle for mcp_world_unlock; NULL with r filled (tools_world.c). */
HemWorld *mcp_world_lock(McpCall *c, const cJSON *args, McpResult *r, void **handle);
void mcp_world_unlock(McpServer *srv, void *handle);
int mcp_world_id(const void *handle);
/** The id of the scene an open world was built from. */
const char *mcp_world_scene(const void *handle);
/** Recordings the scene's acoustics modules read (signal wav): each file resolved as every
 *  MCP path is (relative to the output folder, inside the server's root) and made
 *  absolute in the scene's configuration; 0, or -1 with r filled (tools_acoustics.c). */
int mcp_acoustics_files(McpServer *srv, HemScene *s, McpResult *r);
/** A version 1 document that uses version 2 keys becomes version 2 (in place). */
void mcp_scene_upgrade(cJSON *doc);

/* worlds (tools_world.c) */
void mcp_worlds_free(McpServer *srv);
/** Status of world `id` for the hem://world/{id} resource, or NULL. */
cJSON *mcp_world_resource(McpServer *srv, int id);
/** Status of job `id` for the hem://job/{id} resource, or NULL. */
cJSON *mcp_job_resource(McpServer *srv, int id);

/* jobs (tools_run.c) */
/** Look up a job (id <= 0: the most recent) and lock it; mcp_job_release unlocks. */
McpJob *mcp_job_acquire(McpCall *c, const cJSON *args, McpResult *r);
/** Wait for a free run slot (at most --jobs solvers at once, shared with jobs); -1 when the
 *  call is cancelled or the server closes. mcp_run_slot_give returns it. */
int mcp_run_slot_take(McpCall *c, McpResult *r);
void mcp_run_slot_give(McpServer *srv);
/** Let go of every job the call holds (server.c, when the call ends). */
void mcp_job_drop_all(McpCall *c);
void mcp_job_release(McpJob *job);
const char *mcp_job_state_name(int state);
void mcp_jobs_free(McpServer *srv);
/** Solver options from the backend, fallback_adapter, gpu_validation and gpu_api arguments. */
int mcp_solver_options(const cJSON *args, HemBackend def, HemSolverOptions *opt, McpResult *r);

/** Projects (tools_run.c): the state of a run job (args.job) that is paused, done or
 *  cancelled, with the scene it ran (malloc'd JSON), its backend and progress; and a new
 *  paused job of scene `scene_id` resumed from a project's run. 0, or -1 with r filled. */
struct HemState;
struct HemFile;
struct HemFileWriter;
/** Write the recording of the job `args` names (if it records) into `w`; *wrote 1 when it
 *  did. 0, or -1 with the reason in r. */
int mcp_job_put_recording(McpCall *c, const cJSON *args, struct HemFileWriter *w, int *wrote,
                          McpResult *r);
int mcp_job_save_state(McpCall *c, const cJSON *args, struct HemState *st, char **scene_json,
                       char *backend, size_t backend_size, long *step, long *steps, McpResult *r);
int mcp_job_resume(McpCall *c, const char *scene_id, const cJSON *args, struct HemFile *f,
                   const cJSON *info, McpResult *r);

/** Projects (tools_world.c): put world args.world into a project being written (w may be
 *  NULL: only the scene and times), with the scene it was built from; and a new world of scene
 *  `scene_id` resumed from a project's run. 0, or -1 with r filled. */
struct HemFileWriter;
int mcp_world_save_state(McpCall *c, const cJSON *args, struct HemFileWriter *w, cJSON *info,
                         char **scene_json, double *time, double *end_time, McpResult *r);
int mcp_world_resume(McpCall *c, const char *scene_id, struct HemFile *f, const cJSON *info,
                     McpResult *r);

/* particles (tools_particles.c) */
/** Record the particle totals of a job that holds a solver (call with job->lock held). With
 *  `force` 0 a row is added at most every 0.25 s of clock time. */
void mcp_particles_record(McpJob *job, int force);
void mcp_particles_hist_free(McpPartHist *ph);

/* ------------------------------------------------------------------ helpers (util.c) */

const char *mcp_arg_str(const cJSON *args, const char *key);
/** 1 and *out when the key holds a number, 0 when absent; -1 (and r failed) if not a number. */
int mcp_arg_num(const cJSON *args, const char *key, double *out, McpResult *r);
int mcp_arg_bool(const cJSON *args, const char *key, int def);
/** `v` converted to int and clamped to [lo, hi]; NaN gives lo (a cast of NaN or of a value out
 *  of range is undefined). Truncates like a cast: pass floor() or + 0.5 for other rounding. */
int mcp_clamp_int(double v, int lo, int hi);
/** vec3 (array of 3 numbers or one number); same returns as mcp_arg_num. */
int mcp_arg_vec3(const cJSON *args, const char *key, double out[3], McpResult *r);

/** Absolute path for a file the caller named, checked against --root. */
int mcp_path(McpServer *srv, const char *path, char *out, size_t size, McpResult *r);
/** Output file: the caller's path, or `default_name` in the output folder. Creates folders. */
int mcp_out_path(McpServer *srv, const char *path, const char *default_name, char *out, size_t size,
                 McpResult *r);
const char *mcp_mime_for(const char *path);
/** Read a whole file (malloc'd, NUL-terminated); NULL on failure. */
char *mcp_read_file(const char *path, size_t *size, long long max);
/** Resolve symbolic links in the allowed folder (in place) so mcp_path can compare. */
void mcp_resolve_root(char *root, size_t size);
char *mcp_base64(const unsigned char *data, size_t size);

/** Add numbers as an array, thinned to at most `max_points` (0: all). Returns the stride. */
size_t mcp_add_series(cJSON *obj, const char *key, const float *v, size_t n, size_t stride_in,
                      size_t max_points);

/* protocol (server.c) */
void mcp_send_json(McpServer *srv, McpChannel *ch, cJSON *msg); /* takes ownership */
void mcp_log_to_client(McpServer *srv, HemLogLevel level, const char *message);

/* resources (resources.c) */
/** The app's UI tree (host only): its subscribers hear when the tree changes. */
#define MCP_UI_TREE_URI "hem://ui/tree"
cJSON *mcp_resources_list(McpServer *srv);
cJSON *mcp_resource_templates(void);
/** contents array for resources/read, or NULL with a message. */
cJSON *mcp_resource_read(McpServer *srv, const char *uri, char *err, size_t err_size);

/* prompts (prompts.c) */
cJSON *mcp_prompts_list(void);
cJSON *mcp_prompt_get(const char *name, const cJSON *args, char *err, size_t err_size);

#endif
