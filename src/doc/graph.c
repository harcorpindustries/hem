/*
 * The dependency graph and the node-graph evaluator (doc/graph.h).
 */
#include "doc/graph.h"

#include "doc/doc.h"
#include "schema/options.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NAME_MAX_LEN 255

static int gerr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

/* ------------------------------------------------------------------ the graph */

typedef struct IntList {
    int *v;
    int n, cap;
} IntList;

static int list_push(IntList *l, int x) {
    if (l->n == l->cap) {
        const int cap = l->cap ? 2 * l->cap : 4;
        int *v = (int *)realloc(l->v, (size_t)cap * sizeof *v);
        if (!v) {
            return -1;
        }
        l->v = v;
        l->cap = cap;
    }
    l->v[l->n++] = x;
    return 0;
}

static int list_has(const IntList *l, int x) {
    for (int i = 0; i < l->n; ++i) {
        if (l->v[i] == x) {
            return 1;
        }
    }
    return 0;
}

struct HemGraph {
    int n, cap;
    char **names;
    IntList *in, *out; /* in[b] holds a for every edge a -> b; out[a] holds b */
    int *slots;        /* hash table of node indices, -1 empty */
    int n_slots;
};

static uint32_t hash(const char *s) {
    uint32_t h = 2166136261u; /* FNV-1a */
    for (; *s; ++s) {
        h = (h ^ (uint8_t)*s) * 16777619u;
    }
    return h;
}

static int rehash(HemGraph *g, int n_slots) {
    int *slots = (int *)malloc((size_t)n_slots * sizeof *slots);
    if (!slots) {
        return -1;
    }
    for (int i = 0; i < n_slots; ++i) {
        slots[i] = -1;
    }
    for (int i = 0; i < g->n; ++i) {
        uint32_t h = hash(g->names[i]) & (uint32_t)(n_slots - 1);
        while (slots[h] >= 0) {
            h = (h + 1) & (uint32_t)(n_slots - 1);
        }
        slots[h] = i;
    }
    free(g->slots);
    g->slots = slots;
    g->n_slots = n_slots;
    return 0;
}

HemGraph *hem_graph_new(void) {
    HemGraph *g = (HemGraph *)calloc(1, sizeof *g);
    if (g && rehash(g, 64) != 0) {
        free(g);
        g = NULL;
    }
    return g;
}

void hem_graph_free(HemGraph *g) {
    if (!g) {
        return;
    }
    for (int i = 0; i < g->n; ++i) {
        free(g->names[i]);
        free(g->in[i].v);
        free(g->out[i].v);
    }
    free(g->names);
    free(g->in);
    free(g->out);
    free(g->slots);
    free(g);
}

int hem_graph_find(const HemGraph *g, const char *id) {
    if (!g || !id) {
        return -1;
    }
    uint32_t h = hash(id) & (uint32_t)(g->n_slots - 1);
    while (g->slots[h] >= 0) {
        if (strcmp(g->names[g->slots[h]], id) == 0) {
            return g->slots[h];
        }
        h = (h + 1) & (uint32_t)(g->n_slots - 1);
    }
    return -1;
}

int hem_graph_node(HemGraph *g, const char *id) {
    if (!g || !id || !id[0] || strlen(id) > NAME_MAX_LEN) {
        return -1;
    }
    const int found = hem_graph_find(g, id);
    if (found >= 0) {
        return found;
    }
    if (g->n == g->cap) {
        const int cap = g->cap ? 2 * g->cap : 16;
        char **names = (char **)realloc(g->names, (size_t)cap * sizeof *names);
        if (!names) {
            return -1;
        }
        g->names = names;
        IntList *in = (IntList *)realloc(g->in, (size_t)cap * sizeof *in);
        if (!in) {
            return -1;
        }
        g->in = in;
        IntList *out = (IntList *)realloc(g->out, (size_t)cap * sizeof *out);
        if (!out) {
            return -1;
        }
        g->out = out;
        g->cap = cap;
    }
    const size_t len = strlen(id) + 1;
    char *name = (char *)malloc(len);
    if (!name) {
        return -1;
    }
    memcpy(name, id, len);
    const int i = g->n++;
    g->names[i] = name;
    memset(&g->in[i], 0, sizeof g->in[i]);
    memset(&g->out[i], 0, sizeof g->out[i]);
    if (2 * g->n > g->n_slots) {
        if (rehash(g, 2 * g->n_slots) != 0) {
            --g->n;
            free(name);
            return -1;
        }
    } else {
        uint32_t h = hash(id) & (uint32_t)(g->n_slots - 1);
        while (g->slots[h] >= 0) {
            h = (h + 1) & (uint32_t)(g->n_slots - 1);
        }
        g->slots[h] = i;
    }
    return i;
}

