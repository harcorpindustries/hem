/*
 * The document history (doc/doc.h, docs/suite/cad.md "History"): one type for the app and
 * hem-mcp. A step keeps what made it (label, operator calls, site, time), the step it follows,
 * and the pair of RFC 7386 merge patches that redo and undo it. Everything is kept as compact
 * JSON text, so the bytes counted are the bytes held: past the budget the oldest steps are
 * folded into the base snapshot (the document before the first step kept).
 */
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "doc/doc.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct Step {
    uint64_t id, parent; /* parent 0: the base */
    long long time;      /* seconds since 1970-01-01 UTC */
    char label[96];
    char site[32];
    char *calls; /* [{op, params}] as text, or NULL (picked up from a direct edit) */
    char *undo, *redo;
    size_t bytes; /* what the step holds */
} Step;

struct HemDocHistory {
    Step *steps;
    int count, cap, pos; /* steps [0, pos) are done */
    char *base;          /* the document before steps[0] (NULL: not known) */
    size_t bytes;        /* steps and base */
    size_t budget;
    uint64_t seed;  /* high 32 bits of every id this history mints */
    uint32_t next;  /* low 32 bits of the next id */
    int folded;     /* steps folded into the base since the history began */
    cJSON *scratch; /* the patch last handed out */
};

static char *dup_text(const char *s) {
    if (!s) {
        return NULL;
    }
    const size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d) {
        memcpy(d, s, n);
    }
    return d;
}

static size_t text_bytes(const char *s) {
    return s ? strlen(s) + 1 : 0;
}

static uint64_t mint(HemDocHistory *h) {
    return h->seed << 32 | (uint64_t)h->next++;
}

HemDocHistory *hem_doc_history_new(size_t budget_bytes) {
    HemDocHistory *h = (HemDocHistory *)calloc(1, sizeof *h);
    if (h) {
        h->budget = budget_bytes ? budget_bytes : HEM_DOC_HISTORY_BUDGET;
        /* a site number per history, so ids from two sessions do not collide */
        uint64_t x = (uint64_t)time(NULL) ^ (uint64_t)(uintptr_t)h ^ (uint64_t)clock() << 17;
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccdULL;
        x ^= x >> 33;
        h->seed = (x & 0xffffffffULL) | 1u;
        h->next = 1;
    }
    return h;
}

void hem_doc_history_set_seed(HemDocHistory *h, unsigned seed) {
    if (h) {
        h->seed = seed ? (uint64_t)seed : 1u;
    }
}

static void drop(HemDocHistory *h, Step *s) {
    h->bytes -= s->bytes;
    free(s->calls);
    free(s->undo);
    free(s->redo);
    memset(s, 0, sizeof *s);
}

static void set_base(HemDocHistory *h, char *text) {
    h->bytes -= text_bytes(h->base);
    free(h->base);
    h->base = text;
    h->bytes += text_bytes(text);
}

void hem_doc_history_clear(HemDocHistory *h) {
    if (!h) {
        return;
    }
    for (int i = 0; i < h->count; ++i) {
        drop(h, &h->steps[i]);
    }
    h->count = h->pos = 0;
    set_base(h, NULL);
    h->folded = 0;
    cJSON_Delete(h->scratch);
    h->scratch = NULL;
}

void hem_doc_history_free(HemDocHistory *h) {
    if (!h) {
        return;
    }
    hem_doc_history_clear(h);
    free(h->steps);
    free(h);
}

/* Remove steps[0] and shift the rest down. */
static void shift(HemDocHistory *h) {
    memmove(h->steps, h->steps + 1, (size_t)(h->count - 1) * sizeof *h->steps);
    --h->count;
    memset(&h->steps[h->count], 0, sizeof *h->steps);
}

/* Fold the oldest done step into the base. */
static void fold_oldest(HemDocHistory *h) {
    Step *s = &h->steps[0];
    char *next = NULL;
    if (h->base) {
        cJSON *b = cJSON_Parse(h->base), *p = cJSON_Parse(s->redo);
        b = b && p ? hem_json_merge(b, p) : (cJSON_Delete(b), NULL);
        next = b ? cJSON_PrintUnformatted(b) : NULL;
        cJSON_Delete(b);
        cJSON_Delete(p);
    }
    /* the base is now the document after this step; NULL if it could not be made */
    set_base(h, NULL);
    const uint64_t id = s->id;
    drop(h, s);
    shift(h);
    --h->pos;
    ++h->folded;
    if (h->count > 0 && h->steps[0].parent == id) {
        h->steps[0].parent = 0;
    }
    set_base(h, next); /* enforce folds more steps if it does not fit */
}

