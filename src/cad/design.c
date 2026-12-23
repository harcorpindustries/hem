/*
 * The design sections of a document (design.h; docs/suite/cad.md, "The Sketcher's data"):
 * checking them, evaluating variables and dimensions, building and solving sketches from their
 * JSON, datum planes, and curves for display.
 */
#include "cad/design.h"

#include "cad/curve2d.h"
#include "cad/sketch_edit.h"
#include "doc/graph.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

static const char *const k_lists[HEM_DESIGN_LIST_COUNT] = {"variables", "datums", "sketches"};

const char *hem_design_list(int i) {
    return i >= 0 && i < HEM_DESIGN_LIST_COUNT ? k_lists[i] : NULL;
}

static int derr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static const char *sget(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static const cJSON *item(const cJSON *o, const char *key) {
    return cJSON_GetObjectItemCaseSensitive(o, key);
}

int hem_design_present(const cJSON *doc) {
    for (int i = 0; i < HEM_DESIGN_LIST_COUNT; ++i) {
        if (item(doc, k_lists[i])) {
            return 1;
        }
    }
    return 0;
}

static int is_id(const char *s) {
    int n = 0;
    for (; s && s[n]; ++n) {
        if (!((s[n] >= '0' && s[n] <= '9') || (s[n] >= 'a' && s[n] <= 'f')) || n >= 16) {
            return 0;
        }
    }
    return n == 16;
}

uint64_t hem_design_id_value(const char *id) {
    if (!is_id(id)) {
        return 0;
    }
    uint64_t v = 0;
    for (int i = 0; i < 16; ++i) {
        const char c = id[i];
        v = (v << 4) | (uint64_t)(c <= '9' ? c - '0' : c - 'a' + 10);
    }
    return v;
}

/* ------------------------------------------------------------------ lookup */

int hem_design_index(const cJSON *list, const char *ref) {
    if (!ref || !ref[0]) {
        return -1;
    }
    int i = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, list) { /* ids first: a name may look like an id */
        const char *id = sget(it, "id");
        if (id && strcmp(id, ref) == 0) {
            return i;
        }
        ++i;
    }
    i = 0;
    cJSON_ArrayForEach(it, list) {
        const char *nm = sget(it, "name");
        if (nm && strcmp(nm, ref) == 0) {
            return i;
        }
        ++i;
    }
    return -1;
}

cJSON *hem_design_find(const cJSON *list, const char *ref) {
    const int i = hem_design_index(list, ref);
    return i >= 0 ? cJSON_GetArrayItem(list, i) : NULL;
}

void hem_design_unique_name(const cJSON *list, const char *stem, char *out, size_t size) {
    for (int k = 1;; ++k) {
        snprintf(out, size, "%s%d", stem, k);
        int used = 0;
        const cJSON *it;
        cJSON_ArrayForEach(it, list) {
            const char *nm = sget(it, "name");
            used |= nm && strcmp(nm, out) == 0;
        }
        if (!used || k > 1000000) {
            return;
        }
    }
}

int hem_design_var_name_ok(const char *name) {
    static const char *const reserved[] = {"pi",   "nm",    "um",   "mm",    "cm",   "m",   "km",
                                           "in",   "ft",    "rad",  "deg",   "sin",  "cos", "tan",
                                           "asin", "acos",  "atan", "atan2", "sqrt", "abs", "min",
                                           "max",  "floor", "ceil", "round"};
    if (!name || !name[0] || strlen(name) > HEM_EXPR_NAME_MAX) {
        return 0;
    }
    if (!((name[0] >= 'a' && name[0] <= 'z') || (name[0] >= 'A' && name[0] <= 'Z') ||
          name[0] == '_')) {
        return 0;
    }
    for (const char *c = name; *c; ++c) {
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') ||
              *c == '_')) {
            return 0;
        }
    }
    for (size_t i = 0; i < sizeof reserved / sizeof reserved[0]; ++i) {
        if (strcmp(reserved[i], name) == 0) {
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ variables */

int hem_design_vars(const cJSON *doc, HemDesignVars *out, char *err, size_t n) {
    memset(out, 0, sizeof *out);
    const cJSON *list = item(doc, "variables");
    const int count = cJSON_GetArraySize(list);
    if (count <= 0) {
        return 0;
    }
    out->v = (HemVariable *)calloc((size_t)count, sizeof *out->v);
    out->ids = (char **)calloc((size_t)count, sizeof *out->ids);
    if (!out->v || !out->ids) {
        hem_design_vars_free(out);
        return derr(err, n, "out of memory");
    }
    out->n = count;
    int i = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, list) {
        const char *nm = sget(it, "name");
        const char *ex = sget(it, "expression");
        const char *id = sget(it, "id");
        out->v[i].name = nm ? nm : "";
        out->v[i].expression = ex ? ex : "";
        out->ids[i] = (char *)malloc(17);
        if (out->ids[i]) {
            snprintf(out->ids[i], 17, "%s", id ? id : "");
        }
        ++i;
    }
    if (hem_variables_eval(out->v, out->n, err, n) < 0) {
        hem_design_vars_free(out);
        return -1;
    }
    return 0;
}

void hem_design_vars_free(HemDesignVars *vars) {
    for (int i = 0; vars->ids && i < vars->n; ++i) {
        free(vars->ids[i]);
    }
    free(vars->ids);
    free(vars->v);
    memset(vars, 0, sizeof *vars);
}

static int lookup(void *ctx, const char *name, HemQuantity *out) {
    const HemDesignVars *vars = (const HemDesignVars *)ctx;
    for (int i = 0; vars && i < vars->n; ++i) {
        if (strcmp(vars->v[i].name, name) == 0) {
            if (!vars->v[i].ok) {
                return -2;
            }
            *out = vars->v[i].value;
            return 0;
        }
    }
    return -1;
}

int hem_design_eval(const HemDesignVars *vars, const char *text, HemDesignQty want, double *out,
                    char *err, size_t n) {
    if (!text || !text[0]) {
        return derr(err, n, "an empty expression");
    }
    HemQuantity q;
    char msg[256];
    if (hem_expr_eval(text, lookup, (void *)vars, &q, msg, sizeof msg) != 0) {
        return derr(err, n, "'%.80s': %s", text, msg);
    }
    const int plain = q.dim[0] == 0 && q.dim[1] == 0;
    int ok = plain;
    if (want == HEM_QTY_LENGTH) {
        ok |= q.dim[0] == 1 && q.dim[1] == 0;
    } else if (want == HEM_QTY_ANGLE) {
        ok |= q.dim[0] == 0 && q.dim[1] == 1;
    }
    if (!ok) {
        char dn[64];
        return derr(err, n, "'%.80s' is %s; %s is needed here", text,
                    hem_dim_name(q.dim, dn, sizeof dn),
                    want == HEM_QTY_LENGTH  ? "a length"
                    : want == HEM_QTY_ANGLE ? "an angle"
                                            : "a number");
    }
    *out = q.value;
    return 0;
}

int hem_design_con_is_dimension(HemSkCon kind) {
    return kind >= HEM_SKC_DISTANCE;
}

HemDesignQty hem_design_con_qty(HemSkCon kind) {
    return kind == HEM_SKC_ANGLE ? HEM_QTY_ANGLE : HEM_QTY_LENGTH;
}

/* The shortest text that reads back to the same double, with trailing zeros removed. */
static void shortest(double v, char *buf, size_t size) {
    for (int p = 6; p <= 17; ++p) {
        snprintf(buf, size, "%.*g", p, v);
        if (strtod(buf, NULL) == v) {
            return;
        }
    }
}

void hem_design_format(double v, HemDesignQty q, char *buf, size_t size) {
    char num[48];
    if (q == HEM_QTY_LENGTH) {
        const double mm = v * 1000.0;
        /* millimetres to a nanometre, which is what people type */
        shortest(round(mm * 1e6) / 1e6, num, sizeof num);
        snprintf(buf, size, "%s mm", num);
    } else if (q == HEM_QTY_ANGLE) {
        shortest(round(v * 180.0 / PI * 1e9) / 1e9, num, sizeof num);
        snprintf(buf, size, "%s deg", num);
    } else {
        shortest(v, num, sizeof num);
        snprintf(buf, size, "%s", num);
    }
}

/* Replace whole-name tokens `from` by `to` in text (names right after a number are units).
 * A new string (caller frees), or NULL when nothing changed. */
static char *rename_in(const char *text, const char *from, const char *to) {
    const size_t len = strlen(text), fl = strlen(from), tl = strlen(to);
    /* room for every name replaced: the text can grow by at most tl per byte */
    const size_t cap = (len + 1) * (tl + 1);
    size_t used = 0;
    int changed = 0;
    char *out = (char *)malloc(cap);
    if (!out) {
        return NULL;
    }
    int after_number = 0;
    size_t i = 0;
    while (i < len) {
        const char c = text[i];
        const int start = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
        if (start) {
            size_t e = i;
            while (e < len &&
                   ((text[e] >= 'a' && text[e] <= 'z') || (text[e] >= 'A' && text[e] <= 'Z') ||
                    (text[e] >= '0' && text[e] <= '9') || text[e] == '_')) {
                ++e;
            }
            const int hit = !after_number && e - i == fl && memcmp(text + i, from, fl) == 0;
            const char *src = hit ? to : text + i;
            const size_t sl = hit ? tl : e - i;
            memcpy(out + used, src, sl);
            used += sl;
            changed |= hit;
            after_number = 0;
            i = e;
            continue;
        }
        if ((c >= '0' && c <= '9') || c == '.') {
            /* a number, its exponent included */
            while (i < len && ((text[i] >= '0' && text[i] <= '9') || text[i] == '.')) {
                out[used++] = text[i++];
            }
            if (i < len && (text[i] == 'e' || text[i] == 'E') && i + 1 < len &&
                ((text[i + 1] >= '0' && text[i + 1] <= '9') || text[i + 1] == '+' ||
                 text[i + 1] == '-')) {
                out[used++] = text[i++];
                out[used++] = text[i++];
                while (i < len && text[i] >= '0' && text[i] <= '9') {
                    out[used++] = text[i++];
                }
            }
            after_number = 1;
            continue;
        }
        if (c != ' ' && c != '\t') {
            after_number = 0;
        }
        out[used++] = c;
        ++i;
    }
    out[used] = 0;
    if (!changed) {
        free(out);
        return NULL;
    }
    return out;
}

static int rename_key(cJSON *o, const char *key, const char *from, const char *to) {
    const char *t = sget(o, key);
    char *r = t ? rename_in(t, from, to) : NULL;
    if (!r) {
        return 0;
    }
    cJSON_ReplaceItemInObjectCaseSensitive(o, key, cJSON_CreateString(r));
    free(r);
    return 1;
}

int hem_design_rename_variable(cJSON *doc, const char *from, const char *to) {
    int n = 0;
    cJSON *it;
    cJSON_ArrayForEach(it, item(doc, "variables")) {
        n += rename_key(it, "expression", from, to);
    }
    cJSON_ArrayForEach(it, item(doc, "datums")) {
        n += rename_key(it, "offset", from, to);
    }
    cJSON_ArrayForEach(it, item(doc, "sketches")) {
        cJSON *k;
        cJSON_ArrayForEach(k, item(it, "constraints")) {
            n += rename_key(k, "value", from, to);
        }
    }
    return n;
}

typedef struct Uses {
    const char *name;
    int hit;
} Uses;

static void uses_visit(void *ctx, const char *name) {
    Uses *u = (Uses *)ctx;
    u->hit |= strcmp(u->name, name) == 0;
}

static int text_uses(const char *text, const char *name) {
    Uses u = {name, 0};
    char e[64];
    if (text) {
        (void)hem_expr_names(text, uses_visit, &u, e, sizeof e);
    }
    return u.hit;
}

static void add_path(cJSON *arr, const char *a, const char *b, const char *c, const char *d) {
    char p[400];
    if (c) {
        snprintf(p, sizeof p, "%s/%s/%s/%s", a, b, c, d);
    } else {
        snprintf(p, sizeof p, "%s/%s", a, b);
    }
    cJSON_AddItemToArray(arr, cJSON_CreateString(p));
}

cJSON *hem_design_variable_users(const cJSON *doc, const char *name) {
    cJSON *out = cJSON_CreateArray();
    const cJSON *it;
    cJSON_ArrayForEach(it, item(doc, "variables")) {
        const char *nm = sget(it, "name");
        if (nm && strcmp(nm, name) != 0 && text_uses(sget(it, "expression"), name)) {
            add_path(out, "variables", nm, NULL, NULL);
        }
    }
    cJSON_ArrayForEach(it, item(doc, "datums")) {
        if (text_uses(sget(it, "offset"), name)) {
            add_path(out, "datums", sget(it, "name") ? sget(it, "name") : "?", NULL, NULL);
        }
    }
    cJSON_ArrayForEach(it, item(doc, "sketches")) {
        const cJSON *k;
        cJSON_ArrayForEach(k, item(it, "constraints")) {
            if (text_uses(sget(k, "value"), name)) {
                add_path(out, "sketches", sget(it, "name") ? sget(it, "name") : "?", "constraints",
                         sget(k, "name") ? sget(k, "name") : "?");
            }
        }
    }
    return out;
}

/* ------------------------------------------------------------------ building a sketch */

static int num2(const cJSON *v, double out[2]) {
    if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) != 2) {
        return -1;
    }
    for (int i = 0; i < 2; ++i) {
        const cJSON *x = cJSON_GetArrayItem(v, i);
        if (!cJSON_IsNumber(x) || !isfinite(x->valuedouble) || fabs(x->valuedouble) > 1e12) {
            return -1;
        }
        out[i] = x->valuedouble;
    }
    return 0;
}