int hem_graph_count(const HemGraph *g) {
    return g ? g->n : 0;
}

const char *hem_graph_name(const HemGraph *g, int node) {
    return g && node >= 0 && node < g->n ? g->names[node] : NULL;
}

int hem_graph_edge(HemGraph *g, const char *from, const char *to) {
    const int a = hem_graph_node(g, from);
    const int b = a >= 0 ? hem_graph_node(g, to) : -1;
    if (a < 0 || b < 0) {
        return -1;
    }
    if (list_has(&g->out[a], b)) {
        return 0;
    }
    if (list_push(&g->out[a], b) != 0 || list_push(&g->in[b], a) != 0) {
        return -1;
    }
    return 0;
}

int hem_graph_input_count(const HemGraph *g, int node) {
    return g && node >= 0 && node < g->n ? g->in[node].n : 0;
}

int hem_graph_input(const HemGraph *g, int node, int i) {
    return g && node >= 0 && node < g->n && i >= 0 && i < g->in[node].n ? g->in[node].v[i] : -1;
}

/* Append " -> name" (or name first) to buf, truncating safely. */
static void append(char *buf, size_t size, size_t *len, const char *name, int first) {
    if (!buf || !size || *len >= size - 1) {
        return;
    }
    const int w = snprintf(buf + *len, size - *len, "%s%s", first ? "" : " -> ", name);
    if (w > 0) {
        *len += (size_t)w < size - *len ? (size_t)w : size - *len - 1;
    }
}

/* A cycle among the nodes left with remaining > 0 after Kahn's algorithm: every such node has
 * a predecessor among them, so walking predecessors must repeat. */
static void write_cycle(const HemGraph *g, const int *remaining, const char *in_set, char *buf,
                        size_t size) {
    if (!buf || !size) {
        return;
    }
    buf[0] = '\0';
    int start = -1;
    for (int i = 0; i < g->n && start < 0; ++i) {
        if (remaining[i] > 0 && (!in_set || in_set[i])) {
            start = i;
        }
    }
    if (start < 0) {
        return;
    }
    int *pos = (int *)malloc((size_t)g->n * sizeof *pos);
    int *walk = (int *)malloc(((size_t)g->n + 1) * sizeof *walk);
    if (!pos || !walk) {
        free(pos);
        free(walk);
        return;
    }
    for (int i = 0; i < g->n; ++i) {
        pos[i] = -1;
    }
    int len = 0, cur = start;
    while (pos[cur] < 0) {
        pos[cur] = len;
        walk[len++] = cur;
        int next = -1;
        for (int k = 0; k < g->in[cur].n && next < 0; ++k) {
            const int p = g->in[cur].v[k];
            if (remaining[p] > 0 && (!in_set || in_set[p])) {
                next = p;
            }
        }
        if (next < 0) {
            break; /* cannot happen: every remaining node has a remaining predecessor */
        }
        cur = next;
    }
    /* walk[pos[cur]..len-1] runs against the edges; print it forwards */
    size_t used = 0;
    const int from = pos[cur];
    for (int i = len - 1; i >= from; --i) {
        append(buf, size, &used, g->names[walk[i]], i == len - 1);
    }
    append(buf, size, &used, g->names[walk[len - 1]], 0);
    free(pos);
    free(walk);
}

/* Kahn's algorithm over the nodes with in_set[i] (all when NULL); writes the order and
 * returns how many were ordered; on a cycle writes it. */
static int kahn(const HemGraph *g, const char *in_set, int *order, char *cycle, size_t csize,
                int *ok) {
    int *remaining = (int *)calloc((size_t)(g->n ? g->n : 1), sizeof *remaining);
    int *queue = (int *)malloc((size_t)(g->n ? g->n : 1) * sizeof *queue);
    *ok = 0;
    if (!remaining || !queue) {
        free(remaining);
        free(queue);
        return -1;
    }
    int members = 0;
    for (int b = 0; b < g->n; ++b) {
        if (in_set && !in_set[b]) {
            continue;
        }
        ++members;
        for (int k = 0; k < g->in[b].n; ++k) {
            if (!in_set || in_set[g->in[b].v[k]]) {
                ++remaining[b];
            }
        }
    }
    int head = 0, tail = 0, count = 0;
    for (int i = 0; i < g->n; ++i) {
        if ((!in_set || in_set[i]) && remaining[i] == 0) {
            queue[tail++] = i;
        }
    }
    while (head < tail) {
        const int a = queue[head++];
        order[count++] = a;
        for (int k = 0; k < g->out[a].n; ++k) {
            const int b = g->out[a].v[k];
            if ((!in_set || in_set[b]) && --remaining[b] == 0) {
                queue[tail++] = b;
            }
        }
    }
    if (count == members) {
        *ok = 1;
    } else {
        write_cycle(g, remaining, in_set, cycle, csize);
    }
    free(remaining);
    free(queue);
    return count;
}

