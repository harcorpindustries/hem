/* The app's log buffer: lines in order, the ring dropping the oldest, Clear, and writers on
 * several threads while the reader takes snapshots and clears (run under ThreadSanitizer in
 * CI). */
#include "hem_test.h"

#include "app/logbuf.h"
#include "platform/thread.h"

#include <stdio.h>
#include <string.h>

#define WRITERS 4
#define LINES   3000

static HemLogBuf g_buf;
static HemLogView g_view;

static void test_order_and_ring(void) {
    HemLogBuf b;
    CHECK(hem_logbuf_init(&b) == 0);
    char text[32];
    for (int i = 0; i < 3; ++i) {
        snprintf(text, sizeof text, "l%d", i);
        hem_logbuf_append(&b, HEM_LOG_INFO, (double)i, text);
    }
    hem_logbuf_snapshot(&b, &g_view);
    CHECK(g_view.count == 3 && g_view.serial == 3);
    CHECK(strcmp(g_view.lines[0].text, "l0") == 0 && strcmp(g_view.lines[2].text, "l2") == 0);
    for (int i = 3; i < 300; ++i) {
        snprintf(text, sizeof text, "l%d", i);
        hem_logbuf_append(&b, HEM_LOG_WARN, (double)i, text);
    }
    hem_logbuf_snapshot(&b, &g_view);
    CHECK(g_view.count == HEM_LOGBUF_LINES);
    CHECK(strcmp(g_view.lines[0].text, "l44") == 0); /* 300 - 256: the oldest were dropped */
    CHECK(strcmp(g_view.lines[HEM_LOGBUF_LINES - 1].text, "l299") == 0);
    CHECK(g_view.lines[HEM_LOGBUF_LINES - 1].level == HEM_LOG_WARN);
    hem_logbuf_clear(&b);
    hem_logbuf_snapshot(&b, &g_view);
    CHECK(g_view.count == 0 && g_view.serial == 301);
    hem_logbuf_append(&b, HEM_LOG_INFO, 0.0, "after");
    hem_logbuf_snapshot(&b, &g_view);
    CHECK(g_view.count == 1 && strcmp(g_view.lines[0].text, "after") == 0);
    hem_logbuf_free(&b);
}

static void writer(void *arg) {
    const int id = (int)(size_t)arg;
    char text[64];
    for (int i = 0; i < LINES; ++i) {
        snprintf(text, sizeof text, "writer %d line %d", id, i);
        hem_logbuf_append(&g_buf, HEM_LOG_INFO, (double)i, text);
    }
}

static void test_threads(void) {
    CHECK(hem_logbuf_init(&g_buf) == 0);
    HemThread t[WRITERS];
    int started = 0;
    for (int i = 0; i < WRITERS; ++i) {
        started += hem_thread_start(&t[i], writer, (void *)(size_t)i) == 0;
    }
    CHECK(started == WRITERS);
    int clears = 0, bad = 0;
    for (int k = 0; k < 400; ++k) { /* the UI: look at the lines, sometimes Clear */
        hem_logbuf_snapshot(&g_buf, &g_view);
        bad += g_view.count > HEM_LOGBUF_LINES;
        for (unsigned i = 0; i < g_view.count; ++i) {
            bad += strncmp(g_view.lines[i].text, "writer ", 7) != 0;
        }
        if (k % 8 == 0) {
            hem_logbuf_clear(&g_buf);
            ++clears;
        }
    }
    for (int i = 0; i < started; ++i) {
        hem_thread_join(t[i]);
    }
    CHECK(bad == 0);
    hem_logbuf_snapshot(&g_buf, &g_view);
    /* every append and every clear counted once: nothing lost or torn */
    CHECK(g_view.serial == (unsigned)(started * LINES + clears));
    CHECK(g_view.count <= HEM_LOGBUF_LINES);
    hem_logbuf_free(&g_buf);
}

int main(void) {
    RUN_TEST(test_order_and_ring);
    RUN_TEST(test_threads);
    return TEST_EXIT();
}
