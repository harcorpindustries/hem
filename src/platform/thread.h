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
typedef INIT_ONCE HemOnce;
#define HEM_ONCE_INIT INIT_ONCE_STATIC_INIT
#else
#include <pthread.h>
typedef pthread_t HemThread;
typedef pthread_mutex_t HemMutex;
typedef pthread_cond_t HemCond;
typedef pthread_once_t HemOnce;
#define HEM_ONCE_INIT PTHREAD_ONCE_INIT
#endif

typedef void (*HemThreadFn)(void *arg);

/** Start a thread; 0 on success. Detached threads clean up by themselves. */
int hem_thread_start(HemThread *t, HemThreadFn fn, void *arg);
int hem_thread_start_detached(HemThreadFn fn, void *arg);
void hem_thread_join(HemThread t);

/** Ask the scheduler to treat the calling thread as work the user is waiting for: on macOS,
 *  QOS_CLASS_USER_INITIATED (raised to it, never lowered), so it runs on performance cores;
 *  elsewhere nothing. Every thread hem_thread_start starts does this first. */
void hem_thread_qos_worker(void);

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

/** Run `fn` exactly once for `once` (initialised with HEM_ONCE_INIT), however many threads
 *  call this at the same time; every caller returns after `fn` has finished. */
void hem_once(HemOnce *once, void (*fn)(void));

#endif
