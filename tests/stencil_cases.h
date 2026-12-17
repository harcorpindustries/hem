/*
 * Masked 7-point problems for the multigrid tests (unit.numerics, gpu.numerics): a box with a
 * round hole of cells that take no part (diag 0), different weights along each axis, walls with
 * no flux (a singular, pure Neumann operator) or with a Dirichlet face at x = 0, and optionally
 * periodic along z. The right side is smooth and, for the singular operator, of zero mean over
 * the cells that take part.
 */
#ifndef HEM_TESTS_STENCIL_CASES_H
#define HEM_TESTS_STENCIL_CASES_H

#include "numerics/stencil.h"

#include <math.h>
#include <stdlib.h>

typedef struct StencilCase {
    HemStencil7 op;
    double *coef, *b;
    size_t n;
} StencilCase;

static inline int sc_in_hole(const uint32_t n[3], uint32_t i, uint32_t j) {
    const double x = (i + 0.5) / n[0] - 0.4, y = (j + 0.5) / n[1] - 0.55;
    return x * x + y * y < 0.15 * 0.15;
}

/* 0, or -1 when out of memory */
static inline int sc_build(StencilCase *c, uint32_t nx, uint32_t ny, uint32_t nz, int dirichlet,
                           int periodic_z) {
    const double wa[3] = {1.0, 2.0, 0.5};
    c->op.n[0] = nx;
    c->op.n[1] = ny;
    c->op.n[2] = nz;
    c->op.periodic = periodic_z ? 4u : 0u;
    c->op.offdiag = 1.0;
    c->n = (size_t)nx * ny * nz;
    c->coef = (double *)calloc(4 * c->n, sizeof(double));
    c->b = (double *)calloc(c->n, sizeof(double));
    if (!c->coef || !c->b) {
        free(c->coef);
        free(c->b);
        return -1;
    }
    c->op.coef = c->coef;
    /* weights between cells that both take part; diag their sum (+ the Dirichlet face's) */
    for (uint32_t k = 0; k < nz; ++k) {
        for (uint32_t j = 0; j < ny; ++j) {
            for (uint32_t i = 0; i < nx; ++i) {
                const size_t q = i + (size_t)nx * (j + (size_t)ny * k);
                if (sc_in_hole(c->op.n, i, j)) {
                    continue;
                }
                for (int a = 0; a < 3; ++a) {
                    const long nb = hem_stencil7_neighbour(&c->op, i, j, k, a, +1);
                    if (nb < 0) {
                        continue;
                    }
                    const uint32_t ni = (uint32_t)((size_t)nb % nx);
                    const uint32_t nj = (uint32_t)(((size_t)nb / nx) % ny);
                    if (sc_in_hole(c->op.n, ni, nj)) {
                        continue;
                    }
                    c->coef[4 * q + 1 + (size_t)a] = wa[a];
                    c->coef[4 * q] += wa[a];
                    c->coef[4 * (size_t)nb] += wa[a];
                }
                if (dirichlet && i == 0) {
                    c->coef[4 * q] += 2.0 * wa[0];
                }
            }
        }
    }
    double sum = 0.0;
    size_t cnt = 0;
    for (size_t q = 0; q < c->n; ++q) {
        const size_t i = q % nx, j = (q / nx) % ny, k = q / ((size_t)nx * ny);
        if (c->coef[4 * q] > 0.0) {
            c->b[q] = cos(3.1 * (i + 0.5) / nx) * sin(2.3 * (j + 0.5) / ny + 0.4) +
                      0.3 * cos(6.2831853 * (k + 0.5) / nz);
            sum += c->b[q];
            ++cnt;
        }
    }
    for (size_t q = 0; !dirichlet && q < c->n; ++q) {
        if (c->coef[4 * q] > 0.0) {
            c->b[q] -= sum / (double)cnt;
        }
    }
    return 0;
}

static inline void sc_free(StencilCase *c) {
    free(c->coef);
    free(c->b);
}

/* The largest difference of x and y over the cells that take part, after removing each one's
 * mean when the operator is singular, relative to the largest |y|. */
static inline double sc_diff(const StencilCase *c, const double *x, const double *y, int singular) {
    double mx = 0.0, my = 0.0;
    size_t cnt = 0;
    for (size_t q = 0; q < c->n; ++q) {
        if (c->coef[4 * q] > 0.0) {
            mx += x[q];
            my += y[q];
            ++cnt;
        }
    }
    mx = singular && cnt ? mx / (double)cnt : 0.0;
    my = singular && cnt ? my / (double)cnt : 0.0;
    double d = 0.0, peak = 0.0;
    for (size_t q = 0; q < c->n; ++q) {
        if (c->coef[4 * q] > 0.0) {
            d = fmax(d, fabs((x[q] - mx) - (y[q] - my)));
            peak = fmax(peak, fabs(y[q] - my));
        }
    }
    return peak > 0.0 ? d / peak : d;
}

#endif
