/*
 * Run tools: simulations and S-parameter sweeps as jobs on worker threads, with progress,
 * pausing at a step, continuing, cancelling and waiting; GPU device queries.
 */
#include "api/solver_state.h"
#include "fdtd/fdtd_tune.h"
#include "io/parse_num.h"
#include "io/run_state.h"
#include "mcp/internal.h"
#include "platform/activity.h"
#include "project/project.h"
#include "project/recorder.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const k_states[] = {"queued", "running", "paused",
                                       "done",   "failed",  "cancelled"};

const char *mcp_job_state_name(int state) {
    return state >= 0 && state <= MCP_JOB_CANCELLED ? k_states[state] : "unknown";
}

static int active(const McpJob *j) {
    return j->state == MCP_JOB_QUEUED || j->state == MCP_JOB_RUNNING;
}

/* backend, fallback_adapter, gpu_validation and gpu_api arguments into solver options */
static int options_arg(const cJSON *args, HemBackend def, HemSolverOptions *opt, McpResult *r);

static int backend_arg(const cJSON *args, HemBackend def, HemBackend *out, McpResult *r) {
    const char *b = mcp_arg_str(args, "backend");
    if (!b) {
        *out = def;
    } else if (strcmp(b, "auto") == 0) {
        *out = HEM_BACKEND_AUTO;
    } else if (strcmp(b, "gpu") == 0) {
        *out = HEM_BACKEND_GPU;
    } else if (strcmp(b, "cpu") == 0) {
        *out = HEM_BACKEND_CPU;
    } else {
        return mcp_fail(r, "backend must be auto, gpu or cpu");
    }
    return 0;
}

static int options_arg(const cJSON *args, HemBackend def, HemSolverOptions *opt, McpResult *r) {
    hem_solver_options_init(opt);
    if (backend_arg(args, def, &opt->backend, r) != 0) {
        return -1;
    }
    opt->force_fallback_adapter = mcp_arg_bool(args, "fallback_adapter", 0);
    opt->gpu_validation = mcp_arg_bool(args, "gpu_validation", 0);
    const cJSON *tl = cJSON_GetObjectItemCaseSensitive(args, "gpu_tiling");
    if (tl) {
        if (!cJSON_IsBool(tl)) {
            return mcp_fail(r, "gpu_tiling must be true or false");
        }
        opt->gpu_tiling = cJSON_IsTrue(tl) ? 1 : 2;
    }
    /* gpus: a count, "all" or "same:N" (N devices on one GPU, for testing) */
    const cJSON *gp = cJSON_GetObjectItemCaseSensitive(args, "gpus");
    int same = 0;
    if (gp) {
        if (cJSON_IsNumber(gp) && gp->valuedouble >= 1.0 && gp->valuedouble <= 16.0) {
            opt->gpu_count = (int)gp->valuedouble;
        } else if (cJSON_IsString(gp) && strcmp(gp->valuestring, "all") == 0) {
            opt->gpu_count = HEM_GPUS_ALL;
        } else if (cJSON_IsString(gp) && strncmp(gp->valuestring, "same:", 5) == 0 &&
                   hem_parse_int(gp->valuestring + 5, 2, 16, &same) == 0) {
            opt->gpu_count = -same;
        } else {
            return mcp_fail(r, "gpus must be 1 to 16, \"all\" or \"same:N\"");
        }
    }
    double halo = 0.0;
    const int hr = mcp_arg_num(args, "halo", &halo, r);
    if (hr < 0) {
        return -1;
    }
    if (hr == 1) {
        if (!(halo >= 1.0 && halo <= 64.0)) {
            return mcp_fail(r, "halo must be 1 to 64");
        }
        opt->gpu_halo = (int)halo;
    }
    const char *api = mcp_arg_str(args, "gpu_api");
    static const char *const apis[] = {"any", "vulkan", "metal", "dx12", "gl"};
    if (api) {
        opt->gpu_api = -1;
        for (int i = 0; i < 5; ++i) {
            if (strcmp(api, apis[i]) == 0) {
                opt->gpu_api = i;
            }
        }
        if (opt->gpu_api < 0) {
            return mcp_fail(r, "gpu_api must be any, vulkan, metal, dx12 or gl");
        }
    }
    return 0;
}

/* dft_decimation: "auto" or 1..HEM_MAX_DFT_DECIMATION, for this run (the scene's
 * time.dft_decimation otherwise) */
static int dft_decimation_arg(const cJSON *args, HemScene *scene, McpResult *r) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(args, "dft_decimation");
    if (!v) {
        return 0;
    }
    if (cJSON_IsString(v) && strcmp(v->valuestring, "auto") == 0) {
        scene->dft_decimation = 0;
    } else if (cJSON_IsNumber(v) && v->valuedouble >= 1.0 &&
               v->valuedouble <= HEM_MAX_DFT_DECIMATION &&
               v->valuedouble == floor(v->valuedouble)) {
        scene->dft_decimation = (int)v->valuedouble;
    } else {
        return mcp_fail(r, "dft_decimation must be \"auto\" or a whole number from 1 to %d",
                        HEM_MAX_DFT_DECIMATION);
    }
    return 0;
}

int mcp_solver_options(const cJSON *args, HemBackend def, HemSolverOptions *opt, McpResult *r) {
    return options_arg(args, def, opt, r);
}

/* ------------------------------------------------------------------ job registry */

static McpJob *find_job(McpServer *srv, int id);

cJSON *mcp_job_resource(McpServer *srv, int id) {
    if (id <= 0) {
        return NULL;
    }
    hem_mutex_lock(&srv->lock);
    const McpJob *job = find_job(srv, id);
    cJSON *o = NULL;
    if (job && job->id == id) {
        o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "job", job->id);
        cJSON_AddStringToObject(o, "scene", job->scene_id);
        cJSON_AddStringToObject(o, "state", mcp_job_state_name(job->state));
        cJSON_AddNumberToObject(o, "done", (double)job->done);
        cJSON_AddNumberToObject(o, "total", (double)job->total);
    }
    hem_mutex_unlock(&srv->lock);
    return o;
}

static McpJob *find_job(McpServer *srv, int id) {
    McpJob *best = NULL;
    for (int i = 0; i < srv->n_jobs; ++i) {
        if (id > 0 ? srv->jobs[i]->id == id : 1) {
            best = srv->jobs[i];
        }
    }
    return best;
}

