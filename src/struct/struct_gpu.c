/*
 * Elastodynamics on the GPU (shaders/struct.wgsl) in single precision, kernel for kernel the
 * CPU reference (struct_wave.c). Steps are recorded in batches: the sources' values of every
 * step of a batch are uploaded once, the kernels of all its steps are recorded into one command
 * stream, and the probes' and source targets' values come back in one read.
 */
#include "struct/struct.h"

#include "embed/struct_wgsl.h"
#include "gpu/gpu_context.h"
#include "numerics/gpu_num.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { K_STRESS = 0, K_SSRC, K_VEL, K_VSRC, K_DISP, K_REC, K_N };

enum {
    H_IRHO = 0,
    H_LAM,
    H_MU,
    H_MUE,
    H_YP,
    H_YS,
    H_YSE,
    H_CPI,
    H_CPH = 10,
    H_TGT = 13,
    H_CTB,
    H_AMP,
    H_PRB,
    H_REC,
    H_RA,
    H_RB = 22,
    H_WORDS = 32
};

struct SmGpu {
    HemGpu gpu;
    int have_gpu;
    HemGpuNum *num;
    int kernel;
    WGPUBuffer a, b, c;
    uint32_t hdr[H_WORDS];
    uint64_t a_len, b_len, c_len; /* floats */
    uint32_t steps_cap, stride, nsrc;
    float *host;
    size_t host_len;
};

const char *sm_gpu_adapter(const SmGpu *g) {
    return g ? g->gpu.adapter_name : "";
}

