/*
 * The heat module of the world engine: fields, couplings, the choice of CPU or GPU, property
 * updates, checkpoints and the energy budget around the steppers in heat_cpu.c / heat_gpu.c.
 */
#include "heat/heat.h"

#include "hem/hem.h"
#include "world/world_internal.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GPU_AUTO_CELLS 32768u /* device "auto": the GPU from this many cells on */
#define BLOB_VERSION   2.0

typedef struct Heat {
    HeatSetup *setup; /* owned */
    HeatConfig cfg;
    HeatModel m;
    int have_model;
    HeatGpu *gpu;                                        /* NULL: on the CPU */
    double *theta, *theta_eval, *acc, *acc_c, *enthalpy; /* enthalpy: phase change */
    float *scratch;                                      /* 2 n floats */
    double e_source;
    long steps;
    int stale; /* GPU: theta (and the enthalpy) are behind the GPU's until sync() */
    HeatStepStats last;
    int self, f_t, f_src;
    HemWorld *w;
} Heat;

static int is_setup(const void *config) {
    const char *c = (const char *)config;
    return c[0] == 'H' && c[1] == 'E' && c[2] == 'A' && c[3] == 'T';
}

void *hem_heat_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                              char *err, size_t err_size) {
    return heat_prepare(s, p, g, err, err_size);
}

void hem_heat_release_config(void *config) {
    heat_setup_free((HeatSetup *)config);
}

static void heat_destroy(void *st) {
    Heat *h = (Heat *)st;
    if (!h) {
        return;
    }
    heat_gpu_destroy(h->gpu);
    if (h->have_model) {
        heat_model_free(&h->m);
    }
    heat_setup_free(h->setup);
    free(h->theta);
    free(h->scratch);
    free(h);
}

static int heat_create(HemWorld *w, int self, const void *config, void **state, char *err,
                       size_t n) {
    if (!config) {
        snprintf(err, n, "no configuration");
        return -1;
    }
    Heat *h = (Heat *)calloc(1, sizeof *h);
    if (!h) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    h->w = w;
    h->self = self;
    h->f_src = -1;
    if (is_setup(config)) {
        h->setup = heat_setup_copy((const HeatSetup *)config);
    } else {
        /* options only: the geometry comes at setup, from the region's grid */
        h->setup = (HeatSetup *)calloc(1, sizeof *h->setup);
        const size_t len = strlen((const char *)config);
        if (h->setup) {
            h->setup->json = (char *)malloc(len + 1);
            if (h->setup->json) {
                memcpy(h->setup->json, config, len + 1);
            }
        }
        if (h->setup && !h->setup->json) {
            heat_setup_free(h->setup);
            h->setup = NULL;
        }
    }
    if (!h->setup) {
        snprintf(err, n, "out of memory");
        heat_destroy(h);
        return -1;
    }
    if (heat_config_parse(h->setup, &h->cfg, err, n) != 0) {
        heat_destroy(h);
        return -1;
    }
    *state = h;
    return 0;
}

static int heat_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Heat *h = (Heat *)st;
    h->f_t = hem_world_provide(w, self, "T", "K", HEM_LOC_CELL, 1);
    if (h->setup->external_source) {
        h->f_src = hem_world_require(w, self, "source", "W/m^3", HEM_LOC_CELL, 1);
    }
    (void)err;
    (void)n;
    return h->f_t < 0 || (h->setup->external_source && h->f_src < 0) ? -1 : 0;
}

static void write_field(Heat *h) {
    float *t = hem_world_field_data(h->w, h->f_t);
    for (size_t q = 0; t && q < h->m.ncell; ++q) {
        t[q] = (float)(h->m.t0 + h->theta[q]);
    }
}

/* GPU: read theta (and the enthalpy) back after steps that left them on the GPU, and publish
 * the temperature field. Everything that reads theta calls this first. */
static int sync(Heat *h) {
    if (!h->gpu || !h->stale) {
        return 0;
    }
    if (heat_gpu_get_theta(h->gpu, h->scratch) != 0) {
        return -1;
    }
    for (size_t q = 0; q < h->m.ncell; ++q) {
        h->theta[q] = h->scratch[q];
    }
    /* the enthalpy too, for the energy budget and checkpoints */
    if (h->m.lc && heat_gpu_get_enthalpy(h->gpu, h->scratch) == 0) {
        for (size_t q = 0; q < h->m.ncell; ++q) {
            h->enthalpy[q] = h->scratch[q];
        }
    }
    h->stale = 0;
    write_field(h);
    return 0;
}