int hem_graph_order(const HemGraph *g, int *order, char *cycle, size_t cycle_size) {
    if (cycle && cycle_size) {
        cycle[0] = '\0';
    }
    if (!g) {
        return 0;
    }
    int ok;
    const int n = kahn(g, NULL, order, cycle, cycle_size, &ok);
    return n >= 0 && ok ? 0 : -1;
}

int hem_graph_downstream(const HemGraph *g, const int *dirty, int n_dirty, int *out, char *cycle,
                         size_t cycle_size) {
    if (cycle && cycle_size) {
        cycle[0] = '\0';
    }
    if (!g || g->n == 0) {
        return 0;
    }
    char *mark = (char *)calloc((size_t)g->n, 1);
    int *stack = (int *)malloc((size_t)g->n * sizeof *stack);
    if (!mark || !stack) {
        free(mark);
        free(stack);
        return -1;
    }
    int top = 0;
    for (int i = 0; i < n_dirty; ++i) {
        const int d = dirty[i];
        if (d >= 0 && d < g->n && !mark[d]) {
            mark[d] = 1;
            stack[top++] = d;
        }
    }
    while (top > 0) {
        const int a = stack[--top];
        for (int k = 0; k < g->out[a].n; ++k) {
            const int b = g->out[a].v[k];
            if (!mark[b]) {
                mark[b] = 1;
                stack[top++] = b;
            }
        }
    }
    int ok;
    const int n = kahn(g, mark, out, cycle, cycle_size, &ok);
    free(mark);
    free(stack);
    return n >= 0 && ok ? n : -1;
}

int hem_graph_dependants(const HemGraph *g, const char *id, int *out) {
    const int node = hem_graph_find(g, id);
    if (node < 0) {
        return 0;
    }
    const int n = hem_graph_downstream(g, &node, 1, out, NULL, 0);
    if (n <= 0) {
        return n;
    }
    int k = 0;
    for (int i = 0; i < n; ++i) {
        if (out[i] != node) {
            out[k++] = out[i];
        }
    }
    return k;
}

int hem_graph_would_cycle(const HemGraph *g, const char *from, const char *to, char *cycle,
                          size_t cycle_size) {
    if (cycle && cycle_size) {
        cycle[0] = '\0';
    }
    if (!g || !from || !to) {
        return 0;
    }
    size_t used = 0;
    if (strcmp(from, to) == 0) {
        append(cycle, cycle_size, &used, from, 1);
        append(cycle, cycle_size, &used, from, 0);
        return 1;
    }
    const int a = hem_graph_find(g, from), b = hem_graph_find(g, to);
    if (a < 0 || b < 0) {
        return 0;
    }
    /* is `from` reachable from `to`? breadth first, keeping parents */
    int *parent = (int *)malloc((size_t)g->n * sizeof *parent);
    int *queue = (int *)malloc((size_t)g->n * sizeof *queue);
    if (!parent || !queue) {
        free(parent);
        free(queue);
        return 0;
    }
    for (int i = 0; i < g->n; ++i) {
        parent[i] = -2;
    }
    int head = 0, tail = 0, found = 0;
    parent[b] = -1;
    queue[tail++] = b;
    while (head < tail && !found) {
        const int x = queue[head++];
        for (int k = 0; k < g->out[x].n; ++k) {
            const int y = g->out[x].v[k];
            if (parent[y] == -2) {
                parent[y] = x;
                queue[tail++] = y;
                if (y == a) {
                    found = 1;
                    break;
                }
            }
        }
    }
    if (found && cycle && cycle_size) {
        /* path to -> ... -> from, then -> to */
        int len = 0;
        for (int x = a; x >= 0; x = parent[x]) {
            queue[len++] = x;
        }
        for (int i = len - 1; i >= 0; --i) {
            append(cycle, cycle_size, &used, g->names[queue[i]], i == len - 1);
        }
        append(cycle, cycle_size, &used, to, 0);
    }
    free(parent);
    free(queue);
    return found;
}

