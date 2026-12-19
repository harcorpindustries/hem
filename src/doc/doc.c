/*
 * JSON merge patches and diffs, property paths, and the undo history (doc/doc.h).
 */
#include "doc/doc.h"

#include "hem/world.h"

#include "schema/options.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int derr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

/* ------------------------------------------------------------------ merge patch */

cJSON *hem_json_merge(cJSON *target, const cJSON *patch) {
    if (!cJSON_IsObject(patch)) {
        cJSON_Delete(target);
        return cJSON_Duplicate(patch, 1);
    }
    if (!cJSON_IsObject(target)) {
        cJSON_Delete(target);
        target = cJSON_CreateObject();
    }
    for (const cJSON *it = patch->child; it; it = it->next) {
        if (!it->string) {
            continue;
        }
        if (cJSON_IsNull(it)) {
            cJSON_DeleteItemFromObjectCaseSensitive(target, it->string);
            continue;
        }
        cJSON *cur = cJSON_DetachItemFromObjectCaseSensitive(target, it->string);
        cJSON_AddItemToObject(target, it->string, hem_json_merge(cur, it));
    }
    return target;
}

cJSON *hem_json_diff(const cJSON *a, const cJSON *b) {
    if (!cJSON_IsObject(a) || !cJSON_IsObject(b)) {
        return cJSON_Compare(a, b, 1) ? NULL : cJSON_Duplicate(b, 1);
    }
    cJSON *patch = NULL;
    for (const cJSON *it = a->child; it; it = it->next) {
        if (it->string && !cJSON_GetObjectItemCaseSensitive(b, it->string)) {
            if (!patch) {
                patch = cJSON_CreateObject();
            }
            cJSON_AddNullToObject(patch, it->string);
        }
    }
    for (const cJSON *it = b->child; it; it = it->next) {
        if (!it->string) {
            continue;
        }
        const cJSON *old = cJSON_GetObjectItemCaseSensitive(a, it->string);
        cJSON *d = NULL;
        if (!old) {
            d = cJSON_Duplicate(it, 1);
        } else if (cJSON_IsObject(old) && cJSON_IsObject(it)) {
            d = hem_json_diff(old, it);
        } else if (!cJSON_Compare(old, it, 1)) {
            d = cJSON_Duplicate(it, 1);
        }
        if (d) {
            if (!patch) {
                patch = cJSON_CreateObject();
            }
            cJSON_AddItemToObject(patch, it->string, d);
        }
    }
    return patch;
}

/* ------------------------------------------------------------------ paths */

/* The child of node for one path segment (an object key, a list index or an item's name). */
static cJSON *child(const cJSON *node, const char *seg, size_t len) {
    char key[256];
    if (len >= sizeof key) {
        return NULL;
    }
    memcpy(key, seg, len);
    key[len] = 0;
    if (cJSON_IsObject(node)) {
        return cJSON_GetObjectItemCaseSensitive(node, key);
    }
    if (cJSON_IsArray(node)) {
        char *end = NULL;
        const long i = strtol(key, &end, 10);
        if (end != key && !*end) {
            return i >= 0 ? cJSON_GetArrayItem(node, (int)i) : NULL;
        }
        cJSON *it;
        cJSON_ArrayForEach(it, node) {
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
            if (cJSON_IsString(nm) && strcmp(nm->valuestring, key) == 0) {
                return it;
            }
        }
    }
    return NULL;
}

const cJSON *hem_doc_get(const cJSON *doc, const char *path) {
    const cJSON *node = doc;
    const char *p = path ? path : "";
    while (*p == '/') {
        ++p;
    }
    while (node && *p) {
        const char *e = strchr(p, '/');
        const size_t len = e ? (size_t)(e - p) : strlen(p);
        node = child(node, p, len);
        p += len;
        while (*p == '/') {
            ++p;
        }
    }
    return node;
}

