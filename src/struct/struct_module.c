/*
 * The structures module of the world engine: fields, the choice of CPU or GPU, probes,
 * checkpoints and the energy budget around the steppers in struct_wave.c / struct_gpu.c.
 *
 * Elastodynamics keeps its own fixed time step (the leapfrog scheme's stability limit) and
 * takes as many steps as fit in each window of the world; a step that would cross the window's
 * end waits for the next window, so its time lags the world's by less than one step.
 */
#include "struct/struct.h"

#include "hem/hem.h"
#include "world/world_internal.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GPU_AUTO_CELLS 32768u /* device "auto": the GPU from this many cells on */
#define BLOB_VERSION   1.0
#define BLOB_HEAD      16

typedef struct Series {
    double *x; /* 6 per sample: velocity, displacement */
    size_t count, cap;
} Series;

typedef struct Sm {
    SmSetup *setup; /* owned */
    SmConfig cfg;
    int have_cfg;
    SmModel m;
    int have_model;
    SmState st;
    SmGpu *gpu;
    int synced; /* the CPU state matches the GPU's */
    long steps;
    double e_in;
    double *amp_v_prev, *amp_s_prev; /* the sources' values of the step before */
    double *rec_prev;                /* GPU: the targets' values after the step before (3 each) */
    Series *ser;
    int dropped;
    int self, f_u, f_v, f_s, f_vm;
    HemWorld *w;
} Sm;

static int is_setup(const void *config) {
    const char *c = (const char *)config;
    return c[0] == 'S' && c[1] == 'T' && c[2] == 'R' && c[3] == 'U';
}

void *hem_struct_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                                char *err, size_t err_size) {
    return sm_prepare(s, p, g, err, err_size);
}

void hem_struct_release_config(void *config) {
    sm_setup_free((SmSetup *)config);
}

static void sm_destroy(void *state) {
    Sm *a = (Sm *)state;
    if (!a) {
        return;
    }
    sm_gpu_destroy(a->gpu);
    for (int i = 0; a->ser && i < a->cfg.nprobe; ++i) {
        free(a->ser[i].x);
    }
    free(a->ser);
    free(a->amp_v_prev);
    sm_state_free(&a->st);
    if (a->have_model) {
        sm_model_free(&a->m);
    }
    if (a->have_cfg) {
        sm_config_free(&a->cfg);
    }
    sm_setup_free(a->setup);
    free(a);
}

static int sm_create(HemWorld *w, int self, const void *config, void **state, char *err, size_t n) {
    if (!config) {
        snprintf(err, n, "no configuration");
        return -1;
    }
    Sm *a = (Sm *)calloc(1, sizeof *a);
    if (!a) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->w = w;
    a->self = self;
    if (is_setup(config)) {
        a->setup = sm_setup_copy((const SmSetup *)config);
    } else {
        a->setup = (SmSetup *)calloc(1, sizeof *a->setup);
        if (a->setup) {
            const size_t len = strlen((const char *)config);
            a->setup->json = (char *)malloc(len + 1);
            if (a->setup->json) {
                memcpy(a->setup->json, config, len + 1);
            } else {
                sm_setup_free(a->setup);
                a->setup = NULL;
            }
        }
    }
    if (!a->setup) {
        snprintf(err, n, "out of memory");
        sm_destroy(a);
        return -1;
    }
    if (sm_config_parse(a->setup, &a->cfg, err, n) != 0) {
        sm_destroy(a);
        return -1;
    }
    a->have_cfg = 1;
    *state = a;
    return 0;
}

static int sm_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Sm *a = (Sm *)st;
    a->f_u = hem_world_provide(w, self, "u", "m", HEM_LOC_CELL, 3);
    a->f_v = hem_world_provide(w, self, "v", "m/s", HEM_LOC_CELL, 3);
    a->f_s = hem_world_provide(w, self, "stress", "Pa", HEM_LOC_CELL, 6);
    a->f_vm = hem_world_provide(w, self, "von_mises", "Pa", HEM_LOC_CELL, 1);
    (void)err;
    (void)n;
    return a->f_u < 0 || a->f_v < 0 || a->f_s < 0 || a->f_vm < 0 ? -1 : 0;
}

