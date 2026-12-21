/*
 * Modal analysis on the voxel finite elements: the lowest natural frequencies and mode shapes
 * of K phi = w^2 M phi (M the lumped masses) by subspace iteration (Bathe and Wilson 1972):
 * a block of vectors is driven towards the lowest modes by solves with K + s M (conjugate
 * gradients, warm-started), and the Rayleigh-Ritz problem of the block gives the frequencies
 * and shapes at each step. A small shift s keeps unsupported (free-floating) bodies solvable;
 * their rigid-body modes come out at zero frequency. Each mode reports its participation
 * factors and effective masses along x, y and z.
 */
#include "struct/struct.h"

#include "hem/hem.h"

#include "numerics/krylov.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct ShiftOp {
    const SmFe *fe;
    double shift;
    double *mdof; /* lumped mass per dof (0 at fixed dofs) */
} ShiftOp;

static void shift_apply(void *ctx, const double *x, double *y) {
    const ShiftOp *o = (const ShiftOp *)ctx;
    sm_fe_apply(o->fe, x, y);
    for (size_t d = 0; d < o->fe->ndof; ++d) {
        y[d] += o->shift * o->mdof[d] * x[d];
    }
}

static void shift_jacobi(void *ctx, const double *r, double *z) {
    const ShiftOp *o = (const ShiftOp *)ctx;
    for (size_t d = 0; d < o->fe->ndof; ++d) {
        z[d] = r[d] / (o->fe->diag[d] + o->shift * o->mdof[d]);
    }
}

/* ------------------------------------------------------------------ banded Cholesky */

/* K + s M assembled and factored once, L L^T, in a band: the nodes renumbered with the grid's
 * largest axis slowest, the three components of a node together, so a brick's dofs lie within
 * 3 (n_a n_b + n_a + 1) + 2 of one another (n_a, n_b the two shorter node counts). Every solve
 * of the subspace iteration is then two triangular sweeps instead of a conjugate-gradient run
 * (thousands of iterations on a thin plate, whose K is badly conditioned). Used while the
 * band's storage and the factorisation's work stay small (DIRECT_MAX_*); larger bodies keep
 * the conjugate gradients. */
#define DIRECT_MAX_WORDS 16000000.0 /* doubles in the band: 128 MB */
#define DIRECT_MAX_FLOPS 2.0e10     /* n b^2 of the factorisation */

static int g_direct = 1; /* sm_modal_direct (tests) */

void sm_modal_direct(int on) {
    g_direct = on;
}

typedef struct Band {
    size_t n, b;  /* order, half bandwidth */
    double *l;    /* row i: l[i (b + 1) + (i - j)] = L(i, j), j = i - b .. i */
    size_t *perm; /* the operator's dof -> band row */
    double *tmp;  /* n */
} Band;

static void band_free(Band *B) {
    free(B->l);
    free(B->perm);
    free(B->tmp);
    memset(B, 0, sizeof *B);
}

/* 1 when built and factored, 0 when the band would be too large (the caller iterates), -1 when
 * out of memory or the matrix is not positive definite. */