/* Lock order: srv->lock may be taken while holding job->lock (progress callbacks, finish),
 * so job->lock is never taken while holding srv->lock. The status fields (state, done, total,
 * stop_at, cancel, worker, t_start, t_end, error) are written holding job->lock and then
 * srv->lock, so a reader holding either lock (describe under job->lock, wait_job and job_list
 * under srv->lock) sees consistent values. A call keeps every job it touches
 * alive with a hold (job->users, under srv->lock) until the call ends; job_close removes the
 * job from the list, waits until it is the last holder and only then frees it. */

/* Record that call `c` holds `job` (srv->lock held). -1 when the call holds too many. */
static int hold_locked(McpCall *c, McpJob *job) {
    for (int i = 0; i < c->n_held; ++i) {
        if (c->held[i] == job) {
            return 0;
        }
    }
    if (c->n_held >= (int)(sizeof c->held / sizeof c->held[0])) {
        return -1;
    }
    c->held[c->n_held++] = job;
    job->users++;
    return 0;
}

int mcp_run_slot_take(McpCall *c, McpResult *r) {
    McpServer *srv = c->srv;
    hem_mutex_lock(&srv->lock);
    while (srv->running >= srv->max_jobs && !c->cancelled && !srv->closing) {
        hem_cond_wait(&srv->cond, &srv->lock, 500);
    }
    if (c->cancelled || srv->closing) {
        hem_mutex_unlock(&srv->lock);
        return mcp_fail(r, "cancelled");
    }
    srv->running++;
    hem_mutex_unlock(&srv->lock);
    return 0;
}

void mcp_run_slot_give(McpServer *srv) {
    hem_mutex_lock(&srv->lock);
    srv->running--;
    hem_cond_broadcast(&srv->cond);
    hem_mutex_unlock(&srv->lock);
}

void mcp_job_drop_all(McpCall *c) {
    if (c->n_held == 0) {
        return;
    }
    McpServer *srv = c->srv;
    hem_mutex_lock(&srv->lock);
    for (int i = 0; i < c->n_held; ++i) {
        c->held[i]->users--;
    }
    c->n_held = 0;
    hem_cond_broadcast(&srv->cond);
    hem_mutex_unlock(&srv->lock);
}

McpJob *mcp_job_acquire(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    double id = 0.0;
    if (mcp_arg_num(args, "job", &id, r) < 0) {
        return NULL;
    }
    if (!(id >= -1.0 && id <= 2e9)) {
        mcp_fail(r, "job must be a job number");
        return NULL;
    }
    hem_mutex_lock(&srv->lock);
    McpJob *job = find_job(srv, (int)id);
    if (job && hold_locked(c, job) != 0) {
        hem_mutex_unlock(&srv->lock);
        mcp_fail(r, "too many jobs in one call");
        return NULL;
    }
    hem_mutex_unlock(&srv->lock);
    if (!job) {
        if (id > 0) {
            mcp_fail(r, "no job %g (job_list shows them)", id);
        } else {
            mcp_fail(r, "no job yet: start one with run or sparams_run");
        }
        return NULL;
    }
    hem_mutex_lock(&job->lock);
    return job;
}

void mcp_job_release(McpJob *job) {
    hem_mutex_unlock(&job->lock);
}

static void job_free(McpJob *job) {
    if (job->sv) {
        hem_solver_destroy(job->sv);
    }
    if (job->sp) {
        hem_sparams_destroy(job->sp);
    }
    mcp_particles_hist_free(job->ph);
    hem_recorder_free(job->rec);
    hem_scene_free(&job->scene);
    hem_mutex_destroy(&job->lock);
    free(job);
}

void mcp_jobs_free(McpServer *srv) {
    for (int i = 0; i < srv->n_jobs; ++i) {
        job_free(srv->jobs[i]);
    }
    free(srv->jobs);
    srv->jobs = NULL;
    srv->n_jobs = 0;
}

/* ------------------------------------------------------------------ worker */

static int sweep_progress(long done, long total, void *user) {
    McpJob *job = (McpJob *)user;
    hem_mutex_lock(&job->lock);
    hem_mutex_lock(&job->srv->lock);
    job->done = done;
    job->total = total;
    const int cancel = job->cancel;
    hem_cond_broadcast(&job->srv->cond);
    hem_mutex_unlock(&job->srv->lock);
    hem_mutex_unlock(&job->lock);
    return cancel;
}

static void finish(McpJob *job, int state) {
    McpServer *srv = job->srv;
    /* copied first: once `worker` is cleared, job_close may free the job */
    const int id = job->id;
    char error[sizeof job->error];
    hem_mutex_lock(&job->lock);
    memcpy(error, job->error, sizeof error);
    error[sizeof error - 1] = '\0';
    hem_mutex_lock(&srv->lock);
    job->state = state;
    job->t_end = hem_clock_seconds();
    char uri[64];
    snprintf(uri, sizeof uri, "hem://job/%d", id);
    if (mcp_subscribed_locked(srv, uri)) {
        /* tell subscribers while this thread still counts (the server cannot go away) */
        hem_mutex_unlock(&srv->lock);
        mcp_send_updated(srv, uri);
        hem_mutex_lock(&srv->lock);
    }
    srv->running--;
    job->worker = 0;
    srv->threads--;
    hem_cond_broadcast(&srv->cond);
    hem_mutex_unlock(&srv->lock);
    hem_mutex_unlock(&job->lock);
    hem_log(state == MCP_JOB_FAILED ? HEM_LOG_WARN : HEM_LOG_INFO, "job %d %s%s%s", id,
            mcp_job_state_name(state), error[0] ? ": " : "", error);
}

