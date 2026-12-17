/*
 * The compressible solver on the GPU (shaders/fluid_comp.wgsl) in single precision, kernel for
 * kernel the CPU reference (fluid_comp.c), in the same dimensionless units (cells, rho0, c0), so
 * the conserved values stay near one. Each step reads back one number per 256 cells (the fastest
 * wave) to choose its length as the CPU does.
 */
#include "fluid/fluid.h"

#include "embed/fluid_comp_wgsl.h"
#include "gpu/gpu_context.h"
#include "hem/hem.h"
#include "numerics/gpu_num.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { K_PRIM = 0, K_GRAD, K_FLUX, K_ACCUM, K_WALL_HEAT, K_STAGE, K_SAVE, K_WAVES, K_N };

static const char *const k_entries[K_N] = {"cp_prim",      "cp_grad",  "cp_flux", "cp_accum",
                                           "cp_wall_heat", "cp_stage", "cp_save", "cp_waves"};

/* header words (shaders/fluid_comp.wgsl) */
enum {
    H_N = 0,
    H_NC = 3,
    H_PER,
    H_NV,
    H_NS,
    H_RECON,
    H_LIMITER,
    H_RIEMANN,
    H_VISCOUS,
    H_GAMMA,
    H_MU,
    H_KAPPA,
    H_G,
    H_DIF = 17,
    H_AU = 25,
    H_AU0,
    H_AL,
    H_AW,
    H_AG,
    H_AF,
    H_AQ,
    H_AWH,
    H_INFO,
    H_MASK,
    H_LBASE,
    H_LSLOT,
    H_FACE,
    H_SLOT,
    H_ESRC,
    H_SSRC,
    H_WALLT,
    H_WALLOF,
    H_WALL,
    H_NWALL,
    H_HAS,
    H_INV_P0,
    H_HEATJ,
    H_DIMS,
    H_WORDS = 64
};

#define S_PART 16u /* S[16 ..]: the waves' partial maxima (the numerics' partial-sum area) */

struct FlCompGpu {
    HemGpu gpu;
    int have_gpu;
    HemGpuNum *num;
    const FlModel *m;
    FlComp *cpu;
    FlCompView v;
    int kernel;
    WGPUBuffer state, model;
    uint32_t hdr[H_WORDS];
    uint64_t a_words, c_words;
    uint32_t nfaces[3];
    uint32_t *host;
    size_t host_len;
};

