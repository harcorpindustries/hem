/*
 * Poisson problems on a uniform 3D grid: the CPU reference (double precision) for the GPU
 * solvers in gpu_num.h and the building block of implicit heat, pressure projection and
 * electrostatics.
 *
 * The unknowns are the interior nodes of a box, nx * ny * nz of them, spaced hx, hy, hz, with
 * u = 0 on the boundary (homogeneous Dirichlet; inhomogeneous values go into f). The operator
 * is A = -Laplacian with the 7-point stencil, which is symmetric positive definite:
 *   (A u)_ijk = (2u - u_i-1 - u_i+1) / hx^2 + (same in y) / hy^2 + (same in z) / hz^2
 * Node (i, j, k) is stored at i + nx * (j + ny * k).
 *
 * Multigrid coarsens by two in every axis, so it needs odd sizes: nx = 2 * nx_coarse + 1.
 * Sizes 2^m - 1 coarsen all the way down; other odd sizes stop earlier and smooth more on the
 * coarsest level.
 */
#ifndef HEM_NUMERICS_POISSON_H
#define HEM_NUMERICS_POISSON_H

#include <stddef.h>
#include <stdint.h>

#define HEM_MG_MAX_LEVELS 16

typedef struct HemGrid3 {
    uint32_t nx, ny, nz; /* interior nodes per axis */
    double hx, hy, hz;   /* node spacing, m */
} HemGrid3;

typedef enum HemSolveMethod {
    HEM_SOLVE_JACOBI = 0, /* damped Jacobi (omega 6/7): simple, slow; a reference */
    HEM_SOLVE_CG,         /* conjugate gradients */
    HEM_SOLVE_MG          /* geometric multigrid V(2,2) cycles, red-black Gauss-Seidel */
} HemSolveMethod;

typedef struct HemSolveStats {
    int iterations;      /* sweeps, CG iterations or V-cycles */
    double rel_residual; /* ||f - A u|| / ||f|| at the end */
    int converged;       /* reached the tolerance */
} HemSolveStats;

size_t hem_grid3_count(const HemGrid3 *g);

/* Levels multigrid can use for this grid (1 = no coarsening possible). */
int hem_mg_levels(const HemGrid3 *g);
/* The grid one level coarser: (n - 1) / 2 nodes, twice the spacing. */
HemGrid3 hem_grid3_coarse(const HemGrid3 *g);
/* Red-black sweeps on the coarsest level of a V-cycle (enough to solve it well). */
int hem_mg_coarse_sweeps(const HemGrid3 *coarsest);

void hem_poisson_apply(const HemGrid3 *g, const double *u, double *out);
void hem_poisson_residual(const HemGrid3 *g, const double *u, const double *f, double *r);
double hem_norm2(size_t n, const double *a);

/* One red-black Gauss-Seidel sweep (red nodes: i + j + k even, then black). */
void hem_poisson_rbgs(const HemGrid3 *g, const double *f, double *u);
/* Full-weighting restriction of a fine-grid vector to the coarse grid. */
void hem_mg_restrict(const HemGrid3 *fine, const double *r, double *coarse);
/* Trilinear prolongation of a coarse correction, added to the fine vector. */
void hem_mg_prolong_add(const HemGrid3 *fine, const double *coarse, double *u);

/* Solve A u = f from the initial u (zero it first for a cold start). Stops when the relative
 * residual is below rel_tol or after max_iter iterations / cycles. 0 when converged, 1 when
 * not, -1 on bad input or out of memory. */
int hem_poisson_solve(const HemGrid3 *g, HemSolveMethod method, const double *f, double *u,
                      double rel_tol, int max_iter, HemSolveStats *stats);

#endif
