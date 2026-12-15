#include "app/a11y_json.h"

#include <cJSON.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ revisions */

#define REV_SLOTS (2 * HEM_A11Y_MAX_NODES)

typedef struct RevMap {
    uint64_t key[REV_SLOTS]; /* node id, 0 for a free slot */
    uint64_t sig[REV_SLOTS]; /* a hash of what the node says */
    uint64_t rev[REV_SLOTS]; /* the revision at which it last changed */
} RevMap;

struct HemA11yRevs {
    RevMap *cur, *spare;
    uint64_t revision;
    uint64_t removed_id[HEM_A11Y_REVS_REMOVED];
    uint64_t removed_rev[HEM_A11Y_REVS_REMOVED];
    int n_removed, next_removed;
    uint64_t removed_floor; /* removals at or before this revision may be forgotten */
};

static uint64_t fnv(uint64_t h, const void *p, size_t n) {
    const unsigned char *b = (const unsigned char *)p;
    for (size_t i = 0; i < n; ++i) {
        h ^= b[i];
        h *= 1099511628211ull;
    }
    return h;
}

static uint64_t fnv_str(uint64_t h, const char *s) {
    return fnv(h, s, strlen(s)) * 31u + 7u;
}

/* a coordinate in whole pixels, bounded so the conversion is defined */
static long px(float v) {
    const double d = (double)v;
    if (!(d > -1e7)) {
        return -10000000L;
    }
    if (d > 1e7) {
        return 10000000L;
    }
    return (long)floor(d + 0.5);
}

static uint64_t node_sig(const HemA11yNode *o) {
    uint64_t h = 1469598103934665603ull;
    const int role = (int)o->role;
    h = fnv(h, &role, sizeof role);
    h = fnv(h, &o->parent, sizeof o->parent);
    h = fnv_str(h, o->name);
    h = fnv_str(h, o->value);
    h = fnv_str(h, o->description);
    const int st[9] = {o->toggled, o->expanded, o->selected,     o->disabled, o->modal,
                       o->live,    o->focused,  (int)o->actions, o->has_num};
    h = fnv(h, st, sizeof st);
    const long r[4] = {px(o->x), px(o->y), px(o->w), px(o->h)};
    h = fnv(h, r, sizeof r);
    if (o->has_num) {
        const double v[4] = {o->num, o->num_min, o->num_max, o->num_step};
        h = fnv(h, v, sizeof v);
    }
    return h;
}

static int map_find(const RevMap *m, uint64_t id) {
    for (unsigned i = (unsigned)(id % REV_SLOTS), k = 0; k < REV_SLOTS;
         ++k, i = (i + 1) % REV_SLOTS) {
        if (m->key[i] == id) {
            return (int)i;
        }
        if (m->key[i] == 0) {
            return -1;
        }
    }
    return -1;
}

static void map_put(RevMap *m, uint64_t id, uint64_t sig, uint64_t rev) {
    for (unsigned i = (unsigned)(id % REV_SLOTS), k = 0; k < REV_SLOTS;
         ++k, i = (i + 1) % REV_SLOTS) {
        if (m->key[i] == 0 || m->key[i] == id) {
            m->key[i] = id;
            m->sig[i] = sig;
            m->rev[i] = rev;
            return;
        }
    }
}

HemA11yRevs *hem_a11y_revs_new(void) {
    HemA11yRevs *r = (HemA11yRevs *)calloc(1, sizeof *r);
    if (!r) {
        return NULL;
    }
    r->cur = (RevMap *)calloc(1, sizeof *r->cur);
    r->spare = (RevMap *)calloc(1, sizeof *r->spare);
    if (!r->cur || !r->spare) {
        hem_a11y_revs_free(r);
        return NULL;
    }
    return r;
}

void hem_a11y_revs_free(HemA11yRevs *r) {
    if (r) {
        free(r->cur);
        free(r->spare);
        free(r);
    }
}

