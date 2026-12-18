/*
 * The rigid-body module of the world engine: fields (which body covers each cell, the bodies'
 * velocity there), gravity from the environment, the coupled force density integrated into
 * forces and torques, per-body series, checkpoints and the energy budget around the stepper in
 * rigid_dyn.c.
 *
 * The module keeps its own fixed step and takes as many as fit in each window of the world; a
 * step that would cross the window's end waits for the next window, so its time lags the
 * world's by less than one step. Bodies are few, so everything runs on the CPU in double
 * precision.
 */
#include "rigid/rigid.h"

#include "hem/hem.h"
#include "world/world_internal.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOB_VERSION 1.0
#define BLOB_HEAD    16
#define BODY_DOUBLES 20

typedef struct Series {
    double *x; /* RB_SAMPLE per sample */
    size_t count, cap;
} Series;

typedef struct Rb {
    RbSetup *setup; /* owned */
    RbConfig cfg;
    int have_cfg;
    RbWorld rw;
    int have_world;
    long steps;
    long every; /* record every this many steps */
    double stored0;
    Series *ser;
    int dropped, warned;
    int self, f_id, f_vel, f_force, f_grav;
    HemWorld *w;
    const HemGridSpec *grid;
} Rb;

static int is_setup(const void *config) {
    const char *c = (const char *)config;
    return c[0] == 'R' && c[1] == 'I' && c[2] == 'G' && c[3] == 'D';
}

static void rb_destroy(void *state) {
    Rb *a = (Rb *)state;
    if (!a) {
        return;
    }
    for (int i = 0; a->ser && i < a->rw.nbody; ++i) {
        free(a->ser[i].x);
    }
    free(a->ser);
    if (a->have_world) {
        rb_world_free(&a->rw);
    }
    if (a->have_cfg) {
        rb_config_free(&a->cfg);
    }
    rb_setup_free(a->setup);
    free(a);
}

static int rb_create(HemWorld *w, int self, const void *config, void **state, char *err, size_t n) {
    if (!config) {
        snprintf(err, n, "no configuration");
        return -1;
    }
    Rb *a = (Rb *)calloc(1, sizeof *a);
    if (!a) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->w = w;
    a->self = self;
    if (is_setup(config)) {
        a->setup = rb_setup_copy((const RbSetup *)config);
    } else {
        a->setup = (RbSetup *)calloc(1, sizeof *a->setup);
        if (a->setup) {
            memcpy(a->setup->magic, RB_MAGIC, 4);
            const size_t len = strlen((const char *)config);
            a->setup->json = (char *)malloc(len + 1);
            if (a->setup->json) {
                memcpy(a->setup->json, config, len + 1);
            } else {
                rb_setup_free(a->setup);
                a->setup = NULL;
            }
        }
    }
    if (!a->setup) {
        snprintf(err, n, "out of memory");
        rb_destroy(a);
        return -1;
    }
    if (rb_config_parse(a->setup, &a->cfg, err, n) != 0) {
        rb_destroy(a);
        return -1;
    }
    a->have_cfg = 1;
    *state = a;
    return 0;
}

static int rb_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Rb *a = (Rb *)st;
    a->f_id = hem_world_provide(w, self, "body_id", "1", HEM_LOC_CELL, 1);
    a->f_vel = hem_world_provide(w, self, "velocity", "m/s", HEM_LOC_CELL, 3);
    a->f_force = a->f_grav = -1;
    if (a->cfg.gravity == RB_GRAVITY_ENVIRONMENT) {
        a->f_grav = hem_world_require(w, self, "gravity", "m/s^2", HEM_LOC_CELL, 3);
        if (a->f_grav < 0) {
            snprintf(err, n, "cannot require gravity");
            return -1;
        }
    }
    if (a->setup->coupled_force) {
        a->f_force = hem_world_require(w, self, "force_density", "N/m^3", HEM_LOC_CELL, 3);
        if (a->f_force < 0) {
            snprintf(err, n, "cannot require force_density");
            return -1;
        }
    }
    return a->f_id < 0 || a->f_vel < 0 ? -1 : 0;
}

/* ------------------------------------------------------------------ fields */

