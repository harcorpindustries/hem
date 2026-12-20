/*
 * The projection solver on the GPU (shaders/fluid_proj.wgsl) in single precision, kernel for
 * kernel the CPU reference (fluid_proj.c). The pressure is found as a correction: the right side
 * b - A p of the previous pressure, solved from zero by the shared numerics' multigrid-
 * preconditioned conjugate gradients (hem_gpu_stencil_mgpcg) and added, so the solve's relative
 * residual is that of the step's change, not of the whole pressure (single precision measures a
 * relative residual to about 1e-6; the tolerance is max(pressure_tolerance, 1e-5)).
 */
#include "fluid/fluid.h"

#include "embed/fluid_proj_wgsl.h"
#include "gpu/gpu_context.h"
#include "hem/hem.h"
#include "numerics/gpu_num.h"
#include "numerics/stencil.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    K_MOMENTUM = 0,
    K_PREDICT,
    K_BC_OPEN,
    K_DIVERGENCE,
    K_RHS_LESS,
    K_P_ADD,
    K_CORRECT,
    K_SCALAR_FLUX,
    K_WALL_HEAT,
    K_SCALAR_UPDATE,
    K_CENTRE,
    K_MAC,
    K_PROBE,
    K_FORCE,
    K_N
};

static const char *const k_entries[K_N] = {
    "pj_momentum", "pj_predict", "pj_bc_open",     "pj_divergence", "pj_rhs_less",
    "pj_p_add",    "pj_correct", "pj_scalar_flux", "pj_wall_heat",  "pj_scalar_update",
    "pj_centre",   "pj_mac",     "pj_probe",       "pj_force"};

/* header words (shaders/fluid_proj.wgsl) */
enum {
    H_N = 0,
    H_NC = 3,
    H_PER,
    H_ND,
    H_FIELD0,
    H_SCHEME,
    H_NF,
    H_FCOUNT = 11,
    H_FOFF = 14,
    H_PHI = 17,
    H_SR,
    H_SO,
    H_FLUX,
    H_UC = 23,
    H_MAC,
    H_REC,
    H_WHEAT,
    H_INFO,
    H_FIX,
    H_NU = 31,
    H_DIF,
    H_MASK,
    H_LBASE,
    H_LSLOT,
    H_TFACE,
    H_TSLOT,
    H_FACE,
    H_BETA,
    H_RHOCP,
    H_GRAV,
    H_GSRC,
    H_WALLT,
    H_WALLOF,
    H_WALL,
    H_NWALL,
    H_FLINK,
    H_FDEF,
    H_NFORCE,
    H_PROBE,
    H_NPROBE,
    H_STRIDE,
    H_NMAC,
    H_FORCE,
    H_DV = 57,
    H_PRES,
    H_HASGRAV,
    H_HASGSRC,
    H_HASWALLT,
    H_FEXT,    /* 3 n: coupled force density (lattice), when a coupling feeds it */
    H_HASFEXT, /* 1 then */
    H_WORDS = 64
};

#define BATCH 256u /* record rows per call */

