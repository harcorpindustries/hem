/*
 * Custom features: document-defined operators whose body is a node graph (doc/feature.h).
 */
#include "doc/feature.h"

#include "doc/graph.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_OPTIONS 32
#define MAX_NODES   128
#define MAX_OUTPUTS 64
#define MAX_READS   MAX_NODES
#define PATH_MAX_   256

static int ferr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

/* letters, digits, '_' and '-', 1 to 47 of them */
static int name_ok(const char *s) {
    size_t i = 0;
    for (; s && s[i]; ++i) {
        const char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-') ||
            i >= 47) {
            return 0;
        }
    }
    return i > 0;
}

static const char *str_of(const cJSON *o, const char *key) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, key));
}

/* ------------------------------------------------------------------ option sets from JSON */

typedef struct OwnedSet {
    HemOptionSet set; /* first: the pointer handed out */
    HemOption opts[MAX_OPTIONS];
    char *choices[MAX_OPTIONS]; /* "a|b|c" */
    cJSON *keep;                /* the description: the strings point into it */
    char id[64], title[96];
} OwnedSet;

void hem_option_set_free(HemOptionSet *set) {
    OwnedSet *o = (OwnedSet *)set;
    if (!o) {
        return;
    }
    for (int i = 0; i < MAX_OPTIONS; ++i) {
        free(o->choices[i]);
    }
    cJSON_Delete(o->keep);
    free(o);
}

static const struct {
    const char *name;
    HemOptType type;
} k_types[] = {{"number", HEM_OPT_NUMBER}, {"integer", HEM_OPT_INTEGER}, {"boolean", HEM_OPT_BOOL},
               {"string", HEM_OPT_STRING}, {"enum", HEM_OPT_ENUM},       {"vec3", HEM_OPT_VEC3},
               {"name", HEM_OPT_NAME}};