static int band_build(Band *B, const ShiftOp *op) {
    const SmFe *fe = op->fe;
    memset(B, 0, sizeof *B);
    const size_t N[3] = {(size_t)fe->n[0] + 1, (size_t)fe->n[1] + 1, (size_t)fe->n[2] + 1};
    int ax[3] = {0, 1, 2}; /* fastest first */
    for (int i = 0; i < 3; ++i) {
        for (int j = i + 1; j < 3; ++j) {
            if (N[ax[j]] < N[ax[i]]) {
                const int t = ax[i];
                ax[i] = ax[j];
                ax[j] = t;
            }
        }
    }
    const size_t n = fe->ndof;
    const size_t b = 3 * (N[ax[0]] * N[ax[1]] + N[ax[0]] + 1) + 2;
    const double nb = (double)n * (double)(b + 1);
    if (!g_direct || fe->np != N[0] * N[1] * N[2] || fe->s[1] != N[0] || fe->s[2] != N[0] * N[1] ||
        nb > DIRECT_MAX_WORDS || (double)n * (double)b * (double)b > DIRECT_MAX_FLOPS) {
        return 0;
    }
    B->n = n;
    B->b = b;
    B->l = (double *)calloc((size_t)nb, sizeof(double));
    B->perm = (size_t *)malloc(n * sizeof(size_t));
    B->tmp = (double *)malloc(n * sizeof(double));
    if (!B->l || !B->perm || !B->tmp) {
        band_free(B);
        return -1;
    }
    for (size_t k = 0; k < N[2]; ++k) {
        for (size_t j = 0; j < N[1]; ++j) {
            for (size_t i = 0; i < N[0]; ++i) {
                const size_t c[3] = {i, j, k};
                const size_t p = i + N[0] * (j + N[1] * k); /* as struct_static.c numbers them */
                const size_t r = c[ax[0]] + N[ax[0]] * (c[ax[1]] + N[ax[1]] * c[ax[2]]);
                for (size_t q = 0; q < 3; ++q) {
                    B->perm[q * fe->np + p] = 3 * r + q;
                }
            }
        }
    }
    /* the lower band of K, from each solid brick's matrix (couplings of fixed dofs left out) */
    const size_t w = b + 1;
    for (size_t c = 0; c < fe->ncell; ++c) {
        const int m = fe->emat[c];
        if (m < 0) {
            continue;
        }
        const size_t ci = c % fe->n[0], cj = (c / fe->n[0]) % fe->n[1],
                     ck = c / ((size_t)fe->n[0] * fe->n[1]);
        size_t dof[24];
        for (int a = 0; a < 8; ++a) {
            const size_t p =
                (ci + (a & 1)) + N[0] * ((cj + ((a >> 1) & 1)) + N[1] * (ck + ((a >> 2) & 1)));
            for (int q = 0; q < 3; ++q) {
                dof[3 * a + q] = (size_t)q * fe->np + p;
            }
        }
        const double *ke = fe->ke + 576 * (size_t)m;
        for (int r = 0; r < 24; ++r) {
            if (fe->fixed[dof[r]]) {
                continue;
            }
            const size_t I = B->perm[dof[r]];
            for (int col = 0; col < 24; ++col) {
                if (fe->fixed[dof[col]]) {
                    continue;
                }
                const size_t J = B->perm[dof[col]];
                if (J <= I) {
                    B->l[I * w + (I - J)] += ke[r * 24 + col];
                }
            }
        }
    }
    for (size_t d = 0; d < n; ++d) { /* fixed dofs: 1 on the diagonal, as sm_fe_apply has */
        const size_t I = B->perm[d];
        B->l[I * w] = fe->fixed[d] ? 1.0 : B->l[I * w] + op->shift * op->mdof[d];
    }
    /* L L^T in place, row by row */
    for (size_t i = 0; i < n; ++i) {
        const size_t j0 = i > b ? i - b : 0;
        double *li = B->l + i * w;
        for (size_t j = j0; j <= i; ++j) {
            const double *lj = B->l + j * w;
            const size_t k0 = j0 > (j > b ? j - b : 0) ? j0 : (j > b ? j - b : 0);
            double sum = li[i - j];
            for (size_t k = k0; k < j; ++k) {
                sum -= li[i - k] * lj[j - k];
            }
            if (j < i) {
                li[i - j] = sum / lj[0];
            } else {
                if (!(sum > 0.0)) {
                    band_free(B);
                    return -1;
                }
                li[0] = sqrt(sum);
            }
        }
    }
    return 1;
}

/* y = (K + s M)^-1 x */
static void band_solve(const Band *B, const double *x, double *y) {
    const size_t n = B->n, b = B->b, w = b + 1;
    double *z = B->tmp;
    for (size_t d = 0; d < n; ++d) {
        z[B->perm[d]] = x[d];
    }
    for (size_t i = 0; i < n; ++i) { /* L z' = z */
        const double *li = B->l + i * w;
        double sum = z[i];
        for (size_t k = i > b ? i - b : 0; k < i; ++k) {
            sum -= li[i - k] * z[k];
        }
        z[i] = sum / li[0];
    }
    for (size_t i = n; i-- > 0;) { /* L^T z = z' */
        const size_t kmax = i + b < n - 1 ? i + b : n - 1;
        double sum = z[i];
        for (size_t k = i + 1; k <= kmax; ++k) {
            sum -= B->l[k * w + (k - i)] * z[k];
        }
        z[i] = sum / B->l[i * w];
    }
    for (size_t d = 0; d < n; ++d) {
        y[d] = z[B->perm[d]];
    }
}

