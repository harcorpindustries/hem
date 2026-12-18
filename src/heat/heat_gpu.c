/*
 * Heat conduction on the GPU (shaders/heat.wgsl) in single precision, with the shared numerics'
 * conjugate-gradient solver for the implicit schemes. Mirrors heat_cpu.c step for step.
 */
#include "heat/heat.h"

#include "embed/heat_rays_wgsl.h"
#include "embed/heat_wgsl.h"
#include "gpu/gpu_context.h"
#include "numerics/gpu_num.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    K_NET = 0,
    K_COMMIT,
    K_EXPLICIT,
    K_PC_EXPLICIT,
    K_PC_SAVE,
    K_PC_RHS,
    K_PC_UPDATE,
    K_PC_FINISH,
    K_N
};

/* sections of the model buffer, in units of n floats (heat.wgsl) */
enum {
    M_COEF = 0,
    M_GB = 4,
    M_SB,
    M_RC,
    M_TR,
    M_CV,
    M_P,
    M_FB,
    M_HR,
    M_ACC,
    M_ACCC,
    M_LC, /* phase change: latent heat per cell, melting point, enthalpy and the step's start */
    M_TM,
    M_H,
    M_H0,
    M_L0,
    M_FB0,
    M_TOTAL
};

#define AHEAD 8u /* explicit steps queued on the GPU before the host waits for the oldest */

struct HeatGpu {
    HemGpu gpu;
    int have_gpu;
    HemGpuNum *num;
    HemGpuStencil *st;
    int kernel;      /* id of heat_net; the others follow */
    int rays_kernel; /* heat_rays (radiation exchange) */
    uint32_t n, dims[3];
    unsigned periodic;
    double t0, mushy;
    WGPUBuffer theta, model;
    float *host;       /* staging for uploads (10 n floats) */
    float *theta_host; /* theta after the last step, once read back */
    int stale;         /* theta_host is behind the GPU: read it back before use */
    /* from the model as uploaded: the source power, whether any cell radiates (then the
     * explicit stable step depends on the temperatures) and the stable step otherwise */
    double psum, stable;
    int radiates;
    /* explicit steps read nothing back: they are queued, at most AHEAD submits deep */
    uint64_t ahead[AHEAD];
    unsigned nahead;
};

const char *heat_gpu_adapter(const HeatGpu *g) {
    return g ? g->gpu.adapter_name : "";
}

void heat_gpu_destroy(HeatGpu *g) {
    if (!g) {
        return;
    }
    hem_gpu_stencil_destroy(g->st);
    if (g->num) {
        WGPUBuffer bs[2] = {g->theta, g->model};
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
    free(g->theta_host);
    free(g);
}

HeatGpu *heat_gpu_create(const HeatModel *m, char *err, size_t err_size) {
    if (m->ncell > 0x0FFFFFFFu) {
        snprintf(err, err_size, "too many cells for the GPU heat solver");
        return NULL;
    }
    HeatGpu *g = (HeatGpu *)calloc(1, sizeof *g);
    if (!g) {
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    g->n = (uint32_t)m->ncell;
    memcpy(g->dims, m->n, sizeof g->dims);
    g->periodic = m->periodic;
    g->t0 = m->t0;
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
    const uint64_t model_bytes = (uint64_t)M_TOTAL * g->n * 4u;
    if (g->gpu.limits.maxStorageBufferBindingSize &&
        model_bytes > g->gpu.limits.maxStorageBufferBindingSize) {
        snprintf(err, err_size,
                 "the region (%u cells) needs %.0f MB per GPU buffer; the GPU "
                 "allows %.0f MB",
                 g->n, (double)model_bytes / 1e6,
                 (double)g->gpu.limits.maxStorageBufferBindingSize / 1e6);
        heat_gpu_destroy(g);
        return NULL;
    }
    g->num = hem_gpu_num_create(&g->gpu, 1u << 16, err, err_size);
    if (!g->num) {
        heat_gpu_destroy(g);
        return NULL;
    }
    static const char *const entries[K_N] = {"heat_net",         "heat_commit",   "heat_explicit",
                                             "heat_pc_explicit", "heat_pc_save",  "heat_pc_rhs",
                                             "heat_pc_update",   "heat_pc_finish"};
    g->kernel = hem_gpu_num_add_kernels(g->num, "heat", hem_embed_heat_wgsl, entries, K_N);
    static const char *const rays[1] = {"heat_rays"};
    g->rays_kernel = g->kernel >= 0 ? hem_gpu_num_add_kernels(g->num, "heat_rays",
                                                              hem_embed_heat_rays_wgsl, rays, 1)
                                    : -1;
    g->theta = hem_gpu_num_buffer(g->num, "heat-theta", (uint64_t)g->n * 4u);
    g->model = hem_gpu_num_buffer(g->num, "heat-model", model_bytes);
    g->host = (float *)calloc((size_t)g->n * (M_TM + 1), sizeof(float));
    g->theta_host = (float *)calloc(g->n ? g->n : 1, sizeof(float));
    if (g->kernel < 0 || g->rays_kernel < 0 || !g->theta || !g->model || !g->host ||
        !g->theta_host) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "heat GPU set-up failed: %s", e ? e : "out of memory");
        heat_gpu_destroy(g);
        return NULL;
    }
    g->st = hem_gpu_stencil_create(g->num, g->dims, g->periodic, g->model, err, err_size);
    if (!g->st) {
        heat_gpu_destroy(g);
        return NULL;
    }
    return g;
}

