/*
 * Test-only world modules shared by the world tests: a heat source, a decaying energy store and
 * a linear two-variable system (see tests/unit/test_world.c).
 */
#ifndef HEM_TEST_WORLD_MODULES_H
#define HEM_TEST_WORLD_MODULES_H

#include "hem/world.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ source module */

typedef struct SourceCfg {
    double q0, amp, omega, dt;
} SourceCfg;

typedef struct Source {
    SourceCfg cfg;
    int region, field;
    double t, emitted;
    HemWorld *w;
} Source;

static double src_shape(const HemGridSpec *g, size_t i) {
    const double x = g->origin[0] + ((double)i + 0.5) * g->cell[0];
    return 1.0 + x; /* varies along x */
}

static void src_fill(Source *s) {
    const HemGridSpec *g = hem_world_region_grid(s->w, s->region);
    float *q = hem_world_field_data(s->w, s->field);
    const double tf = s->cfg.q0 * (1.0 + s->cfg.amp * sin(s->cfg.omega * s->t));
    size_t n = 0;
    for (unsigned k = 0; k < g->n[2]; ++k) {
        for (unsigned j = 0; j < g->n[1]; ++j) {
            for (unsigned i = 0; i < g->n[0]; ++i, ++n) {
                q[n] = (float)(tf * src_shape(g, i));
            }
        }
    }
}

static double src_volume_shape(const HemGridSpec *g) {
    double s = 0.0;
    for (unsigned i = 0; i < g->n[0]; ++i) {
        s += src_shape(g, i);
    }
    return s * g->n[1] * g->n[2] * g->cell[0] * g->cell[1] * g->cell[2];
}

static void *src_make(HemWorld *w, int self, const void *config, char *err, size_t n) {
    Source *s = (Source *)calloc(1, sizeof *s);
    if (!s) {
        snprintf(err, n, "out of memory");
        return NULL;
    }
    s->cfg = *(const SourceCfg *)config;
    s->w = w;
    (void)self;
    return s;
}

static int src_create(HemWorld *w, int self, const void *config, void **state, char *err,
                      size_t n) {
    *state = src_make(w, self, config, err, n);
    return *state ? 0 : -1;
}

static int src_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Source *s = (Source *)st;
    s->field = hem_world_provide(w, self, "q", "W/m^3", HEM_LOC_CELL, 1);
    HemFieldInfo fi;
    if (s->field < 0 || hem_world_field_info(w, s->field, &fi) != 0) {
        return -1;
    }
    s->region = fi.region;
    (void)err;
    (void)n;
    return 0;
}

static int src_setup(void *st, HemWorld *w, char *err, size_t n) {
    src_fill((Source *)st);
    (void)w;
    (void)err;
    (void)n;
    return 0;
}

static double src_stable(void *st) {
    return ((Source *)st)->cfg.dt;
}

static int src_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Source *s = (Source *)st;
    const SourceCfg *c = &s->cfg;
    const double integral =
        c->omega > 0.0 ? dt + c->amp * (cos(c->omega * t) - cos(c->omega * (t + dt))) / c->omega
                       : dt;
    s->emitted += c->q0 * integral * src_volume_shape(hem_world_region_grid(w, s->region));
    s->t = t + dt;
    src_fill(s);
    (void)err;
    (void)n;
    return 0;
}

static void src_stats(void *st, HemModuleStats *o) {
    o->energy_out = ((Source *)st)->emitted;
}

static void src_destroy(void *st) {
    free(st);
}

static int src_checkpoint(void *st, void **blob, size_t *size) {
    const Source *s = (const Source *)st;
    double *b = (double *)malloc(2 * sizeof(double));
    if (!b) {
        return -1;
    }
    b[0] = s->t;
    b[1] = s->emitted;
    *blob = b;
    *size = 2 * sizeof(double);
    return 0;
}

static int src_restore(void *st, const void *blob, size_t size) {
    Source *s = (Source *)st;
    if (size != 2 * sizeof(double)) {
        return -1;
    }
    double b[2];
    memcpy(b, blob, sizeof b);
    s->t = b[0];
    s->emitted = b[1];
    return 0;
}

static const HemModuleClass k_source = {HEM_MODULE_CLASS_HEADER, .name = "source",
                                        .create = src_create,    .declare = src_declare,
                                        .setup = src_setup,      .stable_dt = src_stable,
                                        .advance = src_advance,  .checkpoint = src_checkpoint,
                                        .restore = src_restore,  .stats = src_stats,
                                        .destroy = src_destroy};