void sm_gpu_destroy(SmGpu *g) {
    if (!g) {
        return;
    }
    if (g->num) {
        WGPUBuffer bs[3] = {g->a, g->b, g->c};
        for (int i = 0; i < 3; ++i) {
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

static float *staging(SmGpu *g, size_t floats) {
    if (floats > g->host_len) {
        float *h = (float *)realloc(g->host, (floats ? floats : 1) * sizeof(float));
        if (!h) {
            return NULL;
        }
        g->host = h;
        g->host_len = floats;
    }
    return g->host;
}

static int upload(SmGpu *g, WGPUBuffer buf, uint64_t at, const float *src, uint64_t count) {
    return count ? hem_gpu_num_upload(g->num, buf, at * 4u, src, count * 4u) : 0;
}

static void to_float(float *dst, const double *src, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        dst[i] = (float)src[i];
    }
}

static void to_double(double *dst, const float *src, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        dst[i] = (double)src[i];
    }
}

SmGpu *sm_gpu_create(const SmModel *m, const SmConfig *cfg, char *err, size_t err_size) {
    SmGpu *g = (SmGpu *)calloc(1, sizeof *g);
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
    const uint64_t n = m->np, L = (uint64_t)m->nmech;
    g->nsrc = cfg ? (uint32_t)cfg->nsrc : 0u;
    g->stride = 6u * (uint32_t)m->nprobe + 3u * (uint32_t)m->ntarget;
    const uint64_t per_step = (uint64_t)g->stride + 2u * g->nsrc + 1u;
    uint64_t cap = (8u << 20) / per_step;
    cap = cap > 1024u ? 1024u : cap < 1u ? 1u : cap;
    g->steps_cap = (uint32_t)cap;
    uint64_t off = H_WORDS;
    uint32_t *h = g->hdr;
    h[H_IRHO] = (uint32_t)off;
    h[H_LAM] = (uint32_t)(off += 3u * n);
    h[H_MU] = (uint32_t)(off += n);
    h[H_MUE] = (uint32_t)(off += n);
    h[H_YP] = (uint32_t)(off += 3u * n);
    h[H_YS] = (uint32_t)(off += L * n);
    h[H_YSE] = (uint32_t)(off += L * n);
    off += 3u * L * n;
    for (int a = 0; a < 3; ++a) {
        h[H_CPI + a] = (uint32_t)off;
        off += m->has_cpml ? 3u * (m->n[a] + 1u) : 0u;
        h[H_CPH + a] = (uint32_t)off;
        off += m->has_cpml ? 3u * (m->n[a] + 1u) : 0u;
    }
    h[H_TGT] = (uint32_t)off;
    h[H_CTB] = (uint32_t)(off += 4u * (uint64_t)m->ntarget);
    h[H_AMP] = (uint32_t)(off += 4u * (uint64_t)m->ncontrib);
    h[H_PRB] = (uint32_t)(off += (uint64_t)g->steps_cap * 2u * g->nsrc);
    h[H_REC] = (uint32_t)(off += 48u * (uint64_t)m->nprobe);
    off += (uint64_t)g->steps_cap * g->stride;
    g->c_len = off;
    g->a_len = 9u * n + (m->has_cpml ? 9u * n : 0u);
    g->b_len = 6u * n + 6u * L * n + (m->has_cpml ? 9u * n : 0u);
    uint64_t big = g->a_len > g->b_len ? g->a_len : g->b_len;
    big = big > g->c_len ? big : g->c_len;
    if (big > 0xFFFFFFF0u || (g->gpu.limits.maxStorageBufferBindingSize &&
                              big * 4u > g->gpu.limits.maxStorageBufferBindingSize)) {
        snprintf(err, err_size, "the region needs %.0f MB per GPU buffer; the GPU allows %.0f MB",
                 (double)big * 4e-6, (double)g->gpu.limits.maxStorageBufferBindingSize / 1e6);
        sm_gpu_destroy(g);
        return NULL;
    }
    g->num = hem_gpu_num_create(&g->gpu, 1u << 12, err, err_size);
    if (!g->num) {
        sm_gpu_destroy(g);
        return NULL;
    }
    static const char *const entries[K_N] = {"sm_stress", "sm_ssrc", "sm_velocity",
                                             "sm_vsrc",   "sm_disp", "sm_record"};
    g->kernel = hem_gpu_num_add_kernels(g->num, "struct", hem_embed_struct_wgsl, entries, K_N);
    g->a = hem_gpu_num_buffer(g->num, "sm-velocity", g->a_len * 4u);
    g->b = hem_gpu_num_buffer(g->num, "sm-stress", g->b_len * 4u);
    g->c = hem_gpu_num_buffer(g->num, "sm-model", g->c_len * 4u);
    if (g->kernel < 0 || !g->a || !g->b || !g->c) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "struct GPU set-up failed: %s", e ? e : "out of memory");
        sm_gpu_destroy(g);
        return NULL;
    }
    float *s = staging(g, g->c_len);
    if (!s) {
        snprintf(err, err_size, "out of memory");
        sm_gpu_destroy(g);
        return NULL;
    }
    memset(s, 0, g->c_len * sizeof(float));
    for (int i = 0; i < H_WORDS; ++i) {
        s[i] = u2f(h[i]);
    }
    for (int l = 0; l < m->nmech; ++l) {
        s[H_RA + l] = (float)m->ra[l];
        s[H_RB + l] = (float)m->rb[l];
    }
    for (int a = 0; a < 3; ++a) {
        to_float(s + h[H_IRHO] + (size_t)a * n, m->irho[a], n);
        to_float(s + h[H_MUE] + (size_t)a * n, m->mue[a], n);
        to_float(s + h[H_YSE] + (size_t)a * L * n, m->yse[a], L * n);
        if (m->has_cpml) {
            to_float(s + h[H_CPI + a], m->cpml_i[a], 3u * (m->n[a] + 1u));
            to_float(s + h[H_CPH + a], m->cpml_h[a], 3u * (m->n[a] + 1u));
        }
    }
    to_float(s + h[H_LAM], m->lam, n);
    to_float(s + h[H_MU], m->mu, n);
    to_float(s + h[H_YP], m->yp, L * n);
    to_float(s + h[H_YS], m->ys, L * n);
    for (int t = 0; t < m->ntarget; ++t) {
        float *d = s + h[H_TGT] + 4u * (size_t)t;
        d[0] = u2f(m->target[t].index);
        d[1] = u2f(m->target[t].comp);
        d[2] = u2f(m->target[t].first);
        d[3] = u2f(m->target[t].count);
    }
    for (int c = 0; c < m->ncontrib; ++c) {
        float *d = s + h[H_CTB] + 4u * (size_t)c;
        d[0] = u2f(m->contrib[c].source);
        d[1] = (float)m->contrib[c].w[0];
        d[2] = (float)m->contrib[c].w[1];
        d[3] = (float)m->contrib[c].w[2];
    }
    for (int i = 0; i < m->nprobe; ++i) {
        for (int c = 0; c < 3; ++c) {
            float *d = s + h[H_PRB] + 48u * (size_t)i + 16u * (size_t)c;
            for (int k = 0; k < 8; ++k) {
                d[2 * k] = u2f(m->probe[i].idx[c][k]);
                d[2 * k + 1] = (float)m->probe[i].w[c][k];
            }
        }
    }
    if (upload(g, g->c, 0, s, g->c_len) != 0 || hem_gpu_num_flush(g->num) != 0) {
        snprintf(err, err_size, "struct GPU upload failed: %s", hem_gpu_num_error(g->num));
        sm_gpu_destroy(g);
        return NULL;
    }
    return g;
}