static void removed_push(HemA11yRevs *r, uint64_t id, uint64_t rev) {
    const int at = r->next_removed;
    if (r->n_removed == HEM_A11Y_REVS_REMOVED) {
        /* the oldest is forgotten: a client asking from before it must read the tree again */
        r->removed_floor =
            r->removed_rev[at] > r->removed_floor ? r->removed_rev[at] : r->removed_floor;
    } else {
        r->n_removed++;
    }
    r->removed_id[at] = id;
    r->removed_rev[at] = rev;
    r->next_removed = (at + 1) % HEM_A11Y_REVS_REMOVED;
}

uint64_t hem_a11y_revs_update(HemA11yRevs *r, const HemA11yTree *t) {
    if (!r || !t) {
        return 0;
    }
    const uint64_t next = r->revision + 1;
    int changed = 0;
    RevMap *now = r->spare;
    memset(now->key, 0, sizeof now->key);
    for (int i = 0; i < t->n; ++i) {
        const HemA11yNode *o = &t->nodes[i];
        const uint64_t sig = node_sig(o);
        const int was = map_find(r->cur, o->id);
        uint64_t rev = next;
        if (was >= 0 && r->cur->sig[was] == sig) {
            rev = r->cur->rev[was];
        } else {
            changed = 1;
        }
        map_put(now, o->id, sig, rev);
    }
    for (unsigned i = 0; i < REV_SLOTS; ++i) {
        if (r->cur->key[i] != 0 && map_find(now, r->cur->key[i]) < 0) {
            removed_push(r, r->cur->key[i], next);
            changed = 1;
        }
    }
    r->spare = r->cur;
    r->cur = now;
    if (changed) {
        r->revision = next;
    }
    return r->revision;
}

uint64_t hem_a11y_revs_revision(const HemA11yRevs *r) {
    return r ? r->revision : 0;
}

uint64_t hem_a11y_revs_node(const HemA11yRevs *r, uint64_t id) {
    if (!r || id == 0) {
        return 0;
    }
    const int i = map_find(r->cur, id);
    return i >= 0 ? r->cur->rev[i] : 0;
}

/* ------------------------------------------------------------------ names */

void hem_a11y_json_id(uint64_t id, char *out, size_t size) {
    snprintf(out, size, "n%llx", (unsigned long long)id);
}

uint64_t hem_a11y_json_parse_id(const char *s) {
    if (!s || s[0] != 'n' || !s[1] || strlen(s) > 17) {
        return 0;
    }
    uint64_t v = 0;
    for (const char *p = s + 1; *p; ++p) {
        const int c = tolower((unsigned char)*p);
        int d;
        if (c >= '0' && c <= '9') {
            d = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            d = c - 'a' + 10;
        } else {
            return 0;
        }
        v = (v << 4) | (uint64_t)d;
    }
    return v;
}

static int same_text(const char *a, const char *b) {
    for (; *a && *b; ++a, ++b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
    }
    return *a == *b;
}

static int has_text(const char *hay, const char *needle) {
    const size_t n = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t k = 0;
        while (k < n && p[k] && tolower((unsigned char)p[k]) == tolower((unsigned char)needle[k])) {
            ++k;
        }
        if (k == n) {
            return 1;
        }
    }
    return 0;
}

int hem_a11y_json_filter(const char *name) {
    static const char *const names[] = {"visible", "all", "focused", "interactive",
                                        "changed_since"};
    for (int i = 0; name && i < (int)(sizeof names / sizeof names[0]); ++i) {
        if (strcmp(name, names[i]) == 0) {
            return i;
        }
    }
    return -1;
}

static const struct {
    unsigned bit;
    const char *name;
} k_actions[] = {
    {HEM_A11Y_ACT_FOCUS, "focus"},         {HEM_A11Y_ACT_CLICK, "click"},
    {HEM_A11Y_ACT_SET_VALUE, "set_value"}, {HEM_A11Y_ACT_INCREMENT, "increment"},
    {HEM_A11Y_ACT_DECREMENT, "decrement"}, {HEM_A11Y_ACT_EXPAND, "expand"},
    {HEM_A11Y_ACT_COLLAPSE, "collapse"},
};
#define N_ACTIONS ((int)(sizeof k_actions / sizeof k_actions[0]))

