/*
 * Linear acoustics on the GPU (shaders/acoustics.wgsl) in single precision, kernel for kernel
 * the CPU reference (acoustics_cpu.c). Steps are recorded in batches: the sources' values of
 * every step of a batch, the accumulation switches and the Fourier tables are uploaded once,
 * the kernels of all its steps are recorded into one command stream, and the probes' and
 * source targets' values come back in one read.
 */
#include "acoustics/acoustics.h"

#include "embed/acoustics_wgsl.h"
#include "gpu/gpu_context.h"
#include "numerics/gpu_num.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { K_VEL = 0, K_VSRC, K_SAVE, K_PRES, K_PSRC, K_REC, K_RMS, K_MON, K_N };

/* header words of the model buffer (shaders/acoustics.wgsl) */
enum {
    H_RHO = 0,
    H_KMOD,
    H_SIGMA,
    H_MEDIUM,
    H_CMAT,
    H_POLE,
    H_SLOT,
    H_CPML_C,
    H_CPML_F = 10,
    H_TARGET = 13,
    H_CONTRIB,
    H_AMP,
    H_PROBE,
    H_REC,
    H_FOFF,
    H_A_R = 21,
    H_A_PSI,
    H_B_PSI,
    H_B_XI,
    H_D_P2C,
    H_D_MON,
    H_D_MONC,
    H_D_CELL,
    H_D_OF,
    H_D_META,
    H_D_ON,
    H_D_TAB,
    H_NMONCELL,
    H_NTAB,
    H_WORDS = 40
};

struct AcGpu {
    HemGpu gpu;
    int have_gpu;
    HemGpuNum *num;
    int kernel;
    WGPUBuffer a, b, c, d;
    uint32_t hdr[H_WORDS];
    uint64_t a_len, b_len, c_len, d_len; /* floats */
    uint32_t steps_cap, stride, nsrc, ntab, nmon_acc;
    float *host; /* staging */
    size_t host_len;
};

const char *ac_gpu_adapter(const AcGpu *g) {
    return g ? g->gpu.adapter_name : "";
}

void ac_gpu_destroy(AcGpu *g) {
    if (!g) {
        return;
    }
    if (g->num) {
        WGPUBuffer bs[4] = {g->a, g->b, g->c, g->d};
        for (int i = 0; i < 4; ++i) {
            if (bs[i]) {
                hem_gpu_num_forget(g->num, bs[i]);
                wgpuBufferRelease(bs[i]);
            }
        }
        hem_gpu_num_destroy(g->num);
    }
    if (g->have_gpu) {
        hem_gpu_destroy(&g->gpu);
    }
    free(g->host);
    free(g);
}

static float u2f(uint32_t u) {
    float f;
    memcpy(&f, &u, 4);
    return f;
}

/* Accumulator floats of all monitors (spl: one per cell; dft: two per frequency per cell). */
static uint32_t monitor_values(const AcModel *m, const AcConfig *cfg) {
    uint64_t total = 0;
    for (int i = 0; i < m->nmon; ++i) {
        total += (uint64_t)m->mon_count[i] * (cfg && cfg->mon[i].dft ? 2u * cfg->mon[i].nfreq : 1u);
    }
    return (uint32_t)total;
}

static float *staging(AcGpu *g, size_t floats) {
    if (floats > g->host_len) {
        float *h = (float *)realloc(g->host, floats * sizeof(float));
        if (!h) {
            return NULL;
        }
        g->host = h;
        g->host_len = floats;
    }
    return g->host;
}

static int upload(AcGpu *g, WGPUBuffer buf, uint64_t at, const float *src, uint64_t count) {
    return count ? hem_gpu_num_upload(g->num, buf, at * 4u, src, count * 4u) : 0;
}

