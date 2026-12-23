/*
 * The design operators (sketch_ops.h): variable.*, datum.* and sketch.*. Each edits the JSON of
 * the document; hem_operator_run then solves what the change touched (hem_design_update), so
 * an operator only has to put the right items in place. Items are created with ids minted from
 * the document (hem_doc_mint_id) and found by id or name; references are stored by id.
 */
#include "cad/sketch_ops.h"

#include "cad/design.h"
#include "cad/sketch_edit.h"
#include "doc/tools.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int oerr(char *err, size_t n, const char *fmt, ...) {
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

static const cJSON *pget(const cJSON *o, const char *key) {
    return cJSON_GetObjectItemCaseSensitive(o, key);
}

static cJSON *list_of(cJSON *doc, const char *key) {
    cJSON *a = cJSON_GetObjectItemCaseSensitive(doc, key);
    if (!cJSON_IsArray(a)) {
        cJSON_DeleteItemFromObjectCaseSensitive(doc, key);
        a = cJSON_AddArrayToObject(doc, key);
    }
    return a;
}

static void put(cJSON *o, const char *key, cJSON *v) {
    if (cJSON_GetObjectItemCaseSensitive(o, key)) {
        cJSON_ReplaceItemInObjectCaseSensitive(o, key, v);
    } else {
        cJSON_AddItemToObject(o, key, v);
    }
}

/* A seed for documents that have none yet: from their content, so the same document gives the
 * same ids wherever the operator runs (the app, MCP, a test). */
static uint64_t content_seed(const cJSON *doc) {
    char *t = cJSON_PrintUnformatted(doc);
    uint64_t h = 1469598103934665603ull;
    for (const char *c = t; c && *c; ++c) {
        h = (h ^ (unsigned char)*c) * 1099511628211ull;
    }
    cJSON_free(t);
    return h;
}

static int mint(cJSON *doc, char id[HEM_DOC_ID_LEN + 1], char *err, size_t n) {
    const uint64_t seed = cJSON_GetObjectItemCaseSensitive(doc, "ids") ? 0 : content_seed(doc);
    if (hem_doc_mint_id(doc, seed, id) != 0) {
        return oerr(err, n, "the document's 'ids' are damaged: no new id can be made");
    }
    return 0;
}

static cJSON *sketch_of(cJSON *doc, const cJSON *p, char *err, size_t n) {
    const char *ref = sget(p, "sketch");
    cJSON *sk = hem_design_find(cJSON_GetObjectItemCaseSensitive(doc, "sketches"), ref);
    if (!sk) {
        oerr(err, n, "no sketch '%s' in the document", ref ? ref : "");
    }
    return sk;
}

static cJSON *entities(cJSON *sk) {
    return list_of(sk, "entities");
}

static cJSON *constraints(cJSON *sk) {
    return list_of(sk, "constraints");
}

static int name_free(const cJSON *list, const char *name, const cJSON *except) {
    const cJSON *it;
    cJSON_ArrayForEach(it, list) {
        const char *nm = sget(it, "name");
        if (it != except && nm && strcmp(nm, name) == 0) {
            return 0;
        }
    }
    return 1;
}

static int check_item_name(const char *name, char *err, size_t n) {
    if (!name[0] || strlen(name) >= HEM_SK_NAME_MAX || strchr(name, '/') || hem_doc_is_id(name)) {
        return oerr(err, n,
                    "'%s' cannot be a name: 1 to %d characters, no '/', not 16 hex digits (an id)",
                    name, HEM_SK_NAME_MAX - 1);
    }
    return 0;
}

/* A new item {id, name} for a list: the given name (unique) or stem + number. */
static cJSON *new_item(cJSON *doc, cJSON *list, const char *name, const char *stem, char *err,
                       size_t n) {
    char nm[HEM_SK_NAME_MAX];
    if (name && name[0]) {
        if (check_item_name(name, err, n) != 0) {
            return NULL;
        }
        if (!name_free(list, name, NULL)) {
            oerr(err, n, "there is already an item called '%s'", name);
            return NULL;
        }
        snprintf(nm, sizeof nm, "%s", name);
    } else {
        hem_design_unique_name(list, stem, nm, sizeof nm);
    }
    char id[HEM_DOC_ID_LEN + 1];
    if (mint(doc, id, err, n) != 0) {
        return NULL;
    }
    cJSON *it = cJSON_CreateObject();
    cJSON_AddStringToObject(it, "id", id);
    cJSON_AddStringToObject(it, "name", nm);
    cJSON_AddItemToArray(list, it);
    return it;
}

static void report_item(cJSON *result, const cJSON *it) {
    cJSON_AddStringToObject(result, "id", sget(it, "id") ? sget(it, "id") : "");
    cJSON_AddStringToObject(result, "name", sget(it, "name") ? sget(it, "name") : "");
}

/* ------------------------------------------------------------------ variables */

static int exec_var_set(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *name = sget(p, "name");
    const char *expr = sget(p, "expression");
    const char *to = sget(p, "new_name");
    const char *desc = sget(p, "description");
    cJSON *vars = list_of(doc, "variables");
    cJSON *v = hem_design_find(vars, name);
    if (!v) {
        if (!hem_design_var_name_ok(name)) {
            return oerr(err, n,
                        "'%s' cannot be a variable's name: letters, digits and _, not starting "
                        "with a digit, and not pi, a unit or a function",
                        name ? name : "");
        }
        if (!expr) {
            return oerr(err, n, "a new variable needs an 'expression' (\"25 mm\", \"width / 2\")");
        }
        if (!(v = new_item(doc, vars, name, "v", err, n))) {
            return -1;
        }
    }
    if (expr) {
        put(v, "expression", cJSON_CreateString(expr));
    }
    if (desc) {
        if (desc[0]) {
            put(v, "description", cJSON_CreateString(desc));
        } else {
            cJSON_DeleteItemFromObjectCaseSensitive(v, "description");
        }
    }
    if (to && to[0] && strcmp(to, sget(v, "name")) != 0) {
        if (!hem_design_var_name_ok(to)) {
            return oerr(err, n,
                        "'%s' cannot be a variable's name: letters, digits and _, not starting "
                        "with a digit, and not pi, a unit or a function",
                        to);
        }
        if (!name_free(vars, to, v)) {
            return oerr(err, n, "there is already a variable called '%s'", to);
        }
        char old[HEM_SK_NAME_MAX];
        snprintf(old, sizeof old, "%s", sget(v, "name"));
        put(v, "name", cJSON_CreateString(to));
        cJSON_AddNumberToObject(result, "expressions_renamed",
                                hem_design_rename_variable(doc, old, to));
    }
    HemDesignVars vs;
    if (hem_design_vars(doc, &vs, err, n) != 0) {
        return -1;
    }
    int rc = 0;
    for (int i = 0; i < vs.n; ++i) {
        if (strcmp(vs.ids[i], sget(v, "id")) == 0) {
            if (!vs.v[i].ok) {
                rc = oerr(err, n, "%s: %s", vs.v[i].name, vs.v[i].error);
            } else {
                char q[64];
                hem_quantity_format(&vs.v[i].value, q, sizeof q);
                cJSON_AddStringToObject(result, "value", q);
            }
        }
    }
    hem_design_vars_free(&vs);
    report_item(result, v);
    return rc;
}

static int exec_var_remove(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *vars = cJSON_GetObjectItemCaseSensitive(doc, "variables");
    const int i = hem_design_index(vars, sget(p, "variable"));
    if (i < 0) {
        return oerr(err, n, "no variable '%s'", sget(p, "variable") ? sget(p, "variable") : "");
    }
    const char *name = sget(cJSON_GetArrayItem(vars, i), "name");
    cJSON *users = hem_design_variable_users(doc, name);
    if (cJSON_GetArraySize(users) > 0) {
        char *t = cJSON_PrintUnformatted(users);
        oerr(err, n, "'%s' is used by %s: change those first", name, t ? t : "others");
        cJSON_free(t);
        cJSON_Delete(users);
        return -1;
    }
    cJSON_Delete(users);
    report_item(result, cJSON_GetArrayItem(vars, i));
    cJSON_DeleteItemFromArray(vars, i);
    return 0;
}

/* ------------------------------------------------------------------ datums */

/* A plane reference as stored: XY, YZ, ZX, or a datum's id (from its id or name). */
static int plane_ref(const cJSON *doc, const char *ref, const char **out, char *err, size_t n) {
    if (!ref || !ref[0] || strcmp(ref, "XY") == 0 || strcmp(ref, "YZ") == 0 ||
        strcmp(ref, "ZX") == 0) {
        *out = ref && ref[0] ? ref : "XY";
        return 0;
    }
    const cJSON *d = hem_design_find(cJSON_GetObjectItemCaseSensitive(doc, "datums"), ref);
    const char *kind = sget(d, "kind");
    if (!d || !kind || (strcmp(kind, "plane") != 0 && strcmp(kind, "csys") != 0)) {
        return oerr(err, n, "'%s' is not XY, YZ, ZX or a plane or coordinate-system datum", ref);
    }
    *out = sget(d, "id");
    return 0;
}

static const char *const k_datum_keys[] = {"kind",   "method",    "origin", "normal",
                                           "x_axis", "direction", "p1",     "p2",
                                           "p3",     "offset",    "frame",  "description"};

static int datum_fill(cJSON *doc, cJSON *d, const cJSON *p, char *err, size_t n) {
    for (size_t i = 0; i < sizeof k_datum_keys / sizeof k_datum_keys[0]; ++i) {
        const cJSON *v = pget(p, k_datum_keys[i]);
        if (!v) {
            continue;
        }
        if (cJSON_IsString(v) && !v->valuestring[0]) {
            cJSON_DeleteItemFromObjectCaseSensitive(d, k_datum_keys[i]);
        } else {
            put(d, k_datum_keys[i], cJSON_Duplicate(v, 1));
        }
    }
    const char *base = sget(p, "base");
    if (base) {
        if (!base[0]) {
            cJSON_DeleteItemFromObjectCaseSensitive(d, "base");
        } else {
            const char *id = NULL;
            if (plane_ref(doc, base, &id, err, n) != 0) {
                return -1;
            }
            if (sget(d, "id") && strcmp(id, sget(d, "id")) == 0) {
                return oerr(err, n, "a datum cannot be offset from itself");
            }
            put(d, "base", cJSON_CreateString(id));
        }
    }
    if (!sget(d, "kind")) {
        return oerr(err, n, "a datum needs a 'kind' (plane, axis, point or csys)");
    }
    return 0;
}

static int exec_datum_add(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *list = list_of(doc, "datums");
    static const char *const stems[][2] = {
        {"plane", "Plane"}, {"axis", "Axis"}, {"point", "Point"}, {"csys", "CSys"}};
    const char *kind = sget(p, "kind");
    const char *stem = "Datum";
    for (int i = 0; kind && i < 4; ++i) {
        if (strcmp(stems[i][0], kind) == 0) {
            stem = stems[i][1];
        }
    }
    cJSON *d = new_item(doc, list, sget(p, "name"), stem, err, n);
    if (!d || datum_fill(doc, d, p, err, n) != 0) {
        return -1;
    }
    report_item(result, d);
    return 0;
}