static int pull_state(Sm *a) {
    if (!a->gpu || a->synced) {
        return 0;
    }
    if (sm_gpu_get_state(a->gpu, &a->m, &a->st) != 0) {
        return -1;
    }
    a->synced = 1;
    return 0;
}

static int write_fields(Sm *a) {
    if (pull_state(a) != 0) {
        return -1;
    }
    const size_t n = a->m.ncell;
    float *u = hem_world_field_data(a->w, a->f_u);
    float *v = hem_world_field_data(a->w, a->f_v);
    float *s = hem_world_field_data(a->w, a->f_s);
    float *vm = hem_world_field_data(a->w, a->f_vm);
    for (size_t q = 0; q < n; ++q) {
        double cu[3], cv[3], cs[6], von;
        sm_cell_values(&a->m, &a->st, q, cu, cv, cs, &von);
        for (int k = 0; k < 3; ++k) {
            if (u) {
                u[(size_t)k * n + q] = (float)cu[k];
            }
            if (v) {
                v[(size_t)k * n + q] = (float)cv[k];
            }
        }
        for (int k = 0; s && k < 6; ++k) {
            s[(size_t)k * n + q] = (float)cs[k];
        }
        if (vm) {
            vm[q] = (float)von;
        }
    }
    return 0;
}

static int start_gpu(Sm *a, char *err, size_t n) {
    sm_gpu_destroy(a->gpu);
    a->gpu = NULL;
    const int want = a->cfg.device == SM_DEVICE_GPU ||
                     (a->cfg.device == SM_DEVICE_AUTO && a->m.ncell >= GPU_AUTO_CELLS);
    if (!want) {
        return 0;
    }
    char e2[256] = "";
    a->gpu = sm_gpu_create(&a->m, &a->cfg, e2, sizeof e2);
    if (!a->gpu && a->cfg.device == SM_DEVICE_GPU) {
        snprintf(err, n, "device gpu: %s", e2);
        return -1;
    }
    if (!a->gpu) {
        HEM_INFO("struct: %s; running on the CPU", e2);
        return 0;
    }
    if (sm_gpu_set_state(a->gpu, &a->m, &a->st) != 0) {
        snprintf(err, n, "GPU upload failed");
        return -1;
    }
    a->synced = 1;
    return 0;
}

static int sm_setup_cb(void *st, HemWorld *w, char *err, size_t n) {
    Sm *a = (Sm *)st;
    HemFieldInfo fi;
    if (hem_world_field_info(w, a->f_u, &fi) != 0) {
        snprintf(err, n, "no displacement field");
        return -1;
    }
    double sc[3];
    hem_world_get_unit_scales(w, a->self, sc);
    if (sc[0] != 1.0 || sc[1] != 1.0 || sc[2] != 1.0) {
        snprintf(err, n, "structures work in SI units: leave 'units' out");
        return -1;
    }
    const HemGridSpec *g = hem_world_region_grid(w, fi.region);
    if (!a->setup->cell_mat) {
        SmSetup *s = sm_setup_from_json(a->setup->json, g, err, n);
        if (!s) {
            return -1;
        }
        sm_setup_free(a->setup);
        a->setup = s;
    } else {
        for (int k = 0; k < 3; ++k) {
            if (a->setup->grid.n[k] != g->n[k] ||
                fabs(a->setup->grid.cell[k] - g->cell[k]) > 1e-9 * g->cell[k]) {
                snprintf(err, n, "the prepared grid does not match the region's");
                return -1;
            }
        }
    }
    if (sm_model_init(&a->m, a->setup, &a->cfg, err, n) != 0) {
        return -1;
    }
    a->have_model = 1;
    if (sm_state_alloc(&a->st, &a->m) != 0) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    const size_t ns = (size_t)(a->cfg.nsrc ? a->cfg.nsrc : 1);
    a->amp_v_prev = (double *)calloc(2 * ns + 3 * (size_t)(a->m.ntarget + 1), sizeof(double));
    a->ser = (Series *)calloc(a->cfg.nprobe ? (size_t)a->cfg.nprobe : 1, sizeof(Series));
    if (!a->amp_v_prev || !a->ser) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->amp_s_prev = a->amp_v_prev + ns;
    a->rec_prev = a->amp_s_prev + ns;
    if (start_gpu(a, err, n) != 0) {
        return -1;
    }
    return write_fields(a);
}

