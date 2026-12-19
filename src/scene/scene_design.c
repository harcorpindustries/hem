/*
 * The design sections of a scene document (HemScene.design; docs/suite/cad.md, "Files and
 * migration"): top-level keys the solvers do not read, kept as one JSON object so the document
 * round-trips through HemScene unchanged. Each key is checked here: the document's ids, and the
 * CAD sections (variables, datums, sketches) by src/cad/design.c.
 */
#include "scene/scene_design.h"

#include "cad/design.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const k_keys[] = {"ids", "variables", "datums", "sketches"};
#define N_KEYS ((int)(sizeof k_keys / sizeof k_keys[0]))

static int derr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static int is_id(const char *s) {
    int n = 0;
    for (; s[n]; ++n) {
        if (!((s[n] >= '0' && s[n] <= '9') || (s[n] >= 'a' && s[n] <= 'f')) || n >= 16) {
            return 0;
        }
    }
    return n == 16;
}

static int check_ids(const cJSON *ids, char *err, size_t n) {
    if (!cJSON_IsObject(ids)) {
        return derr(err, n, "ids: must be an object {seed, next}");
    }
    const cJSON *seed = cJSON_GetObjectItemCaseSensitive(ids, "seed");
    const cJSON *next = cJSON_GetObjectItemCaseSensitive(ids, "next");
    if (!cJSON_IsString(seed) || !is_id(seed->valuestring)) {
        return derr(err, n, "ids.seed: must be 16 lower-case hex digits");
    }
    if (!cJSON_IsNumber(next) || !(next->valuedouble >= 1.0) ||
        next->valuedouble > 9007199254740992.0 || floor(next->valuedouble) != next->valuedouble) {
        return derr(err, n, "ids.next: must be a whole number from 1 to 2^53");
    }
    for (const cJSON *it = ids->child; it; it = it->next) {
        if (strcmp(it->string, "seed") != 0 && strcmp(it->string, "next") != 0) {
            return derr(err, n, "ids: unknown key '%s'", it->string);
        }
    }
    return 0;
}

int hem_scene_design_key(const char *key) {
    for (int i = 0; key && i < N_KEYS; ++i) {
        if (strcmp(k_keys[i], key) == 0) {
            return 1;
        }
    }
    return 0;
}

int hem_scene_design_parse(const cJSON *root, HemScene *s, char *err, size_t n) {
    free(s->design);
    s->design = NULL;
    if (hem_design_check(root, err, n) != 0) { /* variables, datums and sketches */
        return -1;
    }
    cJSON *d = NULL;
    for (int i = 0; i < N_KEYS; ++i) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, k_keys[i]);
        if (!v) {
            continue;
        }
        if (strcmp(k_keys[i], "ids") == 0 && check_ids(v, err, n) != 0) {
            cJSON_Delete(d);
            return -1;
        }
        if (!d) {
            d = cJSON_CreateObject();
        }
        cJSON_AddItemToObject(d, k_keys[i], cJSON_Duplicate(v, 1));
    }
    if (d) {
        s->design = cJSON_PrintUnformatted(d);
        cJSON_Delete(d);
        if (!s->design) {
            return derr(err, n, "out of memory");
        }
    }
    return 0;
}

int hem_scene_design_present(const HemScene *s) {
    if (!s || !s->design) {
        return 0;
    }
    cJSON *d = cJSON_Parse(s->design);
    const int any = d && hem_design_present(d);
    cJSON_Delete(d);
    return any;
}

void hem_scene_design_write(cJSON *root, const HemScene *s) {
    if (!s->design) {
        return;
    }
    cJSON *d = cJSON_Parse(s->design);
    for (int i = 0; d && i < N_KEYS; ++i) {
        cJSON *v = cJSON_DetachItemFromObjectCaseSensitive(d, k_keys[i]);
        if (v) {
            cJSON_AddItemToObject(root, k_keys[i], v);
        }
    }
    cJSON_Delete(d);
}
