/*
 * HEM projects (project.h, docs/hem-format.md "Project contents").
 */
#include "project/project.h"

#include "schema/options.h"

#include <cJSON.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void say(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

static const char *const k_states[HEM_PROJECT_STATE_COUNT] = {"new", "running", "paused", "done",
                                                              "failed"};

const char *hem_project_state_name(HemProjectState s) {
    return (int)s >= 0 && (int)s < HEM_PROJECT_STATE_COUNT ? k_states[s] : "new";
}

int hem_project_state_from_name(const char *name) {
    for (int i = 0; name && i < HEM_PROJECT_STATE_COUNT; ++i) {
        if (strcmp(name, k_states[i]) == 0) {
            return i;
        }
    }
    return -1;
}

void hem_project_init(HemProject *p) {
    memset(p, 0, sizeof *p);
}

void hem_project_free(HemProject *p) {
    if (!p) {
        return;
    }
    free(p->scene);
    cJSON_Delete(p->settings);
    cJSON_Delete(p->layout);
    cJSON_Delete(p->history);
    free(p->thumbnail);
    hem_project_init(p);
}

int hem_project_is_file(const char *path) {
    if (!path) {
        return 0;
    }
    FILE *fp = fopen(path, "rb");
    if (fp) {
        unsigned char sig[8];
        const int got = fread(sig, 1, 8, fp) == 8;
        (void)fclose(fp); /* read only */
        if (got) {
            static const unsigned char k_sig[8] = {0x89u, 'H',   'E',   'M',
                                                   0x0Du, 0x0Au, 0x1Au, 0x0Au};
            return memcmp(sig, k_sig, 8) == 0;
        }
    }
    const size_t n = strlen(path), e = strlen(HEM_FILE_EXTENSION);
    if (n < e) {
        return 0;
    }
    for (size_t i = 0; i < e; ++i) {
        char c = path[n - e + i];
        c = (char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        if (c != HEM_FILE_EXTENSION[i]) {
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ settings and layout */

/* a name as the scene format allows: letters, digits, _ and -, 1 to 47 bytes */
static int name_ok(const char *s) {
    const size_t n = s ? strlen(s) : 0;
    if (n == 0 || n > 47) {
        return 0;
    }
    for (size_t i = 0; i < n; ++i) {
        const char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-')) {
            return 0;
        }
    }
    return 1;
}

int hem_project_check_settings(const cJSON *settings, char *err, size_t n) {
    const HemOptionSet *set = hem_option_set_find("project.settings");
    if (!set) {
        say(err, n, "no option set project.settings");
        return -1;
    }
    if (hem_option_check(set, settings, "settings", err, n) != 0) {
        return -1;
    }
    const cJSON *hidden = cJSON_GetObjectItemCaseSensitive(settings, "hidden_objects");
    if (hidden) {
        if (!cJSON_IsArray(hidden) || cJSON_GetArraySize(hidden) > 64) {
            say(err, n, "settings: 'hidden_objects' must be a list of at most 64 names");
            return -1;
        }
        for (const cJSON *it = hidden->child; it; it = it->next) {
            if (!cJSON_IsString(it) || !name_ok(it->valuestring)) {
                say(err, n, "settings: 'hidden_objects' holds something that is not a name");
                return -1;
            }
        }
    }
    const cJSON *flow = cJSON_GetObjectItemCaseSensitive(settings, "flow");
    const cJSON *range = flow ? cJSON_GetObjectItemCaseSensitive(flow, "range") : NULL;
    if (range && cJSON_GetArraySize(range) != 2) {
        say(err, n, "settings: flow 'range' must be [low, high]");
        return -1;
    }
    return 0;
}

int hem_project_check_layout(const cJSON *layout, char *err, size_t n) {
    const HemOptionSet *set = hem_option_set_find("project.layout");
    if (!set) {
        say(err, n, "no option set project.layout");
        return -1;
    }
    if (hem_option_check(set, layout, "layout", err, n) != 0) {
        return -1;
    }
    const cJSON *wins = cJSON_GetObjectItemCaseSensitive(layout, "windows");
    if (wins && cJSON_GetArraySize(wins) > 6) {
        say(err, n, "layout: at most 6 windows");
        return -1;
    }
    return 0;
}

int hem_project_check_history(const cJSON *history, char *err, size_t n) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(history, "version");
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(history, "position");
    const cJSON *steps = cJSON_GetObjectItemCaseSensitive(history, "steps");
    if (!cJSON_IsObject(history) || !cJSON_IsNumber(v) || v->valuedouble != 1.0) {
        say(err, n, "history: not a version 1 history");
        return -1;
    }
    if (!cJSON_IsArray(steps) || !cJSON_IsNumber(pos) || pos->valuedouble < 0.0 ||
        pos->valuedouble > (double)cJSON_GetArraySize(steps)) {
        say(err, n, "history: 'position' must be a step number within 'steps'");
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ meta */

static void put_str(cJSON *o, const char *k, const char *v) {
    if (v && v[0]) {
        cJSON_AddStringToObject(o, k, v);
    }
}

static cJSON *meta_json(const HemProjectInfo *in) {
    cJSON *m = cJSON_CreateObject();
    if (!m) {
        return NULL;
    }
    put_str(m, "title", in->title);
    cJSON_AddStringToObject(m, "state", hem_project_state_name(in->state));
    put_str(m, "error", in->error);
    if (in->steps > 0 || in->step > 0) {
        cJSON_AddNumberToObject(m, "step", (double)in->step);
        cJSON_AddNumberToObject(m, "steps", (double)in->steps);
    }
    if (in->time > 0.0 || in->end_time > 0.0) {
        cJSON_AddNumberToObject(m, "time", in->time);
        cJSON_AddNumberToObject(m, "end_time", in->end_time);
    }
    cJSON_AddBoolToObject(m, "has_run", in->has_run != 0);
    cJSON_AddBoolToObject(m, "has_recording", in->has_recording != 0);
    cJSON_AddBoolToObject(m, "autosave", in->autosave != 0);
    put_str(m, "saved_by", in->saved_by);
    put_str(m, "origin", in->origin);
    return m;
}

static void copy_str(char *dst, size_t cap, const cJSON *m, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(m, key);
    dst[0] = '\0';
    if (cJSON_IsString(v)) {
        /* cut on a character boundary: never in the middle of a UTF-8 sequence */
        size_t n = strlen(v->valuestring);
        if (n >= cap) {
            n = cap - 1;
            while (n > 0 && ((unsigned char)v->valuestring[n] & 0xC0u) == 0x80u) {
                --n;
            }
        }
        memcpy(dst, v->valuestring, n);
        dst[n] = '\0';
    }
}

static double num_or(const cJSON *m, const char *key, double lo, double hi) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(m, key);
    if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble) || v->valuedouble < lo ||
        v->valuedouble > hi) {
        return 0.0;
    }
    return v->valuedouble;
}

int hem_project_info(HemFile *f, HemProjectInfo *info, char *err, size_t n) {
    memset(info, 0, sizeof *info);
    if (!f) {
        say(err, n, "no file");
        return -1;
    }
    const cJSON *m = hem_file_meta(f);
    copy_str(info->title, sizeof info->title, m, "title");
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(m, "state");
    const int s = hem_project_state_from_name(cJSON_GetStringValue(st));
    info->state = s >= 0 ? (HemProjectState)s : HEM_PROJECT_NEW;
    copy_str(info->error, sizeof info->error, m, "error");
    info->step = (long)num_or(m, "step", 0.0, 2147483647.0);
    info->steps = (long)num_or(m, "steps", 0.0, 2147483647.0);
    info->time = num_or(m, "time", 0.0, 1e300);
    info->end_time = num_or(m, "end_time", 0.0, 1e300);
    info->has_run = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(m, "has_run"));
    info->has_recording = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(m, "has_recording"));
    info->autosave = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(m, "autosave"));
    copy_str(info->saved_by, sizeof info->saved_by, m, "saved_by");
    copy_str(info->origin, sizeof info->origin, m, "origin");
    snprintf(info->created, sizeof info->created, "%s", hem_file_created(f));
    snprintf(info->modified, sizeof info->modified, "%s", hem_file_modified(f));
    snprintf(info->writer, sizeof info->writer, "%s", hem_file_writer_name(f));
    hem_file_version(f, info->version);
    if (hem_file_find(f, HEM_PROJECT_SCENE) < 0) {
        say(err, n, "not a HEM project: the file has no scene");
        return -1;
    }
    return 0;
}