static double cell_centre(const HemGridSpec *g, int axis, size_t i) {
    return g->origin[axis] + ((double)i + 0.5) * g->cell[axis];
}

/* Which body covers each cell (index + 1, 0: none; later bodies win) and its velocity there. */
static void rasterise(Rb *a) {
    const HemGridSpec *g = a->grid;
    const size_t nx = g->n[0], ny = g->n[1], nz = g->n[2], nc = nx * ny * nz;
    float *id = hem_world_field_data(a->w, a->f_id);
    float *vel = hem_world_field_data(a->w, a->f_vel);
    if (!id || !vel) {
        return;
    }
    memset(id, 0, nc * sizeof(float));
    memset(vel, 0, 3 * nc * sizeof(float));
    for (int bi = 0; bi < a->rw.nbody; ++bi) {
        const RbBody *b = &a->rw.body[bi];
        const double ext = rb_extent(a->setup, b);
        long lo[3], hi[3];
        int outside = 0;
        for (int k = 0; k < 3; ++k) {
            /* cells whose centres the body's sphere may reach (clamped before converting: a
             * body may be far away) */
            const double top = (double)g->n[k] - 1.0;
            const double l = ceil((b->x[k] - ext - g->origin[k]) / g->cell[k] - 0.5);
            const double h = floor((b->x[k] + ext - g->origin[k]) / g->cell[k] - 0.5);
            outside |= !(l <= top) || !(h >= 0.0);
            lo[k] = outside ? 0 : (long)fmax(l, 0.0);
            hi[k] = outside ? -1 : (long)fmin(h, top);
        }
        if (outside) {
            continue;
        }
        double w[3];
        rb_omega(b, w);
        for (long k = lo[2]; k <= hi[2]; ++k) {
            for (long j = lo[1]; j <= hi[1]; ++j) {
                for (long i = lo[0]; i <= hi[0]; ++i) {
                    const double p[3] = {cell_centre(g, 0, (size_t)i), cell_centre(g, 1, (size_t)j),
                                         cell_centre(g, 2, (size_t)k)};
                    if (!rb_contains(&a->rw, a->setup, b, p)) {
                        continue;
                    }
                    const size_t q = (size_t)i + nx * ((size_t)j + ny * (size_t)k);
                    id[q] = (float)(bi + 1);
                    const double r[3] = {p[0] - b->x[0], p[1] - b->x[1], p[2] - b->x[2]};
                    const double u[3] = {b->v[0] + w[1] * r[2] - w[2] * r[1],
                                         b->v[1] + w[2] * r[0] - w[0] * r[2],
                                         b->v[2] + w[0] * r[1] - w[1] * r[0]};
                    for (int c = 0; c < 3; ++c) {
                        vel[(size_t)c * nc + q] = b->motion == RB_FIXED ? 0.0f : (float)u[c];
                    }
                }
            }
        }
    }
}

/* The coupled force density summed over each body's cells: force and torque about its com. */
static void integrate_forces(Rb *a) {
    for (int bi = 0; bi < a->rw.nbody; ++bi) {
        memset(a->rw.body[bi].F, 0, sizeof a->rw.body[bi].F);
        memset(a->rw.body[bi].T, 0, sizeof a->rw.body[bi].T);
    }
    const float *f = a->f_force >= 0 ? hem_world_field_data(a->w, a->f_force) : NULL;
    const float *id = hem_world_field_data(a->w, a->f_id);
    if (!f || !id) {
        return;
    }
    const HemGridSpec *g = a->grid;
    const size_t nx = g->n[0], ny = g->n[1], nz = g->n[2], nc = nx * ny * nz;
    const double vol = g->cell[0] * g->cell[1] * g->cell[2];
    size_t q = 0;
    for (size_t k = 0; k < nz; ++k) {
        for (size_t j = 0; j < ny; ++j) {
            for (size_t i = 0; i < nx; ++i, ++q) {
                const int bi = (int)id[q] - 1;
                if (bi < 0 || bi >= a->rw.nbody) {
                    continue;
                }
                RbBody *b = &a->rw.body[bi];
                const double F[3] = {f[q] * vol, f[nc + q] * vol, f[2 * nc + q] * vol};
                const double r[3] = {cell_centre(g, 0, i) - b->x[0], cell_centre(g, 1, j) - b->x[1],
                                     cell_centre(g, 2, k) - b->x[2]};
                for (int c = 0; c < 3; ++c) {
                    b->F[c] += F[c];
                }
                b->T[0] += r[1] * F[2] - r[2] * F[1];
                b->T[1] += r[2] * F[0] - r[0] * F[2];
                b->T[2] += r[0] * F[1] - r[1] * F[0];
            }
        }
    }
}