static int exec_datum_update(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *list = list_of(doc, "datums");
    cJSON *d = hem_design_find(list, sget(p, "datum"));
    if (!d) {
        return oerr(err, n, "no datum '%s'", sget(p, "datum") ? sget(p, "datum") : "");
    }
    const char *name = sget(p, "name");
    if (name && name[0] && strcmp(name, sget(d, "name")) != 0) {
        if (check_item_name(name, err, n) != 0) {
            return -1;
        }
        if (!name_free(list, name, d)) {
            return oerr(err, n, "there is already a datum called '%s'", name);
        }
        put(d, "name", cJSON_CreateString(name));
    }
    if (datum_fill(doc, d, p, err, n) != 0) {
        return -1;
    }
    report_item(result, d);
    return 0;
}

static int exec_datum_remove(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, "datums");
    const int i = hem_design_index(list, sget(p, "datum"));
    if (i < 0) {
        return oerr(err, n, "no datum '%s'", sget(p, "datum") ? sget(p, "datum") : "");
    }
    const cJSON *d = cJSON_GetArrayItem(list, i);
    const char *id = sget(d, "id");
    const cJSON *it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(doc, "sketches")) {
        if (sget(it, "plane") && strcmp(sget(it, "plane"), id) == 0) {
            return oerr(err, n, "sketch '%s' lies on '%s': move it to another plane first",
                        sget(it, "name"), sget(d, "name"));
        }
    }
    cJSON_ArrayForEach(it, list) {
        if (sget(it, "base") && strcmp(sget(it, "base"), id) == 0) {
            return oerr(err, n, "datum '%s' is based on '%s': change it first", sget(it, "name"),
                        sget(d, "name"));
        }
    }
    report_item(result, d);
    cJSON_DeleteItemFromArray(list, i);
    return 0;
}

/* ------------------------------------------------------------------ sketches */

static int exec_sketch_create(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    const char *plane = NULL;
    if (plane_ref(doc, sget(p, "plane"), &plane, err, n) != 0) {
        return -1;
    }
    char keep[HEM_DOC_ID_LEN + 1];
    snprintf(keep, sizeof keep, "%s", plane);
    cJSON *sk = new_item(doc, list_of(doc, "sketches"), sget(p, "name"), "Sketch", err, n);
    if (!sk) {
        return -1;
    }
    cJSON_AddStringToObject(sk, "plane", keep);
    if (sget(p, "description") && sget(p, "description")[0]) {
        cJSON_AddStringToObject(sk, "description", sget(p, "description"));
    }
    cJSON_AddArrayToObject(sk, "entities");
    cJSON_AddArrayToObject(sk, "constraints");
    report_item(result, sk);
    return 0;
}

static int exec_sketch_remove(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, "sketches");
    const int i = hem_design_index(list, sget(p, "sketch"));
    if (i < 0) {
        return oerr(err, n, "no sketch '%s'", sget(p, "sketch") ? sget(p, "sketch") : "");
    }
    report_item(result, cJSON_GetArrayItem(list, i));
    cJSON_DeleteItemFromArray(list, i);
    return 0;
}

static int exec_sketch_rename(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    const char *name = sget(p, "name");
    if (!sk) {
        return -1;
    }
    if (!name || check_item_name(name, err, n) != 0) {
        return name ? -1 : oerr(err, n, "give the new 'name'");
    }
    if (!name_free(cJSON_GetObjectItemCaseSensitive(doc, "sketches"), name, sk)) {
        return oerr(err, n, "there is already a sketch called '%s'", name);
    }
    put(sk, "name", cJSON_CreateString(name));
    report_item(result, sk);
    return 0;
}

static int exec_sketch_plane(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    const char *plane = NULL;
    if (!sk || plane_ref(doc, sget(p, "plane"), &plane, err, n) != 0) {
        return -1;
    }
    put(sk, "plane", cJSON_CreateString(plane));
    report_item(result, sk);
    return 0;
}

/* The id of an entity of the sketch from its id or name, or NULL. */
static const char *entity_id(cJSON *sk, const char *ref) {
    return sget(hem_design_find(cJSON_GetObjectItemCaseSensitive(sk, "entities"), ref), "id");
}

static const char *entity_kind(cJSON *sk, const char *id) {
    return sget(hem_design_find(cJSON_GetObjectItemCaseSensitive(sk, "entities"), id), "kind");
}

static cJSON *new_point(cJSON *doc, cJSON *sk, double x, double y, int construction, char *err,
                        size_t n) {
    cJSON *pt = new_item(doc, entities(sk), NULL, "P", err, n);
    if (!pt) {
        return NULL;
    }
    cJSON_AddStringToObject(pt, "kind", "point");
    const double v[2] = {x == 0.0 ? 0.0 : x, y == 0.0 ? 0.0 : y};
    cJSON_AddItemToObject(pt, "at", cJSON_CreateDoubleArray(v, 2));
    if (construction) {
        cJSON_AddBoolToObject(pt, "construction", 1);
    }
    return pt;
}