AcGpu *ac_gpu_create(const AcModel *m, const AcConfig *cfg, char *err, size_t err_size) {
    AcGpu *g = (AcGpu *)calloc(1, sizeof *g);
    if (!g) {
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    if (hem_gpu_create_instance(&g->gpu, &opt) != 0 ||
        hem_gpu_create_device(&g->gpu, &opt, NULL) != 0) {
        snprintf(err, err_size, "no GPU");
        hem_gpu_destroy(&g->gpu);
        free(g);
        return NULL;
    }
    g->have_gpu = 1;
    const uint64_t n = m->ncell, nf = m->nface;
    const uint32_t np = (uint32_t)m->npole;
    g->nsrc = cfg ? (uint32_t)cfg->nsrc : 0u;
    g->ntab = 0;
    for (int i = 0; cfg && i < cfg->nmon; ++i) {
        g->ntab += cfg->mon[i].dft ? (uint32_t)cfg->mon[i].nfreq : 0u;
    }
    g->nmon_acc = monitor_values(m, cfg);
    g->stride = 4u * (uint32_t)m->nprobe + (uint32_t)m->ntarget;
    /* steps per batch: up to 1024, with records and tables of at most 32 MB */
    const uint64_t per_step = (uint64_t)g->stride + 2u * g->nsrc + 2u * g->ntab + 1u;
    uint64_t cap = (8u << 20) / (per_step ? per_step : 1u);
    cap = cap > 1024u ? 1024u : cap < 1u ? 1u : cap;
    g->steps_cap = (uint32_t)cap;
    /* the model buffer */
    uint64_t off = H_WORDS;
    uint32_t *h = g->hdr;
    h[H_RHO] = (uint32_t)off;
    h[H_KMOD] = (uint32_t)(off += n);
    h[H_SIGMA] = (uint32_t)(off += n);
    h[H_MEDIUM] = (uint32_t)(off += n);
    h[H_CMAT] = (uint32_t)(off += n);
    h[H_POLE] = (uint32_t)(off += n);
    h[H_SLOT] = (uint32_t)(off += 3u * np * n);
    off += 4u * AC_MAX_SLOTS;
    for (int a = 0; a < 3; ++a) {
        h[H_CPML_C + a] = (uint32_t)off;
        off += m->has_cpml ? 3u * m->n[a] : 0u;
        h[H_CPML_F + a] = (uint32_t)off;
        off += m->has_cpml ? 3u * (m->n[a] + 1u) : 0u;
    }
    h[H_TARGET] = (uint32_t)off;
    h[H_CONTRIB] = (uint32_t)(off += 5u * (uint64_t)m->ntarget);
    h[H_AMP] = (uint32_t)(off += 2u * (uint64_t)m->ncontrib);
    h[H_PROBE] = (uint32_t)(off += (uint64_t)g->steps_cap * 2u * g->nsrc);
    h[H_REC] = (uint32_t)(off += 17u * (uint64_t)m->nprobe);
    off += (uint64_t)g->steps_cap * g->stride;
    g->c_len = off;
    for (int a = 0; a < 3; ++a) {
        h[H_FOFF + a] = (uint32_t)m->foff[a];
    }
    /* pressure and velocity states */
    h[H_A_R] = (uint32_t)(2u * n);
    h[H_A_PSI] = (uint32_t)(2u * n + np * n);
    g->a_len = 2u * n + np * n + (m->has_cpml ? 3u * n : 0u);
    h[H_B_PSI] = (uint32_t)nf;
    h[H_B_XI] = (uint32_t)(nf + (m->has_cpml ? nf : 0u));
    g->b_len = nf + (m->has_cpml ? nf : 0u) + (m->has_xi ? nf : 0u);
    /* accumulators */
    uint64_t d = 0;
    h[H_D_P2C] = (uint32_t)(d += n);
    h[H_D_MON] = (uint32_t)(d += n);
    h[H_D_MONC] = (uint32_t)(d += g->nmon_acc);
    h[H_D_CELL] = (uint32_t)(d += g->nmon_acc);
    h[H_D_OF] = (uint32_t)(d += m->nmon_cell);
    h[H_D_META] = (uint32_t)(d += m->nmon_cell);
    h[H_D_ON] = (uint32_t)(d += 4u * (uint64_t)m->nmon);
    h[H_D_TAB] = (uint32_t)(d += g->steps_cap);
    d += (uint64_t)g->steps_cap * 2u * g->ntab;
    g->d_len = d;
    h[H_NMONCELL] = (uint32_t)m->nmon_cell;
    h[H_NTAB] = g->ntab;
    const uint64_t biggest =
        g->c_len > g->a_len ? (g->c_len > g->b_len ? g->c_len : g->b_len) : g->a_len;
    const uint64_t big2 = biggest > g->d_len ? biggest : g->d_len;
    if (off > 0xFFFFFFF0u || d > 0xFFFFFFF0u ||
        (g->gpu.limits.maxStorageBufferBindingSize &&
         big2 * 4u > g->gpu.limits.maxStorageBufferBindingSize)) {
        snprintf(err, err_size, "the region needs %.0f MB per GPU buffer; the GPU allows %.0f MB",
                 (double)big2 * 4e-6, (double)g->gpu.limits.maxStorageBufferBindingSize / 1e6);
        ac_gpu_destroy(g);
        return NULL;
    }
    g->num = hem_gpu_num_create(&g->gpu, 1u << 12, err, err_size);
    if (!g->num) {
        ac_gpu_destroy(g);
        return NULL;
    }
    static const char *const entries[K_N] = {"ac_velocity", "ac_vsource", "ac_save",
                                             "ac_pressure", "ac_psource", "ac_record",
                                             "ac_acc_rms",  "ac_acc_mon"};
    g->kernel =
        hem_gpu_num_add_kernels(g->num, "acoustics", hem_embed_acoustics_wgsl, entries, K_N);
    g->a = hem_gpu_num_buffer(g->num, "ac-pressure", (g->a_len ? g->a_len : 1u) * 4u);
    g->b = hem_gpu_num_buffer(g->num, "ac-velocity", (g->b_len ? g->b_len : 1u) * 4u);
    g->c = hem_gpu_num_buffer(g->num, "ac-model", (g->c_len ? g->c_len : 1u) * 4u);
    g->d = hem_gpu_num_buffer(g->num, "ac-sums", (g->d_len ? g->d_len : 1u) * 4u);
    if (g->kernel < 0 || !g->a || !g->b || !g->c || !g->d) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "acoustics GPU set-up failed: %s", e ? e : "out of memory");
        ac_gpu_destroy(g);
        return NULL;
    }
    /* the static parts: header, slots, CPML, targets, contributions, probes, monitor tables */
    float *s = staging(g, H_WORDS);
    if (!s) {
        snprintf(err, err_size, "out of memory");
        ac_gpu_destroy(g);
        return NULL;
    }
    for (int i = 0; i < H_WORDS; ++i) {
        s[i] = u2f(h[i]);
    }
    int rc = upload(g, g->c, 0, s, H_WORDS);
    s = staging(g, 4u * AC_MAX_SLOTS);
    for (int i = 0; s && i < AC_MAX_SLOTS; ++i) {
        const AcBoundary *b = &m->slot[i];
        s[4 * i] = u2f(i < m->nslot && b->type == AC_BC_IMPEDANCE ? 1u : 0u);
        s[4 * i + 1] = (float)b->r;
        s[4 * i + 2] = (float)b->m;
        s[4 * i + 3] = (float)b->k;
    }
    rc |= s ? upload(g, g->c, h[H_SLOT], s, 4u * AC_MAX_SLOTS) : -1;
    for (int a = 0; m->has_cpml && a < 3; ++a) {
        const uint32_t na = m->n[a];
        s = staging(g, 3u * (na + 1u));
        for (uint32_t i = 0; s && i < 3u * na; ++i) {
            s[i] = (float)m->cpml_c[a][i];
        }
        rc |= s ? upload(g, g->c, h[H_CPML_C + a], s, 3u * na) : -1;
        for (uint32_t i = 0; s && i < 3u * (na + 1u); ++i) {
            s[i] = (float)m->cpml_f[a][i];
        }
        rc |= s ? upload(g, g->c, h[H_CPML_F + a], s, 3u * (na + 1u)) : -1;
    }
    s = staging(g, 5u * (size_t)m->ntarget + 2u * (size_t)m->ncontrib + 17u * (size_t)m->nprobe);
    if (s) {
        for (int t = 0; t < m->ntarget; ++t) {
            const AcTarget *tg = &m->target[t];
            s[5 * t] = u2f(tg->index);
            s[5 * t + 1] = u2f(tg->face);
            s[5 * t + 2] = u2f(tg->hard);
            s[5 * t + 3] = u2f(tg->first);
            s[5 * t + 4] = u2f(tg->count);
        }
        rc |= upload(g, g->c, h[H_TARGET], s, 5u * (uint64_t)m->ntarget);
        for (int k = 0; k < m->ncontrib; ++k) {
            s[2 * k] = u2f(m->contrib[k].source);
            s[2 * k + 1] = (float)m->contrib[k].weight;
        }
        rc |= upload(g, g->c, h[H_CONTRIB], s, 2u * (uint64_t)m->ncontrib);
        for (int p = 0; p < m->nprobe; ++p) {
            const AcProbePoint *pp = &m->probe[p];
            uint32_t best = pp->cell[0];
            double bw = -1.0;
            for (int c = 0; c < 8; ++c) {
                s[17 * p + c] = u2f(pp->cell[c]);
                s[17 * p + 8 + c] = (float)pp->w[c];
                if (pp->w[c] > bw) {
                    bw = pp->w[c];
                    best = pp->cell[c];
                }
            }
            s[17 * p + 16] = u2f(best);
        }
        rc |= upload(g, g->c, h[H_PROBE], s, 17u * (uint64_t)m->nprobe);
    } else {
        rc = -1;
    }
    /* monitors: cells, their monitor, and each monitor's first cell, accumulator, frequencies
     * and table entry */
    s = staging(g, 2u * m->nmon_cell + 4u * (size_t)m->nmon);
    if (s) {
        uint32_t acc = 0, tab = 0;
        for (int i = 0; i < m->nmon; ++i) {
            const uint32_t nfq = cfg && cfg->mon[i].dft ? (uint32_t)cfg->mon[i].nfreq : 0u;
            for (size_t k = 0; k < m->mon_count[i]; ++k) {
                const size_t at = m->mon_first[i] + k;
                s[at] = u2f(m->mon_cell[at]);
                s[m->nmon_cell + at] = u2f((uint32_t)i);
            }
            float *md = s + 2u * m->nmon_cell + 4u * (size_t)i;
            md[0] = u2f((uint32_t)m->mon_first[i]);
            md[1] = u2f(acc);
            md[2] = u2f(nfq);
            md[3] = u2f(tab);
            acc += (uint32_t)m->mon_count[i] * (nfq ? 2u * nfq : 1u);
            tab += nfq;
        }
        rc |= upload(g, g->d, h[H_D_CELL], s, 2u * (uint64_t)m->nmon_cell);
        rc |= upload(g, g->d, h[H_D_META], s + 2u * m->nmon_cell, 4u * (uint64_t)m->nmon);
    } else {
        rc = -1;
    }
    if (rc != 0 || ac_gpu_upload_model(g, m) != 0) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "acoustics GPU upload failed: %s", e ? e : "out of memory");
        ac_gpu_destroy(g);
        return NULL;
    }
    return g;
}