/* Gravity at each body's com: none, standard, or the environment's field interpolated. */
static void gravity_of(void *ctx, const RbWorld *rw, double *g) {
    const Rb *a = (const Rb *)ctx;
    const float *gf = a->f_grav >= 0 ? hem_world_field_data(a->w, a->f_grav) : NULL;
    const HemGridSpec *gr = a->grid;
    const size_t nx = gr->n[0], ny = gr->n[1], nz = gr->n[2], nc = nx * ny * nz;
    for (int bi = 0; bi < rw->nbody; ++bi) {
        const RbBody *b = &rw->body[bi];
        for (int c = 0; c < 3; ++c) {
            g[3 * bi + c] = rw->g_std[c];
        }
        if (!gf) {
            continue;
        }
        /* trilinear between cell centres, clamped to the grid */
        size_t i0[3], i1[3];
        double t[3];
        for (int k = 0; k < 3; ++k) {
            double s = (b->x[k] - gr->origin[k]) / gr->cell[k] - 0.5;
            const double top = (double)gr->n[k] - 1.0;
            s = s < 0.0 ? 0.0 : (s > top ? top : s);
            i0[k] = (size_t)floor(s);
            i1[k] = i0[k] + 1 < gr->n[k] ? i0[k] + 1 : i0[k];
            t[k] = s - (double)i0[k];
        }
        for (int c = 0; c < 3; ++c) {
            double v = 0.0;
            for (int e = 0; e < 8; ++e) {
                const size_t ii = (e & 1) ? i1[0] : i0[0], jj = (e & 2) ? i1[1] : i0[1];
                const size_t kk = (e & 4) ? i1[2] : i0[2];
                const double wt = ((e & 1) ? t[0] : 1.0 - t[0]) * ((e & 2) ? t[1] : 1.0 - t[1]) *
                                  ((e & 4) ? t[2] : 1.0 - t[2]);
                v += wt * gf[(size_t)c * nc + ii + nx * (jj + ny * kk)];
            }
            g[3 * bi + c] = v;
        }
    }
}

/* ------------------------------------------------------------------ series */

static void record(Rb *a) {
    for (int bi = 0; bi < a->rw.nbody; ++bi) {
        Series *s = &a->ser[bi];
        if ((long)s->count >= a->cfg.max_samples) {
            if (!a->dropped) {
                HEM_WARN("rigid: body '%s' holds max_samples (%ld) samples; later ones are "
                         "dropped",
                         a->setup->obj[a->rw.body[bi].obj].name, a->cfg.max_samples);
                a->dropped = 1;
            }
            continue;
        }
        if (s->count == s->cap) {
            const size_t cap = s->cap ? 2 * s->cap : 1024;
            double *nx = (double *)realloc(s->x, RB_SAMPLE * cap * sizeof(double));
            if (!nx) {
                continue;
            }
            s->x = nx;
            s->cap = cap;
        }
        const RbBody *b = &a->rw.body[bi];
        double *x = s->x + RB_SAMPLE * s->count;
        x[0] = (double)a->steps * a->cfg.dt;
        memcpy(x + 1, b->x, 3 * sizeof(double));
        rb_object_quat(b, x + 4);
        memcpy(x + 8, b->v, 3 * sizeof(double));
        rb_omega(b, x + 11);
        x[14] = rb_kinetic(b);
        x[15] = b->u;
        ++s->count;
    }
}

static double stored_energy(const Rb *a) {
    double e = 0.0;
    for (int bi = 0; bi < a->rw.nbody; ++bi) {
        if (a->rw.body[bi].motion == RB_DYNAMIC) {
            e += rb_kinetic(&a->rw.body[bi]) + a->rw.body[bi].u;
        }
    }
    return e;
}

