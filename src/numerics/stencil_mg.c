/*
 * Multigrid-preconditioned conjugate gradients for a symmetric 7-point operator (stencil.h):
 * the CPU reference (double precision) for hem_gpu_stencil_mgpcg.
 *
 * Coarse levels are Galerkin products P^T A P with piecewise-constant aggregation of 2 x 2 x 2
 * cells (P^T sums the residual of an aggregate's cells, P adds the coarse correction to each),
 * so every level is symmetric and keeps the fine level's masking whatever the shape of the
 * cells that take part, the coarse correction scaled by 1.6 (over-correction). One V-cycle with
 * damped Jacobi (the same sweeps before and after the coarse correction) is a symmetric
 * preconditioner. A singular operator (pure Neumann: no cell holds more on its diagonal than its
 * weights) is solved orthogonally to the constants: the right side, the residuals and the coarse
 * right sides have their mean over the cells that take part removed.
 */
#include "numerics/stencil.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MG_PRE       2
#define MG_POST      2
#define MG_OMEGA     0.8
#define MG_COARSE_IT 60
/* The coarse correction is scaled up: piecewise-constant aggregation under-corrects smooth
 * errors, and 1.6 keeps the iterations nearly independent of the grid (unit.numerics); a
 * constant factor keeps the V-cycle symmetric. */
#define MG_OVERCORRECT 1.6

typedef struct MgLevel {
    uint32_t n[3];
    size_t nc;
    int per[3];
    double *w[3]; /* weight of the +a face of each cell (to its +a neighbour), 0: none */
    double *dw;   /* what the diagonal holds beyond the weights (Dirichlet faces) */
    double *diag;
    double *coef; /* 4 per cell: diag, w+x, w+y, w+z (for the GPU) */
    uint8_t *on;  /* the cell takes part */
    size_t non;
    double *x, *b, *r, *t;
} MgLevel;

struct HemStencilMg {
    MgLevel lev[HEM_MG_MAX_LEVELS];
    int nlev;
    int singular;
    double *z, *p, *q, *rr;
};

static size_t lidx(const MgLevel *L, long i, long j, long k) {
    return (size_t)i + (size_t)L->n[0] * ((size_t)j + (size_t)L->n[1] * (size_t)k);
}

static void free_level(MgLevel *L) {
    for (int a = 0; a < 3; ++a) {
        free(L->w[a]);
    }
    free(L->dw);
    free(L->diag);
    free(L->coef);
    free(L->on);
    free(L->x);
    free(L->b);
    free(L->r);
    free(L->t);
    memset(L, 0, sizeof *L);
}

static int alloc_level(MgLevel *L) {
    const size_t n = L->nc ? L->nc : 1;
    for (int a = 0; a < 3; ++a) {
        L->w[a] = (double *)calloc(n, sizeof(double));
    }
    L->dw = (double *)calloc(n, sizeof(double));
    L->diag = (double *)calloc(n, sizeof(double));
    L->coef = (double *)calloc(4 * n, sizeof(double));
    L->on = (uint8_t *)calloc(n, 1);
    L->x = (double *)calloc(n, sizeof(double));
    L->b = (double *)calloc(n, sizeof(double));
    L->r = (double *)calloc(n, sizeof(double));
    L->t = (double *)calloc(n, sizeof(double));
    return L->w[0] && L->w[1] && L->w[2] && L->dw && L->diag && L->coef && L->on && L->x && L->b &&
                   L->r && L->t
               ? 0
               : -1;
}

/* diag = dw + the weights on both sides; the packed coefficients; the count taking part */
static void level_finish(MgLevel *L) {
    for (size_t q = 0; q < L->nc; ++q) {
        L->diag[q] = L->dw[q];
    }
    for (long k = 0; k < (long)L->n[2]; ++k) {
        for (long j = 0; j < (long)L->n[1]; ++j) {
            for (long i = 0; i < (long)L->n[0]; ++i) {
                const long x[3] = {i, j, k};
                const size_t q = lidx(L, i, j, k);
                for (int a = 0; a < 3; ++a) {
                    if (L->w[a][q] == 0.0) {
                        continue;
                    }
                    long y[3] = {x[0], x[1], x[2]};
                    y[a] = (y[a] + 1) % (long)L->n[a];
                    L->diag[q] += L->w[a][q];
                    L->diag[lidx(L, y[0], y[1], y[2])] += L->w[a][q];
                }
            }
        }
    }
    L->non = 0;
    for (size_t q = 0; q < L->nc; ++q) {
        L->coef[4 * q] = L->on[q] ? L->diag[q] : 0.0;
        for (int a = 0; a < 3; ++a) {
            L->coef[4 * q + 1 + (size_t)a] = L->w[a][q];
        }
        L->non += L->on[q];
    }
}

