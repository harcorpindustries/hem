/*
 * The fluid module of the world engine: fields, the choice of CPU or GPU, probes, forces and
 * flow rates, the mass and energy budgets, checkpoints and the stability watch around the
 * steppers in fluid_cpu.c / fluid_gpu.c.
 *
 * The module keeps its own fixed time step (from the lattice scales) and takes as many steps
 * as fit in each window of the world; a step that would cross the window's end waits for the
 * next window, so its time lags the world's by less than one step.
 */
#include "fluid/fluid.h"

#include "hem/hem.h"
#include "platform/pool.h"
#include "world/world_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GPU_AUTO_CELLS 32768u /* device "auto": the GPU from this many cells on */
#define POOL_MIN_CELLS 4096u  /* threads on the CPU from this many cells on */
#define BLOB_VERSION   1.0
#define BLOB_HEAD      24

typedef struct Fl {
    FlSetup *setup; /* owned */
    FlConfig cfg;
    int have_cfg;
    FlModel m;
    int have_model;
    FlState st;
    FlGpu *gpu;
    int synced; /* the CPU state matches the GPU's */
    HemPool *pool;
    long steps;
    long every; /* steps between samples */
    /* series: times, probes (4 per probe: u, p), forces (3 per force) per sample */
    double *t_ser, *p_ser, *f_ser;
    size_t nser, cap;
    int dropped;
    /* budgets */
    double mass0, mass_in, e_in, e_diss;
    double last_t, last_pin, last_diss, last_mdot;
    int have_last;
    double ke, pin, diss, mdot, mass, umax_lat;
    /* the latest macroscopic values on the host, and the reports */
    double *mac;
    int mac_fresh;
    FlForceReport *frep;
    FlPlaneReport *prep;
    char *obj_wall; /* per object: some fluid cell has a link to it */
    int self, f_u, f_p, f_rho, f_vort;
    HemWorld *w;
    char fail[512];
} Fl;

static int is_setup(const void *config) {
    const char *c = (const char *)config;
    return c[0] == 'F' && c[1] == 'L' && c[2] == 'U' && c[3] == 'I';
}

void *hem_fluid_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                               char *err, size_t err_size) {
    return fl_prepare(s, p, g, err, err_size);
}

void hem_fluid_release_config(void *config) {
    fl_setup_free((FlSetup *)config);
}

static void fl_destroy(void *state) {
    Fl *a = (Fl *)state;
    if (!a) {
        return;
    }
    fl_gpu_destroy(a->gpu);
    hem_pool_destroy(a->pool);
    fl_state_free(&a->st);
    if (a->have_model) {
        fl_model_free(&a->m);
    }
    if (a->have_cfg) {
        fl_config_free(&a->cfg);
    }
    fl_setup_free(a->setup);
    free(a->t_ser);
    free(a->p_ser);
    free(a->f_ser);
    free(a->mac);
    free(a->frep);
    free(a->prep);
    free(a->obj_wall);
    free(a);
}

static int fl_create(HemWorld *w, int self, const void *config, void **state, char *err, size_t n) {
    if (!config) {
        snprintf(err, n, "no configuration");
        return -1;
    }
    Fl *a = (Fl *)calloc(1, sizeof *a);
    if (!a) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->w = w;
    a->self = self;
    if (is_setup(config)) {
        a->setup = fl_setup_copy((const FlSetup *)config);
    } else {
        /* options only: the grid comes at setup, from the region */
        a->setup = (FlSetup *)calloc(1, sizeof *a->setup);
        if (a->setup) {
            const size_t len = strlen((const char *)config);
            a->setup->json = (char *)malloc(len + 1);
            if (a->setup->json) {
                memcpy(a->setup->json, config, len + 1);
            } else {
                fl_setup_free(a->setup);
                a->setup = NULL;
            }
        }
    }
    if (!a->setup) {
        snprintf(err, n, "out of memory");
        fl_destroy(a);
        return -1;
    }
    if (fl_config_parse(a->setup, &a->cfg, err, n) != 0) {
        fl_destroy(a);
        return -1;
    }
    a->have_cfg = 1;
    *state = a;
    return 0;
}

static int fl_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Fl *a = (Fl *)st;
    a->f_u = hem_world_provide(w, self, "u", "m/s", HEM_LOC_CELL, 3);
    a->f_p = hem_world_provide(w, self, "p", "Pa", HEM_LOC_CELL, 1);
    a->f_rho = hem_world_provide(w, self, "rho", "kg/m^3", HEM_LOC_CELL, 1);
    a->f_vort = hem_world_provide(w, self, "vorticity", "1/s", HEM_LOC_CELL, 3);
    (void)err;
    (void)n;
    return a->f_u < 0 || a->f_p < 0 || a->f_rho < 0 || a->f_vort < 0 ? -1 : 0;
}

static int pull_state(Fl *a) {
    if (!a->gpu || a->synced) {
        return 0;
    }
    if (fl_gpu_get_state(a->gpu, &a->m, &a->st) != 0) {
        return -1;
    }
    a->synced = 1;
    return 0;
}

