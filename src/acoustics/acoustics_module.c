/*
 * The acoustics module of the world engine: fields, the temperature that sets the speed of
 * sound (from a coupling or the environment), the choice of CPU or GPU, probes and maps,
 * checkpoints and the energy budget around the steppers in acoustics_cpu.c / acoustics_gpu.c.
 *
 * The module keeps its own fixed time step (the leapfrog scheme's stability limit) and takes as
 * many steps as fit in each window of the world; a step that would cross the window's end
 * waits for the next window, so its time lags the world's by less than one step.
 */
#include "acoustics/acoustics.h"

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

static size_t grid_count(const HemGridSpec *g) {
    return (size_t)g->n[0] * g->n[1] * g->n[2];
}

typedef struct Series {
    double *p, *v; /* pressure; velocity (3 per sample) when recorded */
    size_t count, cap;
} Series;

typedef struct Ac {
    AcSetup *setup; /* owned */
    AcConfig cfg;
    int have_cfg;
    AcModel m;
    int have_model;
    AcState st;
    AcGpu *gpu;
    int synced; /* the CPU state matches the GPU's */
    long steps;
    double e_in;
    double *temp, *temp_eval; /* K per cell: now, and where the properties were evaluated */
    double *acc;              /* sums: p^2 dt [n], monitors [M]; compensations after (GPU) */
    size_t nacc;              /* n + M */
    double t_rms;             /* time accumulated in the p_rms map */
    double *t_mon;            /* per monitor */
    double *amp_p_prev;       /* the pressure sources' values of the step before */
    double *rec_prev;         /* GPU: the targets' recorded values of the step before */
    Series *ser;
    int dropped;
    int self, f_p, f_v, f_rms, f_spl, f_temp;
    HemWorld *w;
    char fail[256];
} Ac;

static int is_setup(const void *config) {
    const char *c = (const char *)config;
    return c[0] == 'A' && c[1] == 'C' && c[2] == 'O' && c[3] == 'U';
}

void *hem_acoustics_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                                   char *err, size_t err_size) {
    return ac_prepare(s, p, g, err, err_size);
}

void hem_acoustics_release_config(void *config) {
    ac_setup_free((AcSetup *)config);
}

static void ac_destroy(void *state) {
    Ac *a = (Ac *)state;
    if (!a) {
        return;
    }
    ac_gpu_destroy(a->gpu);
    for (int i = 0; a->ser && i < a->cfg.nprobe; ++i) {
        free(a->ser[i].p);
        free(a->ser[i].v);
    }
    free(a->ser);
    ac_state_free(&a->st);
    if (a->have_model) {
        ac_model_free(&a->m);
    }
    if (a->have_cfg) {
        ac_config_free(&a->cfg);
    }
    ac_setup_free(a->setup);
    free(a->temp);
    free(a->acc);
    free(a);
}

static int ac_create(HemWorld *w, int self, const void *config, void **state, char *err, size_t n) {
    if (!config) {
        snprintf(err, n, "no configuration");
        return -1;
    }
    Ac *a = (Ac *)calloc(1, sizeof *a);
    if (!a) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->w = w;
    a->self = self;
    a->f_temp = -1;
    if (is_setup(config)) {
        a->setup = ac_setup_copy((const AcSetup *)config);
    } else {
        /* options only: the grid comes at setup, from the region */
        a->setup = (AcSetup *)calloc(1, sizeof *a->setup);
        if (a->setup) {
            const size_t len = strlen((const char *)config);
            a->setup->json = (char *)malloc(len + 1);
            if (a->setup->json) {
                memcpy(a->setup->json, config, len + 1);
            } else {
                ac_setup_free(a->setup);
                a->setup = NULL;
            }
        }
    }
    if (!a->setup) {
        snprintf(err, n, "out of memory");
        ac_destroy(a);
        return -1;
    }
    if (ac_config_parse(a->setup, &a->cfg, err, n) != 0) {
        ac_destroy(a);
        return -1;
    }
    a->have_cfg = 1;
    *state = a;
    return 0;
}

static int ac_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Ac *a = (Ac *)st;
    a->f_p = hem_world_provide(w, self, "p", "Pa", HEM_LOC_CELL, 1);
    a->f_v = hem_world_provide(w, self, "v", "m/s", HEM_LOC_CELL, 3);
    a->f_rms = hem_world_provide(w, self, "p_rms", "Pa", HEM_LOC_CELL, 1);
    a->f_spl = hem_world_provide(w, self, "spl", "1", HEM_LOC_CELL, 1);
    if (a->cfg.temp_source == AC_TEMP_COUPLING || a->cfg.temp_source == AC_TEMP_ENVIRONMENT) {
        a->f_temp = hem_world_require(w, self, "temperature", "K", HEM_LOC_CELL, 1);
        if (a->f_temp < 0) {
            snprintf(err, n, "cannot require temperature");
            return -1;
        }
    }
    (void)err;
    (void)n;
    return a->f_p < 0 || a->f_v < 0 || a->f_rms < 0 || a->f_spl < 0 ? -1 : 0;
}