static double sm_stable(void *st) {
    (void)st;
    return 0.0; /* the module sub-steps on its own fixed step */
}

static void append(Sm *a, int i, const double vel[3], const double disp[3]) {
    Series *s = &a->ser[i];
    if ((long)s->count >= a->cfg.max_samples) {
        if (!a->dropped) {
            HEM_WARN("struct: probe '%s' holds max_samples (%ld) samples; later ones are dropped",
                     a->cfg.probe[i].name, a->cfg.max_samples);
            a->dropped = 1;
        }
        return;
    }
    if (s->count == s->cap) {
        const size_t cap = s->cap ? 2 * s->cap : 1024;
        double *nx = (double *)realloc(s->x, 6 * cap * sizeof(double));
        if (!nx) {
            return;
        }
        s->x = nx;
        s->cap = cap;
    }
    memcpy(s->x + 6 * s->count, vel, 3 * sizeof(double));
    memcpy(s->x + 6 * s->count + 3, disp, 3 * sizeof(double));
    ++s->count;
}

static int cpu_steps(Sm *a, long count) {
    const SmModel *m = &a->m;
    const int ns = a->cfg.nsrc;
    double *amp = (double *)calloc(2 * (size_t)(ns ? ns : 1), sizeof(double));
    if (!amp) {
        return -1;
    }
    double *av = amp, *as = amp + (ns ? ns : 1);
    for (long s = 0; s < count; ++s) {
        const double tn = (double)a->steps * m->dt;
        sm_source_values(&a->cfg, tn, m->dt, av, as);
        sm_cpu_step(m, &a->st, av, a->amp_v_prev, as, a->amp_s_prev, &a->e_in);
        memcpy(a->amp_v_prev, av, (size_t)ns * sizeof(double));
        memcpy(a->amp_s_prev, as, (size_t)ns * sizeof(double));
        ++a->steps;
        for (int i = 0; i < a->cfg.nprobe; ++i) {
            double vel[3], disp[3];
            sm_probe_value(m, &a->st, i, vel, disp);
            append(a, i, vel, disp);
        }
    }
    free(amp);
    return 0;
}

/* The energy the sources put in over one GPU step, from the targets' values before (rec_prev)
 * and after (r) and the sources' values (exactly as sm_cpu_step counts it). */
static void gpu_work(Sm *a, const float *r, const double *av, const double *as) {
    const SmModel *m = &a->m;
    for (int t = 0; t < m->ntarget; ++t) {
        const SmTarget *tg = &m->target[t];
        double *prev = a->rec_prev + 3 * (size_t)t;
        const double now[3] = {r[3 * (size_t)t], r[3 * (size_t)t + 1], r[3 * (size_t)t + 2]};
        double inc[3] = {0.0, 0.0, 0.0}, before = 0.0;
        for (uint32_t c = 0; c < tg->count; ++c) {
            const SmContribution *k = &m->contrib[tg->first + c];
            if (tg->comp < 3) {
                inc[0] += k->w[0] * av[k->source];
                before += k->w[0] * a->amp_v_prev[k->source];
            } else {
                const double dM = as[k->source] - a->amp_s_prev[k->source];
                for (int q = 0; q < 3; ++q) {
                    inc[q] += k->w[q] * dM;
                }
            }
        }
        if (tg->comp < 3) {
            a->e_in += 0.5 * m->vol / m->irho[tg->comp][tg->index] * prev[0] * (inc[0] + before);
        } else if (tg->comp == 3) {
            /* 1/2 V inc . S (sigma^(n-1/2) + sigma^(n+1/2)): before is the last record */
            const double lam = m->lam[tg->index], mu = m->mu[tg->index];
            const double E = mu * (3.0 * lam + 2.0 * mu) / (lam + mu);
            const double nu = lam / (2.0 * (lam + mu));
            double w = 0.0;
            for (int q = 0; q < 3; ++q) {
                const double sum = prev[q] + now[q];
                const double oth =
                    prev[(q + 1) % 3] + now[(q + 1) % 3] + prev[(q + 2) % 3] + now[(q + 2) % 3];
                w += inc[q] * (sum - nu * oth) / E;
            }
            a->e_in += 0.5 * m->vol * w;
        } else {
            a->e_in += 0.5 * m->vol * inc[0] * (prev[0] + now[0]) / m->mue[tg->comp - 4][tg->index];
        }
        memcpy(prev, now, sizeof now);
    }
}