/* The world reads T (a coupling, a view, a save): bring it up to date first. */
static int heat_provide(void *st, HemWorld *w, int field) {
    Heat *h = (Heat *)st;
    (void)w;
    return field == h->f_t ? sync(h) : 0;
}

static void set_power(Heat *h) {
    const float *src = h->f_src >= 0 ? hem_world_field_data(h->w, h->f_src) : NULL;
    for (size_t q = 0; q < h->m.ncell; ++q) {
        const double ext = src && h->m.cell_mat[q] >= 0 ? (double)src[q] * h->m.vol : 0.0;
        h->m.p[q] = h->m.p_static[q] + ext;
    }
}

static int heat_setup_cb(void *st, HemWorld *w, char *err, size_t n) {
    Heat *h = (Heat *)st;
    HemFieldInfo fi;
    if (hem_world_field_info(w, h->f_t, &fi) != 0) {
        snprintf(err, n, "no temperature field");
        return -1;
    }
    double sc[3];
    hem_world_get_unit_scales(w, h->self, sc);
    if (sc[0] != 1.0 || sc[1] != 1.0 || sc[2] != 1.0) {
        snprintf(err, n, "heat works in SI units: leave 'units' out");
        return -1;
    }
    const HemGridSpec *g = hem_world_region_grid(w, fi.region);
    if (!h->setup->cell_mat) {
        HeatSetup *s = heat_setup_from_json(h->setup->json, g, err, n);
        if (!s) {
            return -1;
        }
        heat_setup_free(h->setup);
        h->setup = s;
    } else {
        for (int a = 0; a < 3; ++a) {
            if (h->setup->grid.n[a] != g->n[a] ||
                fabs(h->setup->grid.cell[a] - g->cell[a]) > 1e-9 * g->cell[a]) {
                snprintf(err, n, "the prepared grid does not match the region's");
                return -1;
            }
        }
    }
    if (heat_model_init(&h->m, h->setup, &h->cfg, err, n) != 0) {
        return -1;
    }
    h->have_model = 1;
    const size_t nc = h->m.ncell ? h->m.ncell : 1;
    h->theta = (double *)calloc(5 * nc, sizeof(double));
    h->scratch = (float *)calloc(2 * nc, sizeof(float));
    if (!h->theta || !h->scratch) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    h->theta_eval = h->theta + nc;
    h->acc = h->theta_eval + nc;
    h->acc_c = h->acc + nc;
    h->enthalpy = h->acc_c + nc;
    set_power(h);
    if (h->m.lc && h->cfg.scheme == HEAT_STEADY && h->cfg.device == HEAT_DEVICE_GPU) {
        snprintf(err, n,
                 "a steady state with phase change runs on the CPU: use device cpu or auto");
        return -1;
    }
    const int want_gpu = !(h->m.lc && h->cfg.scheme == HEAT_STEADY) &&
                         (h->cfg.device == HEAT_DEVICE_GPU ||
                          (h->cfg.device == HEAT_DEVICE_AUTO && h->m.ncell >= GPU_AUTO_CELLS));
    if (want_gpu) {
        char e2[256] = "";
        h->gpu = heat_gpu_create(&h->m, e2, sizeof e2);
        if (!h->gpu && h->cfg.device == HEAT_DEVICE_GPU) {
            snprintf(err, n, "device gpu: %s", e2);
            return -1;
        }
        if (!h->gpu) {
            HEM_INFO("heat: %s; running on the CPU", e2);
        } else if (heat_gpu_upload_model(h->gpu, &h->m) != 0 ||
                   heat_gpu_set_state(h->gpu, h->scratch, h->scratch) != 0) {
            snprintf(err, n, "GPU upload failed");
            return -1;
        }
    }
    if (h->m.npatch > 0) {
        /* radiation exchange: the view factors, from rays cast where the module runs */
        const size_t total = (size_t)h->m.npatch * (size_t)h->m.rays;
        int32_t *hits = (int32_t *)malloc((total ? total : 1) * sizeof(int32_t));
        if (!hits) {
            snprintf(err, n, "out of memory for %zu rays", total);
            return -1;
        }
        int rc = h->gpu ? heat_gpu_cast_rays(h->gpu, &h->m, hits, err, n)
                        : heat_exchange_cast_cpu(&h->m, hits);
        if (rc == 0) {
            rc = heat_exchange_view_factors(&h->m, hits, err, n);
        }
        free(hits);
        if (rc != 0) {
            return -1;
        }
    }
    write_field(h);
    return 0;
}

