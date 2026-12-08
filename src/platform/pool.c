#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* sysconf */
#endif

#include "platform/pool.h"

#include <stdlib.h>

#include "platform/thread.h"

#if !defined(_WIN32)
#include <unistd.h>
#endif

typedef struct Worker {
    HemPool *pool;
    int id;
    HemThread thread;
} Worker;

struct HemPool {
    int threads;
    Worker *w;
    int started; /* worker threads running */
    HemMutex lock;
    HemCond go, done;
    unsigned gen; /* bumped for every run */
    int pending;  /* workers still busy with the current run */
    int quit;
    HemPoolFn fn;
    void *ctx;
};

static void worker_main(void *arg) {
    Worker *w = (Worker *)arg;
    HemPool *p = w->pool;
    unsigned seen = 0;
    hem_mutex_lock(&p->lock);
    for (;;) {
        while (p->gen == seen && !p->quit) {
            hem_cond_wait(&p->go, &p->lock, -1);
        }
        if (p->quit) {
            break;
        }
        seen = p->gen;
        const HemPoolFn fn = p->fn;
        void *ctx = p->ctx;
        const int parts = p->threads;
        hem_mutex_unlock(&p->lock);
        fn(ctx, w->id, parts);
        hem_mutex_lock(&p->lock);
        if (--p->pending == 0) {
            hem_cond_broadcast(&p->done);
        }
    }
    hem_mutex_unlock(&p->lock);
}

HemPool *hem_pool_create(int threads) {
    if (threads < 2) {
        return NULL;
    }
    HemPool *p = (HemPool *)calloc(1, sizeof *p);
    if (!p) {
        return NULL;
    }
    p->w = (Worker *)calloc((size_t)threads, sizeof *p->w);
    if (!p->w) {
        free(p);
        return NULL;
    }
    p->threads = threads;
    hem_mutex_init(&p->lock);
    hem_cond_init(&p->go);
    hem_cond_init(&p->done);
    for (int i = 1; i < threads; ++i) {
        p->w[i].pool = p;
        p->w[i].id = i;
        if (hem_thread_start(&p->w[i].thread, worker_main, &p->w[i]) != 0) {
            break;
        }
        p->started++;
    }
    if (p->started != threads - 1) {
        hem_pool_destroy(p);
        return NULL;
    }
    return p;
}

void hem_pool_destroy(HemPool *p) {
    if (!p) {
        return;
    }
    hem_mutex_lock(&p->lock);
    p->quit = 1;
    hem_cond_broadcast(&p->go);
    hem_mutex_unlock(&p->lock);
    for (int i = 1; i <= p->started; ++i) {
        hem_thread_join(p->w[i].thread);
    }
    hem_cond_destroy(&p->done);
    hem_cond_destroy(&p->go);
    hem_mutex_destroy(&p->lock);
    free(p->w);
    free(p);
}

int hem_pool_size(const HemPool *p) {
    return p ? p->threads : 1;
}

void hem_pool_run(HemPool *p, HemPoolFn fn, void *ctx) {
    if (!p) {
        fn(ctx, 0, 1);
        return;
    }
    hem_mutex_lock(&p->lock);
    p->fn = fn;
    p->ctx = ctx;
    p->pending = p->threads - 1;
    p->gen++;
    hem_cond_broadcast(&p->go);
    hem_mutex_unlock(&p->lock);
    fn(ctx, 0, p->threads);
    hem_mutex_lock(&p->lock);
    while (p->pending > 0) {
        hem_cond_wait(&p->done, &p->lock, -1);
    }
    hem_mutex_unlock(&p->lock);
}

static int env_threads(void) {
    const char *v = getenv("HEM_THREADS");
    if (!v || !v[0]) {
        return 0;
    }
    const long n = strtol(v, NULL, 10);
    return n > 0 ? (int)(n > 64 ? 64 : n) : 0;
}

int hem_threads_forced(void) {
    return env_threads() > 0;
}

int hem_threads_wanted(void) {
    const int forced = env_threads();
    if (forced > 0) {
        return forced;
    }
    long n = 1;
#if defined(_WIN32)
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    n = (long)si.dwNumberOfProcessors;
#else
    n = sysconf(_SC_NPROCESSORS_ONLN);
#endif
    if (n < 1) {
        n = 1;
    }
    return (int)(n > 16 ? 16 : n);
}