static void job_run(void *arg) {
    McpJob *job = (McpJob *)arg;
    McpServer *srv = job->srv;
    /* wait for a run slot under srv->lock alone, so results calls (job->lock) are not held
     * up by a queued job */
    hem_mutex_lock(&srv->lock);
    while (srv->running >= srv->max_jobs && !job->cancel && !srv->closing) {
        hem_cond_wait(&srv->cond, &srv->lock, 500);
    }
    srv->running++;
    hem_mutex_unlock(&srv->lock);
    hem_mutex_lock(&job->lock);
    hem_mutex_lock(&srv->lock);
    const int stop = job->cancel || srv->closing;
    if (!stop) {
        job->state = MCP_JOB_RUNNING;
        if (job->t_start == 0.0) {
            job->t_start = hem_clock_seconds();
        }
        hem_cond_broadcast(&srv->cond);
    }
    hem_mutex_unlock(&srv->lock);
    hem_mutex_unlock(&job->lock);
    if (stop) {
        finish(job, MCP_JOB_CANCELLED);
        return;
    }

    HemSolverOptions opt = job->opt;

    if (job->kind == MCP_JOB_SPARAMS) {
        char err[sizeof job->error] = "";
        HemSParamResult *sp =
            hem_sparams_run(&job->scene, &opt, sweep_progress, job, err, sizeof err);
        hem_mutex_lock(&job->lock);
        job->sp = sp;
        hem_mutex_lock(&srv->lock);
        memcpy(job->error, err, sizeof err);
        const int cancelled = job->cancel;
        hem_mutex_unlock(&srv->lock);
        hem_mutex_unlock(&job->lock);
        finish(job, sp ? MCP_JOB_DONE : (cancelled ? MCP_JOB_CANCELLED : MCP_JOB_FAILED));
        return;
    }

    hem_mutex_lock(&job->lock);
    if (!job->sv) {
        char err[sizeof job->error] = "";
        HemSolver *sv = hem_solver_create(&job->scene, &opt, err, sizeof err);
        hem_mutex_lock(&srv->lock);
        job->sv = sv;
        if (sv) {
            hem_solver_get_info(sv, &job->info);
            job->total = job->info.steps;
            if (job->stop_at <= 0 || job->stop_at > job->total) {
                job->stop_at = job->total;
            }
        } else {
            snprintf(job->error, sizeof job->error, "%s",
                     err[0] ? err : "solver could not be created");
        }
        hem_mutex_unlock(&srv->lock);
        if (sv) {
            mcp_particles_record(job, 1); /* totals at the start (no-op without particles) */
        }
    }
    if (job->sv && job->rec_axis >= 0 && !job->rec) {
        char err[256] = "";
        job->rec = hem_recorder_for_solver(job->sv, job->rec_axis, job->rec_pos, job->rec_frames,
                                           job->rec_e, job->rec_h, err, sizeof err);
        if (!job->rec || hem_recorder_capture(job->rec, job->sv) < 0) {
            hem_mutex_lock(&srv->lock);
            snprintf(job->error, sizeof job->error, "%s", err[0] ? err : "recording failed");
            hem_mutex_unlock(&srv->lock);
            hem_solver_destroy(job->sv);
            job->sv = NULL;
        }
    }
    const int have_solver = job->sv != NULL;
    hem_mutex_unlock(&job->lock);
    if (!have_solver) {
        finish(job, MCP_JOB_FAILED);
        return;
    }

    /* step in chunks of about 0.1 s so results can be read and the job cancelled meanwhile */
    long chunk = 8;
    int failed = 0;
    for (;;) {
        hem_mutex_lock(&job->lock);
        if (!(job->done < job->stop_at && !job->cancel && !srv->closing)) {
            hem_mutex_unlock(&job->lock);
            break;
        }
        long n = chunk < job->stop_at - job->done ? chunk : job->stop_at - job->done;
        if (job->rec) {
            /* stop at each frame's step; a worker compresses it while the run goes on */
            const long every = (long)hem_recorder_interval(job->rec);
            n = every - job->done % every < n ? every - job->done % every : n;
        }
        const double t0 = hem_clock_seconds();
        const long done = hem_solver_step(job->sv, n);
        const int rec_failed = done >= 0 && job->rec && hem_recorder_capture(job->rec, job->sv) < 0;
        hem_mutex_lock(&srv->lock);
        if (done < 0) {
            snprintf(job->error, sizeof job->error, "%s", hem_solver_error(job->sv));
            failed = 1;
        } else {
            job->done = done;
        }
        if (rec_failed) {
            snprintf(job->error, sizeof job->error, "the recording failed (out of memory)");
            failed = 1;
        }
        hem_cond_broadcast(&srv->cond);
        hem_mutex_unlock(&srv->lock);
        if (!failed) {
            mcp_particles_record(job, job->done >= job->stop_at);
        }
        hem_mutex_unlock(&job->lock);
        if (failed) {
            break;
        }
        const double dt = hem_clock_seconds() - t0;
        if (dt < 0.05 && chunk < (1L << 20)) {
            chunk *= 2;
        } else if (dt > 0.3 && chunk > 1) {
            chunk /= 2;
        }
    }
    hem_mutex_lock(&job->lock);
    const int all_done = job->done >= job->total;
    const int cancelled = job->cancel || srv->closing;
    hem_mutex_unlock(&job->lock);
    if (failed) {
        finish(job, MCP_JOB_FAILED);
    } else if (all_done) {
        finish(job, MCP_JOB_DONE);
    } else if (cancelled) {
        finish(job, MCP_JOB_CANCELLED);
    } else {
        finish(job, MCP_JOB_PAUSED);
    }
}

/* A job's worker: the run activity (no App Nap or idle sleep) is held while it goes. */
static void job_thread(void *arg) {
    hem_activity_begin();
    job_run(arg);
    hem_activity_end();
}

static int start_worker(McpJob *job, McpResult *r) {
    McpServer *srv = job->srv;
    hem_mutex_lock(&job->lock);
    hem_mutex_lock(&srv->lock);
    if (job->closing) {
        hem_mutex_unlock(&srv->lock);
        hem_mutex_unlock(&job->lock);
        return mcp_fail(r, "job %d was closed", job->id);
    }
    job->state = MCP_JOB_QUEUED;
    job->worker = 1;
    srv->threads++;
    hem_mutex_unlock(&srv->lock);
    hem_mutex_unlock(&job->lock);
    if (hem_thread_start_detached(job_thread, job) != 0) {
        hem_mutex_lock(&job->lock);
        hem_mutex_lock(&srv->lock);
        job->state = MCP_JOB_FAILED;
        job->worker = 0;
        srv->threads--;
        hem_mutex_unlock(&srv->lock);
        hem_mutex_unlock(&job->lock);
        return mcp_fail(r, "cannot start a worker thread");
    }
    return 0;
}

/* Set the cancel flag (job->lock held by the caller). */
static void set_cancel_locked(McpJob *job, int value) {
    hem_mutex_lock(&job->srv->lock);
    job->cancel = value;
    hem_cond_broadcast(&job->srv->cond);
    hem_mutex_unlock(&job->srv->lock);
}

/* ------------------------------------------------------------------ status */