/* Index of the item of `list` with this id (stored references are ids). */
static int by_id(const cJSON *list, const char *id) {
    if (!id) {
        return -1;
    }
    int i = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, list) {
        const char *x = sget(it, "id");
        if (x && strcmp(x, id) == 0) {
            return i;
        }
        ++i;
    }
    return -1;
}

static int names_ok(const cJSON *it, const char *where, char *err, size_t n) {
    const char *id = sget(it, "id");
    const char *nm = sget(it, "name");
    if (!cJSON_IsObject(it)) {
        return derr(err, n, "%s: must be an object", where);
    }
    if (!is_id(id)) {
        return derr(err, n, "%s: 'id' must be 16 lower-case hex digits", where);
    }
    if (!nm || !nm[0] || strlen(nm) >= HEM_SK_NAME_MAX || strchr(nm, '/')) {
        return derr(err, n, "%s: 'name' must be 1 to %d characters, without '/'", where,
                    HEM_SK_NAME_MAX - 1);
    }
    return 0;
}

/* An entity's origin (persistent naming, cad/sketch_edit.h): {op, op_id, from: [ids], key},
 * written by the editing operators. Absent: drawn directly. */
static int origin_read(const cJSON *o, HemSkEntity *x, const char *where, char *err, size_t n) {
    if (!o) {
        return 0;
    }
    const int op = hem_sketch_op_from_name(sget(o, "op"));
    const cJSON *from = item(o, "from"), *key = item(o, "key"), *opid = item(o, "op_id");
    if (!cJSON_IsObject(o) || op <= 0 || (from && !cJSON_IsArray(from)) ||
        cJSON_GetArraySize(from) > 2 || (key && !cJSON_IsNumber(key)) ||
        (opid && !(cJSON_IsString(opid) && is_id(opid->valuestring)))) {
        return derr(err, n,
                    "%s: 'origin' must be {op: an editing operation, op_id, from: up to two "
                    "entity ids, key: a number}",
                    where);
    }
    x->origin_op = op;
    x->origin_op_id = opid ? hem_design_id_value(opid->valuestring) : 0;
    for (int k = 0; k < cJSON_GetArraySize(from); ++k) {
        const cJSON *f = cJSON_GetArrayItem(from, k);
        if (!cJSON_IsString(f) || !is_id(f->valuestring)) {
            return derr(err, n, "%s: origin 'from' lists entity ids (16 hex digits)", where);
        }
        *(k ? &x->origin_from2 : &x->origin_from) = hem_design_id_value(f->valuestring);
    }
    x->origin_key = key ? key->valueint : 0;
    return 0;
}