static int gpu_steps(Sm *a, long count, char *err, size_t n) {
    const SmModel *m = &a->m;
    const int ns = a->cfg.nsrc;
    const size_t nsz = (size_t)(ns ? ns : 1);
    const uint32_t cap = sm_gpu_steps_cap(a->gpu), stride = sm_gpu_stride(a->gpu);
    float *amp = (float *)calloc((size_t)cap * 2 * nsz, sizeof(float));
    double *av = (double *)calloc(2 * nsz * cap, sizeof(double));
    float *rec = (float *)calloc((size_t)cap * (stride ? stride : 1), sizeof(float));
    int rc = amp && av && rec ? 0 : -1;
    if (rc) {
        snprintf(err, n, "out of memory");
    }
    while (rc == 0 && count > 0) {
        const int steps = count > (long)cap ? (int)cap : (int)count;
        for (int s = 0; s < steps; ++s) {
            const double tn = (double)(a->steps + s) * m->dt;
            double *v = av + (size_t)s * 2 * nsz, *sv = v + nsz;
            sm_source_values(&a->cfg, tn, m->dt, v, sv);
            const double *sp = s > 0 ? sv - 2 * nsz : a->amp_s_prev;
            for (int k = 0; k < ns; ++k) {
                amp[((size_t)s * nsz + (size_t)k) * 2] = (float)v[k];
                amp[((size_t)s * nsz + (size_t)k) * 2 + 1] = (float)(sv[k] - sp[k]);
            }
        }
        rc = sm_gpu_run(a->gpu, m, steps, amp, rec, err, n);
        for (int s = 0; rc == 0 && s < steps; ++s) {
            const float *r = rec + (size_t)s * stride;
            const double *v = av + (size_t)s * 2 * nsz, *sv = v + nsz;
            for (int i = 0; i < a->cfg.nprobe; ++i) {
                const double vel[3] = {r[6 * i], r[6 * i + 1], r[6 * i + 2]};
                const double disp[3] = {r[6 * i + 3], r[6 * i + 4], r[6 * i + 5]};
                append(a, i, vel, disp);
            }
            gpu_work(a, r + 6 * (size_t)a->cfg.nprobe, v, sv);
            memcpy(a->amp_v_prev, v, (size_t)ns * sizeof(double));
            memcpy(a->amp_s_prev, sv, (size_t)ns * sizeof(double));
        }
        a->steps += steps;
        count -= steps;
    }
    a->synced = 0;
    free(amp);
    free(av);
    free(rec);
    return rc;
}