static void describe(McpJob *job, cJSON *o) {
    cJSON_AddNumberToObject(o, "job", job->id);
    cJSON_AddStringToObject(o, "kind", job->kind == MCP_JOB_RUN ? "run" : "sparams");
    cJSON_AddStringToObject(o, "state", mcp_job_state_name(job->state));
    cJSON_AddStringToObject(o, "scene", job->scene_id);
    cJSON_AddStringToObject(o, "scene_name", job->scene_name);
    const long done = job->done, total = job->total;
    if (job->kind == MCP_JOB_RUN) {
        cJSON_AddNumberToObject(o, "steps_done", (double)done);
        cJSON_AddNumberToObject(o, "steps_total", (double)total);
        if (job->stop_at > 0 && job->stop_at < total) {
            cJSON_AddNumberToObject(o, "pause_at_step", (double)job->stop_at);
        }
        if (job->sv) {
            cJSON_AddNumberToObject(o, "time_s", (double)done * job->info.dt);
        }
    } else {
        cJSON_AddNumberToObject(o, "ports_done", (double)done);
        cJSON_AddNumberToObject(o, "ports_total", (double)total);
    }
    if (total > 0) {
        cJSON_AddNumberToObject(o, "progress", (double)done / (double)total);
    }
    if (job->t_start > 0.0) {
        const double end = active(job) ? hem_clock_seconds() : job->t_end;
        const double el = end - job->t_start;
        cJSON_AddNumberToObject(o, "elapsed_s", el);
        if (job->kind == MCP_JOB_RUN && job->sv && el > 0.0) {
            const double cells =
                (double)job->info.nodes[0] * job->info.nodes[1] * job->info.nodes[2];
            cJSON_AddNumberToObject(o, "mcells_per_s", cells * (double)done / el * 1e-6);
        }
    }
    if (job->error[0]) {
        cJSON_AddStringToObject(o, "error", job->error);
    }
    if (job->sv) {
        const HemSolverInfo *in = &job->info;
        cJSON *s = cJSON_AddObjectToObject(o, "solver");
        cJSON_AddStringToObject(s, "backend", in->backend == HEM_BACKEND_GPU ? "gpu" : "cpu");
        cJSON_AddStringToObject(s, "device", in->device);
        cJSON_AddItemToObject(s, "nodes", cJSON_CreateIntArray(in->nodes, 3));
        cJSON_AddNumberToObject(s, "dt_s", in->dt);
        cJSON_AddNumberToObject(s, "gpu_mb", (double)in->gpu_bytes / 1048576.0);
        cJSON_AddNumberToObject(s, "dft_decimation", in->dft_decimation);
        cJSON_AddBoolToObject(s, "gpu_tiling", in->gpu_tiling);
        cJSON_AddStringToObject(s, "precision",
                                in->field_precision == HEM_PRECISION_PREVIEW ? "preview" : "full");
        cJSON_AddNumberToObject(s, "gpus", in->gpu_count);
        cJSON_AddNumberToObject(s, "halo", in->gpu_halo);
        cJSON *res = cJSON_AddObjectToObject(o, "results");
        cJSON *pr = cJSON_AddArrayToObject(res, "probes");
        for (int i = 0; i < in->n_probes; ++i) {
            cJSON_AddItemToArray(pr, cJSON_CreateString(hem_solver_probe_name(job->sv, i)));
        }
        cJSON *mo = cJSON_AddArrayToObject(res, "monitors");
        for (int i = 0; i < in->n_monitors; ++i) {
            HemMonitorInfo mi;
            if (hem_solver_monitor_info(job->sv, i, &mi) == 0) {
                cJSON_AddItemToArray(mo, cJSON_CreateString(mi.name));
            }
        }
        if (in->far_field) {
            cJSON *ff = cJSON_AddArrayToObject(res, "far_field_hz");
            for (int i = 0; i < in->far_field_nfreq; ++i) {
                cJSON_AddItemToArray(ff, cJSON_CreateNumber(hem_solver_far_field_freq(job->sv, i)));
            }
        }
        cJSON_AddNumberToObject(res, "ports", in->n_ports);
    }
    if (job->sp) {
        cJSON *res = cJSON_AddObjectToObject(o, "results");
        cJSON_AddNumberToObject(res, "ports", hem_sparams_port_count(job->sp));
        cJSON_AddNumberToObject(res, "frequencies", hem_sparams_freq_count(job->sp));
    }
}

/* Wait while the job is queued or running; progress goes to the call. Returns 1 when the
 * call was cancelled, 0 otherwise. */
static int wait_job(McpCall *c, McpJob *job, double timeout_s) {
    McpServer *srv = c->srv;
    const double t_end = timeout_s > 0.0 ? hem_clock_seconds() + timeout_s : 0.0;
    double last = -1.0;
    hem_mutex_lock(&srv->lock);
    while (active(job) && !c->cancelled && !srv->closing) {
        if (t_end > 0.0 && hem_clock_seconds() >= t_end) {
            break;
        }
        hem_cond_wait(&srv->cond, &srv->lock, 500);
        const double now = hem_clock_seconds();
        if (now - last >= 0.5) {
            last = now;
            const long done = job->done, total = job->total;
            const int state = job->state;
            hem_mutex_unlock(&srv->lock);
            char msg[96];
            if (job->kind == MCP_JOB_RUN) {
                snprintf(msg, sizeof msg, "job %d %s: step %ld of %ld", job->id,
                         mcp_job_state_name(state), done, total);
            } else {
                snprintf(msg, sizeof msg, "job %d %s: port %ld of %ld", job->id,
                         mcp_job_state_name(state), done, total);
            }
            mcp_progress(c, (double)done, (double)total, msg);
            hem_mutex_lock(&srv->lock);
        }
    }
    const long done = job->done, total = job->total;
    const int state = job->state;
    hem_mutex_unlock(&srv->lock);
    char msg[96];
    snprintf(msg, sizeof msg, "job %d %s", job->id, mcp_job_state_name(state));
    mcp_progress(c, (double)done, (double)total, msg);
    return c->cancelled;
}

/* ------------------------------------------------------------------ tools */

static McpJob *new_job(McpCall *c, const cJSON *args, McpJobKind kind, McpResult *r) {
    McpServer *srv = c->srv;
    McpJob *job = (McpJob *)calloc(1, sizeof *job);
    if (!job) {
        mcp_fail(r, "out of memory");
        return NULL;
    }
    job->srv = srv;
    job->kind = kind;
    job->rec_axis = -1; /* no recording unless run's record asks */
    hem_mutex_init(&job->lock);
    if (mcp_scene_read(srv, mcp_arg_str(args, "scene"), &job->scene, job->scene_id, r) != 0 ||
        options_arg(args, srv->backend, &job->opt, r) != 0 ||
        dft_decimation_arg(args, &job->scene, r) != 0) {
        hem_scene_free(&job->scene);
        hem_mutex_destroy(&job->lock);
        free(job);
        return NULL;
    }
    snprintf(job->scene_name, sizeof job->scene_name, "%s", job->scene.name);
    hem_mutex_lock(&srv->lock);
    if (srv->n_jobs >= srv->limits.max_jobs) {
        hem_mutex_unlock(&srv->lock);
        job_free(job);
        mcp_fail(r, "%d jobs are kept already; close finished ones with job_close",
                 srv->limits.max_jobs);
        return NULL;
    }
    if (srv->n_jobs == srv->cap_jobs) {
        const int cap = srv->cap_jobs ? srv->cap_jobs * 2 : 8;
        McpJob **p = (McpJob **)realloc(srv->jobs, (size_t)cap * sizeof *p);
        if (!p) {
            hem_mutex_unlock(&srv->lock);
            job_free(job);
            mcp_fail(r, "out of memory");
            return NULL;
        }
        srv->jobs = p;
        srv->cap_jobs = cap;
    }
    job->id = srv->next_job++;
    srv->jobs[srv->n_jobs++] = job;
    (void)hold_locked(c, job); /* a fresh call holds nothing yet, so this cannot fail */
    hem_mutex_unlock(&srv->lock);
    return job;
}