static int one_option(OwnedSet *os, int i, const cJSON *j, char *err, size_t n) {
    HemOption *o = &os->opts[i];
    memset(o, 0, sizeof *o);
    o->offset = HEM_NO_OFFSET;
    o->min = -1e300;
    o->max = 1e300;
    if (!cJSON_IsObject(j)) {
        return ferr(err, n, "options/%d: must be an object {key, type, ...}", i);
    }
    o->key = str_of(j, "key");
    if (!name_ok(o->key)) {
        return ferr(err, n, "options/%d: key must be a name (letters, digits, _ and -)", i);
    }
    for (int k = 0; k < i; ++k) {
        if (strcmp(os->opts[k].key, o->key) == 0) {
            return ferr(err, n, "options/%d: key '%s' is used twice", i, o->key);
        }
    }
    const char *t = str_of(j, "type");
    int found = 0;
    for (size_t k = 0; t && k < sizeof k_types / sizeof k_types[0]; ++k) {
        if (strcmp(k_types[k].name, t) == 0) {
            o->type = k_types[k].type;
            found = 1;
        }
    }
    if (!found) {
        return ferr(err, n,
                    "options/%d (%s): type must be number, integer, boolean, string, enum, vec3 "
                    "or name",
                    i, o->key);
    }
    for (const cJSON *it = j->child; it; it = it->next) {
        static const char *const known[] = {"key",      "type",    "label",   "description",
                                            "unit",     "min",     "max",     "min_exclusive",
                                            "required", "default", "choices", "help"};
        int ok = 0;
        for (size_t k = 0; k < sizeof known / sizeof known[0]; ++k) {
            ok |= strcmp(known[k], it->string) == 0;
        }
        if (!ok) {
            return ferr(err, n, "options/%d (%s): unknown key '%s'", i, o->key, it->string);
        }
    }
    o->label = str_of(j, "label");
    o->help = str_of(j, "description") ? str_of(j, "description") : str_of(j, "help");
    o->unit = str_of(j, "unit") ? str_of(j, "unit") : "";
    const cJSON *mn = cJSON_GetObjectItemCaseSensitive(j, "min");
    const cJSON *mx = cJSON_GetObjectItemCaseSensitive(j, "max");
    if ((mn && !cJSON_IsNumber(mn)) || (mx && !cJSON_IsNumber(mx))) {
        return ferr(err, n, "options/%d (%s): min and max must be numbers", i, o->key);
    }
    if (o->type == HEM_OPT_STRING || o->type == HEM_OPT_NAME) {
        o->min = 0;
        o->max = o->type == HEM_OPT_NAME ? 47 : (mx ? mx->valuedouble : 1024);
    } else {
        o->min = mn ? mn->valuedouble : o->min;
        o->max = mx ? mx->valuedouble : o->max;
    }
    if (o->min > o->max) {
        return ferr(err, n, "options/%d (%s): min is above max", i, o->key);
    }
    o->min_open = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "min_exclusive"));
    o->required = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "required"));
    const cJSON *ch = cJSON_GetObjectItemCaseSensitive(j, "choices");
    if (o->type == HEM_OPT_ENUM) {
        size_t len = 1;
        const cJSON *c;
        cJSON_ArrayForEach(c, ch) {
            if (!cJSON_IsString(c) || !name_ok(c->valuestring)) {
                return ferr(err, n, "options/%d (%s): each choice must be a name", i, o->key);
            }
            len += strlen(c->valuestring) + 1;
        }
        if (!cJSON_IsArray(ch) || cJSON_GetArraySize(ch) < 1) {
            return ferr(err, n, "options/%d (%s): an enum needs choices [\"a\", \"b\", ...]", i,
                        o->key);
        }
        char *s = (char *)calloc(len, 1);
        if (!s) {
            return ferr(err, n, "out of memory");
        }
        cJSON_ArrayForEach(c, ch) {
            if (s[0]) {
                strcat(s, "|");
            }
            strcat(s, c->valuestring);
        }
        os->choices[i] = s;
        o->choices = s;
    } else if (ch) {
        return ferr(err, n, "options/%d (%s): only an enum has choices", i, o->key);
    }
    const cJSON *d = cJSON_GetObjectItemCaseSensitive(j, "default");
    if (d) {
        switch (o->type) {
        case HEM_OPT_BOOL:
            if (!cJSON_IsBool(d)) {
                return ferr(err, n, "options/%d (%s): the default must be true or false", i,
                            o->key);
            }
            o->def = cJSON_IsTrue(d) ? 1.0 : 0.0;
            break;
        case HEM_OPT_STRING:
        case HEM_OPT_ENUM:
        case HEM_OPT_NAME:
            if (!cJSON_IsString(d)) {
                return ferr(err, n, "options/%d (%s): the default must be text", i, o->key);
            }
            o->def_str = d->valuestring;
            break;
        default:
            if (!cJSON_IsNumber(d)) {
                return ferr(err, n, "options/%d (%s): the default must be a number", i, o->key);
            }
            o->def = d->valuedouble;
            break;
        }
        char why[256];
        if (hem_option_check_value(o, d, o->key, why, sizeof why) != 0) {
            return ferr(err, n, "options/%d: the default does not pass: %s", i, why);
        }
    }
    return 0;
}

HemOptionSet *hem_option_set_from_json(const cJSON *options, const char *id, const char *title,
                                       char *err, size_t n) {
    if (options && !cJSON_IsArray(options)) {
        ferr(err, n, "options must be a list of option descriptions");
        return NULL;
    }
    const int count = cJSON_GetArraySize(options);
    if (count > MAX_OPTIONS) {
        ferr(err, n, "at most %d options", MAX_OPTIONS);
        return NULL;
    }
    OwnedSet *os = (OwnedSet *)calloc(1, sizeof *os);
    if (!os) {
        ferr(err, n, "out of memory");
        return NULL;
    }
    os->keep = options ? cJSON_Duplicate(options, 1) : cJSON_CreateArray();
    snprintf(os->id, sizeof os->id, "%s", id ? id : "custom");
    snprintf(os->title, sizeof os->title, "%s", title ? title : os->id);
    for (int i = 0; i < count; ++i) {
        if (one_option(os, i, cJSON_GetArrayItem(os->keep, i), err, n) != 0) {
            hem_option_set_free(&os->set);
            return NULL;
        }
    }
    os->set.id = os->id;
    os->set.title = os->title;
    os->set.location = "operator";
    os->set.description = "";
    os->set.options = os->opts;
    os->set.count = count;
    os->set.strict = 1;
    return &os->set;
}

/* ------------------------------------------------------------------ node kinds of bodies */

static int ev_sub(const double *p, const HemValue *in, HemValue *out, char *e, size_t n) {
    (void)p;
    (void)e;
    (void)n;
    out[0].type = HEM_SOCKET_NUMBER;
    out[0].v[0] = in[0].v[0] - in[1].v[0];
    return 0;
}