/* ------------------------------------------------------------------ set-up and advance */

static int rb_setup_cb(void *st, HemWorld *w, char *err, size_t n) {
    Rb *a = (Rb *)st;
    HemFieldInfo fi;
    if (hem_world_field_info(w, a->f_id, &fi) != 0) {
        snprintf(err, n, "no body_id field");
        return -1;
    }
    double sc[3];
    hem_world_get_unit_scales(w, a->self, sc);
    if (sc[0] != 1.0 || sc[1] != 1.0 || sc[2] != 1.0) {
        snprintf(err, n, "rigid bodies work in SI units: leave 'units' out");
        return -1;
    }
    a->grid = hem_world_region_grid(w, fi.region);
    if (a->setup->nobj > 0) {
        for (int k = 0; k < 3; ++k) {
            if (a->setup->grid.n[k] != a->grid->n[k] ||
                fabs(a->setup->grid.cell[k] - a->grid->cell[k]) > 1e-9 * a->grid->cell[k]) {
                snprintf(err, n, "the prepared grid does not match the region's");
                return -1;
            }
        }
    } else {
        a->setup->grid = *a->grid;
    }
    if (rb_world_init(&a->rw, a->setup, &a->cfg, err, n) != 0) {
        return -1;
    }
    a->have_world = 1;
    /* starting velocities a joint forbids are removed before the energy is taken */
    if (rb_project_joints(&a->rw) != 0) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->ser = (Series *)calloc(a->rw.nbody ? (size_t)a->rw.nbody : 1, sizeof(Series));
    if (!a->ser) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    const double every = a->cfg.record_interval / a->cfg.dt;
    a->every = every >= 1.0 && every < 1e15 ? (long)floor(every + 0.5) : 1;
    a->stored0 = stored_energy(a);
    record(a);
    rasterise(a);
    return 0;
}

static double rb_stable(void *st) {
    (void)st;
    return 0.0; /* the module sub-steps on its own fixed step */
}

static int rb_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Rb *a = (Rb *)st;
    (void)w;
    const double end = t + dt;
    const long target = (long)floor(end / a->cfg.dt * (1.0 + 1e-12) + 1e-9);
    if (target <= a->steps) {
        return 0;
    }
    integrate_forces(a);
    while (a->steps < target) {
        if (rb_step(&a->rw, a->cfg.dt, gravity_of, a) != 0) {
            snprintf(err, n, "rigid: out of memory");
            return -1;
        }
        ++a->steps;
        if (a->steps % a->every == 0) {
            record(a);
        }
        if (a->rw.njoint > 0 && a->rw.joint_err > 10.0 * a->cfg.joint_tol && !a->warned) {
            HEM_WARN("rigid: the joints hold to %.3g only (joint_tolerance %.3g): raise "
                     "joint_iterations or shorten time_step",
                     a->rw.joint_err, a->cfg.joint_tol);
            a->warned = 1;
        }
    }
    rasterise(a);
    return 0;
}

/* ------------------------------------------------------------------ checkpoints
 * Blob (doubles): a header, per body its state (x, v, L, q, u, F, T), then each body's sample
 * count and samples. */

static size_t blob_doubles(const Rb *a) {
    size_t total = BLOB_HEAD + (size_t)a->rw.nbody * BODY_DOUBLES;
    for (int i = 0; i < a->rw.nbody; ++i) {
        total += 1 + RB_SAMPLE * a->ser[i].count;
    }
    return total;
}