static int finish_call(McpCall *c, McpJob *job, const cJSON *args, McpResult *r) {
    if (mcp_arg_bool(args, "wait", 1)) {
        double timeout = 0.0;
        if (mcp_arg_num(args, "timeout_s", &timeout, r) < 0) {
            return -1;
        }
        if (wait_job(c, job, timeout) && mcp_arg_bool(args, "cancel_on_abort", 1)) {
            hem_mutex_lock(&job->lock);
            set_cancel_locked(job, 1); /* the client cancelled the request: stop the run too */
            hem_mutex_unlock(&job->lock);
        }
    }
    hem_mutex_lock(&job->lock);
    describe(job, r->data);
    hem_mutex_unlock(&job->lock);
    return 0;
}

/* ------------------------------------------------------------------ projects */

int mcp_job_save_state(McpCall *c, const cJSON *args, HemState *st, char **scene_json,
                       char *backend, size_t backend_size, long *step, long *steps, McpResult *r) {
    McpJob *job = mcp_job_acquire(c, args, r);
    if (!job) {
        return -1;
    }
    const int state = job->state;
    if (job->kind != MCP_JOB_RUN || !job->sv ||
        (state != MCP_JOB_PAUSED && state != MCP_JOB_DONE && state != MCP_JOB_CANCELLED)) {
        mcp_job_release(job);
        return mcp_fail(r,
                        "job %d is %s; only a run that is paused, done or cancelled can be "
                        "saved (job_cancel or run with steps pauses one)",
                        job->id, mcp_job_state_name(state));
    }
    char err[1024] = "";
    hem_state_init(st);
    int rc = hem_solver_state_get(job->sv, st, err, sizeof err);
    if (rc == 0 && !hem_state_finite(st)) {
        rc = -1;
        snprintf(err, sizeof err, "the run is not finite (it went unstable)");
    }
    *scene_json = rc == 0 ? hem_scene_to_json(&job->scene) : NULL;
    snprintf(backend, backend_size, "%s", hem_solver_state_backend(job->sv));
    *step = hem_solver_steps_done(job->sv);
    *steps = job->total;
    mcp_job_release(job);
    if (rc != 0 || !*scene_json) {
        hem_state_free(st);
        free(*scene_json);
        *scene_json = NULL;
        return mcp_fail(r, "%s", err[0] ? err : "out of memory");
    }
    return 0;
}

int mcp_job_resume(McpCall *c, const char *scene_id, const cJSON *args, HemFile *f,
                   const cJSON *info, McpResult *r) {
    cJSON *a = cJSON_Duplicate(args, 1);
    if (!a) {
        return mcp_fail(r, "out of memory");
    }
    cJSON_DeleteItemFromObjectCaseSensitive(a, "scene");
    cJSON_AddStringToObject(a, "scene", scene_id);
    McpJob *job = new_job(c, a, MCP_JOB_RUN, r);
    cJSON_Delete(a);
    if (!job) {
        return -1;
    }
    char err[1024] = "";
    hem_mutex_lock(&job->lock);
    int rc = hem_project_check_scene(info, &job->scene, err, sizeof err);
    HemSolver *sv = NULL;
    HemState st;
    hem_state_init(&st);
    if (rc == 0) {
        sv = hem_solver_create(&job->scene, &job->opt, err, sizeof err);
        rc = sv ? 0 : -1;
    }
    if (rc == 0) {
        const int got =
            hem_project_get_em(f, info, hem_solver_state_backend(sv), &st, err, sizeof err);
        rc = got == 0 ? hem_solver_state_set(sv, &st, err, sizeof err) : -1;
    }
    hem_state_free(&st);
    hem_mutex_lock(&c->srv->lock);
    if (rc == 0) {
        job->sv = sv;
        hem_solver_get_info(sv, &job->info);
        job->total = job->info.steps;
        job->done = hem_solver_steps_done(sv);
        job->stop_at = job->done;
        job->state = job->done >= job->total ? MCP_JOB_DONE : MCP_JOB_PAUSED;
        job->t_start = hem_clock_seconds();
    } else {
        job->state = MCP_JOB_FAILED;
        snprintf(job->error, sizeof job->error, "%s", err);
    }
    hem_mutex_unlock(&c->srv->lock);
    if (rc == 0) {
        mcp_particles_record(job, 1);
        cJSON_AddNumberToObject(r->data, "job", job->id);
        describe(job, cJSON_AddObjectToObject(r->data, "run"));
    } else if (sv) {
        hem_solver_destroy(sv);
    }
    hem_mutex_unlock(&job->lock);
    return rc == 0 ? 0 : mcp_fail(r, "the run cannot resume: %s", err);
}

/* The run's record argument: {axis, position, frames, error_e, error_h}, into `job`'s rec_*
 * fields (job may be a scratch copy). */
static int record_arg(const cJSON *args, McpJob *job, McpResult *r) {
    job->rec_axis = -1;
    const cJSON *o = cJSON_GetObjectItemCaseSensitive(args, "record");
    if (!o) {
        return 0;
    }
    const char *ax = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, "axis"));
    double pos = 0.0, frames = 200.0, ee = 0.0, eh = 0.0;
    if (!cJSON_IsObject(o) || !ax || !(ax[0] >= 'x' && ax[0] <= 'z') || ax[1] ||
        mcp_arg_num(o, "position", &pos, r) < 0 || mcp_arg_num(o, "frames", &frames, r) < 0 ||
        mcp_arg_num(o, "error_e", &ee, r) < 0 || mcp_arg_num(o, "error_h", &eh, r) < 0) {
        return mcp_fail(r, "record needs axis (x, y or z) and position (m); frames, error_e "
                           "(V/m) and error_h (A/m) are optional");
    }
    if (!(frames >= 1.0 && frames < (double)HEM_PROJECT_REC_MAX_FRAMES) || !(ee >= 0.0) ||
        !(eh >= 0.0) || !isfinite(pos)) {
        return mcp_fail(r, "record: frames is 1 to %d, error bounds 0 (exact) or more",
                        HEM_PROJECT_REC_MAX_FRAMES - 1);
    }
    job->rec_axis = ax[0] - 'x';
    job->rec_pos = pos;
    job->rec_frames = (int)frames;
    job->rec_e = ee;
    job->rec_h = eh;
    return 0;
}