/* What the stepper needs from the model each step, worked out once per upload: the total source
 * power (summed in the order the step used to sum it) and, when no cell radiates, the stable
 * explicit step (heat_model_stable_dt does not depend on the temperature then). */
static void model_sums(HeatGpu *g, const HeatModel *m) {
    g->psum = 0.0;
    g->radiates = 0;
    for (size_t q = 0; q < m->ncell; ++q) {
        g->psum += m->p[q];
        g->radiates |= m->cell_mat[q] >= 0 && m->rc[q] != 0.0;
    }
    g->stable = g->radiates ? NAN : heat_model_stable_dt(m, 0.0);
}

/* Bring theta_host up to date (one readback; nothing when it is). */
static int sync_theta(HeatGpu *g) {
    if (!g->stale) {
        return 0;
    }
    if (hem_gpu_num_download(g->num, g->theta, 0, g->theta_host, (uint64_t)g->n * 4u) != 0) {
        return -1;
    }
    g->stale = 0;
    g->nahead = 0;
    return 0;
}

static int upload_sections(HeatGpu *g, int first, int count) {
    return hem_gpu_num_upload(g->num, g->model, (uint64_t)first * g->n * 4u,
                              g->host + (size_t)first * g->n, (uint64_t)count * g->n * 4u);
}

int heat_gpu_upload_model(HeatGpu *g, const HeatModel *m) {
    const size_t n = g->n;
    float *h = g->host;
    for (size_t q = 0; q < n; ++q) {
        h[4 * q] = 0.0f; /* the diagonal is written by heat_net */
        for (int a = 1; a < 4; ++a) {
            h[4 * q + (size_t)a] = (float)m->coef[4 * q + (size_t)a];
        }
        h[M_GB * n + q] = (float)m->gb[q];
        h[M_SB * n + q] = (float)m->sb[q];
        h[M_RC * n + q] = (float)m->rc[q];
        h[M_TR * n + q] = (float)m->tr[q];
        h[M_CV * n + q] = (float)m->cv[q];
        h[M_P * n + q] = (float)m->p[q];
    }
    if (upload_sections(g, 0, M_P + 1) != 0) {
        return -1;
    }
    model_sums(g, m);
    g->mushy = m->mushy > 0.0 ? m->mushy : 1.0;
    for (size_t q = 0; q < n; ++q) {
        h[M_LC * n + q] = m->lc ? (float)m->lc[q] : 0.0f;
        h[M_TM * n + q] = m->tm ? (float)m->tm[q] : 0.0f;
    }
    return upload_sections(g, M_LC, 2);
}

