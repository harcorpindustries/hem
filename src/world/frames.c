/*
 * Reference frames, floating local origins, unit scales and the environment of a world
 * (hem/world.h). All positions are double precision; frames are applied from a child up to the
 * root and back down.
 */
#include "hem/world.h"

#include "world/transfer.h"
#include "world/world_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const double k_deg = 3.14159265358979323846 / 180.0;
static const double k_mu0_4pi = 1e-7; /* mu0 / 4 pi, T m / A */

/* ------------------------------------------------------------------ rotations */

typedef struct Mat3 {
    double m[3][3];
} Mat3;

static Mat3 mat_quat(const double q[4]) {
    double w = q[0], x = q[1], y = q[2], z = q[3];
    const double n = sqrt(w * w + x * x + y * y + z * z);
    if (n > 0.0) {
        w /= n;
        x /= n;
        y /= n;
        z /= n;
    } else {
        w = 1.0;
    }
    Mat3 r = {{{1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)},
               {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)},
               {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)}}};
    return r;
}

static Mat3 mat_axis(const double axis[3], double angle) {
    const double n = sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    double q[4] = {1, 0, 0, 0};
    if (n > 0.0) {
        const double s = sin(0.5 * angle) / n;
        q[0] = cos(0.5 * angle);
        q[1] = axis[0] * s;
        q[2] = axis[1] * s;
        q[3] = axis[2] * s;
    }
    return mat_quat(q);
}

static Mat3 mat_mul(const Mat3 *a, const Mat3 *b) {
    Mat3 r;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            r.m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] + a->m[i][2] * b->m[2][j];
        }
    }
    return r;
}

static void apply(const Mat3 *a, const double v[3], double out[3]) {
    double r[3];
    for (int i = 0; i < 3; ++i) {
        r[i] = a->m[i][0] * v[0] + a->m[i][1] * v[1] + a->m[i][2] * v[2];
    }
    memcpy(out, r, sizeof r);
}

static void apply_t(const Mat3 *a, const double v[3], double out[3]) {
    double r[3];
    for (int i = 0; i < 3; ++i) {
        r[i] = a->m[0][i] * v[0] + a->m[1][i] * v[1] + a->m[2][i] * v[2];
    }
    memcpy(out, r, sizeof r);
}

/* Geodetic (lat, lon in degrees, height in m) to the body-fixed frame of an ellipsoid. */
static void geodetic(double lat, double lon, double h, double a, double f, double out[3]) {
    const double phi = lat * k_deg, lam = lon * k_deg;
    const double e2 = f * (2.0 - f);
    const double sp = sin(phi), cp = cos(phi);
    const double N = a / sqrt(1.0 - e2 * sp * sp);
    out[0] = (N + h) * cp * cos(lam);
    out[1] = (N + h) * cp * sin(lam);
    out[2] = (N * (1.0 - e2) + h) * sp;
}

/* Frame i in its parent at time t: p_parent = O + R p. */
static void frame_pose(const HemFrameDef *f, double t, double O[3], Mat3 *R) {
    const double dt = t - f->epoch;
    *R = mat_quat(f->rotation);
    memcpy(O, f->origin, 3 * sizeof(double));
    if (f->kind == HEM_FRAME_ROTATING) {
        const Mat3 spin = mat_axis(f->axis, f->rate * dt);
        *R = mat_mul(R, &spin);
    } else if (f->kind == HEM_FRAME_MOVING) {
        for (int a = 0; a < 3; ++a) {
            O[a] += f->velocity[a] * dt;
        }
    } else if (f->kind == HEM_FRAME_ENU) {
        geodetic(f->lat, f->lon, f->height, f->equatorial_radius, f->flattening, O);
        const double phi = f->lat * k_deg, lam = f->lon * k_deg;
        const double sp = sin(phi), cp = cos(phi), sl = sin(lam), cl = cos(lam);
        /* columns: east, north, up */
        Mat3 m = {{{-sl, -sp * cl, cp * cl}, {cl, -sp * sl, cp * sl}, {0.0, cp, sp}}};
        *R = m;
    }
}

static int frame_ok(const HemWorld *w, int f) {
    return w && f >= 0 && f < w->nframes;
}

