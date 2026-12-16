/*
 * The run's state in a project (project.h, "the run's state").
 */
#include "project/project.h"

#include "hem/scene.h"
#include "hem/world.h"
#include "io/run_state.h"
#include "io/sha256.h"

#include <cJSON.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int hem_project_scene_digest(const HemScene *s, char hex[65]) {
    char *text = hem_scene_to_json(s);
    if (!text) {
        hex[0] = '\0';
        return -1;
    }
    unsigned char d[HEM_SHA256_BYTES];
    hem_sha256(text, strlen(text), d);
    free(text);
    hem_sha256_hex(d, hex);
    return 0;
}

int hem_project_put_state(HemFileWriter *w, const char *prefix, const HemState *st, char *err,
                          size_t n) {
    if (st->oom) {
        snprintf(err, n, "the run's state is incomplete (out of memory)");
        return -1;
    }
    for (int i = 0; i < st->n; ++i) {
        const HemStatePart *p = &st->part[i];
        char name[HEM_FILE_MAX_NAME + 1];
        if (snprintf(name, sizeof name, "%s%s", prefix, p->name) >= (int)sizeof name) {
            snprintf(err, n, "state part name too long");
            return -1;
        }
        const HemFileSpec spec = {name,
                                  p->f32 ? HEM_FILE_F32 : HEM_FILE_BYTES,
                                  p->f32 ? HEM_FILE_FILTER_SHUFFLE4 : HEM_FILE_FILTER_NONE,
                                  HEM_FILE_CODEC_ZSTD,
                                  1,
                                  NULL,
                                  0.0};
        if (hem_file_add(w, &spec, p->data, p->bytes, err, n) != 0) {
            return -1;
        }
    }
    return 0;
}

int hem_project_get_state(HemFile *f, const char *prefix, HemState *st, uint64_t max_bytes,
                          char *err, size_t n) {
    hem_state_init(st);
    const size_t plen = strlen(prefix);
    uint64_t total = 0;
    for (int i = 0; i < hem_file_chunk_count(f); ++i) {
        const HemFileChunk *c = hem_file_chunk(f, i);
        if (strncmp(c->name, prefix, plen) != 0 || !c->name[plen]) {
            continue;
        }
        total += c->size;
        if (total > max_bytes) {
            snprintf(err, n, "the saved run is larger than %llu bytes",
                     (unsigned long long)max_bytes);
            hem_state_free(st);
            return -1;
        }
        if (c->dtype != HEM_FILE_F32 && c->dtype != HEM_FILE_BYTES) {
            snprintf(err, n, "chunk '%s' is not run state", c->name);
            hem_state_free(st);
            return -1;
        }
        size_t size = 0;
        void *data = hem_file_read_alloc(f, i, max_bytes, &size, err, n);
        if (!data) {
            hem_state_free(st);
            return -1;
        }
        const int rc = hem_state_put(st, "", c->name + plen, c->dtype == HEM_FILE_F32, data, size);
        free(data);
        if (rc != 0) {
            snprintf(err, n, "out of memory reading the saved run");
            hem_state_free(st);
            return -1;
        }
    }
    return 0;
}

int hem_project_put_run_info(HemFileWriter *w, const cJSON *info, char *err, size_t n) {
    char *text = cJSON_PrintUnformatted(info);
    if (!text) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    const int rc = hem_file_add_json(w, HEM_PROJECT_RUN_INFO, text, 1, err, n);
    cJSON_free(text);
    return rc;
}

cJSON *hem_project_get_run_info(HemFile *f, char *err, size_t n) {
    if (err && n) {
        err[0] = '\0';
    }
    if (hem_file_find(f, HEM_PROJECT_RUN_INFO) < 0) {
        return NULL;
    }
    cJSON *j = hem_file_read_json(f, HEM_PROJECT_RUN_INFO, err, n);
    if (j && !cJSON_IsObject(j)) {
        snprintf(err, n, "%s is not an object", HEM_PROJECT_RUN_INFO);
        cJSON_Delete(j);
        return NULL;
    }
    return j;
}

/* ------------------------------------------------------------------ runs */

#define MAX_RUN_BYTES ((uint64_t)1 << 38) /* 256 GiB of state at most */

