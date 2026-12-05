#include "hem/hem.h"
#include "hem_test.h"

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
    RUN_TEST(test_version);
    RUN_TEST(test_log_sink_and_level);
    RUN_TEST(test_clock_monotonic);
    RUN_TEST(test_embedded_shader);
    return TEST_EXIT();
}
