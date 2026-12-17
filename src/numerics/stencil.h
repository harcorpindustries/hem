/*
 * Variable-coefficient 7-point operators on a grid of cells: the CPU reference (double
 * precision) for the GPU solver in gpu_num.h, and the building block of implicit heat
 * conduction, variable-density pressure projection and electrostatics with a permittivity map.
 *
 * Cell (i, j, k) of an nx * ny * nz grid is stored at i + nx * (j + ny * k). The operator is
 *   (A x)_c = diag_c x_c - offdiag * sum over the six neighbours n of w_cn x_n
 * where the weight between a cell and its +1 neighbour along axis a is stored with the cell
 * (`coef[4 c + 1 + a]`), so the matrix is symmetric by construction. A weight on the last cell
 * of an axis couples it to the first cell when that axis is periodic and is ignored otherwise.
 * With positive weights and diag_c >= offdiag * (sum of its weights), strictly somewhere, the
 * matrix is symmetric positive definite and conjugate gradients converge.
 *
 * Cells that take no part (outside a body) are given diag = 1 and zero weights: their unknown
 * stays at what the right-hand side says (zero, for a correction).
 */
#ifndef HEM_NUMERICS_STENCIL_H
#define HEM_NUMERICS_STENCIL_H

#include "numerics/poisson.h"

#include <stddef.h>
#include <stdint.h>

typedef struct HemStencil7 {
    uint32_t n[3];      /* cells per axis */
    unsigned periodic;  /* bit a set: axis a wraps around */
    const double *coef; /* 4 per cell: diag, w+x, w+y, w+z */
    double offdiag;     /* factor on every weight (1: the matrix as stored) */
} HemStencil7;

size_t hem_stencil7_count(const HemStencil7 *op);
/* Index of the neighbour of cell (i, j, k) one step along axis a in direction d (+1 / -1), or
 * -1 at a non-periodic edge (and for axes of one cell). */
long hem_stencil7_neighbour(const HemStencil7 *op, uint32_t i, uint32_t j, uint32_t k, int a,
                            int d);
/* out = A x */
void hem_stencil7_apply(const HemStencil7 *op, const double *x, double *out);
/* Solve A x = b by conjugate gradients preconditioned with the diagonal (Jacobi), from the x
 * given. Stops when ||b - A x|| <= rel_tol ||b|| or after max_iter iterations. 0 when
 * converged, 1 when not, -1 on bad input or out of memory. */
int hem_stencil7_pcg(const HemStencil7 *op, const double *b, double *x, double rel_tol,
                     int max_iter, HemSolveStats *stats);

/* Multigrid-preconditioned conjugate gradients (stencil_mg.c). The coarse levels are Galerkin
 * products P^T A P with piecewise-constant aggregation of 2 x 2 x 2 cells, so every level stays
 * symmetric and masked like the fine one whatever the shape of the cells that take part (those
 * with a positive diagonal); one V-cycle of damped Jacobi sweeps preconditions. An operator with
 * no cell holding more on its diagonal than its weights (pure Neumann) is singular: it is solved
 * orthogonally to the constants of the cells that take part (the right side's mean is removed). */
typedef struct HemStencilMg HemStencilMg;

HemStencilMg *hem_stencil7_mg_create(const HemStencil7 *op, char *err, size_t err_size);
void hem_stencil7_mg_destroy(HemStencilMg *mg);
int hem_stencil7_mg_levels(const HemStencilMg *mg);
int hem_stencil7_mg_singular(const HemStencilMg *mg);
/* Level l's coefficients (4 per cell, as HemStencil7's with offdiag 1), its grid and the number
 * of cells that take part; NULL for no such level. */
const double *hem_stencil7_mg_coef(const HemStencilMg *mg, int l, uint32_t n[3], size_t *active);
/* Solve A x = b from the x given: 0 when ||b - A x|| <= rel_tol ||b||, 1 when not converged in
 * max_iter iterations. */
int hem_stencil7_mgpcg(HemStencilMg *mg, const double *b, double *x, double rel_tol, int max_iter,
                       HemSolveStats *stats);

#endif
