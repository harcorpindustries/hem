/*
 * A run's recording made while it runs (recorder.h): frames go into a small queue and a worker
 * thread compresses them, so the run waits only when the worker falls four frames behind.
 */
#include "project/recorder.h"

#include "platform/thread.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QUEUE 4

typedef struct Pending {
    int index;
    float *eh; /* 6 planes */
} Pending;

struct HemRecorder {
    HemRecordingInfo info; /* steps[] holds max_frames entries */
    int max_frames;
    uint64_t max_bytes;
    size_t plane;
    HemFileBlob *blob_e, *blob_h; /* [max_frames] */
    Pending q[QUEUE];
    int qn;
    int encoded;
    uint64_t bytes;
    int stop, failed;
    char why[256];
    HemMutex lock;
    HemCond cond;
    HemThread th;
    int running;
};

void hem_recording_budget(uint32_t w, uint32_t h, int frames, HemRecordingBudget *out) {
    const uint64_t raw = 24ull * w * h * (uint64_t)(frames > 0 ? frames : 0);
    out->raw = raw;
    /* typical of shuffled, compressed fields: about half exactly, a fifth within a bound */
    out->lossless = raw / 2;
    out->bounded = raw / 5;
}

static void worker(void *arg) {
    HemRecorder *r = (HemRecorder *)arg;
    hem_mutex_lock(&r->lock);
    for (;;) {
        while (r->qn == 0 && !r->stop) {
            (void)hem_cond_wait(&r->cond, &r->lock, 200);
        }
        if (r->qn == 0 && r->stop) {
            break;
        }
        const Pending p = r->q[0];
        memmove(r->q, r->q + 1, (size_t)(r->qn - 1) * sizeof r->q[0]);
        --r->qn;
        hem_cond_broadcast(&r->cond); /* room in the queue */
        hem_mutex_unlock(&r->lock);
        /* the compression runs without the lock: the run goes on meanwhile */
        char name[64], why[256] = "";
        HemFileBlob be, bh;
        memset(&be, 0, sizeof be);
        memset(&bh, 0, sizeof bh);
        snprintf(name, sizeof name, "recording/e/%06d", p.index);
        const HemFileSpec se = {name,
                                HEM_FILE_F32,
                                r->info.bound_e > 0.0 ? HEM_FILE_FILTER_QUANT
                                                      : HEM_FILE_FILTER_SHUFFLE4,
                                HEM_FILE_CODEC_ZSTD,
                                0,
                                NULL,
                                r->info.bound_e};
        int rc = hem_file_encode(&se, p.eh, 3 * r->plane * sizeof(float), 3, &be, why, sizeof why);
        snprintf(name, sizeof name, "recording/h/%06d", p.index);
        const HemFileSpec sh = {name,
                                HEM_FILE_F32,
                                r->info.bound_h > 0.0 ? HEM_FILE_FILTER_QUANT
                                                      : HEM_FILE_FILTER_SHUFFLE4,
                                HEM_FILE_CODEC_ZSTD,
                                0,
                                NULL,
                                r->info.bound_h};
        if (rc == 0) {
            rc = hem_file_encode(&sh, p.eh + 3 * r->plane, 3 * r->plane * sizeof(float), 3, &bh,
                                 why, sizeof why);
        }
        free(p.eh);
        hem_mutex_lock(&r->lock);
        if (rc == 0) {
            r->blob_e[p.index] = be;
            r->blob_h[p.index] = bh;
            r->bytes += be.stored + bh.stored;
            ++r->encoded;
        } else {
            hem_file_blob_free(&be);
            hem_file_blob_free(&bh);
            r->failed = 1;
            snprintf(r->why, sizeof r->why, "%s", why);
        }
        hem_cond_broadcast(&r->cond);
    }
    hem_mutex_unlock(&r->lock);
}

