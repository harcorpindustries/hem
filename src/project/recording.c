/*
 * A run's recording in a project (project.h, "the recording").
 */
#include "project/project.h"

#include <cJSON.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void hem_recording_info_free(HemRecordingInfo *info) {
    if (info) {
        free(info->steps);
        memset(info, 0, sizeof *info);
    }
}

static void frame_name(char *out, size_t n, char field, int i) {
    snprintf(out, n, "recording/%c/%06d", field, i);
}

int hem_project_put_frame(HemFileWriter *w, int i, const float *e, const float *h, size_t plane,
                          double bound_e, double bound_h, char *err, size_t n) {
    char name[64];
    frame_name(name, sizeof name, 'e', i);
    if (hem_file_add_f32_bounded(w, name, e, 3 * plane, bound_e, NULL, 0, err, n) != 0) {
        return -1;
    }
    frame_name(name, sizeof name, 'h', i);
    return hem_file_add_f32_bounded(w, name, h, 3 * plane, bound_h, NULL, 0, err, n);
}

int hem_project_put_recording(HemFileWriter *w, const HemRecordingInfo *info, const uint32_t *mat,
                              const float *probes, char *err, size_t n) {
    static const char *const axes[3] = {"x", "y", "z"};
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    cJSON_AddStringToObject(o, "axis", axes[info->axis >= 0 && info->axis < 3 ? info->axis : 2]);
    cJSON_AddNumberToObject(o, "index", info->index);
    cJSON_AddNumberToObject(o, "width", info->width);
    cJSON_AddNumberToObject(o, "height", info->height);
    cJSON_AddNumberToObject(o, "interval", info->interval);
    cJSON_AddNumberToObject(o, "dt", info->dt);
    cJSON_AddNumberToObject(o, "error_bound_e", info->bound_e);
    cJSON_AddNumberToObject(o, "error_bound_h", info->bound_h);
    cJSON *steps = cJSON_AddArrayToObject(o, "steps");
    for (int i = 0; steps && i < info->count; ++i) {
        cJSON_AddItemToArray(steps, cJSON_CreateNumber(info->steps[i]));
    }
    cJSON_AddBoolToObject(o, "materials", mat != NULL);
    cJSON *pr = cJSON_AddObjectToObject(o, "probes");
    cJSON_AddNumberToObject(pr, "count", probes ? info->nprobe : 0);
    cJSON_AddNumberToObject(pr, "steps", probes ? info->probe_steps : 0);
    char *text = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    int rc = text ? hem_file_add_json(w, HEM_PROJECT_REC_INDEX, text, 0, err, n) : -1;
    cJSON_free(text);
    const size_t plane = (size_t)info->width * info->height;
    if (rc == 0 && mat) {
        const HemFileSpec s = {HEM_PROJECT_REC_MATERIALS,
                               HEM_FILE_BYTES,
                               HEM_FILE_FILTER_SHUFFLE4,
                               HEM_FILE_CODEC_ZSTD,
                               0,
                               NULL,
                               0.0};
        rc = hem_file_add(w, &s, mat, plane * sizeof(uint32_t), err, n);
    }
    if (rc == 0 && probes && info->nprobe && info->probe_steps) {
        rc = hem_file_add_f32(w, HEM_PROJECT_REC_PROBES, probes,
                              (size_t)info->nprobe * info->probe_steps, NULL, 0, err, n);
    }
    return rc;
}

static int num_in(const cJSON *o, const char *key, double lo, double hi, double *out) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!cJSON_IsNumber(v) || !(v->valuedouble >= lo && v->valuedouble <= hi)) {
        return -1;
    }
    *out = v->valuedouble;
    return 0;
}

static int whole_in(const cJSON *o, const char *key, double lo, double hi, double *out) {
    return num_in(o, key, lo, hi, out) == 0 && *out == floor(*out) ? 0 : -1;
}

