/*
 * Shared GPU numerics (shaders/numerics/linalg.wgsl): the building blocks every physics module
 * uses, built and tested once.
 *   - sums, sums of squares and dot products of float vectors (partials on the GPU, added on
 *     the host in double precision)
 *   - exclusive prefix sums of u32 vectors and stream compaction to an index list
 *   - Philox random words, identical to the CPU's (numerics/philox.h)
 *   - Poisson solves A u = f (numerics/poisson.h: A = -Laplacian, zero Dirichlet boundary) by
 *     damped Jacobi, conjugate gradients or multigrid V-cycles, all on the GPU
 *   - variable-coefficient 7-point solves (numerics/stencil.h) by Jacobi-preconditioned
 *     conjugate gradients, the implicit step of heat conduction and its kin
 *   - kernels of other shader modules (a physics module's own) recorded into the same command
 *     stream with the same parameter block and bindings, so a module's kernels and the solvers
 *     interleave in one submit
 *
 * Work is recorded into one command encoder and submitted when a result is read back (or the
 * parameter ring fills), so a solve costs one submit per convergence check, not per kernel.
 * Errors make the context fail: every later call returns -1 and hem_gpu_num_error says why.
 */
#ifndef HEM_NUMERICS_GPU_NUM_H
#define HEM_NUMERICS_GPU_NUM_H

#include "gpu/gpu_context.h"
#include "numerics/poisson.h"
#include "numerics/stencil.h"

#include <stdint.h>

typedef struct HemGpuNum HemGpuNum;

/* The parameter block of every kernel: struct Params in shaders/numerics/linalg.wgsl, which a
 * module's own shader repeats word for word. The meaning of each word is the kernel's. */
typedef struct HemGpuNumParams {
    uint32_t nx, ny, nz, n;
    uint32_t cx, cy, cz, color;
    float ihx2, ihy2, ihz2, omega;
    uint32_t u0, u1, u2, u3;
    float ga[4], gb[4];
} HemGpuNumParams;

/* Kernels a module's own shader may add (beyond the built-in ones). */
#define HEM_GPU_NUM_MAX_EXTRA 32

/* u32_capacity: words of integer scratch (scans, compaction, random fills need about 3n + n/255
 * + 8 words for n items); 0 picks 1 << 22. */
HemGpuNum *hem_gpu_num_create(HemGpu *gpu, uint32_t u32_capacity, char *err, size_t err_size);
void hem_gpu_num_destroy(HemGpuNum *num);
const char *hem_gpu_num_error(const HemGpuNum *num);
HemGpu *hem_gpu_num_gpu(const HemGpuNum *num);

/* A storage buffer usable by these kernels (Storage | CopySrc | CopyDst), zeroed. */
WGPUBuffer hem_gpu_num_buffer(HemGpuNum *num, const char *label, uint64_t bytes);
/* Drop cached bind groups that use `buf` (call before releasing a buffer used here). */
void hem_gpu_num_forget(HemGpuNum *num, WGPUBuffer buf);

int hem_gpu_num_upload(HemGpuNum *num, WGPUBuffer buf, uint64_t offset, const void *src,
                       uint64_t bytes);
int hem_gpu_num_download(HemGpuNum *num, WGPUBuffer buf, uint64_t offset, void *dst,
                         uint64_t bytes);
/* Submit what has been recorded. */
int hem_gpu_num_flush(HemGpuNum *num);
/* Submit what has been recorded and give the index of the latest submit, for hem_gpu_num_wait
 * (a stepper that reads nothing back keeps a bounded number of steps queued with these). */
int hem_gpu_num_submit(HemGpuNum *num, uint64_t *index);
/* Block until the GPU has finished the submit `index` and everything before it. */
int hem_gpu_num_wait(HemGpuNum *num, uint64_t index);
/* Read count floats of the scalar buffer S from S[first] (a module's kernels may write partial
 * results there from S[16] on); submits first. */
int hem_gpu_num_read_scalars(HemGpuNum *num, uint32_t first, float *out, uint32_t count);

/* Reductions over the first n floats. */
int hem_gpu_num_sum(HemGpuNum *num, WGPUBuffer a, uint32_t n, double *out);
int hem_gpu_num_sumsq(HemGpuNum *num, WGPUBuffer a, uint32_t n, double *out);
int hem_gpu_num_dot(HemGpuNum *num, WGPUBuffer a, WGPUBuffer b, uint32_t n, double *out);