static int build_entity(const cJSON *ents, const cJSON *e, int idx, HemSketch *s, char *err,
                        size_t n) {
    char where[160];
    snprintf(where, sizeof where, "entity %d (%.40s)", idx,
             sget(e, "name") ? sget(e, "name") : "?");
    if (names_ok(e, where, err, n) != 0) {
        return -1;
    }
    const int kind = hem_sketch_kind_from_name(sget(e, "kind"));
    if (kind < 0) {
        return derr(err, n, "%s: unknown kind '%.40s' (point, line, arc, circle, ellipse, spline)",
                    where, sget(e, "kind") ? sget(e, "kind") : "");
    }
    HemSkEntity x;
    memset(&x, 0, sizeof x);
    x.kind = (HemSkKind)kind;
    x.p[0] = x.p[1] = x.p[2] = -1;
    snprintf(x.name, sizeof x.name, "%s", sget(e, "name"));
    x.id = hem_design_id_value(sget(e, "id"));
    const cJSON *cons = item(e, "construction");
    if (cons && !cJSON_IsBool(cons)) {
        return derr(err, n, "%s: 'construction' must be true or false", where);
    }
    x.construction = cJSON_IsTrue(cons);
    if (origin_read(item(e, "origin"), &x, where, err, n) != 0) {
        return -1;
    }
    const cJSON *pts = item(e, "points");
    static const int want[HEM_SK_KIND_COUNT] = {0, 2, 3, 1, 2, -1};
    if (kind == HEM_SK_POINT) {
        if (num2(item(e, "at"), x.at) != 0) {
            return derr(err, n, "%s: a point needs 'at': [x, y] in metres", where);
        }
        if (pts) {
            return derr(err, n, "%s: a point has no 'points'", where);
        }
    } else {
        const int np = cJSON_GetArraySize(pts);
        if (!cJSON_IsArray(pts) || (want[kind] > 0 && np != want[kind]) ||
            (kind == HEM_SK_SPLINE && (np < 2 || np > 1000))) {
            static const char *const what[HEM_SK_KIND_COUNT] = {
                "",
                "two points (start, end)",
                "three points (centre, start, end)",
                "one point (the centre)",
                "two points (centre, end of the major semi-axis)",
                "2 to 1000 control points"};
            return derr(err, n, "%s: 'points' must list %s by id", where, what[kind]);
        }
        int *idx_of = (int *)malloc((size_t)np * sizeof(int));
        if (!idx_of) {
            return derr(err, n, "out of memory");
        }
        for (int k = 0; k < np; ++k) {
            const cJSON *r = cJSON_GetArrayItem(pts, k);
            const int j = cJSON_IsString(r) ? by_id(ents, r->valuestring) : -1;
            if (j < 0 || hem_sketch_kind_from_name(sget(cJSON_GetArrayItem(ents, j), "kind")) !=
                             HEM_SK_POINT) {
                free(idx_of);
                return derr(err, n, "%s: points[%d] '%.40s' is not the id of a point of the sketch",
                            where, k, cJSON_IsString(r) ? r->valuestring : "");
            }
            idx_of[k] = j;
        }
        if (kind == HEM_SK_SPLINE) {
            const cJSON *deg = item(e, "degree");
            x.degree = np - 1 < 3 ? np - 1 : 3;
            if (deg) {
                if (!cJSON_IsNumber(deg) || deg->valuedouble != floor(deg->valuedouble) ||
                    deg->valuedouble < 1 || deg->valuedouble > np - 1 || deg->valuedouble > 15) {
                    free(idx_of);
                    return derr(err, n, "%s: 'degree' must be a whole number from 1 to %d", where,
                                np - 1 < 15 ? np - 1 : 15);
                }
                x.degree = deg->valueint;
            }
            x.n = np;
            x.ctrl = idx_of;
            double *w = NULL, *kn = NULL;
            const cJSON *wa = item(e, "weights"), *ka = item(e, "knots");
            if (wa) {
                w = (double *)malloc((size_t)np * sizeof(double));
                if (!w || !cJSON_IsArray(wa) || cJSON_GetArraySize(wa) != np) {
                    free(w);
                    free(idx_of);
                    return derr(err, n, "%s: 'weights' must have one number per control point",
                                where);
                }
                for (int k = 0; k < np; ++k) {
                    const cJSON *v = cJSON_GetArrayItem(wa, k);
                    if (!cJSON_IsNumber(v) || !(v->valuedouble > 0.0) ||
                        !isfinite(v->valuedouble)) {
                        free(w);
                        free(idx_of);
                        return derr(err, n, "%s: weights must be positive numbers", where);
                    }
                    w[k] = v->valuedouble;
                }
            }
            if (ka) {
                const int nk = np + x.degree + 1;
                kn = (double *)malloc((size_t)nk * sizeof(double));
                if (!kn || !cJSON_IsArray(ka) || cJSON_GetArraySize(ka) != nk) {
                    free(kn);
                    free(w);
                    free(idx_of);
                    return derr(err, n, "%s: 'knots' must have %d numbers (points + degree + 1)",
                                where, nk);
                }
                for (int k = 0; k < nk; ++k) {
                    const cJSON *v = cJSON_GetArrayItem(ka, k);
                    if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble) ||
                        (k > 0 && v->valuedouble < kn[k - 1])) {
                        free(kn);
                        free(w);
                        free(idx_of);
                        return derr(err, n, "%s: knots must be finite and not decreasing", where);
                    }
                    kn[k] = v->valuedouble;
                }
            }
            x.w = w;
            x.knots = kn;
            const int r = hem_sketch_add_entity(s, &x);
            free(kn);
            free(w);
            free(idx_of);
            return r < 0 ? derr(err, n, "%s: not a valid spline", where) : 0;
        }
        for (int k = 0; k < np && k < 3; ++k) {
            x.p[k] = idx_of[k];
        }
        free(idx_of);
        if (kind == HEM_SK_CIRCLE || kind == HEM_SK_ELLIPSE) {
            const cJSON *r = item(e, "radius");
            if (!cJSON_IsNumber(r) || !(r->valuedouble > 0.0) || !isfinite(r->valuedouble) ||
                r->valuedouble > 1e12) {
                return derr(err, n, "%s: 'radius' must be a positive length in metres%s", where,
                            kind == HEM_SK_ELLIPSE ? " (the minor semi-axis)" : "");
            }
            x.radius = r->valuedouble;
        }
    }
    return hem_sketch_add_entity(s, &x) < 0 ? derr(err, n, "out of memory") : 0;
}

static int build_constraint(const cJSON *ents, const cJSON *k, int idx, const HemDesignVars *vars,
                            HemSketch *s, int *needs_orient, char *err, size_t n) {
    char where[160];
    snprintf(where, sizeof where, "constraint %d (%.40s)", idx,
             sget(k, "name") ? sget(k, "name") : "?");
    if (names_ok(k, where, err, n) != 0) {
        return -1;
    }
    const int kind = hem_sketch_con_from_name(sget(k, "kind"));
    if (kind < 0) {
        return derr(err, n, "%s: unknown kind '%.40s'", where,
                    sget(k, "kind") ? sget(k, "kind") : "");
    }
    HemSkConstraint c;
    memset(&c, 0, sizeof c);
    c.kind = (HemSkCon)kind;
    c.a = c.b = c.c = -1;
    c.sense = 1;
    c.end_a = c.end_b = -1;
    c.driving = 1;
    snprintf(c.name, sizeof c.name, "%s", sget(k, "name"));
    c.id = hem_design_id_value(sget(k, "id"));
    const cJSON *of = item(k, "of");
    const int no = cJSON_GetArraySize(of);
    if (!cJSON_IsArray(of) || no < 1 || no > 3) {
        return derr(err, n, "%s: 'of' must list 1 to 3 entities of the sketch by id", where);
    }
    int *slot[3] = {&c.a, &c.b, &c.c};
    for (int i = 0; i < no; ++i) {
        const cJSON *r = cJSON_GetArrayItem(of, i);
        const int j = cJSON_IsString(r) ? by_id(ents, r->valuestring) : -1;
        if (j < 0) {
            return derr(err, n, "%s: of[%d] '%.40s' is not the id of an entity of the sketch",
                        where, i, cJSON_IsString(r) ? r->valuestring : "");
        }
        *slot[i] = j;
    }
    const cJSON *drv = item(k, "driving");
    if (drv && !cJSON_IsBool(drv)) {
        return derr(err, n, "%s: 'driving' must be true or false", where);
    }
    const cJSON *val = item(k, "value");
    if (hem_design_con_is_dimension(c.kind)) {
        c.driving = !cJSON_IsFalse(drv);
        if (val && !cJSON_IsString(val)) {
            return derr(err, n, "%s: 'value' must be an expression in a string (\"25 mm\")", where);
        }
        if (c.driving) {
            if (!val) {
                return derr(err, n, "%s: a driving dimension needs a 'value'", where);
            }
            char msg[300];
            if (hem_design_eval(vars, val->valuestring, hem_design_con_qty(c.kind), &c.value, msg,
                                sizeof msg) != 0) {
                return derr(err, n, "%s: %s", where, msg);
            }
            if (c.kind != HEM_SKC_ANGLE && c.kind != HEM_SKC_HDISTANCE &&
                c.kind != HEM_SKC_VDISTANCE && c.value < 0.0) {
                return derr(err, n, "%s: the value must not be negative", where);
            }
        } else {
            /* driven: it only measures; the check needs a sensible value until the solver
             * writes the measured one */
            const cJSON *ms = item(k, "measured");
            char msg[300];
            if (cJSON_IsNumber(ms) && ms->valuedouble > 0.0) {
                c.value = ms->valuedouble;
            } else if (!val ||
                       hem_design_eval(vars, val->valuestring, hem_design_con_qty(c.kind), &c.value,
                                       msg, sizeof msg) != 0 ||
                       !(c.value > 0.0)) {
                c.value = c.kind == HEM_SKC_ANGLE ? 0.5 : 1.0;
            }
        }
    } else {
        if (val || drv) {
            return derr(err, n, "%s: a %s constraint has no 'value' or 'driving'", where,
                        hem_sketch_con_name(c.kind));
        }
    }
    const cJSON *at = item(k, "at");
    if (c.kind == HEM_SKC_FIX) {
        double a2[2];
        if (at) {
            if (num2(at, a2) != 0) {
                return derr(err, n, "%s: 'at' must be [x, y] in metres", where);
            }
            c.value = a2[0];
            c.value2 = a2[1];
        } else if (c.a >= 0 && c.a < s->n_ent) {
            c.value = s->ent[c.a].at[0];
            c.value2 = s->ent[c.a].at[1];
        }
    } else if (at) {
        return derr(err, n, "%s: only a fix constraint has 'at'", where);
    }
    const cJSON *sense = item(k, "sense");
    const cJSON *ends = item(k, "ends");
    if (sense) {
        if (!cJSON_IsNumber(sense) || sense->valuedouble != floor(sense->valuedouble) ||
            sense->valuedouble < -2 || sense->valuedouble > 1) {
            return derr(err, n, "%s: 'sense' must be -2, -1, 0 or 1", where);
        }
        c.sense = sense->valueint;
    }
    if (ends) {
        if (!cJSON_IsArray(ends) || cJSON_GetArraySize(ends) != 2) {
            return derr(err, n, "%s: 'ends' must be [a, b], each -1, 0 or 1", where);
        }
        for (int i = 0; i < 2; ++i) {
            const cJSON *v = cJSON_GetArrayItem(ends, i);
            if (!cJSON_IsNumber(v) || v->valuedouble != floor(v->valuedouble) ||
                v->valuedouble < -1 || v->valuedouble > 1) {
                return derr(err, n, "%s: 'ends' must be [a, b], each -1, 0 or 1", where);
            }
            *(i ? &c.end_b : &c.end_a) = v->valueint;
        }
    }
    *needs_orient = !sense && !ends;
    return hem_sketch_add_constraint(s, &c) < 0 ? derr(err, n, "out of memory") : 0;
}