static int coords(const cJSON *v, double out[2]) {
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

/* The point for one entry of a `points` parameter: an existing point (id or name) or [x, y]
 * for a new one. Its id (into out), the point's JSON added to `made` when new. */
static int point_entry(cJSON *doc, cJSON *sk, const cJSON *v, int construction, char *out,
                       cJSON *made, char *err, size_t n) {
    if (cJSON_IsString(v)) {
        const char *id = entity_id(sk, v->valuestring);
        const char *kind = id ? entity_kind(sk, id) : NULL;
        if (!id || !kind || strcmp(kind, "point") != 0) {
            return oerr(err, n, "'%s' is not a point of the sketch", v->valuestring);
        }
        snprintf(out, HEM_DOC_ID_LEN + 1, "%s", id);
        return 0;
    }
    double xy[2];
    if (coords(v, xy) != 0) {
        return oerr(err, n, "each point is a point's name or id, or [x, y] in metres");
    }
    cJSON *pt = new_point(doc, sk, xy[0], xy[1], construction, err, n);
    if (!pt) {
        return -1;
    }
    snprintf(out, HEM_DOC_ID_LEN + 1, "%s", sget(pt, "id"));
    if (made) {
        cJSON *r = cJSON_CreateObject();
        report_item(r, pt);
        cJSON_AddItemToArray(made, r);
    }
    return 0;
}

static int exec_add_entity(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    if (!sk) {
        return -1;
    }
    const char *kind = sget(p, "kind");
    const int k = hem_sketch_kind_from_name(kind);
    if (k < 0) {
        return oerr(err, n, "'kind' must be point, line, arc, circle, ellipse or spline");
    }
    const int construction = cJSON_IsTrue(pget(p, "construction"));
    cJSON *made = cJSON_CreateArray();
    if (k == HEM_SK_POINT) {
        double xy[2];
        if (coords(pget(p, "at"), xy) != 0) {
            cJSON_Delete(made);
            return oerr(err, n, "a point needs 'at': [x, y] in metres");
        }
        const char *name = sget(p, "name");
        cJSON *pt = name && name[0] ? new_item(doc, entities(sk), name, "P", err, n)
                                    : new_item(doc, entities(sk), NULL, "P", err, n);
        if (!pt) {
            cJSON_Delete(made);
            return -1;
        }
        cJSON_AddStringToObject(pt, "kind", "point");
        cJSON_AddItemToObject(pt, "at", cJSON_CreateDoubleArray(xy, 2));
        if (construction) {
            cJSON_AddBoolToObject(pt, "construction", 1);
        }
        report_item(result, pt);
        cJSON_Delete(made);
        return 0;
    }
    static const int want[HEM_SK_KIND_COUNT] = {0, 2, 3, 1, 2, -1};
    const cJSON *pts = pget(p, "points");
    const int np = cJSON_GetArraySize(pts);
    if (!cJSON_IsArray(pts) || (want[k] > 0 && np != want[k]) ||
        (k == HEM_SK_SPLINE && (np < 2 || np > 1000))) {
        cJSON_Delete(made);
        static const char *const what[HEM_SK_KIND_COUNT] = {
            "",
            "2 (start, end)",
            "3 (centre, start, end)",
            "1 (the centre)",
            "2 (centre, end of the major semi-axis)",
            "2 to 1000 control points"};
        return oerr(err, n, "a %s takes 'points': %s, each a point's name or id or [x, y]", kind,
                    what[k]);
    }
    char ids[1000][HEM_DOC_ID_LEN + 1];
    for (int i = 0; i < np; ++i) {
        if (point_entry(doc, sk, cJSON_GetArrayItem(pts, i), construction, ids[i], made, err, n) !=
            0) {
            cJSON_Delete(made);
            return -1;
        }
    }
    static const char *const stems[HEM_SK_KIND_COUNT] = {"P", "L", "A", "C", "E", "S"};
    cJSON *e = new_item(doc, entities(sk), sget(p, "name"), stems[k], err, n);
    if (!e) {
        cJSON_Delete(made);
        return -1;
    }
    cJSON_AddStringToObject(e, "kind", kind);
    cJSON *pa = cJSON_AddArrayToObject(e, "points");
    for (int i = 0; i < np; ++i) {
        cJSON_AddItemToArray(pa, cJSON_CreateString(ids[i]));
    }
    if (k == HEM_SK_CIRCLE || k == HEM_SK_ELLIPSE) {
        const cJSON *r = pget(p, "radius");
        if (!cJSON_IsNumber(r) || !(r->valuedouble > 0.0)) {
            cJSON_Delete(made);
            return oerr(err, n, "a %s needs a positive 'radius' in metres%s", kind,
                        k == HEM_SK_ELLIPSE ? " (the minor semi-axis)" : "");
        }
        cJSON_AddNumberToObject(e, "radius", r->valuedouble);
    }
    if (k == HEM_SK_SPLINE) {
        static const char *const extra[] = {"degree", "weights", "knots"};
        for (int i = 0; i < 3; ++i) {
            if (pget(p, extra[i])) {
                cJSON_AddItemToObject(e, extra[i], cJSON_Duplicate(pget(p, extra[i]), 1));
            }
        }
    }
    if (construction) {
        cJSON_AddBoolToObject(e, "construction", 1);
    }
    report_item(result, e);
    cJSON_AddItemToObject(result, "points", made);
    return 0;
}

static cJSON *add_line(cJSON *doc, cJSON *sk, const char *a, const char *b, int construction,
                       char *err, size_t n) {
    cJSON *e = new_item(doc, entities(sk), NULL, "L", err, n);
    if (!e) {
        return NULL;
    }
    cJSON_AddStringToObject(e, "kind", "line");
    cJSON *pa = cJSON_AddArrayToObject(e, "points");
    cJSON_AddItemToArray(pa, cJSON_CreateString(a));
    cJSON_AddItemToArray(pa, cJSON_CreateString(b));
    if (construction) {
        cJSON_AddBoolToObject(e, "construction", 1);
    }
    return e;
}

static cJSON *add_constraint(cJSON *doc, cJSON *sk, const char *kind, const char *a, const char *b,
                             char *err, size_t n) {
    cJSON *c = new_item(doc, constraints(sk), NULL, "K", err, n);
    if (!c) {
        return NULL;
    }
    cJSON_AddStringToObject(c, "kind", kind);
    cJSON *of = cJSON_AddArrayToObject(c, "of");
    cJSON_AddItemToArray(of, cJSON_CreateString(a));
    if (b) {
        cJSON_AddItemToArray(of, cJSON_CreateString(b));
    }
    return c;
}

static int exec_add_polyline(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    if (!sk) {
        return -1;
    }
    const cJSON *pts = pget(p, "points");
    const int np = cJSON_GetArraySize(pts);
    const int closed = cJSON_IsTrue(pget(p, "closed"));
    const int construction = cJSON_IsTrue(pget(p, "construction"));
    if (!cJSON_IsArray(pts) || np < 2 || np > 1000 || (closed && np < 3)) {
        return oerr(err, n,
                    "a polyline takes 'points': 2 to 1000 (3 when closed), each a point's "
                    "name or id or [x, y]");
    }
    char ids[1000][HEM_DOC_ID_LEN + 1];
    cJSON *made = cJSON_CreateArray();
    for (int i = 0; i < np; ++i) {
        if (point_entry(doc, sk, cJSON_GetArrayItem(pts, i), construction, ids[i], made, err, n) !=
            0) {
            cJSON_Delete(made);
            return -1;
        }
    }
    cJSON *lines = cJSON_CreateArray();
    for (int i = 0; i + 1 < np + (closed ? 1 : 0); ++i) {
        cJSON *e = add_line(doc, sk, ids[i], ids[(i + 1) % np], construction, err, n);
        if (!e) {
            cJSON_Delete(made);
            cJSON_Delete(lines);
            return -1;
        }
        cJSON *r = cJSON_CreateObject();
        report_item(r, e);
        cJSON_AddItemToArray(lines, r);
    }
    cJSON_AddItemToObject(result, "points", made);
    cJSON_AddItemToObject(result, "lines", lines);
    return 0;
}

static int exec_add_rectangle(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    if (!sk) {
        return -1;
    }
    double a[2], b[2];
    if (coords(pget(p, "corner"), a) != 0 || coords(pget(p, "opposite"), b) != 0) {
        return oerr(err, n, "a rectangle takes 'corner' and 'opposite': [x, y] in metres");
    }
    const char *mode = sget(p, "from");
    if (mode && strcmp(mode, "centre") == 0) {
        /* corner is the centre, opposite a corner */
        const double c[2] = {a[0], a[1]};
        a[0] = 2.0 * c[0] - b[0];
        a[1] = 2.0 * c[1] - b[1];
    }
    if (a[0] == b[0] || a[1] == b[1]) {
        return oerr(err, n, "the rectangle has no area: its corners must differ in x and in y");
    }
    const int construction = cJSON_IsTrue(pget(p, "construction"));
    const double xs[4] = {a[0], b[0], b[0], a[0]}, ys[4] = {a[1], a[1], b[1], b[1]};
    char ids[4][HEM_DOC_ID_LEN + 1];
    cJSON *made = cJSON_AddArrayToObject(result, "points");
    for (int i = 0; i < 4; ++i) {
        cJSON *pt = new_point(doc, sk, xs[i], ys[i], construction, err, n);
        if (!pt) {
            return -1;
        }
        snprintf(ids[i], sizeof ids[i], "%s", sget(pt, "id") ? sget(pt, "id") : "");
        cJSON *r = cJSON_CreateObject();
        report_item(r, pt);
        cJSON_AddItemToArray(made, r);
    }
    cJSON *lines = cJSON_AddArrayToObject(result, "lines");
    for (int i = 0; i < 4; ++i) {
        cJSON *e = add_line(doc, sk, ids[i], ids[(i + 1) % 4], construction, err, n);
        if (!e || !add_constraint(doc, sk, i % 2 ? "vertical" : "horizontal", sget(e, "id"), NULL,
                                  err, n)) {
            return -1;
        }
        cJSON *r = cJSON_CreateObject();
        report_item(r, e);
        cJSON_AddItemToArray(lines, r);
    }
    return 0;
}

/* Remove the entities in `gone` (ids, a JSON array) and everything that depends on them:
 * curves on a removed point, points only a removed curve used, constraints on any of them. */
static void cascade(cJSON *sk, cJSON *gone) {
    cJSON *ents = entities(sk);
    int changed = 1;
    while (changed) {
        changed = 0;
        const cJSON *e;
        cJSON_ArrayForEach(e, ents) {
            const char *id = sget(e, "id");
            int out = 0;
            const cJSON *g;
            cJSON_ArrayForEach(g, gone) {
                out |= strcmp(g->valuestring, id) == 0;
            }
            if (out) {
                continue;
            }
            const cJSON *q;
            cJSON_ArrayForEach(q, pget(e, "points")) {
                const cJSON *g2;
                cJSON_ArrayForEach(g2, gone) {
                    if (cJSON_IsString(q) && strcmp(q->valuestring, g2->valuestring) == 0) {
                        out = 1;
                    }
                }
            }
            if (out) {
                cJSON_AddItemToArray(gone, cJSON_CreateString(id));
                changed = 1;
            }
        }
    }
    /* points no remaining curve uses, that belonged to a removed curve */
    cJSON *orphans = cJSON_CreateArray();
    const cJSON *e;
    cJSON_ArrayForEach(e, ents) {
        const char *id = sget(e, "id");
        int removed_curve = 0;
        const cJSON *g;
        cJSON_ArrayForEach(g, gone) {
            removed_curve |= strcmp(g->valuestring, id) == 0;
        }
        if (!removed_curve || !pget(e, "points")) {
            continue;
        }
        const cJSON *q;
        cJSON_ArrayForEach(q, pget(e, "points")) {
            int used = 0;
            const cJSON *o;
            cJSON_ArrayForEach(o, ents) {
                int o_gone = 0;
                cJSON_ArrayForEach(g, gone) {
                    o_gone |= strcmp(g->valuestring, sget(o, "id")) == 0;
                }
                const cJSON *r;
                cJSON_ArrayForEach(r, pget(o, "points")) {
                    used |=
                        !o_gone && cJSON_IsString(r) && strcmp(r->valuestring, q->valuestring) == 0;
                }
            }
            if (!used) {
                cJSON_AddItemToArray(orphans, cJSON_CreateString(q->valuestring));
            }
        }
    }
    const cJSON *o;
    cJSON_ArrayForEach(o, orphans) {
        cJSON_AddItemToArray(gone, cJSON_CreateString(o->valuestring));
    }
    cJSON_Delete(orphans);
    for (int i = cJSON_GetArraySize(ents) - 1; i >= 0; --i) {
        const char *id = sget(cJSON_GetArrayItem(ents, i), "id");
        const cJSON *g;
        cJSON_ArrayForEach(g, gone) {
            if (id && strcmp(g->valuestring, id) == 0) {
                cJSON_DeleteItemFromArray(ents, i);
                break;
            }
        }
    }
    cJSON *cons = constraints(sk);
    for (int i = cJSON_GetArraySize(cons) - 1; i >= 0; --i) {
        const cJSON *of = pget(cJSON_GetArrayItem(cons, i), "of");
        int hit = 0;
        const cJSON *r;
        cJSON_ArrayForEach(r, of) {
            const cJSON *g;
            cJSON_ArrayForEach(g, gone) {
                hit |= cJSON_IsString(r) && strcmp(r->valuestring, g->valuestring) == 0;
            }
        }
        if (hit) {
            cJSON_DeleteItemFromArray(cons, i);
        }
    }
}

/* The entity references of a parameter that is one reference or a list of them. */
static int refs_of(cJSON *sk, const cJSON *v, cJSON *ids, char *err, size_t n) {
    cJSON *one = NULL;
    if (cJSON_IsString(v)) {
        one = cJSON_CreateArray();
        cJSON_AddItemToArray(one, cJSON_CreateString(v->valuestring));
        v = one;
    }
    if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) == 0) {
        cJSON_Delete(one);
        return oerr(err, n, "give the entity, or a list of them, by name or id");
    }
    const cJSON *r;
    cJSON_ArrayForEach(r, v) {
        const char *id = cJSON_IsString(r) ? entity_id(sk, r->valuestring) : NULL;
        if (!id) {
            cJSON_Delete(one);
            return oerr(err, n, "no entity '%s' in the sketch",
                        cJSON_IsString(r) ? r->valuestring : "?");
        }
        cJSON_AddItemToArray(ids, cJSON_CreateString(id));
    }
    cJSON_Delete(one);
    return 0;
}

static int exec_remove_entity(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    if (!sk) {
        return -1;
    }
    cJSON *gone = cJSON_CreateArray();
    if (refs_of(sk, pget(p, "entity"), gone, err, n) != 0) {
        cJSON_Delete(gone);
        return -1;
    }
    const int before = cJSON_GetArraySize(entities(sk)) + cJSON_GetArraySize(constraints(sk));
    cascade(sk, gone);
    const int after = cJSON_GetArraySize(entities(sk)) + cJSON_GetArraySize(constraints(sk));
    cJSON_AddNumberToObject(result, "removed", before - after);
    cJSON_Delete(gone);
    return 0;
}

static int exec_move_point(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    if (!sk) {
        return -1;
    }
    cJSON *pt = hem_design_find(entities(sk), sget(p, "point"));
    double xy[2];
    if (!pt || strcmp(sget(pt, "kind") ? sget(pt, "kind") : "", "point") != 0) {
        return oerr(err, n, "no point '%s' in the sketch",
                    sget(p, "point") ? sget(p, "point") : "");
    }
    if (coords(pget(p, "to"), xy) != 0) {
        return oerr(err, n, "'to' must be [x, y] in metres");
    }
    put(pt, "at", cJSON_CreateDoubleArray(xy, 2));
    report_item(result, pt);
    return 0;
}

/* Drag one point towards xy, holding it there as far as the constraints allow. */
static int drag_point(cJSON *doc, cJSON *sk, const char *point, const double xy[2], cJSON *result,
                      char *err, size_t n) {
    HemDesignVars vars;
    if (hem_design_vars(doc, &vars, err, n) != 0) {
        return -1;
    }
    HemDesignDrag d = {sget(sk, "id"), point, {xy[0], xy[1]}};
    cJSON *rep = NULL;
    const int rc = hem_design_sketch_solve(sk, &vars, &d, &rep, err, n);
    hem_design_vars_free(&vars);
    if (rc == 0 && result) {
        cJSON_DeleteItemFromObjectCaseSensitive(result, "report");
        cJSON_AddItemToObject(result, "report", rep);
    } else {
        cJSON_Delete(rep);
    }
    return rc;
}