int mcp_job_put_recording(McpCall *c, const cJSON *args, HemFileWriter *w, int *wrote,
                          McpResult *r) {
    *wrote = 0;
    McpJob *job = mcp_job_acquire(c, args, r);
    if (!job) {
        return -1;
    }
    char err[1024] = "";
    int rc = 0;
    if (job->rec && job->sv && hem_recorder_count(job->rec) > 0) {
        rc = hem_recorder_write_solver(job->rec, job->sv, w, err, sizeof err);
        *wrote = rc == 0;
    }
    mcp_job_release(job);
    return rc == 0 ? 0 : mcp_fail(r, "%s", err);
}

static int t_run(McpCall *c, const cJSON *args, McpResult *r) {
    double steps = 0.0;
    if (mcp_arg_num(args, "steps", &steps, r) < 0) {
        return -1;
    }
    McpJob want;
    memset(&want, 0, sizeof want);
    if (record_arg(args, &want, r) != 0) {
        return -1;
    }
    McpJob *job = new_job(c, args, MCP_JOB_RUN, r);
    if (!job) {
        return -1;
    }
    job->rec_axis = want.rec_axis;
    job->rec_pos = want.rec_pos;
    job->rec_frames = want.rec_frames;
    job->rec_e = want.rec_e;
    job->rec_h = want.rec_h;
    hem_mutex_lock(&job->lock);
    hem_mutex_lock(&c->srv->lock);
    job->total = hem_scene_step_count(&job->scene);
    job->stop_at = steps > 0.0 ? (long)(steps > HEM_MAX_STEPS ? HEM_MAX_STEPS : steps) : 0;
    hem_mutex_unlock(&c->srv->lock);
    hem_mutex_unlock(&job->lock);
    if (start_worker(job, r) != 0) {
        return -1;
    }
    return finish_call(c, job, args, r);
}

static int t_sparams_run(McpCall *c, const cJSON *args, McpResult *r) {
    McpJob *job = new_job(c, args, MCP_JOB_SPARAMS, r);
    if (!job) {
        return -1;
    }
    if (job->scene.n_ports == 0 || job->scene.sparams.nfreq <= 0) {
        hem_mutex_lock(&job->lock);
        hem_mutex_lock(&c->srv->lock);
        job->state = MCP_JOB_FAILED;
        snprintf(job->error, sizeof job->error, "the scene needs ports and an sparams sweep");
        hem_mutex_unlock(&c->srv->lock);
        hem_mutex_unlock(&job->lock);
        return mcp_fail(r,
                        "job %d: the scene needs at least one port and an sparams sweep "
                        "(scene_patch {sparams: {start, stop, points}})",
                        job->id);
    }
    hem_mutex_lock(&job->lock);
    hem_mutex_lock(&c->srv->lock);
    job->total = job->scene.n_ports;
    hem_mutex_unlock(&c->srv->lock);
    hem_mutex_unlock(&job->lock);
    if (start_worker(job, r) != 0) {
        return -1;
    }
    return finish_call(c, job, args, r);
}

static int t_job_continue(McpCall *c, const cJSON *args, McpResult *r) {
    double steps = 0.0;
    if (mcp_arg_num(args, "steps", &steps, r) < 0) {
        return -1;
    }
    McpJob *job = mcp_job_acquire(c, args, r);
    if (!job) {
        return -1;
    }
    const int ok = job->kind == MCP_JOB_RUN && job->sv &&
                   (job->state == MCP_JOB_PAUSED || job->state == MCP_JOB_CANCELLED);
    if (!ok) {
        const int state = job->state;
        mcp_job_release(job);
        return mcp_fail(r, "job %d is %s; only a paused or cancelled run can continue", job->id,
                        mcp_job_state_name(state));
    }
    hem_mutex_lock(&c->srv->lock);
    job->stop_at = steps > 0.0 ? job->done + (long)(steps > HEM_MAX_STEPS ? HEM_MAX_STEPS : steps)
                               : job->total;
    if (job->stop_at > job->total) {
        job->stop_at = job->total;
    }
    job->cancel = 0;
    job->error[0] = '\0';
    hem_mutex_unlock(&c->srv->lock);
    mcp_job_release(job);
    if (start_worker(job, r) != 0) {
        return -1;
    }
    return finish_call(c, job, args, r);
}

static int t_job_status(McpCall *c, const cJSON *args, McpResult *r) {
    McpJob *job = mcp_job_acquire(c, args, r);
    if (!job) {
        return -1;
    }
    describe(job, r->data);
    mcp_job_release(job);
    return 0;
}

static int t_job_list(McpCall *c, const cJSON *args, McpResult *r) {
    (void)args;
    McpServer *srv = c->srv;
    cJSON *arr = cJSON_AddArrayToObject(r->data, "jobs");
    hem_mutex_lock(&srv->lock);
    for (int i = 0; i < srv->n_jobs; ++i) {
        McpJob *j = srv->jobs[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "job", j->id);
        cJSON_AddStringToObject(o, "kind", j->kind == MCP_JOB_RUN ? "run" : "sparams");
        cJSON_AddStringToObject(o, "state", mcp_job_state_name(j->state));
        cJSON_AddStringToObject(o, "scene", j->scene_id);
        cJSON_AddNumberToObject(o, "done", (double)j->done);
        cJSON_AddNumberToObject(o, "total", (double)j->total);
        cJSON_AddItemToArray(arr, o);
    }
    cJSON_AddNumberToObject(r->data, "max_parallel_jobs", srv->max_jobs);
    hem_mutex_unlock(&srv->lock);
    return 0;
}

static int t_job_wait(McpCall *c, const cJSON *args, McpResult *r) {
    McpJob *job = mcp_job_acquire(c, args, r);
    if (!job) {
        return -1;
    }
    mcp_job_release(job);
    double timeout = 0.0;
    if (mcp_arg_num(args, "timeout_s", &timeout, r) < 0) {
        return -1;
    }
    wait_job(c, job, timeout);
    hem_mutex_lock(&job->lock);
    describe(job, r->data);
    hem_mutex_unlock(&job->lock);
    return 0;
}

