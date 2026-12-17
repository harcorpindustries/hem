/*
 * The Structures view's model (struct_model.h).
 */
#include "app/struct_model.h"

#include "app/inspect.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const HemStructQty k_qty[] = {
    {"displacement", "Displacement", "u", -1, 0},
    {"ux", "Displacement x", "u", 0, 1},
    {"uy", "Displacement y", "u", 1, 1},
    {"uz", "Displacement z", "u", 2, 1},
    {"von_mises", "von Mises stress", "von_mises", -2, 0},
    {"sxx", "Stress xx", "stress", 0, 1},
    {"syy", "Stress yy", "stress", 1, 1},
    {"szz", "Stress zz", "stress", 2, 1},
    {"syz", "Stress yz", "stress", 3, 1},
    {"sxz", "Stress xz", "stress", 4, 1},
    {"sxy", "Stress xy", "stress", 5, 1},
    {"yield_ratio", "Yield ratio", "yield_ratio", -2, 0},
};
#define NQTY ((int)(sizeof k_qty / sizeof k_qty[0]))

int hem_struct_qty_count(void) {
    return NQTY;
}

const HemStructQty *hem_struct_qty(int i) {
    return i >= 0 && i < NQTY ? &k_qty[i] : NULL;
}

int hem_struct_qty_find(const char *key) {
    for (int i = 0; key && i < NQTY; ++i) {
        if (strcmp(key, k_qty[i].key) == 0) {
            return i;
        }
    }
    return -1;
}

static int field_of(HemWorld *w, const char *mname, const char *field) {
    char fname[160];
    snprintf(fname, sizeof fname, "%s.%s", mname, field);
    return hem_world_find_field(w, fname);
}

int hem_struct_plane(HemWorld *w, const char *mname, const char *key, int axis, double position,
                     const int *mat, HemStructPlane *pl) {
    memset(pl, 0, sizeof *pl);
    const int qi = hem_struct_qty_find(key);
    if (!w || !mname || qi < 0) {
        return -1;
    }
    pl->q = &k_qty[qi];
    const int fi = field_of(w, mname, pl->q->field), ui = field_of(w, mname, "u");
    HemFieldInfo info;
    if (fi < 0 || ui < 0 || hem_world_field_info(w, fi, &info) != 0) {
        return -1;
    }
    snprintf(pl->unit, sizeof pl->unit, "%s", info.unit);
    pl->d = hem_world_field_data(w, fi);
    pl->u = hem_world_field_data(w, ui);
    pl->g = hem_world_region_grid(w, info.region);
    pl->mat = mat;
    if (!pl->d || !pl->u || !pl->g) {
        return -1;
    }
    const HemGridSpec *g = pl->g;
    if (axis < 0 || axis > 2) { /* the thinnest axis: a plate's plane */
        axis = 2;
        for (int a = 1; a >= 0; --a) {
            axis = g->n[a] < g->n[axis] ? a : axis;
        }
    }
    pl->axis = axis;
    pl->a1 = axis == 0 ? 1 : 0; /* x across unless x is the normal; z up unless z is */
    pl->a2 = axis == 2 ? 1 : 2;
    const double f = isfinite(position) ? floor((position - g->origin[axis]) / g->cell[axis])
                                        : floor(0.5 * (double)g->n[axis]);
    pl->layer = f < 0.0 ? 0 : f > (double)g->n[axis] - 1.0 ? (long)g->n[axis] - 1 : (long)f;
    pl->nc = (size_t)g->n[0] * g->n[1] * g->n[2];
    return 0;
}

size_t hem_struct_cell(const HemStructPlane *pl, long i, long j) {
    size_t idx[3];
    idx[pl->axis] = (size_t)pl->layer;
    idx[pl->a1] = (size_t)i;
    idx[pl->a2] = (size_t)j;
    return idx[0] + (size_t)pl->g->n[0] * (idx[1] + (size_t)pl->g->n[1] * idx[2]);
}

int hem_struct_solid(const HemStructPlane *pl, size_t q) {
    return q < pl->nc && (!pl->mat || pl->mat[q] >= 0);
}

double hem_struct_value(const HemStructPlane *pl, size_t q) {
    if (pl->q->comp == -1) {
        const double x = pl->d[q], y = pl->d[pl->nc + q], z = pl->d[2 * pl->nc + q];
        return sqrt(x * x + y * y + z * z);
    }
    return pl->q->comp >= 0 ? pl->d[(size_t)pl->q->comp * pl->nc + q] : pl->d[q];
}