static double heat_stable(void *st) {
    const Heat *h = (const Heat *)st;
    return h->cfg.scheme == HEAT_STEADY ? 0.0 : h->cfg.max_step;
}

/* Re-evaluate temperature-dependent properties once a cell has moved far enough. */
static int update_properties(Heat *h) {
    if (!h->m.varies || !(h->cfg.property_update > 0.0)) {
        return 0;
    }
    if (sync(h) != 0) {
        return -1;
    }
    double moved = 0.0;
    for (size_t q = 0; q < h->m.ncell; ++q) {
        moved = fmax(moved, fabs(h->theta[q] - h->theta_eval[q]));
    }
    if (moved < h->cfg.property_update) {
        return 0;
    }
    heat_model_coefficients(&h->m, h->theta);
    memcpy(h->theta_eval, h->theta, h->m.ncell * sizeof(double));
    return h->gpu ? heat_gpu_upload_model(h->gpu, &h->m) : 0;
}

/* One step of the stepper on its device; theta follows. */
static int one_step(Heat *h, double dt, char *err, size_t n) {
    int rc;
    if (h->gpu) {
        /* theta stays on the GPU until something reads it (sync) */
        rc = heat_gpu_step(h->gpu, &h->m, &h->cfg, dt, &h->e_source, &h->last, err, n);
        h->stale = 1;
    } else {
        rc = h->m.lc ? heat_cpu_step_enthalpy(&h->m, &h->cfg, h->theta, h->enthalpy, dt, h->acc,
                                              h->acc_c, &h->e_source, &h->last, err, n)
                     : heat_cpu_step(&h->m, &h->cfg, h->theta, dt, h->acc, h->acc_c, &h->e_source,
                                     &h->last, err, n);
    }
    return rc;
}

/* Radiation exchange: the enclosure's irradiation from the temperatures now. */
static int exchange(Heat *h, char *err, size_t n) {
    if (sync(h) != 0) {
        snprintf(err, n, "GPU read failed");
        return -1;
    }
    heat_exchange_update(&h->m, h->theta, 1000);
    if (h->gpu && heat_gpu_upload_model(h->gpu, &h->m) != 0) {
        snprintf(err, n, "GPU upload failed");
        return -1;
    }
    return 0;
}

static int heat_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Heat *h = (Heat *)st;
    (void)w;
    (void)t;
    if (update_properties(h) != 0) {
        snprintf(err, n, "GPU upload failed");
        return -1;
    }
    int rc = 0;
    if (h->m.npatch && h->cfg.scheme == HEAT_STEADY) {
        /* the steady state of an enclosure: solve, update the irradiation, again, until the
         * temperatures settle */
        double *prev = (double *)malloc((h->m.ncell ? h->m.ncell : 1) * sizeof(double));
        if (!prev) {
            snprintf(err, n, "out of memory");
            return -1;
        }
        int settled = 0;
        if (sync(h) != 0) {
            snprintf(err, n, "GPU read failed");
            rc = -1;
        }
        for (int it = 0; rc == 0 && it < h->cfg.newton_iterations; ++it) {
            memcpy(prev, h->theta, h->m.ncell * sizeof(double));
            rc = exchange(h, err, n);
            if (rc == 0) {
                rc = one_step(h, dt, err, n);
            }
            if (rc == 0 && sync(h) != 0) {
                snprintf(err, n, "GPU read failed");
                rc = -1;
            }
            double change = 0.0;
            for (size_t q = 0; q < h->m.ncell; ++q) {
                change = fmax(change, fabs(h->theta[q] - prev[q]));
            }
            if (rc == 0 && change <= h->cfg.newton_tolerance) {
                settled = 1;
                break;
            }
        }
        free(prev);
        if (rc == 0 && !settled) {
            h->last.converged = 0;
        }
    } else {
        if (h->m.npatch) {
            rc = exchange(h, err, n);
        }
        if (rc == 0) {
            rc = one_step(h, dt, err, n);
        }
    }
    if (rc != 0) {
        return -1;
    }
    if (!h->last.converged) {
        HEM_WARN("heat: the %s did not converge (relative residual %.3g after %d iterations)",
                 h->cfg.scheme == HEAT_STEADY ? "steady-state solve" : "implicit step",
                 h->last.rel_residual, h->last.iterations);
    }
    ++h->steps;
    if (h->stale) {
        hem_world_field_pending(h->w, h->f_t); /* published when read (heat_provide) */
    } else {
        write_field(h);
    }
    return 0;
}