/* Monitor accumulator layout (the GPU's): spl one per cell, dft two per frequency per cell. */
static size_t mon_values(const Ac *a, int i) {
    const AcMonitorDef *d = &a->cfg.mon[i];
    return a->m.mon_count[i] * (d->dft ? 2u * (size_t)d->nfreq : 1u);
}

static size_t mon_offset(const Ac *a, int i) {
    size_t off = 0;
    for (int j = 0; j < i; ++j) {
        off += mon_values(a, j);
    }
    return off;
}

static int pull_state(Ac *a) {
    if (!a->gpu || a->synced) {
        return 0;
    }
    if (ac_gpu_get_state(a->gpu, &a->m, &a->st) != 0) {
        return -1;
    }
    a->synced = 1;
    return 0;
}

/* The sums (p^2 dt, monitors) as doubles: the GPU's float sums minus their compensations. */
static int pull_acc(Ac *a, double *out) {
    if (!a->gpu) {
        memcpy(out, a->acc, a->nacc * sizeof(double));
        return 0;
    }
    float *raw = (float *)malloc(2 * (a->nacc ? a->nacc : 1) * sizeof(float));
    if (!raw || ac_gpu_get_acc_raw(a->gpu, &a->m, raw) != 0) {
        free(raw);
        return -1;
    }
    for (size_t i = 0; i < a->nacc; ++i) {
        out[i] = (double)raw[i] - (double)raw[a->nacc + i];
    }
    free(raw);
    return 0;
}

static int write_fields(Ac *a) {
    if (pull_state(a) != 0) {
        return -1;
    }
    const size_t n = a->m.ncell;
    float *p = hem_world_field_data(a->w, a->f_p);
    float *v = hem_world_field_data(a->w, a->f_v);
    float *rms = hem_world_field_data(a->w, a->f_rms);
    float *spl = hem_world_field_data(a->w, a->f_spl);
    double *acc = (double *)malloc((a->nacc ? a->nacc : 1) * sizeof(double));
    if (!acc || pull_acc(a, acc) != 0) {
        free(acc);
        return -1;
    }
    for (size_t q = 0; q < n; ++q) {
        const int med = a->m.cell_medium[q] >= 0;
        if (p) {
            p[q] = med ? (float)a->st.p[q] : 0.0f;
        }
        if (v) {
            double c[3] = {0.0, 0.0, 0.0};
            if (med) {
                ac_cell_velocity(&a->m, a->st.v, q, c);
            }
            for (int k = 0; k < 3; ++k) {
                v[(size_t)k * n + q] = (float)c[k];
            }
        }
        const double pr = a->t_rms > 0.0 && med ? sqrt(fmax(acc[q], 0.0) / a->t_rms) : 0.0;
        if (rms) {
            rms[q] = (float)pr;
        }
        if (spl) {
            spl[q] = pr > 0.0 ? (float)fmax(20.0 * log10(pr / AC_P_REF), -200.0) : -200.0f;
        }
    }
    free(acc);
    return 0;
}

/* The temperature field into a->temp (medium cells; others 0). */
static void read_temperature(Ac *a) {
    const float *t = a->f_temp >= 0 ? hem_world_field_data(a->w, a->f_temp) : NULL;
    for (size_t q = 0; q < a->m.ncell; ++q) {
        a->temp[q] = t && a->m.cell_medium[q] >= 0 && t[q] > 0.0f ? (double)t[q] : 0.0;
    }
}

static int start_gpu(Ac *a, char *err, size_t n) {
    ac_gpu_destroy(a->gpu);
    a->gpu = NULL;
    const int want = a->cfg.device == AC_DEVICE_GPU ||
                     (a->cfg.device == AC_DEVICE_AUTO && a->m.ncell >= GPU_AUTO_CELLS);
    if (!want) {
        return 0;
    }
    char e2[256] = "";
    a->gpu = ac_gpu_create(&a->m, &a->cfg, e2, sizeof e2);
    if (!a->gpu && a->cfg.device == AC_DEVICE_GPU) {
        snprintf(err, n, "device gpu: %s", e2);
        return -1;
    }
    if (!a->gpu) {
        HEM_INFO("acoustics: %s; running on the CPU", e2);
        return 0;
    }
    float *zero = (float *)calloc(2 * (a->nacc ? a->nacc : 1), sizeof(float));
    const int rc = !zero || ac_gpu_set_state(a->gpu, &a->m, &a->st) != 0 ||
                   ac_gpu_set_acc_raw(a->gpu, &a->m, zero) != 0;
    free(zero);
    if (rc) {
        snprintf(err, n, "GPU upload failed");
        return -1;
    }
    a->synced = 1;
    return 0;
}

