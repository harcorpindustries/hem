#include "numerics/stencil.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

size_t hem_stencil7_count(const HemStencil7 *op) {
    return (size_t)op->n[0] * op->n[1] * op->n[2];
}

long hem_stencil7_neighbour(const HemStencil7 *op, uint32_t i, uint32_t j, uint32_t k, int a,
                            int d) {
    uint32_t p[3] = {i, j, k};
    const uint32_t m = op->n[a];
    if (m < 2) {
        return -1;
    }
    if (d > 0) {
        if (p[a] + 1 < m) {
            ++p[a];
        } else if (op->periodic & (1u << a)) {
            p[a] = 0;
        } else {
            return -1;
        }
    } else {
        if (p[a] > 0) {
            --p[a];
        } else if (op->periodic & (1u << a)) {
            p[a] = m - 1;
        } else {
            return -1;
        }
    }
    return (long)((size_t)p[0] + (size_t)op->n[0] * ((size_t)p[1] + (size_t)op->n[1] * p[2]));
}

void hem_stencil7_apply(const HemStencil7 *op, const double *x, double *out) {
    size_t c = 0;
    for (uint32_t k = 0; k < op->n[2]; ++k) {
        for (uint32_t j = 0; j < op->n[1]; ++j) {
            for (uint32_t i = 0; i < op->n[0]; ++i, ++c) {
                double s = 0.0;
                for (int a = 0; a < 3; ++a) {
                    const long up = hem_stencil7_neighbour(op, i, j, k, a, 1);
                    const long dn = hem_stencil7_neighbour(op, i, j, k, a, -1);
                    if (up >= 0) {
                        s += op->coef[4 * c + 1 + (size_t)a] * x[up];
                    }
                    if (dn >= 0) {
                        s += op->coef[4 * (size_t)dn + 1 + (size_t)a] * x[dn];
                    }
                }
                out[c] = op->coef[4 * c] * x[c] - op->offdiag * s;
            }
        }
    }
}

static double dot(size_t n, const double *a, const double *b) {
    double s = 0.0;
    for (size_t i = 0; i < n; ++i) {
        s += a[i] * b[i];
    }
    return s;
}

int hem_stencil7_pcg(const HemStencil7 *op, const double *b, double *x, double rel_tol,
                     int max_iter, HemSolveStats *stats) {
    HemSolveStats st = {0, 0.0, 0};
    if (!op || !op->coef || !b || !x || max_iter < 0) {
        if (stats) {
            *stats = st;
        }
        return -1;
    }
    const size_t n = hem_stencil7_count(op);
    double *r = (double *)malloc((n ? n : 1) * 4 * sizeof(double));
    if (!r) {
        if (stats) {
            *stats = st;
        }
        return -1;
    }
    double *z = r + n, *p = z + n, *q = p + n;
    const double bnorm = sqrt(dot(n, b, b));
    hem_stencil7_apply(op, x, q);
    for (size_t i = 0; i < n; ++i) {
        r[i] = b[i] - q[i];
    }
    double rnorm = sqrt(dot(n, r, r));
    int rc = 1;
    if (bnorm == 0.0 && rnorm == 0.0) {
        rc = 0;
    } else if (rnorm <= rel_tol * bnorm) {
        rc = 0;
    } else {
        for (size_t i = 0; i < n; ++i) {
            const double d = op->coef[4 * i];
            z[i] = d != 0.0 ? r[i] / d : 0.0;
            p[i] = z[i];
        }
        double rz = dot(n, r, z);
        for (int it = 0; it < max_iter; ++it) {
            hem_stencil7_apply(op, p, q);
            const double pq = dot(n, p, q);
            if (!(pq > 0.0)) {
                break; /* breakdown: not positive definite, or already exact */
            }
            const double alpha = rz / pq;
            for (size_t i = 0; i < n; ++i) {
                x[i] += alpha * p[i];
                r[i] -= alpha * q[i];
            }
            st.iterations = it + 1;
            rnorm = sqrt(dot(n, r, r));
            if (rnorm <= rel_tol * bnorm) {
                rc = 0;
                break;
            }
            for (size_t i = 0; i < n; ++i) {
                const double d = op->coef[4 * i];
                z[i] = d != 0.0 ? r[i] / d : 0.0;
            }
            const double rzn = dot(n, r, z);
            const double beta = rz != 0.0 ? rzn / rz : 0.0;
            rz = rzn;
            for (size_t i = 0; i < n; ++i) {
                p[i] = z[i] + beta * p[i];
            }
        }
    }
    /* the true residual at the end */
    hem_stencil7_apply(op, x, q);
    for (size_t i = 0; i < n; ++i) {
        r[i] = b[i] - q[i];
    }
    rnorm = sqrt(dot(n, r, r));
    st.rel_residual = bnorm > 0.0 ? rnorm / bnorm : rnorm;
    if (rc != 0 && rnorm <= rel_tol * bnorm) {
        rc = 0;
    }
    st.converged = rc == 0;
    free(r);
    if (stats) {
        *stats = st;
    }
    return rc;
}