/* The fine level from the operator: cells with a positive diagonal take part; a weight joins
 * two that do. */
static int build_fine(HemStencilMg *mg, const HemStencil7 *op) {
    MgLevel *L = &mg->lev[0];
    memcpy(L->n, op->n, sizeof L->n);
    for (int a = 0; a < 3; ++a) {
        L->per[a] = (op->periodic >> a) & 1u;
    }
    L->nc = (size_t)L->n[0] * L->n[1] * L->n[2];
    if (alloc_level(L) != 0) {
        return -1;
    }
    for (size_t q = 0; q < L->nc; ++q) {
        L->on[q] = op->coef[4 * q] > 0.0;
    }
    for (long k = 0; k < (long)L->n[2]; ++k) {
        for (long j = 0; j < (long)L->n[1]; ++j) {
            for (long i = 0; i < (long)L->n[0]; ++i) {
                const size_t q = lidx(L, i, j, k);
                if (!L->on[q]) {
                    continue;
                }
                double sum = 0.0;
                for (int a = 0; a < 3; ++a) {
                    for (int d = -1; d <= 1; d += 2) {
                        const long nb =
                            hem_stencil7_neighbour(op, (uint32_t)i, (uint32_t)j, (uint32_t)k, a, d);
                        if (nb < 0 || !L->on[nb]) {
                            continue;
                        }
                        const size_t owner = d > 0 ? q : (size_t)nb;
                        const double w = op->offdiag * op->coef[4 * owner + 1 + (size_t)a];
                        sum += w;
                        if (d > 0) {
                            L->w[a][q] = w;
                        }
                    }
                }
                L->dw[q] = op->coef[4 * q] - sum;
                if (L->dw[q] < 1e-12 * op->coef[4 * q]) {
                    L->dw[q] = 0.0; /* round-off of a Neumann row */
                }
            }
        }
    }
    level_finish(L);
    return 0;
}

static int build_coarse(HemStencilMg *mg, int l) {
    const MgLevel *F = &mg->lev[l];
    MgLevel *C = &mg->lev[l + 1];
    for (int a = 0; a < 3; ++a) {
        C->n[a] = (F->n[a] + 1) / 2;
        C->per[a] = F->per[a];
    }
    C->nc = (size_t)C->n[0] * C->n[1] * C->n[2];
    if (alloc_level(C) != 0) {
        return -1;
    }
    for (long k = 0; k < (long)F->n[2]; ++k) {
        for (long j = 0; j < (long)F->n[1]; ++j) {
            for (long i = 0; i < (long)F->n[0]; ++i) {
                const size_t q = lidx(F, i, j, k);
                const long X[3] = {i / 2, j / 2, k / 2};
                const size_t Q = lidx(C, X[0], X[1], X[2]);
                C->on[Q] |= F->on[q];
                C->dw[Q] += F->dw[q];
                const long x[3] = {i, j, k};
                for (int a = 0; a < 3; ++a) {
                    if (F->w[a][q] == 0.0) {
                        continue;
                    }
                    const long nb = (x[a] + 1) % (long)F->n[a];
                    if (nb / 2 != X[a]) {
                        C->w[a][Q] += F->w[a][q];
                    }
                }
            }
        }
    }
    level_finish(C);
    return 0;
}

void hem_stencil7_mg_destroy(HemStencilMg *mg) {
    if (!mg) {
        return;
    }
    for (int l = 0; l < mg->nlev; ++l) {
        free_level(&mg->lev[l]);
    }
    free(mg->z);
    free(mg->p);
    free(mg->q);
    free(mg->rr);
    free(mg);
}

