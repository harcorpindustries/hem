/* Files the system asks HEM to open (src/platform/open_docs.h): the command line a file
 * manager starts the app with, and the queue that the app's frame loop empties through
 * File > Open. Equivalence partitioning (one path, options, several paths) and boundary values
 * (the longest path taken, a full queue). */
#include "hem_test.h"
#include "platform/open_docs.h"

#include <string.h>

static int g_woken;

static void wake(void) {
    ++g_woken;
}

/* `hem <path>` as a file manager starts it: the path; anything else is not such a launch */
static void test_lone_path(void) {
    char *one[] = {"hem", "/home/a/plate.hem"};
    CHECK(hem_open_docs_lone_path(2, one) == one[1]);
    char *win[] = {"hem.exe", "C:\\Users\\a\\My projects\\plate.hem"};
    CHECK(hem_open_docs_lone_path(2, win) == win[1]);
    char *psn[] = {"hem", "-psn_0_12345", "/Users/a/plate.hem"};
    CHECK(hem_open_docs_lone_path(3, psn) == psn[2]);
    char *none[] = {"hem"};
    CHECK(hem_open_docs_lone_path(1, none) == NULL);
    char *opt[] = {"hem", "/a/plate.hem", "--smoke-test", "20"};
    CHECK(hem_open_docs_lone_path(4, opt) == NULL);
    char *opt_first[] = {"hem", "--verbose", "/a/plate.hem"};
    CHECK(hem_open_docs_lone_path(3, opt_first) == NULL);
    char *two[] = {"hem", "/a/one.hem", "/a/two.hem"};
    CHECK(hem_open_docs_lone_path(3, two) == NULL);
    char *empty[] = {"hem", ""};
    CHECK(hem_open_docs_lone_path(2, empty) == NULL);
    char *dash[] = {"hem", "-"};
    CHECK(hem_open_docs_lone_path(2, dash) == NULL);
}

/* one path in, the same path out, once; the wake function runs on each push */
static void test_queue_one(void) {
    hem_open_docs_clear();
    g_woken = 0;
    hem_open_docs_set_wake(wake);
    char out[HEM_OPEN_DOCS_PATH_MAX];
    int skipped = -1;
    CHECK(hem_open_docs_take(out, sizeof out, &skipped) == 0);
    CHECK(skipped == 0);
    CHECK(hem_open_docs_push("/Users/a/Cavity tests/cavity \xc3\xa9.hem") == 0);
    CHECK(g_woken == 1);
    CHECK(hem_open_docs_pending() == 1);
    CHECK(hem_open_docs_take(out, sizeof out, &skipped) == 1);
    CHECK(strcmp(out, "/Users/a/Cavity tests/cavity \xc3\xa9.hem") == 0);
    CHECK(skipped == 0);
    CHECK(hem_open_docs_pending() == 0);
    CHECK(hem_open_docs_take(out, sizeof out, NULL) == 0);
    hem_open_docs_set_wake(NULL);
    CHECK(hem_open_docs_push("/a.hem") == 0);
    CHECK(g_woken == 1);
    hem_open_docs_clear();
}

/* several at once: the last one is opened, the earlier ones are counted */
static void test_queue_latest(void) {
    hem_open_docs_clear();
    CHECK(hem_open_docs_push("/a/one.hem") == 0);
    CHECK(hem_open_docs_push("/a/two.json") == 0);
    CHECK(hem_open_docs_push("/a/three.hem") == 0);
    char out[HEM_OPEN_DOCS_PATH_MAX];
    int skipped = 0;
    CHECK(hem_open_docs_take(out, sizeof out, &skipped) == 1);
    CHECK(strcmp(out, "/a/three.hem") == 0);
    CHECK(skipped == 2);
    CHECK(hem_open_docs_pending() == 0);
}

/* refused: nothing, an empty path, a path too long to hold whole (never cut short) and more
 * than the queue holds; a buffer too small leaves the path queued */
static void test_queue_limits(void) {
    hem_open_docs_clear();
    CHECK(hem_open_docs_push(NULL) != 0);
    CHECK(hem_open_docs_push("") != 0);
    char p[HEM_OPEN_DOCS_PATH_MAX + 1];
    memset(p, 'a', sizeof p);
    p[0] = '/';
    p[HEM_OPEN_DOCS_PATH_MAX] = '\0'; /* 512 bytes and its NUL: one too long */
    CHECK(hem_open_docs_push(p) != 0);
    p[HEM_OPEN_DOCS_PATH_MAX - 1] = '\0'; /* 511 bytes: the longest taken */
    CHECK(hem_open_docs_push(p) == 0);
    char small[16];
    CHECK(hem_open_docs_take(small, sizeof small, NULL) == 0);
    CHECK(hem_open_docs_pending() == 1);
    char out[HEM_OPEN_DOCS_PATH_MAX];
    CHECK(hem_open_docs_take(out, sizeof out, NULL) == 1);
    CHECK(strlen(out) == HEM_OPEN_DOCS_PATH_MAX - 1);
    for (int i = 0; i < HEM_OPEN_DOCS_QUEUE; ++i) {
        CHECK(hem_open_docs_push("/a/x.hem") == 0);
    }
    CHECK(hem_open_docs_push("/a/one-too-many.hem") != 0);
    CHECK(hem_open_docs_pending() == HEM_OPEN_DOCS_QUEUE);
    int skipped = 0;
    CHECK(hem_open_docs_take(out, sizeof out, &skipped) == 1);
    CHECK(skipped == HEM_OPEN_DOCS_QUEUE - 1);
    CHECK(hem_open_docs_push("/a/after.hem") == 0); /* room again once taken */
    hem_open_docs_clear();
}

int main(void) {
    RUN_TEST(test_lone_path);
    RUN_TEST(test_queue_one);
    RUN_TEST(test_queue_latest);
    RUN_TEST(test_queue_limits);
    return TEST_EXIT();
}
