/*
 * The run activity (platform/activity.h) and the worker threads' scheduling class
 * (hem_thread_qos_worker, platform/thread.h):
 *   - the activity is counted, works from any thread, and is held exactly while a holder has it;
 *   - on macOS the system sees it (a "PreventUserIdleSystemSleep" power assertion named after
 *     the run, from IOPMCopyAssertionsByProcess) while held, and no longer once released;
 *   - a run through the API (hem_solver_run) holds it while it goes and releases it at the end;
 *   - on macOS the threads HEM starts, and so the CPU solver's pool, run at
 *     QOS_CLASS_USER_INITIATED or above.
 */
#include "hem_test.h"

#include "platform/activity.h"
#include "platform/pool.h"
#include "platform/thread.h"

#include <hem/hem.h>

#include <string.h>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/pwr_mgt/IOPMLib.h>
#include <pthread/qos.h>
#include <unistd.h>

/* 1 when this process holds a power assertion named after the run, 0 when not, -1 when the
 * system's list cannot be read */
static int system_sees_activity(void) {
    CFDictionaryRef all = NULL;
    if (IOPMCopyAssertionsByProcess(&all) != kIOReturnSuccess || !all) {
        return -1;
    }
    int found = 0;
    const int pid = (int)getpid();
    CFNumberRef key = CFNumberCreate(NULL, kCFNumberIntType, &pid);
    CFArrayRef mine = key ? (CFArrayRef)CFDictionaryGetValue(all, key) : NULL;
    for (CFIndex i = 0; mine && i < CFArrayGetCount(mine); ++i) {
        CFDictionaryRef a = (CFDictionaryRef)CFArrayGetValueAtIndex(mine, i);
        CFStringRef name = (CFStringRef)CFDictionaryGetValue(a, CFSTR("AssertName"));
        char buf[128] = "";
        if (name && CFStringGetCString(name, buf, sizeof buf, kCFStringEncodingUTF8) &&
            strstr(buf, "HEM simulation running")) {
            found = 1;
        }
    }
    if (key) {
        CFRelease(key);
    }
    CFRelease(all);
    return found;
}
#endif

static int os_expected(void) {
#if defined(__APPLE__) || defined(_WIN32)
    return 1;
#else
    return 0;
#endif
}

static void test_counted(void) {
    CHECK(hem_activity_count() == 0);
    CHECK(hem_activity_os_held() == 0);
    hem_activity_begin();
    CHECK(hem_activity_count() == 1);
    CHECK(hem_activity_os_held() == os_expected());
    hem_activity_begin();
    CHECK(hem_activity_count() == 2);
    hem_activity_end();
    CHECK(hem_activity_count() == 1);
    CHECK(hem_activity_os_held() == os_expected());
    hem_activity_end();
    CHECK(hem_activity_count() == 0);
    CHECK(hem_activity_os_held() == 0);
    /* an end without a begin does nothing */
    hem_activity_end();
    CHECK(hem_activity_count() == 0);
}

static void test_hold(void) {
    int held = 0;
    hem_activity_hold(&held, 1);
    CHECK(held == 1 && hem_activity_count() == 1);
    hem_activity_hold(&held, 1); /* every frame of a run: still one holder */
    CHECK(held == 1 && hem_activity_count() == 1);
    hem_activity_hold(&held, 0);
    CHECK(held == 0 && hem_activity_count() == 0);
    hem_activity_hold(&held, 0);
    CHECK(held == 0 && hem_activity_count() == 0);
}

#if defined(__APPLE__)
static void test_system_sees_it(void) {
    const int before = system_sees_activity();
    if (before < 0) {
        printf("  (the system's power assertions cannot be read here; skipped)\n");
        return;
    }
    CHECK(before == 0);
    hem_activity_begin();
    CHECK(system_sees_activity() == 1);
    hem_activity_end();
    CHECK(system_sees_activity() == 0);
}
#endif