static int t_job_cancel(McpCall *c, const cJSON *args, McpResult *r) {
    McpJob *job = mcp_job_acquire(c, args, r);
    if (!job) {
        return -1;
    }
    set_cancel_locked(job, 1);
    mcp_job_release(job);
    McpServer *srv = c->srv;
    hem_mutex_lock(&srv->lock);
    hem_cond_broadcast(&srv->cond);
    while (job->worker && !srv->closing) {
        hem_cond_wait(&srv->cond, &srv->lock, 200);
    }
    hem_mutex_unlock(&srv->lock);
    hem_mutex_lock(&job->lock);
    describe(job, r->data);
    hem_mutex_unlock(&job->lock);
    return 0;
}

static int t_job_close(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    McpJob *job = mcp_job_acquire(c, args, r);
    if (!job) {
        return -1;
    }
    const int id = job->id;
    set_cancel_locked(job, 1);
    mcp_job_release(job);
    hem_mutex_lock(&srv->lock);
    if (job->closing) {
        hem_mutex_unlock(&srv->lock);
        return mcp_fail(r, "job %d is being closed already", id);
    }
    job->closing = 1; /* no new worker from here on */
    while (job->worker) {
        hem_cond_wait(&srv->cond, &srv->lock, 200);
    }
    for (int i = 0; i < srv->n_jobs; ++i) {
        if (srv->jobs[i] == job) {
            memmove(&srv->jobs[i], &srv->jobs[i + 1], (size_t)(srv->n_jobs - i - 1) * sizeof job);
            srv->n_jobs--;
            break;
        }
    }
    /* other calls that looked the job up keep it until they end: wait for them, then let
     * go of this call's own hold and free it */
    while (job->users > 1) {
        hem_cond_wait(&srv->cond, &srv->lock, 200);
    }
    for (int i = 0; i < c->n_held; ++i) {
        if (c->held[i] == job) {
            c->held[i] = c->held[--c->n_held];
            break;
        }
    }
    job->users = 0;
    hem_mutex_unlock(&srv->lock);
    job_free(job);
    cJSON_AddNumberToObject(r->data, "closed", id);
    return 0;
}

static int t_device_info(McpCall *c, const cJSON *args, McpResult *r) {
    HemSolverOptions opt;
    if (options_arg(args, c->srv->backend, &opt, r) != 0) {
        return -1;
    }
    HemDeviceInfo info;
    char err[512];
    cJSON_AddStringToObject(r->data, "hem_version", hem_version_string());
    if (hem_device_query(&opt, &info, err, sizeof err) != 0) {
        cJSON_AddStringToObject(r->data, "gpu", "none");
        cJSON_AddStringToObject(r->data, "error", err);
        cJSON_AddStringToObject(r->data, "note", "runs fall back to the CPU reference solver");
        return 0;
    }
    cJSON *g = cJSON_AddObjectToObject(r->data, "gpu");
    cJSON_AddStringToObject(g, "name", info.name);
    cJSON_AddStringToObject(g, "vendor", info.vendor);
    cJSON_AddStringToObject(g, "driver", info.driver);
    cJSON_AddStringToObject(g, "backend", info.backend);
    cJSON_AddStringToObject(g, "type", info.adapter_type);
    cJSON_AddNumberToObject(g, "max_buffer_mb", (double)info.max_buffer_bytes / 1048576.0);
    cJSON_AddNumberToObject(g, "max_storage_binding_mb",
                            (double)info.max_storage_binding_bytes / 1048576.0);
    /* each field component is one buffer of 4 bytes per node */
    cJSON_AddNumberToObject(g, "max_nodes", (double)(info.max_buffer_bytes / 12u));
    return 0;
}

static int t_selftest(McpCall *c, const cJSON *args, McpResult *r) {
    HemSolverOptions opt;
    if (options_arg(args, c->srv->backend, &opt, r) != 0) {
        return -1;
    }
    char err[512];
    if (hem_device_selftest(&opt, err, sizeof err) != 0) {
        return mcp_fail(r, "GPU self-test failed: %s", err);
    }
    cJSON_AddBoolToObject(r->data, "passed", 1);
    return 0;
}

/* gpu_tune: the workgroup shape tuning of this GPU (fdtd/fdtd_tune.h). */
static int t_gpu_tune(McpCall *c, const cJSON *args, McpResult *r) {
    (void)c;
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(args, "action");
    HemTuneAction action = HEM_TUNE_SHOW;
    if (a) {
        if (!cJSON_IsString(a)) {
            return mcp_fail(r, "action must be show, run or forget");
        }
        if (strcmp(a->valuestring, "run") == 0) {
            action = HEM_TUNE_RUN;
        } else if (strcmp(a->valuestring, "forget") == 0) {
            action = HEM_TUNE_FORGET;
        } else if (strcmp(a->valuestring, "show") != 0) {
            return mcp_fail(r, "action must be show, run or forget");
        }
    }
    HemTuneStatus st;
    HemFdtdTune *t = (HemFdtdTune *)calloc(1, sizeof *t);
    char err[256] = "";
    if (!t) {
        return mcp_fail(r, "out of memory");
    }
    if (hem_fdtd_tune_command(NULL, action, &st, t, err, sizeof err) != 0) {
        free(t);
        return mcp_fail(r, "GPU tuning failed: %s", err);
    }
    cJSON_AddStringToObject(r->data, "adapter", st.adapter);
    cJSON_AddStringToObject(r->data, "backend", st.backend);
    cJSON_AddStringToObject(r->data, "key", st.key);
    cJSON_AddBoolToObject(r->data, "hardware", st.hardware);
    cJSON_AddBoolToObject(r->data, "cached", st.cached);
    static const char *const modes[] = {"off", "auto", "force"};
    cJSON_AddStringToObject(r->data, "mode", modes[st.mode < 0 || st.mode > 2 ? 1 : st.mode]);
    const int wg[3] = {(int)st.wg[0], (int)st.wg[1], (int)st.wg[2]};
    cJSON_AddItemToObject(r->data, "field_workgroup", cJSON_CreateIntArray(wg, 3));
    cJSON_AddStringToObject(r->data, "from", st.from);
    if (action == HEM_TUNE_RUN) {
        cJSON_AddNumberToObject(r->data, "speedup", t->speedup);
        cJSON_AddNumberToObject(r->data, "seconds", t->seconds);
        cJSON_AddNumberToObject(r->data, "tuning_nodes", (double)t->nodes);
        cJSON *list = cJSON_AddArrayToObject(r->data, "candidates");
        for (int i = 0; i < t->n; ++i) {
            cJSON *e = cJSON_CreateObject();
            const int w[3] = {(int)t->cand[i].wg[0], (int)t->cand[i].wg[1], (int)t->cand[i].wg[2]};
            cJSON_AddItemToObject(e, "workgroup", cJSON_CreateIntArray(w, 3));
            cJSON_AddNumberToObject(e, "steps_per_s", t->cand[i].steps_per_s);
            cJSON_AddItemToArray(list, e);
        }
    }
    free(t);
    return 0;
}

