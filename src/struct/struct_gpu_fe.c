/*
 * Statics on the GPU: the finite-element operator K x as a gather over each node's eight
 * elements (shaders/struct.wgsl, fe_apply), solved by the shared matrix-free conjugate
 * gradients (numerics/gpu_num.h, hem_gpu_pcg_*) with the diagonal as preconditioner, in single
 * precision. The right-hand side, the stresses and the energies are formed on the CPU in double
 * precision from the solution read back.
 */
#include "struct/struct.h"

#include "embed/struct_wgsl.h"
#include "gpu/gpu_context.h"
#include "numerics/gpu_num.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct SmGpuFe {
    HemGpu gpu;
    int have_gpu;
    HemGpuNum *num;
    HemGpuPcg *pcg;
    int kernel;
    WGPUBuffer model, inv_diag;
    uint32_t n[3], np, ndof;
    float *host;
};

void sm_gpu_fe_destroy(SmGpuFe *g) {
    if (!g) {
        return;
    }
    hem_gpu_pcg_destroy(g->pcg);
    if (g->num) {
        WGPUBuffer bs[2] = {g->model, g->inv_diag};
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

static float u2f(uint32_t u) {
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static int fe_apply_cb(void *ctx, WGPUBuffer x, WGPUBuffer y) {
    SmGpuFe *g = (SmGpuFe *)ctx;
    HemGpuNumParams p;
    memset(&p, 0, sizeof p);
    p.nx = g->n[0];
    p.ny = g->n[1];
    p.nz = g->n[2];
    p.n = g->np;
    return hem_gpu_num_run(g->num, g->kernel, x, y, g->model, &p, g->np);
}

SmGpuFe *sm_gpu_fe_create(const SmFe *fe, char *err, size_t err_size) {
    SmGpuFe *g = (SmGpuFe *)calloc(1, sizeof *g);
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
    memcpy(g->n, fe->n, sizeof g->n);
    g->np = (uint32_t)fe->np;
    g->ndof = (uint32_t)fe->ndof;
    const uint64_t o_mat = 4, o_fix = o_mat + fe->ncell, o_ke = o_fix + fe->ndof;
    const uint64_t len = o_ke + 576u * (uint64_t)(fe->nmat ? fe->nmat : 1);
    if (len * 4u > g->gpu.limits.maxStorageBufferBindingSize &&
        g->gpu.limits.maxStorageBufferBindingSize) {
        snprintf(err, err_size, "the region needs %.0f MB per GPU buffer; the GPU allows %.0f MB",
                 (double)len * 4e-6, (double)g->gpu.limits.maxStorageBufferBindingSize / 1e6);
        sm_gpu_fe_destroy(g);
        return NULL;
    }
    g->num = hem_gpu_num_create(&g->gpu, 1u << 12, err, err_size);
    if (!g->num) {
        sm_gpu_fe_destroy(g);
        return NULL;
    }
    static const char *const entries[1] = {"fe_apply"};
    g->kernel = hem_gpu_num_add_kernels(g->num, "struct-fe", hem_embed_struct_wgsl, entries, 1);
    g->model = hem_gpu_num_buffer(g->num, "fe-model", len * 4u);
    g->inv_diag = hem_gpu_num_buffer(g->num, "fe-inv-diag", (uint64_t)g->ndof * 4u);
    g->pcg = g->kernel >= 0 ? hem_gpu_pcg_create(g->num, g->ndof, err, err_size) : NULL;
    g->host = (float *)malloc((len > g->ndof ? len : g->ndof) * sizeof(float));
    if (g->kernel < 0 || !g->model || !g->inv_diag || !g->pcg || !g->host) {
        if (g->kernel < 0) {
            snprintf(err, err_size, "struct GPU set-up failed: %s", hem_gpu_num_error(g->num));
        }
        sm_gpu_fe_destroy(g);
        return NULL;
    }
    float *s = g->host;
    memset(s, 0, len * sizeof(float));
    s[0] = u2f((uint32_t)o_mat);
    s[1] = u2f((uint32_t)o_fix);
    s[2] = u2f((uint32_t)o_ke);
    for (size_t c = 0; c < fe->ncell; ++c) {
        int32_t m = fe->emat[c];
        memcpy(&s[o_mat + c], &m, 4);
    }
    for (size_t d = 0; d < fe->ndof; ++d) {
        s[o_fix + d] = fe->fixed[d] ? 1.0f : 0.0f;
    }
    for (size_t i = 0; i < 576u * (size_t)fe->nmat; ++i) {
        s[o_ke + i] = (float)fe->ke[i];
    }
    int rc = hem_gpu_num_upload(g->num, g->model, 0, s, len * 4u);
    for (size_t d = 0; d < fe->ndof; ++d) {
        s[d] = (float)(1.0 / fe->diag[d]);
    }
    rc |= hem_gpu_num_upload(g->num, g->inv_diag, 0, s, (uint64_t)g->ndof * 4u);
    if (rc != 0 || hem_gpu_num_flush(g->num) != 0) {
        snprintf(err, err_size, "struct GPU upload failed: %s", hem_gpu_num_error(g->num));
        sm_gpu_fe_destroy(g);
        return NULL;
    }
    return g;
}

/* One single-precision solve K d = r on the GPU from zero, to relative residual inner_tol. */
static int gpu_inner(SmGpuFe *g, const double *r, double *d, double inner_tol, int max_iter,
                     HemSolveStats *stats) {
    float *s = g->host;
    for (uint32_t i = 0; i < g->ndof; ++i) {
        s[i] = (float)r[i];
    }
    if (hem_gpu_num_upload(g->num, hem_gpu_pcg_b(g->pcg), 0, s, (uint64_t)g->ndof * 4u) != 0) {
        return -1;
    }
    HemGpuOp op = {fe_apply_cb, NULL, g->inv_diag, g};
    const int rc = hem_gpu_pcg_solve(g->pcg, &op, 1, inner_tol, max_iter, stats);
    if (rc < 0 ||
        hem_gpu_num_download(g->num, hem_gpu_pcg_x(g->pcg), 0, s, (uint64_t)g->ndof * 4u) != 0) {
        return -1;
    }
    for (uint32_t i = 0; i < g->ndof; ++i) {
        d[i] = (double)s[i];
    }
    return rc;
}

/* Mixed-precision iterative refinement: the residual b - K u in double precision on the CPU,
 * the correction in single precision on the GPU, until the double-precision residual meets the
 * tolerance (each round gains what one single-precision solve resolves, a few digits). */
int sm_gpu_fe_solve(SmGpuFe *g, const SmFe *fe, const double *b, double *u, double tol,
                    int max_iter, HemSolveStats *stats) {
    const size_t n = fe->ndof;
    double *r = (double *)malloc(2 * n * sizeof(double));
    if (!r) {
        return -1;
    }
    double *d = r + n;
    double bb = 0.0;
    for (size_t i = 0; i < n; ++i) {
        bb += b[i] * b[i];
    }
    const double bn = sqrt(bb);
    HemSolveStats tot = {0, 0.0, 0};
    int rc = 1;
    for (int round = 0; round < 30; ++round) {
        sm_fe_apply(fe, u, r);
        double rr = 0.0;
        for (size_t i = 0; i < n; ++i) {
            r[i] = fe->fixed[i] ? 0.0 : b[i] - r[i];
            rr += r[i] * r[i];
        }
        tot.rel_residual = bn > 0.0 ? sqrt(rr) / bn : sqrt(rr);
        if (tot.rel_residual <= tol || bn == 0.0) {
            rc = 0;
            break;
        }
        if (tot.iterations >= max_iter) {
            break;
        }
        HemSolveStats st;
        /* the correction to two digits: a single-precision residual of K d cannot be measured
         * much below cond(K) * 1e-7, so asking for more only spins */
        const int left = max_iter - tot.iterations;
        const int ir = gpu_inner(g, r, d, 1e-2, left < 4000 ? left : 4000, &st);
        tot.iterations += st.iterations;
        if (ir < 0) {
            rc = -1;
            break;
        }
        for (size_t i = 0; i < n; ++i) {
            u[i] += d[i];
        }
    }
    free(r);
    tot.converged = rc == 0;
    if (stats) {
        *stats = tot;
    }
    return rc;
}