int ac_gpu_upload_model(AcGpu *g, const AcModel *m) {
    const size_t n = m->ncell, np = (size_t)m->npole;
    float *s = staging(g, (5 + 3 * np) * (n ? n : 1));
    if (!s) {
        return -1;
    }
    for (size_t q = 0; q < n; ++q) {
        s[q] = (float)m->rho[q];
        s[n + q] = (float)m->kmod[q];
        s[2 * n + q] = (float)m->sigma[q];
        s[3 * n + q] = u2f((uint32_t)m->cell_medium[q]);
        s[4 * n + q] = u2f((uint32_t)m->cell_mat[q]);
    }
    for (size_t i = 0; i < 3 * np * n; ++i) {
        s[5 * n + i] = (float)m->pole_eps[i]; /* eps, e, t are consecutive */
    }
    return upload(g, g->c, g->hdr[H_RHO], s, (5 + 3 * np) * n);
}

static void to_float(float *dst, const double *src, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        dst[i] = src ? (float)src[i] : 0.0f;
    }
}

static void to_double(double *dst, const float *src, size_t count) {
    for (size_t i = 0; dst && i < count; ++i) {
        dst[i] = src[i];
    }
}

int ac_gpu_set_state(AcGpu *g, const AcModel *m, const AcState *st) {
    const size_t n = m->ncell, nf = m->nface, np = (size_t)m->npole;
    float *s = staging(g, g->a_len > g->b_len ? g->a_len : g->b_len);
    if (!s) {
        return -1;
    }
    to_float(s, st->p, n);
    to_float(s + n, st->p_prev, n);
    to_float(s + 2 * n, st->r, np * n);
    if (m->has_cpml) {
        to_float(s + 2 * n + np * n, st->psi_p, 3 * n);
    }
    if (upload(g, g->a, 0, s, g->a_len) != 0) {
        return -1;
    }
    to_float(s, st->v, nf);
    if (m->has_cpml) {
        to_float(s + nf, st->psi_v, nf);
    }
    if (m->has_xi) {
        to_float(s + g->hdr[H_B_XI], st->xi, nf);
    }
    return upload(g, g->b, 0, s, g->b_len);
}

