/*
 * Rigid-body module set-up: the bodies' objects from the scene (their shapes, densities and
 * cells on the region's grid), the options, the mass properties, and the bodies and joints
 * ready to move.
 */
#include "rigid/rigid.h"

#include "hem/hem.h"
#include "schema/options.h"

#include <cJSON.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;
#define T_REF 293.15 /* K: where temperature-dependent densities are evaluated */
#define G_STD 9.80665

static int rerr(char *err, size_t n, const char *fmt, ...) HEM_PRINTF_LIKE(3, 4);
static int rerr(char *err, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
    return -1;
}

static char *dup_str(const char *s) {
    const size_t len = strlen(s);
    char *d = (char *)malloc(len + 1);
    if (d) {
        memcpy(d, s, len + 1);
    }
    return d;
}

static int enum_index(const char *s, const char *choices) {
    int i = 0;
    const char *p = choices;
    const size_t len = s ? strlen(s) : 0;
    while (s && *p) {
        const char *bar = strchr(p, '|');
        const size_t l = bar ? (size_t)(bar - p) : strlen(p);
        if (l == len && strncmp(p, s, l) == 0) {
            return i;
        }
        ++i;
        if (!bar) {
            break;
        }
        p = bar + 1;
    }
    return 0;
}

static void get_vec3(const cJSON *o, const char *key, double out[3]) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (cJSON_IsNumber(v)) {
        out[0] = out[1] = out[2] = v->valuedouble;
    } else if (cJSON_IsArray(v) && cJSON_GetArraySize(v) == 3) {
        for (int a = 0; a < 3; ++a) {
            out[a] = cJSON_GetArrayItem(v, a)->valuedouble;
        }
    } else {
        out[0] = out[1] = out[2] = 0.0;
    }
}

static double norm3(const double v[3]) {
    return sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

/* ------------------------------------------------------------------ small linear algebra */

void rb_quat_mul(const double a[4], const double b[4], double o[4]) {
    const double w = a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3];
    const double x = a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2];
    const double y = a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1];
    const double z = a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0];
    o[0] = w;
    o[1] = x;
    o[2] = y;
    o[3] = z;
}

void rb_quat_rotate(const double q[4], const double v[3], double out[3]) {
    /* v + 2 w (u x v) + 2 u x (u x v), u = (x, y, z) */
    const double u[3] = {q[1], q[2], q[3]};
    const double t[3] = {2.0 * (u[1] * v[2] - u[2] * v[1]), 2.0 * (u[2] * v[0] - u[0] * v[2]),
                         2.0 * (u[0] * v[1] - u[1] * v[0])};
    out[0] = v[0] + q[0] * t[0] + (u[1] * t[2] - u[2] * t[1]);
    out[1] = v[1] + q[0] * t[1] + (u[2] * t[0] - u[0] * t[2]);
    out[2] = v[2] + q[0] * t[2] + (u[0] * t[1] - u[1] * t[0]);
}

void rb_quat_rotate_inv(const double q[4], const double v[3], double out[3]) {
    const double c[4] = {q[0], -q[1], -q[2], -q[3]};
    rb_quat_rotate(c, v, out);
}

void rb_quat_axis_angle(const double axis[3], double angle, double out[4]) {
    const double n = norm3(axis);
    const double s = sin(0.5 * angle);
    out[0] = cos(0.5 * angle);
    for (int a = 0; a < 3; ++a) {
        out[1 + a] = n > 0.0 ? s * axis[a] / n : 0.0;
    }
}

void rb_quat_normalise(double q[4]) {
    const double n = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (n > 0.0) {
        for (int k = 0; k < 4; ++k) {
            q[k] /= n;
        }
    } else {
        q[0] = 1.0;
        q[1] = q[2] = q[3] = 0.0;
    }
}

void rb_quat_from_matrix(const double m[9], double q[4]) {
    /* Shepperd's method: the largest of w, x, y, z first */
    const double tr = m[0] + m[4] + m[8];
    if (tr > m[0] && tr > m[4] && tr > m[8]) {
        const double s = 2.0 * sqrt(1.0 + tr);
        q[0] = 0.25 * s;
        q[1] = (m[7] - m[5]) / s;
        q[2] = (m[2] - m[6]) / s;
        q[3] = (m[3] - m[1]) / s;
    } else if (m[0] > m[4] && m[0] > m[8]) {
        const double s = 2.0 * sqrt(1.0 + m[0] - m[4] - m[8]);
        q[0] = (m[7] - m[5]) / s;
        q[1] = 0.25 * s;
        q[2] = (m[1] + m[3]) / s;
        q[3] = (m[2] + m[6]) / s;
    } else if (m[4] > m[8]) {
        const double s = 2.0 * sqrt(1.0 + m[4] - m[0] - m[8]);
        q[0] = (m[2] - m[6]) / s;
        q[1] = (m[1] + m[3]) / s;
        q[2] = 0.25 * s;
        q[3] = (m[5] + m[7]) / s;
    } else {
        const double s = 2.0 * sqrt(1.0 + m[8] - m[0] - m[4]);
        q[0] = (m[3] - m[1]) / s;
        q[1] = (m[2] + m[6]) / s;
        q[2] = (m[5] + m[7]) / s;
        q[3] = 0.25 * s;
    }
    rb_quat_normalise(q);
}