static uint32_t f2u(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

static float u2f(uint32_t u) {
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static uint32_t *staging(FlCompGpu *g, size_t words) {
    if (words > g->host_len) {
        uint32_t *h = (uint32_t *)realloc(g->host, (words ? words : 1) * sizeof(uint32_t));
        if (!h) {
            return NULL;
        }
        g->host = h;
        g->host_len = words;
    }
    return g->host;
}

void fl_comp_gpu_destroy(FlCompGpu *g) {
    if (!g) {
        return;
    }
    if (g->num) {
        WGPUBuffer bs[2] = {g->state, g->model};
        for (int i = 0; i < 2; ++i) {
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

static int layout(FlCompGpu *g) {
    const FlCompView *v = &g->v;
    const FlModel *m = g->m;
    const uint64_t n = v->nc, nv = (uint64_t)v->nv;
    uint32_t *h = g->hdr;
    uint64_t maxf = 1;
    for (int a = 0; a < 3; ++a) {
        uint64_t f = 1;
        for (int b = 0; b < 3; ++b) {
            f *= b == a ? (v->per[a] ? v->n[a] : v->n[a] + 1u) : v->n[b];
        }
        g->nfaces[a] = (uint32_t)f;
        maxf = f > maxf ? f : maxf;
    }
    uint64_t a = 0;
    h[H_AU] = (uint32_t)a;
    h[H_AU0] = (uint32_t)(a += nv * n);
    h[H_AL] = (uint32_t)(a += nv * n);
    h[H_AW] = (uint32_t)(a += nv * n);
    h[H_AG] = (uint32_t)(a += nv * n);
    h[H_AF] = (uint32_t)(a += 12u * n);
    h[H_AQ] = (uint32_t)(a += nv * maxf);
    h[H_AWH] = (uint32_t)(a += maxf);
    a += (uint64_t)m->nwall;
    g->a_words = a;
    uint64_t c = H_WORDS;
    h[H_INFO] = (uint32_t)c;
    h[H_MASK] = (uint32_t)(c += n);
    h[H_LBASE] = (uint32_t)(c += n);
    h[H_LSLOT] = (uint32_t)(c += n);
    h[H_FACE] = (uint32_t)(c += (uint64_t)m->nlink);
    h[H_SLOT] = (uint32_t)(c += 32u * 6u);
    h[H_ESRC] = (uint32_t)(c += 16u * FL_MAX_SLOTS);
    h[H_SSRC] = (uint32_t)(c += v->esrc ? n : 0u);
    h[H_WALLT] = (uint32_t)(c += v->ssrc ? (uint64_t)v->ns * n : 0u);
    h[H_WALLOF] = (uint32_t)(c += m->wall_theta ? n : 0u);
    h[H_WALL] = (uint32_t)(c += n);
    c += (uint64_t)m->nwall;
    g->c_words = c;
    for (int k = 0; k < 3; ++k) {
        h[H_N + k] = v->n[k];
        h[H_G + k] = f2u((float)v->g[k]);
    }
    h[H_NC] = (uint32_t)n;
    h[H_PER] = (uint32_t)(v->per[0] | v->per[1] << 1 | v->per[2] << 2);
    h[H_NV] = (uint32_t)v->nv;
    h[H_NS] = (uint32_t)v->ns;
    h[H_RECON] = (uint32_t)v->recon;
    h[H_LIMITER] = (uint32_t)v->limiter;
    h[H_RIEMANN] = (uint32_t)v->riemann;
    h[H_VISCOUS] = (uint32_t)v->viscous;
    h[H_GAMMA] = f2u((float)v->gamma);
    h[H_MU] = f2u((float)v->mu);
    h[H_KAPPA] = f2u((float)v->kappa);
    for (int k = 0; k < FL_MAX_SCALARS; ++k) {
        h[H_DIF + k] = f2u((float)v->dif[k]);
    }
    h[H_NWALL] = (uint32_t)m->nwall;
    h[H_HAS] = (v->esrc ? 1u : 0u) | (v->ssrc ? 2u : 0u) | (m->wall_theta ? 4u : 0u);
    h[H_INV_P0] = f2u((float)(1.0 / v->gamma));
    h[H_HEATJ] = f2u((float)(v->rho0 * v->c0 * v->c0 * v->c0 * v->dx * v->dx * v->dx / v->c0));
    h[H_DIMS] = (uint32_t)v->dims;
    return g->a_words >= (1ull << 32) || g->c_words >= (1ull << 32) ? -1 : 0;
}

/* T / T0 of a thermal condition's value (K; 0: the reference) */
static float t_rel(const FlCompView *v, double T) {
    return (float)((T > 0.0 ? T : v->t0) / v->t0);
}

static int fill_model(FlCompGpu *g) {
    const FlCompView *v = &g->v;
    const FlModel *m = g->m;
    const FlConfig *cfg = v->cfg;
    const size_t n = v->nc;
    const uint32_t *h = g->hdr;
    uint32_t *w = staging(g, (size_t)g->c_words);
    if (!w) {
        return -1;
    }
    memset(w, 0, (size_t)g->c_words * sizeof(uint32_t));
    memcpy(w, h, sizeof g->hdr);
    for (size_t q = 0; q < n; ++q) {
        w[h[H_INFO] + q] = m->info[q];
        w[h[H_MASK] + q] = m->mask[q];
        w[h[H_LBASE] + q] = m->lbase[q];
        w[h[H_WALLOF] + q] = 0xffffffffu;
    }
    for (int l = 0; l < m->nlink; ++l) {
        w[h[H_LSLOT] + (uint32_t)l] = m->lslot[l];
    }
    const double qs = v->rho0 * v->c0 * v->c0 * v->c0; /* W/m^2 per dimensionless flux */
    for (int f = 0; f < 6; ++f) {
        const FlFace *fc = &cfg->face[f];
        uint32_t *o = w + h[H_FACE] + 32u * (uint32_t)f;
        o[0] = (uint32_t)m->face[f].type;
        o[1] = (uint32_t)fc->profile;
        for (int c = 0; c < 3; ++c) {
            o[2 + c] = f2u((float)(fc->velocity[c] / v->c0));
        }
        o[5] = f2u((float)(fc->ramp * v->c0 / v->dx));
        o[6] = f2u((float)((v->p0 + fc->pressure) / (v->rho0 * v->c0 * v->c0)));
        o[7] = (uint32_t)fc->t_type[0];
        o[8] = f2u(fc->t_type[0] == FL_TBC_FLUX
                       ? (float)(fc->t_value[0] / qs)
                       : (fc->t_value[0] > 0.0 ? (float)(fc->t_value[0] / v->t0) : 0.0f));
        uint32_t set = 0;
        for (int k = 0; k < v->ns; ++k) {
            if (fc->t_type[1 + k] == FL_TBC_VALUE) {
                o[9 + k] = f2u((float)fc->t_value[1 + k]);
                set |= 1u << k;
            }
        }
        o[17] = set;
    }
    const HemGridSpec *gr = &v->setup->grid;
    for (int s = 0; s < cfg->nslot && s < FL_MAX_SLOTS; ++s) {
        const FlSlot *sl = &cfg->slot[s];
        uint32_t *o = w + h[H_SLOT] + 16u * (uint32_t)s;
        for (int c = 0; c < 3; ++c) {
            o[c] = f2u((float)(sl->velocity[c] / v->c0));
            o[3 + c] = f2u((float)(sl->angular[c] * v->dx / v->c0));
            o[6 + c] = f2u((float)((sl->centre[c] - gr->origin[c]) / v->dx));
        }
        o[9] = f2u((float)(sl->ramp * v->c0 / v->dx));
        o[10] = (uint32_t)sl->t_type[0];
        o[11] = f2u(sl->t_type[0] == FL_TBC_FLUX ? (float)(sl->t_value[0] / qs)
                                                 : t_rel(v, sl->t_value[0]));
    }
    for (size_t q = 0; v->esrc && q < n; ++q) {
        w[h[H_ESRC] + q] = f2u((float)v->esrc[q]);
    }
    for (size_t q = 0; v->ssrc && q < (size_t)v->ns * n; ++q) {
        w[h[H_SSRC] + q] = f2u((float)v->ssrc[q]);
    }
    for (size_t q = 0; m->wall_theta && q < n; ++q) {
        w[h[H_WALLT] + q] = f2u((float)(m->wall_theta[q] / v->t0));
    }
    for (int k = 0; k < m->nwall; ++k) {
        w[h[H_WALL] + (uint32_t)k] = m->wall_cell[k];
        w[h[H_WALLOF] + m->wall_cell[k]] = (uint32_t)k;
    }
    return hem_gpu_num_upload(g->num, g->model, 0, w, g->c_words * 4u);
}

FlCompGpu *fl_comp_gpu_create(const FlModel *m, FlComp *c, char *err, size_t err_size) {
    if (m->ncell >= (1u << 24)) {
        snprintf(err, err_size, "too many cells for the GPU compressible solver (%zu)", m->ncell);
        return NULL;
    }
    FlCompGpu *g = (FlCompGpu *)calloc(1, sizeof *g);
    if (!g) {
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    g->m = m;
    g->cpu = c;
    fl_comp_view(c, &g->v);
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
    char e2[256] = "";
    g->num = hem_gpu_num_create(&g->gpu, 1u << 16, e2, sizeof e2);
    if (!g->num) {
        snprintf(err, err_size, "GPU numerics: %s", e2);
        fl_comp_gpu_destroy(g);
        return NULL;
    }
    g->kernel =
        hem_gpu_num_add_kernels(g->num, "fluid_comp", hem_embed_fluid_comp_wgsl, k_entries, K_N);
    if (g->kernel < 0) {
        snprintf(err, err_size, "compressible shaders: %s", hem_gpu_num_error(g->num));
        fl_comp_gpu_destroy(g);
        return NULL;
    }
    if (layout(g) != 0) {
        snprintf(err, err_size, "the grid is too large for the GPU");
        fl_comp_gpu_destroy(g);
        return NULL;
    }
    g->state = hem_gpu_num_buffer(g->num, "comp-state", g->a_words * 4u);
    g->model = hem_gpu_num_buffer(g->num, "comp-model", g->c_words * 4u);
    if (!g->state || !g->model || fill_model(g) != 0) {
        snprintf(err, err_size, "GPU buffers failed");
        fl_comp_gpu_destroy(g);
        return NULL;
    }
    return g;
}

int fl_comp_gpu_upload(FlCompGpu *g) {
    const size_t cnt = (size_t)g->v.nv * g->v.nc;
    uint32_t *w = staging(g, cnt);
    if (!w) {
        return -1;
    }
    for (size_t i = 0; i < cnt; ++i) {
        w[i] = f2u((float)g->v.U[i]);
    }
    return hem_gpu_num_upload(g->num, g->state, (uint64_t)g->hdr[H_AU] * 4u, w, cnt * 4u);
}

int fl_comp_gpu_download(FlCompGpu *g) {
    const size_t cnt = (size_t)g->v.nv * g->v.nc;
    uint32_t *w = staging(g, cnt);
    if (!w ||
        hem_gpu_num_download(g->num, g->state, (uint64_t)g->hdr[H_AU] * 4u, w, cnt * 4u) != 0) {
        return -1;
    }
    for (size_t i = 0; i < cnt; ++i) {
        g->v.U[i] = u2f(w[i]);
    }
    return 0;
}

int fl_comp_gpu_upload_fields(FlCompGpu *g) {
    const FlModel *m = g->m;
    if (!m->wall_theta) {
        return 0;
    }
    uint32_t *w = staging(g, m->ncell);
    if (!w) {
        return -1;
    }
    for (size_t q = 0; q < m->ncell; ++q) {
        w[q] = f2u((float)(m->wall_theta[q] / g->v.t0));
    }
    return hem_gpu_num_upload(g->num, g->model, (uint64_t)g->hdr[H_WALLT] * 4u, w, m->ncell * 4u);
}

int fl_comp_gpu_take_wall_heat(FlCompGpu *g, double *acc) {
    const int nw = g->m->nwall;
    if (nw <= 0) {
        return 0;
    }
    uint32_t *w = staging(g, (size_t)nw);
    const uint64_t at = (uint64_t)g->hdr[H_AWH] * 4u;
    if (!w || hem_gpu_num_download(g->num, g->state, at, w, (uint64_t)nw * 4u) != 0) {
        return -1;
    }
    for (int k = 0; k < nw; ++k) {
        acc[k] += u2f(w[k]);
        w[k] = 0u;
    }
    return hem_gpu_num_upload(g->num, g->state, at, w, (uint64_t)nw * 4u);
}

static HemGpuNumParams params(uint32_t u0, uint32_t u1, uint32_t u2, double t) {
    HemGpuNumParams p;
    memset(&p, 0, sizeof p);
    p.u0 = u0;
    p.u1 = u1;
    p.u2 = u2;
    p.ga[0] = (float)t;
    return p;
}

static int run(FlCompGpu *g, int k, const HemGpuNumParams *p, uint64_t items) {
    return hem_gpu_num_run(g->num, g->kernel + k, g->state, NULL, g->model, p, items);
}

double fl_comp_gpu_next_dt(FlCompGpu *g) {
    const FlCompView *v = &g->v;
    const uint32_t groups = (uint32_t)((v->nc + 255u) / 256u);
    HemGpuNumParams p = params(0, 0, 0, *v->t);
    p.u3 = S_PART;
    float *part = (float *)malloc(2u * (groups ? groups : 1) * sizeof(float));
    if (!part || run(g, K_PRIM, &p, v->nc) != 0 || run(g, K_WAVES, &p, v->nc) != 0 ||
        hem_gpu_num_read_scalars(g->num, S_PART, part, 2u * groups) != 0) {
        free(part);
        return NAN;
    }
    double smax = 0.0, dmax = 0.0;
    for (uint32_t i = 0; i < groups; ++i) {
        smax = fmax(smax, (double)part[2 * i]);
        dmax = fmax(dmax, (double)part[2 * i + 1]);
    }
    free(part);
    if (!(smax < 1e29)) {
        return NAN; /* a cell is not physical */
    }
    double s = smax > 0.0 ? v->cfl / smax : INFINITY;
    if (dmax > 0.0) {
        s = fmin(s, 0.5 / ((double)v->dims * dmax));
    }
    if (v->fixed_dt > 0.0) {
        return s >= v->fixed_dt * (1.0 - 1e-6) ? v->fixed_dt * v->dx / v->c0 : -v->fixed_dt;
    }
    return isfinite(s) && s > 0.0 ? s * v->dx / v->c0 : NAN;
}

int fl_comp_gpu_step(FlCompGpu *g, double dt_si) {
    const FlCompView *v = &g->v;
    const double dt = dt_si * v->c0 / v->dx;
    const int stages = v->rk == FL_RK_SSP2 ? 2 : 3;
    static const double a3[3] = {0.0, 0.75, 1.0 / 3.0}, b3[3] = {1.0, 0.25, 2.0 / 3.0};
    static const double c3[3] = {0.0, 1.0, 0.5}, w3[3] = {1.0 / 6.0, 1.0 / 6.0, 2.0 / 3.0};
    static const double a2[2] = {0.0, 0.5}, b2[2] = {1.0, 0.5};
    static const double c2[2] = {0.0, 1.0}, w2[2] = {0.5, 0.5};
    const double t0 = *v->t;
    const uint64_t nvc = (uint64_t)v->nv * v->nc;
    HemGpuNumParams sp = params(0, 0, 0, t0);
    if (run(g, K_SAVE, &sp, nvc) != 0) {
        return -1;
    }
    int last = -1, first = -1;
    for (int a = 0; a < 3; ++a) {
        if (v->n[a] > 1) {
            last = a;
            first = first < 0 ? a : first;
        }
    }
    for (int s = 0; s < stages; ++s) {
        const double ts = t0 + dt * (stages == 3 ? c3[s] : c2[s]);
        const double av = stages == 3 ? a3[s] : a2[s], bv = stages == 3 ? b3[s] : b2[s];
        const double wgt = stages == 3 ? w3[s] : w2[s];
        HemGpuNumParams p = params(0, 0, 0, ts);
        p.ga[1] = (float)dt;
        p.gb[0] = (float)wgt;
        if (run(g, K_PRIM, &p, v->nc) != 0 || (v->viscous && run(g, K_GRAD, &p, v->nc) != 0)) {
            return -1;
        }
        if (first < 0) {
            /* a single cell: only the sources act */
            HemGpuNumParams q = p;
            q.u0 = 0;
            q.u1 = 1;
            q.u2 = 1;
            if (run(g, K_ACCUM, &q, v->nc) != 0) {
                return -1;
            }
        }
        for (int a = 0; a < 3; ++a) {
            if (v->n[a] <= 1) {
                continue;
            }
            HemGpuNumParams q = p;
            q.u0 = (uint32_t)a;
            if (run(g, K_FLUX, &q, g->nfaces[a]) != 0) {
                return -1;
            }
            if (v->viscous && g->m->nwall > 0 && run(g, K_WALL_HEAT, &q, (uint64_t)g->m->nwall)) {
                return -1;
            }
            q.u1 = a == first;
            q.u2 = a == last;
            if (run(g, K_ACCUM, &q, v->nc) != 0) {
                return -1;
            }
        }
        HemGpuNumParams st = p;
        st.ga[2] = (float)av;
        st.ga[3] = (float)bv;
        if (run(g, K_STAGE, &st, nvc) != 0) {
            return -1;
        }
    }
    *v->t = t0 + dt;
    return hem_gpu_num_flush(g->num);
}