HemRecorder *hem_recorder_create(int axis, int index, uint32_t w, uint32_t h, uint32_t interval,
                                 double dt, double bound_e, double bound_h, int max_frames,
                                 uint64_t max_bytes) {
    if (axis < 0 || axis > 2 || w == 0 || h == 0 || max_frames < 1 ||
        max_frames > HEM_PROJECT_REC_MAX_FRAMES || (uint64_t)w * h > HEM_PROJECT_REC_MAX_PLANE) {
        return NULL;
    }
    HemRecorder *r = (HemRecorder *)calloc(1, sizeof *r);
    if (!r) {
        return NULL;
    }
    r->info.axis = axis;
    r->info.index = index;
    r->info.width = w;
    r->info.height = h;
    r->info.interval = interval > 0 ? interval : 1;
    r->info.dt = dt;
    r->info.bound_e = bound_e > 0.0 ? bound_e : 0.0;
    r->info.bound_h = bound_h > 0.0 ? bound_h : 0.0;
    r->info.steps = (uint32_t *)calloc((size_t)max_frames, sizeof(uint32_t));
    r->blob_e = (HemFileBlob *)calloc((size_t)max_frames, sizeof(HemFileBlob));
    r->blob_h = (HemFileBlob *)calloc((size_t)max_frames, sizeof(HemFileBlob));
    r->max_frames = max_frames;
    r->max_bytes = max_bytes;
    r->plane = (size_t)w * h;
    hem_mutex_init(&r->lock);
    hem_cond_init(&r->cond);
    if (!r->info.steps || !r->blob_e || !r->blob_h || hem_thread_start(&r->th, worker, r) != 0) {
        hem_cond_destroy(&r->cond);
        hem_mutex_destroy(&r->lock);
        free(r->info.steps);
        free(r->blob_e);
        free(r->blob_h);
        free(r);
        return NULL;
    }
    r->running = 1;
    return r;
}

static void stop_worker(HemRecorder *r) {
    if (!r->running) {
        return;
    }
    hem_mutex_lock(&r->lock);
    r->stop = 1;
    hem_cond_broadcast(&r->cond);
    hem_mutex_unlock(&r->lock);
    hem_thread_join(r->th);
    r->running = 0;
}

void hem_recorder_free(HemRecorder *r) {
    if (!r) {
        return;
    }
    stop_worker(r);
    for (int i = 0; i < r->max_frames; ++i) {
        hem_file_blob_free(&r->blob_e[i]);
        hem_file_blob_free(&r->blob_h[i]);
    }
    for (int i = 0; i < r->qn; ++i) {
        free(r->q[i].eh);
    }
    free(r->blob_e);
    free(r->blob_h);
    free(r->info.steps);
    hem_cond_destroy(&r->cond);
    hem_mutex_destroy(&r->lock);
    free(r);
}

int hem_recorder_push(HemRecorder *r, uint32_t step, const float *e, const float *h) {
    hem_mutex_lock(&r->lock);
    const int full = r->info.count >= r->max_frames || r->bytes >= r->max_bytes;
    const int failed = r->failed;
    const int bad = failed || (r->info.count > 0 && step <= r->info.steps[r->info.count - 1]);
    hem_mutex_unlock(&r->lock);
    if (full && !failed) {
        return 1; /* the plan is done: later frames are not wanted, in order or not */
    }
    if (bad) {
        return -1;
    }
    float *eh = (float *)malloc(6 * r->plane * sizeof(float));
    if (!eh) {
        return -1;
    }
    memcpy(eh, e, 3 * r->plane * sizeof(float));
    memcpy(eh + 3 * r->plane, h, 3 * r->plane * sizeof(float));
    hem_mutex_lock(&r->lock);
    while (r->qn == QUEUE && !r->failed) {
        (void)hem_cond_wait(&r->cond, &r->lock, 200); /* the worker is behind */
    }
    const int i = r->info.count;
    r->q[r->qn].index = i;
    r->q[r->qn].eh = eh;
    ++r->qn;
    r->info.steps[i] = step;
    r->info.count = i + 1;
    hem_cond_broadcast(&r->cond);
    hem_mutex_unlock(&r->lock);
    return 0;
}

int hem_recorder_capture(HemRecorder *r, HemSolver *sv) {
    const long done = hem_solver_steps_done(sv);
    hem_mutex_lock(&r->lock);
    const int count = r->info.count;
    const uint32_t last = count > 0 ? r->info.steps[count - 1] : 0;
    hem_mutex_unlock(&r->lock);
    if (done < 0 || (count > 0 && (uint32_t)done < last + r->info.interval)) {
        return 0;
    }
    float *e = (float *)malloc(3 * r->plane * sizeof(float));
    float *h = (float *)malloc(3 * r->plane * sizeof(float));
    int rc = e && h ? 0 : -1;
    for (int c = 0; c < 6 && rc == 0; ++c) {
        float *dst = (c < 3 ? e : h) + (size_t)(c % 3) * r->plane;
        rc = hem_solver_read_slice(sv, (HemComponent)c, r->info.axis, r->info.index, dst,
                                   r->plane) == 0
                 ? 0
                 : -1;
    }
    if (rc == 0) {
        rc = hem_recorder_push(r, (uint32_t)done, e, h);
    }
    free(e);
    free(h);
    return rc;
}

int hem_recorder_count(const HemRecorder *r) {
    return r ? r->info.count : 0;
}