/* Parent of the last segment, creating objects; *last receives the last segment. */
static cJSON *parent_of(cJSON *doc, const char *path, char *last, size_t last_size, char *err,
                        size_t n) {
    const char *p = path ? path : "";
    while (*p == '/') {
        ++p;
    }
    const char *slash = strrchr(p, '/');
    const char *tail = slash ? slash + 1 : p;
    if (!*tail || strlen(tail) >= last_size) {
        derr(err, n, "path '%s' does not name a property", path ? path : "");
        return NULL;
    }
    snprintf(last, last_size, "%s", tail);
    cJSON *node = doc;
    const char *q = p;
    while (node && q < tail) {
        const char *e = strchr(q, '/');
        const size_t len = (size_t)(e - q);
        cJSON *c = child(node, q, len);
        if (!c && cJSON_IsObject(node)) {
            char key[256];
            if (len >= sizeof key) {
                derr(err, n, "path segment too long");
                return NULL;
            }
            memcpy(key, q, len);
            key[len] = 0;
            c = cJSON_AddObjectToObject(node, key);
        }
        node = c;
        q = e + 1;
    }
    if (!node) {
        derr(err, n, "path '%s': no such item", path);
    }
    return node;
}

int hem_doc_set(cJSON *doc, const char *path, const cJSON *value, char *err, size_t n) {
    char last[256];
    cJSON *parent = parent_of(doc, path, last, sizeof last, err, n);
    if (!parent) {
        return -1;
    }
    if (cJSON_IsArray(parent)) {
        cJSON *old = child(parent, last, strlen(last));
        if (!old) {
            return derr(err, n, "path '%s': no such item", path);
        }
        cJSON_ReplaceItemViaPointer(parent, old, cJSON_Duplicate(value, 1));
        return 0;
    }
    if (!cJSON_IsObject(parent)) {
        return derr(err, n, "path '%s': its parent is not an object or a list", path);
    }
    cJSON_DeleteItemFromObjectCaseSensitive(parent, last);
    cJSON_AddItemToObject(parent, last, cJSON_Duplicate(value, 1));
    return 0;
}

int hem_doc_unset(cJSON *doc, const char *path, char *err, size_t n) {
    char last[256];
    cJSON *parent = parent_of(doc, path, last, sizeof last, err, n);
    if (!parent) {
        return -1;
    }
    cJSON *old = child(parent, last, strlen(last));
    if (!old) {
        return derr(err, n, "path '%s' is not set", path);
    }
    cJSON_Delete(cJSON_DetachItemViaPointer(parent, old));
    return 0;
}

/* Paths of a scene document to option sets: the list (or top-level object), how many
 * segments follow, and the set. */
const HemOption *hem_doc_option(const cJSON *doc, const char *path, const HemOptionSet **set) {
    char segs[8][64];
    int n = 0;
    const char *p = path ? path : "";
    while (*p && n < 8) {
        while (*p == '/') {
            ++p;
        }
        const char *e = strchr(p, '/');
        const size_t len = e ? (size_t)(e - p) : strlen(p);
        if (!len) {
            break;
        }
        snprintf(segs[n++], sizeof segs[0], "%.*s", (int)(len < 63 ? len : 63), p);
        p += len;
    }
    const HemOptionSet *s = NULL;
    const char *key = NULL;
    static const char *const lists[][2] = {{"regions", "region"},
                                           {"couplings", "coupling"},
                                           {"outputs", "output"},
                                           {"frames", "frame"},
                                           {"objects", "object"}};
    if (n == 2 && strcmp(segs[0], "world") == 0) {
        s = hem_option_set_find("world");
        key = segs[1];
    } else if (n >= 2 && strcmp(segs[0], "environment") == 0) {
        char id[96];
        snprintf(id, sizeof id, n == 2 ? "environment" : "environment.%s", segs[1]);
        s = hem_option_set_find(id);
        key = segs[n - 1];
        if (n > 3) {
            s = NULL;
        }
    } else if (n == 4 && strcmp(segs[0], "materials") == 0) {
        char id[96];
        snprintf(id, sizeof id, "material.%s", segs[2]);
        s = hem_option_set_find(id);
        key = segs[3];
    } else if (n == 4 && strcmp(segs[0], "physics") == 0 && strcmp(segs[2], "units") == 0) {
        s = hem_option_set_find("units");
        key = segs[3];
    } else if (n == 5 && strcmp(segs[0], "physics") == 0) {
        /* an entry of a module's list: physics/heat/boundaries/0/h */
        char base[128];
        snprintf(base, sizeof base, "physics/%s/kind", segs[1]);
        const cJSON *kind = hem_doc_get(doc, base);
        char id[96];
        snprintf(id, sizeof id, "module.%s", cJSON_IsString(kind) ? kind->valuestring : "");
        const HemOption *lo = hem_option_find(hem_option_set_find(id), segs[2]);
        if (lo && lo->type == HEM_OPT_ARRAY && lo->ref) {
            s = hem_option_set_find(lo->ref);
            key = segs[4];
        }
    } else if (n == 3 && strcmp(segs[0], "physics") == 0) {
        char base[128];
        snprintf(base, sizeof base, "physics/%s/kind", segs[1]);
        const cJSON *kind = hem_doc_get(doc, base);
        char id[96];
        snprintf(id, sizeof id, "module.%s", cJSON_IsString(kind) ? kind->valuestring : "");
        s = hem_option_set_find(id);
        if (!s) {
            s = hem_option_set_find("physics");
        }
        key = segs[2];
    } else if (n == 3) {
        for (size_t i = 0; i < sizeof lists / sizeof lists[0]; ++i) {
            if (strcmp(segs[0], lists[i][0]) == 0) {
                s = hem_option_set_find(lists[i][1]);
                key = segs[2];
            }
        }
    }
    const HemOption *o = s && key ? hem_option_find(s, key) : NULL;
    if (set) {
        *set = o ? s : NULL;
    }
    return o;
}