static int sm_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Sm *a = (Sm *)st;
    (void)w;
    const double end = t + dt;
    const long target = (long)floor(end / a->m.dt * (1.0 + 1e-12) + 1e-9);
    const long count = target - a->steps;
    if (count <= 0) {
        return 0;
    }
    const int rc = a->gpu ? gpu_steps(a, count, err, n) : cpu_steps(a, count);
    if (rc != 0) {
        if (!err[0]) {
            snprintf(err, n, "out of memory");
        }
        return -1;
    }
    if (write_fields(a) != 0) {
        snprintf(err, n, "GPU read failed");
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ checkpoints
 * Blob (doubles): a header, the state, the sources' last values, the targets' last records,
 * then each probe's sample count and samples. */

static size_t small_doubles(const Sm *a) {
    return 2 * (size_t)a->cfg.nsrc + 3 * (size_t)a->m.ntarget;
}

static size_t blob_doubles(const Sm *a) {
    size_t total = BLOB_HEAD + sm_state_doubles(&a->m) + small_doubles(a);
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        total += 1 + 6 * a->ser[i].count;
    }
    return total;
}

static int sm_checkpoint(void *st, void **blob, size_t *size) {
    Sm *a = (Sm *)st;
    if (pull_state(a) != 0) {
        return -1;
    }
    const size_t total = blob_doubles(a);
    double *b = (double *)calloc(total, sizeof(double));
    if (!b) {
        return -1;
    }
    b[0] = BLOB_VERSION;
    b[1] = (double)a->m.np;
    b[2] = (double)sm_state_doubles(&a->m);
    b[3] = (double)a->steps;
    b[4] = a->e_in;
    b[5] = a->m.dt;
    b[6] = (double)a->cfg.nprobe;
    b[7] = a->gpu ? 1.0 : 0.0;
    b[8] = (double)a->cfg.nsrc;
    b[9] = (double)a->m.ntarget;
    double *p = b + BLOB_HEAD;
    memcpy(p, a->st.v, sm_state_doubles(&a->m) * sizeof(double));
    p += sm_state_doubles(&a->m);
    memcpy(p, a->amp_v_prev, small_doubles(a) * sizeof(double));
    p += small_doubles(a);
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        const Series *s = &a->ser[i];
        *p++ = (double)s->count;
        memcpy(p, s->x, 6 * s->count * sizeof(double));
        p += 6 * s->count;
    }
    *blob = b;
    *size = total * sizeof(double);
    return 0;
}

static int sm_restore(void *st, const void *blob, size_t size) {
    Sm *a = (Sm *)st;
    const unsigned char *src = (const unsigned char *)blob;
    double head[BLOB_HEAD];
    if (size < BLOB_HEAD * sizeof(double)) {
        return -1;
    }
    memcpy(head, src, sizeof head);
    if (head[0] != BLOB_VERSION || head[1] != (double)a->m.np ||
        head[2] != (double)sm_state_doubles(&a->m) || head[5] != a->m.dt ||
        head[6] != (double)a->cfg.nprobe || head[7] != (a->gpu ? 1.0 : 0.0) ||
        head[8] != (double)a->cfg.nsrc || head[9] != (double)a->m.ntarget ||
        !hem_ckpt_count_ok(head[3], (double)LONG_MAX)) {
        return -1;
    }
    const size_t base = BLOB_HEAD + sm_state_doubles(&a->m) + small_doubles(a);
    size_t at = base;
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        double cnt;
        if ((at + 1) * sizeof(double) > size) {
            return -1;
        }
        memcpy(&cnt, src + at * sizeof(double), sizeof cnt);
        if (!(cnt >= 0.0) || cnt > (double)size || cnt != floor(cnt)) {
            return -1;
        }
        at += 1 + 6 * (size_t)cnt;
    }
    if (at * sizeof(double) != size) {
        return -1;
    }
    a->steps = (long)head[3];
    a->e_in = head[4];
    const unsigned char *p = src + BLOB_HEAD * sizeof(double);
    memcpy(a->st.v, p, sm_state_doubles(&a->m) * sizeof(double));
    p += sm_state_doubles(&a->m) * sizeof(double);
    memcpy(a->amp_v_prev, p, small_doubles(a) * sizeof(double));
    p += small_doubles(a) * sizeof(double);
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        Series *s = &a->ser[i];
        double cnt;
        memcpy(&cnt, p, sizeof cnt);
        p += sizeof(double);
        const size_t c = (size_t)cnt;
        if (c > s->cap) {
            double *nx = (double *)realloc(s->x, 6 * (c ? c : 1) * sizeof(double));
            if (!nx) {
                return -1;
            }
            s->x = nx;
            s->cap = c;
        }
        memcpy(s->x, p, 6 * c * sizeof(double));
        p += 6 * c * sizeof(double);
        s->count = c;
    }
    if (a->gpu) {
        if (sm_gpu_set_state(a->gpu, &a->m, &a->st) != 0) {
            return -1;
        }
        a->synced = 1;
    }
    return write_fields(a);
}