int ac_gpu_get_state(AcGpu *g, const AcModel *m, AcState *st) {
    const size_t n = m->ncell, nf = m->nface, np = (size_t)m->npole;
    float *s = staging(g, g->a_len > g->b_len ? g->a_len : g->b_len);
    if (!s || (g->a_len && hem_gpu_num_download(g->num, g->a, 0, s, g->a_len * 4u) != 0)) {
        return -1;
    }
    to_double(st->p, s, n);
    to_double(st->p_prev, s + n, n);
    to_double(st->r, s + 2 * n, np * n);
    if (m->has_cpml) {
        to_double(st->psi_p, s + 2 * n + np * n, 3 * n);
    }
    if (g->b_len && hem_gpu_num_download(g->num, g->b, 0, s, g->b_len * 4u) != 0) {
        return -1;
    }
    to_double(st->v, s, nf);
    if (m->has_cpml) {
        to_double(st->psi_v, s + nf, nf);
    }
    if (m->has_xi) {
        to_double(st->xi, s + g->hdr[H_B_XI], nf);
    }
    return 0;
}

size_t ac_gpu_acc_floats(const AcGpu *g, const AcModel *m) {
    return 2u * (m->ncell + g->nmon_acc);
}

/* Raw accumulators (sums, then compensations): p^2 [n], monitors [M], their compensations. */
int ac_gpu_get_acc_raw(AcGpu *g, const AcModel *m, float *raw) {
    const size_t n = m->ncell, M = g->nmon_acc;
    float *s = staging(g, 2 * (n + M));
    if (!s || hem_gpu_num_download(g->num, g->d, 0, s, 2 * (n + M) * 4u) != 0) {
        return -1;
    }
    /* stored as p2 [n] p2c [n] mon [M] monc [M]: reorder to sums, then compensations */
    memcpy(raw, s, n * 4u);
    memcpy(raw + n, s + 2 * n, M * 4u);
    memcpy(raw + n + M, s + n, n * 4u);
    memcpy(raw + 2 * n + M, s + 2 * n + M, M * 4u);
    return 0;
}