/* ------------------------------------------------------------------ from a document */

static const char *const k_lists[] = {"frames",  "materials", "objects", "regions",
                                      "physics", "couplings", "outputs"};

/* The node name of item i of a list: "list/name" or "list/i". */
static void item_id(const char *list, const cJSON *item, int i, char *buf, size_t size) {
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(item, "name");
    if (cJSON_IsString(name) && name->valuestring[0]) {
        snprintf(buf, size, "%s/%s", list, name->valuestring);
    } else {
        snprintf(buf, size, "%s/%d", list, i);
    }
}

/* The list a reference of kind `ref` names ("frame" -> "frames"). */
static void list_of_kind(const char *ref, char *buf, size_t size) {
    snprintf(buf, size, "%ss", ref ? ref : "");
}

/* Add the edges of one item (or top-level object) at `path` named `node`. */
static int item_edges(HemGraph *g, const cJSON *doc, const cJSON *item, const char *path,
                      const char *node, const char *list) {
    const cJSON *kv;
    cJSON_ArrayForEach(kv, item) {
        if (!kv->string || !cJSON_IsString(kv) || !kv->valuestring[0]) {
            continue;
        }
        char p[600], target[600];
        snprintf(p, sizeof p, "%s/%s", path, kv->string);
        const HemOption *o = hem_doc_option(doc, p, NULL);
        target[0] = '\0';
        if (o && o->type == HEM_OPT_REF) {
            char l[64];
            list_of_kind(o->ref, l, sizeof l);
            snprintf(target, sizeof target, "%s/%s", l, kv->valuestring);
        } else if (o && o->type == HEM_OPT_FIELD) {
            const char *dot = strchr(kv->valuestring, '.');
            if (dot && dot > kv->valuestring) {
                snprintf(target, sizeof target, "physics/%.*s", (int)(dot - kv->valuestring),
                         kv->valuestring);
            }
        } else if (list && strcmp(list, "objects") == 0 && strcmp(kv->string, "material") == 0) {
            /* a scene item key the item sets keep as a plain name */
            snprintf(target, sizeof target, "materials/%s", kv->valuestring);
        }
        if (target[0] && hem_graph_edge(g, target, node) != 0) {
            return -1;
        }
    }
    return 0;
}

HemGraph *hem_graph_from_doc(const cJSON *doc) {
    HemGraph *g = hem_graph_new();
    if (!g) {
        return NULL;
    }
    const size_t n_lists = sizeof k_lists / sizeof k_lists[0];
    /* nodes first, in document order, so the order of ties follows the document */
    for (size_t l = 0; l < n_lists; ++l) {
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(doc, k_lists[l]);
        int i = 0;
        const cJSON *it;
        cJSON_ArrayForEach(it, arr) {
            char id[300];
            item_id(k_lists[l], it, i++, id, sizeof id);
            if (hem_graph_node(g, id) < 0) {
                hem_graph_free(g);
                return NULL;
            }
        }
    }
    const cJSON *env = cJSON_GetObjectItemCaseSensitive(doc, "environment");
    if (cJSON_IsObject(env) && (hem_graph_node(g, "environment") < 0 ||
                                item_edges(g, doc, env, "environment", "environment", NULL) != 0)) {
        hem_graph_free(g);
        return NULL;
    }
    for (size_t l = 0; l < n_lists; ++l) {
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(doc, k_lists[l]);
        int i = 0;
        const cJSON *it;
        cJSON_ArrayForEach(it, arr) {
            char id[300];
            item_id(k_lists[l], it, i++, id, sizeof id);
            if (cJSON_IsObject(it) && item_edges(g, doc, it, id, id, k_lists[l]) != 0) {
                hem_graph_free(g);
                return NULL;
            }
        }
    }
    return g;
}

/* ------------------------------------------------------------------ node kinds */

static int eval_number(const double *params, const HemValue *in, HemValue *out, char *err,
                       size_t n) {
    (void)in;
    (void)err;
    (void)n;
    out[0].type = HEM_SOCKET_NUMBER;
    out[0].v[0] = params[0];
    return 0;
}

