#include "app/a11y_tree.h"

#include "platform/thread.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_text(char *dst, size_t n, const char *src) {
    if (n == 0) {
        return;
    }
    snprintf(dst, n, "%s", src ? src : "");
}

static uint64_t fnv(uint64_t h, const void *p, size_t n) {
    const unsigned char *b = (const unsigned char *)p;
    for (size_t i = 0; i < n; ++i) {
        h ^= b[i];
        h *= 1099511628211ull;
    }
    return h;
}

static uint64_t fnv_str(uint64_t h, const char *s) {
    return fnv(h, s ? s : "", s ? strlen(s) : 0) * 31u + 7u;
}

static void index_put(HemA11yTree *t, uint64_t id, int at);

void hem_a11y_tree_begin(HemA11yTree *t, const char *title, float w, float h) {
    t->n = 0;
    t->dropped = 0;
    t->depth = 0;
    t->focus = HEM_A11Y_ROOT_ID;
    memset(t->idx_key, 0, sizeof t->idx_key);
    memset(t->occ_key, 0, sizeof t->occ_key);
    index_put(t, HEM_A11Y_ROOT_ID, 0);
    HemA11yNode *root = &t->nodes[t->n++];
    memset(root, 0, sizeof *root);
    root->id = HEM_A11Y_ROOT_ID;
    root->parent = 0;
    root->role = HEM_A11Y_WINDOW;
    copy_text(root->name, sizeof root->name, title);
    root->toggled = -1;
    root->expanded = -1;
    root->w = w;
    root->h = h;
    t->stack[t->depth++] = HEM_A11Y_ROOT_ID;
}

uint64_t hem_a11y_tree_parent(const HemA11yTree *t) {
    return t->depth > 0 ? t->stack[t->depth - 1] : HEM_A11Y_ROOT_ID;
}

#define SLOTS (2 * HEM_A11Y_MAX_NODES)

static int index_get(const HemA11yTree *t, uint64_t id) {
    for (unsigned i = (unsigned)(id % SLOTS), k = 0; k < SLOTS; ++k, i = (i + 1) % SLOTS) {
        if (t->idx_key[i] == id) {
            return t->idx_val[i] - 1;
        }
        if (t->idx_key[i] == 0) {
            return -1;
        }
    }
    return -1;
}

static void index_put(HemA11yTree *t, uint64_t id, int at) {
    for (unsigned i = (unsigned)(id % SLOTS), k = 0; k < SLOTS; ++k, i = (i + 1) % SLOTS) {
        if (t->idx_key[i] == 0 || t->idx_key[i] == id) {
            t->idx_key[i] = id;
            t->idx_val[i] = at + 1;
            return;
        }
    }
}

/* how many nodes with this (parent, role, name) key came before, counting this one */
static int occurrence(HemA11yTree *t, uint64_t key) {
    key = key ? key : 1;
    for (unsigned i = (unsigned)(key % SLOTS), k = 0; k < SLOTS; ++k, i = (i + 1) % SLOTS) {
        if (t->occ_key[i] == key) {
            return t->occ_val[i]++;
        }
        if (t->occ_key[i] == 0) {
            t->occ_key[i] = key;
            t->occ_val[i] = 1;
            return 0;
        }
    }
    return 0;
}

HemA11yNode *hem_a11y_tree_add(HemA11yTree *t, HemA11yRole role, const char *name, float x, float y,
                               float w, float h) {
    if (t->n >= HEM_A11Y_MAX_NODES) {
        t->dropped++;
        return NULL;
    }
    const uint64_t parent = hem_a11y_tree_parent(t);
    char nm[96];
    copy_text(nm, sizeof nm, name);
    uint64_t key = 1469598103934665603ull;
    key = fnv(key, &parent, sizeof parent);
    key = fnv(key, &role, sizeof role);
    key = fnv_str(key, nm);
    const int k = occurrence(t, key);
    uint64_t id = fnv(key, &k, sizeof k);
    if (id <= HEM_A11Y_ROOT_ID) {
        id += 2;
    }
    while (index_get(t, id) >= 0) { /* a hash collision: the next free id */
        ++id;
    }
    index_put(t, id, t->n);
    HemA11yNode *n = &t->nodes[t->n++];
    memset(n, 0, sizeof *n);
    n->id = id;
    n->parent = parent;
    n->role = role;
    memcpy(n->name, nm, sizeof nm);
    n->toggled = -1;
    n->expanded = -1;
    n->x = x;
    n->y = y;
    n->w = w;
    n->h = h;
    return n;
}