int sm_gpu_set_state(SmGpu *g, const SmModel *m, const SmState *st) {
    const size_t n = m->np, L = (size_t)m->nmech;
    float *s = staging(g, g->a_len > g->b_len ? g->a_len : g->b_len);
    if (!s) {
        return -1;
    }
    to_float(s, st->v, 3 * n);
    to_float(s + 3 * n, st->v_prev, 3 * n);
    to_float(s + 6 * n, st->u, 3 * n);
    if (m->has_cpml) {
        to_float(s + 9 * n, st->psi_v, 9 * n);
    }
    if (upload(g, g->a, 0, s, g->a_len) != 0) {
        return -1;
    }
    to_float(s, st->s, 6 * n);
    to_float(s + 6 * n, st->r, 6 * L * n);
    if (m->has_cpml) {
        to_float(s + 6 * n + 6 * L * n, st->psi_s, 9 * n);
    }
    return upload(g, g->b, 0, s, g->b_len) == 0 && hem_gpu_num_flush(g->num) == 0 ? 0 : -1;
}

int sm_gpu_get_state(SmGpu *g, const SmModel *m, SmState *st) {
    const size_t n = m->np, L = (size_t)m->nmech;
    float *s = staging(g, g->a_len > g->b_len ? g->a_len : g->b_len);
    if (!s || hem_gpu_num_download(g->num, g->a, 0, s, g->a_len * 4u) != 0) {
        return -1;
    }
    to_double(st->v, s, 3 * n);
    to_double(st->v_prev, s + 3 * n, 3 * n);
    to_double(st->u, s + 6 * n, 3 * n);
    if (m->has_cpml) {
        to_double(st->psi_v, s + 9 * n, 9 * n);
    }
    if (hem_gpu_num_download(g->num, g->b, 0, s, g->b_len * 4u) != 0) {
        return -1;
    }
    to_double(st->s, s, 6 * n);
    to_double(st->r, s + 6 * n, 6 * L * n);
    if (m->has_cpml) {
        to_double(st->psi_s, s + 6 * n + 6 * L * n, 9 * n);
    }
    return 0;
}

uint32_t sm_gpu_steps_cap(const SmGpu *g) {
    return g->steps_cap;
}

uint32_t sm_gpu_stride(const SmGpu *g) {
    return g->stride;
}

static HemGpuNumParams params(const SmGpu *g, const SmModel *m, uint32_t step) {
    HemGpuNumParams p;
    memset(&p, 0, sizeof p);
    p.nx = m->n[0];
    p.ny = m->n[1];
    p.nz = m->n[2];
    p.n = (uint32_t)m->np;
    p.cx = (uint32_t)m->ntarget;
    p.cy = (uint32_t)m->nprobe;
    p.cz = g->nsrc;
    p.color = (uint32_t)m->nmech;
    p.u0 = step;
    p.u1 = m->has_cpml ? 1u : 0u;
    p.u2 = g->stride;
    p.ga[0] = (float)m->dt;
    for (int a = 0; a < 3; ++a) {
        p.ga[1 + a] = (float)(1.0 / m->h[a]);
    }
    for (int f = 0; f < 4; ++f) {
        p.gb[f] = (float)m->vimg[f];
    }
    p.ihx2 = (float)m->vimg[4];
    p.ihy2 = (float)m->vimg[5];
    return p;
}

int sm_gpu_run(SmGpu *g, const SmModel *m, int steps, const float *amp, float *rec, char *err,
               size_t err_size) {
    if (steps < 1 || (uint32_t)steps > g->steps_cap) {
        snprintf(err, err_size, "struct GPU: bad batch of %d steps", steps);
        return -1;
    }
    int rc = 0;
    if (g->nsrc) {
        rc |= upload(g, g->c, g->hdr[H_AMP], amp, (uint64_t)steps * 2u * g->nsrc);
    }
    const int k = g->kernel;
    for (int s = 0; rc == 0 && s < steps; ++s) {
        const HemGpuNumParams p = params(g, m, (uint32_t)s);
        rc |= hem_gpu_num_run(g->num, k + K_STRESS, g->a, g->b, g->c, &p, m->np);
        if (m->ntarget) {
            rc |= hem_gpu_num_run(g->num, k + K_SSRC, g->a, g->b, g->c, &p, (uint64_t)m->ntarget);
        }
        rc |= hem_gpu_num_run(g->num, k + K_VEL, g->a, g->b, g->c, &p, m->np);
        if (m->ntarget) {
            rc |= hem_gpu_num_run(g->num, k + K_VSRC, g->a, g->b, g->c, &p, (uint64_t)m->ntarget);
        }
        rc |= hem_gpu_num_run(g->num, k + K_DISP, g->a, g->b, g->c, &p, 3u * m->np);
        if (g->stride) {
            rc |= hem_gpu_num_run(g->num, k + K_REC, g->a, g->b, g->c, &p, g->stride);
        }
    }
    if (rc == 0 && g->stride) {
        rc = hem_gpu_num_download(g->num, g->c, (uint64_t)g->hdr[H_REC] * 4u, rec,
                                  (uint64_t)steps * g->stride * 4u);
    } else if (rc == 0) {
        rc = hem_gpu_num_flush(g->num);
    }
    if (rc != 0) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "struct GPU step failed: %s", e ? e : "unknown error");
        return -1;
    }
    return 0;
}