/* The latest macroscopic values into a->mac (double, lattice units). */
static int fetch_mac(Fl *a) {
    if (a->mac_fresh) {
        return 0;
    }
    const size_t nm = (size_t)FL_MAC * a->m.ncell;
    if (a->gpu && !a->synced) {
        float *f = (float *)malloc((nm ? nm : 1) * sizeof(float));
        if (!f || fl_gpu_get_mac(a->gpu, &a->m, f) != 0) {
            free(f);
            return -1;
        }
        for (size_t i = 0; i < nm; ++i) {
            a->mac[i] = f[i];
        }
        free(f);
    } else {
        memcpy(a->mac, a->st.mac[a->st.cur], nm * sizeof(double));
    }
    a->mac_fresh = 1;
    return 0;
}

static double vel_scale(const Fl *a) {
    return a->m.units.dx / a->m.units.dt;
}

static double p_scale(const Fl *a) {
    return a->m.units.rho0 * vel_scale(a) * vel_scale(a) * FL_CS2;
}

/* ------------------------------------------------------------------ budgets */

static int is_fluid(const Fl *a, size_t q) {
    return (a->m.info[q] & 3u) == FL_KIND_FLUID;
}

/* Kinetic energy, mass, input power, dissipation and the net mass flow in through the open faces
 * now, from a->mac; and the fastest lattice speed. */
static void budget_now(Fl *a) {
    const FlModel *m = &a->m;
    const size_t n = m->ncell;
    const double dx = m->units.dx, dv = dx * dx * dx, da = dx * dx, rho0 = m->units.rho0;
    const double vs = vel_scale(a), ps = p_scale(a);
    const double ds = rho0 * vs * vs / m->units.dt; /* W/m^3 per lattice dissipation */
    double ke = 0.0, mass = 0.0, pin = 0.0, diss = 0.0, mdot = 0.0, umax = 0.0;
    int nan = 0;
    const double *g = a->cfg.body_force;
    for (size_t q = 0; q < n; ++q) {
        if (!is_fluid(a, q)) {
            continue;
        }
        const double dr = a->mac[q];
        const double u[3] = {a->mac[n + q] * vs, a->mac[2 * n + q] * vs, a->mac[3 * n + q] * vs};
        const double rho = rho0 * (1.0 + dr);
        const double uu = u[0] * u[0] + u[1] * u[1] + u[2] * u[2];
        ke += 0.5 * rho * uu * dv;
        mass += rho * dv;
        pin += rho * (g[0] * u[0] + g[1] * u[1] + g[2] * u[2]) * dv;
        diss += a->mac[4 * n + q] * ds * dv;
        const double ul = sqrt(uu) / vs;
        if (isnan(ul)) {
            nan = 1;
        } else {
            umax = fmax(umax, ul);
        }
    }
    /* open faces: the first layer of cells inside each */
    for (int f = 0; f < 6; ++f) {
        const FlFaceType t = m->face[f].type;
        if (t != FL_FACE_VELOCITY && t != FL_FACE_PRESSURE && t != FL_FACE_OUTFLOW) {
            continue;
        }
        const int ax = f / 2, b = (ax + 1) % 3, c = (ax + 2) % 3;
        const double inward = (f & 1) ? -1.0 : 1.0;
        const uint32_t layer = (f & 1) ? m->n[ax] - 1u : 0u;
        for (uint32_t j = 0; j < m->n[c]; ++j) {
            for (uint32_t i = 0; i < m->n[b]; ++i) {
                uint32_t idx[3];
                idx[ax] = layer;
                idx[b] = i;
                idx[c] = j;
                const size_t q = idx[0] + (size_t)m->n[0] * (idx[1] + (size_t)m->n[1] * idx[2]);
                if (!is_fluid(a, q)) {
                    continue;
                }
                const double rho = rho0 * (1.0 + a->mac[q]);
                const double un = inward * a->mac[(size_t)(1 + ax) * n + q] * vs;
                double uu = 0.0;
                for (int k = 0; k < 3; ++k) {
                    const double v = a->mac[(size_t)(1 + k) * n + q] * vs;
                    uu += v * v;
                }
                mdot += rho * un * da;
                pin += (a->mac[q] * ps + 0.5 * rho * uu) * un * da;
            }
        }
    }
    a->ke = ke;
    a->mass = mass;
    a->pin = pin;
    a->diss = diss;
    a->mdot = mdot;
    a->umax_lat = nan ? NAN : umax;
}

/* Integrate the budget over the time since the last window (trapezoids). */
static void budget_advance(Fl *a) {
    const double t = (double)a->steps * a->m.units.dt;
    budget_now(a);
    if (a->have_last && t > a->last_t) {
        const double h = t - a->last_t;
        a->e_in += 0.5 * h * (a->last_pin + a->pin);
        a->e_diss += 0.5 * h * (a->last_diss + a->diss);
        a->mass_in += 0.5 * h * (a->last_mdot + a->mdot);
    }
    a->last_t = t;
    a->last_pin = a->pin;
    a->last_diss = a->diss;
    a->last_mdot = a->mdot;
    a->have_last = 1;
}

/* ------------------------------------------------------------------ fields */