HemA11yNode *hem_a11y_tree_open(HemA11yTree *t, HemA11yRole role, const char *name, float x,
                                float y, float w, float h) {
    HemA11yNode *n = hem_a11y_tree_add(t, role, name, x, y, w, h);
    if (n && t->depth < HEM_A11Y_MAX_DEPTH) {
        t->stack[t->depth++] = n->id;
    }
    return n;
}

void hem_a11y_tree_close(HemA11yTree *t) {
    if (t->depth > 1) {
        t->depth--;
    }
}

void hem_a11y_tree_end(HemA11yTree *t) {
    t->focus = HEM_A11Y_ROOT_ID;
    for (int i = 0; i < t->n; ++i) {
        if (t->nodes[i].focused) {
            t->focus = t->nodes[i].id;
        }
    }
    t->depth = 1;
}

const HemA11yNode *hem_a11y_tree_find(const HemA11yTree *t, uint64_t id) {
    const int i = id ? index_get(t, id) : -1;
    return i >= 0 && i < t->n ? &t->nodes[i] : NULL;
}

HemA11yNode *hem_a11y_tree_find_mut(HemA11yTree *t, uint64_t id) {
    return (HemA11yNode *)hem_a11y_tree_find(t, id);
}

int hem_a11y_tree_focus_order(const HemA11yTree *t, const void *ring, uint64_t *ids, int max) {
    int n = 0;
    /* ring indices are 1..N in drawing order, so the nodes come in that order already;
     * sort anyway, for nodes added out of order */
    int best_prev = 0;
    for (;;) {
        int best = 0;
        uint64_t best_id = 0;
        for (int i = 0; i < t->n; ++i) {
            const HemA11yNode *o = &t->nodes[i];
            if (o->ring == ring && o->ring_index > best_prev &&
                (best == 0 || o->ring_index < best)) {
                best = o->ring_index;
                best_id = o->id;
            }
        }
        if (best == 0) {
            break;
        }
        if (n < max) {
            ids[n] = best_id;
        }
        ++n;
        best_prev = best;
    }
    return n < max ? n : max;
}

uint64_t hem_a11y_tree_hash(const HemA11yTree *t) {
    uint64_t h = 1469598103934665603ull;
    h = fnv(h, &t->focus, sizeof t->focus);
    for (int i = 0; i < t->n; ++i) {
        const HemA11yNode *o = &t->nodes[i];
        h = fnv(h, &o->id, sizeof o->id);
        h = fnv(h, &o->parent, sizeof o->parent);
        h = fnv_str(h, o->name);
        h = fnv_str(h, o->value);
        h = fnv_str(h, o->description);
        const int st[8] = {o->toggled, o->expanded, o->selected, o->disabled,
                           o->modal,   o->caret,    o->anchor,   o->has_selection};
        h = fnv(h, st, sizeof st);
        const float r[4] = {o->x, o->y, o->w, o->h};
        h = fnv(h, r, sizeof r);
        if (o->has_num) {
            h = fnv(h, &o->num, sizeof o->num);
        }
    }
    return h;
}

