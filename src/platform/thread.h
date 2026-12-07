/*
 * Threads, mutexes and condition variables over pthreads (POSIX) and Win32, since C11
 * <threads.h> is missing from some toolchains (MSVC, older macOS SDKs).
 */
#ifndef HEM_PLATFORM_THREAD_H
#define HEM_PLATFORM_THREAD_H

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
typedef HANDLE HemThread;
typedef SRWLOCK HemMutex;
typedef CONDITION_VARIABLE HemCond;
#else
#include <pthread.h>
typedef pthread_t HemThread;
typedef pthread_mutex_t HemMutex;
typedef pthread_cond_t HemCond;
#endif

typedef void (*HemThreadFn)(void *arg);

/** Start a thread; 0 on success. Detached threads clean up by themselves. */
int hem_thread_start(HemThread *t, HemThreadFn fn, void *arg);
int hem_thread_start_detached(HemThreadFn fn, void *arg);
void hem_thread_join(HemThread t);

void hem_mutex_init(HemMutex *m);
void hem_mutex_destroy(HemMutex *m);
void hem_mutex_lock(HemMutex *m);
void hem_mutex_unlock(HemMutex *m);

void hem_cond_init(HemCond *c);
void hem_cond_destroy(HemCond *c);
/** Wait (the mutex is held on entry and on return); `ms` < 0 waits without a time limit.
 *  Returns 0 when woken, 1 on time-out (spurious wake-ups are possible). */
int hem_cond_wait(HemCond *c, HemMutex *m, long ms);
void hem_cond_broadcast(HemCond *c);

void hem_sleep_ms(long ms);

#endif