/* Keep the history within its budget: fold the oldest done steps (the base keeps up with
 * them), then drop the redo steps furthest ahead, then forget the base. */
static void enforce(HemDocHistory *h) {
    while (h->bytes > h->budget && h->pos > 0) {
        fold_oldest(h);
    }
    while (h->bytes > h->budget && h->count > h->pos) {
        drop(h, &h->steps[--h->count]);
    }
    if (h->bytes > h->budget) {
        set_base(h, NULL);
    }
}

void hem_doc_history_set_budget(HemDocHistory *h, size_t budget_bytes) {
    if (h) {
        h->budget = budget_bytes ? budget_bytes : HEM_DOC_HISTORY_BUDGET;
        enforce(h);
    }
}

size_t hem_doc_history_budget(const HemDocHistory *h) {
    return h ? h->budget : 0;
}

size_t hem_doc_history_bytes(const HemDocHistory *h) {
    return h ? h->bytes : 0;
}

int hem_doc_history_folded(const HemDocHistory *h) {
    return h ? h->folded : 0;
}

const char *hem_doc_history_base(const HemDocHistory *h) {
    return h ? h->base : NULL;
}

static int reserve(HemDocHistory *h, int n) {
    if (n <= h->cap) {
        return 0;
    }
    const int cap = h->cap ? (h->cap * 2 > n ? h->cap * 2 : n) : (n > 16 ? n : 16);
    Step *a = (Step *)realloc(h->steps, (size_t)cap * sizeof *a);
    if (!a) {
        return -1;
    }
    memset(a + h->cap, 0, (size_t)(cap - h->cap) * sizeof *a);
    h->steps = a;
    h->cap = cap;
    return 0;
}

static void step_size(Step *s) {
    s->bytes = sizeof *s + text_bytes(s->calls) + text_bytes(s->undo) + text_bytes(s->redo);
}

/* Append a step made of owned texts (dropping the redo steps first). */
static int append(HemDocHistory *h, const HemDocStepInfo *info, char *undo, char *redo,
                  char *calls) {
    for (int i = h->count - 1; i >= h->pos; --i) {
        drop(h, &h->steps[i]);
    }
    h->count = h->pos;
    if (!undo || !redo || reserve(h, h->count + 1) != 0) {
        free(undo);
        free(redo);
        free(calls);
        return -1;
    }
    Step *s = &h->steps[h->count];
    memset(s, 0, sizeof *s);
    s->id = mint(h);
    s->parent = h->count > 0 ? h->steps[h->count - 1].id : 0;
    s->time = (long long)time(NULL);
    snprintf(s->label, sizeof s->label, "%s", info && info->label ? info->label : "Edit");
    snprintf(s->site, sizeof s->site, "%s", info && info->site ? info->site : "");
    s->undo = undo;
    s->redo = redo;
    s->calls = calls;
    step_size(s);
    h->bytes += s->bytes;
    h->pos = ++h->count;
    enforce(h);
    return 0;
}

int hem_doc_history_record_step(HemDocHistory *h, const HemDocStepInfo *info, const cJSON *before,
                                const cJSON *after) {
    if (!h) {
        return -1;
    }
    cJSON *redo = hem_json_diff(before, after);
    if (!redo) {
        return 0; /* nothing changed */
    }
    cJSON *undo = hem_json_diff(after, before);
    if (h->count == 0 && h->pos == 0 && !h->base && h->folded == 0) {
        char *b = cJSON_PrintUnformatted(before);
        set_base(h, b); /* the document the history starts from */
    }
    char *redo_t = cJSON_PrintUnformatted(redo);
    char *undo_t = undo ? cJSON_PrintUnformatted(undo) : dup_text("{}");
    char *calls_t = info && cJSON_IsArray(info->calls) && cJSON_GetArraySize(info->calls) > 0
                        ? cJSON_PrintUnformatted(info->calls)
                        : NULL;
    cJSON_Delete(redo);
    cJSON_Delete(undo);
    return append(h, info, undo_t, redo_t, calls_t);
}