int hem_design_sketch_build(const cJSON *sketch, const HemDesignVars *vars, HemSketch *out,
                            char *err, size_t n) {
    hem_sketch_init(out);
    const cJSON *ents = item(sketch, "entities");
    const cJSON *cons = item(sketch, "constraints");
    if (ents && !cJSON_IsArray(ents)) {
        return derr(err, n, "'entities' must be a list");
    }
    if (cons && !cJSON_IsArray(cons)) {
        return derr(err, n, "'constraints' must be a list");
    }
    if (cJSON_GetArraySize(ents) > 100000 || cJSON_GetArraySize(cons) > 100000) {
        return derr(err, n, "a sketch holds at most 100000 entities and 100000 constraints");
    }
    int i = 0;
    const cJSON *e;
    cJSON_ArrayForEach(e, ents) {
        if (build_entity(ents, e, i, out, err, n) != 0) {
            hem_sketch_free(out);
            return -1;
        }
        ++i;
    }
    i = 0;
    cJSON_ArrayForEach(e, cons) {
        int orient = 0;
        if (build_constraint(ents, e, i, vars, out, &orient, err, n) != 0) {
            hem_sketch_free(out);
            return -1;
        }
        if (orient) {
            hem_sketch_orient(out, i);
        }
        ++i;
    }
    char msg[256];
    if (hem_sketch_check(out, msg, sizeof msg) != 0) {
        hem_sketch_free(out);
        return derr(err, n, "%s", msg);
    }
    return 0;
}

/* ------------------------------------------------------------------ solving */

static double clean(double v) {
    return v == 0.0 ? 0.0 : v; /* no "-0" in files */
}

static void set_key(cJSON *o, const char *key, cJSON *v) {
    if (cJSON_GetObjectItemCaseSensitive(o, key)) {
        cJSON_ReplaceItemInObjectCaseSensitive(o, key, v);
    } else {
        cJSON_AddItemToObject(o, key, v);
    }
}

static cJSON *pair(double a, double b) {
    cJSON *arr = cJSON_CreateArray();
    cJSON_AddItemToArray(arr, cJSON_CreateNumber(clean(a)));
    cJSON_AddItemToArray(arr, cJSON_CreateNumber(clean(b)));
    return arr;
}

static int uses_sense(HemSkCon k) {
    return k == HEM_SKC_TANGENT || k == HEM_SKC_CURVATURE || k == HEM_SKC_DISTANCE;
}

int hem_design_sketch_solve(cJSON *sketch, const HemDesignVars *vars, const HemDesignDrag *drag,
                            cJSON **report, char *err, size_t n) {
    if (report) {
        *report = NULL;
    }
    HemSketch s;
    if (hem_design_sketch_build(sketch, vars, &s, err, n) != 0) {
        return -1;
    }
    HemSolveOptions o;
    hem_solve_options_init(&o);
    o.diagnose = 1;
    cJSON *ents = cJSON_GetObjectItemCaseSensitive(sketch, "entities");
    cJSON *cons = cJSON_GetObjectItemCaseSensitive(sketch, "constraints");
    if (drag) {
        const int p = hem_design_index(ents, drag->point);
        if (p < 0 || s.ent[p].kind != HEM_SK_POINT) {
            hem_sketch_free(&s);
            return derr(err, n, "no point '%.60s' in the sketch", drag->point ? drag->point : "");
        }
        o.drag = p;
        o.drag_to[0] = drag->to[0];
        o.drag_to[1] = drag->to[1];
    }
    HemSolveReport r;
    memset(&r, 0, sizeof r);
    const int rc = hem_sketch_solve(&s, &o, &r);
    /* geometry back into the items (the solver leaves it as it was when it fails) */
    if (rc == 0) {
        int i = 0;
        cJSON *e;
        cJSON_ArrayForEach(e, ents) {
            const HemSkEntity *x = &s.ent[i++];
            if (x->kind == HEM_SK_POINT) {
                set_key(e, "at", pair(x->at[0], x->at[1]));
            } else if (x->kind == HEM_SK_CIRCLE || x->kind == HEM_SK_ELLIPSE) {
                set_key(e, "radius", cJSON_CreateNumber(clean(x->radius)));
            }
        }
    }
    int i = 0;
    cJSON *k;
    cJSON_ArrayForEach(k, cons) {
        const HemSkConstraint *c = &s.con[i++];
        if (hem_design_con_is_dimension(c->kind) && rc == 0) {
            set_key(k, "measured", cJSON_CreateNumber(clean(c->value)));
        }
        if (uses_sense(c->kind)) {
            set_key(k, "sense", cJSON_CreateNumber(c->sense));
            set_key(k, "ends", pair(c->end_a, c->end_b));
        }
    }
    cJSON *b = cJSON_CreateObject();
    cJSON_AddStringToObject(b, "status", hem_sketch_status_name(r.status));
    cJSON_AddNumberToObject(b, "dof", r.dof);
    cJSON_AddNumberToObject(b, "unknowns", r.unknowns);
    cJSON_AddNumberToObject(b, "equations", r.equations);
    cJSON_AddNumberToObject(b, "components", r.components);
    cJSON *red = cJSON_AddArrayToObject(b, "redundant");
    for (int j = 0; j < r.n_redundant; ++j) {
        const char *id = sget(cJSON_GetArrayItem(cons, r.redundant[j]), "id");
        cJSON_AddItemToArray(red, cJSON_CreateString(id ? id : ""));
    }
    cJSON *con = cJSON_AddArrayToObject(b, "conflicting");
    for (int j = 0; j < r.n_conflicting; ++j) {
        const char *id = sget(cJSON_GetArrayItem(cons, r.conflicting[j]), "id");
        cJSON_AddItemToArray(con, cJSON_CreateString(id ? id : ""));
    }
    cJSON *fr = cJSON_AddArrayToObject(b, "free");
    for (int j = 0; r.entity_dof && j < s.n_ent; ++j) {
        if (r.entity_dof[j] > 0) {
            cJSON *f = cJSON_CreateObject();
            const char *id = sget(cJSON_GetArrayItem(ents, j), "id");
            cJSON_AddStringToObject(f, "entity", id ? id : "");
            cJSON_AddNumberToObject(f, "dof", r.entity_dof[j]);
            cJSON_AddItemToArray(fr, f);
        }
    }
    if (report) {
        *report = cJSON_Duplicate(b, 1);
        cJSON_AddNumberToObject(*report, "iterations", r.iterations);
        cJSON_AddNumberToObject(*report, "residual", isfinite(r.residual) ? r.residual : -1.0);
    }
    set_key(sketch, "solve", b);
    hem_solve_report_free(&r);
    hem_sketch_free(&s);
    return 0;
}