int hem_project_peek(const char *path, HemProjectInfo *info, char *err, size_t n) {
    HemFile *f = hem_file_open(path, err, n);
    if (!f) {
        memset(info, 0, sizeof *info);
        return -1;
    }
    const int rc = hem_project_info(f, info, err, n);
    hem_file_close(f);
    return rc;
}

cJSON *hem_project_info_json(const HemProjectInfo *info) {
    cJSON *o = meta_json(info);
    if (!o) {
        return NULL;
    }
    char v[32];
    snprintf(v, sizeof v, "%d.%d.%d", info->version[0], info->version[1], info->version[2]);
    cJSON_AddStringToObject(o, "format", v);
    put_str(o, "writer", info->writer);
    put_str(o, "created", info->created);
    put_str(o, "modified", info->modified);
    return o;
}

/* ------------------------------------------------------------------ saving */

static HemFileWriter *add_contents(HemFileWriter *w, const HemProject *p, char *err, size_t n) {
    if (!w) {
        return NULL;
    }
    if (!p || !p->scene) {
        say(err, n, "nothing to save: the project has no scene");
        hem_file_writer_abort(w);
        return NULL;
    }
    int rc = hem_file_add_json(w, HEM_PROJECT_SCENE, p->scene, 1, err, n);
    if (rc == 0 && !p->reference_meshes) {
        rc = hem_project_put_meshes(w, p->scene, err, n) < 0 ? -1 : 0;
    }
    if (rc == 0 && p->settings) {
        char *t = cJSON_PrintUnformatted(p->settings);
        rc = t ? hem_file_add_json(w, HEM_PROJECT_SETTINGS, t, 0, err, n) : -1;
        cJSON_free(t);
    }
    if (rc == 0 && p->layout) {
        char *t = cJSON_PrintUnformatted(p->layout);
        rc = t ? hem_file_add_json(w, HEM_PROJECT_LAYOUT, t, 0, err, n) : -1;
        cJSON_free(t);
    }
    if (rc == 0 && p->history) {
        char *t = cJSON_PrintUnformatted(p->history);
        rc = t ? hem_file_add_json(w, HEM_PROJECT_HISTORY, t, 0, err, n) : -1;
        cJSON_free(t);
    }
    if (rc == 0 && p->thumbnail && p->thumbnail_size) {
        const HemFileSpec s = {HEM_PROJECT_THUMBNAIL,
                               HEM_FILE_BYTES,
                               HEM_FILE_FILTER_NONE,
                               HEM_FILE_CODEC_NONE,
                               0,
                               NULL,
                               0.0};
        rc = hem_file_add(w, &s, p->thumbnail, p->thumbnail_size, err, n);
    }
    if (rc != 0) {
        if (err && n && !err[0]) {
            say(err, n, "out of memory");
        }
        hem_file_writer_abort(w);
        return NULL;
    }
    return w;
}