int heat_gpu_upload_power(HeatGpu *g, const HeatModel *m) {
    for (size_t q = 0; q < g->n; ++q) {
        g->host[M_P * (size_t)g->n + q] = (float)m->p[q];
    }
    g->psum = 0.0;
    for (size_t q = 0; q < m->ncell; ++q) {
        g->psum += m->p[q];
    }
    return upload_sections(g, M_P, 1);
}

int heat_gpu_set_state(HeatGpu *g, const float *theta, const float *acc2) {
    const uint64_t bytes = (uint64_t)g->n * 4u;
    memcpy(g->theta_host, theta, (size_t)bytes);
    g->stale = 0;
    if (hem_gpu_num_upload(g->num, g->theta, 0, theta, bytes) != 0) {
        return -1;
    }
    return hem_gpu_num_upload(g->num, g->model, (uint64_t)M_ACC * bytes, acc2, 2 * bytes);
}

int heat_gpu_get_theta(HeatGpu *g, float *theta) {
    if (sync_theta(g) != 0) {
        return -1;
    }
    memcpy(theta, g->theta_host, (size_t)g->n * sizeof(float));
    return 0;
}

int heat_gpu_set_enthalpy(HeatGpu *g, const float *h) {
    return hem_gpu_num_upload(g->num, g->model, (uint64_t)M_H * g->n * 4u, h, (uint64_t)g->n * 4u);
}

int heat_gpu_set_enthalpy_d(HeatGpu *g, const double *h, size_t n) {
    float *f = (float *)malloc((n ? n : 1) * sizeof(float));
    if (!f) {
        return -1;
    }
    for (size_t q = 0; q < n; ++q) {
        f[q] = (float)h[q];
    }
    const int rc = heat_gpu_set_enthalpy(g, f);
    free(f);
    return rc;
}

int heat_gpu_get_enthalpy(HeatGpu *g, float *h) {
    return hem_gpu_num_download(g->num, g->model, (uint64_t)M_H * g->n * 4u, h,
                                (uint64_t)g->n * 4u);
}

int heat_gpu_get_acc(HeatGpu *g, float *acc2) {
    const uint64_t bytes = (uint64_t)g->n * 4u;
    return hem_gpu_num_download(g->num, g->model, (uint64_t)M_ACC * bytes, acc2, 2 * bytes);
}

static HemGpuNumParams params(const HeatGpu *g, double x, double beta) {
    HemGpuNumParams p;
    memset(&p, 0, sizeof p);
    p.nx = g->dims[0];
    p.ny = g->dims[1];
    p.nz = g->dims[2];
    p.n = g->n;
    p.u2 = g->periodic;
    p.ga[0] = (float)x;
    p.ga[1] = (float)beta;
    p.ga[2] = (float)g->t0;
    p.ga[3] = (float)g->mushy;
    return p;
}

static int run(HeatGpu *g, int k, WGPUBuffer b, const HemGpuNumParams *p) {
    return hem_gpu_num_run(g->num, g->kernel + k, g->theta, b, g->model, p, g->n);
}