static int ac_setup_cb(void *st, HemWorld *w, char *err, size_t n) {
    Ac *a = (Ac *)st;
    HemFieldInfo fi;
    if (hem_world_field_info(w, a->f_p, &fi) != 0) {
        snprintf(err, n, "no pressure field");
        return -1;
    }
    double sc[3];
    hem_world_get_unit_scales(w, a->self, sc);
    if (sc[0] != 1.0 || sc[1] != 1.0 || sc[2] != 1.0) {
        snprintf(err, n, "acoustics works in SI units: leave 'units' out");
        return -1;
    }
    const HemGridSpec *g = hem_world_region_grid(w, fi.region);
    if (!a->setup->cell_mat) {
        AcSetup *s = ac_setup_from_json(a->setup->json, g, err, n);
        if (!s) {
            return -1;
        }
        ac_setup_free(a->setup);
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
    const size_t nc = grid_count(g);
    a->temp = (double *)calloc(2 * (nc ? nc : 1), sizeof(double));
    if (!a->temp) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->temp_eval = a->temp + (nc ? nc : 1);
    /* an environment temperature is in its field already; a coupled one comes later */
    const float *tf = a->f_temp >= 0 ? hem_world_field_data(w, a->f_temp) : NULL;
    for (size_t q = 0; tf && q < nc; ++q) {
        a->temp[q] = tf[q] > 0.0f ? (double)tf[q] : 0.0;
    }
    if (ac_model_init(&a->m, a->setup, &a->cfg, tf ? a->temp : NULL, err, n) != 0) {
        return -1;
    }
    a->have_model = 1;
    memcpy(a->temp_eval, a->m.temp, nc * sizeof(double));
    if (ac_state_alloc(&a->st, &a->m) != 0) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    size_t nm = 0;
    for (int i = 0; i < a->cfg.nmon; ++i) {
        nm += mon_values(a, i);
    }
    a->nacc = nc + nm;
    const size_t extra = (size_t)a->cfg.nmon + (size_t)a->cfg.nsrc + (size_t)a->m.ntarget;
    a->acc = (double *)calloc(2 * a->nacc + extra + 1, sizeof(double));
    a->ser = (Series *)calloc(a->cfg.nprobe ? (size_t)a->cfg.nprobe : 1, sizeof(Series));
    if (!a->acc || !a->ser) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->t_mon = a->acc + 2 * a->nacc;
    a->amp_p_prev = a->t_mon + a->cfg.nmon;
    a->rec_prev = a->amp_p_prev + a->cfg.nsrc;
    if (start_gpu(a, err, n) != 0) {
        return -1;
    }
    return write_fields(a);
}

static double ac_stable(void *st) {
    (void)st;
    return 0.0; /* the module sub-steps on its own fixed step */
}

static void append(Ac *a, int i, double p, const double *v) {
    Series *s = &a->ser[i];
    if ((long)s->count >= a->cfg.max_samples) {
        if (!a->dropped) {
            HEM_WARN("acoustics: probe '%s' holds max_samples (%ld) samples; later ones are "
                     "dropped",
                     a->cfg.probe[i].name, a->cfg.max_samples);
            a->dropped = 1;
        }
        return;
    }
    if (s->count == s->cap) {
        const size_t cap = s->cap ? 2 * s->cap : 1024;
        double *np = (double *)realloc(s->p, cap * sizeof(double));
        if (!np) {
            return;
        }
        s->p = np;
        if (a->cfg.probe[i].velocity) {
            double *nv = (double *)realloc(s->v, 3 * cap * sizeof(double));
            if (!nv) {
                return;
            }
            s->v = nv;
        }
        s->cap = cap;
    }
    s->p[s->count] = p;
    if (a->cfg.probe[i].velocity && v) {
        memcpy(s->v + 3 * s->count, v, 3 * sizeof(double));
    }
    ++s->count;
}

static int in_window(double t, double start, double end) {
    return t > start && (end <= 0.0 || t <= end);
}

/* Fourier table of step time t: (cos w t dt, -sin w t dt) for each frequency of each dft map. */
static void dft_row(const Ac *a, double t, double *row) {
    size_t k = 0;
    for (int i = 0; i < a->cfg.nmon; ++i) {
        const AcMonitorDef *d = &a->cfg.mon[i];
        for (int f = 0; d->dft && f < d->nfreq; ++f) {
            const double ph = 2.0 * 3.14159265358979323846 * d->freq[f] * t;
            row[2 * k] = cos(ph) * a->m.dt;
            row[2 * k + 1] = -sin(ph) * a->m.dt;
            ++k;
        }
    }
}

static size_t dft_entries(const Ac *a) {
    size_t k = 0;
    for (int i = 0; i < a->cfg.nmon; ++i) {
        k += a->cfg.mon[i].dft ? (size_t)a->cfg.mon[i].nfreq : 0u;
    }
    return k;
}

static int cpu_steps(Ac *a, long count) {
    const AcModel *m = &a->m;
    const int ns = a->cfg.nsrc;
    double *amp =
        (double *)calloc(2 * (size_t)(ns ? ns : 1) + 2 * dft_entries(a) + 2, sizeof(double));
    if (!amp) {
        return -1;
    }
    double *av = amp, *ap = amp + (ns ? ns : 1), *row = ap + (ns ? ns : 1);
    for (long s = 0; s < count; ++s) {
        const double tn = (double)a->steps * m->dt;
        ac_source_values(&a->cfg, tn, m->dt, av, ap);
        ac_cpu_step(m, &a->st, av, ap, a->amp_p_prev, &a->e_in);
        memcpy(a->amp_p_prev, ap, (size_t)ns * sizeof(double));
        ++a->steps;
        const double t1 = (double)a->steps * m->dt;
        for (int i = 0; i < a->cfg.nprobe; ++i) {
            double v[3] = {0.0, 0.0, 0.0};
            if (a->cfg.probe[i].velocity) {
                const AcProbePoint *pp = &m->probe[i];
                int best = 0;
                for (int c = 1; c < 8; ++c) {
                    best = pp->w[c] > pp->w[best] ? c : best;
                }
                ac_cell_velocity(m, a->st.v, pp->cell[best], v);
            }
            append(a, i, ac_probe_value(m, a->st.p, i), v);
        }
        if (t1 > a->cfg.spl_start) {
            for (size_t q = 0; q < m->ncell; ++q) {
                a->acc[q] += a->st.p[q] * a->st.p[q] * m->dt;
            }
            a->t_rms += m->dt;
        }
        dft_row(a, t1, row);
        size_t tab = 0;
        for (int i = 0; i < a->cfg.nmon; ++i) {
            const AcMonitorDef *d = &a->cfg.mon[i];
            const int nf = d->dft ? d->nfreq : 0;
            if (in_window(t1, d->start, d->end)) {
                double *sum = a->acc + m->ncell + mon_offset(a, i);
                const uint32_t *cells = m->mon_cell + m->mon_first[i];
                for (size_t k = 0; k < m->mon_count[i]; ++k) {
                    const double p = a->st.p[cells[k]];
                    if (nf == 0) {
                        sum[k] += p * p * m->dt;
                    }
                    for (int f = 0; f < nf; ++f) {
                        sum[2 * (k * (size_t)nf + (size_t)f)] += p * row[2 * (tab + (size_t)f)];
                        sum[2 * (k * (size_t)nf + (size_t)f) + 1] +=
                            p * row[2 * (tab + (size_t)f) + 1];
                    }
                }
                a->t_mon[i] += m->dt;
            }
            tab += (size_t)nf;
        }
    }
    free(amp);
    return 0;
}

static int gpu_steps(Ac *a, long count, char *err, size_t n) {
    const AcModel *m = &a->m;
    const int ns = a->cfg.nsrc;
    const uint32_t cap = ac_gpu_steps_cap(a->gpu), stride = ac_gpu_stride(a->gpu);
    const size_t ntab = dft_entries(a);
    float *amp = (float *)calloc((size_t)cap * 2 * (size_t)(ns ? ns : 1), sizeof(float));
    double *av = (double *)calloc(4 * (size_t)(ns ? ns : 1) * cap, sizeof(double));
    uint32_t *on = (uint32_t *)calloc(cap, sizeof(uint32_t));
    float *tab = (float *)calloc((size_t)cap * 2 * (ntab ? ntab : 1), sizeof(float));
    double *row = (double *)calloc(2 * (ntab ? ntab : 1), sizeof(double));
    float *rec = (float *)calloc((size_t)cap * (stride ? stride : 1), sizeof(float));
    int rc = amp && av && on && tab && row && rec ? 0 : -1;
    if (rc) {
        snprintf(err, n, "out of memory");
    }
    const size_t nsz = (size_t)(ns ? ns : 1);
    while (rc == 0 && count > 0) {
        const int steps = count > (long)cap ? (int)cap : (int)count;
        for (int s = 0; s < steps; ++s) {
            const double tn = (double)(a->steps + s) * m->dt, t1 = tn + m->dt;
            double *v = av + (size_t)s * 2 * nsz, *p = v + nsz;
            ac_source_values(&a->cfg, tn, m->dt, v, p);
            for (int k = 0; k < ns; ++k) {
                amp[((size_t)s * (size_t)ns + (size_t)k) * 2] = (float)v[k];
                amp[((size_t)s * (size_t)ns + (size_t)k) * 2 + 1] = (float)p[k];
            }
            on[s] = t1 > a->cfg.spl_start ? 1u : 0u;
            for (int i = 0; i < a->cfg.nmon; ++i) {
                on[s] |= in_window(t1, a->cfg.mon[i].start, a->cfg.mon[i].end) ? 2u << i : 0u;
            }
            dft_row(a, t1, row);
            for (size_t k = 0; k < 2 * ntab; ++k) {
                tab[(size_t)s * 2 * ntab + k] = (float)row[k];
            }
        }
        rc = ac_gpu_run(a->gpu, m, steps, amp, on, tab, count == steps, rec, err, n);
        for (int s = 0; rc == 0 && s < steps; ++s) {
            const float *r = rec + (size_t)s * stride;
            const double *v = av + (size_t)s * 2 * nsz, *p = v + nsz;
            for (int i = 0; i < a->cfg.nprobe; ++i) {
                const double vel[3] = {r[a->cfg.nprobe + 3 * i], r[a->cfg.nprobe + 3 * i + 1],
                                       r[a->cfg.nprobe + 3 * i + 2]};
                append(a, i, r[i], vel);
            }
            /* energy put in by soft sources, from the targets' values before and after */
            for (int t = 0; t < m->ntarget; ++t) {
                const AcTarget *tg = &m->target[t];
                const double now = r[4 * a->cfg.nprobe + t];
                if (!tg->hard) {
                    double sum = 0.0, prev = 0.0;
                    for (uint32_t c = 0; c < tg->count; ++c) {
                        const AcContribution *k = &m->contrib[tg->first + c];
                        sum += k->weight * (tg->face ? v[k->source] : p[k->source]);
                        prev += k->weight * a->amp_p_prev[k->source];
                    }
                    a->e_in += tg->face ? m->dt * m->vol * sum * 0.5 * (a->rec_prev[t] + now)
                                        : m->dt * m->vol * a->rec_prev[t] * 0.5 * (prev + sum);
                }
                a->rec_prev[t] = now;
            }
            memcpy(a->amp_p_prev, p, (size_t)ns * sizeof(double));
            if (on[s] & 1u) {
                a->t_rms += m->dt;
            }
            for (int i = 0; i < a->cfg.nmon; ++i) {
                a->t_mon[i] += (on[s] >> (i + 1)) & 1u ? m->dt : 0.0;
            }
        }
        a->steps += steps;
        count -= steps;
    }
    a->synced = 0;
    free(amp);
    free(av);
    free(on);
    free(tab);
    free(row);
    free(rec);
    return rc;
}

static int ac_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Ac *a = (Ac *)st;
    (void)w;
    if (a->fail[0]) {
        snprintf(err, n, "%s", a->fail);
        return -1;
    }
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

static int ac_accept(void *st, HemWorld *w, int field) {
    Ac *a = (Ac *)st;
    (void)w;
    if (field != a->f_temp || !a->have_model) {
        return 0;
    }
    read_temperature(a);
    double moved = 0.0;
    for (size_t q = 0; q < a->m.ncell; ++q) {
        if (a->m.cell_medium[q] >= 0) {
            const double was = a->temp_eval[q] > 0.0 ? a->temp_eval[q] : a->cfg.temperature;
            const double now = a->temp[q] > 0.0 ? a->temp[q] : a->cfg.temperature;
            moved = fmax(moved, fabs(now - was));
        }
    }
    if (moved == 0.0 || (a->steps > 0 && moved < a->cfg.property_update)) {
        return 0;
    }
    if (pull_state(a) != 0) {
        return -1;
    }
    char err[256] = "";
    ac_model_properties(&a->m, &a->cfg, a->temp);
    memcpy(a->temp_eval, a->m.temp, a->m.ncell * sizeof(double));
    if (a->steps == 0) {
        /* nothing has run: choose the time step for these temperatures */
        if (ac_model_retime(&a->m, &a->cfg, 0.0, 0.0, err, sizeof err) != 0) {
            snprintf(a->fail, sizeof a->fail, "%s", err);
            return -1;
        }
        return start_gpu(a, err, sizeof err) == 0 ? write_fields(a) : -1;
    }
    const double inv = sqrt(1.0 / (a->m.h[0] * a->m.h[0]) + 1.0 / (a->m.h[1] * a->m.h[1]) +
                            1.0 / (a->m.h[2] * a->m.h[2]));
    if (a->m.dt * a->m.c_max * inv > 1.0) {
        snprintf(a->fail, sizeof a->fail,
                 "the speed of sound rose to %.6g m/s, faster than the time step allows: raise "
                 "speed_margin",
                 a->m.c_max);
        return -1;
    }
    return a->gpu ? ac_gpu_upload_model(a->gpu, &a->m) : 0;
}

/* ------------------------------------------------------------------ checkpoints
 * Blob (doubles): a header, the state, the temperatures, the sums (and compensations), the
 * monitors' times, the sources' last values, the targets' last records, then each probe's
 * sample count and samples (velocity after pressure when recorded). */

static size_t blob_doubles(const Ac *a) {
    size_t total = BLOB_HEAD + ac_state_doubles(&a->m) + 2 * a->m.ncell + 2 * a->nacc +
                   (size_t)a->cfg.nmon + (size_t)a->cfg.nsrc + (size_t)a->m.ntarget;
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        total += 1 + a->ser[i].count * (a->cfg.probe[i].velocity ? 4u : 1u);
    }
    return total;
}