static int exec_drag(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    if (!sk) {
        return -1;
    }
    double xy[2];
    if (coords(pget(p, "to"), xy) != 0) {
        return oerr(err, n, "'to' must be [x, y] in metres");
    }
    const char *ent = sget(p, "entity");
    if (!ent) {
        return drag_point(doc, sk, sget(p, "point"), xy, result, err, n);
    }
    /* a curve, grabbed at 'from': each of its points is dragged by the pointer's move in
     * turn, so the curve moves as far as its remaining freedom allows */
    const cJSON *e = hem_design_find(entities(sk), ent);
    double from[2];
    if (!e || !sget(e, "kind") || strcmp(sget(e, "kind"), "point") == 0) {
        return oerr(err, n, "no curve '%s' in the sketch (a point is dragged with 'point')", ent);
    }
    if (coords(pget(p, "from"), from) != 0) {
        return oerr(err, n, "dragging a curve needs 'from': [x, y], where it was grabbed");
    }
    const double dx = xy[0] - from[0], dy = xy[1] - from[1];
    char ids[1000][HEM_DOC_ID_LEN + 1];
    int np = 0;
    const cJSON *q;
    cJSON_ArrayForEach(q, pget(e, "points")) {
        if (cJSON_IsString(q) && np < 1000) {
            snprintf(ids[np++], sizeof ids[0], "%s", q->valuestring);
        }
    }
    for (int i = 0; i < np; ++i) {
        const cJSON *pt = hem_design_find(entities(sk), ids[i]);
        double at[2];
        if (coords(pget(pt, "at"), at) != 0) {
            return oerr(err, n, "the curve's point '%s' has no position", ids[i]);
        }
        const double to[2] = {at[0] + dx, at[1] + dy};
        if (drag_point(doc, sk, ids[i], to, result, err, n) != 0) {
            return -1;
        }
    }
    return 0;
}

static int exec_construction(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    if (!sk) {
        return -1;
    }
    cJSON *ids = cJSON_CreateArray();
    if (refs_of(sk, pget(p, "entity"), ids, err, n) != 0) {
        cJSON_Delete(ids);
        return -1;
    }
    const cJSON *flag = pget(p, "construction");
    int count = 0;
    const cJSON *r;
    cJSON_ArrayForEach(r, ids) {
        cJSON *e = hem_design_find(entities(sk), r->valuestring);
        /* without a value it toggles */
        const int on = flag ? cJSON_IsTrue(flag) : !cJSON_IsTrue(pget(e, "construction"));
        if (on) {
            put(e, "construction", cJSON_CreateTrue());
        } else {
            cJSON_DeleteItemFromObjectCaseSensitive(e, "construction");
        }
        ++count;
    }
    cJSON_Delete(ids);
    cJSON_AddNumberToObject(result, "changed", count);
    return 0;
}

static int kind_rank(const char *kind) {
    return kind && strcmp(kind, "point") == 0 ? 0 : 1;
}

static int exec_constrain(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    if (!sk) {
        return -1;
    }
    const char *kind = sget(p, "kind");
    const int k = hem_sketch_con_from_name(kind);
    if (k < 0) {
        return oerr(err, n, "unknown constraint kind '%s'", kind ? kind : "");
    }
    cJSON *ids = cJSON_CreateArray();
    if (refs_of(sk, pget(p, "of"), ids, err, n) != 0) {
        cJSON_Delete(ids);
        return -1;
    }
    const int no = cJSON_GetArraySize(ids);
    if (no > 3) {
        cJSON_Delete(ids);
        return oerr(err, n, "a constraint takes 1 to 3 entities");
    }
    /* points first (point on curve, point to line, symmetric, midpoint), else as given */
    const char *ord[3] = {NULL, NULL, NULL};
    int m = 0;
    for (int rank = 0; rank < 2; ++rank) {
        const cJSON *r;
        cJSON_ArrayForEach(r, ids) {
            if (kind_rank(entity_kind(sk, r->valuestring)) == rank) {
                ord[m++] = r->valuestring;
            }
        }
    }
    const int dim = hem_design_con_is_dimension((HemSkCon)k);
    const cJSON *value = pget(p, "value");
    const cJSON *driving = pget(p, "driving");
    if (!dim && (value || driving)) {
        cJSON_Delete(ids);
        return oerr(err, n, "a %s constraint takes no value", kind);
    }
    cJSON *c = new_item(doc, constraints(sk), sget(p, "name"), dim ? "D" : "K", err, n);
    if (!c) {
        cJSON_Delete(ids);
        return -1;
    }
    cJSON_AddStringToObject(c, "kind", kind);
    cJSON *of = cJSON_AddArrayToObject(c, "of");
    for (int i = 0; i < m; ++i) {
        cJSON_AddItemToArray(of, cJSON_CreateString(ord[i]));
    }
    cJSON_Delete(ids);
    if (k == HEM_SKC_FIX) {
        double xy[2];
        if (pget(p, "at")) {
            if (coords(pget(p, "at"), xy) != 0) {
                return oerr(err, n, "'at' must be [x, y] in metres");
            }
            cJSON_AddItemToObject(c, "at", cJSON_CreateDoubleArray(xy, 2));
        } else {
            const cJSON *first = cJSON_GetArrayItem(of, 0); /* ord points into freed ids */
            const cJSON *pt =
                hem_design_find(entities(sk), cJSON_IsString(first) ? first->valuestring : NULL);
            if (coords(pget(pt, "at"), xy) == 0) {
                cJSON_AddItemToObject(c, "at", cJSON_CreateDoubleArray(xy, 2));
            }
        }
    } else if (pget(p, "at")) {
        return oerr(err, n, "only a fix constraint takes 'at'");
    }
    if (dim) {
        if (driving) {
            cJSON_AddBoolToObject(c, "driving", cJSON_IsTrue(driving));
        }
        if (cJSON_IsString(value) && value->valuestring[0]) {
            cJSON_AddStringToObject(c, "value", value->valuestring);
        } else {
            /* the value it has now: measured with the dimension driven, then made driving */
            cJSON_AddBoolToObject(c, "driving", 0);
            HemDesignVars vars;
            if (hem_design_vars(doc, &vars, err, n) != 0) {
                return -1;
            }
            HemSketch s;
            char msg[400];
            const int built = hem_design_sketch_build(sk, &vars, &s, msg, sizeof msg);
            hem_design_vars_free(&vars);
            if (built != 0) {
                return oerr(err, n, "%s", msg);
            }
            HemSolveOptions o;
            hem_solve_options_init(&o);
            HemSolveReport rep;
            memset(&rep, 0, sizeof rep);
            (void)hem_sketch_solve(&s, &o, &rep);
            char text[64];
            hem_design_format(s.con[s.n_con - 1].value, hem_design_con_qty((HemSkCon)k), text,
                              sizeof text);
            hem_solve_report_free(&rep);
            hem_sketch_free(&s);
            cJSON_AddStringToObject(c, "value", text);
            if (!driving || cJSON_IsTrue(driving)) {
                cJSON_ReplaceItemInObjectCaseSensitive(c, "driving", cJSON_CreateTrue());
            }
        }
        if (cJSON_IsTrue(pget(c, "driving"))) {
            cJSON_DeleteItemFromObjectCaseSensitive(c, "driving"); /* the default */
        }
    }
    report_item(result, c);
    return 0;
}

static int exec_remove_constraint(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    if (!sk) {
        return -1;
    }
    cJSON *cons = constraints(sk);
    const cJSON *v = pget(p, "constraint");
    cJSON *one = NULL;
    if (cJSON_IsString(v)) {
        one = cJSON_CreateArray();
        cJSON_AddItemToArray(one, cJSON_CreateString(v->valuestring));
        v = one;
    }
    if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) == 0) {
        cJSON_Delete(one);
        return oerr(err, n, "give the constraint, or a list of them, by name or id");
    }
    int count = 0;
    const cJSON *r;
    cJSON_ArrayForEach(r, v) {
        const int i = cJSON_IsString(r) ? hem_design_index(cons, r->valuestring) : -1;
        if (i < 0) {
            cJSON_Delete(one);
            return oerr(err, n, "no constraint '%s' in the sketch",
                        cJSON_IsString(r) ? r->valuestring : "?");
        }
        cJSON_DeleteItemFromArray(cons, i);
        ++count;
    }
    cJSON_Delete(one);
    cJSON_AddNumberToObject(result, "removed", count);
    return 0;
}

static int exec_set_dimension(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    cJSON *sk = sketch_of(doc, p, err, n);
    if (!sk) {
        return -1;
    }
    cJSON *c = hem_design_find(constraints(sk), sget(p, "constraint"));
    const int k = c ? hem_sketch_con_from_name(sget(c, "kind")) : -1;
    if (!c || k < 0 || !hem_design_con_is_dimension((HemSkCon)k)) {
        return oerr(err, n, "no dimension '%s' in the sketch",
                    sget(p, "constraint") ? sget(p, "constraint") : "");
    }
    const char *value = sget(p, "value");
    const cJSON *driving = pget(p, "driving");
    if (!value && !driving) {
        return oerr(err, n, "give a 'value' (an expression, \"25 mm\") or 'driving'");
    }
    if (value) {
        HemDesignVars vars;
        if (hem_design_vars(doc, &vars, err, n) != 0) {
            return -1;
        }
        double v;
        char msg[300];
        const int ok = hem_design_eval(&vars, value, hem_design_con_qty((HemSkCon)k), &v, msg,
                                       sizeof msg) == 0;
        hem_design_vars_free(&vars);
        if (!ok) {
            return oerr(err, n, "%s", msg);
        }
        put(c, "value", cJSON_CreateString(value));
    }
    if (driving) {
        if (cJSON_IsTrue(driving)) {
            cJSON_DeleteItemFromObjectCaseSensitive(c, "driving");
        } else {
            put(c, "driving", cJSON_CreateFalse());
        }
    }
    report_item(result, c);
    return 0;
}

static int exec_solve(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    (void)result;
    const char *ref = sget(p, "sketch");
    cJSON *list = cJSON_GetObjectItemCaseSensitive(doc, "sketches");
    if (ref && ref[0]) {
        cJSON *sk = sketch_of(doc, p, err, n);
        if (!sk) {
            return -1;
        }
        cJSON_DeleteItemFromObjectCaseSensitive(sk, "solve"); /* solved again on the way out */
        return 0;
    }
    cJSON *sk;
    cJSON_ArrayForEach(sk, list) {
        cJSON_DeleteItemFromObjectCaseSensitive(sk, "solve");
    }
    return 0;
}

/* ------------------------------------------------------------------ editing (sketch_edit.c)
 *
 * The editing operators wrap the geometric core of cad/sketch_edit.c: the sketch item is built
 * into the solver's sketch, the operation runs there with the document's own id minting, and the
 * result is written back into the item. Kept entities and constraints keep their JSON (names,
 * expressions) with their references brought up to date; new ones are written whole, each new
 * entity with its origin (persistent naming). The result lists what was made and what was
 * removed, with the constraints the operation removed and why. */