struct FlProjGpu {
    HemGpu gpu;
    int have_gpu;
    HemGpuNum *num;
    HemGpuStencil *st;
    const FlModel *m;
    FlProj *cpu;
    FlProjView v;
    int kernel;
    WGPUBuffer state, model, pres, ap, coef;
    uint32_t hdr[H_WORDS];
    uint64_t a_words, c_words;
    uint32_t stride;
    double tol;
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

static uint32_t *staging(FlProjGpu *g, size_t words) {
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

const char *fl_proj_gpu_adapter(const FlProjGpu *g) {
    return g ? g->gpu.adapter_name : "";
}

uint32_t fl_proj_gpu_stride(const FlProjGpu *g) {
    return g->stride;
}

uint32_t fl_proj_gpu_batch_cap(const FlProjGpu *g) {
    (void)g;
    return BATCH;
}

static void release(FlProjGpu *g, WGPUBuffer *b) {
    if (*b) {
        hem_gpu_num_forget(g->num, *b);
        wgpuBufferRelease(*b);
        *b = NULL;
    }
}

void fl_proj_gpu_destroy(FlProjGpu *g) {
    if (!g) {
        return;
    }
    if (g->num) {
        hem_gpu_stencil_destroy(g->st);
        release(g, &g->state);
        release(g, &g->model);
        release(g, &g->pres);
        release(g, &g->ap);
        release(g, &g->coef);
        hem_gpu_num_destroy(g->num);
    }
    if (g->have_gpu) {
        hem_gpu_destroy(&g->gpu);
    }
    free(g->host);
    free(g);
}

/* The layout of the state and model buffers into the header (fluid_proj.wgsl). */
static int layout(FlProjGpu *g) {
    const FlModel *m = g->m;
    const FlProjView *v = &g->v;
    const uint64_t n = v->nc;
    uint32_t *h = g->hdr;
    /* the state buffer A */
    uint64_t a = 0;
    for (int c = 0; c < 3; ++c) {
        h[H_N + c] = v->n[c];
        h[H_NF + c] = v->nf[c];
        h[H_FCOUNT + c] = (uint32_t)v->fcount[c];
        h[H_FOFF + c] = (uint32_t)a;
        a += 4u * (uint64_t)v->fcount[c];
    }
    h[H_NC] = (uint32_t)n;
    h[H_PER] = (uint32_t)(v->per[0] | v->per[1] << 1 | v->per[2] << 2);
    h[H_ND] = (uint32_t)v->nd;
    h[H_FIELD0] = (uint32_t)m->field0;
    h[H_SCHEME] = (uint32_t)v->scheme;
    h[H_PHI] = (uint32_t)a;
    h[H_SR] = (uint32_t)a;
    h[H_SO] = (uint32_t)(a += (uint64_t)v->nd * n);
    a += (uint64_t)v->nd * n;
    for (int c = 0; c < 3; ++c) {
        h[H_FLUX + c] = (uint32_t)a;
        a += v->nd > 0 ? (uint64_t)v->fcount[c] : 0u;
    }
    h[H_UC] = (uint32_t)a;
    h[H_MAC] = (uint32_t)(a += 3u * n);
    h[H_REC] = (uint32_t)(a += (uint64_t)FL_NMAC(m) * n);
    h[H_WHEAT] = (uint32_t)(a += (uint64_t)BATCH * g->stride);
    a += (uint64_t)m->nwall;
    g->a_words = a;
    /* the model buffer C */
    uint64_t nfl = 0;
    for (int k = 0; k < m->nforce; ++k) {
        for (int e = 0; e < m->force_count[k]; ++e) {
            const int *c = m->lat.c[m->ldir[m->force_link[m->force_first[k] + e]]];
            nfl += (uint64_t)((c[0] != 0) + (c[1] != 0) + (c[2] != 0) == 1);
        }
    }
    uint64_t c = H_WORDS;
    h[H_INFO] = (uint32_t)c;
    c += n;
    for (int k = 0; k < 3; ++k) {
        h[H_FIX + k] = (uint32_t)c;
        c += v->fcount[k];
    }
    h[H_NU] = (uint32_t)c;
    h[H_DIF] = (uint32_t)(c += n);
    h[H_MASK] = (uint32_t)(c += (uint64_t)v->nd * n);
    h[H_LBASE] = (uint32_t)(c += n);
    h[H_LSLOT] = (uint32_t)(c += n);
    h[H_TFACE] = (uint32_t)(c += (uint64_t)m->nlink);
    h[H_TSLOT] = (uint32_t)(c += 2u * 6u * FL_MAX_FIELDS);
    h[H_FACE] = (uint32_t)(c += 2u * FL_MAX_SLOTS * FL_MAX_FIELDS);
    h[H_BETA] = (uint32_t)(c += 8u * 6u);
    h[H_RHOCP] = (uint32_t)(c += 256u);
    h[H_GRAV] = (uint32_t)(c += 256u);
    h[H_GSRC] = (uint32_t)(c += m->grav ? 3u * n : 0u);
    h[H_WALLT] = (uint32_t)(c += m->gsrc ? (uint64_t)m->nd * n : 0u);
    h[H_WALLOF] = (uint32_t)(c += m->wall_theta ? n : 0u);
    h[H_WALL] = (uint32_t)(c += n);
    h[H_FLINK] = (uint32_t)(c += (uint64_t)m->nwall);
    h[H_FDEF] = (uint32_t)(c += 3u * nfl);
    h[H_PROBE] = (uint32_t)(c += 2u * (uint64_t)m->nforce);
    h[H_FEXT] = (uint32_t)(c += 16u * (uint64_t)m->nprobe);
    c += m->fext ? 3u * n : 0u;
    g->c_words = c;
    h[H_NWALL] = (uint32_t)m->nwall;
    h[H_NFORCE] = (uint32_t)m->nforce;
    h[H_NPROBE] = (uint32_t)m->nprobe;
    h[H_STRIDE] = g->stride;
    h[H_NMAC] = (uint32_t)FL_NMAC(m);
    for (int k = 0; k < 3; ++k) {
        h[H_FORCE + k] = f2u((float)m->force[k]);
    }
    h[H_DV] = f2u((float)(m->units.dx * m->units.dx * m->units.dx));
    h[H_HASGRAV] = m->grav != NULL;
    h[H_HASGSRC] = m->gsrc != NULL;
    h[H_HASWALLT] = m->wall_theta != NULL;
    h[H_HASFEXT] = m->fext != NULL;
    return g->a_words >= (1ull << 32) || g->c_words >= (1ull << 32) ? -1 : 0;
}

/* The model buffer: the header, then the tables the kernels read. */
static int fill_model(FlProjGpu *g) {
    const FlModel *m = g->m;
    const FlProjView *v = &g->v;
    const uint64_t n = v->nc;
    const uint32_t *h = g->hdr;
    uint32_t *w = staging(g, (size_t)g->c_words);
    if (!w) {
        return -1;
    }
    memset(w, 0, (size_t)g->c_words * sizeof(uint32_t));
    memcpy(w, h, sizeof g->hdr);
    for (size_t q = 0; q < n; ++q) {
        w[h[H_INFO] + q] = m->info[q];
        w[h[H_NU] + q] = f2u((float)v->nu[q]);
        for (int k = 0; k < v->nd; ++k) {
            w[h[H_DIF] + (size_t)k * n + q] = f2u((float)v->dif[k][q]);
        }
        w[h[H_MASK] + q] = m->mask[q];
        w[h[H_LBASE] + q] = m->lbase[q];
        w[h[H_WALLOF] + q] = 0xffffffffu;
    }
    for (int k = 0; k < 3; ++k) {
        for (size_t f = 0; f < v->fcount[k]; ++f) {
            w[h[H_FIX + k] + f] = v->fix[k][f];
        }
    }
    for (int l = 0; l < m->nlink; ++l) {
        w[h[H_LSLOT] + (uint32_t)l] = m->lslot[l];
    }
    for (int f = 0; f < 6; ++f) {
        for (int k = 0; k < FL_MAX_FIELDS; ++k) {
            const uint32_t at = h[H_TFACE] + 2u * ((uint32_t)f * FL_MAX_FIELDS + (uint32_t)k);
            w[at] = (uint32_t)m->tface[f].type[k];
            w[at + 1u] = f2u((float)m->tface[f].value[k]);
        }
        const uint32_t at = h[H_FACE] + 8u * (uint32_t)f;
        w[at] = (uint32_t)m->face[f].type;
        w[at + 1u] = (uint32_t)m->face[f].profile;
        for (int c2 = 0; c2 < 3; ++c2) {
            w[at + 2u + (uint32_t)c2] = f2u((float)m->face[f].v[c2]);
        }
        w[at + 5u] = f2u((float)m->face[f].rho);
        w[at + 6u] = f2u((float)m->face[f].ramp);
    }
    for (int s = 0; s < FL_MAX_SLOTS; ++s) {
        for (int k = 0; k < FL_MAX_FIELDS; ++k) {
            const uint32_t at = h[H_TSLOT] + 2u * ((uint32_t)s * FL_MAX_FIELDS + (uint32_t)k);
            w[at] = (uint32_t)m->tslot[s].type[k];
            w[at + 1u] = f2u((float)m->tslot[s].value[k]);
        }
    }
    for (int i = 0; i < FL_MAX_MATS; ++i) {
        w[h[H_BETA] + (uint32_t)i] = f2u((float)m->beta[i]);
        w[h[H_RHOCP] + (uint32_t)i] = f2u((float)m->rhocp[i]);
    }
    for (size_t i = 0; m->grav && i < 3 * n; ++i) {
        w[h[H_GRAV] + i] = f2u((float)m->grav[i]);
    }
    for (size_t i = 0; m->fext && i < 3 * n; ++i) {
        w[h[H_FEXT] + i] = f2u((float)m->fext[i]);
    }
    for (size_t i = 0; m->gsrc && i < (size_t)m->nd * n; ++i) {
        w[h[H_GSRC] + i] = f2u((float)m->gsrc[i]);
    }
    for (size_t i = 0; m->wall_theta && i < n; ++i) {
        w[h[H_WALLT] + i] = f2u((float)m->wall_theta[i]);
    }
    for (int k = 0; k < m->nwall; ++k) {
        w[h[H_WALL] + (uint32_t)k] = m->wall_cell[k];
        w[h[H_WALLOF] + m->wall_cell[k]] = (uint32_t)k;
    }
    uint32_t at = 0;
    for (int k = 0; k < m->nforce; ++k) {
        w[h[H_FDEF] + 2u * (uint32_t)k] = at;
        uint32_t cnt = 0;
        for (int e = 0; e < m->force_count[k]; ++e) {
            const int l = m->force_link[m->force_first[k] + e];
            const int *cv = m->lat.c[m->ldir[l]];
            int axis = -1, nz = 0;
            for (int b = 0; b < 3; ++b) {
                if (cv[b] != 0) {
                    axis = b;
                    ++nz;
                }
            }
            if (nz != 1) {
                continue;
            }
            const uint32_t fl = h[H_FLINK] + 3u * (at + cnt);
            w[fl] = m->lcell[l];
            w[fl + 1u] = (uint32_t)axis;
            w[fl + 2u] = f2u((float)-cv[axis]);
            ++cnt;
        }
        w[h[H_FDEF] + 2u * (uint32_t)k + 1u] = cnt;
        at += cnt;
    }
    for (int k = 0; k < m->nprobe; ++k) {
        for (int c2 = 0; c2 < 8; ++c2) {
            w[h[H_PROBE] + 16u * (uint32_t)k + (uint32_t)c2] = m->probe_cell[k][c2];
            w[h[H_PROBE] + 16u * (uint32_t)k + 8u + (uint32_t)c2] = f2u((float)m->probe_w[k][c2]);
        }
    }
    return hem_gpu_num_upload(g->num, g->model, 0, w, g->c_words * 4u);
}

FlProjGpu *fl_proj_gpu_create(const FlModel *m, FlProj *p, char *err, size_t err_size) {
    if (m->ncell >= (1u << 26)) {
        snprintf(err, err_size, "too many cells for the GPU projection solver (%zu)", m->ncell);
        return NULL;
    }
    FlProjGpu *g = (FlProjGpu *)calloc(1, sizeof *g);
    if (!g) {
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    g->m = m;
    g->cpu = p;
    fl_proj_view(p, &g->v);
    g->stride = 4u * (uint32_t)m->nprobe + 3u * (uint32_t)m->nforce;
    g->tol = fmax(g->v.tol, 1e-5);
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
        fl_proj_gpu_destroy(g);
        return NULL;
    }
    g->kernel =
        hem_gpu_num_add_kernels(g->num, "fluid_proj", hem_embed_fluid_proj_wgsl, k_entries, K_N);
    if (g->kernel < 0) {
        snprintf(err, err_size, "projection shaders: %s", hem_gpu_num_error(g->num));
        fl_proj_gpu_destroy(g);
        return NULL;
    }
    const size_t n = g->v.nc;
    if (layout(g) != 0) {
        snprintf(err, err_size, "the projection solver's grid is too large for the GPU");
        fl_proj_gpu_destroy(g);
        return NULL;
    }
    g->state = hem_gpu_num_buffer(g->num, "proj-state", (g->a_words ? g->a_words : 1) * 4u);
    g->model = hem_gpu_num_buffer(g->num, "proj-model", g->c_words * 4u);
    g->pres = hem_gpu_num_buffer(g->num, "proj-p", (uint64_t)(n ? n : 1) * 4u);
    g->ap = hem_gpu_num_buffer(g->num, "proj-ap", (uint64_t)(n ? n : 1) * 4u);
    g->coef = hem_gpu_num_buffer(g->num, "proj-coef", 4u * (uint64_t)(n ? n : 1) * 4u);
    if (!g->state || !g->model || !g->pres || !g->ap || !g->coef || fill_model(g) != 0) {
        snprintf(err, err_size, "GPU buffers failed");
        fl_proj_gpu_destroy(g);
        return NULL;
    }
    /* the pressure operator and its multigrid levels */
    float *cf = (float *)malloc(4u * (n ? n : 1) * sizeof(float));
    int rc = cf ? 0 : -1;
    for (size_t i = 0; rc == 0 && i < 4u * n; ++i) {
        cf[i] = (float)g->v.coef[i];
    }
    if (rc == 0) {
        rc = hem_gpu_num_upload(g->num, g->coef, 0, cf, 4u * n * 4u);
    }
    free(cf);
    if (rc == 0) {
        g->st = hem_gpu_stencil_create(g->num, g->v.n, g->hdr[H_PER], g->coef, e2, sizeof e2);
        rc = g->st && hem_gpu_stencil_multigrid(g->st, g->v.mg, e2, sizeof e2) == 0 ? 0 : -1;
    }
    if (rc != 0) {
        snprintf(err, err_size, "GPU pressure solve: %s", e2[0] ? e2 : "buffers failed");
        fl_proj_gpu_destroy(g);
        return NULL;
    }
    return g;
}

/* ------------------------------------------------------------------ state */

static int up_floats(FlProjGpu *g, WGPUBuffer b, uint64_t at, const double *src, size_t count) {
    uint32_t *w = staging(g, count);
    if (!w) {
        return -1;
    }
    for (size_t i = 0; i < count; ++i) {
        w[i] = f2u((float)src[i]);
    }
    return count ? hem_gpu_num_upload(g->num, b, at * 4u, w, count * 4u) : 0;
}

static int down_floats(FlProjGpu *g, WGPUBuffer b, uint64_t at, double *dst, size_t count) {
    uint32_t *w = staging(g, count);
    if (!w || (count && hem_gpu_num_download(g->num, b, at * 4u, w, count * 4u) != 0)) {
        return -1;
    }
    for (size_t i = 0; i < count; ++i) {
        dst[i] = u2f(w[i]);
    }
    return 0;
}

int fl_proj_gpu_upload(FlProjGpu *g) {
    const FlProjView *v = &g->v;
    int rc = 0;
    for (int a = 0; a < 3 && rc == 0; ++a) {
        const uint64_t base = g->hdr[H_FOFF + a];
        rc = up_floats(g, g->state, base, v->u[a], v->fcount[a]);
        if (rc == 0) {
            rc = up_floats(g, g->state, base + 3u * v->fcount[a], v->ro[a], v->fcount[a]);
        }
    }
    for (int k = 0; k < v->nd && rc == 0; ++k) {
        rc = up_floats(g, g->state, g->hdr[H_PHI] + (uint64_t)k * v->nc, v->phi[k], v->nc);
        if (rc == 0) {
            rc = up_floats(g, g->state, g->hdr[H_SO] + (uint64_t)k * v->nc, v->so[k], v->nc);
        }
    }
    if (rc == 0) {
        rc = up_floats(g, g->pres, 0, v->p, v->nc);
    }
    return rc;
}

int fl_proj_gpu_download(FlProjGpu *g) {
    const FlProjView *v = &g->v;
    int rc = 0;
    for (int a = 0; a < 3 && rc == 0; ++a) {
        const uint64_t base = g->hdr[H_FOFF + a];
        rc = down_floats(g, g->state, base, v->u[a], v->fcount[a]);
        if (rc == 0) {
            rc = down_floats(g, g->state, base + 3u * v->fcount[a], v->ro[a], v->fcount[a]);
        }
    }
    for (int k = 0; k < v->nd && rc == 0; ++k) {
        rc = down_floats(g, g->state, g->hdr[H_PHI] + (uint64_t)k * v->nc, v->phi[k], v->nc);
        if (rc == 0) {
            rc = down_floats(g, g->state, g->hdr[H_SO] + (uint64_t)k * v->nc, v->so[k], v->nc);
        }
    }
    if (rc == 0) {
        rc = down_floats(g, g->pres, 0, v->p, v->nc);
    }
    return rc;
}

int fl_proj_gpu_upload_fields(FlProjGpu *g) {
    const FlModel *m = g->m;
    int rc = 0;
    if (m->grav) {
        rc = up_floats(g, g->model, g->hdr[H_GRAV], m->grav, 3u * m->ncell);
    }
    if (rc == 0 && m->wall_theta) {
        rc = up_floats(g, g->model, g->hdr[H_WALLT], m->wall_theta, m->ncell);
    }
    if (rc == 0 && m->fext) {
        rc = up_floats(g, g->model, g->hdr[H_FEXT], m->fext, 3u * m->ncell);
    }
    return rc;
}

int fl_proj_gpu_take_wall_heat(FlProjGpu *g, double *acc) {
    const int nw = g->m->nwall;
    if (nw <= 0) {
        return 0;
    }
    double *tmp = (double *)malloc((size_t)nw * sizeof(double));
    int rc = tmp ? down_floats(g, g->state, g->hdr[H_WHEAT], tmp, (size_t)nw) : -1;
    for (int k = 0; rc == 0 && k < nw; ++k) {
        acc[k] += tmp[k];
        tmp[k] = 0.0;
    }
    if (rc == 0) {
        rc = up_floats(g, g->state, g->hdr[H_WHEAT], tmp, (size_t)nw);
    }
    free(tmp);
    return rc;
}

int fl_proj_gpu_get_mac(FlProjGpu *g, float *mac) {
    const uint64_t cnt = (uint64_t)FL_NMAC(g->m) * g->v.nc;
    return cnt ? hem_gpu_num_download(g->num, g->state, (uint64_t)g->hdr[H_MAC] * 4u, mac, cnt * 4u)
               : 0;
}

/* ------------------------------------------------------------------ stepping */

static int run(FlProjGpu *g, int k, WGPUBuffer a, WGPUBuffer b, const HemGpuNumParams *p,
               uint64_t items) {
    return hem_gpu_num_run(g->num, g->kernel + k, a, b, g->model, p, items);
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

/* the centre velocities and the macroscopic values (recorded) */
static int macro(FlProjGpu *g) {
    HemGpuNumParams p = params(0, 0, 0, 0.0);
    return run(g, K_CENTRE, g->state, NULL, &p, g->v.nc) != 0 ||
                   run(g, K_MAC, g->state, g->pres, &p, g->v.nc) != 0
               ? -1
               : 0;
}

static int one_step(FlProjGpu *g, HemSolveStats *ss) {
    const FlProjView *v = &g->v;
    const FlModel *m = g->m;
    const double t = *v->t;
    const uint32_t old = (uint32_t)*v->have_old;
    for (uint32_t a = 0; a < 3; ++a) {
        HemGpuNumParams p = params(a, 0, 0, t);
        if (run(g, K_MOMENTUM, g->state, NULL, &p, v->fcount[a]) != 0) {
            return -1;
        }
    }
    for (uint32_t k = 0; k < (uint32_t)v->nd; ++k) {
        if (k == 0 && m->field0 && m->nwall > 0) {
            HemGpuNumParams p = params(0, 0, 0, t);
            if (run(g, K_WALL_HEAT, g->state, NULL, &p, (uint64_t)m->nwall) != 0) {
                return -1;
            }
        }
        for (uint32_t a = 0; a < 3; ++a) {
            HemGpuNumParams p = params(a, k, 0, t);
            if (run(g, K_SCALAR_FLUX, g->state, NULL, &p, v->fcount[a]) != 0) {
                return -1;
            }
        }
        HemGpuNumParams p = params(0, k, old, t);
        if (run(g, K_SCALAR_UPDATE, g->state, NULL, &p, v->nc) != 0) {
            return -1;
        }
    }
    for (uint32_t a = 0; a < 3; ++a) {
        HemGpuNumParams p = params(a, 0, old, t + 1.0);
        if (run(g, K_PREDICT, g->state, NULL, &p, v->fcount[a]) != 0) {
            return -1;
        }
    }
    for (uint32_t a = 0; a < 3; ++a) {
        HemGpuNumParams p = params(a, 0, 0, t + 1.0);
        if (run(g, K_BC_OPEN, g->state, NULL, &p, v->fcount[a]) != 0) {
            return -1;
        }
    }
    *v->have_old = 1;
    *v->t = t + 1.0;
    /* the correction's right side b - A p, solved from zero, added */
    WGPUBuffer b = hem_gpu_stencil_b(g->st), x = hem_gpu_stencil_x(g->st);
    HemGpuNumParams p0 = params(0, 0, 0, t);
    if (run(g, K_DIVERGENCE, g->state, b, &p0, v->nc) != 0 ||
        hem_gpu_stencil_apply(g->st, 1.0, g->pres, g->ap) != 0 ||
        run(g, K_RHS_LESS, g->ap, b, &p0, v->nc) != 0) {
        return -1;
    }
    const int rc = hem_gpu_stencil_mgpcg(g->st, 1, g->tol, v->max_iter, ss);
    if (rc < 0 || run(g, K_P_ADD, g->pres, x, &p0, v->nc) != 0) {
        return -1;
    }
    for (uint32_t a = 0; a < 3; ++a) {
        HemGpuNumParams p = params(a, 0, 0, t);
        if (run(g, K_CORRECT, g->state, g->pres, &p, v->fcount[a]) != 0) {
            return -1;
        }
    }
    *v->last_iter = ss->iterations;
    *v->last_res = ss->rel_residual;
    return rc;
}

int fl_proj_gpu_run(FlProjGpu *g, int steps, const uint8_t *sample, float *rec, int *rows,
                    char *err, size_t err_size) {
    const FlModel *m = g->m;
    *rows = 0;
    int short_solve = 0;
    for (int s = 0; s < steps; ++s) {
        HemSolveStats ss;
        const int rc = one_step(g, &ss);
        if (rc < 0) {
            snprintf(err, err_size, "GPU projection step failed: %s",
                     hem_gpu_num_error(g->num) ? hem_gpu_num_error(g->num) : "pressure solve");
            return -1;
        }
        short_solve |= rc == 1;
        if (sample && sample[s] && (m->nprobe || m->nforce) && *rows < (int)BATCH) {
            HemGpuNumParams p = params(0, 0, 0, 0.0);
            p.cz = (uint32_t)*rows;
            if (macro(g) != 0 ||
                (m->nprobe && run(g, K_PROBE, g->state, NULL, &p, (uint64_t)m->nprobe) != 0) ||
                (m->nforce && run(g, K_FORCE, g->state, g->pres, &p, (uint64_t)m->nforce) != 0)) {
                snprintf(err, err_size, "GPU records failed");
                return -1;
            }
            ++*rows;
        }
    }
    if (macro(g) != 0 || hem_gpu_num_flush(g->num) != 0) {
        snprintf(err, err_size, "GPU projection failed: %s",
                 hem_gpu_num_error(g->num) ? hem_gpu_num_error(g->num) : "flush");
        return -1;
    }
    if (*rows > 0 && g->stride > 0 &&
        hem_gpu_num_download(g->num, g->state, (uint64_t)g->hdr[H_REC] * 4u, rec,
                             (uint64_t)*rows * g->stride * 4u) != 0) {
        snprintf(err, err_size, "GPU read failed");
        return -1;
    }
    return short_solve;
}