int hem_project_recording(HemFile *f, HemRecordingInfo *info, char *err, size_t n) {
    memset(info, 0, sizeof *info);
    if (hem_file_find(f, HEM_PROJECT_REC_INDEX) < 0) {
        return 1;
    }
    cJSON *o = hem_file_read_json(f, HEM_PROJECT_REC_INDEX, err, n);
    if (!o) {
        return -1;
    }
    double w = 0, h = 0, idx = 0, iv = 0, dt = 0, be = 0, bh = 0, pc = 0, ps = 0;
    const char *ax = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, "axis"));
    const cJSON *steps = cJSON_GetObjectItemCaseSensitive(o, "steps");
    const cJSON *pr = cJSON_GetObjectItemCaseSensitive(o, "probes");
    const int count = cJSON_GetArraySize(steps);
    int rc = 0;
    if (!ax || strlen(ax) != 1 || ax[0] < 'x' || ax[0] > 'z' ||
        whole_in(o, "width", 1, 65536, &w) != 0 || whole_in(o, "height", 1, 65536, &h) != 0 ||
        w * h > (double)HEM_PROJECT_REC_MAX_PLANE || whole_in(o, "index", 0, 1e9, &idx) != 0 ||
        whole_in(o, "interval", 1, 1e9, &iv) != 0 || num_in(o, "dt", 0, 1e30, &dt) != 0 ||
        num_in(o, "error_bound_e", 0, 1e30, &be) != 0 ||
        num_in(o, "error_bound_h", 0, 1e30, &bh) != 0 || !cJSON_IsArray(steps) || count < 1 ||
        count > HEM_PROJECT_REC_MAX_FRAMES ||
        (pr &&
         (whole_in(pr, "count", 0, 4096, &pc) != 0 || whole_in(pr, "steps", 0, 1e9, &ps) != 0))) {
        snprintf(err, n, "the recording's index is not valid");
        rc = -1;
    }
    if (rc == 0) {
        info->steps = (uint32_t *)malloc((size_t)count * sizeof(uint32_t));
        if (!info->steps) {
            snprintf(err, n, "out of memory");
            rc = -1;
        }
    }
    int i = 0;
    for (const cJSON *it = rc == 0 ? steps->child : NULL; it; it = it->next, ++i) {
        if (!cJSON_IsNumber(it) || !(it->valuedouble >= 0.0 && it->valuedouble <= 4e9) ||
            it->valuedouble != floor(it->valuedouble) ||
            (i > 0 && (uint32_t)it->valuedouble <= info->steps[i - 1])) {
            snprintf(err, n, "the recording's steps are not increasing whole numbers");
            rc = -1;
            break;
        }
        info->steps[i] = (uint32_t)it->valuedouble;
    }
    if (rc == 0) {
        info->axis = ax[0] - 'x';
        info->index = (int)idx;
        info->width = (uint32_t)w;
        info->height = (uint32_t)h;
        info->count = count;
        info->interval = (uint32_t)iv;
        info->dt = dt;
        info->bound_e = be;
        info->bound_h = bh;
        info->nprobe = (uint32_t)pc;
        info->probe_steps = (uint32_t)ps;
        info->has_materials = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "materials"));
        /* every frame is there, binary32, of the plane's size */
        const uint64_t bytes = 3ull * info->width * info->height * sizeof(float);
        for (int k = 0; k < count && rc == 0; ++k) {
            for (int fld = 0; fld < 2 && rc == 0; ++fld) {
                char name[64];
                frame_name(name, sizeof name, fld ? 'h' : 'e', k);
                const HemFileChunk *c = hem_file_chunk(f, hem_file_find(f, name));
                if (!c || c->dtype != HEM_FILE_F32 || c->size != bytes) {
                    snprintf(err, n, "the recording's frame %d is missing or of the wrong size", k);
                    rc = -1;
                }
            }
        }
    }
    cJSON_Delete(o);
    if (rc != 0) {
        hem_recording_info_free(info);
    }
    return rc;
}

int hem_project_read_frame(HemFile *f, const HemRecordingInfo *info, int i, float *e, float *h,
                           char *err, size_t n) {
    if (i < 0 || i >= info->count) {
        snprintf(err, n, "no frame %d", i);
        return -1;
    }
    const uint64_t bytes = 3ull * info->width * info->height * sizeof(float);
    char name[64];
    frame_name(name, sizeof name, 'e', i);
    if (hem_file_read(f, hem_file_find(f, name), e, bytes, err, n) != 0) {
        return -1;
    }
    frame_name(name, sizeof name, 'h', i);
    return hem_file_read(f, hem_file_find(f, name), h, bytes, err, n);
}

int hem_project_read_rec_materials(HemFile *f, const HemRecordingInfo *info, uint32_t *mat,
                                   char *err, size_t n) {
    const int i = hem_file_find(f, HEM_PROJECT_REC_MATERIALS);
    const HemFileChunk *c = hem_file_chunk(f, i);
    const uint64_t bytes = (uint64_t)info->width * info->height * sizeof(uint32_t);
    if (!c || c->size != bytes) {
        snprintf(err, n, "the recording has no materials of the plane's size");
        return -1;
    }
    return hem_file_read(f, i, mat, bytes, err, n);
}

int hem_project_read_rec_probes(HemFile *f, const HemRecordingInfo *info, float *probes, char *err,
                                size_t n) {
    const int i = hem_file_find(f, HEM_PROJECT_REC_PROBES);
    const HemFileChunk *c = hem_file_chunk(f, i);
    const uint64_t bytes = (uint64_t)info->nprobe * info->probe_steps * sizeof(float);
    if (!c || c->dtype != HEM_FILE_F32 || c->size != bytes) {
        snprintf(err, n, "the recording has no probes of the size its index says");
        return -1;
    }
    return hem_file_read(f, i, probes, bytes, err, n);
}

void hem_recording_component(const float *e, const float *h, size_t plane, int component,
                             float *out) {
    if (component >= 0 && component < 6) {
        const float *src = (component < 3 ? e : h) + (size_t)(component % 3) * plane;
        memcpy(out, src, plane * sizeof(float));
        return;
    }
    const float *f = component == 7 ? h : e;
    for (size_t i = 0; i < plane; ++i) {
        const double x = f[i], y = f[plane + i], z = f[2 * plane + i];
        out[i] = (float)sqrt(x * x + y * y + z * z);
    }
}

int hem_recording_component_from_name(const char *name) {
    static const char *const names[8] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz", "E", "H"};
    for (int i = 0; name && i < 8; ++i) {
        if (strcmp(name, names[i]) == 0) {
            return i;
        }
    }
    return -1;
}

int hem_recording_frame_at(const HemRecordingInfo *info, uint32_t step) {
    int best = 0;
    for (int i = 0; i < info->count; ++i) {
        if (info->steps[i] <= step) {
            best = i;
        }
    }
    return best;
}