static int ev_mul(const double *p, const HemValue *in, HemValue *out, char *e, size_t n) {
    (void)p;
    (void)e;
    (void)n;
    out[0].type = HEM_SOCKET_NUMBER;
    out[0].v[0] = in[0].v[0] * in[1].v[0];
    return 0;
}

static int ev_div(const double *p, const HemValue *in, HemValue *out, char *e, size_t n) {
    (void)p;
    if (in[1].v[0] == 0.0) {
        return ferr(e, n, "divide: division by zero");
    }
    out[0].type = HEM_SOCKET_NUMBER;
    out[0].v[0] = in[0].v[0] / in[1].v[0];
    return 0;
}

static int ev_vec(const double *p, const HemValue *in, HemValue *out, char *e, size_t n) {
    (void)p;
    (void)e;
    (void)n;
    out[0].type = HEM_SOCKET_VECTOR;
    for (int k = 0; k < 3; ++k) {
        out[0].v[k] = in[k].v[0];
    }
    return 0;
}

static int ev_vconst(const double *p, const HemValue *in, HemValue *out, char *e, size_t n) {
    (void)in;
    (void)e;
    (void)n;
    out[0].type = HEM_SOCKET_VECTOR;
    for (int k = 0; k < 3; ++k) {
        out[0].v[k] = p[k];
    }
    return 0;
}

static int ev_sep(const double *p, const HemValue *in, HemValue *out, char *e, size_t n) {
    (void)p;
    (void)e;
    (void)n;
    for (int k = 0; k < 3; ++k) {
        out[k].type = HEM_SOCKET_NUMBER;
        out[k].v[0] = in[0].v[k];
    }
    return 0;
}

static int ev_vadd(const double *p, const HemValue *in, HemValue *out, char *e, size_t n) {
    (void)p;
    (void)e;
    (void)n;
    out[0].type = HEM_SOCKET_VECTOR;
    for (int k = 0; k < 3; ++k) {
        out[0].v[k] = in[0].v[k] + in[1].v[k];
    }
    return 0;
}

static int ev_scale(const double *p, const HemValue *in, HemValue *out, char *e, size_t n) {
    (void)p;
    (void)e;
    (void)n;
    out[0].type = HEM_SOCKET_VECTOR;
    for (int k = 0; k < 3; ++k) {
        out[0].v[k] = in[0].v[k] * in[1].v[0];
    }
    return 0;
}

#define NUM HEM_SOCKET_NUMBER
#define VEC HEM_SOCKET_VECTOR
static const HemNodeKind k_body_kinds[] = {
    {"subtract", 2, 1, 0, {NUM, NUM}, {NUM}, ev_sub, NULL},
    {"multiply", 2, 1, 0, {NUM, NUM}, {NUM}, ev_mul, NULL},
    {"divide", 2, 1, 0, {NUM, NUM}, {NUM}, ev_div, NULL},
    {"vector", 3, 1, 0, {NUM, NUM, NUM}, {VEC}, ev_vec, NULL},
    {"vector_constant", 0, 1, 3, {NUM}, {VEC}, ev_vconst, NULL},
    {"separate", 1, 3, 0, {VEC}, {NUM, NUM, NUM}, ev_sep, NULL},
    {"vector_add", 2, 1, 0, {VEC, VEC}, {VEC}, ev_vadd, NULL},
    {"scale", 2, 1, 0, {VEC, NUM}, {VEC}, ev_scale, NULL},
};
#undef NUM
#undef VEC

/* A node kind a body may name: the graph's own ("number", "add") or one above. */
static const HemNodeKind *body_kind(const char *name) {
    const HemNodeKind *k = hem_node_kind_find(name);
    for (size_t i = 0; !k && name && i < sizeof k_body_kinds / sizeof k_body_kinds[0]; ++i) {
        if (strcmp(k_body_kinds[i].name, name) == 0) {
            k = &k_body_kinds[i];
        }
    }
    return k;
}

/* ------------------------------------------------------------------ bodies */

/* `path` with each {key} replaced by the call's parameter (text as it is, numbers as %.17g).
 * With params NULL (a check), the keys must only be options of the set. */