/* ------------------------------------------------------------------ decay module */

typedef struct DecayCfg {
    double k, dt;
} DecayCfg;

typedef struct Decay {
    DecayCfg cfg;
    int region, q, u;
    double *e; /* energy density, J/m^3 */
    size_t n;
    double in, lost, stored0;
    double q_mean_last; /* mean of the q last accepted */
    long accepts;
    HemWorld *w;
} Decay;

static void *dec_make(HemWorld *w, int self, const void *config, char *err, size_t n) {
    Decay *d = (Decay *)calloc(1, sizeof *d);
    if (!d) {
        snprintf(err, n, "out of memory");
        return NULL;
    }
    d->cfg = *(const DecayCfg *)config;
    d->w = w;
    (void)self;
    return d;
}

static int dec_create(HemWorld *w, int self, const void *config, void **state, char *err,
                      size_t n) {
    *state = dec_make(w, self, config, err, n);
    return *state ? 0 : -1;
}

static int dec_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Decay *d = (Decay *)st;
    d->q = hem_world_require(w, self, "q", "W/m^3", HEM_LOC_CELL, 1);
    d->u = hem_world_provide(w, self, "u", "J/m^3", HEM_LOC_CELL, 1);
    HemFieldInfo fi;
    if (d->q < 0 || d->u < 0 || hem_world_field_info(w, d->u, &fi) != 0) {
        return -1;
    }
    d->region = fi.region;
    d->n = fi.values;
    (void)err;
    (void)n;
    return 0;
}

static int dec_setup(void *st, HemWorld *w, char *err, size_t n) {
    Decay *d = (Decay *)st;
    d->e = (double *)calloc(d->n, sizeof(double));
    (void)w;
    if (!d->e) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    return 0;
}

static double cell_volume(const HemGridSpec *g) {
    return g->cell[0] * g->cell[1] * g->cell[2];
}

static int dec_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Decay *d = (Decay *)st;
    const float *q = hem_world_field_data(w, d->q);
    float *u = hem_world_field_data(w, d->u);
    const double k = d->cfg.k, ek = exp(-k * dt);
    const double vol = cell_volume(hem_world_region_grid(w, d->region));
    for (size_t i = 0; i < d->n; ++i) {
        const double before = d->e[i];
        d->e[i] = before * ek + (q[i] / k) * (1.0 - ek); /* exact for q held constant */
        const double received = q[i] * dt * vol;
        d->in += received;
        d->lost += received - (d->e[i] - before) * vol;
        u[i] = (float)d->e[i];
    }
    (void)t;
    (void)err;
    (void)n;
    return 0;
}

static int dec_accept(void *st, HemWorld *w, int field) {
    Decay *d = (Decay *)st;
    const float *q = hem_world_field_data(w, field);
    double s = 0.0;
    for (size_t i = 0; i < d->n; ++i) {
        s += q[i];
    }
    d->q_mean_last = s / (double)d->n;
    ++d->accepts;
    return 0;
}

static double dec_stable(void *st) {
    return ((Decay *)st)->cfg.dt;
}

static void dec_stats(void *st, HemModuleStats *o) {
    const Decay *d = (const Decay *)st;
    const double vol = cell_volume(hem_world_region_grid(d->w, d->region));
    double s = 0.0;
    for (size_t i = 0; i < d->n; ++i) {
        s += d->e[i] * vol;
    }
    o->energy_stored = s;
    o->energy_in = d->in;
    o->energy_lost = d->lost;
}

static void dec_destroy(void *st) {
    Decay *d = (Decay *)st;
    free(d->e);
    free(d);
}

/* blob: e[n], in, lost, q_mean_last, accepts */
static int dec_checkpoint(void *st, void **blob, size_t *size) {
    const Decay *d = (const Decay *)st;
    const size_t bytes = (d->n + 4) * sizeof(double);
    double *b = (double *)malloc(bytes);
    if (!b) {
        return -1;
    }
    memcpy(b, d->e, d->n * sizeof(double));
    b[d->n] = d->in;
    b[d->n + 1] = d->lost;
    b[d->n + 2] = d->q_mean_last;
    b[d->n + 3] = (double)d->accepts;
    *blob = b;
    *size = bytes;
    return 0;
}