static int rb_checkpoint(void *st, void **blob, size_t *size) {
    Rb *a = (Rb *)st;
    const size_t total = blob_doubles(a);
    double *b = (double *)calloc(total, sizeof(double));
    if (!b) {
        return -1;
    }
    const RbWorld *rw = &a->rw;
    b[0] = BLOB_VERSION;
    b[1] = (double)rw->nbody;
    b[2] = (double)rw->njoint;
    b[3] = (double)a->steps;
    b[4] = a->cfg.dt;
    b[5] = rw->w_ext;
    b[6] = rw->u_grav;
    b[7] = rw->lost_con;
    b[8] = rw->lost_damp;
    b[9] = rw->w_joint;
    b[10] = rw->joint_err;
    b[11] = a->stored0;
    b[12] = (double)a->dropped;
    b[13] = (double)a->warned;
    double *p = b + BLOB_HEAD;
    for (int i = 0; i < rw->nbody; ++i) {
        const RbBody *bd = &rw->body[i];
        memcpy(p, bd->x, 3 * sizeof(double));
        memcpy(p + 3, bd->v, 3 * sizeof(double));
        memcpy(p + 6, bd->L, 3 * sizeof(double));
        memcpy(p + 9, bd->q, 4 * sizeof(double));
        p[13] = bd->u;
        memcpy(p + 14, bd->F, 3 * sizeof(double));
        memcpy(p + 17, bd->T, 3 * sizeof(double));
        p += BODY_DOUBLES;
    }
    for (int i = 0; i < rw->nbody; ++i) {
        const Series *s = &a->ser[i];
        *p++ = (double)s->count;
        memcpy(p, s->x, RB_SAMPLE * s->count * sizeof(double));
        p += RB_SAMPLE * s->count;
    }
    *blob = b;
    *size = total * sizeof(double);
    return 0;
}

static int rb_restore(void *st, const void *blob, size_t size) {
    Rb *a = (Rb *)st;
    RbWorld *rw = &a->rw;
    const unsigned char *src = (const unsigned char *)blob;
    double head[BLOB_HEAD];
    if (size < BLOB_HEAD * sizeof(double)) {
        return -1;
    }
    memcpy(head, src, sizeof head);
    if (head[0] != BLOB_VERSION || head[1] != (double)rw->nbody || head[2] != (double)rw->njoint ||
        head[4] != a->cfg.dt || !hem_ckpt_count_ok(head[3], (double)LONG_MAX) ||
        (head[12] != 0.0 && head[12] != 1.0) || (head[13] != 0.0 && head[13] != 1.0)) {
        return -1;
    }
    size_t at = BLOB_HEAD + (size_t)rw->nbody * BODY_DOUBLES;
    for (int i = 0; i < rw->nbody; ++i) {
        double cnt;
        if ((at + 1) * sizeof(double) > size) {
            return -1;
        }
        memcpy(&cnt, src + at * sizeof(double), sizeof cnt);
        if (!(cnt >= 0.0) || cnt > (double)size || cnt != floor(cnt)) {
            return -1;
        }
        at += 1 + RB_SAMPLE * (size_t)cnt;
    }
    if (at * sizeof(double) != size) {
        return -1;
    }
    a->steps = (long)head[3];
    rw->w_ext = head[5];
    rw->u_grav = head[6];
    rw->lost_con = head[7];
    rw->lost_damp = head[8];
    rw->w_joint = head[9];
    rw->joint_err = head[10];
    a->stored0 = head[11];
    a->dropped = (int)head[12];
    a->warned = (int)head[13];
    const unsigned char *p = src + BLOB_HEAD * sizeof(double);
    for (int i = 0; i < rw->nbody; ++i) {
        RbBody *bd = &rw->body[i];
        double v[BODY_DOUBLES];
        memcpy(v, p, sizeof v);
        p += sizeof v;
        memcpy(bd->x, v, 3 * sizeof(double));
        memcpy(bd->v, v + 3, 3 * sizeof(double));
        memcpy(bd->L, v + 6, 3 * sizeof(double));
        memcpy(bd->q, v + 9, 4 * sizeof(double));
        bd->u = v[13];
        memcpy(bd->F, v + 14, 3 * sizeof(double));
        memcpy(bd->T, v + 17, 3 * sizeof(double));
    }
    for (int i = 0; i < rw->nbody; ++i) {
        Series *s = &a->ser[i];
        double cnt;
        memcpy(&cnt, p, sizeof cnt);
        p += sizeof(double);
        const size_t c = (size_t)cnt;
        if (c > s->cap) {
            double *nx = (double *)realloc(s->x, RB_SAMPLE * (c ? c : 1) * sizeof(double));
            if (!nx) {
                return -1;
            }
            s->x = nx;
            s->cap = c;
        }
        memcpy(s->x, p, RB_SAMPLE * c * sizeof(double));
        p += RB_SAMPLE * c * sizeof(double);
        s->count = c;
    }
    rasterise(a);
    return 0;
}

