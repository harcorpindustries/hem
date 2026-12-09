/*
 * Shared GPU numerics (shaders/numerics/linalg.wgsl): the building blocks every physics module
 * uses, built and tested once.
 *   - sums, sums of squares and dot products of float vectors (partials on the GPU, added on
 *     the host in double precision)
 *   - exclusive prefix sums of u32 vectors and stream compaction to an index list
 *   - Philox random words, identical to the CPU's (numerics/philox.h)
 *   - Poisson solves A u = f (numerics/poisson.h: A = -Laplacian, zero Dirichlet boundary) by
 *     damped Jacobi, conjugate gradients or multigrid V-cycles, all on the GPU
 *
 * Work is recorded into one command encoder and submitted when a result is read back (or the
 * parameter ring fills), so a solve costs one submit per convergence check, not per kernel.
 * Errors make the context fail: every later call returns -1 and hem_gpu_num_error says why.
 */
#ifndef HEM_NUMERICS_GPU_NUM_H
#define HEM_NUMERICS_GPU_NUM_H

#include "gpu/gpu_context.h"
#include "numerics/poisson.h"

#include <stdint.h>

typedef struct HemGpuNum HemGpuNum;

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
