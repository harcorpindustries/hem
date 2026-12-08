/*
 * A small fixed thread pool for the CPU solver: hem_pool_run calls fn(ctx, part, parts) once
 * for every part 0 .. parts-1, one part per thread (the caller does part 0), and returns when
 * all are done. Parts are given to threads in a fixed way, so work split by part index is
 * deterministic for a given thread count.
 */
#ifndef HEM_PLATFORM_POOL_H
#define HEM_PLATFORM_POOL_H

typedef struct HemPool HemPool;

typedef void (*HemPoolFn)(void *ctx, int part, int parts);

/** A pool of `threads` threads in all (the caller counts as one); NULL when threads < 2 or on
 *  failure (callers then run serially). */
HemPool *hem_pool_create(int threads);
void hem_pool_destroy(HemPool *p);
/** Threads in the pool (1 for NULL). */
int hem_pool_size(const HemPool *p);
/** Run fn for every part, in parallel; serially (fn(ctx, 0, 1)) when p is NULL. */
void hem_pool_run(HemPool *p, HemPoolFn fn, void *ctx);

/** Threads the CPU solver uses: the HEM_THREADS environment variable when it is a positive
 *  number (capped at 64), else the processor count (capped at 16). */
int hem_threads_wanted(void);
/** 1 when HEM_THREADS asks for a thread count explicitly (the solver then uses threads even
 *  on grids too small to gain from them; tests use this). */
int hem_threads_forced(void);

#endif