cJSON *hem_project_run_info_new(const HemScene *scene) {
    char hex[65];
    if (hem_project_scene_digest(scene, hex) != 0) {
        return NULL;
    }
    cJSON *o = cJSON_CreateObject();
    if (o && !cJSON_AddStringToObject(o, "scene_sha256", hex)) {
        cJSON_Delete(o);
        return NULL;
    }
    return o;
}

int hem_project_check_scene(const cJSON *info, const HemScene *scene, char *err, size_t n) {
    const char *want = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(info, "scene_sha256"));
    char hex[65];
    if (!want || hem_project_scene_digest(scene, hex) != 0) {
        snprintf(err, n, "the saved run does not say which scene it ran");
        return -1;
    }
    if (strcmp(want, hex) != 0) {
        snprintf(err, n,
                 "the scene was changed after the run was saved, so the run cannot "
                 "resume (open it without resuming, or undo the change)");
        return -1;
    }
    return 0;
}

int hem_project_put_em(HemFileWriter *w, cJSON *info, const HemState *st, const char *backend,
                       long step, long steps, char *err, size_t n) {
    if (hem_project_put_state(w, HEM_PROJECT_RUN_EM, st, err, n) != 0) {
        return -1;
    }
    cJSON *em = cJSON_CreateObject();
    if (!em || !cJSON_AddStringToObject(em, "backend", backend) ||
        !cJSON_AddNumberToObject(em, "step", (double)step) ||
        !cJSON_AddNumberToObject(em, "steps", (double)steps) ||
        !cJSON_AddItemToObject(info, "em", em)) {
        cJSON_Delete(em);
        snprintf(err, n, "out of memory");
        return -1;
    }
    return 0;
}

int hem_project_get_em(HemFile *f, const cJSON *info, const char *backend, HemState *st, char *err,
                       size_t n) {
    hem_state_init(st);
    const cJSON *em = cJSON_GetObjectItemCaseSensitive(info, "em");
    if (!em) {
        return 1;
    }
    const char *saved = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(em, "backend"));
    if (!saved || strcmp(saved, backend) != 0) {
        snprintf(err, n,
                 "the run was saved on the %s and this one runs on the %s; resume it on the "
                 "%s (a run continues bit for bit only where it was saved)",
                 saved ? saved : "?", backend, saved ? saved : "?");
        return -1;
    }
    return hem_project_get_state(f, HEM_PROJECT_RUN_EM, st, MAX_RUN_BYTES, err, n);
}

int hem_project_put_world(HemFileWriter *w, cJSON *info, HemWorld *world, char *err, size_t n) {
    void *data = NULL;
    size_t size = 0;
    if (hem_world_save_memory(world, &data, &size) != 0) {
        snprintf(err, n, "%s", hem_world_error(world));
        return -1;
    }
    const HemFileSpec spec = {HEM_PROJECT_RUN_WORLD,
                              HEM_FILE_BYTES,
                              HEM_FILE_FILTER_NONE,
                              HEM_FILE_CODEC_ZSTD,
                              1,
                              NULL,
                              0.0};
    const int rc = hem_file_add(w, &spec, data, size, err, n);
    hem_world_free(data);
    if (rc != 0) {
        return -1;
    }
    cJSON *wo = cJSON_CreateObject();
    if (!wo || !cJSON_AddNumberToObject(wo, "time", hem_world_time(world)) ||
        !cJSON_AddItemToObject(info, "world", wo)) {
        cJSON_Delete(wo);
        snprintf(err, n, "out of memory");
        return -1;
    }
    return 0;
}

int hem_project_get_world(HemFile *f, const cJSON *info, HemWorld *world, char *err, size_t n) {
    if (!cJSON_GetObjectItemCaseSensitive(info, "world")) {
        return 1;
    }
    const int i = hem_file_find(f, HEM_PROJECT_RUN_WORLD);
    if (i < 0) {
        snprintf(err, n, "the project says it holds a world run but has none");
        return -1;
    }
    size_t size = 0;
    void *data = hem_file_read_alloc(f, i, MAX_RUN_BYTES, &size, err, n);
    if (!data) {
        return -1;
    }
    const int rc = hem_world_load_memory(world, data, size);
    free(data);
    if (rc != 0) {
        snprintf(err, n, "%s", hem_world_error(world));
        return -1;
    }
    return 0;
}