static int ac_checkpoint(void *st, void **blob, size_t *size) {
    Ac *a = (Ac *)st;
    if (pull_state(a) != 0) {
        return -1;
    }
    const size_t total = blob_doubles(a);
    double *b = (double *)calloc(total, sizeof(double));
    if (!b) {
        return -1;
    }
    b[0] = BLOB_VERSION;
    b[1] = (double)a->m.ncell;
    b[2] = (double)a->m.nface;
    b[3] = (double)a->steps;
    b[4] = a->e_in;
    b[5] = a->t_rms;
    b[6] = a->m.dt;
    b[7] = (double)a->cfg.nprobe;
    b[8] = a->gpu ? 1.0 : 0.0;
    b[9] = a->m.cpml_c_ref;
    double *p = b + BLOB_HEAD;
    memcpy(p, a->st.p, ac_state_doubles(&a->m) * sizeof(double));
    p += ac_state_doubles(&a->m);
    memcpy(p, a->temp, a->m.ncell * sizeof(double));
    memcpy(p + a->m.ncell, a->temp_eval, a->m.ncell * sizeof(double));
    p += 2 * a->m.ncell;
    if (a->gpu) {
        float *raw = (float *)malloc(2 * (a->nacc ? a->nacc : 1) * sizeof(float));
        if (!raw || ac_gpu_get_acc_raw(a->gpu, &a->m, raw) != 0) {
            free(raw);
            free(b);
            return -1;
        }
        for (size_t i = 0; i < 2 * a->nacc; ++i) {
            p[i] = raw[i];
        }
        free(raw);
    } else {
        memcpy(p, a->acc, a->nacc * sizeof(double));
    }
    p += 2 * a->nacc;
    memcpy(p, a->t_mon, ((size_t)a->cfg.nmon + a->cfg.nsrc + a->m.ntarget) * sizeof(double));
    p += (size_t)a->cfg.nmon + a->cfg.nsrc + a->m.ntarget;
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        const Series *s = &a->ser[i];
        *p++ = (double)s->count;
        memcpy(p, s->p, s->count * sizeof(double));
        p += s->count;
        if (a->cfg.probe[i].velocity) {
            memcpy(p, s->v, 3 * s->count * sizeof(double));
            p += 3 * s->count;
        }
    }
    *blob = b;
    *size = total * sizeof(double);
    return 0;
}