int hem_doc_history_record(HemDocHistory *h, const char *label, const cJSON *before,
                           const cJSON *after) {
    const HemDocStepInfo info = {label, NULL, NULL};
    return hem_doc_history_record_step(h, &info, before, after);
}

int hem_doc_history_can_undo(const HemDocHistory *h) {
    return h && h->pos > 0;
}

int hem_doc_history_can_redo(const HemDocHistory *h) {
    return h && h->pos < h->count;
}

const char *hem_doc_history_label(const HemDocHistory *h, int undo) {
    if (undo ? !hem_doc_history_can_undo(h) : !hem_doc_history_can_redo(h)) {
        return NULL;
    }
    return h->steps[undo ? h->pos - 1 : h->pos].label;
}

static const cJSON *hand_out(const HemDocHistory *hc, const char *text) {
    HemDocHistory *h = (HemDocHistory *)hc; /* the scratch patch is a cache */
    cJSON_Delete(h->scratch);
    h->scratch = cJSON_Parse(text);
    return h->scratch;
}

const cJSON *hem_doc_history_undo_patch(const HemDocHistory *h, const char **label) {
    if (!hem_doc_history_can_undo(h)) {
        return NULL;
    }
    if (label) {
        *label = h->steps[h->pos - 1].label;
    }
    return hand_out(h, h->steps[h->pos - 1].undo);
}

const cJSON *hem_doc_history_redo_patch(const HemDocHistory *h, const char **label) {
    if (!hem_doc_history_can_redo(h)) {
        return NULL;
    }
    if (label) {
        *label = h->steps[h->pos].label;
    }
    return hand_out(h, h->steps[h->pos].redo);
}

void hem_doc_history_moved(HemDocHistory *h, int undo) {
    if (undo && h->pos > 0) {
        --h->pos;
    } else if (!undo && h->pos < h->count) {
        ++h->pos;
    }
}

int hem_doc_history_position(const HemDocHistory *h) {
    return h ? h->pos : 0;
}

int hem_doc_history_count(const HemDocHistory *h) {
    return h ? h->count : 0;
}

/* ------------------------------------------------------------------ JSON */

static void add_id(cJSON *o, const char *key, uint64_t id) {
    char t[24];
    snprintf(t, sizeof t, "%016llx", (unsigned long long)id);
    cJSON_AddStringToObject(o, key, t);
}

static int parse_id(const cJSON *v, uint64_t *id) {
    if (!cJSON_IsString(v) || strlen(v->valuestring) != 16) {
        return -1;
    }
    char *end = NULL;
    const unsigned long long x = strtoull(v->valuestring, &end, 16);
    if (!end || *end) {
        return -1;
    }
    *id = (uint64_t)x;
    return 0;
}

static cJSON *ops_of(const char *calls) {
    cJSON *ops = cJSON_CreateArray();
    cJSON *c = calls ? cJSON_Parse(calls) : NULL;
    const cJSON *it;
    cJSON_ArrayForEach(it, c) {
        const char *op = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(it, "op"));
        cJSON_AddItemToArray(ops, cJSON_CreateString(op ? op : ""));
    }
    cJSON_Delete(c);
    return ops;
}

cJSON *hem_doc_history_json(const HemDocHistory *h) {
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; h && i < h->count; ++i) {
        const Step *s = &h->steps[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "label", s->label);
        cJSON_AddBoolToObject(o, "done", i < h->pos);
        add_id(o, "id", s->id);
        if (s->parent) {
            add_id(o, "parent", s->parent);
        } else {
            cJSON_AddNullToObject(o, "parent");
        }
        cJSON_AddNumberToObject(o, "time", (double)s->time);
        cJSON_AddStringToObject(o, "site", s->site);
        cJSON_AddItemToObject(o, "ops", ops_of(s->calls));
        cJSON_AddNumberToObject(o, "bytes", (double)s->bytes);
        cJSON_AddItemToArray(a, o);
    }
    return a;
}