typedef struct MintCtx {
    cJSON *doc;
    int failed;
} MintCtx;

static uint64_t mint_cb(void *user) {
    MintCtx *m = (MintCtx *)user;
    char id[HEM_DOC_ID_LEN + 1];
    if (mint(m->doc, id, NULL, 0) != 0) {
        m->failed = 1;
        return 0;
    }
    return hem_design_id_value(id);
}

typedef struct Edit {
    cJSON *sk;
    HemDesignVars vars;
    HemSketch s;
    HemSkEditCtx ctx;
    MintCtx m;
    HemSkEditReport rep;
    int built, have_vars;
} Edit;

static void edit_end(Edit *e) {
    if (e->built) {
        hem_sketch_free(&e->s);
    }
    if (e->have_vars) {
        hem_design_vars_free(&e->vars);
    }
    hem_sk_edit_report_free(&e->rep);
}

static int edit_begin(cJSON *doc, const cJSON *p, Edit *e, char *err, size_t n) {
    memset(e, 0, sizeof *e);
    if (!(e->sk = sketch_of(doc, p, err, n))) {
        return -1;
    }
    if (hem_design_vars(doc, &e->vars, err, n) != 0) {
        return -1;
    }
    e->have_vars = 1;
    if (hem_design_sketch_build(e->sk, &e->vars, &e->s, err, n) != 0) {
        edit_end(e);
        return -1;
    }
    e->built = 1;
    hem_sk_edit_ctx_init(&e->ctx);
    e->m.doc = doc;
    e->ctx.mint = mint_cb;
    e->ctx.user = &e->m;
    e->ctx.op_id = mint_cb(&e->m);
    return 0;
}

/* The index in the built sketch of an entity named by a parameter value (name or id). */
static int edit_ent(const Edit *e, const cJSON *v, char *err, size_t n) {
    const char *id = cJSON_IsString(v) ? entity_id(e->sk, v->valuestring) : NULL;
    const int i = id ? hem_sketch_find(&e->s, hem_design_id_value(id)) : -1;
    if (i < 0) {
        oerr(err, n, "no entity '%s' in the sketch", cJSON_IsString(v) ? v->valuestring : "?");
    }
    return i;
}

/* The entities of a parameter that is one reference or a list (at most `max`); their count, or
 * -1. */
static int edit_ents(const Edit *e, const cJSON *v, int *out, int max, char *err, size_t n) {
    if (cJSON_IsString(v)) {
        return (out[0] = edit_ent(e, v, err, n)) < 0 ? -1 : 1;
    }
    const int k = cJSON_GetArraySize(v);
    if (!cJSON_IsArray(v) || k < 1 || k > max) {
        return oerr(err, n, "give the entity, or a list of 1 to %d of them, by name or id", max);
    }
    for (int i = 0; i < k; ++i) {
        if ((out[i] = edit_ent(e, cJSON_GetArrayItem(v, i), err, n)) < 0) {
            return -1;
        }
    }
    return k;
}

/* A length or angle parameter: a number (metres, radians) or an expression ("5 mm", "r / 2"). */
static int edit_qty(const Edit *e, const cJSON *v, HemDesignQty q, const char *what, double *out,
                    char *err, size_t n) {
    if (cJSON_IsNumber(v) && isfinite(v->valuedouble)) {
        *out = v->valuedouble;
        return 0;
    }
    char msg[300];
    if (!cJSON_IsString(v) ||
        hem_design_eval(&e->vars, v->valuestring, q, out, msg, sizeof msg) != 0) {
        return oerr(err, n, "'%s' must be a %s: a number or an expression (\"%s\")%s%s", what,
                    q == HEM_QTY_ANGLE ? "angle" : "length", q == HEM_QTY_ANGLE ? "30 deg" : "5 mm",
                    cJSON_IsString(v) ? ": " : "", cJSON_IsString(v) ? msg : "");
    }
    return 0;
}

static int uses_sense(HemSkCon k) {
    return k == HEM_SKC_TANGENT || k == HEM_SKC_CURVATURE || k == HEM_SKC_DISTANCE;
}

static cJSON *id_list(const HemSketch *s, const int *idx, int k) {
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < k; ++i) {
        char t[HEM_DOC_ID_LEN + 1];
        hem_doc_id_text(s->ent[idx[i]].id, t);
        cJSON_AddItemToArray(a, cJSON_CreateString(t));
    }
    return a;
}

static cJSON *pair_of(double a, double b) {
    const double v[2] = {a == 0.0 ? 0.0 : a, b == 0.0 ? 0.0 : b};
    return cJSON_CreateDoubleArray(v, 2);
}

/* The entity item for entity i of the edited sketch: its old JSON brought up to date, or a new
 * one. */
static cJSON *entity_json(const HemSketch *s, int i, const cJSON *old_list) {
    const HemSkEntity *x = &s->ent[i];
    char id[HEM_DOC_ID_LEN + 1];
    hem_doc_id_text(x->id, id);
    const cJSON *old = hem_design_find(old_list, id);
    cJSON *it = old ? cJSON_Duplicate(old, 1) : cJSON_CreateObject();
    if (!old) {
        cJSON_AddStringToObject(it, "id", id);
        cJSON_AddStringToObject(it, "name", x->name);
        cJSON_AddStringToObject(it, "kind", hem_sketch_kind_name(x->kind));
    }
    if (x->construction) {
        put(it, "construction", cJSON_CreateTrue());
    } else {
        cJSON_DeleteItemFromObjectCaseSensitive(it, "construction");
    }
    if (x->kind == HEM_SK_POINT) {
        put(it, "at", pair_of(x->at[0], x->at[1]));
    } else if (x->kind == HEM_SK_SPLINE) {
        put(it, "points", id_list(s, x->ctrl, x->n));
        put(it, "degree", cJSON_CreateNumber(x->degree));
        if (x->w) {
            put(it, "weights", cJSON_CreateDoubleArray(x->w, x->n));
        }
        if (x->knots) {
            put(it, "knots", cJSON_CreateDoubleArray(x->knots, x->n + x->degree + 1));
        }
    } else {
        static const int np[HEM_SK_KIND_COUNT] = {0, 2, 3, 1, 2, 0};
        put(it, "points", id_list(s, x->p, np[x->kind]));
        if (x->kind == HEM_SK_CIRCLE || x->kind == HEM_SK_ELLIPSE) {
            put(it, "radius", cJSON_CreateNumber(x->radius));
        }
    }
    if (x->origin_op > 0) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "op", hem_sketch_op_name((HemSkOp)x->origin_op));
        char t[HEM_DOC_ID_LEN + 1];
        if (x->origin_op_id) {
            hem_doc_id_text(x->origin_op_id, t);
            cJSON_AddStringToObject(o, "op_id", t);
        }
        cJSON *from = cJSON_AddArrayToObject(o, "from");
        const uint64_t f[2] = {x->origin_from, x->origin_from2};
        for (int k = 0; k < 2; ++k) {
            if (f[k]) {
                hem_doc_id_text(f[k], t);
                cJSON_AddItemToArray(from, cJSON_CreateString(t));
            }
        }
        cJSON_AddNumberToObject(o, "key", x->origin_key);
        put(it, "origin", o);
    }
    return it;
}

static cJSON *constraint_json(const HemSketch *s, int i, const cJSON *old_list) {
    const HemSkConstraint *c = &s->con[i];
    char id[HEM_DOC_ID_LEN + 1];
    hem_doc_id_text(c->id, id);
    const cJSON *old = hem_design_find(old_list, id);
    cJSON *it = old ? cJSON_Duplicate(old, 1) : cJSON_CreateObject();
    const int refs[3] = {c->a, c->b, c->c};
    int k = 0;
    while (k < 3 && refs[k] >= 0) {
        ++k;
    }
    if (!old) {
        cJSON_AddStringToObject(it, "id", id);
        cJSON_AddStringToObject(it, "name", c->name);
        cJSON_AddStringToObject(it, "kind", hem_sketch_con_name(c->kind));
    }
    put(it, "of", id_list(s, refs, k));
    if (!old && hem_design_con_is_dimension(c->kind)) {
        char v[64];
        hem_design_format(c->value, hem_design_con_qty(c->kind), v, sizeof v);
        cJSON_AddStringToObject(it, "value", v);
        if (!c->driving) {
            cJSON_AddBoolToObject(it, "driving", 0);
        }
    }
    if (!old && c->kind == HEM_SKC_FIX) {
        cJSON_AddItemToObject(it, "at", pair_of(c->value, c->value2));
    }
    if (uses_sense(c->kind)) {
        put(it, "sense", cJSON_CreateNumber(c->sense));
        put(it, "ends", pair_of(c->end_a, c->end_b));
    }
    return it;
}

static const char *ent_name_in(const cJSON *list, uint64_t id) {
    char t[HEM_DOC_ID_LEN + 1];
    hem_doc_id_text(id, t);
    return sget(hem_design_find(list, t), "name");
}

static void report_ids(cJSON *result, const char *key, const cJSON *list, const uint64_t *ids,
                       int k) {
    cJSON *a = cJSON_AddArrayToObject(result, key);
    for (int i = 0; i < k; ++i) {
        char t[HEM_DOC_ID_LEN + 1];
        hem_doc_id_text(ids[i], t);
        const cJSON *it = hem_design_find(list, t);
        cJSON *r = cJSON_CreateObject();
        cJSON_AddStringToObject(r, "id", t);
        cJSON_AddStringToObject(r, "name", sget(it, "name") ? sget(it, "name") : "");
        cJSON_AddStringToObject(r, "kind", sget(it, "kind") ? sget(it, "kind") : "");
        cJSON_AddItemToArray(a, r);
    }
}

