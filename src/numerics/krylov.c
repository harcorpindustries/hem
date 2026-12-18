#include "numerics/krylov.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static double dot(size_t n, const double *a, const double *b) {
    double s = 0.0;
    for (size_t i = 0; i < n; ++i) {
        s += a[i] * b[i];
    }
    return s;
}

int hem_pcg(size_t n, HemOpApply apply, HemOpApply precond, void *ctx, const double *b, double *x,
            double rel_tol, int max_iter, HemSolveStats *stats) {
    HemSolveStats st = {0, 0.0, 0};
    if (!apply || !b || !x || max_iter < 0) {
        return -1;
    }
    double *r = (double *)malloc(4 * (n ? n : 1) * sizeof(double));
    if (!r) {
        return -1;
    }
    double *z = r + n, *p = z + n, *q = p + n;
    const double bnorm = sqrt(dot(n, b, b));
    int rc = 1;
    if (bnorm == 0.0) {
        memset(x, 0, n * sizeof(double));
        rc = 0;
    } else {
        apply(ctx, x, q);
        for (size_t i = 0; i < n; ++i) {
            r[i] = b[i] - q[i];
        }
        if (sqrt(dot(n, r, r)) <= rel_tol * bnorm) {
            rc = 0;
        }
        if (precond) {
            precond(ctx, r, z);
        } else {
            memcpy(z, r, n * sizeof(double));
        }
        memcpy(p, z, n * sizeof(double));
        double rz = dot(n, r, z);
        for (int it = 0; rc == 1 && it < max_iter; ++it) {
            apply(ctx, p, q);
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
            if (sqrt(dot(n, r, r)) <= rel_tol * bnorm) {
                rc = 0;
                break;
            }
            if (precond) {
                precond(ctx, r, z);
            } else {
                memcpy(z, r, n * sizeof(double));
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
    apply(ctx, x, q);
    for (size_t i = 0; i < n; ++i) {
        r[i] = b[i] - q[i];
    }
    const double rnorm = sqrt(dot(n, r, r));
    st.rel_residual = bnorm > 0.0 ? rnorm / bnorm : rnorm;
    rc = rnorm <= rel_tol * bnorm ? 0 : 1;
    st.converged = rc == 0;
    free(r);
    if (stats) {
        *stats = st;
    }
    return rc;
}