static int subst(const char *path, const HemOptionSet *set, const cJSON *params, char *out,
                 size_t size, char *err, size_t n) {
    size_t k = 0;
    for (const char *p = path; *p;) {
        if (*p != '{') {
            if (k + 1 >= size) {
                return ferr(err, n, "path '%s' is too long", path);
            }
            out[k++] = *p++;
            continue;
        }
        const char *close = strchr(p, '}');
        char key[64];
        if (!close || (size_t)(close - p - 1) >= sizeof key) {
            return ferr(err, n, "path '%s': '{' without its '}'", path);
        }
        memcpy(key, p + 1, (size_t)(close - p - 1));
        key[close - p - 1] = 0;
        const HemOption *o = hem_option_find(set, key);
        if (!o) {
            return ferr(err, n, "path '%s': {%s} is not a parameter", path, key);
        }
        char val[128] = "x";
        if (params) {
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(params, key);
            if (cJSON_IsString(v)) {
                snprintf(val, sizeof val, "%s", v->valuestring);
            } else if (cJSON_IsNumber(v)) {
                snprintf(val, sizeof val, "%.17g", v->valuedouble);
            } else if (o->def_str) {
                snprintf(val, sizeof val, "%s", o->def_str);
            } else {
                snprintf(val, sizeof val, "%.17g", o->def);
            }
        }
        const size_t vl = strlen(val);
        if (k + vl + 1 >= size) {
            return ferr(err, n, "path '%s' is too long", path);
        }
        memcpy(out + k, val, vl);
        k += vl;
        p = close + 1;
    }
    out[k] = 0;
    return 0;
}

/* A call's parameter as a number (numbers, integers, booleans) or vector (vec3). */
static void param_value(const HemOption *o, const cJSON *params, double v[3]) {
    const cJSON *j = params ? cJSON_GetObjectItemCaseSensitive(params, o->key) : NULL;
    v[0] = v[1] = v[2] = o->def;
    if (cJSON_IsBool(j)) {
        v[0] = cJSON_IsTrue(j) ? 1.0 : 0.0;
    } else if (cJSON_IsNumber(j)) {
        v[0] = v[1] = v[2] = j->valuedouble;
    } else if (cJSON_IsArray(j) && cJSON_GetArraySize(j) == 3) {
        for (int k = 0; k < 3; ++k) {
            v[k] = cJSON_GetArrayItem(j, k)->valuedouble;
        }
    }
}

typedef struct Body {
    HemNodeGraph *ng;
    int n;
    const char *ids[MAX_NODES];
    int node[MAX_NODES]; /* index in ng */
    /* what the call reads and writes (paths with its parameters filled in) */
    int n_reads, n_writes;
    char reads[MAX_READS][PATH_MAX_];
    char writes[MAX_OUTPUTS][PATH_MAX_];
} Body;

static int find_id(const Body *b, const char *id) {
    for (int i = 0; id && i < b->n; ++i) {
        if (strcmp(b->ids[i], id) == 0) {
            return i;
        }
    }
    return -1;
}

/* "id" or "id:socket" into node index and socket. */
static int parse_ref(const Body *b, const char *ref, int *node, int *socket) {
    char id[64];
    const char *colon = ref ? strchr(ref, ':') : NULL;
    if (!ref || strlen(ref) >= sizeof id) {
        return -1;
    }
    snprintf(id, sizeof id, "%s", ref);
    *socket = 0;
    if (colon) {
        id[colon - ref] = 0;
        char *end = NULL;
        const long s = strtol(colon + 1, &end, 10);
        if (!end || *end || s < 0 || s >= HEM_NODE_MAX_SOCKETS) {
            return -1;
        }
        *socket = (int)s;
    }
    const int i = find_id(b, id);
    if (i < 0) {
        return -1;
    }
    *node = i;
    return 0;
}

static void body_free(Body *b) {
    hem_node_graph_free(b->ng);
    free(b);
}