int heat_gpu_step(HeatGpu *g, const HeatModel *m, const HeatConfig *cfg, double dt,
                  double *energy_source, HeatStepStats *st, char *err, size_t err_size) {
    memset(st, 0, sizeof *st);
    st->converged = 1;
    const double psum = g->psum;
    WGPUBuffer net = hem_gpu_stencil_b(g->st), delta = hem_gpu_stencil_x(g->st);
    int rc = 0;
    if (cfg->scheme == HEAT_EXPLICIT) {
        double stable = g->stable;
        if (g->radiates) {
            /* radiation: the stable step follows the hottest cell, so theta comes back */
            if (sync_theta(g) != 0) {
                snprintf(err, err_size, "GPU heat step failed: %s", hem_gpu_num_error(g->num));
                return -1;
            }
            double tmax = 0.0;
            for (size_t q = 0; q < m->ncell; ++q) {
                if (m->cell_mat[q] >= 0) {
                    tmax = fmax(tmax, fmax(m->t0 + g->theta_host[q], m->tr[q]));
                }
            }
            stable = heat_model_stable_dt(m, 1.25 * tmax);
        }
        const double limit = cfg->safety * stable;
        double nsub = isfinite(limit) && limit > 0.0 ? ceil(dt / limit * (1.0 - 1e-12)) : 1.0;
        nsub = nsub < 1.0 ? 1.0 : nsub;
        if (nsub > 1e8) {
            snprintf(err, err_size,
                     "explicit stepping would need %.3g sub-steps in %g s (stable step %.3g s): "
                     "use an implicit scheme",
                     nsub, dt, limit);
            return -1;
        }
        const long ns = (long)nsub;
        const double h = dt / (double)ns;
        const HemGpuNumParams pn = params(g, 0.0, 0.0), pe = params(g, h, 0.0);
        const int ke = m->lc ? K_PC_EXPLICIT : K_EXPLICIT;
        for (long s = 0; rc == 0 && s < ns; ++s) {
            rc = run(g, K_NET, net, &pn) != 0 || run(g, ke, net, &pe) != 0 ? -1 : 0;
            *energy_source += h * psum;
        }
        st->substeps = (int)ns;
    } else if (m->lc && cfg->scheme == HEAT_STEADY) {
        snprintf(err, err_size, "a steady state with phase change runs on the CPU");
        return -1;
    } else if (m->lc) {
        /* Newton with enthalpy correction (heat_cpu_step_enthalpy) */
        const double beta = cfg->scheme == HEAT_CRANK_NICOLSON ? 0.5 : 1.0;
        HemGpuNumParams pn = params(g, 1.0 / dt, beta), pf = params(g, 1.0 / dt, beta);
        pf.gb[0] = (float)dt;
        rc = run(g, K_NET, net, &pn) != 0 || run(g, K_PC_SAVE, net, &pn) != 0 ? -1 : 0;
        st->converged = 0;
        for (int it = 0; rc == 0 && it < cfg->newton_iterations; ++it) {
            HemSolveStats ss;
            memset(&ss, 0, sizeof ss);
            int r = run(g, K_NET, net, &pn) != 0 || run(g, K_PC_RHS, net, &pn) != 0 ? -1 : 0;
            r = r == 0 ? hem_gpu_stencil_solve(g->st, beta, 1, cfg->tolerance, cfg->max_iterations,
                                               &ss)
                       : -1;
            if (r < 0 || run(g, K_PC_UPDATE, delta, &pn) != 0) {
                rc = -1;
                break;
            }
            st->iterations += ss.iterations;
            st->rel_residual = ss.rel_residual;
            st->newton = it + 1;
            double dd = 0.0;
            if (hem_gpu_num_sumsq(g->num, delta, g->n, &dd) != 0) {
                rc = -1;
                break;
            }
            if (sqrt(dd) <= cfg->newton_tolerance) {
                st->converged = 1;
                break;
            }
        }
        if (rc == 0 && (run(g, K_NET, net, &pn) != 0 || run(g, K_PC_FINISH, net, &pf) != 0)) {
            rc = -1;
        }
        *energy_source += dt * psum;
    } else if (cfg->scheme == HEAT_STEADY) {
        const HemGpuNumParams pn = params(g, 0.0, 1.0), pc = params(g, 0.0, 1.0);
        for (int it = 0; rc == 0 && it < cfg->newton_iterations; ++it) {
            HemSolveStats ss;
            memset(&ss, 0, sizeof ss);
            int r = run(g, K_NET, net, &pn);
            r = r == 0
                    ? hem_gpu_stencil_solve(g->st, 1.0, 1, cfg->tolerance, cfg->max_iterations, &ss)
                    : -1;
            if (r < 0 || run(g, K_COMMIT, delta, &pc) != 0) {
                rc = -1;
                break;
            }
            st->iterations += ss.iterations;
            st->rel_residual = ss.rel_residual;
            st->newton = it + 1;
            double dd = 0.0;
            if (hem_gpu_num_sumsq(g->num, delta, g->n, &dd) != 0) {
                rc = -1;
                break;
            }
            st->converged = r == 0 && sqrt(dd) <= cfg->newton_tolerance;
            if (st->converged) {
                break;
            }
        }
    } else {
        const double beta = cfg->scheme == HEAT_CRANK_NICOLSON ? 0.5 : 1.0;
        const HemGpuNumParams pn = params(g, 1.0 / dt, beta), pc = params(g, dt, beta);
        HemSolveStats ss;
        memset(&ss, 0, sizeof ss);
        int r = run(g, K_NET, net, &pn);
        r = r == 0 ? hem_gpu_stencil_solve(g->st, beta, 1, cfg->tolerance, cfg->max_iterations, &ss)
                   : -1;
        if (r < 0 || run(g, K_COMMIT, delta, &pc) != 0) {
            rc = -1;
        }
        st->iterations = ss.iterations;
        st->rel_residual = ss.rel_residual;
        st->converged = r == 0;
        *energy_source += dt * psum;
    }
    /* theta stays on the GPU until someone reads it (heat_gpu_get_theta). A step that read
     * nothing back (explicit) is only queued: the host waits for the step AHEAD steps back, so
     * the queue stays short and the GPU never runs dry. */
    g->stale = 1;
    if (rc == 0 && cfg->scheme == HEAT_EXPLICIT) {
        uint64_t idx = 0;
        rc = hem_gpu_num_submit(g->num, &idx);
        if (rc == 0 && g->nahead >= AHEAD) {
            rc = hem_gpu_num_wait(g->num, g->ahead[g->nahead % AHEAD]);
        }
        g->ahead[g->nahead++ % AHEAD] = idx;
    }
    if (rc != 0) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "GPU heat step failed: %s", e ? e : "unknown error");
    }
    return rc;
}