static void rb_stats(void *st, HemModuleStats *o) {
    Rb *a = (Rb *)st;
    if (!a->have_world) {
        return;
    }
    o->energy_stored = stored_energy(a);
    o->energy_in = a->rw.w_ext;
    o->energy_lost = a->rw.lost_con + a->rw.lost_damp;
    o->bytes = (double)((size_t)a->rw.nbody * (sizeof(RbBody) + sizeof(Series)) +
                        (size_t)a->rw.capcon * sizeof(RbContact));
    for (int i = 0; i < a->rw.nbody; ++i) {
        o->bytes += (double)(a->ser[i].cap * RB_SAMPLE * sizeof(double));
    }
    o->steps = a->steps;
}

/* ------------------------------------------------------------------ reports */

int rb_module_report(void *state, RbReport *out) {
    Rb *a = (Rb *)state;
    memset(out, 0, sizeof *out);
    if (!a || !a->have_world) {
        return -1;
    }
    const RbWorld *rw = &a->rw;
    out->dt = a->cfg.dt;
    out->steps = a->steps;
    out->time = (double)a->steps * a->cfg.dt;
    out->nbody = rw->nbody;
    out->njoint = rw->njoint;
    out->ncontact = rw->ncon;
    for (int i = 0; i < rw->nbody; ++i) {
        const RbBody *b = &rw->body[i];
        if (b->motion != RB_DYNAMIC) {
            continue;
        }
        out->kinetic += rb_kinetic(b);
        out->potential += b->u;
        for (int k = 0; k < 3; ++k) {
            out->momentum[k] += b->m * b->v[k];
        }
        /* L about the origin: own L + x x m v */
        out->angular_momentum[0] += b->L[0] + b->m * (b->x[1] * b->v[2] - b->x[2] * b->v[1]);
        out->angular_momentum[1] += b->L[1] + b->m * (b->x[2] * b->v[0] - b->x[0] * b->v[2]);
        out->angular_momentum[2] += b->L[2] + b->m * (b->x[0] * b->v[1] - b->x[1] * b->v[0]);
    }
    out->stored = out->kinetic + out->potential;
    out->stored0 = a->stored0;
    out->work_in = rw->w_ext;
    out->lost_contacts = rw->lost_con;
    out->lost_damping = rw->lost_damp;
    out->joint_work = rw->w_joint;
    out->residual =
        out->stored - out->stored0 - out->work_in + out->lost_contacts + out->lost_damping;
    out->joint_error = rw->joint_err;
    return 0;
}

void *rb_world_module(HemWorld *w, int module, const char **name) {
    if (!w || module < 0 || module >= w->nmodules || w->module[module].cls.create != rb_create) {
        return NULL;
    }
    if (name) {
        *name = w->module[module].name;
    }
    return w->module[module].state;
}

int rb_module_body_find(void *state, const char *object) {
    const Rb *a = (const Rb *)state;
    for (int i = 0; a && a->have_world && object && i < a->rw.nbody; ++i) {
        if (strcmp(a->setup->obj[a->rw.body[i].obj].name, object) == 0) {
            return i;
        }
    }
    return -1;
}

const double *rb_module_series(void *state, int body, size_t *count) {
    const Rb *a = (const Rb *)state;
    if (!a || !a->have_world || body < 0 || body >= a->rw.nbody) {
        *count = 0;
        return NULL;
    }
    *count = a->ser[body].count;
    return a->ser[body].x;
}

const RbWorld *rb_module_world(void *state) {
    const Rb *a = (const Rb *)state;
    return a && a->have_world ? &a->rw : NULL;
}

const RbSetup *rb_module_setup(void *state) {
    const Rb *a = (const Rb *)state;
    return a ? a->setup : NULL;
}

const HemModuleClass hem_rigid_module = {HEM_MODULE_CLASS_HEADER, .name = "rigid",
                                         .create = rb_create,     .declare = rb_declare,
                                         .setup = rb_setup_cb,    .stable_dt = rb_stable,
                                         .advance = rb_advance,   .checkpoint = rb_checkpoint,
                                         .restore = rb_restore,   .stats = rb_stats,
                                         .destroy = rb_destroy};