/* Build a type's body for a call (params and doc given) or to check it (both NULL). */
static Body *build(const cJSON *type, const HemOptionSet *set, const cJSON *params,
                   const cJSON *doc, char *err, size_t n) {
    const cJSON *body = cJSON_GetObjectItemCaseSensitive(type, "body");
    const cJSON *nodes = cJSON_GetObjectItemCaseSensitive(body, "nodes");
    const cJSON *outputs = cJSON_GetObjectItemCaseSensitive(body, "outputs");
    if (!cJSON_IsObject(body) || !cJSON_IsArray(nodes) || !cJSON_IsArray(outputs)) {
        ferr(err, n, "body must be {nodes: [...], outputs: [...]}");
        return NULL;
    }
    const int nn = cJSON_GetArraySize(nodes), no = cJSON_GetArraySize(outputs);
    if (nn > MAX_NODES || no > MAX_OUTPUTS) {
        ferr(err, n, "body: at most %d nodes and %d outputs", MAX_NODES, MAX_OUTPUTS);
        return NULL;
    }
    Body *b = (Body *)calloc(1, sizeof *b);
    if (!b) {
        ferr(err, n, "out of memory");
        return NULL;
    }
    b->ng = hem_node_graph_new();
    if (!b->ng) {
        free(b);
        ferr(err, n, "out of memory");
        return NULL;
    }
    /* the nodes */
    for (int i = 0; i < nn; ++i) {
        const cJSON *j = cJSON_GetArrayItem(nodes, i);
        const char *id = str_of(j, "id"), *kind = str_of(j, "kind");
        if (!name_ok(id) || find_id(b, id) >= 0) {
            ferr(err, n, "body/nodes/%d: id must be a name used once", i);
            body_free(b);
            return NULL;
        }
        b->ids[b->n] = id;
        double p[HEM_NODE_MAX_PARAMS] = {0};
        const HemNodeKind *k = NULL;
        if (kind && strcmp(kind, "parameter") == 0) {
            const HemOption *o = hem_option_find(set, str_of(j, "parameter"));
            if (!o || !(o->type == HEM_OPT_NUMBER || o->type == HEM_OPT_INTEGER ||
                        o->type == HEM_OPT_BOOL || o->type == HEM_OPT_VEC3)) {
                ferr(err, n,
                     "body/nodes/%d (%s): 'parameter' must name a number, integer, boolean or "
                     "vec3 option",
                     i, id);
                body_free(b);
                return NULL;
            }
            param_value(o, params, p);
            k = o->type == HEM_OPT_VEC3 ? body_kind("vector_constant") : body_kind("number");
        } else if (kind && strcmp(kind, "read") == 0) {
            const char *path = str_of(j, "path"), *as = str_of(j, "type");
            const int vec = as && strcmp(as, "vector") == 0;
            if (!path || (as && !vec && strcmp(as, "number") != 0)) {
                ferr(err, n, "body/nodes/%d (%s): a read needs a path and type number or vector", i,
                     id);
                body_free(b);
                return NULL;
            }
            char at[PATH_MAX_];
            if (subst(path, set, params, at, sizeof at, err, n) != 0) {
                body_free(b);
                return NULL;
            }
            if (b->n_reads < MAX_READS) {
                snprintf(b->reads[b->n_reads++], PATH_MAX_, "%s", at);
            }
            if (doc) {
                const cJSON *v = hem_doc_get(doc, at);
                if (!vec && cJSON_IsNumber(v)) {
                    p[0] = v->valuedouble;
                } else if (vec && cJSON_IsArray(v) && cJSON_GetArraySize(v) == 3 &&
                           cJSON_IsNumber(cJSON_GetArrayItem(v, 0)) &&
                           cJSON_IsNumber(cJSON_GetArrayItem(v, 1)) &&
                           cJSON_IsNumber(cJSON_GetArrayItem(v, 2))) {
                    for (int c = 0; c < 3; ++c) {
                        p[c] = cJSON_GetArrayItem(v, c)->valuedouble;
                    }
                } else {
                    ferr(err, n, "reads '%s': no %s there", at,
                         vec ? "vector [x, y, z]" : "number");
                    body_free(b);
                    return NULL;
                }
            }
            k = vec ? body_kind("vector_constant") : body_kind("number");
        } else {
            k = body_kind(kind);
            if (!k) {
                ferr(err, n, "body/nodes/%d (%s): unknown kind '%s'", i, id, kind ? kind : "");
                body_free(b);
                return NULL;
            }
            const cJSON *pj = cJSON_GetObjectItemCaseSensitive(j, "params");
            if (pj && (!cJSON_IsArray(pj) || cJSON_GetArraySize(pj) != k->n_params)) {
                ferr(err, n, "body/nodes/%d (%s): %s takes %d params", i, id, k->name, k->n_params);
                body_free(b);
                return NULL;
            }
            for (int c = 0; pj && c < k->n_params; ++c) {
                const cJSON *v = cJSON_GetArrayItem(pj, c);
                if (!cJSON_IsNumber(v)) {
                    ferr(err, n, "body/nodes/%d (%s): params are numbers", i, id);
                    body_free(b);
                    return NULL;
                }
                p[c] = v->valuedouble;
            }
        }
        b->node[b->n] = hem_node_add(b->ng, k, p);
        if (b->node[b->n] < 0) {
            ferr(err, n, "out of memory");
            body_free(b);
            return NULL;
        }
        ++b->n;
    }
    /* the links */
    for (int i = 0; i < nn; ++i) {
        const cJSON *j = cJSON_GetArrayItem(nodes, i);
        const cJSON *in = cJSON_GetObjectItemCaseSensitive(j, "inputs");
        const char *kind = str_of(j, "kind");
        const HemNodeKind *k = kind && (strcmp(kind, "parameter") == 0 || strcmp(kind, "read") == 0)
                                   ? NULL
                                   : body_kind(kind);
        const int want = k ? k->n_in : 0;
        if ((in && !cJSON_IsArray(in)) || cJSON_GetArraySize(in) != want) {
            ferr(err, n, "body/nodes/%d (%s): takes %d inputs [\"node\" or \"node:socket\"]", i,
                 b->ids[i], want);
            body_free(b);
            return NULL;
        }
        for (int s = 0; s < want; ++s) {
            int src = -1, sock = 0;
            const char *ref = cJSON_GetStringValue(cJSON_GetArrayItem(in, s));
            char why[256];
            if (parse_ref(b, ref, &src, &sock) != 0) {
                ferr(err, n, "body/nodes/%d (%s): input %d '%s' names no node", i, b->ids[i], s,
                     ref ? ref : "");
                body_free(b);
                return NULL;
            }
            if (hem_node_link(b->ng, b->node[src], sock, b->node[i], s, why, sizeof why) != 0) {
                ferr(err, n, "body/nodes/%d (%s): input %d: %s", i, b->ids[i], s, why);
                body_free(b);
                return NULL;
            }
        }
    }
    /* the outputs */
    for (int i = 0; i < no; ++i) {
        const cJSON *j = cJSON_GetArrayItem(outputs, i);
        int src = -1, sock = 0;
        const char *path = str_of(j, "path");
        const cJSON *sj = cJSON_GetObjectItemCaseSensitive(j, "socket");
        if (find_id(b, str_of(j, "node")) < 0 || !path || (sj && !cJSON_IsNumber(sj))) {
            ferr(err, n, "body/outputs/%d: needs a node of the body, an optional socket and a path",
                 i);
            body_free(b);
            return NULL;
        }
        src = find_id(b, str_of(j, "node"));
        sock = sj ? (int)sj->valuedouble : 0;
        if (sock < 0 || sock >= HEM_NODE_MAX_SOCKETS) {
            ferr(err, n, "body/outputs/%d: socket out of range", i);
            body_free(b);
            return NULL;
        }
        if (subst(path, set, params, b->writes[b->n_writes], PATH_MAX_, err, n) != 0) {
            body_free(b);
            return NULL;
        }
        ++b->n_writes;
        (void)src;
    }
    return b;
}