HemFileWriter *hem_project_begin(const char *path, const HemProject *p, const char *created,
                                 char *err, size_t n) {
    HemFileWriter *w = hem_file_writer_create(path, err, n);
    if (w && created) {
        hem_file_writer_created(w, created);
    }
    return add_contents(w, p, err, n);
}

HemFileWriter *hem_project_begin_memory(const HemProject *p, char *err, size_t n) {
    HemFileWriter *w = hem_file_writer_memory();
    if (!w) {
        say(err, n, "out of memory");
        return NULL;
    }
    return add_contents(w, p, err, n);
}

int hem_project_finish(HemFileWriter *w, const HemProjectInfo *info, char *err, size_t n) {
    HemProjectInfo none;
    memset(&none, 0, sizeof none);
    cJSON *meta = meta_json(info ? info : &none);
    if (!meta) {
        hem_file_writer_abort(w);
        say(err, n, "out of memory");
        return -1;
    }
    const int rc = hem_file_writer_finish(w, meta, err, n);
    cJSON_Delete(meta);
    return rc;
}

int hem_project_save(const char *path, const HemProject *p, char *err, size_t n) {
    HemFileWriter *w = hem_project_begin(path, p, NULL, err, n);
    if (!w) {
        return -1;
    }
    return hem_project_finish(w, &p->info, err, n);
}