/* ------------------------------------------------------------------ the dependency graph */

typedef struct EdgeCtx {
    HemGraph *g;
    const cJSON *doc;
    const char *to;
} EdgeCtx;

static void var_edge(void *ctx, const char *name) {
    EdgeCtx *e = (EdgeCtx *)ctx;
    const cJSON *v = hem_design_find(item(e->doc, "variables"), name);
    const char *id = sget(v, "id");
    if (id) {
        char from[64];
        snprintf(from, sizeof from, "variables/%s", id);
        (void)hem_graph_edge(e->g, from, e->to);
    }
}

static void expr_edges(HemGraph *g, const cJSON *doc, const char *text, const char *to) {
    if (!text) {
        return;
    }
    EdgeCtx e = {g, doc, to};
    char msg[64];
    (void)hem_expr_names(text, var_edge, &e, msg, sizeof msg);
}

/* The graph of the design lists: variables -> variables, datums and sketches that use them;
 * datums -> datums based on them and sketches on them. */
static HemGraph *design_graph(const cJSON *doc) {
    HemGraph *g = hem_graph_new();
    if (!g) {
        return NULL;
    }
    char node[64];
    const cJSON *it;
    cJSON_ArrayForEach(it, item(doc, "variables")) {
        snprintf(node, sizeof node, "variables/%s", sget(it, "id") ? sget(it, "id") : "?");
        (void)hem_graph_node(g, node);
        expr_edges(g, doc, sget(it, "expression"), node);
    }
    cJSON_ArrayForEach(it, item(doc, "datums")) {
        snprintf(node, sizeof node, "datums/%s", sget(it, "id") ? sget(it, "id") : "?");
        (void)hem_graph_node(g, node);
        expr_edges(g, doc, sget(it, "offset"), node);
        const char *base = sget(it, "base");
        if (base && is_id(base)) {
            char from[64];
            snprintf(from, sizeof from, "datums/%s", base);
            (void)hem_graph_edge(g, from, node);
        }
    }
    cJSON_ArrayForEach(it, item(doc, "sketches")) {
        snprintf(node, sizeof node, "sketches/%s", sget(it, "id") ? sget(it, "id") : "?");
        (void)hem_graph_node(g, node);
        const char *plane = sget(it, "plane");
        if (plane && is_id(plane)) {
            char from[64];
            snprintf(from, sizeof from, "datums/%s", plane);
            (void)hem_graph_edge(g, from, node);
        }
        const cJSON *k;
        cJSON_ArrayForEach(k, item(it, "constraints")) {
            const cJSON *drv = item(k, "driving");
            if (!cJSON_IsFalse(drv)) {
                expr_edges(g, doc, sget(k, "value"), node);
            }
        }
    }
    return g;
}

/* ------------------------------------------------------------------ update */

static int same_value(const HemVariable *a, const HemVariable *b) {
    return a->ok == b->ok &&
           (!a->ok || (a->value.value == b->value.value && a->value.dim[0] == b->value.dim[0] &&
                       a->value.dim[1] == b->value.dim[1]));
}

/* The sketch without its solve block equals the other's. */
static int same_content(const cJSON *a, const cJSON *b) {
    cJSON *x = cJSON_Duplicate(a, 1), *y = cJSON_Duplicate(b, 1);
    cJSON_DeleteItemFromObjectCaseSensitive(x, "solve");
    cJSON_DeleteItemFromObjectCaseSensitive(y, "solve");
    const int same = x && y && cJSON_Compare(x, y, 1);
    cJSON_Delete(x);
    cJSON_Delete(y);
    return same;
}

int hem_design_update(const cJSON *before, cJSON *doc, const HemDesignDrag *drag, cJSON *result,
                      char *err, size_t n) {
    if (!hem_design_present(doc)) {
        return 0;
    }
    cJSON_ReplaceItemInObjectCaseSensitive(doc, "schema_version", cJSON_CreateNumber(3));
    HemDesignVars now, old;
    memset(&old, 0, sizeof old);
    if (hem_design_vars(doc, &now, err, n) != 0) {
        return -1;
    }
    for (int i = 0; i < now.n; ++i) {
        if (!now.v[i].ok) {
            derr(err, n, "variables/%s: %s", now.v[i].name, now.v[i].error);
            hem_design_vars_free(&now);
            return -1;
        }
    }
    char tmp[8];
    const int have_old = before && hem_design_vars(before, &old, tmp, sizeof tmp) == 0;
    /* variables whose value changed (or that are new) make their dependants dirty */
    HemGraph *g = design_graph(doc);
    int *dirty = NULL, *down = NULL, nd = 0, ndown = 0;
    const int nodes = g ? hem_graph_count(g) : 0;
    if (nodes > 0) {
        dirty = (int *)malloc((size_t)nodes * sizeof(int));
        down = (int *)malloc((size_t)nodes * sizeof(int));
    }
    for (int i = 0; dirty && i < now.n; ++i) {
        int changed = 1;
        for (int j = 0; have_old && j < old.n; ++j) {
            if (strcmp(old.ids[j], now.ids[i]) == 0) {
                changed = !same_value(&old.v[j], &now.v[i]);
            }
        }
        char node[64];
        snprintf(node, sizeof node, "variables/%s", now.ids[i]);
        const int at = hem_graph_find(g, node);
        if (changed && at >= 0) {
            dirty[nd++] = at;
        }
    }
    if (nd > 0 && down) {
        char cycle[256];
        ndown = hem_graph_downstream(g, dirty, nd, down, cycle, sizeof cycle);
        if (ndown < 0) {
            derr(err, n, "the design forms a cycle: %s", cycle);
            free(dirty);
            free(down);
            hem_graph_free(g);
            hem_design_vars_free(&now);
            if (have_old) {
                hem_design_vars_free(&old);
            }
            return -1;
        }
    }
    cJSON *solved = result ? cJSON_CreateArray() : NULL;
    int rc = 0;
    cJSON *sk;
    cJSON_ArrayForEach(sk, cJSON_GetObjectItemCaseSensitive(doc, "sketches")) {
        const char *id = sget(sk, "id");
        const char *nm = sget(sk, "name");
        const cJSON *was = before ? hem_design_find(item(before, "sketches"), id) : NULL;
        if (was && id && strcmp(sget(was, "id") ? sget(was, "id") : "", id) != 0) {
            was = NULL;
        }
        int need = !was || !same_content(was, sk) || !item(sk, "solve");
        char node[64];
        snprintf(node, sizeof node, "sketches/%s", id ? id : "?");
        const int at = g ? hem_graph_find(g, node) : -1;
        for (int j = 0; !need && j < ndown; ++j) {
            need = down[j] == at;
        }
        const int dragging =
            drag && drag->sketch && hem_design_find(item(doc, "sketches"), drag->sketch) == sk;
        if (!need && !dragging) {
            continue;
        }
        char msg[512];
        cJSON *rep = NULL;
        if (hem_design_sketch_solve(sk, &now, dragging ? drag : NULL, &rep, msg, sizeof msg) != 0) {
            rc = derr(err, n, "sketches/%s: %s", nm ? nm : "?", msg);
            break;
        }
        if (solved) {
            cJSON *one = cJSON_CreateObject();
            cJSON_AddStringToObject(one, "sketch", nm ? nm : "");
            cJSON_AddStringToObject(one, "id", id ? id : "");
            cJSON_AddItemToObject(one, "report", rep);
            rep = NULL;
            cJSON_AddItemToArray(solved, one);
        }
        cJSON_Delete(rep);
    }
    if (rc == 0) {
        rc = hem_design_check(doc, err, n); /* what the loader would refuse, refused now */
    }
    if (solved && rc == 0 && cJSON_GetArraySize(solved) > 0) {
        set_key(result, "solved", solved);
        solved = NULL;
    }
    cJSON_Delete(solved);
    free(dirty);
    free(down);
    hem_graph_free(g);
    hem_design_vars_free(&now);
    if (have_old) {
        hem_design_vars_free(&old);
    }
    return rc;
}