static int write_fields(Fl *a) {
    if (fetch_mac(a) != 0) {
        return -1;
    }
    const FlModel *m = &a->m;
    const size_t n = m->ncell;
    const double vs = vel_scale(a), ps = p_scale(a), rho0 = m->units.rho0, dx = m->units.dx;
    float *u = hem_world_field_data(a->w, a->f_u);
    float *p = hem_world_field_data(a->w, a->f_p);
    float *rho = hem_world_field_data(a->w, a->f_rho);
    float *vort = hem_world_field_data(a->w, a->f_vort);
    for (size_t q = 0; q < n; ++q) {
        const int fl = is_fluid(a, q);
        for (int k = 0; u && k < 3; ++k) {
            u[(size_t)k * n + q] = fl ? (float)(a->mac[(size_t)(1 + k) * n + q] * vs) : 0.0f;
        }
        if (p) {
            p[q] = fl ? (float)(a->mac[q] * ps) : 0.0f;
        }
        if (rho) {
            rho[q] = fl ? (float)(rho0 * (1.0 + a->mac[q])) : 0.0f;
        }
        if (!vort) {
            continue;
        }
        double g[3][3]; /* du_i / dx_j */
        const long x[3] = {(long)(q % m->n[0]), (long)((q / m->n[0]) % m->n[1]),
                           (long)(q / ((size_t)m->n[0] * m->n[1]))};
        for (int j = 0; j < 3; ++j) {
            long up[3] = {x[0], x[1], x[2]}, dn[3] = {x[0], x[1], x[2]};
            up[j] += 1;
            dn[j] -= 1;
            const long nj = (long)m->n[j];
            double hs = 2.0;
            if (m->periodic & (1u << j)) {
                up[j] = (up[j] + nj) % nj;
                dn[j] = (dn[j] + nj) % nj;
            } else {
                if (up[j] >= nj) {
                    up[j] = x[j];
                    hs -= 1.0;
                }
                if (dn[j] < 0) {
                    dn[j] = x[j];
                    hs -= 1.0;
                }
            }
            const size_t qu =
                (size_t)up[0] + (size_t)m->n[0] * ((size_t)up[1] + (size_t)m->n[1] * (size_t)up[2]);
            const size_t qd =
                (size_t)dn[0] + (size_t)m->n[0] * ((size_t)dn[1] + (size_t)m->n[1] * (size_t)dn[2]);
            for (int i = 0; i < 3; ++i) {
                const double vu = a->mac[(size_t)(1 + i) * n + qu];
                const double vd = a->mac[(size_t)(1 + i) * n + qd];
                g[i][j] = hs > 0.0 ? (vu - vd) * vs / (hs * dx) : 0.0;
            }
        }
        const double w[3] = {g[2][1] - g[1][2], g[0][2] - g[2][0], g[1][0] - g[0][1]};
        for (int k = 0; k < 3; ++k) {
            vort[(size_t)k * n + q] = fl ? (float)w[k] : 0.0f;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ set-up */

static int start_gpu(Fl *a, char *err, size_t n) {
    fl_gpu_destroy(a->gpu);
    a->gpu = NULL;
    const int want = a->cfg.device == FL_DEVICE_GPU ||
                     (a->cfg.device == FL_DEVICE_AUTO && a->m.ncell >= GPU_AUTO_CELLS);
    if (!want) {
        return 0;
    }
    char e2[256] = "";
    a->gpu = fl_gpu_create(&a->m, e2, sizeof e2);
    if (!a->gpu && a->cfg.device == FL_DEVICE_GPU) {
        snprintf(err, n, "device gpu: %s", e2);
        return -1;
    }
    if (!a->gpu) {
        HEM_INFO("fluid: %s; running on the CPU", e2);
        return 0;
    }
    if (fl_gpu_set_state(a->gpu, &a->m, &a->st) != 0) {
        snprintf(err, n, "GPU upload failed");
        return -1;
    }
    a->synced = 1;
    return 0;
}

static int fl_setup_cb(void *st, HemWorld *w, char *err, size_t n) {
    Fl *a = (Fl *)st;
    HemFieldInfo fi;
    if (hem_world_field_info(w, a->f_u, &fi) != 0) {
        snprintf(err, n, "no velocity field");
        return -1;
    }
    double sc[3];
    hem_world_get_unit_scales(w, a->self, sc);
    if (sc[0] != 1.0 || sc[1] != 1.0 || sc[2] != 1.0) {
        snprintf(err, n, "the fluid module works in SI units: leave 'units' out");
        return -1;
    }
    const HemGridSpec *g = hem_world_region_grid(w, fi.region);
    if (!a->setup->cell_mat) {
        FlSetup *s = fl_setup_from_json(a->setup->json, g, err, n);
        if (!s) {
            return -1;
        }
        fl_setup_free(a->setup);
        a->setup = s;
        fl_config_free(&a->cfg);
        a->have_cfg = 0;
        if (fl_config_parse(a->setup, &a->cfg, err, n) != 0) {
            return -1;
        }
        a->have_cfg = 1;
    } else {
        for (int k = 0; k < 3; ++k) {
            if (a->setup->grid.n[k] != g->n[k] ||
                fabs(a->setup->grid.cell[k] - g->cell[k]) > 1e-9 * g->cell[k]) {
                snprintf(err, n, "the prepared grid does not match the region's");
                return -1;
            }
        }
    }
    if (fl_model_init(&a->m, a->setup, &a->cfg, err, n) != 0) {
        return -1;
    }
    a->have_model = 1;
    if (fl_state_alloc(&a->st, &a->m) != 0) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    const double vs = vel_scale(a);
    const double u0[3] = {a->cfg.initial_velocity[0] / vs, a->cfg.initial_velocity[1] / vs,
                          a->cfg.initial_velocity[2] / vs};
    fl_state_init(&a->m, &a->st, u0);
    const int threads = hem_threads_wanted();
    if (threads > 1 && (hem_threads_forced() || a->m.ncell >= POOL_MIN_CELLS)) {
        a->pool = hem_pool_create(threads);
    }
    a->every = 1;
    if (a->cfg.sample_interval > 0.0) {
        const double e = floor(a->cfg.sample_interval / a->m.units.dt + 0.5);
        a->every = e < 1.0 ? 1 : e > 1e9 ? 1000000000L : (long)e;
    }
    a->mac = (double *)calloc((size_t)FL_MAC * (a->m.ncell ? a->m.ncell : 1), sizeof(double));
    a->frep = (FlForceReport *)calloc((size_t)(a->cfg.nforce ? a->cfg.nforce : 1), sizeof *a->frep);
    a->prep = (FlPlaneReport *)calloc((size_t)(a->cfg.nplane ? a->cfg.nplane : 1), sizeof *a->prep);
    a->obj_wall = (char *)calloc((size_t)(a->setup->nobj ? a->setup->nobj : 1), 1);
    for (int k = 0; a->obj_wall && k < a->m.nlink; ++k) {
        if (a->m.lobj[k] >= 0 && a->m.lobj[k] < a->setup->nobj) {
            a->obj_wall[a->m.lobj[k]] = 1;
        }
    }
    if (!a->mac || !a->frep || !a->prep || !a->obj_wall) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    if (start_gpu(a, err, n) != 0) {
        return -1;
    }
    if (fetch_mac(a) != 0) {
        snprintf(err, n, "GPU read failed");
        return -1;
    }
    budget_now(a);
    a->mass0 = a->mass;
    budget_advance(a);
    return write_fields(a);
}

static double fl_stable(void *st) {
    (void)st;
    return 0.0; /* the module sub-steps on its own fixed step */
}

/* ------------------------------------------------------------------ stepping */

static int grow_series(Fl *a) {
    if (a->nser < a->cap) {
        return 0;
    }
    const size_t cap = a->cap ? 2 * a->cap : 1024;
    const size_t np = 4u * (size_t)a->cfg.nprobe, nf = 3u * (size_t)a->cfg.nforce;
    double *t = (double *)realloc(a->t_ser, cap * sizeof(double));
    if (t) {
        a->t_ser = t;
    }
    double *p = (double *)realloc(a->p_ser, (np ? np : 1) * cap * sizeof(double));
    if (p) {
        a->p_ser = p;
    }
    double *f = (double *)realloc(a->f_ser, (nf ? nf : 1) * cap * sizeof(double));
    if (f) {
        a->f_ser = f;
    }
    if (!t || !p || !f) {
        return -1;
    }
    a->cap = cap;
    return 0;
}

/* One sample: probes (rho - 1, ux, uy, uz) and forces (lattice units) after step `step`. */
static void append_sample(Fl *a, long step, const double *probe4, const double *force3) {
    if ((long)a->nser >= a->cfg.max_samples) {
        if (!a->dropped) {
            HEM_WARN("fluid: max_samples (%ld) samples recorded; later ones are dropped",
                     a->cfg.max_samples);
            a->dropped = 1;
        }
        return;
    }
    if (grow_series(a) != 0) {
        return;
    }
    const double vs = vel_scale(a), ps = p_scale(a);
    const double dx = a->m.units.dx, dt = a->m.units.dt;
    const double fs = a->m.units.rho0 * dx * dx * dx * dx / (dt * dt);
    const size_t np = (size_t)a->cfg.nprobe, nf = (size_t)a->cfg.nforce, i = a->nser;
    a->t_ser[i] = (double)step * dt;
    for (size_t k = 0; k < np; ++k) {
        double *o = a->p_ser + 4 * (i * np + k);
        o[0] = probe4[4 * k + 1] * vs;
        o[1] = probe4[4 * k + 2] * vs;
        o[2] = probe4[4 * k + 3] * vs;
        o[3] = probe4[4 * k] * ps;
    }
    for (size_t k = 0; k < 3 * nf; ++k) {
        a->f_ser[3 * i * nf + k] = force3[k] * fs;
    }
    ++a->nser;
}

static int cpu_steps(Fl *a, long count) {
    const size_t np = (size_t)a->cfg.nprobe, nf = (size_t)a->cfg.nforce;
    double *pv = (double *)calloc(4 * (np ? np : 1) + 3 * (nf ? nf : 1), sizeof(double));
    if (!pv) {
        return -1;
    }
    double *fv = pv + 4 * (np ? np : 1);
    for (long s = 0; s < count; ++s) {
        fl_cpu_step(&a->m, &a->st, a->steps, a->pool);
        ++a->steps;
        if (a->steps % a->every == 0 && (np || nf)) {
            for (size_t k = 0; k < np; ++k) {
                fl_probe_values(&a->m, a->st.mac[a->st.cur], (int)k, pv + 4 * k);
            }
            for (size_t k = 0; k < nf; ++k) {
                fl_cpu_force(&a->m, &a->st, (int)k, a->steps - 1, fv + 3 * k);
            }
            append_sample(a, a->steps, pv, fv);
        }
    }
    free(pv);
    return 0;
}

static int gpu_steps(Fl *a, long count, char *err, size_t n) {
    const uint32_t cap = fl_gpu_batch_cap(a->gpu), stride = fl_gpu_stride(a->gpu);
    const size_t np = (size_t)a->cfg.nprobe, nf = (size_t)a->cfg.nforce;
    float *rec = (float *)calloc((size_t)cap * (stride ? stride : 1), sizeof(float));
    uint8_t *smp = (uint8_t *)calloc(cap, 1);
    double *pv = (double *)calloc(4 * (np ? np : 1) + 3 * (nf ? nf : 1), sizeof(double));
    long *at = (long *)calloc(cap, sizeof(long));
    int rc = rec && smp && pv && at ? 0 : -1;
    if (rc) {
        snprintf(err, n, "out of memory");
    }
    double *fv = pv ? pv + 4 * (np ? np : 1) : NULL;
    while (rc == 0 && count > 0) {
        const int steps = count > (long)cap ? (int)cap : (int)count;
        int want = 0;
        for (int s = 0; s < steps; ++s) {
            const long after = a->steps + s + 1;
            smp[s] = (uint8_t)(after % a->every == 0 && (np || nf));
            if (smp[s]) {
                at[want++] = after;
            }
        }
        int rows = 0;
        rc = fl_gpu_run(a->gpu, &a->m, a->steps, steps, smp, rec, &rows, err, n);
        for (int r = 0; rc == 0 && r < rows && r < want; ++r) {
            const float *row = rec + (size_t)r * stride;
            for (size_t k = 0; k < 4 * np; ++k) {
                pv[k] = row[k];
            }
            for (size_t k = 0; k < 3 * nf; ++k) {
                fv[k] = row[4 * np + k];
            }
            append_sample(a, at[r], pv, fv);
        }
        a->steps += steps;
        count -= steps;
    }
    a->synced = 0;
    free(rec);
    free(smp);
    free(pv);
    free(at);
    return rc;
}

static int fl_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Fl *a = (Fl *)st;
    (void)w;
    if (a->fail[0]) {
        snprintf(err, n, "%s", a->fail);
        return -1;
    }
    const double end = t + dt;
    const long target = (long)floor(end / a->m.units.dt * (1.0 + 1e-12) + 1e-9);
    const long count = target - a->steps;
    if (count <= 0) {
        return 0;
    }
    const int rc = a->gpu ? gpu_steps(a, count, err, n) : cpu_steps(a, count);
    a->mac_fresh = 0;
    if (rc != 0) {
        if (!err[0]) {
            snprintf(err, n, "out of memory");
        }
        return -1;
    }
    if (fetch_mac(a) != 0) {
        snprintf(err, n, "GPU read failed");
        return -1;
    }
    budget_advance(a);
    const double ma = a->umax_lat / sqrt(FL_CS2);
    if (!(ma <= a->cfg.mach_limit)) {
        snprintf(a->fail, sizeof a->fail,
                 "fluid: the flow became unstable at t = %.6g s: lattice Mach number %.3g "
                 "(%.4g m/s) is above mach_limit %.3g; lower mach, raise velocity_scale, refine "
                 "the cells or use a turbulence model",
                 (double)a->steps * a->m.units.dt, ma, a->umax_lat * vel_scale(a),
                 a->cfg.mach_limit);
        snprintf(err, n, "%s", a->fail);
        return -1;
    }
    return write_fields(a);
}

/* ------------------------------------------------------------------ checkpoints
 * Blob (doubles): a header, the latest distributions and macroscopic values, then the series
 * (times, probes, forces). */

static size_t series_doubles(const Fl *a, size_t count) {
    return count * (1u + 4u * (size_t)a->cfg.nprobe + 3u * (size_t)a->cfg.nforce);
}

static int fl_checkpoint(void *st, void **blob, size_t *size) {
    Fl *a = (Fl *)st;
    if (pull_state(a) != 0) {
        return -1;
    }
    const size_t nf = (size_t)a->m.q * a->m.ncell, nm = (size_t)FL_MAC * a->m.ncell;
    const size_t total = BLOB_HEAD + nf + nm + series_doubles(a, a->nser);
    double *b = (double *)calloc(total, sizeof(double));
    if (!b) {
        return -1;
    }
    b[0] = BLOB_VERSION;
    b[1] = (double)a->m.ncell;
    b[2] = (double)a->m.q;
    b[3] = (double)a->steps;
    b[4] = (double)a->nser;
    b[5] = a->mass0;
    b[6] = a->mass_in;
    b[7] = a->e_in;
    b[8] = a->e_diss;
    b[9] = a->last_t;
    b[10] = a->last_pin;
    b[11] = a->last_diss;
    b[12] = a->last_mdot;
    b[13] = (double)a->have_last;
    b[14] = a->m.units.dt;
    b[15] = (double)a->cfg.nprobe;
    b[16] = (double)a->cfg.nforce;
    b[17] = a->gpu ? 1.0 : 0.0;
    double *p = b + BLOB_HEAD;
    memcpy(p, a->st.f[a->st.cur], nf * sizeof(double));
    p += nf;
    memcpy(p, a->st.mac[a->st.cur], nm * sizeof(double));
    p += nm;
    const size_t np = 4u * (size_t)a->cfg.nprobe, nfo = 3u * (size_t)a->cfg.nforce;
    memcpy(p, a->t_ser, a->nser * sizeof(double));
    p += a->nser;
    memcpy(p, a->p_ser, a->nser * np * sizeof(double));
    p += a->nser * np;
    memcpy(p, a->f_ser, a->nser * nfo * sizeof(double));
    *blob = b;
    *size = total * sizeof(double);
    return 0;
}

static int fl_restore(void *st, const void *blob, size_t size) {
    Fl *a = (Fl *)st;
    const unsigned char *src = (const unsigned char *)blob;
    double head[BLOB_HEAD];
    if (size < BLOB_HEAD * sizeof(double)) {
        return -1;
    }
    /* the blob may sit at any alignment: copy, never cast */
    memcpy(head, src, sizeof head);
    const size_t nf = (size_t)a->m.q * a->m.ncell, nm = (size_t)FL_MAC * a->m.ncell;
    if (head[0] != BLOB_VERSION || head[1] != (double)a->m.ncell || head[2] != (double)a->m.q ||
        head[14] != a->m.units.dt || head[15] != (double)a->cfg.nprobe ||
        head[16] != (double)a->cfg.nforce || !(head[4] >= 0.0) || head[4] > (double)size ||
        !(head[3] >= 0.0)) {
        return -1;
    }
    const size_t cnt = (size_t)head[4];
    if ((BLOB_HEAD + nf + nm + series_doubles(a, cnt)) * sizeof(double) != size) {
        return -1;
    }
    a->steps = (long)head[3];
    a->mass0 = head[5];
    a->mass_in = head[6];
    a->e_in = head[7];
    a->e_diss = head[8];
    a->last_t = head[9];
    a->last_pin = head[10];
    a->last_diss = head[11];
    a->last_mdot = head[12];
    a->have_last = head[13] != 0.0;
    const unsigned char *p = src + BLOB_HEAD * sizeof(double);
    a->st.cur = 0;
    memcpy(a->st.f[0], p, nf * sizeof(double));
    p += nf * sizeof(double);
    memcpy(a->st.mac[0], p, nm * sizeof(double));
    p += nm * sizeof(double);
    a->nser = 0;
    while (a->cap < cnt) {
        const size_t keep = a->nser;
        a->nser = a->cap;
        if (grow_series(a) != 0) {
            return -1;
        }
        a->nser = keep;
    }
    const size_t np = 4u * (size_t)a->cfg.nprobe, nfo = 3u * (size_t)a->cfg.nforce;
    memcpy(a->t_ser, p, cnt * sizeof(double));
    p += cnt * sizeof(double);
    memcpy(a->p_ser, p, cnt * np * sizeof(double));
    p += cnt * np * sizeof(double);
    memcpy(a->f_ser, p, cnt * nfo * sizeof(double));
    a->nser = cnt;
    a->dropped = 0;
    if (a->gpu) {
        if (fl_gpu_set_state(a->gpu, &a->m, &a->st) != 0) {
            return -1;
        }
        a->synced = 1;
    }
    a->mac_fresh = 0;
    a->fail[0] = 0;
    if (fetch_mac(a) != 0) {
        return -1;
    }
    budget_now(a);
    return write_fields(a);
}

static void fl_stats(void *st, HemModuleStats *o) {
    Fl *a = (Fl *)st;
    if (!a->have_model || fetch_mac(a) != 0) {
        return;
    }
    budget_now(a);
    o->energy_stored = a->ke;
    o->energy_in = a->e_in;
    o->energy_lost = a->e_diss;
    o->bytes = (double)(2u * (size_t)a->m.q + 2u * FL_MAC) * (double)a->m.ncell * sizeof(double);
    o->steps = a->steps;
}

/* ------------------------------------------------------------------ reports */

static void ref_box(const Fl *a, const FlForceDef *d, double lo[3], double hi[3]) {
    const FlSetup *s = a->setup;
    const HemGridSpec *g = &s->grid;
    int any = 0;
    for (int o = 0; o < s->nobj; ++o) {
        const int match = d->obj >= 0 ? o == d->obj
                          : d->mat[0] ? strcmp(d->mat, s->obj_mat[o]) == 0
                                      : 1;
        if (!match || !a->obj_wall[o]) {
            continue;
        }
        for (int k = 0; k < 3; ++k) {
            lo[k] = any ? fmin(lo[k], s->obj_lo[o][k]) : s->obj_lo[o][k];
            hi[k] = any ? fmax(hi[k], s->obj_hi[o][k]) : s->obj_hi[o][k];
        }
        any = 1;
    }
    for (int k = 0; k < 3; ++k) {
        const double rlo = g->origin[k], rhi = g->origin[k] + g->n[k] * g->cell[k];
        lo[k] = any ? fmax(lo[k], rlo) : rlo;
        hi[k] = any ? fmin(hi[k], rhi) : rhi;
    }
}

static void force_report(Fl *a, int k, FlForceReport *r) {
    const FlForceDef *d = &a->cfg.force[k];
    memset(r, 0, sizeof *r);
    snprintf(r->name, sizeof r->name, "%s", d->name);
    double lo[3], hi[3];
    ref_box(a, d, lo, hi);
    const int da = d->drag_axis, la = d->lift_axis;
    r->area = d->area > 0.0
                  ? d->area
                  : (hi[(da + 1) % 3] - lo[(da + 1) % 3]) * (hi[(da + 2) % 3] - lo[(da + 2) % 3]);
    r->length = d->length > 0.0 ? d->length : hi[la] - lo[la];
    r->velocity = d->velocity > 0.0 ? d->velocity : a->m.units.u_scale;
    const size_t nf = (size_t)a->cfg.nforce;
    if (a->nser == 0) {
        return;
    }
    const double *last = a->f_ser + 3 * ((a->nser - 1) * nf + (size_t)k);
    memcpy(r->force, last, sizeof r->force);
    size_t cnt = 0;
    for (size_t i = 0; i < a->nser; ++i) {
        if (a->t_ser[i] >= a->cfg.average_start) {
            for (int c = 0; c < 3; ++c) {
                r->mean[c] += a->f_ser[3 * (i * nf + (size_t)k) + (size_t)c];
            }
            ++cnt;
        }
    }
    for (int c = 0; c < 3 && cnt; ++c) {
        r->mean[c] /= (double)cnt;
    }
    const double qa = 0.5 * a->m.units.rho0 * r->velocity * r->velocity * r->area;
    if (qa > 0.0) {
        r->cd = r->mean[da] / qa;
        r->cl = r->mean[la] / qa;
        r->cd_now = r->force[da] / qa;
        r->cl_now = r->force[la] / qa;
    }
    /* Strouhal: upward crossings of the lift through its mean */
    double first = -1.0, lastc = -1.0, prev_t = 0.0, prev_v = 0.0;
    int ncross = 0, have_prev = 0;
    for (size_t i = 0; i < a->nser; ++i) {
        if (a->t_ser[i] < a->cfg.average_start) {
            continue;
        }
        const double v = a->f_ser[3 * (i * nf + (size_t)k) + (size_t)la] - r->mean[la];
        if (have_prev && prev_v < 0.0 && v >= 0.0) {
            const double tc = prev_t + (a->t_ser[i] - prev_t) * (-prev_v) / (v - prev_v);
            if (ncross == 0) {
                first = tc;
            }
            lastc = tc;
            ++ncross;
        }
        prev_t = a->t_ser[i];
        prev_v = v;
        have_prev = 1;
    }
    if (ncross >= 3 && lastc > first && r->velocity > 0.0) {
        const double period = (lastc - first) / (double)(ncross - 1);
        r->strouhal = r->length / (period * r->velocity);
        /* periodic: the mean over whole periods, between the first and last crossing */
        double m[3] = {0.0, 0.0, 0.0};
        size_t cm = 0;
        for (size_t i = 0; i < a->nser; ++i) {
            if (a->t_ser[i] >= first && a->t_ser[i] <= lastc) {
                for (int c = 0; c < 3; ++c) {
                    m[c] += a->f_ser[3 * (i * nf + (size_t)k) + (size_t)c];
                }
                ++cm;
            }
        }
        for (int c = 0; c < 3 && cm; ++c) {
            r->mean[c] = m[c] / (double)cm;
        }
        if (qa > 0.0 && cm) {
            r->cd = r->mean[da] / qa;
            r->cl = r->mean[la] / qa;
        }
    }
}

static void plane_report(Fl *a, int k, FlPlaneReport *r) {
    const FlPlaneDef *d = &a->cfg.plane[k];
    const FlModel *m = &a->m;
    const HemGridSpec *g = &a->setup->grid;
    const size_t n = m->ncell;
    memset(r, 0, sizeof *r);
    snprintf(r->name, sizeof r->name, "%s", d->name);
    const int ax = d->axis, b = (ax + 1) % 3, c = (ax + 2) % 3;
    double fi = floor((d->position - g->origin[ax]) / g->cell[ax]);
    fi = fi < 0.0 ? 0.0 : fi > (double)m->n[ax] - 1.0 ? (double)m->n[ax] - 1.0 : fi;
    const uint32_t layer = (uint32_t)fi;
    const double vs = vel_scale(a), ps = p_scale(a), da = m->units.dx * m->units.dx;
    double ps_sum = 0.0;
    for (uint32_t j = 0; j < m->n[c]; ++j) {
        for (uint32_t i = 0; i < m->n[b]; ++i) {
            uint32_t idx[3];
            idx[ax] = layer;
            idx[b] = i;
            idx[c] = j;
            const size_t q = idx[0] + (size_t)m->n[0] * (idx[1] + (size_t)m->n[1] * idx[2]);
            if (!is_fluid(a, q)) {
                continue;
            }
            const double u = a->mac[(size_t)(1 + ax) * n + q] * vs;
            r->flow += u * da;
            r->mass_flow += m->units.rho0 * (1.0 + a->mac[q]) * u * da;
            r->area += da;
            ps_sum += a->mac[q] * ps * da;
        }
    }
    if (r->area > 0.0) {
        r->mean_velocity = r->flow / r->area;
        r->mean_pressure = ps_sum / r->area;
    }
}

int fl_module_report(void *state, FlReport *out) {
    Fl *a = (Fl *)state;
    memset(out, 0, sizeof *out);
    if (!a || !a->have_model || fetch_mac(a) != 0) {
        return -1;
    }
    budget_now(a);
    const FlModel *m = &a->m;
    const size_t n = m->ncell;
    out->time = (double)a->steps * m->units.dt;
    out->dt = m->units.dt;
    out->steps = a->steps;
    out->dx = m->units.dx;
    out->tau = m->units.tau0;
    out->nu = (m->units.tau0 - 0.5) * FL_CS2 * m->units.dx * m->units.dx / m->units.dt;
    out->rho0 = m->units.rho0;
    out->p0 = m->units.p0;
    out->velocity_scale = m->units.u_scale;
    out->length_scale = m->units.l_scale;
    out->reynolds = out->nu > 0.0 ? m->units.u_scale * m->units.l_scale / out->nu : 0.0;
    out->mach_max = a->umax_lat / sqrt(FL_CS2);
    out->u_max = a->umax_lat * vel_scale(a);
    out->p_min = INFINITY;
    out->p_max = -INFINITY;
    for (size_t q = 0; q < n; ++q) {
        if (is_fluid(a, q)) {
            const double p = a->mac[q] * p_scale(a);
            out->p_min = fmin(out->p_min, p);
            out->p_max = fmax(out->p_max, p);
        }
    }
    out->mass = a->mass;
    out->mass_initial = a->mass0;
    out->mass_inflow = a->mass_in;
    out->kinetic_energy = a->ke;
    out->energy_in = a->e_in;
    out->dissipated = a->e_diss;
    out->power_in = a->pin;
    out->dissipation = a->diss;
    out->on_gpu = a->gpu != NULL;
    out->active = m->active;
    out->nforce = a->cfg.nforce;
    out->nplane = a->cfg.nplane;
    out->nprobe = a->cfg.nprobe;
    for (int k = 0; k < a->cfg.nforce; ++k) {
        force_report(a, k, &a->frep[k]);
    }
    for (int k = 0; k < a->cfg.nplane; ++k) {
        plane_report(a, k, &a->prep[k]);
    }
    out->force = a->frep;
    out->plane = a->prep;
    out->samples = a->nser;
    return 0;
}

int fl_module_probe_find(void *state, const char *name) {
    const Fl *a = (const Fl *)state;
    for (int i = 0; a && name && i < a->cfg.nprobe; ++i) {
        if (strcmp(a->cfg.probe[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

int fl_module_force_find(void *state, const char *name) {
    const Fl *a = (const Fl *)state;
    for (int i = 0; a && name && i < a->cfg.nforce; ++i) {
        if (strcmp(a->cfg.force[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

/* Series are stored sample after sample; a probe's or force's own series is strided, so
 * these return the start and the count, and callers step by the stride (4 nprobe, 3 nforce). */
const double *fl_module_probe_series(void *state, int probe, size_t *count) {
    const Fl *a = (const Fl *)state;
    if (!a || probe < 0 || probe >= a->cfg.nprobe || !a->p_ser) {
        *count = 0;
        return NULL;
    }
    *count = a->nser;
    return a->p_ser + 4 * (size_t)probe;
}

const double *fl_module_force_series(void *state, int force, size_t *count) {
    const Fl *a = (const Fl *)state;
    if (!a || force < 0 || force >= a->cfg.nforce || !a->f_ser) {
        *count = 0;
        return NULL;
    }
    *count = a->nser;
    return a->f_ser + 3 * (size_t)force;
}

const double *fl_module_sample_times(void *state, size_t *count) {
    const Fl *a = (const Fl *)state;
    *count = a ? a->nser : 0;
    return a ? a->t_ser : NULL;
}

int fl_module_value_at(void *state, const double p[3], double u[3], double *pressure) {
    Fl *a = (Fl *)state;
    u[0] = u[1] = u[2] = NAN;
    *pressure = NAN;
    if (!a || !a->have_model || fetch_mac(a) != 0) {
        return -1;
    }
    const HemGridSpec *g = &a->setup->grid;
    size_t idx[3];
    for (int k = 0; k < 3; ++k) {
        const double f = floor((p[k] - g->origin[k]) / g->cell[k]);
        if (!(f >= 0.0) || f >= (double)g->n[k]) {
            return -1;
        }
        idx[k] = (size_t)f;
    }
    const size_t n = a->m.ncell;
    const size_t q = idx[0] + (size_t)g->n[0] * (idx[1] + (size_t)g->n[1] * idx[2]);
    if (!is_fluid(a, q)) {
        return -1;
    }
    for (int k = 0; k < 3; ++k) {
        u[k] = a->mac[(size_t)(1 + k) * n + q] * vel_scale(a);
    }
    *pressure = a->mac[q] * p_scale(a);
    return 0;
}

const FlModel *fl_module_model(void *state) {
    const Fl *a = (const Fl *)state;
    return a && a->have_model ? &a->m : NULL;
}

const FlConfig *fl_module_config(void *state) {
    const Fl *a = (const Fl *)state;
    return a ? &a->cfg : NULL;
}

int fl_module_mac(void *state, double **mac) {
    Fl *a = (Fl *)state;
    *mac = NULL;
    if (!a || !a->have_model || fetch_mac(a) != 0) {
        return -1;
    }
    *mac = a->mac;
    return 0;
}

void *fl_world_module(HemWorld *w, int module, const char **name) {
    if (!w || module < 0 || module >= w->nmodules || w->module[module].cls.create != fl_create) {
        return NULL;
    }
    if (name) {
        *name = w->module[module].name;
    }
    return w->module[module].state;
}

const HemModuleClass hem_fluid_module = {HEM_MODULE_CLASS_HEADER, .name = "fluid",
                                         .create = fl_create,     .declare = fl_declare,
                                         .setup = fl_setup_cb,    .stable_dt = fl_stable,
                                         .advance = fl_advance,   .checkpoint = fl_checkpoint,
                                         .restore = fl_restore,   .stats = fl_stats,
                                         .destroy = fl_destroy};