/* ------------------------------------------------------------------ types */

const cJSON *hem_feature_type_find(const cJSON *doc, const char *name) {
    const cJSON *t;
    cJSON_ArrayForEach(t, cJSON_GetObjectItemCaseSensitive(doc, "feature_types")) {
        const char *nm = str_of(t, "name");
        if (name && nm && strcmp(nm, name) == 0) {
            return t;
        }
    }
    return NULL;
}

HemOptionSet *hem_feature_type_options(const cJSON *type, char *err, size_t n) {
    char id[96];
    const char *name = str_of(type, "name");
    snprintf(id, sizeof id, "feature.%s", name ? name : "");
    const char *title = str_of(type, "title");
    return hem_option_set_from_json(cJSON_GetObjectItemCaseSensitive(type, "options"), id,
                                    title ? title : name, err, n);
}

int hem_feature_type_check(const cJSON *type, char *err, size_t n) {
    const char *name = str_of(type, "name");
    if (!cJSON_IsObject(type) || !name_ok(name)) {
        return ferr(err, n, "a feature type needs a name (letters, digits, _ and -)");
    }
    if (hem_operator_find(name)) {
        return ferr(err, n, "feature type '%s': a built-in operator has that name", name);
    }
    for (const cJSON *it = type->child; it; it = it->next) {
        static const char *const known[] = {"name",    "title", "description",
                                            "options", "body",  "id"};
        int ok = 0;
        for (size_t k = 0; k < sizeof known / sizeof known[0]; ++k) {
            ok |= strcmp(known[k], it->string) == 0;
        }
        if (!ok) {
            return ferr(err, n, "feature type '%s': unknown key '%s'", name, it->string);
        }
    }
    char why[512];
    HemOptionSet *set = hem_feature_type_options(type, why, sizeof why);
    if (!set) {
        return ferr(err, n, "feature type '%s': %s", name, why);
    }
    Body *b = build(type, set, NULL, NULL, why, sizeof why);
    hem_option_set_free(set);
    if (!b) {
        return ferr(err, n, "feature type '%s': %s", name, why);
    }
    body_free(b);
    return 0;
}