unsigned hem_a11y_json_action(const char *name) {
    if (!name) {
        return 0;
    }
    if (strcmp(name, "scroll_into_view") == 0) {
        return HEM_A11Y_ACT_FOCUS;
    }
    for (int i = 0; i < N_ACTIONS; ++i) {
        if (strcmp(name, k_actions[i].name) == 0) {
            return k_actions[i].bit;
        }
    }
    return 0;
}

int hem_a11y_json_secret(const HemA11yNode *n) {
    static const char *const words[] = {"password", "passphrase", "passcode", "token",
                                        "secret",   "api key",    "pin code"};
    if (!n || n->role != HEM_A11Y_TEXT_INPUT) {
        return 0;
    }
    for (size_t i = 0; i < sizeof words / sizeof words[0]; ++i) {
        if (has_text(n->name, words[i]) || has_text(n->description, words[i])) {
            return 1;
        }
    }
    return 0;
}

int hem_a11y_json_under(const HemA11yTree *t, uint64_t id, uint64_t top) {
    for (int guard = 0; id != 0 && guard <= HEM_A11Y_MAX_NODES; ++guard) {
        if (id == top) {
            return 1;
        }
        const HemA11yNode *n = hem_a11y_tree_find(t, id);
        id = n ? n->parent : 0;
    }
    return 0;
}

const HemA11yNode *hem_a11y_json_modal(const HemA11yTree *t) {
    const HemA11yNode *m = NULL;
    for (int i = 0; i < t->n; ++i) {
        if (t->nodes[i].modal && t->nodes[i].role == HEM_A11Y_DIALOG) {
            m = &t->nodes[i];
        }
    }
    return m;
}

static int is_container(HemA11yRole r) {
    return r == HEM_A11Y_PANE || r == HEM_A11Y_DIALOG || r == HEM_A11Y_MENU_BAR ||
           r == HEM_A11Y_MENU || r == HEM_A11Y_TABLE || r == HEM_A11Y_RADIO_GROUP;
}

uint64_t hem_a11y_json_root(const HemA11yTree *t, const char *root) {
    if (!t || t->n == 0) {
        return 0;
    }
    if (!root || !root[0] || same_text(root, "window")) {
        return HEM_A11Y_ROOT_ID;
    }
    const uint64_t id = hem_a11y_json_parse_id(root);
    if (id && hem_a11y_tree_find(t, id)) {
        return id;
    }
    if (same_text(root, "sheet") || same_text(root, "dialog")) {
        const HemA11yNode *m = hem_a11y_json_modal(t);
        return m ? m->id : 0;
    }
    if (same_text(root, "menu") || same_text(root, "menus")) {
        for (int i = 0; i < t->n; ++i) {
            if (t->nodes[i].role == HEM_A11Y_MENU_BAR) {
                return t->nodes[i].id;
            }
        }
        root = "Menu"; /* the menus are the system's (macOS): an open menu's pane, if any */
    }
    static const char *const alias[][2] = {
        {"view", "Working area"}, {"top", "Top bar"},     {"status", "Top bar"},
        {"agent", "Agent link"},  {"welcome", "Welcome"},
    };
    for (size_t i = 0; i < sizeof alias / sizeof alias[0]; ++i) {
        if (same_text(root, alias[i][0])) {
            root = alias[i][1];
            break;
        }
    }
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < t->n; ++i) {
            const HemA11yNode *o = &t->nodes[i];
            if ((pass == 1 || is_container(o->role)) && same_text(o->name, root)) {
                return o->id;
            }
        }
    }
    return 0;
}

void hem_a11y_json_defaults(HemA11yJsonOpts *o) {
    memset(o, 0, sizeof *o);
    o->filter = HEM_A11Y_FILTER_VISIBLE;
    o->max_depth = HEM_A11Y_JSON_DEPTH;
    o->max_nodes = HEM_A11Y_JSON_NODES;
    o->scale = 1.0f;
    o->window = -1;
}

/* ------------------------------------------------------------------ JSON */

typedef struct Ctx {
    const HemA11yTree *t;
    const HemA11yRevs *revs;
    const HemA11yJsonOpts *o;
    float scale;
    int *parent;          /* index of each node's parent, -1 for none */
    int *first, *next;    /* children, in order */
    unsigned char *vis;   /* on screen */
    unsigned char *shown; /* in the answer (tree filters) */
} Ctx;

