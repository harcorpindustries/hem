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

/* ------------------------------------------------------------------ history */

typedef struct Step {
    char label[64];
    cJSON *undo, *redo;
} Step;

struct HemDocHistory {
    Step *steps;
    int count, pos, max; /* steps [0, pos) are done */
};

HemDocHistory *hem_doc_history_new(int max_steps) {
    HemDocHistory *h = (HemDocHistory *)calloc(1, sizeof *h);
    if (h) {
        h->max = max_steps > 0 ? max_steps : 1000;
    }
    return h;
}

static void drop(Step *s) {
    cJSON_Delete(s->undo);
    cJSON_Delete(s->redo);
    s->undo = s->redo = NULL;
}

void hem_doc_history_clear(HemDocHistory *h) {
    for (int i = 0; h && i < h->count; ++i) {
        drop(&h->steps[i]);
    }
    if (h) {
        h->count = h->pos = 0;
    }
}

void hem_doc_history_free(HemDocHistory *h) {
    if (!h) {
        return;
    }
    hem_doc_history_clear(h);
    free(h->steps);
    free(h);
}

int hem_doc_history_record(HemDocHistory *h, const char *label, const cJSON *before,
                           const cJSON *after) {
    if (!h) {
        return -1;
    }
    cJSON *redo = hem_json_diff(before, after);
    if (!redo) {
        return 0; /* nothing changed */
    }
    cJSON *undo = hem_json_diff(after, before);
    for (int i = h->pos; i < h->count; ++i) {
        drop(&h->steps[i]);
    }
    h->count = h->pos;
    if (h->count == h->max) { /* full: forget the oldest */
        drop(&h->steps[0]);
        memmove(h->steps, h->steps + 1, (size_t)(h->count - 1) * sizeof *h->steps);
        --h->count;
        --h->pos;
    }
    Step *a = (Step *)realloc(h->steps, (size_t)(h->count + 1) * sizeof *a);
    if (!a) {
        cJSON_Delete(redo);
        cJSON_Delete(undo);
        return -1;
    }
    h->steps = a;
    Step *s = &h->steps[h->count++];
    snprintf(s->label, sizeof s->label, "%s", label ? label : "edit");
    s->undo = undo ? undo : cJSON_CreateObject();
    s->redo = redo;
    h->pos = h->count;
    return 0;
}

int hem_doc_history_can_undo(const HemDocHistory *h) {
    return h && h->pos > 0;
}

int hem_doc_history_can_redo(const HemDocHistory *h) {
    return h && h->pos < h->count;
}

const cJSON *hem_doc_history_undo_patch(const HemDocHistory *h, const char **label) {
    if (!hem_doc_history_can_undo(h)) {
        return NULL;
    }
    if (label) {
        *label = h->steps[h->pos - 1].label;
    }
    return h->steps[h->pos - 1].undo;
}

const cJSON *hem_doc_history_redo_patch(const HemDocHistory *h, const char **label) {
    if (!hem_doc_history_can_redo(h)) {
        return NULL;
    }
    if (label) {
        *label = h->steps[h->pos].label;
    }
    return h->steps[h->pos].redo;
}

void hem_doc_history_moved(HemDocHistory *h, int undo) {
    if (undo && h->pos > 0) {
        --h->pos;
    } else if (!undo && h->pos < h->count) {
        ++h->pos;
    }
}

cJSON *hem_doc_history_json(const HemDocHistory *h) {
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; h && i < h->count; ++i) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "label", h->steps[i].label);
        cJSON_AddBoolToObject(o, "done", i < h->pos);
        cJSON_AddItemToArray(a, o);
    }
    return a;
}

int hem_doc_history_position(const HemDocHistory *h) {
    return h ? h->pos : 0;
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