static int eval_add(const double *params, const HemValue *in, HemValue *out, char *err, size_t n) {
    (void)params;
    (void)err;
    (void)n;
    out[0].type = HEM_SOCKET_NUMBER;
    out[0].v[0] = in[0].v[0] + in[1].v[0];
    return 0;
}

static const HemNodeKind k_kinds[] = {
    {"number", 0, 1, 1, {HEM_SOCKET_NUMBER}, {HEM_SOCKET_NUMBER}, eval_number, NULL},
    {"add", 2, 1, 0, {HEM_SOCKET_NUMBER, HEM_SOCKET_NUMBER}, {HEM_SOCKET_NUMBER}, eval_add, NULL},
};

int hem_node_kind_count(void) {
    return (int)(sizeof k_kinds / sizeof k_kinds[0]);
}

const HemNodeKind *hem_node_kind_at(int i) {
    return i >= 0 && i < hem_node_kind_count() ? &k_kinds[i] : NULL;
}

const HemNodeKind *hem_node_kind_find(const char *name) {
    for (int i = 0; name && i < hem_node_kind_count(); ++i) {
        if (strcmp(k_kinds[i].name, name) == 0) {
            return &k_kinds[i];
        }
    }
    return NULL;
}

const char *hem_socket_type_name(HemSocketType t) {
    static const char *const names[] = {"number", "vector", "curve", "sketch",
                                        "body",   "mesh",   "field", "list"};
    return (int)t >= 0 && (int)t < HEM_SOCKET_TYPE_COUNT ? names[t] : "unknown";
}

/* ------------------------------------------------------------------ node graphs */

typedef struct Node {
    const HemNodeKind *kind;
    double params[HEM_NODE_MAX_PARAMS];
    int src[HEM_NODE_MAX_SOCKETS], src_out[HEM_NODE_MAX_SOCKETS]; /* -1: not linked */
    HemValue out[HEM_NODE_MAX_SOCKETS];
    int dirty, evaluated;
} Node;

struct HemNodeGraph {
    Node *nodes;
    int n, cap;
};

HemNodeGraph *hem_node_graph_new(void) {
    return (HemNodeGraph *)calloc(1, sizeof(HemNodeGraph));
}

static void release_outputs(Node *nd) {
    for (int k = 0; k < nd->kind->n_out; ++k) {
        if (nd->kind->release && nd->out[k].data) {
            nd->kind->release(&nd->out[k]);
        }
        nd->out[k].data = NULL;
    }
}

void hem_node_graph_free(HemNodeGraph *ng) {
    if (!ng) {
        return;
    }
    for (int i = 0; i < ng->n; ++i) {
        release_outputs(&ng->nodes[i]);
    }
    free(ng->nodes);
    free(ng);
}

int hem_node_add(HemNodeGraph *ng, const HemNodeKind *kind, const double *params) {
    if (!ng || !kind || kind->n_in > HEM_NODE_MAX_SOCKETS || kind->n_out > HEM_NODE_MAX_SOCKETS ||
        kind->n_params > HEM_NODE_MAX_PARAMS) {
        return -1;
    }
    if (ng->n == ng->cap) {
        const int cap = ng->cap ? 2 * ng->cap : 8;
        Node *nodes = (Node *)realloc(ng->nodes, (size_t)cap * sizeof *nodes);
        if (!nodes) {
            return -1;
        }
        ng->nodes = nodes;
        ng->cap = cap;
    }
    Node *nd = &ng->nodes[ng->n];
    memset(nd, 0, sizeof *nd);
    nd->kind = kind;
    for (int k = 0; params && k < kind->n_params; ++k) {
        nd->params[k] = params[k];
    }
    for (int k = 0; k < HEM_NODE_MAX_SOCKETS; ++k) {
        nd->src[k] = nd->src_out[k] = -1;
    }
    for (int k = 0; k < kind->n_out; ++k) {
        nd->out[k].type = kind->out[k];
    }
    nd->dirty = 1;
    return ng->n++;
}

/* Does `node` depend on `target` through links (or is it target)? */
static int upstream_has(const HemNodeGraph *ng, int node, int target, char *seen) {
    if (node == target) {
        return 1;
    }
    if (seen[node]) {
        return 0;
    }
    seen[node] = 1;
    const Node *nd = &ng->nodes[node];
    for (int k = 0; k < nd->kind->n_in; ++k) {
        if (nd->src[k] >= 0 && upstream_has(ng, nd->src[k], target, seen)) {
            return 1;
        }
    }
    return 0;
}