cJSON *hem_doc_history_summary(const HemDocHistory *h) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddItemToObject(o, "steps", hem_doc_history_json(h));
    cJSON_AddNumberToObject(o, "position", hem_doc_history_position(h));
    cJSON_AddBoolToObject(o, "can_undo", hem_doc_history_can_undo(h));
    cJSON_AddBoolToObject(o, "can_redo", hem_doc_history_can_redo(h));
    const char *u = hem_doc_history_label(h, 1), *r = hem_doc_history_label(h, 0);
    if (u) {
        cJSON_AddStringToObject(o, "undo_label", u);
    }
    if (r) {
        cJSON_AddStringToObject(o, "redo_label", r);
    }
    cJSON_AddNumberToObject(o, "bytes", (double)hem_doc_history_bytes(h));
    cJSON_AddNumberToObject(o, "budget_bytes", (double)hem_doc_history_budget(h));
    cJSON_AddNumberToObject(o, "folded", hem_doc_history_folded(h));
    return o;
}

/* Parse text into an item that a saved history holds as JSON. */
static cJSON *parsed(const char *text) {
    cJSON *j = text ? cJSON_Parse(text) : NULL;
    return j ? j : cJSON_CreateNull();
}

cJSON *hem_doc_history_save(const HemDocHistory *h, size_t max_bytes) {
    /* what fits: the oldest done steps go first, then the redo steps furthest ahead */
    int first = 0, last = h ? h->count : 0;
    size_t total = 256;
    for (int i = first; i < last; ++i) {
        total += h->steps[i].bytes;
    }
    while (max_bytes && total > max_bytes && first < last) {
        const int i = first < h->pos ? first++ : --last;
        total -= h->steps[i].bytes;
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "version", 1);
    const int pos = hem_doc_history_position(h);
    cJSON_AddNumberToObject(o, "position", (pos < last ? pos : last) - first);
    cJSON *steps = cJSON_AddArrayToObject(o, "steps");
    for (int i = first; i < last; ++i) {
        const Step *s = &h->steps[i];
        cJSON *e = cJSON_CreateObject();
        add_id(e, "id", s->id);
        if (s->parent && i > first) {
            add_id(e, "parent", s->parent);
        } else {
            cJSON_AddNullToObject(e, "parent");
        }
        cJSON_AddStringToObject(e, "label", s->label);
        cJSON_AddStringToObject(e, "site", s->site);
        cJSON_AddNumberToObject(e, "time", (double)s->time);
        if (s->calls) {
            cJSON_AddItemToObject(e, "calls", parsed(s->calls));
        }
        cJSON_AddItemToObject(e, "redo", parsed(s->redo));
        cJSON_AddItemToObject(e, "undo", parsed(s->undo));
        cJSON_AddItemToArray(steps, e);
    }
    return o;
}

static int load_fail(char *err, size_t n, const char *why, int i) {
    if (err && n) {
        if (i >= 0) {
            snprintf(err, n, "history step %d: %s", i, why);
        } else {
            snprintf(err, n, "history: %s", why);
        }
    }
    return -1;
}

