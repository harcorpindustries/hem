/*
 * Heat conduction on the GPU (shaders/heat.wgsl) in single precision, with the shared numerics'
 * conjugate-gradient solver for the implicit schemes. Mirrors heat_cpu.c step for step.
 */
#include "heat/heat.h"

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

struct HeatGpu {
    HemGpu gpu;
    int have_gpu;
    HemGpuNum *num;
    HemGpuStencil *st;
    int kernel; /* id of heat_net; the others follow */
    uint32_t n, dims[3];
    unsigned periodic;
    double t0, mushy;
    WGPUBuffer theta, model;
    float *host;       /* staging for uploads (10 n floats) */
    float *theta_host; /* theta after the last step */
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
    g->theta = hem_gpu_num_buffer(g->num, "heat-theta", (uint64_t)g->n * 4u);
    g->model = hem_gpu_num_buffer(g->num, "heat-model", model_bytes);
    g->host = (float *)calloc((size_t)g->n * (M_TM + 1), sizeof(float));
    g->theta_host = (float *)calloc(g->n ? g->n : 1, sizeof(float));
    if (g->kernel < 0 || !g->theta || !g->model || !g->host || !g->theta_host) {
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
    return upload_sections(g, M_P, 1);
}

int heat_gpu_set_state(HeatGpu *g, const float *theta, const float *acc2) {
    const uint64_t bytes = (uint64_t)g->n * 4u;
    memcpy(g->theta_host, theta, (size_t)bytes);
    if (hem_gpu_num_upload(g->num, g->theta, 0, theta, bytes) != 0) {
        return -1;
    }
    return hem_gpu_num_upload(g->num, g->model, (uint64_t)M_ACC * bytes, acc2, 2 * bytes);
}

int heat_gpu_get_theta(HeatGpu *g, float *theta) {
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
    double psum = 0.0;
    for (size_t q = 0; q < m->ncell; ++q) {
        psum += m->p[q];
    }
    WGPUBuffer net = hem_gpu_stencil_b(g->st), delta = hem_gpu_stencil_x(g->st);
    int rc = 0;
    if (cfg->scheme == HEAT_EXPLICIT) {
        double tmax = 0.0;
        for (size_t q = 0; q < m->ncell; ++q) {
            if (m->cell_mat[q] >= 0) {
                tmax = fmax(tmax, fmax(m->t0 + g->theta_host[q], m->tr[q]));
            }
        }
        const double limit = cfg->safety * heat_model_stable_dt(m, 1.25 * tmax);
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
    if (rc == 0 &&
        hem_gpu_num_download(g->num, g->theta, 0, g->theta_host, (uint64_t)g->n * 4u) != 0) {
        rc = -1;
    }
    if (rc != 0) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "GPU heat step failed: %s", e ? e : "unknown error");
    }
    return rc;
}