/* ------------------------------------------------------------------ operators */

const HemOperator *hem_feature_operator(const cJSON *doc, const char *name, HemOperator *buf) {
    const cJSON *t = hem_feature_type_find(doc, name);
    if (!t || !buf) {
        return NULL;
    }
    memset(buf, 0, sizeof *buf);
    buf->name = str_of(t, "name");
    buf->title = str_of(t, "title") ? str_of(t, "title") : buf->name;
    buf->description = str_of(t, "description") ? str_of(t, "description") : "";
    buf->params = NULL;
    return buf;
}

const HemOperator *hem_operator_find_doc(const cJSON *doc, const char *name, HemOperator *buf) {
    const HemOperator *op = hem_operator_find(name);
    return op ? op : hem_feature_operator(doc, name, buf);
}

int hem_operator_is_feature(const HemOperator *op) {
    return op && !op->exec && !op->poll;
}

int hem_feature_call(cJSON *doc, const char *type, const cJSON *params, cJSON *result, char *err,
                     size_t n) {
    const cJSON *t = hem_feature_type_find(doc, type);
    if (!t) {
        return ferr(err, n, "no feature type '%s'", type ? type : "");
    }
    HemOptionSet *set = hem_feature_type_options(t, err, n);
    if (!set) {
        return -1;
    }
    cJSON *empty = params ? NULL : cJSON_CreateObject();
    const int rc = hem_option_check(set, params ? params : empty, type, err, n);
    hem_option_set_free(set);
    if (rc != 0) {
        cJSON_Delete(empty);
        return -1;
    }
    cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, "features");
    if (!list) {
        list = cJSON_AddArrayToObject(doc, "features");
    }
    if (!cJSON_IsArray(list)) {
        cJSON_Delete(empty);
        return ferr(err, n, "features must be a list");
    }
    cJSON *call = cJSON_CreateObject();
    cJSON_AddStringToObject(call, "type", type);
    cJSON_AddItemToObject(call, "params", cJSON_Duplicate(params ? params : empty, 1));
    cJSON_Delete(empty);
    if (result) {
        cJSON_AddNumberToObject(result, "index", cJSON_GetArraySize(list));
    }
    cJSON_AddItemToArray(list, call);
    return hem_features_regenerate(doc, err, n) < 0 ? -1 : 0;
}

/* b is a, or below it ("probes/p" holds "probes/p/position") */
static int covers(const char *a, const char *b) {
    const size_t la = strlen(a);
    return strncmp(a, b, la) == 0 && (b[la] == 0 || b[la] == '/');
}