/* Write the edited sketch back into its item and report the change. */
static int edit_commit(Edit *e, int rc, cJSON *result, char *err, size_t n) {
    if (rc != 0) {
        rc = oerr(err, n, "%s", e->rep.message[0] ? e->rep.message : "the edit was refused");
        edit_end(e);
        return rc;
    }
    if (e->m.failed) {
        edit_end(e);
        return oerr(err, n, "the document's 'ids' are damaged: no new id can be made");
    }
    cJSON *ents = entities(e->sk), *cons = constraints(e->sk);
    /* the removed entities' names, read before the old lists go */
    cJSON *removed = cJSON_CreateArray();
    for (int i = 0; i < e->rep.n_removed; ++i) {
        char t[HEM_DOC_ID_LEN + 1];
        hem_doc_id_text(e->rep.removed[i], t);
        const char *nm = ent_name_in(ents, e->rep.removed[i]);
        cJSON *r = cJSON_CreateObject();
        cJSON_AddStringToObject(r, "id", t);
        cJSON_AddStringToObject(r, "name", nm ? nm : "");
        cJSON_AddItemToArray(removed, r);
    }
    cJSON *ne = cJSON_CreateArray(), *nc = cJSON_CreateArray();
    for (int i = 0; i < e->s.n_ent; ++i) {
        cJSON_AddItemToArray(ne, entity_json(&e->s, i, ents));
    }
    /* new curves take the stems the drawing tools use (L1, A2 ...), unique in the sketch */
    static const char *const stems[HEM_SK_KIND_COUNT] = {"P", "L", "A", "C", "E", "S"};
    for (int i = 0; i < e->rep.n_created; ++i) {
        char t[HEM_DOC_ID_LEN + 1];
        hem_doc_id_text(e->rep.created[i], t);
        cJSON *it = hem_design_find(ne, t);
        const int k = hem_sketch_kind_from_name(sget(it, "kind"));
        if (it && k > HEM_SK_POINT && !hem_design_find(ents, t)) {
            char nm[HEM_SK_NAME_MAX];
            hem_design_unique_name(ne, stems[k], nm, sizeof nm);
            put(it, "name", cJSON_CreateString(nm));
        }
    }
    for (int i = 0; i < e->s.n_con; ++i) {
        cJSON_AddItemToArray(nc, constraint_json(&e->s, i, cons));
    }
    cJSON_ReplaceItemInObjectCaseSensitive(e->sk, "entities", ne);
    cJSON_ReplaceItemInObjectCaseSensitive(e->sk, "constraints", nc);
    report_ids(result, "created", ne, e->rep.created, e->rep.n_created);
    report_ids(result, "created_constraints", nc, e->rep.created_con, e->rep.n_created_con);
    cJSON_AddItemToObject(result, "removed", removed);
    static const char *const why[] = {"its geometry was removed", "it no longer holds",
                                      "its geometry changed kind"};
    cJSON *dropped = cJSON_AddArrayToObject(result, "removed_constraints");
    for (int i = 0; i < e->rep.n_dropped; ++i) {
        const HemSkDropped *d = &e->rep.dropped[i];
        char t[HEM_DOC_ID_LEN + 1];
        hem_doc_id_text(d->id, t);
        cJSON *r = cJSON_CreateObject();
        cJSON_AddStringToObject(r, "id", t);
        cJSON_AddStringToObject(r, "name", d->name);
        cJSON_AddStringToObject(r, "kind", hem_sketch_con_name(d->kind));
        cJSON_AddStringToObject(r, "reason",
                                (int)d->reason >= 0 && (int)d->reason < 3 ? why[d->reason] : "");
        cJSON_AddItemToArray(dropped, r);
    }
    edit_end(e);
    return 0;
}

static int at_param(const cJSON *p, double q[2], char *err, size_t n) {
    if (coords(pget(p, "at"), q) != 0) {
        return oerr(err, n, "'at' must be [x, y] in metres: the point picked on the curve");
    }
    return 0;
}

static int exec_trim(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    Edit e;
    if (edit_begin(doc, p, &e, err, n) != 0) {
        return -1;
    }
    double q[2], t = 0.0;
    const int i = edit_ent(&e, pget(p, "entity"), err, n);
    if (i < 0 || at_param(p, q, err, n) != 0) {
        edit_end(&e);
        return -1;
    }
    if (hem_sketch_pick(&e.s, i, q, &t) != 0) {
        edit_end(&e);
        return oerr(err, n, "a point cannot be trimmed: pick a curve");
    }
    return edit_commit(&e, hem_sketch_trim(&e.s, &e.ctx, i, t, &e.rep), result, err, n);
}

static int exec_extend(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    Edit e;
    if (edit_begin(doc, p, &e, err, n) != 0) {
        return -1;
    }
    const int i = edit_ent(&e, pget(p, "entity"), err, n);
    if (i < 0) {
        edit_end(&e);
        return -1;
    }
    const HemSkEntity *x = &e.s.ent[i];
    if (x->kind != HEM_SK_LINE && x->kind != HEM_SK_ARC) {
        edit_end(&e);
        return oerr(err, n, "only a line or an arc can be extended");
    }
    const char *end = sget(p, "end");
    int which = -1;
    if (end) {
        which = strcmp(end, "start") == 0 ? 0 : strcmp(end, "end") == 0 ? 1 : -1;
    } else if (pget(p, "at")) {
        double q[2];
        if (at_param(p, q, err, n) != 0) {
            edit_end(&e);
            return -1;
        }
        const int a = x->kind == HEM_SK_LINE ? x->p[0] : x->p[1];
        const int b = x->kind == HEM_SK_LINE ? x->p[1] : x->p[2];
        which = hypot(q[0] - e.s.ent[a].at[0], q[1] - e.s.ent[a].at[1]) <=
                        hypot(q[0] - e.s.ent[b].at[0], q[1] - e.s.ent[b].at[1])
                    ? 0
                    : 1;
    }
    if (which < 0) {
        edit_end(&e);
        return oerr(err, n, "give 'end' (start or end), or 'at' [x, y] near the end to extend");
    }
    return edit_commit(&e, hem_sketch_extend(&e.s, &e.ctx, i, which, &e.rep), result, err, n);
}

static int exec_split(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    Edit e;
    if (edit_begin(doc, p, &e, err, n) != 0) {
        return -1;
    }
    double q[2], t = 0.0;
    const int i = edit_ent(&e, pget(p, "entity"), err, n);
    if (i < 0 || at_param(p, q, err, n) != 0) {
        edit_end(&e);
        return -1;
    }
    if (hem_sketch_pick(&e.s, i, q, &t) != 0) {
        edit_end(&e);
        return oerr(err, n, "a point cannot be split: pick a curve");
    }
    return edit_commit(&e, hem_sketch_split(&e.s, &e.ctx, i, t, &e.rep), result, err, n);
}

#define EDIT_MAX 1000

static int exec_offset(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    Edit e;
    if (edit_begin(doc, p, &e, err, n) != 0) {
        return -1;
    }
    static int idx[EDIT_MAX];
    double d = 0.0;
    const int k = edit_ents(&e, pget(p, "entity"), idx, EDIT_MAX, err, n);
    if (k < 0 || edit_qty(&e, pget(p, "distance"), HEM_QTY_LENGTH, "distance", &d, err, n) != 0) {
        edit_end(&e);
        return -1;
    }
    const char *corner = sget(p, "corner");
    const HemSkCorner c =
        corner && strcmp(corner, "extend") == 0 ? HEM_SK_CORNER_EXTEND : HEM_SK_CORNER_ARC;
    const int constrain = !cJSON_IsFalse(pget(p, "constrain"));
    return edit_commit(&e, hem_sketch_offset(&e.s, &e.ctx, idx, k, d, c, constrain, &e.rep), result,
                       err, n);
}

static int exec_mirror(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    Edit e;
    if (edit_begin(doc, p, &e, err, n) != 0) {
        return -1;
    }
    static int idx[EDIT_MAX];
    const int k = edit_ents(&e, pget(p, "entity"), idx, EDIT_MAX, err, n);
    const int axis = k < 0 ? -1 : edit_ent(&e, pget(p, "axis"), err, n);
    if (k < 0 || axis < 0) {
        edit_end(&e);
        return -1;
    }
    const int sym = !cJSON_IsFalse(pget(p, "symmetric"));
    return edit_commit(&e, hem_sketch_mirror(&e.s, &e.ctx, idx, k, axis, sym, &e.rep), result, err,
                       n);
}

static int two_curves(const Edit *e, const cJSON *p, int ab[2], char *err, size_t n) {
    const cJSON *v = pget(p, "entity");
    if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) != 2) {
        return oerr(err, n, "'entity' must list the two curves that meet, by name or id");
    }
    return edit_ents(e, v, ab, 2, err, n) == 2 ? 0 : -1;
}

static int exec_fillet(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    Edit e;
    if (edit_begin(doc, p, &e, err, n) != 0) {
        return -1;
    }
    int ab[2];
    double r = 0.0;
    if (two_curves(&e, p, ab, err, n) != 0 ||
        edit_qty(&e, pget(p, "radius"), HEM_QTY_LENGTH, "radius", &r, err, n) != 0) {
        edit_end(&e);
        return -1;
    }
    return edit_commit(&e, hem_sketch_fillet(&e.s, &e.ctx, ab[0], ab[1], r, &e.rep), result, err,
                       n);
}

static int exec_chamfer(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    Edit e;
    if (edit_begin(doc, p, &e, err, n) != 0) {
        return -1;
    }
    int ab[2];
    double d1 = 0.0, d2 = 0.0;
    if (two_curves(&e, p, ab, err, n) != 0 ||
        edit_qty(&e, pget(p, "distance"), HEM_QTY_LENGTH, "distance", &d1, err, n) != 0 ||
        (pget(p, "distance2") &&
         edit_qty(&e, pget(p, "distance2"), HEM_QTY_LENGTH, "distance2", &d2, err, n) != 0)) {
        edit_end(&e);
        return -1;
    }
    if (!pget(p, "distance2")) {
        d2 = d1;
    }
    return edit_commit(&e, hem_sketch_chamfer(&e.s, &e.ctx, ab[0], ab[1], d1, d2, &e.rep), result,
                       err, n);
}

static int exec_pattern(cJSON *doc, const cJSON *p, cJSON *result, char *err, size_t n) {
    Edit e;
    if (edit_begin(doc, p, &e, err, n) != 0) {
        return -1;
    }
    static int idx[EDIT_MAX];
    const int k = edit_ents(&e, pget(p, "entity"), idx, EDIT_MAX, err, n);
    const cJSON *cnt = pget(p, "count");
    if (k < 0) {
        edit_end(&e);
        return -1;
    }
    if (!cJSON_IsNumber(cnt) || cnt->valuedouble != floor(cnt->valuedouble) ||
        cnt->valuedouble < 2 || cnt->valuedouble > 1000) {
        edit_end(&e);
        return oerr(err, n, "'count' must be a whole number from 2 to 1000 (the original counts)");
    }
    const int count = cnt->valueint;
    const char *kind = sget(p, "kind") ? sget(p, "kind") : "linear";
    int rc;
    if (strcmp(kind, "circular") == 0) {
        double c[2], step = 2.0 * 3.14159265358979323846 / count;
        if (coords(pget(p, "centre"), c) != 0) {
            edit_end(&e);
            return oerr(err, n, "a circular pattern needs 'centre': [x, y] in metres");
        }
        if (pget(p, "angle") &&
            edit_qty(&e, pget(p, "angle"), HEM_QTY_ANGLE, "angle", &step, err, n) != 0) {
            edit_end(&e);
            return -1;
        }
        rc = hem_sketch_circular_pattern(&e.s, &e.ctx, idx, k, c[0], c[1], step, count, &e.rep);
    } else if (strcmp(kind, "linear") == 0) {
        double s[2];
        if (coords(pget(p, "step"), s) != 0) {
            edit_end(&e);
            return oerr(err, n, "a linear pattern needs 'step': [dx, dy] in metres between copies");
        }
        rc = hem_sketch_linear_pattern(&e.s, &e.ctx, idx, k, s[0], s[1], count, &e.rep);
    } else {
        edit_end(&e);
        return oerr(err, n, "'kind' must be linear or circular");
    }
    return edit_commit(&e, rc, result, err, n);
}

