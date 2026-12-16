/*
 * Crash recovery (src/app/recovery.c): a project left beside the lock of a process that is not
 * running is offered, one beside the lock of a running process (another HEM, or this one) is
 * not, a stale lock is removed, and a project without a lock is offered.
 *
 * usage: test_recovery OUT_DIR
 */
#include "hem_test.h"

#include "app/recovery.h"
#include "platform/paths.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (f) {
        fputs(text, f);
        CHECK(fclose(f) == 0);
    }
}

static int exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f) {
        (void)fclose(f);
    }
    return f != NULL;
}

int main(int argc, char **argv) {
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", argc > 1 ? argv[1] : ".");
    const long own = hem_process_id();
    CHECK(own > 0 && hem_process_alive(own));
    /* a pid no process has (the largest a lock may name) */
    const long gone = 2147483646L;
    CHECK(!hem_process_alive(gone));
    char p[1100], l[1100];
    /* this session: begin writes its lock; its project is not offered */
    char mine[1024], mine_lock[1024];
    CHECK(hem_recovery_begin(dir, own, mine, sizeof mine, mine_lock, sizeof mine_lock) == 0);
    write_file(mine, "x");
    /* a crashed session: its project is offered */
    snprintf(p, sizeof p, "%s/session-%ld.hem", dir, gone);
    snprintf(l, sizeof l, "%s/session-%ld.lock", dir, gone);
    write_file(p, "x");
    write_file(l, "pid=2147483646\n");
    /* a stale lock without a project is removed */
    char stale[1100];
    snprintf(stale, sizeof stale, "%s/session-2147483645.lock", dir);
    write_file(stale, "pid=2147483645\n");
    /* a project without a lock is offered */
    char orphan[1100];
    snprintf(orphan, sizeof orphan, "%s/orphan.hem", dir);
    write_file(orphan, "x");
    HemRecovery found[8];
    const int n = hem_recovery_scan(dir, own, found, 8);
    int crashed = 0, lone = 0, own_seen = 0;
    for (int i = 0; i < n; ++i) {
        crashed += strcmp(found[i].path, p) == 0 && found[i].pid == gone;
        lone += strcmp(found[i].path, orphan) == 0 && found[i].lock[0] == '\0';
        own_seen += strcmp(found[i].path, mine) == 0;
    }
    CHECK(crashed == 1 && lone == 1 && own_seen == 0);
    CHECK(!exists(stale));
    printf("  %d recovery project(s) offered; this session's kept\n", n);
    for (int i = 0; i < n; ++i) {
        hem_recovery_remove(found[i].path, found[i].lock);
    }
    CHECK(!exists(p) && !exists(l) && !exists(orphan));
    CHECK(hem_recovery_scan(dir, own, found, 8) == 0);
    hem_recovery_remove(mine, mine_lock);
    CHECK(!exists(mine) && !exists(mine_lock));
    return TEST_EXIT();
}