static int ac_restore(void *st, const void *blob, size_t size) {
    Ac *a = (Ac *)st;
    const unsigned char *src = (const unsigned char *)blob;
    double head[BLOB_HEAD];
    const size_t fixed = blob_doubles(a);
    if (size < BLOB_HEAD * sizeof(double)) {
        return -1;
    }
    /* the blob may sit at any alignment: copy, never cast */
    memcpy(head, src, sizeof head);
    if (head[0] != BLOB_VERSION || head[1] != (double)a->m.ncell || head[2] != (double)a->m.nface ||
        head[7] != (double)a->cfg.nprobe || head[8] != (a->gpu ? 1.0 : 0.0) || !(head[6] > 0.0) ||
        !hem_ckpt_count_ok(head[3], (double)LONG_MAX)) {
        return -1;
    }
    /* the series' lengths are in the blob: walk it to check the size first */
    size_t base = fixed;
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        base -= 1 + a->ser[i].count * (a->cfg.probe[i].velocity ? 4u : 1u);
    }
    size_t at = base, need = base;
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        double cnt;
        if ((at + 1) * sizeof(double) > size) {
            return -1;
        }
        memcpy(&cnt, src + at * sizeof(double), sizeof cnt);
        if (!(cnt >= 0.0) || cnt > (double)size) {
            return -1;
        }
        const size_t c = (size_t)cnt * (a->cfg.probe[i].velocity ? 4u : 1u);
        at += 1 + c;
        need += 1 + c;
    }
    if (need * sizeof(double) != size) {
        return -1;
    }
    char err[256];
    const int retime = head[6] != a->m.dt || head[9] != a->m.cpml_c_ref;
    a->steps = (long)head[3];
    a->e_in = head[4];
    a->t_rms = head[5];
    const unsigned char *p = src + BLOB_HEAD * sizeof(double);
    const size_t sd = ac_state_doubles(&a->m);
    memcpy(a->st.p, p, sd * sizeof(double));
    p += sd * sizeof(double);
    memcpy(a->temp, p, a->m.ncell * sizeof(double));
    memcpy(a->temp_eval, p + a->m.ncell * sizeof(double), a->m.ncell * sizeof(double));
    p += 2 * a->m.ncell * sizeof(double);
    memcpy(a->acc, p, 2 * a->nacc * sizeof(double));
    p += 2 * a->nacc * sizeof(double);
    const size_t small = (size_t)a->cfg.nmon + a->cfg.nsrc + a->m.ntarget;
    memcpy(a->t_mon, p, small * sizeof(double));
    p += small * sizeof(double);
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        Series *s = &a->ser[i];
        double cnt;
        memcpy(&cnt, p, sizeof cnt);
        p += sizeof(double);
        const size_t c = (size_t)cnt;
        const int vel = a->cfg.probe[i].velocity;
        if (c > s->cap) {
            double *np = (double *)realloc(s->p, (c ? c : 1) * sizeof(double));
            if (np) {
                s->p = np;
            }
            double *nv = vel ? (double *)realloc(s->v, 3 * (c ? c : 1) * sizeof(double)) : NULL;
            if (nv) {
                s->v = nv;
            }
            if (!np || (vel && !nv)) {
                return -1;
            }
            s->cap = c;
        }
        memcpy(s->p, p, c * sizeof(double));
        p += c * sizeof(double);
        if (vel) {
            memcpy(s->v, p, 3 * c * sizeof(double));
            p += 3 * c * sizeof(double);
        }
        s->count = c;
    }
    /* properties where they were evaluated, and the time step of the saved run */
    ac_model_properties(&a->m, &a->cfg, a->temp_eval);
    if (retime) {
        if (ac_model_retime(&a->m, &a->cfg, head[6], head[9], err, sizeof err) != 0 ||
            (a->gpu && start_gpu(a, err, sizeof err) != 0)) {
            return -1;
        }
    }
    if (a->gpu) {
        float *raw = (float *)malloc(2 * (a->nacc ? a->nacc : 1) * sizeof(float));
        int rc = raw ? 0 : -1;
        for (size_t i = 0; raw && i < 2 * a->nacc; ++i) {
            raw[i] = (float)a->acc[i];
        }
        rc = rc != 0 || ac_gpu_upload_model(a->gpu, &a->m) != 0 ||
                     ac_gpu_set_state(a->gpu, &a->m, &a->st) != 0 ||
                     ac_gpu_set_acc_raw(a->gpu, &a->m, raw) != 0
                 ? -1
                 : 0;
        free(raw);
        if (rc != 0) {
            return -1;
        }
        a->synced = 1;
    }
    a->fail[0] = 0;
    return write_fields(a);
}