/* p in frame f -> root (vector: rotation only) */
static void to_root(const HemWorld *w, int f, double t, const double p[3], double out[3],
                    int vector) {
    double v[3] = {p[0], p[1], p[2]};
    for (int i = f; i > 0; i = w->frame[i].parent) {
        double O[3];
        Mat3 R;
        frame_pose(&w->frame[i], t, O, &R);
        apply(&R, v, v);
        if (!vector) {
            for (int a = 0; a < 3; ++a) {
                v[a] += O[a];
            }
        }
    }
    memcpy(out, v, sizeof v);
}

/* root -> frame f */
static void from_root(const HemWorld *w, int f, double t, const double p[3], double out[3],
                      int vector) {
    int chain[HEM_WORLD_MAX_FRAMES];
    int n = 0;
    for (int i = f; i > 0 && n < HEM_WORLD_MAX_FRAMES; i = w->frame[i].parent) {
        chain[n++] = i;
    }
    double v[3] = {p[0], p[1], p[2]};
    for (int k = n - 1; k >= 0; --k) {
        double O[3];
        Mat3 R;
        frame_pose(&w->frame[chain[k]], t, O, &R);
        if (!vector) {
            for (int a = 0; a < 3; ++a) {
                v[a] -= O[a];
            }
        }
        apply_t(&R, v, v);
    }
    memcpy(out, v, sizeof v);
}

/* ------------------------------------------------------------------ frames API */

int hem_world_add_frame(HemWorld *w, const HemFrameDef *def) {
    if (!w || !def) {
        return -1;
    }
    if (w->ready) {
        return hem_world_fail(w, "frames must be added before setup");
    }
    if (w->nframes >= HEM_WORLD_MAX_FRAMES) {
        return hem_world_fail(w, "too many frames (at most %d)", HEM_WORLD_MAX_FRAMES);
    }
    if (!def->name[0] || hem_world_find_frame(w, def->name) >= 0) {
        return hem_world_fail(w, "frame '%s': needs a new name", def->name);
    }
    if (!frame_ok(w, def->parent)) {
        return hem_world_fail(w, "frame '%s': no parent frame %d", def->name, def->parent);
    }
    if ((int)def->kind < HEM_FRAME_FIXED || (int)def->kind > HEM_FRAME_ENU) {
        return hem_world_fail(w, "frame '%s': bad kind", def->name);
    }
    const double *nums[] = {def->origin, def->rotation, def->axis, def->velocity};
    const int lens[] = {3, 4, 3, 3};
    for (int k = 0; k < 4; ++k) {
        for (int a = 0; a < lens[k]; ++a) {
            if (!isfinite(nums[k][a])) {
                return hem_world_fail(w, "frame '%s': values must be finite", def->name);
            }
        }
    }
    if (!isfinite(def->rate) || !isfinite(def->epoch) || !isfinite(def->lat) ||
        !isfinite(def->lon) || !isfinite(def->height)) {
        return hem_world_fail(w, "frame '%s': values must be finite", def->name);
    }
    if (def->kind == HEM_FRAME_ENU &&
        (!(def->equatorial_radius > 0.0) || !(def->flattening >= 0.0 && def->flattening < 1.0) ||
         fabs(def->lat) > 90.0)) {
        return hem_world_fail(w,
                              "frame '%s': ENU needs latitude -90..90, a radius > 0 and a "
                              "flattening 0..1",
                              def->name);
    }
    w->frame[w->nframes] = *def;
    return w->nframes++;
}

int hem_world_frame_count(const HemWorld *w) {
    return w ? w->nframes : 0;
}