static int contains_secret(const Ctx *c, const char *s) {
    for (int i = 0; i < HEM_A11Y_JSON_MAX_SECRETS; ++i) {
        const char *k = c->o->secrets[i];
        if (k && strlen(k) >= 4 && strstr(s, k)) {
            return 1;
        }
    }
    return 0;
}

/* Add `s` cut to at most `max` bytes on a character boundary (an ellipsis marks the cut); 1
 * when it was cut. Text that holds a secret is replaced. */
static int add_text(const Ctx *c, cJSON *obj, const char *key, const char *s, size_t max) {
    if (!s || !s[0]) {
        return 0;
    }
    if (contains_secret(c, s)) {
        cJSON_AddStringToObject(obj, key, "(hidden)");
        return 0;
    }
    const size_t n = strlen(s);
    if (n <= max) {
        cJSON_AddStringToObject(obj, key, s);
        return 0;
    }
    size_t k = max;
    while (k > 0 && ((unsigned char)s[k] & 0xC0u) == 0x80u) {
        --k; /* not inside a UTF-8 sequence */
    }
    char buf[400];
    if (k > sizeof buf - 4) {
        k = sizeof buf - 4;
        while (k > 0 && ((unsigned char)s[k] & 0xC0u) == 0x80u) {
            --k;
        }
    }
    memcpy(buf, s, k);
    memcpy(buf + k, "\xe2\x80\xa6", 4); /* the ellipsis and the terminator */
    cJSON_AddStringToObject(obj, key, buf);
    return 1;
}

static void add_num(cJSON *obj, const char *key, double v) {
    if (isfinite(v)) {
        cJSON_AddNumberToObject(obj, key, v);
    }
}

static void role_name(HemA11yRole role, char *out, size_t size) {
    snprintf(out, size, "%s", hem_a11y_role_name(role));
    for (char *p = out; *p; ++p) {
        *p = *p == ' ' ? '_' : *p;
    }
}

static cJSON *node_obj(const Ctx *c, const HemA11yNode *n, int visible) {
    cJSON *o = cJSON_CreateObject();
    char buf[32];
    hem_a11y_json_id(n->id, buf, sizeof buf);
    cJSON_AddStringToObject(o, "id", buf);
    role_name(n->role, buf, sizeof buf);
    cJSON_AddStringToObject(o, "role", buf);
    add_text(c, o, "name", n->name, sizeof n->name);
    const int secret = hem_a11y_json_secret(n);
    if (secret) {
        cJSON_AddBoolToObject(o, "redacted", 1);
    } else {
        add_text(c, o, "value", n->value, sizeof n->value);
        if (n->has_num) {
            cJSON *num = cJSON_AddObjectToObject(o, "number");
            add_num(num, "value", n->num);
            add_num(num, "min", n->num_min);
            add_num(num, "max", n->num_max);
            if (n->num_step > 0.0) {
                add_num(num, "step", n->num_step);
            }
        }
    }
    const size_t dmax = c->o->include_text ? sizeof n->description : HEM_A11Y_JSON_SHORT_TEXT;
    if (add_text(c, o, "description", n->description, dmax)) {
        cJSON_AddBoolToObject(o, "description_cut", 1);
    }
    cJSON *st = cJSON_CreateArray();
    const char *flags[10];
    int nf = 0;
    if (n->focused || c->t->focus == n->id) {
        flags[nf++] = "focused";
    }
    if (n->selected) {
        flags[nf++] = "selected";
    }
    if (n->toggled >= 0) {
        flags[nf++] = n->toggled ? "checked" : "unchecked";
    }
    if (n->expanded >= 0) {
        flags[nf++] = n->expanded ? "expanded" : "collapsed";
    }
    if (n->disabled) {
        flags[nf++] = "disabled";
    }
    if (n->modal) {
        flags[nf++] = "modal";
    }
    if (!visible) {
        flags[nf++] = "offscreen";
    }
    if (n->live) {
        flags[nf++] = n->live == HEM_A11Y_LIVE_ASSERTIVE ? "live_assertive" : "live_polite";
    }
    for (int i = 0; i < nf; ++i) {
        cJSON_AddItemToArray(st, cJSON_CreateString(flags[i]));
    }
    if (nf > 0) {
        cJSON_AddItemToObject(o, "states", st);
    } else {
        cJSON_Delete(st);
    }
    if (n->actions && !n->disabled) {
        cJSON *acts = cJSON_AddArrayToObject(o, "actions");
        for (int i = 0; i < N_ACTIONS; ++i) {
            if (n->actions & k_actions[i].bit) {
                cJSON_AddItemToArray(acts, cJSON_CreateString(k_actions[i].name));
            }
        }
        if ((n->actions & HEM_A11Y_ACT_FOCUS) && n->ring && n->ring_index > 0) {
            cJSON_AddItemToArray(acts, cJSON_CreateString("scroll_into_view"));
        }
    }
    const float s = c->scale;
    const double b[4] = {(double)px(n->x / s), (double)px(n->y / s), (double)px(n->w / s),
                         (double)px(n->h / s)};
    cJSON_AddItemToObject(o, "bounds", cJSON_CreateDoubleArray(b, 4));
    const uint64_t rev = hem_a11y_revs_node(c->revs, n->id);
    if (rev) {
        cJSON_AddNumberToObject(o, "rev", (double)rev);
    }
    return o;
}