static void ac_stats(void *st, HemModuleStats *o) {
    Ac *a = (Ac *)st;
    if (!a->have_model || pull_state(a) != 0) {
        return;
    }
    o->energy_stored = ac_energy(&a->m, &a->st);
    o->energy_in = a->e_in;
    o->energy_lost = a->e_in - o->energy_stored;
    o->bytes = (double)(ac_state_doubles(&a->m) + 8 * a->m.ncell) * sizeof(double);
    o->steps = a->steps;
}

/* ------------------------------------------------------------------ reports */

int ac_module_report(void *state, AcReport *out) {
    Ac *a = (Ac *)state;
    memset(out, 0, sizeof *out);
    if (!a || !a->have_model || pull_state(a) != 0) {
        return -1;
    }
    out->time = (double)a->steps * a->m.dt;
    out->dt = a->m.dt;
    out->steps = a->steps;
    out->p_min = out->c_min = out->temperature_min = INFINITY;
    out->p_max = out->c_max = out->temperature_max = -INFINITY;
    for (size_t q = 0; q < a->m.ncell; ++q) {
        if (a->m.cell_medium[q] < 0) {
            continue;
        }
        const double c = sqrt(a->m.kmod[q] / a->m.rho[q]);
        out->p_min = fmin(out->p_min, a->st.p[q]);
        out->p_max = fmax(out->p_max, a->st.p[q]);
        out->c_min = fmin(out->c_min, c);
        out->c_max = fmax(out->c_max, c);
        out->temperature_min = fmin(out->temperature_min, a->m.temp[q]);
        out->temperature_max = fmax(out->temperature_max, a->m.temp[q]);
    }
    out->energy_stored = ac_energy(&a->m, &a->st);
    out->energy_in = a->e_in;
    out->energy_lost = a->e_in - out->energy_stored;
    out->on_gpu = a->gpu != NULL;
    out->active = a->m.active;
    out->nprobe = a->cfg.nprobe;
    out->nmon = a->cfg.nmon;
    out->nsrc = a->cfg.nsrc;
    out->samples = a->cfg.nprobe ? a->ser[0].count : 0;
    return 0;
}