int hem_doc_history_load(HemDocHistory *h, const cJSON *saved, const cJSON *doc, char *err,
                         size_t n) {
    if (!h) {
        return load_fail(err, n, "no history", -1);
    }
    const cJSON *ver = cJSON_GetObjectItemCaseSensitive(saved, "version");
    const cJSON *steps = cJSON_GetObjectItemCaseSensitive(saved, "steps");
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(saved, "position");
    if (!cJSON_IsObject(saved) || !cJSON_IsNumber(ver) || ver->valuedouble != 1.0) {
        return load_fail(err, n, "not a version 1 history", -1);
    }
    const int count = cJSON_GetArraySize(steps);
    if (!cJSON_IsArray(steps) || !cJSON_IsNumber(pos) || pos->valuedouble < 0 ||
        pos->valuedouble > count || pos->valuedouble != (double)(int)pos->valuedouble) {
        return load_fail(err, n, "steps or position missing or out of range", -1);
    }
    const int at = (int)pos->valuedouble;
    /* check every step first, then walk back from the document to the base and forward
     * again: the steps must lead to exactly this document */
    uint64_t prev = 0;
    for (int i = 0; i < count; ++i) {
        const cJSON *e = cJSON_GetArrayItem(steps, i);
        uint64_t id = 0, parent = 0;
        const cJSON *pj = cJSON_GetObjectItemCaseSensitive(e, "parent");
        if (parse_id(cJSON_GetObjectItemCaseSensitive(e, "id"), &id) != 0 || id == 0) {
            return load_fail(err, n, "id is not 16 hexadecimal digits", i);
        }
        if (!cJSON_IsNull(pj) && parse_id(pj, &parent) != 0) {
            return load_fail(err, n, "parent is not an id", i);
        }
        if (i > 0 && parent != prev) {
            return load_fail(err, n, "parent is not the step before it", i);
        }
        if (!cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(e, "redo")) ||
            !cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(e, "undo"))) {
            return load_fail(err, n, "redo and undo must be merge patches (objects)", i);
        }
        const cJSON *calls = cJSON_GetObjectItemCaseSensitive(e, "calls");
        if (calls && !cJSON_IsArray(calls)) {
            return load_fail(err, n, "calls must be a list of {op, params}", i);
        }
        prev = id;
    }
    cJSON *base = cJSON_Duplicate(doc, 1);
    for (int i = at - 1; base && i >= 0; --i) {
        base = hem_json_merge(
            base, cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(steps, i), "undo"));
    }
    cJSON *again = cJSON_Duplicate(base, 1);
    for (int i = 0; again && i < at; ++i) {
        again = hem_json_merge(
            again, cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(steps, i), "redo"));
    }
    const int same = again && cJSON_Compare(again, doc, 1);
    cJSON_Delete(again);
    if (!same) {
        cJSON_Delete(base);
        return load_fail(err, n, "its steps do not lead to the saved scene (edited elsewhere?)",
                         -1);
    }
    hem_doc_history_clear(h);
    if (reserve(h, count) != 0) {
        cJSON_Delete(base);
        return load_fail(err, n, "out of memory", -1);
    }
    for (int i = 0; i < count; ++i) {
        const cJSON *e = cJSON_GetArrayItem(steps, i);
        Step *s = &h->steps[i];
        memset(s, 0, sizeof *s);
        parse_id(cJSON_GetObjectItemCaseSensitive(e, "id"), &s->id);
        parse_id(cJSON_GetObjectItemCaseSensitive(e, "parent"), &s->parent);
        const cJSON *t = cJSON_GetObjectItemCaseSensitive(e, "time");
        s->time = cJSON_IsNumber(t) ? (long long)t->valuedouble : 0;
        const char *lb = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "label"));
        const char *st = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "site"));
        snprintf(s->label, sizeof s->label, "%s", lb ? lb : "Edit");
        snprintf(s->site, sizeof s->site, "%s", st ? st : "");
        const cJSON *calls = cJSON_GetObjectItemCaseSensitive(e, "calls");
        s->calls = cJSON_GetArraySize(calls) > 0 ? cJSON_PrintUnformatted(calls) : NULL;
        s->redo = cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(e, "redo"));
        s->undo = cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(e, "undo"));
        step_size(s);
        h->bytes += s->bytes;
        h->count = i + 1;
    }
    h->pos = at;
    char *b = base ? cJSON_PrintUnformatted(base) : NULL;
    cJSON_Delete(base);
    set_base(h, b);
    enforce(h);
    return 0;
}

/* ------------------------------------------------------------------ labels */

/* "boundary_conditions" -> "boundary conditions" */
static void words(char *out, size_t n, const char *key) {
    size_t k = 0;
    for (const char *p = key ? key : ""; *p && k + 1 < n; ++p) {
        out[k++] = *p == '_' ? ' ' : *p;
    }
    out[k] = 0;
}

/* The singular of a list's name: "objects" -> "object", "probes" -> "probe". */
static void singular(char *out, size_t n, const char *list) {
    words(out, n, list);
    size_t k = strlen(out);
    if (k > 3 && strcmp(out + k - 3, "ies") == 0) {
        snprintf(out + k - 3, n - (k - 3), "y");
    } else if (k > 1 && out[k - 1] == 's' && out[k - 2] != 's') {
        out[k - 1] = 0;
    }
}

static const char *item_name(const cJSON *item) {
    const char *nm = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "name"));
    return nm && nm[0] ? nm : NULL;
}

static void capital(char *s) {
    if (s[0] >= 'a' && s[0] <= 'z') {
        s[0] = (char)(s[0] - 'a' + 'A');
    }
}