/* Exclusive prefix sum of n u32 words of `in` into `out` (may be the same buffer); the total
 * goes to *total when not NULL. Wraps modulo 2^32 like any u32 sum. */
int hem_gpu_num_scan_u32(HemGpuNum *num, WGPUBuffer in, WGPUBuffer out, uint32_t n,
                         uint32_t *total);
/* Indices i < n with flags[i] != 0, in increasing order, to out[0 .. *count). */
int hem_gpu_num_compact(HemGpuNum *num, WGPUBuffer flags, WGPUBuffer out, uint32_t n,
                        uint32_t *count);
/* The integer scratch U (binding 5 of every kernel): a module whose kernels keep integer work
 * there (keys, indices, counters) reads and writes it with upload / download, and scans part of
 * it in place. Its size is the u32_capacity given at create. */
WGPUBuffer hem_gpu_num_scratch(HemGpuNum *num);
uint32_t hem_gpu_num_scratch_words(const HemGpuNum *num);
/* Recorded, not submitted: the exclusive prefix sum of U[at .. at + n) in place, with
 * U[tmp ..) as the block sums' scratch (about n / 255 + 8 words). 0 or -1. */
int hem_gpu_num_scan_scratch(HemGpuNum *num, uint32_t at, uint32_t n, uint32_t tmp);
/* n Philox words as hem_philox_fill(seed, c0, c1, n, ...) makes them. */
int hem_gpu_num_rng_fill(HemGpuNum *num, WGPUBuffer out, uint32_t n, uint64_t seed, uint32_t c0,
                         uint32_t c1);

/* Grid-to-grid transfer (world/transfer.h has the CPU reference and works out the mapping):
 * destination sample i along axis a sits at source index first[a] + i * step[a]; conservative
 * treats both as cell-centred densities (cell i covers [first + i step, first + (i + 1) step)).
 * Recorded, not submitted. */
int hem_gpu_num_transfer(HemGpuNum *num, WGPUBuffer src, const uint32_t scount[3], WGPUBuffer dst,
                         const uint32_t dcount[3], const double first[3], const double step[3],
                         int conservative, double fill);

/* ------------------------------------------------------------------ a module's own kernels
 * The shader declares struct Params as linalg.wgsl does and the same bindings: 0 the
 * parameters (uniform, one slot per dispatch), 1..3 the float vectors A, B, C, 4 the scalars S,
 * 5 the integer scratch U. Every entry point is 256 threads wide over a flat index spread over a
 * 2D grid of workgroups (use flat_id as linalg.wgsl does). Never bind one buffer twice. */

/* Compile `wgsl` and add its entry points; the id of the first is returned (the others follow
 * in order), or -1. */
int hem_gpu_num_add_kernels(HemGpuNum *num, const char *label, const char *wgsl,
                            const char *const *entries, int count);
/* Record kernel `kernel` over `items` threads (rounded up to whole workgroups). */
int hem_gpu_num_run(HemGpuNum *num, int kernel, WGPUBuffer a, WGPUBuffer b, WGPUBuffer c,
                    const HemGpuNumParams *p, uint64_t items);
/* Recorded: buf[0 .. n) = 0; dst[0 .. n) = src[0 .. n). */
int hem_gpu_num_zero(HemGpuNum *num, WGPUBuffer buf, uint32_t n);
int hem_gpu_num_copy(HemGpuNum *num, WGPUBuffer src, WGPUBuffer dst, uint32_t n);

/* ------------------------------------------------------------------ variable-coefficient
 * stencil (numerics/stencil.h): A x = b with the coefficients (4 floats per cell: diag, w+x,
 * w+y, w+z) at the start of a buffer the caller owns and may rewrite between solves. */

typedef struct HemGpuStencil HemGpuStencil;

HemGpuStencil *hem_gpu_stencil_create(HemGpuNum *num, const uint32_t n[3], unsigned periodic,
                                      WGPUBuffer coef, char *err, size_t err_size);
void hem_gpu_stencil_destroy(HemGpuStencil *st);
/* The solution x and right-hand side b (n floats each), for modules to fill and read. */
WGPUBuffer hem_gpu_stencil_x(const HemGpuStencil *st);
WGPUBuffer hem_gpu_stencil_b(const HemGpuStencil *st);
/* Jacobi-preconditioned conjugate gradients on the GPU, from x (zeroed first when zero_x),
 * the weights scaled by `offdiag`. 0 when ||b - A x|| <= rel_tol ||b||, 1 when not converged
 * in max_iter iterations, -1 on error. One number is read back every ten iterations. */