const char *hem_a11y_role_name(HemA11yRole role) {
    static const char *const names[HEM_A11Y_ROLE_COUNT] = {"window",
                                                           "pane",
                                                           "dialog",
                                                           "button",
                                                           "switch",
                                                           "radio group",
                                                           "radio button",
                                                           "text",
                                                           "combo box",
                                                           "tree item",
                                                           "link",
                                                           "label",
                                                           "status",
                                                           "heading",
                                                           "image",
                                                           "slider",
                                                           "menu bar",
                                                           "menu",
                                                           "menu item",
                                                           "check menu item",
                                                           "radio menu item",
                                                           "tab",
                                                           "table",
                                                           "row",
                                                           "cell",
                                                           "column header"};
    return (int)role >= 0 && role < HEM_A11Y_ROLE_COUNT ? names[role] : "?";
}

/* ------------------------------------------------------------------ actions and publishing */

/* One hub per OS window: the tree its adapter reads and the actions its screen reader asked
 * for. The main window's is static (made on first use, from the UI thread, before any adapter
 * exists); view windows make theirs when they open. */
struct HemA11yHub {
    HemMutex lock;
    HemA11yAction queue[HEM_A11Y_MAX_ACTIONS];
    int queued;
    HemA11yTree *published;
};

static HemA11yHub g_main;
static int g_main_ready;

HemA11yHub *hem_a11y_main_hub(void) {
    if (!g_main_ready) {
        hem_mutex_init(&g_main.lock);
        g_main_ready = 1;
    }
    return &g_main;
}

HemA11yHub *hem_a11y_hub_new(void) {
    HemA11yHub *h = (HemA11yHub *)calloc(1, sizeof *h);
    if (h) {
        hem_mutex_init(&h->lock);
    }
    return h;
}

void hem_a11y_hub_free(HemA11yHub *h) {
    if (h && h != &g_main) {
        hem_mutex_destroy(&h->lock);
        free(h->published);
        free(h);
    }
}

int hem_a11y_hub_push(HemA11yHub *h, const HemA11yAction *a) {
    h = h ? h : hem_a11y_main_hub();
    hem_mutex_lock(&h->lock);
    int rc = -1;
    if (h->queued < HEM_A11Y_MAX_ACTIONS) {
        h->queue[h->queued++] = *a;
        rc = 0;
    }
    hem_mutex_unlock(&h->lock);
    return rc;
}

int hem_a11y_hub_take(HemA11yHub *h, HemA11yAction *out, int max) {
    h = h ? h : hem_a11y_main_hub();
    hem_mutex_lock(&h->lock);
    const int n = h->queued < max ? h->queued : max;
    memcpy(out, h->queue, (size_t)n * sizeof *out);
    memmove(h->queue, h->queue + n, (size_t)(h->queued - n) * sizeof *h->queue);
    h->queued -= n;
    hem_mutex_unlock(&h->lock);
    return n;
}

void hem_a11y_hub_publish(HemA11yHub *h, const HemA11yTree *t) {
    h = h ? h : hem_a11y_main_hub();
    hem_mutex_lock(&h->lock);
    if (!h->published) {
        h->published = (HemA11yTree *)malloc(sizeof *h->published);
    }
    if (h->published) {
        memcpy(h->published, t, sizeof *t);
    }
    hem_mutex_unlock(&h->lock);
}

void *hem_a11y_hub_with(HemA11yHub *h, void *(*fn)(const HemA11yTree *t, void *arg), void *arg) {
    h = h ? h : hem_a11y_main_hub();
    hem_mutex_lock(&h->lock);
    void *r = h->published ? fn(h->published, arg) : NULL;
    hem_mutex_unlock(&h->lock);
    return r;
}

int hem_a11y_actions_push(const HemA11yAction *a) {
    return hem_a11y_hub_push(NULL, a);
}

int hem_a11y_actions_take(HemA11yAction *out, int max) {
    return hem_a11y_hub_take(NULL, out, max);
}

void hem_a11y_publish(const HemA11yTree *t) {
    hem_a11y_hub_publish(NULL, t);
}

void *hem_a11y_with_published(void *(*fn)(const HemA11yTree *t, void *arg), void *arg) {
    return hem_a11y_hub_with(NULL, fn, arg);
}