static int heat_accept(void *st, HemWorld *w, int field) {
    Heat *h = (Heat *)st;
    (void)w;
    if (field != h->f_src) {
        return 0;
    }
    set_power(h);
    return h->gpu ? heat_gpu_upload_power(h->gpu, &h->m) : 0;
}

/* The boundary energy so far, per cell (CPU: the compensated sums; GPU: read back). */
static int boundary_energy(Heat *h, double *total) {
    *total = 0.0;
    if (sync(h) != 0) {
        return -1;
    }
    if (h->gpu) {
        if (heat_gpu_get_acc(h->gpu, h->scratch) != 0) {
            return -1;
        }
        for (size_t q = 0; q < h->m.ncell; ++q) {
            h->acc[q] = h->scratch[q];
            h->acc_c[q] = h->scratch[h->m.ncell + q];
        }
    }
    for (size_t q = 0; q < h->m.ncell; ++q) {
        *total += h->acc[q];
    }
    return 0;
}

/* Blob: 8 doubles of header, then theta, theta_eval, acc, acc_c and p (n doubles each). */
static int heat_checkpoint(void *st, void **blob, size_t *size) {
    Heat *h = (Heat *)st;
    const size_t nc = h->m.ncell;
    double eb = 0.0;
    if (boundary_energy(h, &eb) != 0) { /* syncs theta first */
        return -1;
    }
    const size_t bytes = (8 + 6 * nc) * sizeof(double);
    double *b = (double *)malloc(bytes);
    if (!b) {
        return -1;
    }
    memset(b, 0, 8 * sizeof(double));
    b[0] = BLOB_VERSION;
    b[1] = (double)nc;
    b[2] = h->e_source;
    b[3] = (double)h->steps;
    memcpy(b + 8, h->theta, nc * sizeof(double));
    memcpy(b + 8 + nc, h->theta_eval, nc * sizeof(double));
    memcpy(b + 8 + 2 * nc, h->acc, nc * sizeof(double));
    memcpy(b + 8 + 3 * nc, h->acc_c, nc * sizeof(double));
    memcpy(b + 8 + 4 * nc, h->m.p, nc * sizeof(double));
    memcpy(b + 8 + 5 * nc, h->enthalpy, nc * sizeof(double));
    *blob = b;
    *size = bytes;
    return 0;
}

static int heat_restore(void *st, const void *blob, size_t size) {
    Heat *h = (Heat *)st;
    const size_t nc = h->m.ncell;
    double head[8];
    if (size != (8 + 6 * nc) * sizeof(double)) {
        return -1;
    }
    /* the blob may sit at any alignment: copy, never cast */
    const unsigned char *p = (const unsigned char *)blob;
    memcpy(head, p, sizeof head);
    if (head[0] != BLOB_VERSION || head[1] != (double)nc ||
        !hem_ckpt_count_ok(head[3], (double)LONG_MAX)) {
        return -1;
    }
    h->e_source = head[2];
    h->steps = (long)head[3];
    h->stale = 0; /* the GPU's theta is replaced below */
    p += sizeof head;
    memcpy(h->theta, p, nc * sizeof(double));
    memcpy(h->theta_eval, p + nc * sizeof(double), nc * sizeof(double));
    memcpy(h->acc, p + 2 * nc * sizeof(double), nc * sizeof(double));
    memcpy(h->acc_c, p + 3 * nc * sizeof(double), nc * sizeof(double));
    memcpy(h->m.p, p + 4 * nc * sizeof(double), nc * sizeof(double));
    memcpy(h->enthalpy, p + 5 * nc * sizeof(double), nc * sizeof(double));
    if (h->m.varies && h->cfg.property_update > 0.0) {
        heat_model_coefficients(&h->m, h->theta_eval);
    }
    if (h->gpu) {
        /* the GPU state was float: these conversions give back exactly what was saved */
        float *f = (float *)malloc((nc ? nc : 1) * 3 * sizeof(float));
        if (!f) {
            return -1;
        }
        for (size_t q = 0; q < nc; ++q) {
            f[q] = (float)h->theta[q];
            f[nc + q] = (float)h->acc[q];
            f[2 * nc + q] = (float)h->acc_c[q];
        }
        const int rc = heat_gpu_upload_model(h->gpu, &h->m) != 0 ||
                               heat_gpu_set_state(h->gpu, f, f + nc) != 0 ||
                               (h->m.lc && heat_gpu_set_enthalpy_d(h->gpu, h->enthalpy, nc) != 0)
                           ? -1
                           : 0;
        free(f);
        if (rc != 0) {
            return -1;
        }
    }
    write_field(h);
    return 0;
}