int hem_gpu_stencil_solve(HemGpuStencil *st, double offdiag, int zero_x, double rel_tol,
                          int max_iter, HemSolveStats *stats);
/* out = A x (recorded). */
int hem_gpu_stencil_apply(HemGpuStencil *st, double offdiag, WGPUBuffer x, WGPUBuffer out);
/* Multigrid preconditioning: the levels of mg (built on the CPU from the same operator) to the
 * GPU; call again when the coefficients change. Then conjugate gradients preconditioned by one
 * V-cycle of the CPU reference's (hem_stencil7_mgpcg), every vector and scalar on the GPU, one
 * number read back every four iterations; the operator is the levels' fine one. Converged when
 * the recurrence's relative residual is at most rel_tol (single precision cannot measure the
 * true one below about 1e-7 diag |x| / |b|). 0 converged, 1 not, -1 error. */
int hem_gpu_stencil_multigrid(HemGpuStencil *st, const HemStencilMg *mg, char *err,
                              size_t err_size);
int hem_gpu_stencil_mgpcg(HemGpuStencil *st, int zero_x, double rel_tol, int max_iter,
                          HemSolveStats *stats);

/* ------------------------------------------------------------------ matrix-free PCG
 * Conjugate gradients for any symmetric positive definite operator a module records itself
 * (numerics/krylov.h has the CPU reference): the operator `apply` records y = A x into the
 * command stream (its kernels may be the module's own, hem_gpu_num_add_kernels); the
 * preconditioner is `precond` when given, else the pointwise product with `inv_diag` (Jacobi)
 * when given, else none. Scalars stay on the GPU; one number is read back every ten iterations
 * and the true residual confirms convergence, as for the stencil solver. */

typedef struct HemGpuOp {
    int (*apply)(void *ctx, WGPUBuffer x, WGPUBuffer y);
    int (*precond)(void *ctx, WGPUBuffer r, WGPUBuffer z);
    WGPUBuffer inv_diag;
    void *ctx;
} HemGpuOp;

typedef struct HemGpuPcg HemGpuPcg;

HemGpuPcg *hem_gpu_pcg_create(HemGpuNum *num, uint32_t n, char *err, size_t err_size);
void hem_gpu_pcg_destroy(HemGpuPcg *s);
/* The solution x and right-hand side b (n floats each), for modules to fill and read. */
WGPUBuffer hem_gpu_pcg_x(const HemGpuPcg *s);
WGPUBuffer hem_gpu_pcg_b(const HemGpuPcg *s);
/* 0 converged, 1 not in max_iter iterations, -1 error. */
int hem_gpu_pcg_solve(HemGpuPcg *s, const HemGpuOp *op, int zero_x, double rel_tol, int max_iter,
                      HemSolveStats *stats);
/* Recorded: out[i] = diag[i] * a[i] for i < n. */
int hem_gpu_num_vmul(HemGpuNum *num, WGPUBuffer a, WGPUBuffer diag, WGPUBuffer out, uint32_t n);

/* ------------------------------------------------------------------ Poisson */

typedef struct HemGpuPoisson HemGpuPoisson;

HemGpuPoisson *hem_gpu_poisson_create(HemGpuNum *num, const HemGrid3 *g, char *err,
                                      size_t err_size);
void hem_gpu_poisson_destroy(HemGpuPoisson *p);
/* f, and the starting u (NULL: zero), as nx * ny * nz floats. */
int hem_gpu_poisson_set(HemGpuPoisson *p, const float *f, const float *u0);
int hem_gpu_poisson_solve(HemGpuPoisson *p, HemSolveMethod method, double rel_tol, int max_iter,
                          HemSolveStats *stats);
int hem_gpu_poisson_get(HemGpuPoisson *p, float *u);
/* out = A u on the GPU (for tests of the operator). */
int hem_gpu_poisson_apply(HemGpuPoisson *p, const float *u, float *out);
/* The solution and right-hand side buffers (nx * ny * nz floats), for modules to bind. */
WGPUBuffer hem_gpu_poisson_u(const HemGpuPoisson *p);
WGPUBuffer hem_gpu_poisson_f(const HemGpuPoisson *p);

#endif