/* ------------------------------------------------------------------ the table */

static const HemOperator k_ops[] = {
    {"variable.set", "Set variable",
     "Create a variable or change its expression (an expression with units: \"25 mm\", \"width "
     "/ 2\"), description or name (new_name renames it in every expression that uses it).",
     "op.variable.set", NULL, exec_var_set},
    {"variable.remove", "Remove variable",
     "Remove a variable that no expression uses (the message names those that do).",
     "op.variable.remove", NULL, exec_var_remove},
    {"datum.add", "Add datum",
     "Add reference geometry: a plane (fixed, offset from a plane, or through three points), an "
     "axis, a point or a coordinate system, optionally placed in a world frame.",
     "op.datum.add", NULL, exec_datum_add},
    {"datum.update", "Change datum", "Change a datum's name, method, vectors, base or offset.",
     "op.datum.update", NULL, exec_datum_update},
    {"datum.remove", "Remove datum", "Remove a datum no sketch or other datum is based on.",
     "op.datum.remove", NULL, exec_datum_remove},
    {"sketch.create", "New sketch",
     "Create an empty sketch on a plane: XY, YZ, ZX, or a plane or coordinate-system datum.",
     "op.sketch.create", NULL, exec_sketch_create},
    {"sketch.remove", "Delete sketch", "Remove a sketch and everything in it.", "op.sketch.remove",
     NULL, exec_sketch_remove},
    {"sketch.rename", "Rename sketch", "Give a sketch another name (references use its id).",
     "op.sketch.rename", NULL, exec_sketch_rename},
    {"sketch.set_plane", "Move sketch to plane",
     "Put a sketch on another plane; its 2D geometry stays as it is.", "op.sketch.set_plane", NULL,
     exec_sketch_plane},
    {"sketch.add_entity", "Add sketch geometry",
     "Add a point, line, arc, circle, ellipse or spline to a sketch. Its points are existing "
     "points (name or id) or [x, y] for new ones, in metres in the sketch plane.",
     "op.sketch.add_entity", NULL, exec_add_entity},
    {"sketch.add_polyline", "Add polyline",
     "Add connected lines through points (existing ones or [x, y]), open or closed; the lines "
     "share their corner points.",
     "op.sketch.add_polyline", NULL, exec_add_polyline},
    {"sketch.add_rectangle", "Add rectangle",
     "Add a rectangle from two opposite corners (or the centre and a corner): four points, four "
     "lines, two horizontal and two vertical constraints.",
     "op.sketch.add_rectangle", NULL, exec_add_rectangle},
    {"sketch.remove_entity", "Delete sketch geometry",
     "Remove entities, the curves on removed points, the points only removed curves used, and "
     "the constraints on any of them.",
     "op.sketch.remove_entity", NULL, exec_remove_entity},
    {"sketch.move_point", "Move point",
     "Put a point at a position and solve again (a point the constraints hold goes back).",
     "op.sketch.move_point", NULL, exec_move_point},
    {"sketch.drag", "Drag point",
     "Drag a point (or a curve, by where it was grabbed) towards a target: it follows as far "
     "as the constraints allow, and the free geometry moves as little as possible.",
     "op.sketch.move_point", NULL, exec_drag},
    {"sketch.set_construction", "Construction geometry",
     "Make entities construction geometry (used by constraints, not by features), or normal "
     "again; without a value it toggles.",
     "op.sketch.set_construction", NULL, exec_construction},
    {"sketch.constrain", "Add constraint",
     "Add a geometric constraint or a dimension between entities. A dimension's value is an "
     "expression over the variables (\"width / 2\"); without one it keeps the size it has.",
     "op.sketch.constrain", NULL, exec_constrain},
    {"sketch.remove_constraint", "Delete constraint", "Remove constraints or dimensions.",
     "op.sketch.remove_constraint", NULL, exec_remove_constraint},
    {"sketch.set_dimension", "Set dimension",
     "Change a dimension's value (an expression with units) or make it driving or driven.",
     "op.sketch.set_dimension", NULL, exec_set_dimension},
    {"sketch.solve", "Solve sketch",
     "Solve a sketch again from where it is (or every sketch), and report its state.",
     "op.sketch.solve", NULL, exec_solve},
    {"sketch.trim", "Trim",
     "Remove the piece of a curve between its nearest crossings with other curves either side "
     "of the point picked ('at'); a curve nothing crosses goes whole. Kept pieces keep their "
     "ids; constraints that no longer hold are removed and listed.",
     "op.sketch.trim", NULL, exec_trim},
    {"sketch.extend", "Extend",
     "Extend a line or arc from one end ('end', or the end nearest 'at') to the nearest curve "
     "it meets.",
     "op.sketch.extend", NULL, exec_extend},
    {"sketch.split", "Split",
     "Split a line, arc or spline in two at the point picked ('at'); the pieces share a new "
     "point.",
     "op.sketch.split", NULL, exec_split},
    {"sketch.offset", "Offset",
     "Copy a chain of connected lines and arcs (or a circle) at a distance to its left "
     "(negative: right), the corners rounded or extended; the copy can be tied to the original "
     "by parallel and distance constraints.",
     "op.sketch.offset", NULL, exec_offset},
    {"sketch.mirror", "Mirror",
     "Mirror copies of entities about a line; symmetric constraints keep the copy following "
     "the original.",
     "op.sketch.mirror", NULL, exec_mirror},
    {"sketch.fillet", "Fillet",
     "Round the corner where two curves meet with an arc of a radius, tangent to both.",
     "op.sketch.fillet", NULL, exec_fillet},
    {"sketch.chamfer", "Chamfer",
     "Cut the corner where two lines meet with a line, set back by a distance along each.",
     "op.sketch.chamfer", NULL, exec_chamfer},
    {"sketch.pattern", "Pattern",
     "Repeat entities: count copies in all (the original counts) in a row by a step, or round "
     "a centre by an angle.",
     "op.sketch.pattern", NULL, exec_pattern},
};

const HemOperator *hem_sketch_operators(int *count) {
    *count = (int)(sizeof k_ops / sizeof k_ops[0]);
    return k_ops;
}

/* ------------------------------------------------------------------ selection */

/* Split "sketches/<s>/entities/<e>" into its sketch and entity segments. */
static int entity_path(const char *path, char *sk, size_t sks, char *ent, size_t es) {
    const char *pre = "sketches/";
    if (!path || strncmp(path, pre, strlen(pre)) != 0) {
        return 0;
    }
    const char *a = path + strlen(pre);
    const char *b = strchr(a, '/');
    if (!b || strncmp(b, "/entities/", 10) != 0) {
        return 0;
    }
    snprintf(sk, sks, "%.*s", (int)(b - a), a);
    snprintf(ent, es, "%s", b + 10);
    return !strchr(ent, '/');
}

int hem_sketch_selection_pick(const HemSelection *sel, const cJSON *doc, HemSkPick *pick,
                              char *sketch_out, size_t size) {
    memset(pick, 0, sizeof *pick);
    if (sketch_out && size) {
        sketch_out[0] = 0;
    }
    const cJSON *first = NULL;
    for (int i = 0; sel && i < sel->count; ++i) {
        char sk[128], ent[128];
        if (!entity_path(sel->paths[i], sk, sizeof sk, ent, sizeof ent)) {
            memset(pick, 0, sizeof *pick);
            return 0;
        }
        const cJSON *s = hem_design_find(cJSON_GetObjectItemCaseSensitive(doc, "sketches"), sk);
        if (!s || (first && s != first)) {
            memset(pick, 0, sizeof *pick);
            return 0;
        }
        first = s;
        const cJSON *e = hem_design_find(cJSON_GetObjectItemCaseSensitive(s, "entities"), ent);
        const int k = hem_sketch_kind_from_name(sget(e, "kind"));
        switch (k) {
        case HEM_SK_POINT:
            ++pick->points;
            break;
        case HEM_SK_LINE:
            ++pick->lines;
            break;
        case HEM_SK_ARC:
            ++pick->arcs;
            break;
        case HEM_SK_CIRCLE:
            ++pick->circles;
            break;
        case HEM_SK_ELLIPSE:
            ++pick->ellipses;
            break;
        case HEM_SK_SPLINE:
            ++pick->splines;
            break;
        default:
            memset(pick, 0, sizeof *pick);
            return 0;
        }
        ++pick->total;
    }
    if (first && sketch_out && size) {
        snprintf(sketch_out, size, "%s", sget(first, "id") ? sget(first, "id") : "");
    }
    return pick->total;
}

int hem_sketch_con_accepts(HemSkCon kind, const HemSkPick *k) {
    const int curves = k->lines + k->arcs + k->circles + k->ellipses + k->splines;
    const int rounds = k->arcs + k->circles;
    switch (kind) {
    case HEM_SKC_COINCIDENT:
    case HEM_SKC_HDISTANCE:
    case HEM_SKC_VDISTANCE:
        return k->total == 2 && k->points == 2;
    case HEM_SKC_POINT_ON:
        return k->total == 2 && k->points == 1 && curves == 1;
    case HEM_SKC_HORIZONTAL:
    case HEM_SKC_VERTICAL:
        return (k->total == 1 && k->lines == 1) || (k->total == 2 && k->points == 2);
    case HEM_SKC_PARALLEL:
    case HEM_SKC_PERPENDICULAR:
    case HEM_SKC_COLLINEAR:
    case HEM_SKC_ANGLE:
        return k->total == 2 && k->lines == 2;
    case HEM_SKC_TANGENT:
        return k->total == 2 && curves == 2 && k->lines < 2 && k->ellipses + k->splines <= 2;
    case HEM_SKC_CURVATURE:
        return k->total == 2 && curves == 2 && k->splines >= 1 && k->circles == 0 &&
               k->ellipses == 0;
    case HEM_SKC_CONCENTRIC:
        return k->total == 2 && rounds + k->ellipses == 2;
    case HEM_SKC_EQUAL:
        return k->total == 2 && (k->lines == 2 || rounds == 2);
    case HEM_SKC_SYMMETRIC:
        return k->total == 3 && k->points == 2 && k->lines == 1;
    case HEM_SKC_MIDPOINT:
        return k->total == 2 && k->points == 1 && k->lines == 1;
    case HEM_SKC_FIX:
        return k->total == 1 && k->points == 1;
    case HEM_SKC_DISTANCE:
        return k->total == 2 &&
               (k->points == 2 || (k->points == 1 && k->lines == 1) || k->lines == 2);
    case HEM_SKC_LENGTH:
        return k->total == 1 && k->lines == 1;
    case HEM_SKC_RADIUS:
    case HEM_SKC_DIAMETER:
        return k->total == 1 && rounds == 1;
    case HEM_SKC_ARC_LENGTH:
        return k->total == 1 && k->arcs == 1;
    }
    return 0;
}