int hem_world_find_frame(const HemWorld *w, const char *name) {
    for (int i = 0; w && name && i < w->nframes; ++i) {
        if (strcmp(w->frame[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

int hem_world_frame_info(const HemWorld *w, int frame, HemFrameDef *out) {
    if (!frame_ok(w, frame) || !out) {
        return -1;
    }
    *out = w->frame[frame];
    return 0;
}

int hem_world_set_region_frame(HemWorld *w, int region, int frame) {
    if (!w || region < 0 || region >= w->nregions || !frame_ok(w, frame)) {
        return w ? hem_world_fail(w, "no region %d or frame %d", region, frame) : -1;
    }
    w->region[region].frame = frame;
    return 0;
}

int hem_world_frame_point(const HemWorld *w, int from, int to, double t, const double p[3],
                          double out[3]) {
    if (!frame_ok(w, from) || !frame_ok(w, to)) {
        return -1;
    }
    double r[3];
    to_root(w, from, t, p, r, 0);
    from_root(w, to, t, r, out, 0);
    return 0;
}

int hem_world_frame_vector(const HemWorld *w, int from, int to, double t, const double v[3],
                           double out[3]) {
    if (!frame_ok(w, from) || !frame_ok(w, to)) {
        return -1;
    }
    double r[3];
    to_root(w, from, t, v, r, 1);
    from_root(w, to, t, r, out, 1);
    return 0;
}

void hem_world_to_local(const HemWorld *w, int region, const double p[3], float out[3]) {
    const HemGridSpec *g = hem_world_region_grid(w, region);
    for (int a = 0; a < 3; ++a) {
        out[a] = (float)(g ? p[a] - g->origin[a] : p[a]);
    }
}

void hem_world_from_local(const HemWorld *w, int region, const float q[3], double out[3]) {
    const HemGridSpec *g = hem_world_region_grid(w, region);
    for (int a = 0; a < 3; ++a) {
        out[a] = (g ? g->origin[a] : 0.0) + (double)q[a];
    }
}

/* ------------------------------------------------------------------ unit scales */

int hem_world_set_unit_scales(HemWorld *w, int module, double length, double time, double energy) {
    if (!w || module < 0 || module >= w->nmodules) {
        return w ? hem_world_fail(w, "no module %d", module) : -1;
    }
    if (w->ready) {
        return hem_world_fail(w, "unit scales are set before setup");
    }
    if (!(length > 0.0) || !(time > 0.0) || !(energy > 0.0) || !isfinite(length) ||
        !isfinite(time) || !isfinite(energy)) {
        return hem_world_fail(w, "module '%s': unit scales must be positive",
                              w->module[module].name);
    }
    w->module[module].scale[0] = length;
    w->module[module].scale[1] = time;
    w->module[module].scale[2] = energy;
    return 0;
}

int hem_world_get_unit_scales(const HemWorld *w, int module, double out[3]) {
    if (!w || module < 0 || module >= w->nmodules) {
        return -1;
    }
    memcpy(out, w->module[module].scale, 3 * sizeof(double));
    return 0;
}

double hem_world_field_factor(const HemWorld *w, int field) {
    const Field *f = &w->field[field];
    const double *s = w->module[f->info.module].scale;
    const double L = s[0], T = s[1], E = s[2];
    if (L == 1.0 && T == 1.0 && E == 1.0) {
        return 1.0;
    }
    const double M = E * T * T / (L * L);
    return pow(M, f->dims[0]) * pow(L, f->dims[1]) * pow(T, f->dims[2]);
}

double hem_world_field_si_factor(const HemWorld *w, int field) {
    if (!w || field < 0 || field >= w->nfields) {
        return 0.0;
    }
    return hem_world_field_factor(w, field);
}

/* ------------------------------------------------------------------ environment */

int hem_world_set_environment(HemWorld *w, const HemEnvironment *env) {
    if (!w || !env) {
        return -1;
    }
    if (!frame_ok(w, env->frame)) {
        return hem_world_fail(w, "environment: no frame %d", env->frame);
    }
    if (env->n_species < 0 || env->n_species > HEM_ENV_MAX_SPECIES) {
        return hem_world_fail(w, "environment: at most %d species", HEM_ENV_MAX_SPECIES);
    }
    w->env = *env;
    w->has_env = 1;
    return 0;
}

const HemEnvironment *hem_world_environment(const HemWorld *w) {
    return w && w->has_env ? &w->env : NULL;
}

static const struct {
    const char *name, *unit;
    int comps;
} k_env[] = {
    {"gravity", "m/s^2", 3}, {"magnetic_field", "T", 3}, {"pressure", "Pa", 1},
    {"temperature", "K", 1}, {"density", "kg/m^3", 1},   {"irradiance", "W/m^2", 1},
};

const char *hem_environment_unit(const char *quantity, int *components) {
    for (size_t i = 0; quantity && i < sizeof k_env / sizeof k_env[0]; ++i) {
        if (strcmp(k_env[i].name, quantity) == 0) {
            if (components) {
                *components = k_env[i].comps;
            }
            return k_env[i].unit;
        }
    }
    return NULL;
}

int hem_world_environment_at(const HemWorld *w, const char *quantity, int frame, double t,
                             const double p[3], double out[3]) {
    int comps = 0;
    if (!w || !hem_environment_unit(quantity, &comps) || !frame_ok(w, frame)) {
        return -1;
    }
    const HemEnvironment *e = &w->env;
    out[0] = out[1] = out[2] = 0.0;
    if (!w->has_env) {
        return comps;
    }
    if (comps == 1) {
        out[0] = strcmp(quantity, "pressure") == 0      ? e->pressure
                 : strcmp(quantity, "temperature") == 0 ? e->temperature
                 : strcmp(quantity, "density") == 0     ? e->density
                                                        : e->irradiance;
        return 1;
    }
    double q[3], v[3] = {0, 0, 0};
    hem_world_frame_point(w, frame, e->frame, t, p, q);
    if (strcmp(quantity, "gravity") == 0) {
        if (e->gravity_model == HEM_GRAVITY_UNIFORM) {
            memcpy(v, e->gravity, sizeof v);
        } else if (e->gravity_model == HEM_GRAVITY_POINT_MASS) {
            double d[3];
            for (int a = 0; a < 3; ++a) {
                d[a] = q[a] - e->gravity_center[a];
            }
            const double r2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], r = sqrt(r2);
            const double R = e->body_radius;
            if (r > 0.0 && R > 0.0 && r < R) {
                for (int a = 0; a < 3; ++a) { /* uniform body: linear inside */
                    v[a] = -e->mu * d[a] / (R * R * R);
                }
            } else if (r > 0.0) {
                const double r3 = r2 * r;
                for (int a = 0; a < 3; ++a) {
                    v[a] = -e->mu * d[a] / r3;
                }
                if (e->j2 != 0.0 && R > 0.0) {
                    const double z2 = d[2] * d[2] / r2;
                    const double k = 1.5 * e->j2 * e->mu * R * R / (r3 * r2);
                    v[0] += k * d[0] * (5.0 * z2 - 1.0);
                    v[1] += k * d[1] * (5.0 * z2 - 1.0);
                    v[2] += k * d[2] * (5.0 * z2 - 3.0);
                }
            }
        }
    } else { /* magnetic_field */
        if (e->magnetic_model == HEM_MAGNETIC_UNIFORM) {
            memcpy(v, e->magnetic, sizeof v);
        } else if (e->magnetic_model == HEM_MAGNETIC_DIPOLE) {
            double d[3];
            for (int a = 0; a < 3; ++a) {
                d[a] = q[a] - e->dipole_center[a];
            }
            const double r = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (r > 0.0) {
                const double *m = e->dipole_moment;
                const double mr = (m[0] * d[0] + m[1] * d[1] + m[2] * d[2]) / r;
                for (int a = 0; a < 3; ++a) {
                    v[a] = k_mu0_4pi * (3.0 * mr * d[a] / r - m[a]) / (r * r * r);
                }
            }
        }
    }
    hem_world_frame_vector(w, e->frame, frame, t, v, out);
    return 3;
}

int hem_world_fill_environment(HemWorld *w, int field, const char *quantity) {
    Field *f = &w->field[field];
    const Region *rg = &w->region[f->info.region];
    const double scale = hem_world_field_factor(w, field);
    size_t off = 0;
    for (int c = 0; c < f->info.components; ++c) {
        const int cs = f->info.location >= HEM_LOC_EDGE ? c : 0;
        const HemSamples s = hem_samples(&rg->g, f->info.location, cs);
        size_t q = 0;
        for (size_t k = 0; k < s.count[2]; ++k) {
            for (size_t j = 0; j < s.count[1]; ++j) {
                for (size_t i = 0; i < s.count[0]; ++i, ++q) {
                    const double p[3] = {s.origin[0] + ((double)i + s.off[0]) * s.cell[0],
                                         s.origin[1] + ((double)j + s.off[1]) * s.cell[1],
                                         s.origin[2] + ((double)k + s.off[2]) * s.cell[2]};
                    double v[3];
                    if (hem_world_environment_at(w, quantity, rg->frame, w->t, p, v) < 0) {
                        return hem_world_fail(w, "environment: no quantity '%s'", quantity);
                    }
                    f->data[off + q] = (float)(v[f->info.components == 3 ? c : 0] / scale);
                }
            }
        }
        off += hem_samples_total(&s);
    }
    return 0;
}