static double stored_energy(const Heat *h) {
    double s = 0.0;
    for (size_t q = 0; q < h->m.ncell; ++q) {
        s += h->m.lc ? h->enthalpy[q] : h->m.cv[q] * h->theta[q];
    }
    return s;
}

static void heat_stats(void *st, HemModuleStats *o) {
    Heat *h = (Heat *)st;
    if (!h->have_model) {
        return;
    }
    double eb = 0.0;
    boundary_energy(h, &eb);
    o->energy_stored = stored_energy(h);
    o->energy_in = h->e_source;
    o->energy_lost = -eb;
    o->bytes = (double)h->m.ncell * (4 + 7 + 4) * sizeof(double);
    o->steps = h->steps;
}

int heat_module_report(void *state, HeatReport *out) {
    Heat *h = (Heat *)state;
    memset(out, 0, sizeof *out);
    if (!h || !h->have_model || sync(h) != 0) {
        return -1;
    }
    double *w = (double *)malloc((h->m.ncell ? h->m.ncell : 1) * 3 * sizeof(double));
    if (!w) {
        return -1;
    }
    double *net = w, *fb = w + h->m.ncell, *hr = fb + h->m.ncell;
    heat_cpu_net(&h->m, h->theta, 0.0, 1.0, net, fb, hr);
    out->t_min = INFINITY;
    out->t_max = -INFINITY;
    double sum = 0.0;
    for (size_t q = 0; q < h->m.ncell; ++q) {
        if (h->m.cell_mat[q] < 0) {
            continue;
        }
        const double T = h->m.t0 + h->theta[q];
        out->t_min = fmin(out->t_min, T);
        out->t_max = fmax(out->t_max, T);
        sum += T;
        out->power_source += h->m.p[q];
        out->power_boundary += fb[q];
    }
    free(w);
    out->active = h->m.active;
    out->t_mean = h->m.active ? sum / (double)h->m.active : 0.0;
    boundary_energy(h, &out->energy_boundary);
    out->energy_source = h->e_source;
    out->energy_stored = stored_energy(h);
    out->steps = h->steps;
    out->last = h->last;
    out->on_gpu = h->gpu != NULL;
    out->stable_dt = heat_model_stable_dt(&h->m, fmax(out->t_max, h->m.t0));
    out->liquid_fraction = NAN;
    if (h->m.lc) {
        double lv = 0.0, v = 0.0;
        for (size_t q = 0; q < h->m.ncell; ++q) {
            if (h->m.lc[q] > 0.0) {
                lv += heat_liquid_fraction(&h->m, q, h->theta[q]);
                v += 1.0;
            }
        }
        out->liquid_fraction = v > 0.0 ? lv / v : NAN;
    }
    return 0;
}

void *heat_world_module(HemWorld *w, int module, const char **name) {
    if (!w || module < 0 || module >= w->nmodules || w->module[module].cls.create != heat_create) {
        return NULL;
    }
    if (name) {
        *name = w->module[module].name;
    }
    return w->module[module].state;
}

double heat_module_probe(void *state, const double p[3]) {
    Heat *h = (Heat *)state;
    if (!h || !h->have_model || sync(h) != 0) {
        return NAN;
    }
    const HemGridSpec *g = &h->setup->grid;
    size_t idx[3];
    for (int a = 0; a < 3; ++a) {
        const double f = floor((p[a] - g->origin[a]) / g->cell[a]);
        if (!(f >= 0.0) || f >= (double)g->n[a]) {
            return NAN;
        }
        idx[a] = (size_t)f;
    }
    const size_t q = idx[0] + (size_t)g->n[0] * (idx[1] + (size_t)g->n[1] * idx[2]);
    return h->m.cell_mat[q] >= 0 ? h->m.t0 + h->theta[q] : NAN;
}

const HemModuleClass hem_heat_module = {
    HEM_MODULE_CLASS_HEADER,       .name = "heat",          .create = heat_create,
    .declare = heat_declare,       .setup = heat_setup_cb,  .stable_dt = heat_stable,
    .advance = heat_advance,       .accept = heat_accept,   .provide = heat_provide,
    .checkpoint = heat_checkpoint, .restore = heat_restore, .stats = heat_stats,
    .destroy = heat_destroy};