int hem_features_regenerate(cJSON *doc, char *err, size_t n) {
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, "features");
    const int count = cJSON_GetArraySize(list);
    if (count == 0) {
        return 0;
    }
    if (!cJSON_IsArray(list)) {
        return ferr(err, n, "features must be a list of {type, params}");
    }
    Body **bodies = (Body **)calloc((size_t)count, sizeof *bodies);
    HemOptionSet **sets = (HemOptionSet **)calloc((size_t)count, sizeof *sets);
    int *order = (int *)malloc((size_t)count * 2 * sizeof *order);
    HemGraph *g = hem_graph_new();
    if (!bodies || !sets || !order || !g) {
        free(bodies);
        free(sets);
        free(order);
        hem_graph_free(g);
        return ferr(err, n, "out of memory");
    }
    int rc = 0;
    char why[512];
    /* check every call, and find what it reads and writes (with the document as it is) */
    for (int i = 0; rc == 0 && i < count; ++i) {
        const cJSON *call = cJSON_GetArrayItem(list, i);
        const char *type = str_of(call, "type");
        const cJSON *params = cJSON_GetObjectItemCaseSensitive(call, "params");
        const cJSON *t = hem_feature_type_find(doc, type);
        char where[32];
        snprintf(where, sizeof where, "features/%d", i);
        if (!t) {
            rc = ferr(err, n, "%s: no feature type '%s'", where, type ? type : "");
            break;
        }
        sets[i] = hem_feature_type_options(t, why, sizeof why);
        if (!sets[i]) {
            rc = ferr(err, n, "%s: %s", where, why);
            break;
        }
        cJSON *empty = params ? NULL : cJSON_CreateObject();
        if (hem_option_check(sets[i], params ? params : empty, where, err, n) != 0) {
            cJSON_Delete(empty);
            rc = -1;
            break;
        }
        bodies[i] = build(t, sets[i], params ? params : empty, NULL, why, sizeof why);
        cJSON_Delete(empty);
        if (!bodies[i]) {
            rc = ferr(err, n, "%s: %s", where, why);
            break;
        }
        hem_graph_node(g, where);
    }
    /* the order: a call that reads what another writes comes after it */
    for (int i = 0; rc == 0 && i < count; ++i) {
        for (int j = 0; rc == 0 && j < count; ++j) {
            int dep = 0;
            for (int w = 0; w < bodies[i]->n_writes && !dep; ++w) {
                for (int r = 0; r < bodies[j]->n_reads && !dep; ++r) {
                    dep = covers(bodies[i]->writes[w], bodies[j]->reads[r]) ||
                          covers(bodies[j]->reads[r], bodies[i]->writes[w]);
                }
            }
            if (dep && i == j) {
                rc = ferr(err, n, "features/%d reads what it writes", i);
            } else if (dep) {
                char a[32], c[32];
                snprintf(a, sizeof a, "features/%d", i);
                snprintf(c, sizeof c, "features/%d", j);
                hem_graph_edge(g, a, c);
            }
        }
    }
    char cycle[512] = "";
    if (rc == 0 && hem_graph_order(g, order, cycle, sizeof cycle) != 0) {
        rc = ferr(err, n, "the features depend on each other in a cycle: %s", cycle);
    }
    /* evaluate in that order, each with the document as the ones before it left it */
    int changed = 0;
    for (int k = 0; rc == 0 && k < count; ++k) {
        const int i = order[k];
        const cJSON *call = cJSON_GetArrayItem(list, i);
        const cJSON *params = cJSON_GetObjectItemCaseSensitive(call, "params");
        const cJSON *t = hem_feature_type_find(doc, str_of(call, "type"));
        cJSON *empty = params ? NULL : cJSON_CreateObject();
        Body *b = build(t, sets[i], params ? params : empty, doc, why, sizeof why);
        cJSON_Delete(empty);
        if (!b || hem_node_graph_evaluate(b->ng, why, sizeof why) < 0) {
            rc = ferr(err, n, "features/%d (%s): %s", i, str_of(call, "type"), why);
            if (b) {
                body_free(b);
            }
            break;
        }
        const cJSON *outs = cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItemCaseSensitive(t, "body"), "outputs");
        for (int w = 0; rc == 0 && w < b->n_writes; ++w) {
            const cJSON *oj = cJSON_GetArrayItem(outs, w);
            const cJSON *sj = cJSON_GetObjectItemCaseSensitive(oj, "socket");
            const int node = find_id(b, str_of(oj, "node"));
            const HemValue *v =
                hem_node_output(b->ng, b->node[node], sj ? (int)sj->valuedouble : 0);
            cJSON *val = NULL;
            if (v && v->type == HEM_SOCKET_NUMBER && isfinite(v->v[0])) {
                val = cJSON_CreateNumber(v->v[0]);
            } else if (v && v->type == HEM_SOCKET_VECTOR && isfinite(v->v[0]) &&
                       isfinite(v->v[1]) && isfinite(v->v[2])) {
                val = cJSON_CreateDoubleArray(v->v, 3);
            } else {
                rc = ferr(err, n, "features/%d: output %d is not a finite number or vector", i, w);
                break;
            }
            const cJSON *old = hem_doc_get(doc, b->writes[w]);
            if (!old || !cJSON_Compare(old, val, 1)) {
                if (hem_doc_set(doc, b->writes[w], val, why, sizeof why) != 0) {
                    rc = ferr(err, n, "features/%d: writes '%s': %s", i, b->writes[w], why);
                } else {
                    ++changed;
                }
            }
            cJSON_Delete(val);
        }
        body_free(b);
    }
    for (int i = 0; i < count; ++i) {
        if (bodies && bodies[i]) {
            body_free(bodies[i]);
        }
        if (sets) {
            hem_option_set_free(sets[i]);
        }
    }
    free(bodies);
    free(sets);
    free(order);
    hem_graph_free(g);
    return rc == 0 ? changed : -1;
}