/* ------------------------------------------------------------------ opening */

static void warn_add(char *warning, size_t wn, const char *fmt, ...) {
    if (!warning || !wn) {
        return;
    }
    const size_t at = strlen(warning);
    if (at + 3 >= wn) {
        return;
    }
    if (at) {
        memcpy(warning + at, "; ", 3);
    }
    const size_t from = strlen(warning);
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(warning + from, wn - from, fmt, ap);
    va_end(ap);
}

/* an optional JSON chunk, checked by `check`; dropped (with a warning) when it does not pass */
static cJSON *optional_json(HemFile *f, const char *name,
                            int (*check)(const cJSON *, char *, size_t), char *warning, size_t wn) {
    if (hem_file_find(f, name) < 0) {
        return NULL;
    }
    char why[256] = "";
    cJSON *j = hem_file_read_json(f, name, why, sizeof why);
    if (j && check(j, why, sizeof why) != 0) {
        cJSON_Delete(j);
        j = NULL;
    }
    if (!j) {
        warn_add(warning, wn, "%s ignored: %s", name, why);
    }
    return j;
}

int hem_project_read(HemFile *f, HemProject *out, char *warning, size_t wn, char *err, size_t n) {
    hem_project_init(out);
    if (warning && wn) {
        warning[0] = '\0';
    }
    if (hem_project_info(f, &out->info, err, n) != 0) {
        return -1;
    }
    const int si = hem_file_find(f, HEM_PROJECT_SCENE);
    const HemFileChunk *c = hem_file_chunk(f, si);
    if (!c || c->dtype != HEM_FILE_JSON) {
        say(err, n, "the project's scene is not JSON");
        return -1;
    }
    size_t len = 0;
    out->scene = (char *)hem_file_read_alloc(f, si, HEM_PROJECT_MAX_SCENE, &len, err, n);
    if (!out->scene) {
        return -1;
    }
    if (strlen(out->scene) != len) {
        say(err, n, "the project's scene holds a NUL byte");
        hem_project_free(out);
        return -1;
    }
    if (hem_project_get_meshes(f, &out->scene, err, n) < 0) {
        hem_project_free(out);
        return -1;
    }
    out->settings = optional_json(f, HEM_PROJECT_SETTINGS, hem_project_check_settings, warning, wn);
    out->layout = optional_json(f, HEM_PROJECT_LAYOUT, hem_project_check_layout, warning, wn);
    out->history = optional_json(f, HEM_PROJECT_HISTORY, hem_project_check_history, warning, wn);
    const int ti = hem_file_find(f, HEM_PROJECT_THUMBNAIL);
    if (ti >= 0) {
        char why[256] = "";
        out->thumbnail = (unsigned char *)hem_file_read_alloc(
            f, ti, HEM_PROJECT_MAX_THUMBNAIL, &out->thumbnail_size, why, sizeof why);
        if (!out->thumbnail) {
            out->thumbnail_size = 0;
            warn_add(warning, wn, "%s ignored: %s", HEM_PROJECT_THUMBNAIL, why);
        }
    }
    return 0;
}

int hem_project_load(const char *path, HemProject *out, HemFile **file, char *warning, size_t wn,
                     char *err, size_t n) {
    if (file) {
        *file = NULL;
    }
    hem_project_init(out);
    HemFile *f = hem_file_open(path, err, n);
    if (!f) {
        return -1;
    }
    if (hem_project_read(f, out, warning, wn, err, n) != 0) {
        hem_file_close(f);
        return -1;
    }
    if (file) {
        *file = f;
    } else {
        hem_file_close(f);
    }
    return 0;
}
