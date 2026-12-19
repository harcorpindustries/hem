/*
 * The design sections of a scene document (HemScene.design; docs/suite/cad.md, "Files and
 * migration"): top-level keys the solvers do not read, kept as one JSON object so the document
 * round-trips through HemScene unchanged. Each key is checked here; the CAD sections are added
 * to the list as they are built.
 */
#include "scene/scene_design.h"

#include "doc/feature.h"
#include "schema/options.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const k_keys[] = {"ids", "feature_types", "features"};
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

/* feature_types: each a valid type (doc/feature.h), names used once */
static int check_feature_types(const cJSON *types, char *err, size_t n) {
    if (!cJSON_IsArray(types)) {
        return derr(err, n, "feature_types: must be a list of feature types");
    }
    int i = 0;
    for (const cJSON *t = types->child; t; t = t->next, ++i) {
        char why[512];
        if (hem_feature_type_check(t, why, sizeof why) != 0) {
            return derr(err, n, "feature_types/%d: %s", i, why);
        }
        for (const cJSON *u = types->child; u != t; u = u->next) {
            if (strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(u, "name")),
                       cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(t, "name"))) == 0) {
                return derr(err, n, "feature_types/%d: the name is used twice", i);
            }
        }
    }
    return 0;
}

/* features: each {type, params} (its parameters are checked when it is evaluated) */
static int check_features(const cJSON *calls, char *err, size_t n) {
    const HemOptionSet *set = hem_option_set_find("feature");
    if (!cJSON_IsArray(calls) || !set) {
        return derr(err, n, "features: must be a list of {type, params}");
    }
    int i = 0;
    for (const cJSON *c = calls->child; c; c = c->next, ++i) {
        char where[32];
        snprintf(where, sizeof where, "features/%d", i);
        const cJSON *p = cJSON_GetObjectItemCaseSensitive(c, "params");
        if (hem_option_check(set, c, where, err, n) != 0) {
            return -1;
        }
        if (p && !cJSON_IsObject(p)) {
            return derr(err, n, "%s: params must be an object", where);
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
    cJSON *d = NULL;
    for (int i = 0; i < N_KEYS; ++i) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, k_keys[i]);
        if (!v || (strcmp(k_keys[i], "ids") != 0 && cJSON_IsArray(v) &&
                   cJSON_GetArraySize(v) == 0)) {
            continue; /* an empty list of features or types is written as no list */
        }
        if ((strcmp(k_keys[i], "ids") == 0 && check_ids(v, err, n) != 0) ||
            (strcmp(k_keys[i], "feature_types") == 0 && check_feature_types(v, err, n) != 0) ||
            (strcmp(k_keys[i], "features") == 0 && check_features(v, err, n) != 0)) {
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