/* ------------------------------------------------------------------ radiation exchange rays */

static void release(HemGpuNum *num, WGPUBuffer b) {
    if (b) {
        hem_gpu_num_forget(num, b);
        wgpuBufferRelease(b);
    }
}

int heat_gpu_cast_rays(HeatGpu *g, const HeatModel *m, int32_t *hits, char *err, size_t err_size) {
    const size_t np = (size_t)m->npatch, nc = m->ncell;
    const int rays = m->rays;
    if (nc >= (1u << 24) || np >= (1u << 24)) {
        snprintf(err, err_size, "too many cells for the GPU rays");
        return -1;
    }
    /* the cell table, then the shapes (16 floats each, region coordinates), then each patch's
     * shape and body side (2 floats each) */
    const size_t ns = (size_t)(m->nshape > 0 ? m->nshape : 0);
    const size_t off_shape = 7 * nc, off_side = off_shape + 16 * ns, ncf = off_side + 2 * np;
    float *cells = (float *)calloc(ncf ? ncf : 1, sizeof(float));
    float *pts = (float *)calloc(12 * (np ? np : 1), sizeof(float));
    /* patches per batch: at most about 4 million rays at once */
    size_t batch = (size_t)(4u << 20) / (size_t)(rays > 0 ? rays : 1);
    batch = batch < 1 ? 1 : (batch > np ? np : batch);
    float *out = (float *)malloc(batch * (size_t)rays * sizeof(float));
    if (!cells || !pts || !out) {
        free(cells);
        free(pts);
        free(out);
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    for (size_t q = 0; q < nc; ++q) {
        cells[7 * q] = m->cell_mat[q] >= 0 ? 1.0f : 0.0f;
        for (int f = 0; f < 6; ++f) {
            cells[7 * q + 1 + (size_t)f] = (float)m->patch_of[6 * q + (size_t)f];
        }
    }
    for (size_t s = 0; s < ns; ++s) {
        const HemShape *sh = &m->shape[s];
        float *o = cells + off_shape + 16 * s;
        o[0] = (float)sh->type;
        o[1] = (float)sh->axis;
        o[2] = (float)sh->radius;
        o[3] = (float)sh->height;
        for (int b = 0; b < 3; ++b) {
            /* region coordinates, subtracted in double so the floats keep their precision */
            o[4 + b] = (float)(sh->center[b] - m->origin[b]);
            o[7 + b] = (float)(sh->min[b] - m->origin[b]);
            o[10 + b] = (float)(sh->max[b] - m->origin[b]);
        }
    }
    for (size_t i = 0; i < np; ++i) {
        const HeatPatch *pt = &m->patch[i];
        const int curved = pt->shape >= 0 && (size_t)pt->shape < ns &&
                           m->shape[pt->shape].type <= HEM_SHAPE_CYLINDER;
        cells[off_side + 2 * i] = curved ? (float)pt->shape : -1.0f;
        cells[off_side + 2 * i + 1] = (float)pt->body_sign;
        pts[12 * i + 9] = curved ? (float)pt->shape : -1.0f;
        pts[12 * i + 10] = (float)pt->body_sign;
        pts[12 * i] = (float)pt->cell;
        pts[12 * i + 1] = (float)pt->axis;
        pts[12 * i + 2] = (float)pt->dir;
        for (int b = 0; b < 3; ++b) {
            pts[12 * i + 3 + (size_t)b] = (float)pt->normal[b];
            pts[12 * i + 6 + (size_t)b] = (float)pt->shift[b];
        }
    }
    WGPUBuffer bc = hem_gpu_num_buffer(g->num, "rays-cells", (uint64_t)ncf * 4u);
    WGPUBuffer bp = hem_gpu_num_buffer(g->num, "rays-patches", (uint64_t)batch * 48u);
    WGPUBuffer bo = hem_gpu_num_buffer(g->num, "rays-hits", (uint64_t)batch * (uint64_t)rays * 4u);
    int rc = bc && bp && bo ? 0 : -1;
    if (rc == 0) {
        rc = hem_gpu_num_upload(g->num, bc, 0, cells, (uint64_t)ncf * 4u);
    }
    for (size_t first = 0; rc == 0 && first < np; first += batch) {
        const size_t cnt = np - first < batch ? np - first : batch;
        /* the patches of this batch, numbered from `first` for the counters: shift by
         * offsetting the Philox counter's patch word through u1 / gb */
        HemGpuNumParams p;
        memset(&p, 0, sizeof p);
        p.nx = m->n[0];
        p.ny = m->n[1];
        p.nz = m->n[2];
        p.n = (uint32_t)(cnt * (size_t)rays);
        p.u0 = (uint32_t)rays;
        p.u1 = (uint32_t)np;
        p.u2 = m->periodic;
        p.u3 = (uint32_t)m->seed;
        p.color = (uint32_t)(m->seed >> 32);
        p.cx = (uint32_t)first; /* index of the batch's first patch */
        p.cy = (uint32_t)off_shape;
        p.cz = (uint32_t)off_side;
        for (int b = 0; b < 3; ++b) {
            p.ga[b] = (float)m->h[b];
        }
        rc = hem_gpu_num_upload(g->num, bp, 0, pts + 12 * first, (uint64_t)cnt * 48u);
        if (rc == 0) {
            rc = hem_gpu_num_run(g->num, g->rays_kernel, bp, bo, bc, &p, p.n);
        }
        if (rc == 0) {
            rc = hem_gpu_num_download(g->num, bo, 0, out, (uint64_t)p.n * 4u);
        }
        for (size_t t = 0; rc == 0 && t < (size_t)p.n; ++t) {
            hits[first * (size_t)rays + t] = (int32_t)out[t];
        }
    }
    release(g->num, bc);
    release(g->num, bp);
    release(g->num, bo);
    free(cells);
    free(pts);
    free(out);
    if (rc != 0) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "GPU rays failed: %s", e ? e : "out of memory");
    }
    return rc;
}