int ac_gpu_set_acc_raw(AcGpu *g, const AcModel *m, const float *raw) {
    const size_t n = m->ncell, M = g->nmon_acc;
    float *s = staging(g, 2 * (n + M));
    if (!s) {
        return -1;
    }
    memcpy(s, raw, n * 4u);
    memcpy(s + 2 * n, raw + n, M * 4u);
    memcpy(s + n, raw + n + M, n * 4u);
    memcpy(s + 2 * n + M, raw + 2 * n + M, M * 4u);
    return upload(g, g->d, 0, s, 2 * (n + M));
}

uint32_t ac_gpu_steps_cap(const AcGpu *g) {
    return g->steps_cap;
}

uint32_t ac_gpu_stride(const AcGpu *g) {
    return g->stride;
}

static HemGpuNumParams params(const AcGpu *g, const AcModel *m, uint32_t step) {
    HemGpuNumParams p;
    memset(&p, 0, sizeof p);
    p.nx = m->n[0];
    p.ny = m->n[1];
    p.nz = m->n[2];
    p.n = (uint32_t)m->ncell;
    p.cx = (uint32_t)m->nface;
    p.cy = (uint32_t)m->ntarget;
    p.cz = (uint32_t)m->nprobe;
    p.color = (uint32_t)m->npole;
    p.u0 = step;
    p.u1 = (m->has_cpml ? 1u : 0u) | (m->has_xi ? 2u : 0u) | ((m->periodic & 7u) << 2);
    p.u2 = g->nsrc;
    p.u3 = g->stride;
    p.ga[0] = (float)m->dt;
    p.ga[1] = (float)m->h[0];
    p.ga[2] = (float)m->h[1];
    p.ga[3] = (float)m->h[2];
    p.gb[0] = (float)m->vol;
    return p;
}