HemStencilMg *hem_stencil7_mg_create(const HemStencil7 *op, char *err, size_t err_size) {
    if (!op || !op->coef || op->n[0] == 0 || op->n[1] == 0 || op->n[2] == 0) {
        snprintf(err, err_size, "multigrid: bad operator");
        return NULL;
    }
    HemStencilMg *mg = (HemStencilMg *)calloc(1, sizeof *mg);
    if (!mg) {
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    mg->nlev = 1;
    int bad = build_fine(mg, op) != 0;
    while (!bad && mg->nlev < HEM_MG_MAX_LEVELS) {
        const MgLevel *L = &mg->lev[mg->nlev - 1];
        if (L->nc <= 8 || (L->n[0] <= 1 && L->n[1] <= 1 && L->n[2] <= 1)) {
            break;
        }
        bad = build_coarse(mg, mg->nlev - 1) != 0;
        mg->nlev += !bad;
    }
    const size_t nc = mg->lev[0].nc ? mg->lev[0].nc : 1;
    mg->z = (double *)calloc(nc, sizeof(double));
    mg->p = (double *)calloc(nc, sizeof(double));
    mg->q = (double *)calloc(nc, sizeof(double));
    mg->rr = (double *)calloc(nc, sizeof(double));
    if (bad || !mg->z || !mg->p || !mg->q || !mg->rr) {
        hem_stencil7_mg_destroy(mg);
        snprintf(err, err_size, "out of memory for the multigrid levels");
        return NULL;
    }
    mg->singular = 1;
    const MgLevel *F = &mg->lev[0];
    for (size_t q = 0; q < F->nc && mg->singular; ++q) {
        mg->singular = !(F->on[q] && F->dw[q] > 0.0);
    }
    return mg;
}

int hem_stencil7_mg_levels(const HemStencilMg *mg) {
    return mg->nlev;
}

int hem_stencil7_mg_singular(const HemStencilMg *mg) {
    return mg->singular;
}

const double *hem_stencil7_mg_coef(const HemStencilMg *mg, int l, uint32_t n[3], size_t *active) {
    if (l < 0 || l >= mg->nlev) {
        return NULL;
    }
    memcpy(n, mg->lev[l].n, 3 * sizeof(uint32_t));
    if (active) {
        *active = mg->lev[l].non;
    }
    return mg->lev[l].coef;
}

/* ------------------------------------------------------------------ the cycle */

static void level_apply(const MgLevel *L, const double *x, double *y) {
    for (size_t q = 0; q < L->nc; ++q) {
        y[q] = L->on[q] ? L->diag[q] * x[q] : 0.0;
    }
    for (long k = 0; k < (long)L->n[2]; ++k) {
        for (long j = 0; j < (long)L->n[1]; ++j) {
            for (long i = 0; i < (long)L->n[0]; ++i) {
                const long X[3] = {i, j, k};
                const size_t q = lidx(L, i, j, k);
                for (int a = 0; a < 3; ++a) {
                    const double w = L->w[a][q];
                    if (w == 0.0) {
                        continue;
                    }
                    long Y[3] = {X[0], X[1], X[2]};
                    Y[a] = (Y[a] + 1) % (long)L->n[a];
                    const size_t r = lidx(L, Y[0], Y[1], Y[2]);
                    y[q] -= w * x[r];
                    y[r] -= w * x[q];
                }
            }
        }
    }
}

static void jacobi(MgLevel *L, int sweeps) {
    for (int s = 0; s < sweeps; ++s) {
        level_apply(L, L->x, L->t);
        for (size_t q = 0; q < L->nc; ++q) {
            if (L->on[q] && L->diag[q] > 0.0) {
                L->x[q] += MG_OMEGA * (L->b[q] - L->t[q]) / L->diag[q];
            }
        }
    }
}

static void mean_free(const MgLevel *L, double *v, int singular) {
    if (!singular) {
        return;
    }
    double s = 0.0;
    for (size_t q = 0; q < L->nc; ++q) {
        if (L->on[q]) {
            s += v[q];
        }
    }
    const double mean = L->non ? s / (double)L->non : 0.0;
    for (size_t q = 0; q < L->nc; ++q) {
        v[q] = L->on[q] ? v[q] - mean : 0.0;
    }
}

static void vcycle(HemStencilMg *mg, int l) {
    MgLevel *L = &mg->lev[l];
    if (l == mg->nlev - 1) {
        jacobi(L, MG_COARSE_IT);
        return;
    }
    jacobi(L, MG_PRE);
    level_apply(L, L->x, L->t);
    for (size_t q = 0; q < L->nc; ++q) {
        L->r[q] = L->on[q] ? L->b[q] - L->t[q] : 0.0;
    }
    MgLevel *C = &mg->lev[l + 1];
    memset(C->b, 0, C->nc * sizeof(double));
    memset(C->x, 0, C->nc * sizeof(double));
    for (long k = 0; k < (long)L->n[2]; ++k) {
        for (long j = 0; j < (long)L->n[1]; ++j) {
            for (long i = 0; i < (long)L->n[0]; ++i) {
                C->b[lidx(C, i / 2, j / 2, k / 2)] += L->r[lidx(L, i, j, k)];
            }
        }
    }
    mean_free(C, C->b, mg->singular);
    vcycle(mg, l + 1);
    for (long k = 0; k < (long)L->n[2]; ++k) {
        for (long j = 0; j < (long)L->n[1]; ++j) {
            for (long i = 0; i < (long)L->n[0]; ++i) {
                const size_t q = lidx(L, i, j, k);
                if (L->on[q]) {
                    L->x[q] += MG_OVERCORRECT * C->x[lidx(C, i / 2, j / 2, k / 2)];
                }
            }
        }
    }
    jacobi(L, MG_POST);
}

/* z = M r: one V-cycle from zero */
static void precondition(HemStencilMg *mg, const double *r, double *z) {
    MgLevel *L = &mg->lev[0];
    memcpy(L->b, r, L->nc * sizeof(double));
    memset(L->x, 0, L->nc * sizeof(double));
    vcycle(mg, 0);
    memcpy(z, L->x, L->nc * sizeof(double));
    mean_free(L, z, mg->singular);
}

static double dot_on(const MgLevel *L, const double *a, const double *b) {
    double s = 0.0;
    for (size_t q = 0; q < L->nc; ++q) {
        if (L->on[q]) {
            s += a[q] * b[q];
        }
    }
    return s;
}

int hem_stencil7_mgpcg(HemStencilMg *mg, const double *rhs, double *x, double rel_tol, int max_iter,
                       HemSolveStats *stats) {
    MgLevel *L = &mg->lev[0];
    const int singular = mg->singular;
    HemSolveStats sv = {0, 0.0, 0};
    double *rr = mg->rr, *z = mg->z, *p = mg->p, *Ap = mg->q;
    double *b = L->t; /* scratch until the first V-cycle */
    for (size_t q = 0; q < L->nc; ++q) {
        b[q] = L->on[q] ? rhs[q] : 0.0;
    }
    mean_free(L, b, singular);
    const double bn = sqrt(dot_on(L, b, b));
    level_apply(L, x, Ap);
    for (size_t q = 0; q < L->nc; ++q) {
        rr[q] = L->on[q] ? b[q] - Ap[q] : 0.0;
    }
    mean_free(L, rr, singular);
    double rn = sqrt(dot_on(L, rr, rr));
    sv.rel_residual = bn > 0.0 ? rn / bn : 0.0;
    if (bn == 0.0 || rn <= rel_tol * bn) {
        mean_free(L, x, singular);
        sv.converged = 1;
        if (stats) {
            *stats = sv;
        }
        return 0;
    }
    precondition(mg, rr, z);
    memcpy(p, z, L->nc * sizeof(double));
    double rz = dot_on(L, rr, z);
    int it = 0;
    for (; it < max_iter; ++it) {
        level_apply(L, p, Ap);
        const double pAp = dot_on(L, p, Ap);
        if (!(pAp > 0.0)) {
            break;
        }
        const double alpha = rz / pAp;
        for (size_t q = 0; q < L->nc; ++q) {
            if (L->on[q]) {
                x[q] += alpha * p[q];
                rr[q] -= alpha * Ap[q];
            }
        }
        mean_free(L, rr, singular);
        rn = sqrt(dot_on(L, rr, rr));
        if (rn <= rel_tol * bn) {
            ++it;
            break;
        }
        precondition(mg, rr, z);
        const double rz2 = dot_on(L, rr, z);
        const double beta = rz2 / rz;
        rz = rz2;
        for (size_t q = 0; q < L->nc; ++q) {
            p[q] = L->on[q] ? z[q] + beta * p[q] : 0.0;
        }
    }
    mean_free(L, x, singular);
    sv.iterations = it;
    sv.rel_residual = rn / bn;
    sv.converged = rn <= rel_tol * bn;
    if (stats) {
        *stats = sv;
    }
    return sv.converged ? 0 : 1;
}