int ac_module_probe_find(void *state, const char *name) {
    const Ac *a = (const Ac *)state;
    for (int i = 0; a && name && i < a->cfg.nprobe; ++i) {
        if (strcmp(a->cfg.probe[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

const double *ac_module_probe_series(void *state, int probe, size_t *count, double *dt) {
    const Ac *a = (const Ac *)state;
    if (!a || !a->have_model || probe < 0 || probe >= a->cfg.nprobe) {
        *count = 0;
        return NULL;
    }
    *count = a->ser[probe].count;
    if (dt) {
        *dt = a->m.dt;
    }
    return a->ser[probe].p;
}

const double *ac_module_probe_velocity(void *state, int probe, size_t *count) {
    const Ac *a = (const Ac *)state;
    if (!a || probe < 0 || probe >= a->cfg.nprobe || !a->cfg.probe[probe].velocity) {
        *count = 0;
        return NULL;
    }
    *count = a->ser[probe].count;
    return a->ser[probe].v;
}

int ac_module_monitor(void *state, int monitor, double **values, size_t *count, uint32_t dims[3]) {
    Ac *a = (Ac *)state;
    *values = NULL;
    *count = 0;
    if (!a || !a->have_model || monitor < 0 || monitor >= a->cfg.nmon) {
        return -1;
    }
    const AcMonitorDef *d = &a->cfg.mon[monitor];
    if (d->volume) {
        memcpy(dims, a->m.n, 3 * sizeof(uint32_t));
    } else {
        dims[0] = a->m.n[(d->axis + 1) % 3];
        dims[1] = a->m.n[(d->axis + 2) % 3];
        dims[2] = 1;
    }
    double *acc = (double *)malloc((a->nacc ? a->nacc : 1) * sizeof(double));
    const size_t nv = mon_values(a, monitor);
    double *out = (double *)malloc((nv ? nv : 1) * sizeof(double));
    if (!acc || !out || pull_acc(a, acc) != 0) {
        free(acc);
        free(out);
        return -1;
    }
    const double *sum = acc + a->m.ncell + mon_offset(a, monitor);
    const double T = a->t_mon[monitor];
    for (size_t k = 0; k < nv; ++k) {
        if (d->dft) {
            out[k] = sum[k];
        } else {
            const double ms = T > 0.0 ? fmax(sum[k], 0.0) / T : 0.0;
            out[k] = ms > 0.0 ? fmax(10.0 * log10(ms / (AC_P_REF * AC_P_REF)), -200.0) : -200.0;
        }
    }
    free(acc);
    *values = out;
    *count = nv;
    return 0;
}

double ac_module_probe_at(void *state, const double p[3]) {
    Ac *a = (Ac *)state;
    if (!a || !a->have_model || pull_state(a) != 0) {
        return NAN;
    }
    const HemGridSpec *g = &a->setup->grid;
    size_t idx[3];
    for (int k = 0; k < 3; ++k) {
        const double f = floor((p[k] - g->origin[k]) / g->cell[k]);
        if (!(f >= 0.0) || f >= (double)g->n[k]) {
            return NAN;
        }
        idx[k] = (size_t)f;
    }
    const size_t q = idx[0] + (size_t)g->n[0] * (idx[1] + (size_t)g->n[1] * idx[2]);
    return a->m.cell_medium[q] >= 0 ? a->st.p[q] : NAN;
}

void *ac_world_module(HemWorld *w, int module, const char **name) {
    if (!w || module < 0 || module >= w->nmodules || w->module[module].cls.create != ac_create) {
        return NULL;
    }
    if (name) {
        *name = w->module[module].name;
    }
    return w->module[module].state;
}

const AcModel *ac_module_model(void *state) {
    const Ac *a = (const Ac *)state;
    return a && a->have_model ? &a->m : NULL;
}

const AcConfig *ac_module_config(void *state) {
    const Ac *a = (const Ac *)state;
    return a ? &a->cfg : NULL;
}

const HemModuleClass hem_acoustics_module = {
    HEM_MODULE_CLASS_HEADER, .name = "acoustics",  .create = ac_create,
    .declare = ac_declare,   .setup = ac_setup_cb, .stable_dt = ac_stable,
    .advance = ac_advance,   .accept = ac_accept,  .checkpoint = ac_checkpoint,
    .restore = ac_restore,   .stats = ac_stats,    .destroy = ac_destroy};
