#include "hem/hem.h"
#include "hem_test.h"
#include "platform/thread.h"

#include <string.h>

#include "embed/selftest_wgsl.h"

static void test_version(void) {
    char expect[32];
    snprintf(expect, sizeof expect, "%d.%d.%d", HEM_VERSION_MAJOR, HEM_VERSION_MINOR,
             HEM_VERSION_PATCH);
    CHECK(strcmp(hem_version_string(), expect) == 0);
    CHECK(hem_git_sha() != NULL && hem_git_sha()[0] != '\0');
}

typedef struct SinkCapture {
    int count;
    HemLogLevel last_level;
    char last[256];
} SinkCapture;

static void capture_sink(HemLogLevel level, double t, const char *msg, void *user) {
    SinkCapture *c = (SinkCapture *)user;
    (void)t;
    c->count++;
    c->last_level = level;
    snprintf(c->last, sizeof c->last, "%s", msg);
}

static void test_log_sink_and_level(void) {
    SinkCapture cap;
    memset(&cap, 0, sizeof cap);
    hem_log_set_sink(capture_sink, &cap);
    hem_log_set_level(HEM_LOG_INFO);
    HEM_DEBUG("hidden %d", 1);
    CHECK(cap.count == 0);
    HEM_WARN("visible %d", 42);
    CHECK(cap.count == 1);
    CHECK(cap.last_level == HEM_LOG_WARN);
    CHECK(strcmp(cap.last, "visible 42") == 0);
    hem_log_set_sink(NULL, NULL);
    CHECK(strcmp(hem_log_level_tag(HEM_LOG_FAIL), "FAIL") == 0);
}

/* The first call to hem_clock_seconds() fixes time zero. Several threads making that first
 * call at the same time must agree on it, and ThreadSanitizer (the tsan job runs unit.core)
 * must see no data race: the MCP server's HTTP connection threads used to race here, and
 * the race report stopped the server mid-test. Runs first, before anything reads the clock. */
#define CLOCK_THREADS 8
static HemMutex g_gate_lock;
static HemCond g_gate;
static int g_gate_open;
static double g_first[CLOCK_THREADS];

static void clock_first_use(void *arg) {
    double *out = (double *)arg;
    hem_mutex_lock(&g_gate_lock);
    while (!g_gate_open) {
        (void)hem_cond_wait(&g_gate, &g_gate_lock, -1);
    }
    hem_mutex_unlock(&g_gate_lock);
    *out = hem_clock_seconds();
}

static void test_clock_first_use_from_threads(void) {
    hem_mutex_init(&g_gate_lock);
    hem_cond_init(&g_gate);
    HemThread t[CLOCK_THREADS];
    int started = 0;
    for (int i = 0; i < CLOCK_THREADS; ++i) {
        g_first[i] = -1.0;
        if (hem_thread_start(&t[started], clock_first_use, &g_first[i]) == 0) {
            ++started;
        }
    }
    CHECK(started == CLOCK_THREADS);
    hem_mutex_lock(&g_gate_lock);
    g_gate_open = 1;
    hem_cond_broadcast(&g_gate);
    hem_mutex_unlock(&g_gate_lock);
    for (int i = 0; i < started; ++i) {
        hem_thread_join(t[i]);
    }
    for (int i = 0; i < started; ++i) {
        /* one time zero for all: every first reading is a small non-negative time */
        CHECK(g_first[i] >= 0.0 && g_first[i] < 5.0);
    }
    hem_cond_destroy(&g_gate);
    hem_mutex_destroy(&g_gate_lock);
}

static void test_clock_monotonic(void) {
    double a = hem_clock_seconds();
    double b = hem_clock_seconds();
    CHECK(b >= a);
    CHECK(a >= 0.0);
}

static void test_embedded_shader(void) {
    CHECK(hem_embed_selftest_wgsl_size > 0);
    CHECK(strlen(hem_embed_selftest_wgsl) == hem_embed_selftest_wgsl_size);
    CHECK(strstr(hem_embed_selftest_wgsl, "@compute") != NULL);
}

int main(void) {
    RUN_TEST(test_clock_first_use_from_threads);
    RUN_TEST(test_version);
    RUN_TEST(test_log_sink_and_level);
    RUN_TEST(test_clock_monotonic);
    RUN_TEST(test_embedded_shader);
    return TEST_EXIT();
}