/* Relevance rules (the Tools tab ranks by them). */
static int in_sketch_or_none(const HemSelection *sel, const cJSON *doc) {
    (void)doc;
    if (!sel || sel->count == 0) {
        return 1;
    }
    return sel->count == 1 && strncmp(sel->paths[0], "sketches/", 9) == 0 &&
           !strchr(sel->paths[0] + 9, '/');
}

/* Without the document, a selection is judged by its paths alone (doc/tools.h): all of them
 * entities of a sketch. */
static int all_entities(const HemSelection *sel) {
    char sk[128], ent[128];
    for (int i = 0; sel && i < sel->count; ++i) {
        if (!entity_path(sel->paths[i], sk, sizeof sk, ent, sizeof ent)) {
            return 0;
        }
    }
    return sel && sel->count > 0;
}

static int entities_picked(const HemSelection *sel, const cJSON *doc) {
    if (!doc) {
        return all_entities(sel);
    }
    HemSkPick k;
    return hem_sketch_selection_pick(sel, doc, &k, NULL, 0) > 0;
}

static int constraint_accepts_any(const HemSelection *sel, const cJSON *doc) {
    if (!doc) {
        return all_entities(sel);
    }
    HemSkPick k;
    if (hem_sketch_selection_pick(sel, doc, &k, NULL, 0) <= 0) {
        return 0;
    }
    for (int i = 0; i < HEM_SKC_COUNT; ++i) {
        if (hem_sketch_con_accepts((HemSkCon)i, &k)) {
            return 1;
        }
    }
    return 0;
}

static int selected_under(const HemSelection *sel, const char *pre) {
    if (!sel || sel->count != 1) {
        return 0;
    }
    const size_t n = strlen(pre);
    /* the item itself ("sketches/S1"), not what is inside it */
    return strncmp(sel->paths[0], pre, n) == 0 && !strchr(sel->paths[0] + n, '/');
}

static int constraint_selected(const HemSelection *sel, const cJSON *doc) {
    (void)doc;
    return sel && sel->count >= 1 && strstr(sel->paths[0], "/constraints/") != NULL &&
           strncmp(sel->paths[0], "sketches/", 9) == 0;
}

static int point_selected(const HemSelection *sel, const cJSON *doc) {
    if (!doc) {
        return all_entities(sel) && sel->count == 1;
    }
    HemSkPick k;
    return hem_sketch_selection_pick(sel, doc, &k, NULL, 0) == 1 && k.points == 1;
}

static int variable_selected(const HemSelection *sel, const cJSON *doc) {
    (void)doc;
    return selected_under(sel, "variables/");
}

static int variable_or_none(const HemSelection *sel, const cJSON *doc) {
    (void)doc;
    return !sel || sel->count == 0 || selected_under(sel, "variables") ||
           selected_under(sel, "variables/");
}

static int datum_selected(const HemSelection *sel, const cJSON *doc) {
    (void)doc;
    return selected_under(sel, "datums/");
}

static int datum_or_none(const HemSelection *sel, const cJSON *doc) {
    (void)doc;
    return !sel || sel->count == 0 || selected_under(sel, "datums") ||
           selected_under(sel, "datums/");
}

static int sketch_selected(const HemSelection *sel, const cJSON *doc) {
    (void)doc;
    return selected_under(sel, "sketches/");
}

/* The editing tools' relevance: the curves they take. Without the document, a selection is
 * judged by its paths alone (doc/tools.h): any entities of a sketch, as the other sketch tools
 * do, so relevance agrees with the selection kinds the tools apply to. */
static int picked(const HemSelection *sel, const cJSON *doc, HemSkPick *k) {
    memset(k, 0, sizeof *k);
    if (!doc) {
        return all_entities(sel) ? -1 : 0; /* by the paths alone: entities, kinds unknown */
    }
    return hem_sketch_selection_pick(sel, doc, k, NULL, 0) > 0;
}

static int one_curve(const HemSelection *sel, const cJSON *doc) {
    HemSkPick k;
    const int r = picked(sel, doc, &k);
    return r < 0 ? 1 : r && k.total == 1 && k.points == 0;
}

static int one_line_or_arc(const HemSelection *sel, const cJSON *doc) {
    HemSkPick k;
    const int r = picked(sel, doc, &k);
    return r < 0 ? 1 : r && k.total == 1 && k.lines + k.arcs == 1;
}

static int curves_picked(const HemSelection *sel, const cJSON *doc) {
    HemSkPick k;
    const int r = picked(sel, doc, &k);
    return r < 0 || (r && k.points == 0 && k.lines + k.arcs + k.circles == k.total);
}

static int mirror_picked(const HemSelection *sel, const cJSON *doc) {
    HemSkPick k;
    const int r = picked(sel, doc, &k);
    return r < 0 ? 1 : r && k.total >= 2 && k.lines >= 1;
}

static int two_curves_picked(const HemSelection *sel, const cJSON *doc) {
    HemSkPick k;
    const int r = picked(sel, doc, &k);
    return r < 0 ? 1 : r && k.total == 2 && k.lines + k.arcs == 2;
}

static int two_lines_picked(const HemSelection *sel, const cJSON *doc) {
    HemSkPick k;
    const int r = picked(sel, doc, &k);
    return r < 0 ? 1 : r && k.total == 2 && k.lines == 2;
}

#define MOD_ "modelling"
static const HemOperatorInfo k_info[] = {
    {"variable.set", MOD_, "variable", "", "Set variable", 0, variable_or_none, "none variable"},
    {"variable.remove", MOD_, "variable", "", "Remove variable", 0, variable_selected, "variable"},
    {"datum.add", MOD_, "datum", "", "Add datum", 0, datum_or_none, "none datum"},
    {"datum.update", MOD_, "datum", "", "Change datum", 0, datum_selected, "datum"},
    {"datum.remove", MOD_, "datum", "", "Remove datum", 0, datum_selected, "datum"},
    {"sketch.create", MOD_, "sketch", "Shift+K", "New sketch", 0, in_sketch_or_none, "none sketch"},
    {"sketch.remove", MOD_, "sketch", "", "Delete sketch", 0, sketch_selected, "sketch"},
    {"sketch.rename", MOD_, "sketch", "", "Rename sketch", 0, sketch_selected, "sketch"},
    {"sketch.set_plane", MOD_, "sketch", "", "Move sketch to plane", 0, sketch_selected, "sketch"},
    {"sketch.add_entity", MOD_, "sketch", "L", "Add sketch geometry", HEM_OPF_MODAL,
     in_sketch_or_none, "none sketch"},
    {"sketch.add_polyline", MOD_, "sketch", "Shift+L", "Add polyline", HEM_OPF_MODAL,
     in_sketch_or_none, "none sketch"},
    {"sketch.add_rectangle", MOD_, "sketch", "", "Add rectangle", HEM_OPF_MODAL, in_sketch_or_none,
     "none sketch"},
    {"sketch.remove_entity", MOD_, "sketch", "", "Delete sketch geometry", 0, entities_picked,
     "sketch.entity"},
    {"sketch.move_point", MOD_, "sketch", "", "Move point", 0, point_selected, "sketch.entity"},
    {"sketch.drag", MOD_, "sketch", "", "Drag point", HEM_OPF_MODAL, point_selected,
     "sketch.entity"},
    {"sketch.set_construction", MOD_, "sketch", "X", "Construction geometry", 0, entities_picked,
     "sketch.entity"},
    {"sketch.constrain", MOD_, "sketch", "", "Add constraint", 0, constraint_accepts_any,
     "sketch.entity"},
    {"sketch.remove_constraint", MOD_, "sketch", "", "Delete constraint", 0, constraint_selected,
     "sketch.constraint"},
    {"sketch.set_dimension", MOD_, "sketch", "", "Set dimension", 0, constraint_selected,
     "sketch.constraint"},
    {"sketch.solve", MOD_, "sketch", "", "Solve sketch", 0, in_sketch_or_none, "none sketch"},
    {"sketch.trim", MOD_, "sketch", "", "Trim", 0, one_curve, "sketch.entity"},
    {"sketch.extend", MOD_, "sketch", "", "Extend", 0, one_line_or_arc, "sketch.entity"},
    {"sketch.split", MOD_, "sketch", "", "Split", 0, one_curve, "sketch.entity"},
    {"sketch.offset", MOD_, "sketch", "", "Offset", 0, curves_picked, "sketch.entity"},
    {"sketch.mirror", MOD_, "sketch", "", "Mirror", 0, mirror_picked, "sketch.entity"},
    {"sketch.fillet", MOD_, "sketch", "", "Fillet", 0, two_curves_picked, "sketch.entity"},
    {"sketch.chamfer", MOD_, "sketch", "", "Chamfer", 0, two_lines_picked, "sketch.entity"},
    {"sketch.pattern", MOD_, "sketch", "", "Pattern", 0, entities_picked, "sketch.entity"},
};

const HemOperatorInfo *hem_sketch_operator_info(int *count) {
    *count = (int)(sizeof k_info / sizeof k_info[0]);
    return k_info;
}

/* ------------------------------------------------------------------ selection kinds */

static int under(const char *path, const char *list, const char *sub) {
    const size_t n = strlen(list);
    if (!path || strncmp(path, list, n) != 0 || path[n] != '/') {
        return 0;
    }
    const char *rest = path + n + 1;
    const char *slash = strchr(rest, '/');
    if (!sub) {
        return rest[0] && !slash;
    }
    const size_t m = strlen(sub);
    return slash && strncmp(slash + 1, sub, m) == 0 && slash[1 + m] == '/' && slash[2 + m] &&
           !strchr(slash + 2 + m, '/');
}

static int m_entity(const char *path, const cJSON *doc) {
    (void)doc;
    return under(path, "sketches", "entities");
}
static int m_constraint(const char *path, const cJSON *doc) {
    (void)doc;
    return under(path, "sketches", "constraints");
}
static int m_sketch(const char *path, const cJSON *doc) {
    (void)doc;
    return under(path, "sketches", NULL);
}
static int m_datum(const char *path, const cJSON *doc) {
    (void)doc;
    return under(path, "datums", NULL);
}
static int m_variable(const char *path, const cJSON *doc) {
    (void)doc;
    return under(path, "variables", NULL);
}

static const HemSelectionKind k_kinds[] = {
    {"sketch.entity", MOD_, "sketch entity", "sketch entities", m_entity},
    {"sketch.constraint", MOD_, "constraint", "constraints", m_constraint},
    {"sketch", MOD_, "sketch", "sketches", m_sketch},
    {"datum", MOD_, "datum", "datums", m_datum},
    {"variable", MOD_, "variable", "variables", m_variable},
};

const HemSelectionKind *hem_design_selection_kinds(int *count) {
    *count = (int)(sizeof k_kinds / sizeof k_kinds[0]);
    return k_kinds;
}