/* ------------------------------------------------------------------ table */

#define GPU_PROPS                                                                                  \
    "'backend':{'type':'string','enum':['auto','gpu','cpu'],'description':'auto: GPU, else the "   \
    "CPU reference solver'},"                                                                      \
    "'fallback_adapter':{'type':'boolean','description':'Prefer a software GPU adapter'},"         \
    "'gpu_validation':{'type':'boolean','description':'Enable GPU validation layers (slow)'},"     \
    "'gpu_api':{'type':'string','enum':['any','vulkan','metal','dx12','gl']},"                     \
    "'gpu_tiling':{'type':'boolean','description':'GPU field updates through workgroup memory "    \
    "(same results; default: HEM_GPU_TILING, off)'},"                                              \
    "'gpus':{'type':['integer','string'],'description':'Cut the grid into slabs over several "     \
    "GPUs: a count, all, or same:N (N devices on one GPU, for testing). Same results; "            \
    "particles need one GPU. Default: HEM_GPUS, one GPU'},"                                        \
    "'halo':{'type':'integer','description':'Ghost layers between slabs, swapped every halo "      \
    "steps (default: chosen from the exchange latency)'}"

#define DFT_PROP                                                                                   \
    "'dft_decimation':{'type':['string','integer'],'description':'DFT monitors accumulate "        \
    "every N steps for this run: auto (from the spectrum of the sources) or 1 to 1024 (1: "        \
    "every step). Default: the scene time.dft_decimation (auto unless set)'}"

#define DFT_PROP                                                                                   \
    "'dft_decimation':{'type':['string','integer'],'description':'DFT monitors accumulate "        \
    "every N steps for this run: auto (from the spectrum of the sources) or 1 to 1024 (1: "        \
    "every step). Default: the scene time.dft_decimation (auto unless set)'}"

#define JOB_PROP "'job':{'type':'integer','description':'Job id (default: the most recent job)'}"
#define WAIT_PROPS                                                                                 \
    "'wait':{'type':'boolean','description':'Wait until the job stops (default true); progress "   \
    "is reported while waiting'},"                                                                 \
    "'timeout_s':{'type':'number','description':'Stop waiting after this many seconds (the job "   \
    "keeps running)'}"

const McpTool mcp_tools_run[] = {
    {"run", "Run simulation",
     "Run a scene on the GPU (or the CPU reference solver) as a job. With steps, the run pauses "
     "at that step and can be continued with job_continue; results can be read at any time, "
     "also while it runs. Cancelling the request cancels the run. Returns the job with the "
     "names of its probes, monitors and far-field frequencies.",
     "{'type':'object','properties':{'scene':{'type':'string'},"
     "'steps':{'type':'integer','description':'Pause after this step (default: run to the "
     "end)'},'record':{'type':'object','description':'Record a field plane while it runs, "
     "compressed on a worker thread; project_save with this job keeps it for replay',"
     "'properties':{'axis':{'type':'string','enum':['x','y','z']},'position':{'type':'number',"
     "'description':'m'},'frames':{'type':'integer','description':'default 200'},"
     "'error_e':{'type':'number','description':'V/m (default 0: exact)'},'error_h':{'type':"
     "'number','description':'A/m (default 0: exact)'}},'required':['axis','position']}," DFT_PROP
     "," GPU_PROPS "," WAIT_PROPS "}}",
     0, t_run},
    {"sparams_run", "Run S-parameter sweep",
     "Run one simulation per port of the scene and compute the S-matrix over the scene's "
     "sparams sweep. Read it with sparams; export with export.",
     "{'type':'object','properties':{'scene':{'type':'string'}," DFT_PROP "," GPU_PROPS
     "," WAIT_PROPS "}}",
     0, t_sparams_run},
    {"job_continue", "Continue run",
     "Continue a paused or cancelled run, by a number of steps or to the end.",
     "{'type':'object','properties':{" JOB_PROP ",'steps':{'type':'integer','description':'More "
     "steps (default: to the end)'}," WAIT_PROPS "}}",
     0, t_job_continue},
    {"job_status", "Job status", "State, progress, speed and available results of a job.",
     "{'type':'object','properties':{" JOB_PROP "}}", MCP_READ_ONLY, t_job_status},
    {"job_list", "List jobs", "All jobs of this session with their state.",
     "{'type':'object','properties':{}}", MCP_READ_ONLY, t_job_list},
    {"job_wait", "Wait for job",
     "Wait until a job stops (done, paused, failed or cancelled), with progress.",
     "{'type':'object','properties':{" JOB_PROP ",'timeout_s':{'type':'number'}}}", MCP_READ_ONLY,
     t_job_wait},
    {"job_cancel", "Cancel job",
     "Stop a queued or running job. A cancelled run keeps the results so far and can continue.",
     "{'type':'object','properties':{" JOB_PROP "}}", 0, t_job_cancel},
    {"job_close", "Close job",
     "Free a job and its GPU memory (cancels it first). Its results can no longer be read.",
     "{'type':'object','properties':{" JOB_PROP "}}", MCP_DESTRUCTIVE, t_job_close},
    {"device_info", "GPU device",
     "The GPU a run would use, its limits and the largest grid it can hold.",
     "{'type':'object','properties':{" GPU_PROPS "}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_device_info},
    {"gpu_tune", "GPU tuning",
     "Workgroup shape of the FDTD field updates on this GPU. HEM times the candidate shapes "
     "once per GPU and driver (on the first run) and caches the fastest in the settings "
     "folder; every shape gives bit-identical results. show: the shape runs use; run: time "
     "the shapes again now (a few seconds) and report each one's speed; forget: drop this "
     "GPU's entry so the next run tunes again.",
     "{'type':'object','properties':{'action':{'type':'string','enum':['show','run','forget'],"
     "'description':'Default show'}}}",
     0, t_gpu_tune},
    {"selftest", "GPU self-test", "Run a small compute test on the GPU and check the result.",
     "{'type':'object','properties':{" GPU_PROPS "}}", MCP_READ_ONLY | MCP_IDEMPOTENT, t_selftest},
};
const int mcp_tools_run_count = (int)(sizeof mcp_tools_run / sizeof mcp_tools_run[0]);
