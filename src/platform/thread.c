#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* clock_gettime, nanosleep */
#endif

#include "platform/thread.h"

#include <stdlib.h>
#include <string.h>

typedef struct ThreadStart {
    HemThreadFn fn;
    void *arg;
} ThreadStart;

#if defined(_WIN32)

static DWORD WINAPI trampoline(LPVOID p) {
    ThreadStart st = *(ThreadStart *)p;
    free(p);
    st.fn(st.arg);
    return 0;
}

static int start(HemThread *t, HemThreadFn fn, void *arg, int detach) {
    ThreadStart *st = (ThreadStart *)malloc(sizeof *st);
    if (!st) {
        return -1;
    }
    st->fn = fn;
    st->arg = arg;
    HANDLE h = CreateThread(NULL, 0, trampoline, st, 0, NULL);
    if (!h) {
        free(st);
        return -1;
    }
    if (detach) {
        CloseHandle(h);
    } else {
        *t = h;
    }
    return 0;
}

void hem_thread_qos_worker(void) {}

void hem_thread_join(HemThread t) {
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
}

void hem_mutex_init(HemMutex *m) {
    InitializeSRWLock(m);
}
void hem_mutex_destroy(HemMutex *m) {
    (void)m;
}
void hem_mutex_lock(HemMutex *m) {
    AcquireSRWLockExclusive(m);
}
void hem_mutex_unlock(HemMutex *m) {
    ReleaseSRWLockExclusive(m);
}

void hem_cond_init(HemCond *c) {
    InitializeConditionVariable(c);
}
void hem_cond_destroy(HemCond *c) {
    (void)c;
}
int hem_cond_wait(HemCond *c, HemMutex *m, long ms) {
    if (!SleepConditionVariableSRW(c, m, ms < 0 ? INFINITE : (DWORD)ms, 0)) {
        return GetLastError() == ERROR_TIMEOUT ? 1 : 0;
    }
    return 0;
}
void hem_cond_broadcast(HemCond *c) {
    WakeAllConditionVariable(c);
}

void hem_sleep_ms(long ms) {
    Sleep((DWORD)ms);
}

static BOOL CALLBACK once_trampoline(PINIT_ONCE once, PVOID fn, PVOID *ctx) {
    (void)once;
    (void)ctx;
    void (*f)(void) = NULL;
    memcpy(&f, &fn, sizeof f); /* a function pointer passed through the void * parameter */
    f();
    return TRUE;
}

void hem_once(HemOnce *once, void (*fn)(void)) {
    PVOID p = NULL;
    memcpy(&p, &fn, sizeof p);
    (void)InitOnceExecuteOnce(once, once_trampoline, p, NULL);
}

#else

#include <errno.h>
#include <time.h>
#if defined(__APPLE__)
#include <pthread/qos.h>
#endif

void hem_thread_qos_worker(void) {
#if defined(__APPLE__)
    /* new pthreads start at QOS_CLASS_DEFAULT; the app's main thread is user-interactive */
    if ((int)qos_class_self() < (int)QOS_CLASS_USER_INITIATED) {
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
    }
#endif
}

static void *trampoline(void *p) {
    ThreadStart st = *(ThreadStart *)p;
    free(p);
    hem_thread_qos_worker();
    st.fn(st.arg);
    return NULL;
}

static int start(HemThread *t, HemThreadFn fn, void *arg, int detach) {
    ThreadStart *st = (ThreadStart *)malloc(sizeof *st);
    if (!st) {
        return -1;
    }
    st->fn = fn;
    st->arg = arg;
    pthread_t th;
    if (pthread_create(&th, NULL, trampoline, st) != 0) {
        free(st);
        return -1;
    }
    if (detach) {
        pthread_detach(th);
    } else {
        *t = th;
    }
    return 0;
}

void hem_thread_join(HemThread t) {
    pthread_join(t, NULL);
}

void hem_mutex_init(HemMutex *m) {
    pthread_mutex_init(m, NULL);
}
void hem_mutex_destroy(HemMutex *m) {
    pthread_mutex_destroy(m);
}
void hem_mutex_lock(HemMutex *m) {
    pthread_mutex_lock(m);
}
void hem_mutex_unlock(HemMutex *m) {
    pthread_mutex_unlock(m);
}

void hem_cond_init(HemCond *c) {
    pthread_cond_init(c, NULL);
}
void hem_cond_destroy(HemCond *c) {
    pthread_cond_destroy(c);
}
int hem_cond_wait(HemCond *c, HemMutex *m, long ms) {
    if (ms < 0) {
        pthread_cond_wait(c, m);
        return 0;
    }
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    return pthread_cond_timedwait(c, m, &ts) == ETIMEDOUT ? 1 : 0;
}
void hem_cond_broadcast(HemCond *c) {
    pthread_cond_broadcast(c);
}

void hem_sleep_ms(long ms) {
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

void hem_once(HemOnce *once, void (*fn)(void)) {
    (void)pthread_once(once, fn);
}

#endif

int hem_thread_start(HemThread *t, HemThreadFn fn, void *arg) {
    return start(t, fn, arg, 0);
}

int hem_thread_start_detached(HemThreadFn fn, void *arg) {
    return start(NULL, fn, arg, 1);
}