void rb_eigen3(const double a_in[9], double d[3], double v[9]) {
    double a[9];
    memcpy(a, a_in, sizeof a);
    for (int i = 0; i < 9; ++i) {
        v[i] = i % 4 == 0 ? 1.0 : 0.0;
    }
    for (int sweep = 0; sweep < 50; ++sweep) {
        const double off = fabs(a[1]) + fabs(a[2]) + fabs(a[5]);
        const double scale = fabs(a[0]) + fabs(a[4]) + fabs(a[8]);
        if (off <= 1e-300 || off <= 1e-17 * scale) {
            break;
        }
        for (int p = 0; p < 2; ++p) {
            for (int q = p + 1; q < 3; ++q) {
                const double apq = a[3 * p + q];
                if (apq == 0.0) {
                    continue;
                }
                const double theta = (a[3 * q + q] - a[3 * p + p]) / (2.0 * apq);
                const double t =
                    (theta >= 0.0 ? 1.0 : -1.0) / (fabs(theta) + sqrt(theta * theta + 1.0));
                const double c = 1.0 / sqrt(t * t + 1.0), s = t * c;
                for (int k = 0; k < 3; ++k) { /* columns p, q */
                    const double akp = a[3 * k + p], akq = a[3 * k + q];
                    a[3 * k + p] = c * akp - s * akq;
                    a[3 * k + q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) { /* rows p, q */
                    const double apk = a[3 * p + k], aqk = a[3 * q + k];
                    a[3 * p + k] = c * apk - s * aqk;
                    a[3 * q + k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double vkp = v[3 * k + p], vkq = v[3 * k + q];
                    v[3 * k + p] = c * vkp - s * vkq;
                    v[3 * k + q] = s * vkp + c * vkq;
                }
            }
        }
    }
    d[0] = a[0];
    d[1] = a[4];
    d[2] = a[8];
    /* ascending, columns along */
    for (int i = 0; i < 2; ++i) {
        for (int j = i + 1; j < 3; ++j) {
            if (d[j] < d[i]) {
                const double t = d[i];
                d[i] = d[j];
                d[j] = t;
                for (int k = 0; k < 3; ++k) {
                    const double u = v[3 * k + i];
                    v[3 * k + i] = v[3 * k + j];
                    v[3 * k + j] = u;
                }
            }
        }
    }
    /* right-handed: the third column is the cross product of the first two */
    const double det = v[0] * (v[4] * v[8] - v[5] * v[7]) - v[1] * (v[3] * v[8] - v[5] * v[6]) +
                       v[2] * (v[3] * v[7] - v[4] * v[6]);
    if (det < 0.0) {
        v[2] = -v[2];
        v[5] = -v[5];
        v[8] = -v[8];
    }
}

/* ------------------------------------------------------------------ set-up from a scene */

void rb_setup_free(RbSetup *s) {
    if (!s) {
        return;
    }
    for (int i = 0; s->obj && i < s->nobj; ++i) {
        free(s->obj[i].bits);
    }
    free(s->obj);
    free(s->json);
    free(s);
}

RbSetup *rb_setup_copy(const RbSetup *s) {
    RbSetup *d = (RbSetup *)calloc(1, sizeof *d);
    if (!d) {
        return NULL;
    }
    *d = *s;
    d->json = dup_str(s->json ? s->json : "{}");
    d->obj = s->nobj ? (RbObject *)calloc((size_t)s->nobj, sizeof *d->obj) : NULL;
    int ok = d->json && (s->nobj == 0 || d->obj);
    for (int i = 0; ok && i < s->nobj; ++i) {
        d->obj[i] = s->obj[i];
        d->obj[i].bits = NULL;
        if (s->obj[i].bits) {
            const size_t nb = (size_t)(s->obj[i].bn[0] * s->obj[i].bn[1] * s->obj[i].bn[2]);
            d->obj[i].bits = (unsigned char *)malloc(nb ? nb : 1);
            ok = d->obj[i].bits != NULL;
            if (ok) {
                memcpy(d->obj[i].bits, s->obj[i].bits, nb);
            }
        }
    }
    if (!ok) {
        if (!d->obj) {
            d->nobj = 0;
        }
        rb_setup_free(d);
        return NULL;
    }
    return d;
}

void hem_rigid_release_config(void *config) {
    rb_setup_free((RbSetup *)config);
}

/* Density of a material by name: the scene's, else the library's (0: none). */
static double material_density(const HemScene *sc, const char *name) {
    const HemMaterialPhysics *p = hem_scene_material_physics(sc, name);
    HemMaterialPhysics lib;
    if (!p && hem_scene_find_material(sc, name) < 0) {
        HemMaterial em;
        char e2[256];
        if (hem_material_library_get(name, &em, &lib, e2, sizeof e2) == 0) {
            p = &lib;
        }
    }
    return p ? hem_property_eval(&p->density, T_REF) : 0.0;
}

/* The object's cells on the grid: sums, and the bitmap of a mesh. */
static int voxelise(RbObject *o, const HemShape *sh, const HemGridSpec *g) {
    long i0[3], i1[3];
    for (int a = 0; a < 3; ++a) {
        /* clamped to the grid before converting (an object may lie far outside it) */
        const double top = (double)g->n[a] - 1.0;
        const double l = floor((o->lo[a] - g->origin[a]) / g->cell[a] - 0.5);
        const double h = ceil((o->hi[a] - g->origin[a]) / g->cell[a] - 0.5);
        const int in = l <= top && h >= 0.0;
        i0[a] = in ? (long)fmax(l, 0.0) : 0;
        i1[a] = in ? (long)fmin(h, top) : -1;
        o->b0[a] = i0[a];
        o->bn[a] = i1[a] >= i0[a] ? i1[a] - i0[a] + 1 : 0;
    }
    const size_t nb = (size_t)(o->bn[0] * o->bn[1] * o->bn[2]);
    if (o->kind == RB_SHAPE_VOXELS) {
        o->bits = (unsigned char *)calloc(nb ? nb : 1, 1);
        if (!o->bits) {
            return -1;
        }
    }
    size_t q = 0;
    for (long k = 0; k < o->bn[2]; ++k) {
        for (long j = 0; j < o->bn[1]; ++j) {
            for (long i = 0; i < o->bn[0]; ++i, ++q) {
                const double p[3] = {g->origin[0] + ((double)(i0[0] + i) + 0.5) * g->cell[0],
                                     g->origin[1] + ((double)(i0[1] + j) + 0.5) * g->cell[1],
                                     g->origin[2] + ((double)(i0[2] + k) + 0.5) * g->cell[2]};
                if (!hem_shape_contains(sh, p)) {
                    continue;
                }
                if (o->bits) {
                    o->bits[q] = 1;
                }
                ++o->nvox;
                for (int a = 0; a < 3; ++a) {
                    o->vs[a] += p[a];
                }
                o->vss[0] += p[0] * p[0];
                o->vss[1] += p[1] * p[1];
                o->vss[2] += p[2] * p[2];
                o->vss[3] += p[1] * p[2];
                o->vss[4] += p[0] * p[2];
                o->vss[5] += p[0] * p[1];
            }
        }
    }
    return 0;
}

static int object_from(RbObject *o, const HemScene *sc, int si, const HemGridSpec *g, char *err,
                       size_t n) {
    const HemShape *sh = &sc->shapes[si];
    memset(o, 0, sizeof *o);
    snprintf(o->name, sizeof o->name, "%s", sh->name);
    hem_shape_bounds(sh, o->lo, o->hi);
    switch (sh->type) {
    case HEM_SHAPE_BOX:
        o->kind = RB_SHAPE_BOX;
        break;
    case HEM_SHAPE_SPHERE:
        o->kind = RB_SHAPE_SPHERE;
        memcpy(o->centre, sh->center, sizeof o->centre);
        o->radius = sh->radius;
        break;
    case HEM_SHAPE_CYLINDER:
        o->kind = RB_SHAPE_CYLINDER;
        memcpy(o->centre, sh->center, sizeof o->centre);
        o->radius = sh->radius;
        o->height = sh->height;
        o->axis = sh->axis;
        break;
    case HEM_SHAPE_MESH:
        o->kind = RB_SHAPE_VOXELS;
        break;
    default:
        return rerr(err, n, "rigid: object '%s' is a wire or a sheet, which has no volume",
                    sh->name);
    }
    const int m = sh->material;
    o->density = m >= 0 && m < sc->n_materials ? material_density(sc, sc->materials[m].name) : 0.0;
    if (voxelise(o, sh, g) != 0) {
        return rerr(err, n, "out of memory");
    }
    return 0;
}

static int scene_find(const HemScene *sc, const char *name) {
    for (int i = 0; sc && i < sc->n_shapes; ++i) {
        if (strcmp(sc->shapes[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static RbSetup *setup_new(const char *json, const HemGridSpec *g) {
    RbSetup *s = (RbSetup *)calloc(1, sizeof *s);
    if (s) {
        memcpy(s->magic, RB_MAGIC, 4);
        s->grid = *g;
        s->json = dup_str(json ? json : "{}");
        if (!s->json) {
            free(s);
            s = NULL;
        }
    }
    return s;
}

void *hem_rigid_prepare_config(const HemScene *sc, const HemPhysicsSpec *p, const HemGridSpec *g,
                               char *err, size_t n) {
    cJSON *c = cJSON_Parse(p->config ? p->config : "{}");
    if (!c) {
        rerr(err, n, "physics '%s': configuration is not valid JSON", p->name);
        return NULL;
    }
    RbSetup *s = setup_new(p->config, g);
    if (!s) {
        cJSON_Delete(c);
        rerr(err, n, "out of memory");
        return NULL;
    }
    if (sc && sc->world) {
        char want[HEM_FIELD_NAME_MAX];
        snprintf(want, sizeof want, "%s.force_density", p->name);
        for (int i = 0; i < sc->world->n_couplings; ++i) {
            s->coupled_force |= strcmp(sc->world->couplings[i].to, want) == 0;
        }
    }
    /* the objects the bodies are made of, in the order of the bodies */
    const cJSON *bodies = cJSON_GetObjectItemCaseSensitive(c, "bodies");
    const int nb = cJSON_IsArray(bodies) ? cJSON_GetArraySize(bodies) : 0;
    int rc = 0;
    if (nb > 0) {
        s->obj = (RbObject *)calloc((size_t)nb, sizeof *s->obj);
        rc = s->obj ? 0 : rerr(err, n, "out of memory");
    }
    for (int i = 0; rc == 0 && i < nb; ++i) {
        const cJSON *ent =
            cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(bodies, i), "entity");
        if (!cJSON_IsString(ent)) {
            continue; /* the option check reports it */
        }
        int dup = 0;
        for (int k = 0; k < s->nobj; ++k) {
            dup |= strcmp(s->obj[k].name, ent->valuestring) == 0;
        }
        const int si = scene_find(sc, ent->valuestring);
        if (dup || si < 0) {
            continue; /* rb_config_parse says why */
        }
        rc = object_from(&s->obj[s->nobj], sc, si, g, err, n);
        if (rc == 0) {
            ++s->nobj;
        }
    }
    cJSON_Delete(c);
    if (rc != 0) {
        rb_setup_free(s);
        return NULL;
    }
    return s;
}

/* ------------------------------------------------------------------ options */

void rb_config_free(RbConfig *cfg) {
    free(cfg->body);
    free(cfg->joint);
    memset(cfg, 0, sizeof *cfg);
}

static int find_obj(const RbSetup *s, const char *name) {
    for (int i = 0; i < s->nobj; ++i) {
        if (strcmp(s->obj[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int number_list(const cJSON *v, double *out, int want) {
    if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) != want) {
        return -1;
    }
    for (int k = 0; k < want; ++k) {
        const cJSON *x = cJSON_GetArrayItem(v, k);
        if (!cJSON_IsNumber(x) || !isfinite(x->valuedouble)) {
            return -1;
        }
        out[k] = x->valuedouble;
    }
    return 0;
}

static int parse_body(const RbSetup *s, const cJSON *it, int idx, RbBodyDef *d, char *err,
                      size_t n) {
    const HemOptionSet *bs = hem_option_set_find("rigid.body");
    memset(d, 0, sizeof *d);
    const char *ent = hem_option_string(bs, it, "entity");
    d->obj = ent ? find_obj(s, ent) : -1;
    if (d->obj < 0) {
        return rerr(err, n, "rigid: bodies[%d]: no object '%s' in the scene", idx, ent ? ent : "");
    }
    d->motion =
        (RbMotion)enum_index(hem_option_string(bs, it, "motion"), "dynamic|fixed|kinematic");
    d->mass_mode = (RbMassMode)enum_index(hem_option_string(bs, it, "mass_properties"),
                                          "auto|analytic|voxel|explicit");
    d->collide = (RbCollide)enum_index(hem_option_string(bs, it, "collision"),
                                       "auto|sphere|box|cylinder|none");
    d->density = hem_option_number(bs, it, "density");
    d->mass = hem_option_number(bs, it, "mass");
    d->have_com = cJSON_GetObjectItemCaseSensitive(it, "centre_of_mass") != NULL;
    get_vec3(it, "centre_of_mass", d->com);
    if (d->mass_mode == RB_MASS_EXPLICIT) {
        if (number_list(cJSON_GetObjectItemCaseSensitive(it, "inertia"), d->inertia, 6) != 0) {
            return rerr(err, n,
                        "rigid: bodies[%d] ('%s'): explicit mass properties need inertia as six "
                        "numbers Ixx, Iyy, Izz, Iyz, Ixz, Ixy",
                        idx, ent);
        }
    }
    d->have_position = cJSON_GetObjectItemCaseSensitive(it, "position") != NULL;
    get_vec3(it, "position", d->position);
    const cJSON *q = cJSON_GetObjectItemCaseSensitive(it, "orientation");
    d->orientation[0] = 1.0;
    if (q && number_list(q, d->orientation, 4) != 0) {
        return rerr(err, n,
                    "rigid: bodies[%d] ('%s'): orientation is a quaternion of four numbers w, x, "
                    "y, z",
                    idx, ent);
    }
    const double qn =
        sqrt(d->orientation[0] * d->orientation[0] + d->orientation[1] * d->orientation[1] +
             d->orientation[2] * d->orientation[2] + d->orientation[3] * d->orientation[3]);
    if (!(qn > 1e-12)) {
        return rerr(err, n, "rigid: bodies[%d] ('%s'): the orientation quaternion is zero", idx,
                    ent);
    }
    rb_quat_normalise(d->orientation);
    get_vec3(it, "velocity", d->velocity);
    get_vec3(it, "angular_velocity", d->omega);
    d->restitution = hem_option_number(bs, it, "restitution");
    d->friction = hem_option_number(bs, it, "friction");
    d->lin_damp = hem_option_number(bs, it, "linear_damping");
    d->ang_damp = hem_option_number(bs, it, "angular_damping");
    return 0;
}

static int body_of(const RbConfig *cfg, int obj) {
    for (int i = 0; i < cfg->nbody; ++i) {
        if (cfg->body[i].obj == obj) {
            return i;
        }
    }
    return -1;
}

static int parse_joint(const RbSetup *s, const RbConfig *cfg, const cJSON *it, int idx,
                       RbJointDef *d, char *err, size_t n) {
    const HemOptionSet *js = hem_option_set_find("rigid.joint");
    memset(d, 0, sizeof *d);
    const char *nm = hem_option_string(js, it, "name");
    snprintf(d->name, sizeof d->name, "%s", nm ? nm : "");
    d->kind = (RbJointKind)enum_index(hem_option_string(js, it, "kind"), "ball|hinge");
    const char *a = hem_option_string(js, it, "body");
    const char *b = hem_option_string(js, it, "other");
    const int oa = a ? find_obj(s, a) : -1;
    d->a = oa >= 0 ? body_of(cfg, oa) : -1;
    if (d->a < 0) {
        return rerr(err, n, "rigid: joints[%d]: '%s' is not one of the module's bodies", idx,
                    a ? a : "");
    }
    d->b = -1;
    if (b && b[0]) {
        const int ob = find_obj(s, b);
        d->b = ob >= 0 ? body_of(cfg, ob) : -1;
        if (d->b < 0) {
            return rerr(err, n, "rigid: joints[%d]: '%s' is not one of the module's bodies", idx,
                        b);
        }
        if (d->b == d->a) {
            return rerr(err, n, "rigid: joints[%d]: a body cannot be joined to itself", idx);
        }
    }
    get_vec3(it, "anchor", d->anchor);
    get_vec3(it, "axis", d->axis);
    const double an = norm3(d->axis);
    if (an > 0.0) {
        for (int k = 0; k < 3; ++k) {
            d->axis[k] /= an;
        }
    } else {
        d->axis[0] = d->axis[1] = 0.0;
        d->axis[2] = 1.0;
    }
    return 0;
}

int rb_config_parse(const RbSetup *s, RbConfig *cfg, char *err, size_t n) {
    memset(cfg, 0, sizeof *cfg);
    cJSON *c = cJSON_Parse(s->json ? s->json : "{}");
    if (!c) {
        return rerr(err, n, "configuration is not valid JSON");
    }
    const HemOptionSet *set = hem_option_set_find("module.rigid");
    int rc = set && hem_option_check(set, c, set->id, err, n) == 0 ? 0 : -1;
    if (rc == 0) {
        cfg->gravity = (RbGravity)enum_index(hem_option_string(set, c, "gravity"),
                                             "none|environment|standard");
        cfg->dt = hem_option_number(set, c, "time_step");
        cfg->ground = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(c, "ground"));
        cfg->ground_height = hem_option_number(set, c, "ground_height");
        get_vec3(c, "ground_normal", cfg->ground_normal);
        const double gn = norm3(cfg->ground_normal);
        if (gn > 0.0) {
            for (int k = 0; k < 3; ++k) {
                cfg->ground_normal[k] /= gn;
            }
        } else {
            cfg->ground_normal[0] = cfg->ground_normal[1] = 0.0;
            cfg->ground_normal[2] = 1.0;
        }
        cfg->ground_e = hem_option_number(set, c, "ground_restitution");
        cfg->ground_mu = hem_option_number(set, c, "ground_friction");
        const cJSON *ct = cJSON_GetObjectItemCaseSensitive(c, "contacts");
        cfg->contacts = ct ? cJSON_IsTrue(ct) : 1;
        cfg->iterations = (int)hem_option_number(set, c, "iterations");
        cfg->rest_velocity = hem_option_number(set, c, "rest_velocity");
        cfg->slop = hem_option_number(set, c, "slop");
        cfg->correction = hem_option_number(set, c, "correction");
        cfg->joint_tol = hem_option_number(set, c, "joint_tolerance");
        cfg->joint_iter = (int)hem_option_number(set, c, "joint_iterations");
        cfg->record_interval = hem_option_number(set, c, "record_interval");
        cfg->max_samples = (long)hem_option_number(set, c, "max_samples");
    }
    const cJSON *bodies = cJSON_GetObjectItemCaseSensitive(c, "bodies");
    const int nb = cJSON_IsArray(bodies) ? cJSON_GetArraySize(bodies) : 0;
    if (rc == 0 && nb > RB_MAX_BODY) {
        rc = rerr(err, n, "rigid: at most %d bodies", RB_MAX_BODY);
    }
    if (rc == 0 && nb > 0) {
        cfg->body = (RbBodyDef *)calloc((size_t)nb, sizeof *cfg->body);
        rc = cfg->body ? 0 : rerr(err, n, "out of memory");
    }
    for (int i = 0; rc == 0 && i < nb; ++i) {
        rc = parse_body(s, cJSON_GetArrayItem(bodies, i), i, &cfg->body[i], err, n);
        for (int k = 0; rc == 0 && k < i; ++k) {
            if (cfg->body[k].obj == cfg->body[i].obj) {
                rc = rerr(err, n, "rigid: bodies[%d] and bodies[%d] are both object '%s'", k, i,
                          s->obj[cfg->body[i].obj].name);
            }
        }
        if (rc == 0) {
            ++cfg->nbody;
        }
    }
    const cJSON *joints = cJSON_GetObjectItemCaseSensitive(c, "joints");
    const int nj = cJSON_IsArray(joints) ? cJSON_GetArraySize(joints) : 0;
    if (rc == 0 && nj > 0) {
        cfg->joint = (RbJointDef *)calloc((size_t)nj, sizeof *cfg->joint);
        rc = cfg->joint ? 0 : rerr(err, n, "out of memory");
    }
    for (int i = 0; rc == 0 && i < nj; ++i) {
        rc = parse_joint(s, cfg, cJSON_GetArrayItem(joints, i), i, &cfg->joint[i], err, n);
        if (rc == 0) {
            ++cfg->njoint;
        }
    }
    cJSON_Delete(c);
    if (rc != 0) {
        rb_config_free(cfg);
    }
    return rc;
}

/* ------------------------------------------------------------------ mass properties */

int rb_mass_properties(const RbSetup *s, const RbBodyDef *d, double *mass, double com[3],
                       double I[6], char *err, size_t n) {
    const RbObject *o = &s->obj[d->obj];
    const double rho = d->density > 0.0 ? d->density : o->density;
    RbMassMode mode = d->mass_mode;
    if (mode == RB_MASS_AUTO) {
        mode = o->kind == RB_SHAPE_VOXELS ? RB_MASS_VOXEL : RB_MASS_ANALYTIC;
    }
    if (mode == RB_MASS_ANALYTIC && o->kind == RB_SHAPE_VOXELS) {
        return rerr(err, n, "rigid: '%s' is a mesh: its mass properties are voxel or explicit",
                    o->name);
    }
    if (mode == RB_MASS_EXPLICIT) {
        *mass = d->mass;
        if (d->have_com) {
            memcpy(com, d->com, 3 * sizeof(double));
        } else {
            for (int a = 0; a < 3; ++a) {
                com[a] = o->kind == RB_SHAPE_SPHERE ? o->centre[a] : 0.5 * (o->lo[a] + o->hi[a]);
            }
        }
        memcpy(I, d->inertia, 6 * sizeof(double));
        return 0;
    }
    if (!(rho > 0.0)) {
        return rerr(err, n,
                    "rigid: '%s' has no density: give its material a density, or the body a "
                    "density or explicit mass properties",
                    o->name);
    }
    memset(I, 0, 6 * sizeof(double));
    if (mode == RB_MASS_VOXEL) {
        const HemGridSpec *g = &s->grid;
        const double vol = g->cell[0] * g->cell[1] * g->cell[2];
        if (o->nvox == 0) {
            return rerr(err, n,
                        "rigid: '%s' covers no cell of the module's region, so its voxel mass is "
                        "zero (move the region over it, or refine its cells)",
                        o->name);
        }
        const double cnt = (double)o->nvox;
        *mass = rho * vol * cnt;
        for (int a = 0; a < 3; ++a) {
            com[a] = o->vs[a] / cnt;
        }
        /* central second moments of the cell centres, plus each cell's own inertia */
        const double sxx = o->vss[0] - cnt * com[0] * com[0];
        const double syy = o->vss[1] - cnt * com[1] * com[1];
        const double szz = o->vss[2] - cnt * com[2] * com[2];
        const double syz = o->vss[3] - cnt * com[1] * com[2];
        const double sxz = o->vss[4] - cnt * com[0] * com[2];
        const double sxy = o->vss[5] - cnt * com[0] * com[1];
        const double mc = rho * vol;
        const double h2[3] = {g->cell[0] * g->cell[0], g->cell[1] * g->cell[1],
                              g->cell[2] * g->cell[2]};
        I[0] = mc * (syy + szz) + *mass * (h2[1] + h2[2]) / 12.0;
        I[1] = mc * (sxx + szz) + *mass * (h2[0] + h2[2]) / 12.0;
        I[2] = mc * (sxx + syy) + *mass * (h2[0] + h2[1]) / 12.0;
        I[3] = -mc * syz;
        I[4] = -mc * sxz;
        I[5] = -mc * sxy;
        return 0;
    }
    switch (o->kind) {
    case RB_SHAPE_BOX: {
        const double a = o->hi[0] - o->lo[0], b = o->hi[1] - o->lo[1], c = o->hi[2] - o->lo[2];
        *mass = rho * a * b * c;
        for (int k = 0; k < 3; ++k) {
            com[k] = 0.5 * (o->lo[k] + o->hi[k]);
        }
        I[0] = *mass * (b * b + c * c) / 12.0;
        I[1] = *mass * (a * a + c * c) / 12.0;
        I[2] = *mass * (a * a + b * b) / 12.0;
        break;
    }
    case RB_SHAPE_SPHERE: {
        const double r = o->radius;
        *mass = rho * 4.0 / 3.0 * k_pi * r * r * r;
        memcpy(com, o->centre, 3 * sizeof(double));
        I[0] = I[1] = I[2] = 0.4 * *mass * r * r;
        break;
    }
    case RB_SHAPE_CYLINDER: {
        const double r = o->radius, h = o->height;
        *mass = rho * k_pi * r * r * h;
        memcpy(com, o->centre, 3 * sizeof(double));
        com[o->axis] += 0.5 * h;
        const double ip = *mass * (3.0 * r * r + h * h) / 12.0;
        I[0] = I[1] = I[2] = ip;
        I[o->axis] = 0.5 * *mass * r * r;
        break;
    }
    default:
        break;
    }
    return 0;
}

/* ------------------------------------------------------------------ bodies ready to move */

void rb_world_free(RbWorld *rw) {
    free(rw->body);
    free(rw->joint);
    free(rw->con);
    free(rw->pair_rest);
    free(rw->scratch);
    free(rw->g0);
    free(rw->g1);
    memset(rw, 0, sizeof *rw);
}

/* Collision shape in object coordinates (origin at the com). */
static void collision_shape(const RbObject *o, RbCollide want, const double com[3], RbBody *b) {
    RbCollide c = want;
    if (c == RB_COLLIDE_AUTO) {
        c = o->kind == RB_SHAPE_SPHERE
                ? RB_COLLIDE_SPHERE
                : (o->kind == RB_SHAPE_CYLINDER ? RB_COLLIDE_CYLINDER : RB_COLLIDE_BOX);
    }
    b->shape = c;
    double mid[3], half[3];
    for (int a = 0; a < 3; ++a) {
        mid[a] = 0.5 * (o->lo[a] + o->hi[a]);
        half[a] = 0.5 * (o->hi[a] - o->lo[a]);
    }
    b->caxis = 2;
    switch (c) {
    case RB_COLLIDE_SPHERE:
        b->half[0] = o->kind == RB_SHAPE_SPHERE ? o->radius : fmax(half[0], fmax(half[1], half[2]));
        b->half[1] = b->half[2] = b->half[0];
        break;
    case RB_COLLIDE_CYLINDER:
        if (o->kind == RB_SHAPE_CYLINDER) {
            b->caxis = o->axis;
            b->half[0] = o->radius;
            b->half[1] = 0.5 * o->height;
        } else {
            b->half[0] = fmax(half[0], half[1]);
            b->half[1] = half[2];
        }
        b->half[2] = 0.0;
        break;
    default:
        memcpy(b->half, half, sizeof half);
        break;
    }
    for (int a = 0; a < 3; ++a) {
        b->off[a] = mid[a] - com[a];
    }
    const double on = norm3(b->off);
    if (c == RB_COLLIDE_SPHERE) {
        b->bound = on + b->half[0];
    } else if (c == RB_COLLIDE_CYLINDER) {
        b->bound = on + sqrt(b->half[0] * b->half[0] + b->half[1] * b->half[1]);
    } else if (c == RB_COLLIDE_BOX) {
        b->bound = on + norm3(b->half);
    } else {
        b->bound = 0.0;
    }
}

static double shape_size(const RbBody *b) {
    switch (b->shape) {
    case RB_COLLIDE_SPHERE:
        return 2.0 * b->half[0];
    case RB_COLLIDE_CYLINDER:
        return 2.0 * fmin(b->half[0], b->half[1]);
    case RB_COLLIDE_BOX:
        return 2.0 * fmin(b->half[0], fmin(b->half[1], b->half[2]));
    default:
        return 0.0;
    }
}

int rb_world_init(RbWorld *rw, const RbSetup *s, RbConfig *cfg, char *err, size_t n) {
    memset(rw, 0, sizeof *rw);
    rw->cfg = cfg;
    rw->nbody = cfg->nbody;
    rw->njoint = cfg->njoint;
    rw->body = (RbBody *)calloc(cfg->nbody ? (size_t)cfg->nbody : 1, sizeof *rw->body);
    rw->joint = (RbJoint *)calloc(cfg->njoint ? (size_t)cfg->njoint : 1, sizeof *rw->joint);
    rw->pair_rest = (unsigned char *)calloc((size_t)cfg->nbody * (size_t)(cfg->nbody + 1) + 1, 1);
    if (!rw->body || !rw->joint || !rw->pair_rest) {
        rb_world_free(rw);
        return rerr(err, n, "out of memory");
    }
    double smallest = 0.0;
    for (int i = 0; i < cfg->nbody; ++i) {
        const RbBodyDef *d = &cfg->body[i];
        RbBody *b = &rw->body[i];
        double mass = 0.0, com[3], I6[6];
        if (rb_mass_properties(s, d, &mass, com, I6, err, n) != 0) {
            rb_world_free(rw);
            return -1;
        }
        const double It[9] = {I6[0], I6[5], I6[4], I6[5], I6[1], I6[3], I6[4], I6[3], I6[2]};
        double ev[3], V[9];
        rb_eigen3(It, ev, V);
        const double tr = ev[0] + ev[1] + ev[2];
        if (!(mass > 0.0) || !(ev[0] > 1e-12 * tr) || ev[0] + ev[1] < ev[2] * (1.0 - 1e-9)) {
            rb_world_free(rw);
            return rerr(err, n,
                        "rigid: '%s': mass %g kg and principal moments %g, %g, %g kg m^2 are not "
                        "those of a body (the mass and moments must be positive and each moment "
                        "at most the sum of the other two)",
                        s->obj[d->obj].name, mass, ev[0], ev[1], ev[2]);
        }
        b->obj = d->obj;
        b->motion = d->motion;
        b->m = mass;
        b->im = d->motion == RB_DYNAMIC ? 1.0 / mass : 0.0;
        for (int a = 0; a < 3; ++a) {
            b->I[a] = ev[a];
            b->iI[a] = d->motion == RB_DYNAMIC ? 1.0 / ev[a] : 0.0;
        }
        rb_quat_from_matrix(V, b->qP);
        rb_quat_mul(d->orientation, b->qP, b->q);
        rb_quat_normalise(b->q);
        collision_shape(&s->obj[d->obj], d->collide, com, b);
        memcpy(b->c0, com, sizeof b->c0);
        for (int a = 0; a < 3; ++a) {
            b->x[a] = d->have_position ? d->position[a] : com[a];
            b->x0[a] = b->x[a];
        }
        b->e = d->restitution;
        b->mu = d->friction;
        b->lin_damp = d->lin_damp;
        b->ang_damp = d->ang_damp;
        if (d->motion == RB_KINEMATIC) {
            memcpy(b->kv, d->velocity, sizeof b->kv);
            memcpy(b->kw, d->omega, sizeof b->kw);
            memcpy(b->v, d->velocity, sizeof b->v);
        } else if (d->motion == RB_DYNAMIC) {
            memcpy(b->v, d->velocity, sizeof b->v);
            /* L = R diag(I) R^T omega */
            double wp[3];
            rb_quat_rotate_inv(b->q, d->omega, wp);
            for (int a = 0; a < 3; ++a) {
                wp[a] *= b->I[a];
            }
            rb_quat_rotate(b->q, wp, b->L);
        }
        const double sz = shape_size(b);
        if (b->shape != RB_COLLIDE_NONE && sz > 0.0 && (smallest == 0.0 || sz < smallest)) {
            smallest = sz;
        }
    }
    rw->slop = cfg->slop > 0.0 ? cfg->slop : (smallest > 0.0 ? 1e-3 * smallest : 1e-6);
    rw->rest_v = cfg->rest_velocity > 0.0
                     ? cfg->rest_velocity
                     : (cfg->gravity != RB_GRAVITY_NONE ? 2.0 * G_STD * cfg->dt : 0.0);
    if (cfg->gravity == RB_GRAVITY_STANDARD) {
        rw->g_std[2] = -G_STD;
    }
    for (int j = 0; j < cfg->njoint; ++j) {
        const RbJointDef *d = &cfg->joint[j];
        RbJoint *J = &rw->joint[j];
        J->kind = d->kind;
        J->a = d->a;
        J->b = d->b;
        const RbBody *A = &rw->body[d->a];
        double r[3];
        for (int k = 0; k < 3; ++k) {
            r[k] = d->anchor[k] - A->x[k];
        }
        rb_quat_rotate_inv(A->q, r, J->ra);
        rb_quat_rotate_inv(A->q, d->axis, J->na);
        if (d->b >= 0) {
            const RbBody *B = &rw->body[d->b];
            for (int k = 0; k < 3; ++k) {
                r[k] = d->anchor[k] - B->x[k];
            }
            rb_quat_rotate_inv(B->q, r, J->rb);
            rb_quat_rotate_inv(B->q, d->axis, J->nb);
        } else {
            memcpy(J->rb, d->anchor, sizeof J->rb);
            memcpy(J->nb, d->axis, sizeof J->nb);
        }
        if (A->motion != RB_DYNAMIC && (d->b < 0 || rw->body[d->b].motion != RB_DYNAMIC)) {
            rb_world_free(rw);
            return rerr(err, n, "rigid: joints[%d] joins two bodies that cannot move", j);
        }
    }
    return 0;
}