/* ------------------------------------------------------------------ datums and planes */

static int vec3_of(const cJSON *v, const double def[3], double out[3]) {
    if (!v) {
        memcpy(out, def, 3 * sizeof(double));
        return 0;
    }
    if (cJSON_IsNumber(v) && isfinite(v->valuedouble)) {
        out[0] = out[1] = out[2] = v->valuedouble;
        return 0;
    }
    if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) != 3) {
        return -1;
    }
    for (int i = 0; i < 3; ++i) {
        const cJSON *x = cJSON_GetArrayItem(v, i);
        if (!cJSON_IsNumber(x) || !isfinite(x->valuedouble) || fabs(x->valuedouble) > 1e12) {
            return -1;
        }
        out[i] = x->valuedouble;
    }
    return 0;
}

static double dot3(const double a[3], const double b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const double a[3], const double b[3], double o[3]) {
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

static int unit3(double v[3]) {
    const double l = sqrt(dot3(v, v));
    if (!(l > 1e-300) || !isfinite(l)) {
        return -1;
    }
    v[0] /= l;
    v[1] /= l;
    v[2] /= l;
    return 0;
}

/* x made perpendicular to the normal (another axis when it is parallel), then y = n x x. */
static void complete_frame(const double nrm[3], const double xin[3], double x[3], double y[3]) {
    double t[3] = {xin[0], xin[1], xin[2]};
    const double d = dot3(t, nrm);
    t[0] -= d * nrm[0];
    t[1] -= d * nrm[1];
    t[2] -= d * nrm[2];
    if (unit3(t) != 0) {
        const double alt[3] = {fabs(nrm[0]) < 0.9 ? 1.0 : 0.0, fabs(nrm[0]) < 0.9 ? 0.0 : 1.0, 0.0};
        const double e = dot3(alt, nrm);
        t[0] = alt[0] - e * nrm[0];
        t[1] = alt[1] - e * nrm[1];
        t[2] = alt[2] - e * nrm[2];
        (void)unit3(t);
    }
    memcpy(x, t, sizeof t);
    cross3(nrm, x, y);
}

static int builtin_plane(const char *p, double o[3], double x[3], double y[3], double nrm[3]) {
    static const double Z[3] = {0, 0, 0};
    static const double ex[3] = {1, 0, 0}, ey[3] = {0, 1, 0}, ez[3] = {0, 0, 1};
    const double *a, *b, *c;
    if (strcmp(p, "XY") == 0) {
        a = ex, b = ey, c = ez;
    } else if (strcmp(p, "YZ") == 0) {
        a = ey, b = ez, c = ex;
    } else if (strcmp(p, "ZX") == 0) {
        a = ez, b = ex, c = ey;
    } else {
        return -1;
    }
    memcpy(o, Z, sizeof Z);
    memcpy(x, a, 3 * sizeof(double));
    memcpy(y, b, 3 * sizeof(double));
    memcpy(nrm, c, 3 * sizeof(double));
    return 0;
}

static const char *method_of(const cJSON *d) {
    const char *m = sget(d, "method");
    return m ? m : "fixed";
}

static int plane_at(const cJSON *doc, const char *plane, int depth, const HemDesignVars *vars,
                    double o[3], double x[3], double y[3], double nrm[3], char *err, size_t n) {
    if (!plane || !plane[0]) {
        return derr(err, n, "no plane given");
    }
    if (builtin_plane(plane, o, x, y, nrm) == 0) {
        return 0;
    }
    if (depth > 64) {
        return derr(err, n, "datum planes refer to each other in a loop");
    }
    const cJSON *d = hem_design_find(item(doc, "datums"), plane);
    if (!d) {
        return derr(err, n, "no plane '%.60s' (XY, YZ, ZX or a plane datum)", plane);
    }
    const char *kind = sget(d, "kind");
    const char *m = method_of(d);
    const char *nm = sget(d, "name") ? sget(d, "name") : "?";
    if (!kind || (strcmp(kind, "plane") != 0 && strcmp(kind, "csys") != 0)) {
        return derr(err, n, "datum '%s' is not a plane or a coordinate system", nm);
    }
    static const double zero[3] = {0, 0, 0}, ez[3] = {0, 0, 1}, ex[3] = {1, 0, 0};
    if (strcmp(m, "fixed") == 0) {
        double xi[3];
        if (vec3_of(item(d, "origin"), zero, o) != 0 || vec3_of(item(d, "normal"), ez, nrm) != 0 ||
            vec3_of(item(d, "x_axis"), ex, xi) != 0) {
            return derr(err, n, "datum '%s': origin, normal and x_axis must be [x, y, z]", nm);
        }
        if (unit3(nrm) != 0) {
            return derr(err, n, "datum '%s': the normal must not be zero", nm);
        }
        complete_frame(nrm, xi, x, y);
        return 0;
    }
    if (strcmp(m, "offset") == 0) {
        const char *base = sget(d, "base");
        if (base && (strcmp(base, sget(d, "id") ? sget(d, "id") : "") == 0)) {
            return derr(err, n, "datum '%s' is offset from itself", nm);
        }
        if (plane_at(doc, base ? base : "XY", depth + 1, vars, o, x, y, nrm, err, n) != 0) {
            return -1;
        }
        double off = 0.0;
        const char *ex2 = sget(d, "offset");
        char msg[300];
        if (ex2 && hem_design_eval(vars, ex2, HEM_QTY_LENGTH, &off, msg, sizeof msg) != 0) {
            return derr(err, n, "datum '%s': offset %s", nm, msg);
        }
        for (int i = 0; i < 3; ++i) {
            o[i] += off * nrm[i];
        }
        return 0;
    }
    if (strcmp(m, "three_points") == 0) {
        double p1[3], p2[3], p3[3], a[3], b[3];
        if (vec3_of(item(d, "p1"), zero, p1) != 0 || vec3_of(item(d, "p2"), ex, p2) != 0 ||
            vec3_of(item(d, "p3"), (const double[3]){0, 1, 0}, p3) != 0) {
            return derr(err, n, "datum '%s': p1, p2 and p3 must be [x, y, z]", nm);
        }
        for (int i = 0; i < 3; ++i) {
            a[i] = p2[i] - p1[i];
            b[i] = p3[i] - p1[i];
        }
        cross3(a, b, nrm);
        if (unit3(nrm) != 0 || unit3(a) != 0) {
            return derr(err, n, "datum '%s': the three points must not lie on one line", nm);
        }
        memcpy(o, p1, sizeof p1);
        complete_frame(nrm, a, x, y);
        return 0;
    }
    return derr(err, n, "datum '%s': unknown method '%s'", nm, m);
}

int hem_design_plane(const cJSON *doc, const char *plane, double origin[3], double x[3],
                     double y[3], double normal[3], char *err, size_t n) {
    HemDesignVars vars;
    char e[8];
    const int have = hem_design_vars(doc, &vars, e, sizeof e) == 0;
    const int rc = plane_at(doc, plane, 0, have ? &vars : NULL, origin, x, y, normal, err, n);
    if (have) {
        hem_design_vars_free(&vars);
    }
    return rc;
}

/* ------------------------------------------------------------------ the loader's check */

static int check_unique(const cJSON *list, const char *where, char *err, size_t n) {
    int i = 0;
    const cJSON *a;
    cJSON_ArrayForEach(a, list) {
        int j = 0;
        const cJSON *b;
        cJSON_ArrayForEach(b, list) {
            if (j >= i) {
                break;
            }
            if (strcmp(sget(a, "name"), sget(b, "name")) == 0) {
                return derr(err, n, "%s: two items are called '%s'", where, sget(a, "name"));
            }
            ++j;
        }
        ++i;
    }
    return 0;
}

typedef struct IdSet {
    uint64_t *v;
    int n, cap;
} IdSet;

static int id_add(IdSet *s, const char *id) {
    if (s->n == s->cap) {
        const int cap = s->cap ? 2 * s->cap : 64;
        uint64_t *nv = (uint64_t *)realloc(s->v, (size_t)cap * sizeof *nv);
        if (!nv) {
            return -1;
        }
        s->v = nv;
        s->cap = cap;
    }
    s->v[s->n++] = hem_design_id_value(id);
    return 0;
}

static int cmp_u64(const void *a, const void *b) {
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static int check_list_items(const cJSON *list, const char *key, IdSet *ids, char *err, size_t n) {
    if (!cJSON_IsArray(list)) {
        return derr(err, n, "%s: must be a list", key);
    }
    int i = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, list) {
        char where[96];
        snprintf(where, sizeof where, "%s[%d]", key, i++);
        if (names_ok(it, where, err, n) != 0 || id_add(ids, sget(it, "id")) != 0) {
            return -1;
        }
    }
    return check_unique(list, key, err, n);
}

static int strict_keys(const cJSON *o, const char *const *keys, int nk, const char *where,
                       char *err, size_t n) {
    for (const cJSON *it = o->child; it; it = it->next) {
        int known = 0;
        for (int i = 0; i < nk; ++i) {
            known |= strcmp(keys[i], it->string) == 0;
        }
        if (!known) {
            return derr(err, n, "%s: unknown key '%s'", where, it->string);
        }
    }
    return 0;
}

static int check_datum(const cJSON *doc, const cJSON *d, const HemDesignVars *vars, char *err,
                       size_t n) {
    static const char *const keys[] = {"id",     "name",   "kind",      "method", "origin",
                                       "normal", "x_axis", "direction", "p1",     "p2",
                                       "p3",     "base",   "offset",    "frame",  "description"};
    char where[96];
    snprintf(where, sizeof where, "datums/%s", sget(d, "name"));
    if (strict_keys(d, keys, (int)(sizeof keys / sizeof keys[0]), where, err, n) != 0) {
        return -1;
    }
    const char *kind = sget(d, "kind");
    const char *m = method_of(d);
    static const char *const kinds[] = {"plane", "axis", "point", "csys"};
    static const char *const methods[] = {"fixed|offset|three_points", "fixed|two_points", "fixed",
                                          "fixed"};
    int k = -1;
    for (int i = 0; kind && i < 4; ++i) {
        if (strcmp(kinds[i], kind) == 0) {
            k = i;
        }
    }
    if (k < 0) {
        return derr(err, n, "%s: 'kind' must be plane, axis, point or csys", where);
    }
    char ms[64];
    snprintf(ms, sizeof ms, "|%s|", methods[k]);
    char mm[40];
    snprintf(mm, sizeof mm, "|%.30s|", m);
    if (!strstr(ms, mm)) {
        return derr(err, n, "%s: a %s's 'method' is one of %s", where, kind, methods[k]);
    }
    static const char *const vecs[] = {"origin", "normal", "x_axis", "direction", "p1", "p2", "p3"};
    for (int i = 0; i < 7; ++i) {
        double v[3];
        static const double z[3] = {0, 0, 0};
        if (vec3_of(item(d, vecs[i]), z, v) != 0) {
            return derr(err, n, "%s: '%s' must be [x, y, z] in metres", where, vecs[i]);
        }
    }
    const char *frame = sget(d, "frame");
    if (item(d, "frame") && !frame) {
        return derr(err, n, "%s: 'frame' must be the name of a frame", where);
    }
    if (frame && frame[0] && !hem_design_find(item(doc, "frames"), frame)) {
        return derr(err, n, "%s: no frame '%.60s' in the scene", where, frame);
    }
    const cJSON *base = item(d, "base");
    if (base && !cJSON_IsString(base)) {
        return derr(err, n, "%s: 'base' must be XY, YZ, ZX or the id of a plane datum", where);
    }
    if (cJSON_IsString(base)) {
        double o[3], x[3], y[3], z[3];
        if (builtin_plane(base->valuestring, o, x, y, z) != 0 && !is_id(base->valuestring)) {
            return derr(err, n, "%s: 'base' must be XY, YZ, ZX or the id of a plane datum", where);
        }
    }
    const cJSON *off = item(d, "offset");
    if (off && !cJSON_IsString(off)) {
        return derr(err, n, "%s: 'offset' must be an expression in a string (\"10 mm\")", where);
    }
    if (k == 1) { /* axis */
        double a[3], b[3];
        static const double z[3] = {0, 0, 0}, ez[3] = {0, 0, 1};
        if (strcmp(m, "fixed") == 0) {
            (void)vec3_of(item(d, "direction"), ez, a);
            if (unit3(a) != 0) {
                return derr(err, n, "%s: the direction must not be zero", where);
            }
        } else {
            (void)vec3_of(item(d, "p1"), z, a);
            (void)vec3_of(item(d, "p2"), ez, b);
            double t[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            if (unit3(t) != 0) {
                return derr(err, n, "%s: the two points must differ", where);
            }
        }
        return 0;
    }
    if (k == 0 || k == 3) {
        double o[3], x[3], y[3], z[3];
        char msg[300];
        if (plane_at(doc, sget(d, "id"), 0, vars, o, x, y, z, msg, sizeof msg) != 0) {
            return derr(err, n, "%s: %s", where, msg);
        }
    }
    return 0;
}

int hem_design_check(const cJSON *doc, char *err, size_t n) {
    if (!hem_design_present(doc)) {
        return 0;
    }
    IdSet ids = {NULL, 0, 0};
    int rc = 0;
    HemDesignVars vars;
    memset(&vars, 0, sizeof vars);
    int have_vars = 0;
    for (int l = 0; l < HEM_DESIGN_LIST_COUNT && rc == 0; ++l) {
        const cJSON *list = item(doc, k_lists[l]);
        if (list) {
            rc = check_list_items(list, k_lists[l], &ids, err, n);
        }
    }
    /* variables */
    const cJSON *it;
    cJSON_ArrayForEach(it, (rc == 0 ? item(doc, "variables") : NULL)) {
        static const char *const keys[] = {"id", "name", "expression", "description"};
        char where[96];
        snprintf(where, sizeof where, "variables/%s", sget(it, "name"));
        if (strict_keys(it, keys, 4, where, err, n) != 0) {
            rc = -1;
            break;
        }
        if (!hem_design_var_name_ok(sget(it, "name"))) {
            rc = derr(err, n,
                      "%s: a variable's name is letters, digits and _, not starting with a digit, "
                      "and not pi, a unit or a function",
                      where);
            break;
        }
        if (!sget(it, "expression")) {
            rc = derr(err, n, "%s: needs an 'expression' (\"25 mm\", \"width / 2\")", where);
            break;
        }
        if (item(it, "description") && !sget(it, "description")) {
            rc = derr(err, n, "%s: 'description' must be text", where);
            break;
        }
    }
    if (rc == 0) {
        rc = hem_design_vars(doc, &vars, err, n);
        have_vars = rc == 0;
    }
    for (int i = 0; rc == 0 && i < vars.n; ++i) {
        if (!vars.v[i].ok) {
            rc = derr(err, n, "variables/%s: %s", vars.v[i].name, vars.v[i].error);
        }
    }
    cJSON_ArrayForEach(it, (rc == 0 ? item(doc, "datums") : NULL)) {
        if (check_datum(doc, it, &vars, err, n) != 0) {
            rc = -1;
            break;
        }
    }
    cJSON_ArrayForEach(it, (rc == 0 ? item(doc, "sketches") : NULL)) {
        static const char *const keys[] = {"id",          "name",  "plane",      "entities",
                                           "constraints", "solve", "description"};
        char where[96];
        snprintf(where, sizeof where, "sketches/%s", sget(it, "name"));
        if (strict_keys(it, keys, 7, where, err, n) != 0) {
            rc = -1;
            break;
        }
        const char *plane = sget(it, "plane");
        double o[3], x[3], y[3], z[3];
        char msg[400];
        if (item(it, "plane") && !plane) {
            rc = derr(err, n, "%s: 'plane' must be XY, YZ, ZX or the id of a plane datum", where);
            break;
        }
        if (plane && builtin_plane(plane, o, x, y, z) != 0 &&
            (!is_id(plane) || plane_at(doc, plane, 0, &vars, o, x, y, z, msg, sizeof msg) != 0)) {
            rc = derr(err, n, "%s: 'plane' must be XY, YZ, ZX or the id of a plane datum%s%s",
                      where, is_id(plane) ? ": " : "", is_id(plane) ? msg : "");
            break;
        }
        const cJSON *solve = item(it, "solve");
        if (solve && !cJSON_IsObject(solve)) {
            rc = derr(err, n, "%s: 'solve' is the solver's report (an object)", where);
            break;
        }
        static const char *const ekeys[] = {"id",      "name",   "kind",   "construction",
                                            "at",      "points", "radius", "degree",
                                            "weights", "knots",  "origin"};
        static const char *const ckeys[] = {"id",      "name", "kind",  "of",   "value",
                                            "driving", "at",   "sense", "ends", "measured"};
        const cJSON *lists[2] = {item(it, "entities"), item(it, "constraints")};
        for (int l = 0; l < 2 && rc == 0; ++l) {
            if (lists[l] && !cJSON_IsArray(lists[l])) {
                rc = derr(err, n, "%s: '%s' must be a list", where, l ? "constraints" : "entities");
                break;
            }
            int i = 0;
            const cJSON *e;
            cJSON_ArrayForEach(e, lists[l]) {
                char w2[200];
                snprintf(w2, sizeof w2, "%s/%s[%d]", where, l ? "constraints" : "entities", i++);
                if (names_ok(e, w2, err, n) != 0 || id_add(&ids, sget(e, "id")) != 0 ||
                    strict_keys(e, l ? ckeys : ekeys, l ? 10 : 11, w2, err, n) != 0) {
                    rc = -1;
                    break;
                }
                const cJSON *ms = item(e, "measured");
                if (ms && (!cJSON_IsNumber(ms) || !isfinite(ms->valuedouble))) {
                    rc = derr(err, n, "%s: 'measured' must be a number", w2);
                    break;
                }
            }
            if (rc == 0) {
                rc = check_unique(lists[l], where, err, n);
            }
        }
        if (rc != 0) {
            break;
        }
        HemSketch s;
        if (hem_design_sketch_build(it, &vars, &s, msg, sizeof msg) != 0) {
            rc = derr(err, n, "%s: %s", where, msg);
            break;
        }
        hem_sketch_free(&s);
    }
    /* ids are unique across the document */
    if (rc == 0 && ids.n > 1) {
        qsort(ids.v, (size_t)ids.n, sizeof *ids.v, cmp_u64);
        for (int i = 1; i < ids.n; ++i) {
            if (ids.v[i] == ids.v[i - 1]) {
                char t[17];
                snprintf(t, sizeof t, "%016llx", (unsigned long long)ids.v[i]);
                rc = derr(err, n, "the id %s is used twice in the design", t);
                break;
            }
        }
    }
    free(ids.v);
    if (have_vars) {
        hem_design_vars_free(&vars);
    }
    return rc;
}

/* ------------------------------------------------------------------ curves for display */

int hem_design_entity_curve(const HemSketch *s, int i, HemCurve2 *c) {
    const HemSkEntity *e = &s->ent[i];
    const double *p0 = e->p[0] >= 0 ? s->ent[e->p[0]].at : NULL;
    const double *p1 = e->p[1] >= 0 ? s->ent[e->p[1]].at : NULL;
    if (e->kind != HEM_SK_SPLINE && e->kind != HEM_SK_POINT &&
        (!p0 || (!p1 && e->kind != HEM_SK_CIRCLE) || (e->kind == HEM_SK_ARC && e->p[2] < 0))) {
        return -1;
    }
    switch (e->kind) {
    case HEM_SK_LINE:
        *c = hem_curve2_line(p0, p1);
        return 0;
    case HEM_SK_ARC: {
        const double *p2 = s->ent[e->p[2]].at;
        const double r = hypot(p1[0] - p0[0], p1[1] - p0[1]);
        const double a0 = atan2(p1[1] - p0[1], p1[0] - p0[0]);
        double a1 = atan2(p2[1] - p0[1], p2[0] - p0[0]);
        for (int k = 0; k < 2 && a1 <= a0; ++k) { /* both from atan2: at most twice */
            a1 += 2.0 * PI;
        }
        if (!(r > 0.0)) {
            return -1;
        }
        *c = hem_curve2_arc(p0, r, a0, a1);
        return 0;
    }
    case HEM_SK_CIRCLE:
        if (!(e->radius > 0.0)) {
            return -1;
        }
        *c = hem_curve2_circle(p0, e->radius);
        return 0;
    case HEM_SK_ELLIPSE: {
        const double r = hypot(p1[0] - p0[0], p1[1] - p0[1]);
        if (!(r > 0.0) || !(e->radius > 0.0)) {
            return -1;
        }
        *c = hem_curve2_ellipse(p0, r, e->radius, atan2(p1[1] - p0[1], p1[0] - p0[0]), 0.0,
                                2.0 * PI);
        return 0;
    }
    case HEM_SK_SPLINE: {
        HemNurbs nb;
        if (hem_nurbs_alloc(&nb, 2, e->degree, e->n) != 0) {
            return -1;
        }
        for (int k = 0; k < e->n; ++k) {
            nb.ctrl[2 * k] = s->ent[e->ctrl[k]].at[0];
            nb.ctrl[2 * k + 1] = s->ent[e->ctrl[k]].at[1];
            nb.w[k] = e->w[k];
        }
        memcpy(nb.knots, e->knots, (size_t)(e->n + e->degree + 1) * sizeof(double));
        *c = hem_curve2_nurbs(nb);
        return 0;
    }
    default:
        return -1;
    }
}

static void to_world(const double o[3], const double x[3], const double y[3], double u, double v,
                     cJSON *arr) {
    for (int i = 0; i < 3; ++i) {
        cJSON_AddItemToArray(arr, cJSON_CreateNumber(clean(o[i] + u * x[i] + v * y[i])));
    }
}

cJSON *hem_design_sketch_curves(const cJSON *doc, const cJSON *sketch, double chord_tol) {
    HemDesignVars vars;
    char msg[256];
    if (hem_design_vars(doc, &vars, msg, sizeof msg) != 0) {
        return NULL;
    }
    HemSketch s;
    if (hem_design_sketch_build(sketch, &vars, &s, msg, sizeof msg) != 0) {
        hem_design_vars_free(&vars);
        return NULL;
    }
    double o[3], x[3], y[3], z[3];
    const char *plane = sget(sketch, "plane");
    if (hem_design_plane(doc, plane ? plane : "XY", o, x, y, z, msg, sizeof msg) != 0) {
        builtin_plane("XY", o, x, y, z);
    }
    if (!(chord_tol > 0.0)) {
        chord_tol = 1e-5;
    }
    cJSON *out = cJSON_CreateObject();
    cJSON *pl = cJSON_AddObjectToObject(out, "plane");
    cJSON_AddItemToObject(pl, "origin", cJSON_CreateDoubleArray(o, 3));
    cJSON_AddItemToObject(pl, "x_axis", cJSON_CreateDoubleArray(x, 3));
    cJSON_AddItemToObject(pl, "y_axis", cJSON_CreateDoubleArray(y, 3));
    cJSON_AddItemToObject(pl, "normal", cJSON_CreateDoubleArray(z, 3));
    cJSON *curves = cJSON_AddArrayToObject(out, "curves");
    cJSON *points = cJSON_AddArrayToObject(out, "points");
    for (int i = 0; i < s.n_ent; ++i) {
        const HemSkEntity *e = &s.ent[i];
        const char *id = sget(cJSON_GetArrayItem(item(sketch, "entities"), i), "id");
        if (e->kind == HEM_SK_POINT) {
            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "entity", id ? id : "");
            cJSON_AddStringToObject(p, "name", e->name);
            cJSON_AddItemToObject(p, "at", pair(e->at[0], e->at[1]));
            cJSON *w = cJSON_AddArrayToObject(p, "world");
            to_world(o, x, y, e->at[0], e->at[1], w);
            cJSON_AddItemToArray(points, p);
            continue;
        }
        HemCurve2 c;
        memset(&c, 0, sizeof c);
        if (hem_design_entity_curve(&s, i, &c) != 0) {
            continue;
        }
        double *pts = NULL, *ts = NULL;
        const int np = hem_curve2_tessellate(&c, chord_tol, 0.2, &pts, &ts);
        if (np > 0) {
            cJSON *cv = cJSON_CreateObject();
            cJSON_AddStringToObject(cv, "entity", id ? id : "");
            cJSON_AddStringToObject(cv, "name", e->name);
            cJSON_AddStringToObject(cv, "kind", hem_sketch_kind_name(e->kind));
            cJSON_AddBoolToObject(cv, "construction", e->construction);
            cJSON_AddBoolToObject(cv, "closed", hem_curve2_closed(&c));
            cJSON *pa = cJSON_AddArrayToObject(cv, "points");
            cJSON *wa = cJSON_AddArrayToObject(cv, "world");
            for (int k = 0; k < np; ++k) {
                cJSON_AddItemToArray(pa, cJSON_CreateNumber(clean(pts[2 * k])));
                cJSON_AddItemToArray(pa, cJSON_CreateNumber(clean(pts[2 * k + 1])));
                to_world(o, x, y, pts[2 * k], pts[2 * k + 1], wa);
            }
            cJSON_AddItemToArray(curves, cv);
        }
        free(pts);
        free(ts);
        hem_curve2_free(&c);
    }
    hem_sketch_free(&s);
    hem_design_vars_free(&vars);
    return out;
}