static double mdot(const double *m, const double *a, const double *b, size_t n) {
    double s = 0.0;
    for (size_t i = 0; i < n; ++i) {
        s += m[i] * a[i] * b[i];
    }
    return s;
}

/* Eigen-decomposition of a small symmetric matrix by cyclic Jacobi rotations: eigenvalues in
 * d, eigenvectors as the columns of v (both n x n, row-major). */
static void jacobi_eigen(int n, double *a, double *d, double *v) {
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            v[i * n + j] = i == j ? 1.0 : 0.0;
        }
    }
    for (int sweep = 0; sweep < 100; ++sweep) {
        double off = 0.0, diag = 0.0;
        for (int i = 0; i < n; ++i) {
            diag += a[i * n + i] * a[i * n + i];
            for (int j = i + 1; j < n; ++j) {
                off += a[i * n + j] * a[i * n + j];
            }
        }
        if (off <= 1e-30 * diag) {
            break;
        }
        for (int p = 0; p < n; ++p) {
            for (int q = p + 1; q < n; ++q) {
                const double apq = a[p * n + q];
                if (fabs(apq) < 1e-300) {
                    continue;
                }
                const double th = (a[q * n + q] - a[p * n + p]) / (2.0 * apq);
                const double t = (th >= 0.0 ? 1.0 : -1.0) / (fabs(th) + sqrt(th * th + 1.0));
                const double c = 1.0 / sqrt(t * t + 1.0), s = t * c;
                for (int k = 0; k < n; ++k) {
                    const double akp = a[k * n + p], akq = a[k * n + q];
                    a[k * n + p] = c * akp - s * akq;
                    a[k * n + q] = s * akp + c * akq;
                }
                for (int k = 0; k < n; ++k) {
                    const double apk = a[p * n + k], aqk = a[q * n + k];
                    a[p * n + k] = c * apk - s * aqk;
                    a[q * n + k] = s * apk + c * aqk;
                }
                for (int k = 0; k < n; ++k) {
                    const double vkp = v[k * n + p], vkq = v[k * n + q];
                    v[k * n + p] = c * vkp - s * vkq;
                    v[k * n + q] = s * vkp + c * vkq;
                }
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        d[i] = a[i * n + i];
    }
}

/* Solve the p x p generalized problem A q = mu B q (B positive definite): mu ascending, the
 * B-orthonormal q as columns of Q. 0, or -1. */
static int ritz(int p, const double *A, const double *B, double *mu, double *Q) {
    double *L = (double *)calloc((size_t)p * p * 4, sizeof(double));
    if (!L) {
        return -1;
    }
    double *C = L + p * p, *V = C + p * p, *T = V + p * p;
    /* Cholesky B = L L^T */
    for (int i = 0; i < p; ++i) {
        for (int j = 0; j <= i; ++j) {
            double s = B[i * p + j];
            for (int k = 0; k < j; ++k) {
                s -= L[i * p + k] * L[j * p + k];
            }
            if (i == j) {
                if (!(s > 0.0)) {
                    free(L);
                    return -1;
                }
                L[i * p + i] = sqrt(s);
            } else {
                L[i * p + j] = s / L[j * p + j];
            }
        }
    }
    /* C = L^-1 A L^-T: T = L^-1 A, then C = T L^-T = (L^-1 T^T)^T */
    for (int col = 0; col < p; ++col) {
        for (int i = 0; i < p; ++i) {
            double s = A[i * p + col];
            for (int k = 0; k < i; ++k) {
                s -= L[i * p + k] * T[k * p + col];
            }
            T[i * p + col] = s / L[i * p + i];
        }
    }
    for (int col = 0; col < p; ++col) {
        for (int i = 0; i < p; ++i) {
            double s = T[col * p + i];
            for (int k = 0; k < i; ++k) {
                s -= L[i * p + k] * C[k * p + col];
            }
            C[i * p + col] = s / L[i * p + i];
        }
    }
    for (int i = 0; i < p; ++i) {
        for (int j = i + 1; j < p; ++j) {
            const double m = 0.5 * (C[i * p + j] + C[j * p + i]);
            C[i * p + j] = C[j * p + i] = m;
        }
    }
    double *d = (double *)malloc((size_t)p * sizeof(double));
    int *ord = (int *)malloc((size_t)p * sizeof(int));
    if (!d || !ord) {
        free(L);
        free(d);
        free(ord);
        return -1;
    }
    jacobi_eigen(p, C, d, V);
    for (int i = 0; i < p; ++i) {
        ord[i] = i;
    }
    for (int i = 1; i < p; ++i) {
        for (int j = i; j > 0 && d[ord[j]] < d[ord[j - 1]]; --j) {
            const int t = ord[j];
            ord[j] = ord[j - 1];
            ord[j - 1] = t;
        }
    }
    /* q = L^-T v */
    for (int c = 0; c < p; ++c) {
        const int e = ord[c];
        mu[c] = d[e];
        for (int i = p - 1; i >= 0; --i) {
            double s = V[i * p + e];
            for (int k = i + 1; k < p; ++k) {
                s -= L[k * p + i] * Q[k * p + c];
            }
            Q[i * p + c] = s / L[i * p + i];
        }
    }
    free(L);
    free(d);
    free(ord);
    return 0;
}

int sm_fe_modes(const SmFe *fe, int nev, double tol, int max_iter, SmModes *out, char *err,
                size_t err_size) {
    memset(out, 0, sizeof *out);
    const size_t n = fe->ndof;
    size_t nfree = 0;
    for (size_t d = 0; d < n; ++d) {
        nfree += !fe->fixed[d];
    }
    if (nev < 1 || (size_t)nev > nfree) {
        snprintf(err, err_size, "struct: %d modes asked of %zu free unknowns", nev, nfree);
        return -1;
    }
    int p = nev * 2 < nev + 8 ? nev * 2 : nev + 8;
    if ((size_t)p > nfree) {
        p = (int)nfree;
    }
    double *mdof = (double *)calloc(n, sizeof(double));
    double *X = (double *)calloc((size_t)p * n, sizeof(double));
    double *Y = (double *)calloc((size_t)p * n, sizeof(double));
    double *b = (double *)calloc(n, sizeof(double));
    double *A = (double *)calloc((size_t)p * p * 3, sizeof(double));
    double *mu = (double *)calloc((size_t)p * 2, sizeof(double));
    if (!mdof || !X || !Y || !b || !A || !mu) {
        free(mdof);
        free(X);
        free(Y);
        free(b);
        free(A);
        free(mu);
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    double *B = A + p * p, *Q = B + p * p, *mu_old = mu + p;
    double ratio = 0.0;
    for (size_t d = 0; d < n; ++d) {
        mdof[d] = fe->fixed[d] ? 0.0 : fe->mass[d % fe->np];
        if (mdof[d] > 0.0) {
            ratio = fmax(ratio, fe->diag[d] / mdof[d]);
        }
    }
    ShiftOp op = {fe, 1e-6 * ratio, mdof};
    Band band;
    const int direct = band_build(&band, &op);
    if (direct < 0) { /* not factored: the conjugate gradients, as for a large body */
        HEM_WARN("struct: the modal solve's banded factorisation failed; iterating instead");
    }
    /* start: deterministic pseudo-random vectors (a 64-bit LCG), plus a rigid translation per
     * axis so the lowest modes of a free body are in the block from the start */
    uint64_t seed = 0x9E3779B97F4A7C15ull;
    for (int j = 0; j < p; ++j) {
        for (size_t d = 0; d < n; ++d) {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            const double r = (double)(seed >> 11) / 9007199254740992.0 - 0.5;
            X[(size_t)j * n + d] =
                mdof[d] > 0.0 ? (j < 3 && d / fe->np == (size_t)j ? 1.0 : r) : 0.0;
        }
    }
    int rc = 1, it = 0;
    long cg_total = 0;
    for (it = 0; it < max_iter; ++it) {
        /* Y = (K + s M)^-1 M X */
        for (int j = 0; j < p; ++j) {
            double *x = X + (size_t)j * n, *y = Y + (size_t)j * n;
            for (size_t d = 0; d < n; ++d) {
                b[d] = mdof[d] * x[d];
                y[d] = it > 0 && mu[j] > 0.0 ? x[d] / mu[j] : 0.0;
            }
            if (direct > 0) {
                band_solve(&band, b, y);
                continue;
            }
            HemSolveStats st;
            if (hem_pcg(n, shift_apply, shift_jacobi, &op, b, y, 1e-10, 20000, &st) < 0) {
                rc = -1;
                break;
            }
            cg_total += st.iterations;
        }
        if (rc < 0) {
            break;
        }
        /* Ritz: A = Y^T (K + s M) Y = Y^T M X, B = Y^T M Y */
        for (int i = 0; i < p; ++i) {
            for (int j = i; j < p; ++j) {
                A[i * p + j] = A[j * p + i] =
                    0.5 * (mdot(mdof, Y + (size_t)i * n, X + (size_t)j * n, n) +
                           mdot(mdof, Y + (size_t)j * n, X + (size_t)i * n, n));
                B[i * p + j] = B[j * p + i] = mdot(mdof, Y + (size_t)i * n, Y + (size_t)j * n, n);
            }
        }
        memcpy(mu_old, mu, (size_t)p * sizeof(double));
        if (ritz(p, A, B, mu, Q) != 0) {
            rc = -1;
            break;
        }
        /* X = Y Q */
        for (size_t d = 0; d < n; ++d) {
            double row[64];
            for (int c = 0; c < p; ++c) {
                double s = 0.0;
                for (int k = 0; k < p; ++k) {
                    s += Y[(size_t)k * n + d] * Q[k * p + c];
                }
                row[c] = s;
            }
            for (int c = 0; c < p; ++c) {
                X[(size_t)c * n + d] = row[c];
            }
        }
        int done = it > 0;
        for (int i = 0; i < nev && done; ++i) {
            done = fabs(mu[i] - mu_old[i]) <= tol * fabs(mu[i]);
        }
        if (done) {
            rc = 0;
            ++it;
            break;
        }
    }
    if (rc >= 0) {
        out->count = nev;
        out->iterations = it;
        out->cg_iterations = cg_total;
        out->direct = direct > 0;
        out->converged = rc == 0;
        out->freq = (double *)calloc((size_t)nev * 7, sizeof(double));
        out->shape = (double *)malloc((size_t)nev * n * sizeof(double));
        if (!out->freq || !out->shape) {
            sm_modes_free(out);
            rc = -1;
            snprintf(err, err_size, "out of memory");
        }
    }
    if (rc >= 0) {
        out->participation = out->freq + nev;
        out->effective_mass = out->participation + 3 * (size_t)nev;
        for (int q = 0; q < 3; ++q) {
            double tm = 0.0;
            for (size_t d = (size_t)q * fe->np; d < (size_t)(q + 1) * fe->np; ++d) {
                tm += mdof[d];
            }
            out->total_mass[q] = tm;
        }
        for (int i = 0; i < nev; ++i) {
            const double lam = mu[i] - op.shift;
            out->freq[i] = lam > 0.0 ? sqrt(lam) / (2.0 * 3.14159265358979323846) : 0.0;
            double *phi = out->shape + (size_t)i * n;
            memcpy(phi, X + (size_t)i * n, n * sizeof(double));
            const double nm = sqrt(mdot(mdof, phi, phi, n));
            for (size_t d = 0; d < n; ++d) {
                phi[d] /= nm;
            }
            for (int q = 0; q < 3; ++q) {
                double g = 0.0;
                for (size_t d = (size_t)q * fe->np; d < (size_t)(q + 1) * fe->np; ++d) {
                    g += mdof[d] * phi[d];
                }
                out->participation[3 * (size_t)i + q] = g;
                out->effective_mass[3 * (size_t)i + q] = g * g;
            }
        }
    }
    if (direct > 0) {
        band_free(&band);
    }
    free(mdof);
    free(X);
    free(Y);
    free(b);
    free(A);
    free(mu);
    return rc;
}

void sm_modes_free(SmModes *m) {
    free(m->freq);
    free(m->shape);
    memset(m, 0, sizeof *m);
}