static int rects_meet(const HemA11yNode *a, float x, float y, float w, float h) {
    return a->x < x + w && x < a->x + a->w + 0.5f && a->y < y + h && y < a->y + a->h + 0.5f;
}

/* Parents, children and what is on screen. 0, or -1 when out of memory. */
static int ctx_init(Ctx *c, const HemA11yTree *t, const HemA11yRevs *revs,
                    const HemA11yJsonOpts *o) {
    memset(c, 0, sizeof *c);
    c->t = t;
    c->revs = revs;
    c->o = o;
    c->scale = o->scale > 0.0f && isfinite(o->scale) ? o->scale : 1.0f;
    const size_t n = (size_t)(t->n > 0 ? t->n : 1);
    c->parent = (int *)malloc(n * sizeof *c->parent);
    c->first = (int *)malloc(n * sizeof *c->first);
    c->next = (int *)malloc(n * sizeof *c->next);
    int *last = (int *)malloc(n * sizeof *last);
    int *pane = (int *)malloc(n * sizeof *pane);
    c->vis = (unsigned char *)calloc(n, 1);
    c->shown = (unsigned char *)calloc(n, 1);
    if (!c->parent || !c->first || !c->next || !last || !pane || !c->vis || !c->shown) {
        free(last);
        free(pane);
        return -1;
    }
    const HemA11yNode *root = &t->nodes[0];
    for (int i = 0; i < t->n; ++i) {
        const HemA11yNode *o2 = &t->nodes[i];
        const HemA11yNode *p = i > 0 ? hem_a11y_tree_find(t, o2->parent) : NULL;
        int pi = p ? (int)(p - t->nodes) : (i > 0 ? 0 : -1);
        if (pi >= i) {
            pi = 0; /* a parent always comes first; anything else hangs off the window */
        }
        c->parent[i] = pi;
        c->first[i] = c->next[i] = last[i] = -1;
        if (pi >= 0) {
            if (c->first[pi] < 0) {
                c->first[pi] = i;
            } else {
                c->next[last[pi]] = i;
            }
            last[pi] = i;
        }
        /* on screen: in the window and in the panel it belongs to */
        const int boxed = o2->role == HEM_A11Y_PANE || o2->role == HEM_A11Y_DIALOG || pi < 0;
        if (pi < 0) {
            c->vis[i] = 1;
            pane[i] = i;
        } else {
            const HemA11yNode *pn = &t->nodes[pane[pi]];
            c->vis[i] = c->vis[pi] && rects_meet(o2, 0.0f, 0.0f, root->w, root->h) &&
                        (pane[pi] == 0 || rects_meet(o2, pn->x, pn->y, pn->w, pn->h));
            pane[i] = boxed ? i : pane[pi];
        }
    }
    free(last);
    free(pane);
    return 0;
}

static void ctx_free(Ctx *c) {
    free(c->parent);
    free(c->first);
    free(c->next);
    free(c->vis);
    free(c->shown);
}