static void sm_stats(void *st, HemModuleStats *o) {
    Sm *a = (Sm *)st;
    if (!a->have_model || pull_state(a) != 0) {
        return;
    }
    o->energy_stored = sm_energy(&a->m, &a->st);
    o->energy_in = a->e_in;
    o->energy_lost = a->e_in - o->energy_stored;
    o->bytes = (double)sm_state_doubles(&a->m) * sizeof(double);
    o->steps = a->steps;
}

/* ------------------------------------------------------------------ reports */

int sm_module_report(void *state, SmReport *out) {
    Sm *a = (Sm *)state;
    memset(out, 0, sizeof *out);
    if (!a || !a->have_model || pull_state(a) != 0) {
        return -1;
    }
    out->analysis = a->cfg.analysis;
    out->time = (double)a->steps * a->m.dt;
    out->dt = a->m.dt;
    out->steps = a->steps;
    for (size_t q = 0; q < a->m.ncell; ++q) {
        double u[3], v[3], s[6], vm;
        sm_cell_values(&a->m, &a->st, q, u, v, s, &vm);
        out->u_max = fmax(out->u_max, sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]));
        out->v_max = fmax(out->v_max, sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
        out->vm_max = fmax(out->vm_max, vm);
    }
    out->energy_stored = sm_energy(&a->m, &a->st);
    out->energy_in = a->e_in;
    out->energy_lost = a->e_in - out->energy_stored;
    out->cp_max = a->m.cp_max;
    out->cs_min = a->m.cs_min;
    out->on_gpu = a->gpu != NULL;
    out->active = a->m.active;
    out->nprobe = a->cfg.nprobe;
    out->nsrc = a->cfg.nsrc;
    out->samples = a->cfg.nprobe ? a->ser[0].count : 0;
    return 0;
}

int sm_module_probe_find(void *state, const char *name) {
    const Sm *a = (const Sm *)state;
    for (int i = 0; a && name && i < a->cfg.nprobe; ++i) {
        if (strcmp(a->cfg.probe[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

const double *sm_module_probe_series(void *state, int probe, size_t *count, double *dt) {
    const Sm *a = (const Sm *)state;
    if (!a || !a->have_model || probe < 0 || probe >= a->cfg.nprobe) {
        *count = 0;
        return NULL;
    }
    *count = a->ser[probe].count;
    if (dt) {
        *dt = a->m.dt;
    }
    return a->ser[probe].x;
}

void *sm_world_module(HemWorld *w, int module, const char **name) {
    if (!w || module < 0 || module >= w->nmodules || w->module[module].cls.create != sm_create) {
        return NULL;
    }
    if (name) {
        *name = w->module[module].name;
    }
    return w->module[module].state;
}

const SmModel *sm_module_model(void *state) {
    const Sm *a = (const Sm *)state;
    return a && a->have_model ? &a->m : NULL;
}

const SmConfig *sm_module_config(void *state) {
    const Sm *a = (const Sm *)state;
    return a ? &a->cfg : NULL;
}

const HemModuleClass hem_struct_module = {HEM_MODULE_CLASS_HEADER, .name = "struct",
                                          .create = sm_create,     .declare = sm_declare,
                                          .setup = sm_setup_cb,    .stable_dt = sm_stable,
                                          .advance = sm_advance,   .checkpoint = sm_checkpoint,
                                          .restore = sm_restore,   .stats = sm_stats,
                                          .destroy = sm_destroy};