int hem_node_link(HemNodeGraph *ng, int src, int out, int dst, int in, char *err, size_t err_size) {
    if (!ng || src < 0 || src >= ng->n || dst < 0 || dst >= ng->n) {
        return gerr(err, err_size, "no such node");
    }
    Node *s = &ng->nodes[src], *d = &ng->nodes[dst];
    if (out < 0 || out >= s->kind->n_out || in < 0 || in >= d->kind->n_in) {
        return gerr(err, err_size, "no such socket");
    }
    if (s->kind->out[out] != d->kind->in[in]) {
        return gerr(err, err_size, "cannot link a %s output to a %s input",
                    hem_socket_type_name(s->kind->out[out]), hem_socket_type_name(d->kind->in[in]));
    }
    char *seen = (char *)calloc((size_t)ng->n, 1);
    if (!seen) {
        return gerr(err, err_size, "out of memory");
    }
    const int loop = upstream_has(ng, src, dst, seen);
    free(seen);
    if (loop) {
        return gerr(err, err_size, "the link would make a cycle (node %d depends on node %d)", src,
                    dst);
    }
    d->src[in] = src;
    d->src_out[in] = out;
    d->dirty = 1;
    return 0;
}

int hem_node_set_param(HemNodeGraph *ng, int node, int param, double value) {
    if (!ng || node < 0 || node >= ng->n || param < 0 || param >= ng->nodes[node].kind->n_params) {
        return -1;
    }
    Node *nd = &ng->nodes[node];
    if (nd->params[param] != value) {
        nd->params[param] = value;
        nd->dirty = 1;
    }
    return 0;
}

int hem_node_graph_evaluate(HemNodeGraph *ng, char *err, size_t err_size) {
    if (!ng || ng->n == 0) {
        return 0;
    }
    HemGraph *g = hem_graph_new();
    int *dirty = (int *)malloc((size_t)ng->n * sizeof *dirty);
    int *order = (int *)malloc((size_t)ng->n * sizeof *order);
    int rc = 0, n_dirty = 0;
    if (!g || !dirty || !order) {
        rc = gerr(err, err_size, "out of memory");
    }
    char a[32], b[32];
    for (int i = 0; rc == 0 && i < ng->n; ++i) {
        snprintf(a, sizeof a, "n%d", i);
        if (hem_graph_node(g, a) != i) {
            rc = gerr(err, err_size, "out of memory");
        }
    }
    for (int i = 0; rc == 0 && i < ng->n; ++i) {
        const Node *nd = &ng->nodes[i];
        for (int k = 0; k < nd->kind->n_in; ++k) {
            if (nd->src[k] < 0) {
                rc = gerr(err, err_size, "node %d (%s): input %d is not linked", i, nd->kind->name,
                          k);
                break;
            }
            snprintf(a, sizeof a, "n%d", nd->src[k]);
            snprintf(b, sizeof b, "n%d", i);
            if (hem_graph_edge(g, a, b) != 0) {
                rc = gerr(err, err_size, "out of memory");
            }
        }
        if (nd->dirty) {
            dirty[n_dirty++] = i;
        }
    }
    int n = 0;
    if (rc == 0) {
        char cycle[256];
        n = hem_graph_downstream(g, dirty, n_dirty, order, cycle, sizeof cycle);
        if (n < 0) {
            rc = gerr(err, err_size, "the node graph has a cycle: %s", cycle);
        }
    }
    for (int i = 0; rc == 0 && i < n; ++i) {
        Node *nd = &ng->nodes[order[i]];
        HemValue in[HEM_NODE_MAX_SOCKETS];
        for (int k = 0; k < nd->kind->n_in; ++k) {
            in[k] = ng->nodes[nd->src[k]].out[nd->src_out[k]];
        }
        release_outputs(nd);
        char msg[200] = "";
        if (nd->kind->eval(nd->params, in, nd->out, msg, sizeof msg) != 0) {
            rc = gerr(err, err_size, "node %d (%s): %s", order[i], nd->kind->name, msg);
            break;
        }
        nd->dirty = 0;
        nd->evaluated = 1;
    }
    hem_graph_free(g);
    free(dirty);
    free(order);
    return rc == 0 ? n : -1;
}

const HemValue *hem_node_output(const HemNodeGraph *ng, int node, int out) {
    if (!ng || node < 0 || node >= ng->n || out < 0 || out >= ng->nodes[node].kind->n_out ||
        !ng->nodes[node].evaluated) {
        return NULL;
    }
    return &ng->nodes[node].out[out];
}