static int passes(const Ctx *c, int i) {
    return c->o->filter == HEM_A11Y_FILTER_ALL || c->vis[i];
}

static cJSON *emit(const Ctx *c, int i) {
    const HemA11yNode *n = &c->t->nodes[i];
    cJSON *o = node_obj(c, n, c->vis[i]);
    cJSON *kids = cJSON_CreateArray();
    int more = 0, any = 0;
    for (int k = c->first[i]; k >= 0; k = c->next[k]) {
        if (!passes(c, k)) {
            continue;
        }
        if (c->shown[k]) {
            cJSON_AddItemToArray(kids, emit(c, k));
            any = 1;
        } else {
            ++more;
        }
    }
    if (any) {
        cJSON_AddItemToObject(o, "children", kids);
    } else {
        cJSON_Delete(kids);
    }
    if (more) {
        cJSON_AddNumberToObject(o, "more", more);
    }
    return o;
}

static int clampi(int v, int def, int lo, int hi) {
    v = v == 0 ? def : v;
    return v < lo ? lo : (v > hi ? hi : v);
}

/* the names of the nodes above `i` (below the window), "Simulation > Display" */
static void path_of(const Ctx *c, int i, char *out, size_t size) {
    int chain[HEM_A11Y_MAX_DEPTH + 2];
    int n = 0;
    for (int p = c->parent[i]; p > 0 && n < (int)(sizeof chain / sizeof chain[0]);
         p = c->parent[p]) {
        chain[n++] = p;
    }
    size_t at = 0;
    out[0] = '\0';
    for (int k = n - 1; k >= 0 && at + 1 < size; --k) {
        const char *nm = c->t->nodes[chain[k]].name;
        const int w = snprintf(out + at, size - at, "%s%s", at ? " > " : "", nm[0] ? nm : "?");
        at = w < 0 ? size : at + (size_t)w;
    }
    if (at >= size && size > 4) {
        memcpy(out + size - 4, "\xe2\x80\xa6", 4);
    }
}

static int tree_answer(const Ctx *c, int r, int max_depth, int max_nodes, cJSON *res) {
    const int n = c->t->n;
    int *queue = (int *)malloc((size_t)n * sizeof *queue);
    int *depth = (int *)malloc((size_t)n * sizeof *depth);
    if (!queue || !depth) {
        free(queue);
        free(depth);
        return -1;
    }
    unsigned char *shown = c->shown;
    int head = 0, tail = 0, count = 1, cut_depth = 0, cut_nodes = 0;
    shown[r] = 1;
    depth[r] = 0;
    queue[tail++] = r;
    while (head < tail) {
        const int i = queue[head++];
        for (int k = c->first[i]; k >= 0; k = c->next[k]) {
            if (!passes(c, k)) {
                continue;
            }
            if (depth[i] >= max_depth) {
                cut_depth = 1;
            } else if (count >= max_nodes) {
                cut_nodes = 1;
            } else {
                shown[k] = 1;
                depth[k] = depth[i] + 1;
                queue[tail++] = k;
                ++count;
            }
        }
    }
    /* how many there are in all under the root */
    int total = 0;
    head = tail = 0;
    queue[tail++] = r;
    while (head < tail) {
        const int i = queue[head++];
        ++total;
        for (int k = c->first[i]; k >= 0; k = c->next[k]) {
            if (passes(c, k) && tail < n) {
                queue[tail++] = k;
            }
        }
    }
    free(queue);
    free(depth);
    cJSON_AddItemToObject(res, "tree", emit(c, r));
    cJSON_AddNumberToObject(res, "shown", count);
    cJSON_AddNumberToObject(res, "total", total);
    cJSON_AddBoolToObject(res, "truncated", count < total);
    if (count < total) {
        char hint[320];
        snprintf(hint, sizeof hint,
                 "Cut at %s. A node with \"more\" has that many children not shown: call again "
                 "with root set to its id, or raise max_depth (now %d, at most %d) or max_nodes "
                 "(now %d, at most %d).",
                 cut_depth && cut_nodes ? "max_depth and max_nodes"
                 : cut_depth            ? "max_depth"
                                        : "max_nodes",
                 max_depth, HEM_A11Y_JSON_DEPTH_MAX, max_nodes, HEM_A11Y_JSON_NODES_MAX);
        cJSON_AddStringToObject(res, "hint", hint);
    }
    return 0;
}