static int dec_restore(void *st, const void *blob, size_t size) {
    Decay *d = (Decay *)st;
    if (size != (d->n + 4) * sizeof(double)) {
        return -1;
    }
    double tail[4]; /* the blob may sit at any alignment: copy, never cast */
    memcpy(d->e, blob, d->n * sizeof(double));
    memcpy(tail, (const unsigned char *)blob + d->n * sizeof(double), sizeof tail);
    d->in = tail[0];
    d->lost = tail[1];
    d->q_mean_last = tail[2];
    d->accepts = (long)tail[3];
    return 0;
}

static const HemModuleClass k_decay = {
    HEM_MODULE_CLASS_HEADER, .name = "decay",      .create = dec_create,
    .declare = dec_declare,  .setup = dec_setup,   .stable_dt = dec_stable,
    .advance = dec_advance,  .accept = dec_accept, .checkpoint = dec_checkpoint,
    .restore = dec_restore,  .stats = dec_stats,   .destroy = dec_destroy};

/* ------------------------------------------------------------------ linear module */

typedef struct LinCfg {
    double r, g, v0;
} LinCfg;

typedef struct Lin {
    LinCfg cfg;
    double v;
    int fv, fo;
} Lin;

static void *lin_make(HemWorld *w, int self, const void *config, char *err, size_t n) {
    Lin *l = (Lin *)calloc(1, sizeof *l);
    if (!l) {
        snprintf(err, n, "out of memory");
        return NULL;
    }
    l->cfg = *(const LinCfg *)config;
    l->v = l->cfg.v0;
    (void)w;
    (void)self;
    return l;
}

static int lin_create(HemWorld *w, int self, const void *config, void **state, char *err,
                      size_t n) {
    *state = lin_make(w, self, config, err, n);
    return *state ? 0 : -1;
}

static int lin_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Lin *l = (Lin *)st;
    l->fv = hem_world_provide(w, self, "v", "1", HEM_LOC_CELL, 1);
    l->fo = hem_world_require(w, self, "other", "1", HEM_LOC_CELL, 1);
    (void)err;
    (void)n;
    return l->fv < 0 || l->fo < 0 ? -1 : 0;
}

static int lin_setup(void *st, HemWorld *w, char *err, size_t n) {
    Lin *l = (Lin *)st;
    hem_world_field_data(w, l->fv)[0] = (float)l->v;
    (void)err;
    (void)n;
    return 0;
}

static int lin_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Lin *l = (Lin *)st;
    const double o = hem_world_field_data(w, l->fo)[0];
    const double e = exp(-l->cfg.r * dt);
    l->v = l->v * e + (l->cfg.g * o / l->cfg.r) * (1.0 - e);
    hem_world_field_data(w, l->fv)[0] = (float)l->v;
    (void)t;
    (void)err;
    (void)n;
    return 0;
}

static int lin_checkpoint(void *st, void **blob, size_t *size) {
    double *b = (double *)malloc(sizeof(double));
    if (!b) {
        return -1;
    }
    *b = ((Lin *)st)->v;
    *blob = b;
    *size = sizeof(double);
    return 0;
}

static int lin_restore(void *st, const void *blob, size_t size) {
    if (size != sizeof(double)) {
        return -1;
    }
    memcpy(&((Lin *)st)->v, blob, sizeof(double));
    return 0;
}

static void lin_destroy(void *st) {
    free(st);
}

static const HemModuleClass k_lin = {
    HEM_MODULE_CLASS_HEADER,      .name = "linear",       .create = lin_create,
    .declare = lin_declare,       .setup = lin_setup,     .advance = lin_advance,
    .checkpoint = lin_checkpoint, .restore = lin_restore, .destroy = lin_destroy};
static const HemModuleClass k_lin_nockpt = {HEM_MODULE_CLASS_HEADER, .name = "linear-no-checkpoint",
                                            .create = lin_create,    .declare = lin_declare,
                                            .setup = lin_setup,      .advance = lin_advance,
                                            .destroy = lin_destroy};

/* ------------------------------------------------------------------ helpers */

static HemGridSpec grid(double o, double cell, unsigned n) {
    HemGridSpec g;
    for (int a = 0; a < 3; ++a) {
        g.origin[a] = o;
        g.cell[a] = cell;
        g.n[a] = n;
    }
    return g;
}

static HemCouplingDesc couple(const char *from, const char *to, HemCouplingKind kind,
                              HemTransferMode tr) {
    HemCouplingDesc d;
    memset(&d, 0, sizeof d);
    d.from = from;
    d.to = to;
    d.kind = kind;
    d.transfer = tr;
    return d;
}

#endif