/* ------------------------------------------------------------------ ignored keys */

static void warn_walk(const cJSON *doc, const cJSON *node, const char *path, int depth,
                      cJSON *out) {
    if (depth > 4 || !node) {
        return;
    }
    int i = 0;
    for (const cJSON *it = node->child; it; it = it->next, ++i) {
        char p[256];
        const int len = cJSON_IsArray(node)
                            ? snprintf(p, sizeof p, "%s/%d", path, i)
                            : snprintf(p, sizeof p, "%s/%s", path, it->string ? it->string : "");
        if (len < 0 || len >= (int)sizeof p) {
            continue; /* deeper than any option path */
        }
        const HemOptionSet *set = NULL;
        const HemOption *o = cJSON_IsObject(node) ? hem_doc_option(doc, p, &set) : NULL;
        char why[160];
        if (o && o->when && !hem_option_applies(set, o, node, why, sizeof why)) {
            char msg[448];
            if (snprintf(msg, sizeof msg, "%s: %s; it is ignored", p, why) < 0) {
                continue;
            }
            cJSON_AddItemToArray(out, cJSON_CreateString(msg));
        }
        if (cJSON_IsObject(it) || cJSON_IsArray(it)) {
            warn_walk(doc, it, p, depth + 1, out);
        }
    }
}

cJSON *hem_doc_warnings(const cJSON *doc) {
    static const char *const roots[] = {"world",   "environment", "frames",
                                        "regions", "physics",     "couplings",
                                        "outputs", "objects",     "materials"};
    cJSON *out = cJSON_CreateArray();
    for (size_t i = 0; doc && i < sizeof roots / sizeof roots[0]; ++i) {
        warn_walk(doc, cJSON_GetObjectItemCaseSensitive(doc, roots[i]), roots[i], 0, out);
    }
    return out;
}

/* ------------------------------------------------------------------ public: one property */

char *hem_scene_json_set(const char *json, const char *path, const char *value, char *err,
                         size_t n) {
    cJSON *doc = cJSON_Parse(json ? json : "");
    if (!cJSON_IsObject(doc)) {
        cJSON_Delete(doc);
        snprintf(err, n, "the scene is not a JSON object");
        return NULL;
    }
    cJSON *v = cJSON_Parse(value ? value : "");
    if (!v) {
        v = cJSON_CreateString(value ? value : ""); /* bare text: a string */
    }
    const HemOptionSet *set = NULL;
    const HemOption *o = hem_doc_option(doc, path, &set);
    char where[256];
    snprintf(where, sizeof where, "%s", path ? path : "");
    char *out = NULL;
    if ((!o || hem_option_check_value(o, v, where, err, n) == 0) &&
        hem_doc_set(doc, path, v, err, n) == 0) {
        out = cJSON_PrintUnformatted(doc);
        if (!out) {
            snprintf(err, n, "out of memory");
        }
    }
    cJSON_Delete(v);
    cJSON_Delete(doc);
    return out;
}
