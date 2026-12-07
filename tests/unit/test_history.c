/* Undo / redo history (src/app/history.c). */
#include "hem/hem.h"
#include "hem_test.h"

#include "app/history.h"

#include <string.h>

static const char *g_examples_dir;

static int load(HemScene *s, const char *file) {
    char path[1024], err[256];
    snprintf(path, sizeof path, "%s/%s", g_examples_dir, file);
    if (hem_scene_load_json(path, s, err, sizeof err) != 0) {
        fprintf(stderr, "%s: %s\n", file, err);
        return -1;
    }
    return 0;
}

static void test_undo_redo(void) {
    HemScene s;
    if (!g_examples_dir || load(&s, "demo_tactical.json") != 0) {
        CHECK(0);
        return;
    }
    HemHistory h;
    memset(&h, 0, sizeof h);
    hem_history_reset(&h, &s);
    CHECK(!hem_history_unsaved(&h));
    CHECK(!hem_history_can_undo(&h));
    CHECK(hem_history_track(&h, &s) == 0); /* nothing changed */

    const double cell0 = s.cell[0];
    s.cell[0] = 2.0 * cell0;
    CHECK(hem_history_track(&h, &s) == 1);
    CHECK(hem_history_unsaved(&h));
    s.shapes[0].radius *= 1.5;
    const double r1 = s.shapes[0].radius;
    /* not tracked yet: undo records it first, then steps back over it */
    CHECK(hem_history_undo(&h, &s) == 0);
    CHECK_NEAR(s.shapes[0].radius, r1 / 1.5, 1e-12);
    CHECK_NEAR(s.cell[0], 2.0 * cell0, 1e-15);
    CHECK(hem_history_undo(&h, &s) == 0);
    CHECK_NEAR(s.cell[0], cell0, 1e-15);
    CHECK(!hem_history_unsaved(&h));
    CHECK(hem_history_undo(&h, &s) == -1); /* nothing older */
    CHECK(hem_history_can_redo(&h));
    CHECK(hem_history_redo(&h, &s) == 0);
    CHECK(hem_history_redo(&h, &s) == 0);
    CHECK_NEAR(s.shapes[0].radius, r1, 1e-12);
    CHECK(hem_history_redo(&h, &s) == -1);

    /* an edit after an undo drops the redo list */
    CHECK(hem_history_undo(&h, &s) == 0);
    s.courant = 0.5;
    CHECK(hem_history_redo(&h, &s) == -1);
    CHECK(!hem_history_can_redo(&h));
    CHECK_NEAR(s.courant, 0.5, 0);

    /* saved and applied markers */
    hem_history_mark_saved(&h);
    CHECK(!hem_history_unsaved(&h));
    hem_history_mark_applied(&h);
    const double c1 = s.cell[1];
    s.cell[1] *= 3.0;
    CHECK(hem_history_revert(&h, &s) == 0);
    CHECK_NEAR(s.courant, 0.5, 0);
    CHECK_NEAR(s.cell[1], c1, 1e-15);
    CHECK(hem_history_revert(&h, &s) == -1); /* already there */
    CHECK(hem_history_undo(&h, &s) == 0);    /* the revert is undoable */
    hem_history_free(&h);
    hem_scene_free(&s);
}

static void test_limit(void) {
    HemScene s;
    if (!g_examples_dir || load(&s, "dipole_freespace.json") != 0) {
        CHECK(0);
        return;
    }
    HemHistory h;
    memset(&h, 0, sizeof h);
    hem_history_reset(&h, &s);
    for (int i = 0; i < HEM_HISTORY_MAX + 20; ++i) {
        s.courant = 0.5 + 0.001 * i;
        hem_history_track(&h, &s);
    }
    CHECK(h.n_undo == HEM_HISTORY_MAX);
    int n = 0;
    while (hem_history_undo(&h, &s) == 0) {
        ++n;
    }
    CHECK(n == HEM_HISTORY_MAX);
    CHECK_NEAR(s.courant, 0.5 + 0.001 * 19, 1e-12); /* the oldest kept step */
    hem_history_free(&h);
    hem_scene_free(&s);
}

int main(int argc, char **argv) {
    g_examples_dir = argc > 1 ? argv[1] : NULL;
    RUN_TEST(test_undo_redo);
    RUN_TEST(test_limit);
    return TEST_EXIT();
}