/* Describe a changed list: one item added, removed or changed. 0 when it says something. */
static int list_label(const char *key, const cJSON *a, const cJSON *b, char *out, size_t n) {
    char one[64];
    singular(one, sizeof one, key);
    const int na = cJSON_GetArraySize(a), nb = cJSON_GetArraySize(b);
    if (nb == na + 1 || nb + 1 == na) {
        const cJSON *longer = nb > na ? b : a, *shorter = nb > na ? a : b;
        /* the first item of the longer list that the shorter one lacks at its place */
        int i = 0;
        while (i < cJSON_GetArraySize(shorter) &&
               cJSON_Compare(cJSON_GetArrayItem(longer, i), cJSON_GetArrayItem(shorter, i), 1)) {
            ++i;
        }
        const char *nm = item_name(cJSON_GetArrayItem(longer, i));
        snprintf(out, n, "%s %s%s%s", nb > na ? "Add" : "Remove", one, nm ? " " : "", nm ? nm : "");
        return 0;
    }
    if (na == nb) {
        int changed = -1, many = 0;
        for (int i = 0; i < na; ++i) {
            if (!cJSON_Compare(cJSON_GetArrayItem(a, i), cJSON_GetArrayItem(b, i), 1)) {
                many += changed >= 0;
                changed = changed >= 0 ? changed : i;
            }
        }
        if (changed >= 0 && !many) {
            const cJSON *ia = cJSON_GetArrayItem(a, changed), *ib = cJSON_GetArrayItem(b, changed);
            const char *nm = item_name(ib) ? item_name(ib) : item_name(ia);
            char who[96];
            if (nm) {
                snprintf(who, sizeof who, "%s", nm);
            } else {
                snprintf(who, sizeof who, "%s %d", one, changed + 1);
            }
            const char *na_ = item_name(ia), *nb_ = item_name(ib);
            if (na_ && nb_ && strcmp(na_, nb_) != 0) {
                snprintf(out, n, "Rename %s to %s", na_, nb_);
                return 0;
            }
            /* one key of the item changed: "Set plate material" */
            cJSON *d = hem_json_diff(ia, ib);
            if (cJSON_IsObject(d) && d->child && !d->child->next && d->child->string) {
                char k[64];
                words(k, sizeof k, d->child->string);
                snprintf(out, n, "Set %s %s", who, k);
            } else {
                snprintf(out, n, "Edit %s", who);
            }
            cJSON_Delete(d);
            return 0;
        }
    }
    char w[64];
    words(w, sizeof w, key);
    snprintf(out, n, "Edit %s", w);
    return 0;
}

void hem_doc_change_label(const cJSON *before, const cJSON *after, char *out, size_t n) {
    if (!out || !n) {
        return;
    }
    snprintf(out, n, "Edit scene");
    const cJSON *a = before, *b = after;
    const char *key = NULL;
    const char *parent = NULL;
    cJSON *d = hem_json_diff(a, b);
    const cJSON *node = d;
    /* walk down while one key changed */
    while (cJSON_IsObject(node) && node->child && !node->child->next && node->child->string) {
        const char *k = node->child->string;
        const cJSON *na = cJSON_GetObjectItemCaseSensitive(a, k);
        const cJSON *nb = cJSON_GetObjectItemCaseSensitive(b, k);
        parent = key;
        key = k;
        if (cJSON_IsObject(na) && cJSON_IsObject(nb) && cJSON_IsObject(node->child)) {
            a = na;
            b = nb;
            node = node->child;
            continue;
        }
        char w[64];
        words(w, sizeof w, k);
        if (cJSON_IsArray(na) && cJSON_IsArray(nb)) {
            list_label(k, na, nb, out, n);
        } else if (!na) {
            snprintf(out, n, "Add %s", w);
        } else if (!nb) {
            snprintf(out, n, "Remove %s", w);
        } else if (parent) {
            char p[64];
            words(p, sizeof p, parent);
            snprintf(out, n, "Set %s %s", p, w);
        } else {
            snprintf(out, n, "Set %s", w);
        }
        cJSON_Delete(d);
        capital(out);
        return;
    }
    if (key && node != d) {
        char w[64];
        words(w, sizeof w, key);
        snprintf(out, n, "Edit %s", w);
    }
    cJSON_Delete(d);
    capital(out);
}
