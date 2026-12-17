/*
 * Matrix-free Krylov solvers on the CPU (double precision): the reference for the GPU's
 * hem_gpu_pcg_* (gpu_num.h), and the solver of operators that are not a 7-point stencil (the
 * voxel finite elements of structural statics, ...). The operator and the preconditioner are
 * callbacks, so a module keeps its own storage.
 */
#ifndef HEM_NUMERICS_KRYLOV_H
#define HEM_NUMERICS_KRYLOV_H

#include "numerics/poisson.h"

#include <stddef.h>

/* y = A x (or y = M^-1 x for a preconditioner), n values each. */
typedef void (*HemOpApply)(void *ctx, const double *x, double *y);

/* Solve A x = b, A symmetric positive definite, by conjugate gradients preconditioned with
 * `precond` (NULL: none), from the x given. Stops when ||b - A x|| <= rel_tol ||b|| (the true
 * residual is confirmed at the end) or after max_iter iterations. 0 when converged, 1 when not,
 * -1 on bad input or out of memory. */
int hem_pcg(size_t n, HemOpApply apply, HemOpApply precond, void *ctx, const double *b, double *x,
            double rel_tol, int max_iter, HemSolveStats *stats);

#endif