uint32_t hem_recorder_interval(const HemRecorder *r) {
    return r ? r->info.interval : 1u;
}

uint64_t hem_recorder_bytes(HemRecorder *r) {
    hem_mutex_lock(&r->lock);
    const uint64_t b = r->bytes;
    hem_mutex_unlock(&r->lock);
    return b;
}

int hem_recorder_write(HemRecorder *r, HemFileWriter *w, const uint32_t *mat, const float *probes,
                       uint32_t nprobe, uint32_t probe_steps, char *err, size_t n) {
    /* every frame handed over compressed; the worker stays, so the run can go on recording */
    hem_mutex_lock(&r->lock);
    while ((r->qn > 0 || r->encoded < r->info.count) && !r->failed && r->running) {
        (void)hem_cond_wait(&r->cond, &r->lock, 200);
    }
    const int failed = r->failed;
    if (failed) {
        snprintf(err, n, "recording: %s", r->why);
    }
    hem_mutex_unlock(&r->lock);
    if (failed) {
        return -1;
    }
    if (r->info.count == 0) {
        return 0;
    }
    for (int i = 0; i < r->info.count; ++i) {
        char name[64];
        snprintf(name, sizeof name, "recording/e/%06d", i);
        if (hem_file_add_encoded(w, name, 0, NULL, &r->blob_e[i], err, n) != 0) {
            return -1;
        }
        snprintf(name, sizeof name, "recording/h/%06d", i);
        if (hem_file_add_encoded(w, name, 0, NULL, &r->blob_h[i], err, n) != 0) {
            return -1;
        }
    }
    HemRecordingInfo info = r->info;
    info.nprobe = probes ? nprobe : 0;
    info.probe_steps = probes ? probe_steps : 0;
    return hem_project_put_recording(w, &info, mat, probes, err, n);
}

HemRecorder *hem_recorder_for_solver(HemSolver *sv, int axis, double position, int frames,
                                     double bound_e, double bound_h, char *err, size_t n) {
    HemSolverInfo si;
    hem_solver_get_info(sv, &si);
    if (axis < 0 || axis > 2 || !(si.cell[axis] > 0.0) || frames < 1) {
        snprintf(err, n, "recording: give an axis (x, y or z) and at least one frame");
        return NULL;
    }
    const double k = floor((position - si.origin[axis]) / si.cell[axis] + 0.5);
    if (!(k >= 0.0 && k < (double)si.nodes[axis])) {
        snprintf(err, n, "recording: position %g m is outside the grid along %c", position,
                 'x' + axis);
        return NULL;
    }
    const int u = axis == 0 ? 1 : 0, v = axis == 2 ? 1 : 2;
    const long interval = si.steps / frames > 0 ? (si.steps + frames - 1) / frames : 1;
    HemRecorder *r = hem_recorder_create(axis, (int)k, (uint32_t)si.nodes[u], (uint32_t)si.nodes[v],
                                         (uint32_t)interval, si.dt, bound_e, bound_h, frames + 1,
                                         (uint64_t)4 << 30);
    if (!r) {
        snprintf(err, n, "recording: the plane is too large, or out of memory");
    }
    return r;
}

int hem_recorder_write_solver(HemRecorder *r, HemSolver *sv, HemFileWriter *w, char *err,
                              size_t n) {
    HemSolverInfo si;
    hem_solver_get_info(sv, &si);
    const size_t plane = (size_t)r->info.width * r->info.height;
    int *mi = (int *)malloc(plane * sizeof(int));
    uint32_t *mat = (uint32_t *)malloc(plane * sizeof(uint32_t));
    const int have_mat =
        mi && mat &&
        hem_solver_read_material_slice(sv, HEM_EX, r->info.axis, r->info.index, mi, plane) == 0;
    for (size_t i = 0; have_mat && i < plane; ++i) {
        mat[i] = mi[i] < 0 ? 0u : (uint32_t)mi[i];
    }
    const long done = hem_solver_steps_done(sv);
    float *probes = NULL;
    if (si.n_probes > 0 && done > 0) {
        float *all = (float *)malloc((size_t)si.steps * (size_t)si.n_probes * sizeof(float));
        if (all && hem_solver_read_probes(sv, all, (size_t)si.steps * (size_t)si.n_probes) == 0) {
            probes = all;
        } else {
            free(all);
        }
    }
    const int rc = hem_recorder_write(r, w, have_mat ? mat : NULL, probes, (uint32_t)si.n_probes,
                                      (uint32_t)done, err, n);
    free(probes);
    free(mi);
    free(mat);
    return rc;
}