static int in_subtree(const Ctx *c, int i, int r) {
    for (int guard = 0; i >= 0 && guard <= HEM_A11Y_MAX_NODES; ++guard) {
        if (i == r) {
            return 1;
        }
        i = c->parent[i];
    }
    return 0;
}

static int listed(const Ctx *c, int i, int r) {
    const HemA11yNode *n = &c->t->nodes[i];
    switch (c->o->filter) {
    case HEM_A11Y_FILTER_INTERACTIVE:
        return n->actions != 0 && in_subtree(c, i, r);
    case HEM_A11Y_FILTER_CHANGED:
        return hem_a11y_revs_node(c->revs, n->id) > c->o->since && in_subtree(c, i, r);
    default:
        return 0;
    }
}

static void list_entry(const Ctx *c, cJSON *arr, int i) {
    cJSON *e = node_obj(c, &c->t->nodes[i], c->vis[i]);
    if (c->parent[i] >= 0) {
        char buf[32];
        hem_a11y_json_id(c->t->nodes[c->parent[i]].id, buf, sizeof buf);
        cJSON_AddStringToObject(e, "parent", buf);
    }
    char path[HEM_A11Y_JSON_PATH];
    path_of(c, i, path, sizeof path);
    add_text(c, e, "path", path, sizeof path);
    cJSON_AddItemToArray(arr, e);
}

static void list_answer(const Ctx *c, int r, int max_nodes, cJSON *res) {
    cJSON *arr = cJSON_AddArrayToObject(res, "nodes");
    const HemA11yTree *t = c->t;
    long long total = 0, shown = 0;
    const long long from = c->o->cursor > 0 ? c->o->cursor : 0;
    if (c->o->filter == HEM_A11Y_FILTER_FOCUSED) {
        const HemA11yNode *f = hem_a11y_tree_find(t, t->focus);
        int chain[HEM_A11Y_MAX_DEPTH + 2];
        int k = 0;
        for (int i = f ? (int)(f - t->nodes) : -1;
             i >= 0 && k < (int)(sizeof chain / sizeof *chain); i = c->parent[i]) {
            chain[k++] = i;
            if (i == r) {
                break;
            }
        }
        if (k > 0 && chain[k - 1] == r) {
            for (int j = k - 1; j >= 0; --j) {
                list_entry(c, arr, chain[j]);
            }
            total = shown = k;
        }
    } else {
        for (int i = 0; i < t->n; ++i) {
            if (!listed(c, i, r)) {
                continue;
            }
            if (total >= from && shown < max_nodes) {
                list_entry(c, arr, i);
                ++shown;
            }
            ++total;
        }
    }
    cJSON_AddNumberToObject(res, "shown", (double)shown);
    cJSON_AddNumberToObject(res, "total", (double)total);
    const long long next = from + shown;
    cJSON_AddBoolToObject(res, "truncated", next < total);
    if (next < total) {
        char buf[32];
        snprintf(buf, sizeof buf, "%lld", next);
        cJSON_AddStringToObject(res, "next_cursor", buf);
        cJSON_AddStringToObject(res, "hint",
                                "More entries: call again with cursor set to "
                                "next_cursor.");
    }
    if (c->o->filter == HEM_A11Y_FILTER_CHANGED) {
        const HemA11yRevs *rv = c->revs;
        cJSON *gone = cJSON_AddArrayToObject(res, "removed");
        for (int k = 0; rv && k < rv->n_removed; ++k) {
            if (rv->removed_rev[k] > c->o->since && !hem_a11y_tree_find(t, rv->removed_id[k])) {
                char buf[32];
                hem_a11y_json_id(rv->removed_id[k], buf, sizeof buf);
                cJSON_AddItemToArray(gone, cJSON_CreateString(buf));
            }
        }
        /* removals older than the memory: the client should read the whole tree again */
        cJSON_AddBoolToObject(res, "removed_complete", !rv || c->o->since >= rv->removed_floor);
    }
}