static void begin_on_thread(void *arg) {
    (void)arg;
    hem_activity_begin();
}

static void test_threads(void) {
    /* begun on a worker thread that then ends; released from the main thread */
    HemThread t;
    CHECK(hem_thread_start(&t, begin_on_thread, NULL) == 0);
    hem_thread_join(t);
    CHECK(hem_activity_count() == 1);
    CHECK(hem_activity_os_held() == os_expected());
    hem_activity_end();
    CHECK(hem_activity_count() == 0);
    CHECK(hem_activity_os_held() == 0);
}

typedef struct Seen {
    int calls;
    int held_every_call;
    int os_every_call;
} Seen;

static int on_progress(long done, long total, void *user) {
    (void)done;
    (void)total;
    Seen *s = (Seen *)user;
    s->calls++;
    s->held_every_call &= hem_activity_count() > 0;
    s->os_every_call &= hem_activity_os_held() == os_expected();
    return 0;
}

static void test_run_holds_it(void) {
    static const char json[] = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.02,"
                               "\"cell\":0.001},\"time\":{\"steps\":60},"
                               "\"sources\":[{\"name\":\"s\",\"type\":\"current\","
                               "\"component\":\"Ez\",\"position\":[0.01,0.01,0.0105],"
                               "\"waveform\":{\"type\":\"ricker\",\"f0\":1e10}}]}";
    HemScene scene;
    char err[256] = "";
    CHECK(hem_scene_parse_json(json, &scene, err, sizeof err) == 0);
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_CPU;
    HemSolver *sv = hem_solver_create(&scene, &opt, err, sizeof err);
    CHECK(sv != NULL);
    if (!sv) {
        hem_scene_free(&scene);
        return;
    }
    CHECK(hem_activity_count() == 0);
    Seen s = {0, 1, 1};
    CHECK(hem_solver_run(sv, on_progress, &s) == 0);
    CHECK(s.calls > 0);
    CHECK(s.held_every_call);
    CHECK(s.os_every_call);
    /* released when the run stops */
    CHECK(hem_activity_count() == 0);
    CHECK(hem_activity_os_held() == 0);
#if defined(__APPLE__)
    CHECK(system_sees_activity() <= 0);
#endif
    hem_solver_destroy(sv);
    hem_scene_free(&scene);
}

#if defined(__APPLE__)
static volatile int g_thread_qos;

static void record_qos(void *arg) {
    (void)arg;
    g_thread_qos = (int)qos_class_self();
}

static int g_part_qos[8];

static void record_part_qos(void *ctx, int part, int parts) {
    (void)ctx;
    (void)parts;
    if (part >= 0 && part < 8) {
        g_part_qos[part] = (int)qos_class_self();
    }
}

static void test_worker_qos(void) {
    HemThread t;
    CHECK(hem_thread_start(&t, record_qos, NULL) == 0);
    hem_thread_join(t);
    CHECK(g_thread_qos >= (int)QOS_CLASS_USER_INITIATED);
    HemPool *p = hem_pool_create(4);
    CHECK(p != NULL);
    if (p) {
        hem_pool_run(p, record_part_qos, NULL);
        for (int i = 1; i < 4; ++i) {
            CHECK(g_part_qos[i] >= (int)QOS_CLASS_USER_INITIATED);
        }
        hem_pool_destroy(p);
    }
    /* never lowered: a thread already above user-initiated keeps its class */
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    hem_thread_qos_worker();
    CHECK(qos_class_self() == QOS_CLASS_USER_INTERACTIVE);
}
#endif

int main(void) {
    RUN_TEST(test_counted);
    RUN_TEST(test_hold);
    RUN_TEST(test_threads);
#if defined(__APPLE__)
    RUN_TEST(test_system_sees_it);
    RUN_TEST(test_worker_qos);
#endif
    RUN_TEST(test_run_holds_it);
    return TEST_EXIT();
}