int ac_gpu_run(AcGpu *g, const AcModel *m, int steps, const float *amp, const uint32_t *acc_on,
               const float *dft_tab, int save_last, float *rec, char *err, size_t err_size) {
    if (steps < 1 || (uint32_t)steps > g->steps_cap) {
        snprintf(err, err_size, "acoustics GPU: bad batch of %d steps", steps);
        return -1;
    }
    int rc = 0;
    if (g->nsrc) {
        rc |= upload(g, g->c, g->hdr[H_AMP], amp, (uint64_t)steps * 2u * g->nsrc);
    }
    int any_mon = 0, any_rms = 0;
    for (int s = 0; s < steps; ++s) {
        any_rms |= (int)(acc_on[s] & 1u);
        any_mon |= (acc_on[s] >> 1) != 0u;
    }
    if (any_mon) {
        float *s = staging(g, (size_t)steps);
        for (int i = 0; s && i < steps; ++i) {
            s[i] = u2f(acc_on[i]);
        }
        rc |= s ? upload(g, g->d, g->hdr[H_D_ON], s, (uint64_t)steps) : -1;
        if (g->ntab) {
            rc |= upload(g, g->d, g->hdr[H_D_TAB], dft_tab, (uint64_t)steps * 2u * g->ntab);
        }
    }
    const int k = g->kernel;
    for (int s = 0; rc == 0 && s < steps; ++s) {
        const HemGpuNumParams p = params(g, m, (uint32_t)s);
        rc |= hem_gpu_num_run(g->num, k + K_VEL, g->a, g->b, g->c, &p, m->nface);
        if (m->ntarget) {
            rc |= hem_gpu_num_run(g->num, k + K_VSRC, g->a, g->b, g->c, &p, (uint64_t)m->ntarget);
        }
        if (save_last && s == steps - 1) {
            rc |= hem_gpu_num_run(g->num, k + K_SAVE, g->a, g->b, g->c, &p, m->ncell);
        }
        rc |= hem_gpu_num_run(g->num, k + K_PRES, g->a, g->b, g->c, &p, m->ncell);
        if (m->ntarget) {
            rc |= hem_gpu_num_run(g->num, k + K_PSRC, g->a, g->b, g->c, &p, (uint64_t)m->ntarget);
        }
        if (g->stride) {
            rc |= hem_gpu_num_run(g->num, k + K_REC, g->a, g->b, g->c, &p,
                                  (uint64_t)m->nprobe + (uint64_t)m->ntarget);
        }
        if (acc_on[s] & 1u) {
            rc |= hem_gpu_num_run(g->num, k + K_RMS, g->a, g->d, g->c, &p, m->ncell);
        }
        if (acc_on[s] >> 1) {
            rc |= hem_gpu_num_run(g->num, k + K_MON, g->a, g->d, g->c, &p, m->nmon_cell);
        }
    }
    (void)any_rms;
    if (rc == 0 && g->stride) {
        rc = hem_gpu_num_download(g->num, g->c, (uint64_t)g->hdr[H_REC] * 4u, rec,
                                  (uint64_t)steps * g->stride * 4u);
    } else if (rc == 0) {
        rc = hem_gpu_num_flush(g->num);
    }
    if (rc != 0) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "acoustics GPU step failed: %s", e ? e : "unknown error");
        return -1;
    }
    return 0;
}