cJSON *hem_a11y_tree_json(const HemA11yTree *t, const HemA11yRevs *revs, const HemA11yJsonOpts *o,
                          char *err, size_t err_size) {
    HemA11yJsonOpts def;
    if (!o) {
        hem_a11y_json_defaults(&def);
        o = &def;
    }
    if (!t || t->n == 0) {
        snprintf(err, err_size, "no accessibility tree yet");
        return NULL;
    }
    const uint64_t root_id = o->root ? o->root : HEM_A11Y_ROOT_ID;
    const HemA11yNode *rn = hem_a11y_tree_find(t, root_id);
    if (!rn) {
        snprintf(err, err_size, "no node with that id in the tree now (a stale id?)");
        return NULL;
    }
    Ctx c;
    if (ctx_init(&c, t, revs, o) != 0) {
        ctx_free(&c);
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    const int r = (int)(rn - t->nodes);
    const int max_depth = clampi(o->max_depth, HEM_A11Y_JSON_DEPTH, 1, HEM_A11Y_JSON_DEPTH_MAX);
    const int max_nodes = clampi(o->max_nodes, HEM_A11Y_JSON_NODES, 1, HEM_A11Y_JSON_NODES_MAX);
    cJSON *res = cJSON_CreateObject();
    cJSON_AddNumberToObject(res, "revision", (double)hem_a11y_revs_revision(revs));
    if (o->window >= 0) {
        cJSON_AddNumberToObject(res, "window", o->window);
    } else {
        cJSON_AddStringToObject(res, "window", "main");
    }
    {
        const HemA11yNode *w = &t->nodes[0];
        add_text(&c, res, "title", w->name, sizeof w->name);
        const double size[2] = {(double)px(w->w / c.scale), (double)px(w->h / c.scale)};
        cJSON_AddItemToObject(res, "size", cJSON_CreateDoubleArray(size, 2));
    }
    static const char *const fnames[] = {"visible", "all", "focused", "interactive",
                                         "changed_since"};
    const int f = o->filter >= 0 && o->filter <= HEM_A11Y_FILTER_CHANGED ? o->filter : 0;
    cJSON_AddStringToObject(res, "filter", fnames[f]);
    char buf[32];
    hem_a11y_json_id(root_id, buf, sizeof buf);
    cJSON_AddStringToObject(res, "root", buf);
    hem_a11y_json_id(t->focus, buf, sizeof buf);
    cJSON_AddStringToObject(res, "focus", buf);
    {
        const HemA11yNode *m = hem_a11y_json_modal(t);
        if (m) {
            hem_a11y_json_id(m->id, buf, sizeof buf);
            cJSON_AddStringToObject(res, "dialog", buf);
        }
    }
    if (f == HEM_A11Y_FILTER_CHANGED) {
        cJSON_AddNumberToObject(res, "since", (double)o->since);
    }
    int rc = 0;
    if (f == HEM_A11Y_FILTER_VISIBLE || f == HEM_A11Y_FILTER_ALL) {
        rc = tree_answer(&c, r, max_depth, max_nodes, res);
    } else {
        list_answer(&c, r, max_nodes, res);
    }
    ctx_free(&c);
    if (rc != 0) {
        cJSON_Delete(res);
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    return res;
}

cJSON *hem_a11y_node_json(const HemA11yTree *t, const HemA11yNode *n, const HemA11yRevs *revs,
                          const HemA11yJsonOpts *o) {
    HemA11yJsonOpts def;
    if (!o) {
        hem_a11y_json_defaults(&def);
        o = &def;
    }
    if (!t || !n || t->n == 0) {
        return NULL;
    }
    Ctx c;
    if (ctx_init(&c, t, revs, o) != 0) {
        ctx_free(&c);
        return NULL;
    }
    const int i = (int)(n - t->nodes);
    cJSON *e = cJSON_CreateArray();
    list_entry(&c, e, i >= 0 && i < t->n ? i : 0);
    cJSON *one = cJSON_DetachItemFromArray(e, 0);
    cJSON_Delete(e);
    ctx_free(&c);
    return one;
}