void hem_struct_range(const HemStructPlane *pl, double *lo, double *hi) {
    const long n1 = (long)pl->g->n[pl->a1], n2 = (long)pl->g->n[pl->a2];
    double a = INFINITY, b = -INFINITY;
    for (long j = 0; j < n2; ++j) {
        for (long i = 0; i < n1; ++i) {
            const size_t q = hem_struct_cell(pl, i, j);
            const double v = hem_struct_solid(pl, q) ? hem_struct_value(pl, q) : NAN;
            if (isfinite(v)) {
                a = fmin(a, v);
                b = fmax(b, v);
            }
        }
    }
    if (!(b >= a)) {
        *lo = 0.0;
        *hi = 1.0;
        return;
    }
    if (pl->q->sgn) {
        const double m = fmax(fabs(a), fabs(b));
        a = -m;
        b = m;
    }
    if (!(b > a)) { /* a uniform plane: a range around its value */
        const double d = a != 0.0 ? fabs(a) * 1e-6 : 1.0;
        a -= pl->q->sgn ? d : 0.0;
        b = a + (pl->q->sgn ? 2.0 * d : d);
    }
    *lo = a;
    *hi = b;
}

void hem_struct_node_disp(const HemStructPlane *pl, long i, long j, double out[2]) {
    const long n1 = (long)pl->g->n[pl->a1], n2 = (long)pl->g->n[pl->a2];
    double s1 = 0.0, s2 = 0.0;
    int cnt = 0;
    for (long dj = -1; dj <= 0; ++dj) {
        for (long di = -1; di <= 0; ++di) {
            const long ci = i + di, cj = j + dj;
            if (ci < 0 || cj < 0 || ci >= n1 || cj >= n2) {
                continue;
            }
            const size_t q = hem_struct_cell(pl, ci, cj);
            if (!hem_struct_solid(pl, q)) {
                continue;
            }
            const double a = pl->u[(size_t)pl->a1 * pl->nc + q];
            const double b = pl->u[(size_t)pl->a2 * pl->nc + q];
            if (isfinite(a) && isfinite(b)) {
                s1 += a;
                s2 += b;
                ++cnt;
            }
        }
    }
    out[0] = cnt ? s1 / cnt : 0.0;
    out[1] = cnt ? s2 / cnt : 0.0;
}

double hem_struct_plane_umax(const HemStructPlane *pl) {
    const long n1 = (long)pl->g->n[pl->a1], n2 = (long)pl->g->n[pl->a2];
    double m = 0.0;
    for (long j = 0; j < n2; ++j) {
        for (long i = 0; i < n1; ++i) {
            const size_t q = hem_struct_cell(pl, i, j);
            if (hem_struct_solid(pl, q)) {
                const double a = pl->u[(size_t)pl->a1 * pl->nc + q];
                const double b = pl->u[(size_t)pl->a2 * pl->nc + q];
                const double r = sqrt(a * a + b * b);
                m = isfinite(r) ? fmax(m, r) : m;
            }
        }
    }
    return m;
}

double hem_struct_auto_magnification(double umax, double extent) {
    if (!(umax > 0.0) || !(extent > 0.0) || !isfinite(umax)) {
        return 1.0;
    }
    const double raw = 0.1 * extent / umax;
    if (!(raw > 1.0)) {
        return 1.0;
    }
    const double p = pow(10.0, floor(log10(raw)));
    const double m = raw / p;
    /* 1, 2 or 5 times p, rounded down (a hair of slack for raw already on a step) */
    const double step = m >= 5.0 * (1.0 - 1e-12) ? 5.0 : m >= 2.0 * (1.0 - 1e-12) ? 2.0 : 1.0;
    return step * p;
}

/* The scene's physics entry of `module` as JSON (caller deletes), or NULL. */
static cJSON *entry(const HemScene *s, const char *module) {
    const HemWorldScene *ws = s ? s->world : NULL;
    for (int i = 0; ws && module && i < ws->n_physics; ++i) {
        if (strcmp(ws->physics[i].name, module) == 0 && ws->physics[i].config) {
            return cJSON_Parse(ws->physics[i].config);
        }
    }
    return NULL;
}

int hem_struct_doc_mode(const HemScene *s, const char *module) {
    cJSON *e = entry(s, module);
    if (!e) {
        return 0;
    }
    const cJSON *m = cJSON_GetObjectItemCaseSensitive(e, "mode_shown");
    const int mode = cJSON_IsNumber(m) && m->valuedouble >= 1.0 ? (int)m->valuedouble : 1;
    cJSON_Delete(e);
    return mode;
}

int hem_struct_doc_set_mode(HemScene *s, const char *module, int mode, char *err, size_t n) {
    cJSON *e = entry(s, module);
    if (!e) {
        snprintf(err, n, "the scene has no physics module '%s'", module ? module : "");
        return -1;
    }
    cJSON_Delete(e);
    char path[160];
    snprintf(path, sizeof path, "physics/%s/mode_shown", module);
    cJSON *v = cJSON_CreateNumber(mode);
    const int rc = v ? hem_inspect_set(s, path, v, err, n) : -1;
    cJSON_Delete(v);
    return rc;
}
