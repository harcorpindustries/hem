/* Undo / redo history: the app's (src/app/history.c) on the document history
 * (src/doc/history.c), its budget, labels and the .hem chunk (REQ-DOC-002). */
#include "hem/hem.h"
#include "hem_test.h"

#include "app/history.h"
#include "doc/doc.h"
#include "project/project.h"

#include <cJSON.h>
#include <stdlib.h>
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

/* The text of a scene, for exact comparisons (hem_scene_to_json round-trips exactly). */
static char *text_of(const HemScene *s) {
    return hem_scene_to_json(s);
}

/* The app's history held within its budget: every step afterwards, undo goes back exactly
 * to each state it still holds (REQ-DOC-002), and the oldest are the ones folded. */
static void test_app_budget(void) {
    HemScene s;
    if (!g_examples_dir || load(&s, "dipole_freespace.json") != 0) {
        CHECK(0);
        return;
    }
    enum { N = 300 };
    char *states[N + 1];
    HemHistory h;
    memset(&h, 0, sizeof h);
    h.budget = 64u << 10; /* 64 KiB */
    hem_history_reset(&h, &s);
    states[0] = text_of(&s);
    size_t most = 0;
    for (int i = 1; i <= N; ++i) {
        s.courant = 0.5 + 0.001 * i;
        CHECK(hem_history_track(&h, &s) == 1);
        states[i] = text_of(&s);
        const size_t b = hem_doc_history_bytes(h.steps);
        most = b > most ? b : most;
        CHECK(b <= h.budget);
    }
    CHECK(hem_doc_history_folded(h.steps) > 0);
    int n = 0;
    while (hem_history_undo(&h, &s) == 0) {
        ++n;
        char *now = text_of(&s);
        CHECK(now && strcmp(now, states[N - n]) == 0); /* exactly the state it was */
        free(now);
    }
    printf("  %d steps kept of %d within %zu bytes (most held %zu), %d folded\n", n, N, h.budget,
           most, hem_doc_history_folded(h.steps));
    CHECK(n > 10 && n < N);
    /* and forward again */
    int m = 0;
    while (hem_history_redo(&h, &s) == 0) {
        ++m;
    }
    CHECK(m == n);
    char *end = text_of(&s);
    CHECK(end && strcmp(end, states[N]) == 0);
    free(end);
    /* a smaller budget folds at once */
    hem_history_set_budget(&h, 16u << 10);
    CHECK(hem_doc_history_bytes(h.steps) <= 16u << 10);
    for (int i = 0; i <= N; ++i) {
        free(states[i]);
    }
    hem_history_free(&h);
    hem_scene_free(&s);
}

/* Labels: a direct edit is named from what changed; a noted step by its operator. */
static void test_app_labels(void) {
    HemScene s;
    if (!g_examples_dir || load(&s, "demo_tactical.json") != 0) {
        CHECK(0);
        return;
    }
    HemHistory h;
    memset(&h, 0, sizeof h);
    hem_history_reset(&h, &s);
    CHECK(hem_history_undo_label(&h) == NULL);
    s.courant = 0.33;
    CHECK(hem_history_track(&h, &s) == 1);
    const char *l = hem_history_undo_label(&h);
    printf("  a Courant edit: \"%s\"\n", l ? l : "");
    CHECK(l && l[0] >= 'A' && l[0] <= 'Z' && strstr(l, "courant"));
    cJSON *calls = cJSON_Parse("[{\"op\":\"item.add\",\"params\":{\"list\":\"outputs\"}}]");
    hem_history_note(&h, "Add output", calls, "mcp");
    cJSON_Delete(calls);
    s.courant = 0.34;
    CHECK(hem_history_track(&h, &s) == 1);
    CHECK(strcmp(hem_history_undo_label(&h), "Add output") == 0);
    cJSON *sum = hem_history_summary(&h);
    const cJSON *steps = cJSON_GetObjectItemCaseSensitive(sum, "steps");
    const cJSON *last = cJSON_GetArrayItem(steps, cJSON_GetArraySize(steps) - 1);
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(last, "site")), "mcp") == 0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(last, "ops")) == 1);
    CHECK(cJSON_GetObjectItem(last, "bytes")->valuedouble > 0);
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(sum, "undo_label")), "Add output") == 0);
    cJSON_Delete(sum);
    CHECK(hem_history_undo(&h, &s) == 0);
    CHECK(strcmp(hem_history_redo_label(&h), "Add output") == 0);
    hem_history_free(&h);
    hem_scene_free(&s);
}

static void check_label(const char *before, const char *after, const char *want) {
    cJSON *a = cJSON_Parse(before), *b = cJSON_Parse(after);
    char got[96];
    hem_doc_change_label(a, b, got, sizeof got);
    if (strcmp(got, want) != 0) {
        fprintf(stderr, "  label of %s -> %s: \"%s\", wanted \"%s\"\n", before, after, got, want);
    }
    CHECK(strcmp(got, want) == 0);
    cJSON_Delete(a);
    cJSON_Delete(b);
}

static void test_change_labels(void) {
    check_label("{\"objects\":[]}", "{\"objects\":[{\"name\":\"plate\"}]}", "Add object plate");
    check_label("{\"objects\":[{\"name\":\"a\"},{\"name\":\"b\"}]}",
                "{\"objects\":[{\"name\":\"b\"}]}", "Remove object a");
    check_label("{\"objects\":[{\"name\":\"a\",\"material\":\"cu\"}]}",
                "{\"objects\":[{\"name\":\"a\",\"material\":\"al\"}]}", "Set a material");
    check_label("{\"objects\":[{\"name\":\"a\"}]}", "{\"objects\":[{\"name\":\"lid\"}]}",
                "Rename a to lid");
    check_label("{\"world\":{\"end_time\":1}}", "{\"world\":{\"end_time\":2}}",
                "Set world end time");
    check_label("{\"courant\":0.5}", "{\"courant\":0.4}", "Set courant");
    check_label("{\"world\":{\"a\":1,\"b\":1}}", "{\"world\":{\"a\":2,\"b\":2}}", "Edit world");
    check_label("{\"a\":1,\"b\":1}", "{\"a\":2,\"b\":2}", "Edit scene");
    check_label("{}", "{\"world\":{}}", "Add world");
    check_label("{\"world\":{}}", "{}", "Remove world");
    check_label("{\"regions\":[{\"cell\":1},{\"cell\":1}]}",
                "{\"regions\":[{\"cell\":1},{\"cell\":2}]}", "Set region 2 cell");
}

/* A document history under a tight budget: never over it, and after folding the base plus the
 * steps kept still lead exactly to the document, and undo takes it back exactly. */
static void test_doc_budget(void) {
    const size_t budget = 6u << 10;
    HemDocHistory *h = hem_doc_history_new(budget);
    hem_doc_history_set_seed(h, 7);
    cJSON *doc = cJSON_Parse("{\"objects\":[],\"world\":{\"end_time\":1}}");
    cJSON *first = cJSON_Duplicate(doc, 1);
    unsigned x = 12345u;
    for (int i = 0; i < 400; ++i) {
        cJSON *before = cJSON_Duplicate(doc, 1);
        x = x * 1103515245u + 12345u;
        char name[32];
        snprintf(name, sizeof name, "o%d", i);
        cJSON *objs = cJSON_GetObjectItemCaseSensitive(doc, "objects");
        if ((x >> 16) % 3 == 0 && cJSON_GetArraySize(objs) > 0) {
            cJSON_DeleteItemFromArray(objs, 0);
        } else if ((x >> 16) % 3 == 1) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", name);
            cJSON_AddNumberToObject(o, "size", (double)(x % 1000));
            cJSON_AddItemToArray(objs, o);
        } else {
            cJSON_ReplaceItemInObject(cJSON_GetObjectItem(doc, "world"), "end_time",
                                      cJSON_CreateNumber(i));
        }
        CHECK(hem_doc_history_record(h, "step", before, doc) == 0);
        CHECK(hem_doc_history_bytes(h) <= budget);
        cJSON_Delete(before);
    }
    CHECK(hem_doc_history_folded(h) > 0);
    /* the base is the document before the oldest step kept: redo from it gives the document */
    const char *bt = hem_doc_history_base(h);
    CHECK(bt != NULL);
    cJSON *base = bt ? cJSON_Parse(bt) : NULL;
    cJSON *walk = cJSON_Duplicate(doc, 1);
    while (hem_doc_history_can_undo(h)) {
        walk = hem_json_merge(walk, hem_doc_history_undo_patch(h, NULL));
        hem_doc_history_moved(h, 1);
    }
    CHECK(base && cJSON_Compare(walk, base, 1));
    while (hem_doc_history_can_redo(h)) {
        walk = hem_json_merge(walk, hem_doc_history_redo_patch(h, NULL));
        hem_doc_history_moved(h, 0);
    }
    CHECK(cJSON_Compare(walk, doc, 1));
    printf("  %d steps kept within %zu bytes (%zu held), %d folded\n", hem_doc_history_count(h),
           budget, hem_doc_history_bytes(h), hem_doc_history_folded(h));
    cJSON_Delete(walk);
    cJSON_Delete(base);
    /* a step bigger than the whole budget cannot be kept, and the budget still holds */
    cJSON *big = cJSON_Duplicate(doc, 1);
    char *pad = (char *)malloc(budget * 2);
    memset(pad, 'x', budget * 2 - 1);
    pad[budget * 2 - 1] = 0;
    cJSON_AddStringToObject(big, "note", pad);
    free(pad);
    hem_doc_history_record(h, "big", doc, big);
    CHECK(hem_doc_history_bytes(h) <= budget);
    cJSON_Delete(big);
    cJSON_Delete(first);
    cJSON_Delete(doc);
    hem_doc_history_free(h);
}

/* A batch of operator calls is one step, undone exactly in one go; the tree's parent ids. */
static void test_batch_step(void) {
    HemDocHistory *h = hem_doc_history_new(0);
    CHECK(hem_doc_history_budget(h) == HEM_DOC_HISTORY_BUDGET);
    cJSON *v0 = cJSON_Parse("{\"objects\":[],\"world\":{\"end_time\":1}}");
    cJSON *v1 =
        cJSON_Parse("{\"objects\":[{\"name\":\"a\"},{\"name\":\"b\"}],\"world\":{\"end_time\":3}}");
    cJSON *v2 =
        cJSON_Parse("{\"objects\":[{\"name\":\"a\"},{\"name\":\"b\"}],\"world\":{\"end_time\":4}}");
    cJSON *calls = cJSON_Parse("[{\"op\":\"item.add\",\"params\":{}},{\"op\":\"item.add\","
                               "\"params\":{}},{\"op\":\"property.set\",\"params\":{}}]");
    const HemDocStepInfo info = {"Add object and 2 more", calls, "mcp"};
    CHECK(hem_doc_history_record_step(h, &info, v0, v1) == 0);
    CHECK(hem_doc_history_count(h) == 1);
    CHECK(hem_doc_history_record(h, "Set world end time", v1, v2) == 0);
    cJSON *js = hem_doc_history_json(h);
    const cJSON *s0 = cJSON_GetArrayItem(js, 0), *s1 = cJSON_GetArrayItem(js, 1);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(s0, "ops")) == 3);
    CHECK(cJSON_IsNull(cJSON_GetObjectItem(s0, "parent")));
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(s1, "parent")),
                 cJSON_GetStringValue(cJSON_GetObjectItem(s0, "id"))) == 0);
    cJSON_Delete(js);
    cJSON *cur = cJSON_Duplicate(v2, 1);
    cur = hem_json_merge(cur, hem_doc_history_undo_patch(h, NULL));
    hem_doc_history_moved(h, 1);
    cur = hem_json_merge(cur, hem_doc_history_undo_patch(h, NULL));
    hem_doc_history_moved(h, 1);
    CHECK(cJSON_Compare(cur, v0, 1)); /* the batch undone as one step */
    CHECK(!hem_doc_history_can_undo(h));
    cJSON_Delete(cur);
    cJSON_Delete(calls);
    cJSON_Delete(v0);
    cJSON_Delete(v1);
    cJSON_Delete(v2);
    hem_doc_history_free(h);
}

/* The .hem chunk: saved, read back through a project in memory, taken again; refused when the
 * scene was changed elsewhere; and a project without it opens as before. */
static void test_project_chunk(void) {
    HemScene s;
    if (!g_examples_dir || load(&s, "dipole_freespace.json") != 0) {
        CHECK(0);
        return;
    }
    HemHistory h;
    memset(&h, 0, sizeof h);
    hem_history_reset(&h, &s);
    const double first = s.courant;
    for (int i = 0; i < 5; ++i) {
        s.courant = 0.4 + 0.01 * i;
        hem_history_track(&h, &s);
    }
    CHECK(hem_history_undo(&h, &s) == 0); /* one step to redo */
    char err[512] = "", warn[512] = "";
    HemProject p;
    hem_project_init(&p);
    p.scene = hem_scene_to_json(&s);
    p.history = hem_history_save(&h, 0);
    HemFileWriter *w = hem_project_begin_memory(&p, err, sizeof err);
    void *data = NULL;
    size_t size = 0;
    CHECK(w && hem_file_writer_take(w, NULL, &data, &size, err, sizeof err) == 0);
    HemFile *f = hem_file_open_memory(data, size, err, sizeof err);
    HemProject q;
    hem_project_init(&q);
    CHECK(f && hem_project_read(f, &q, warn, sizeof warn, err, sizeof err) == 0);
    CHECK(q.history && cJSON_Compare(q.history, p.history, 1));
    HemScene t;
    CHECK(q.scene && hem_scene_parse_json(q.scene, &t, err, sizeof err) == 0);
    HemHistory g;
    memset(&g, 0, sizeof g);
    hem_history_reset(&g, &t);
    CHECK(hem_history_load(&g, q.history, &t, err, sizeof err) == 0);
    CHECK(hem_doc_history_count(g.steps) == hem_doc_history_count(h.steps));
    CHECK(hem_doc_history_position(g.steps) == hem_doc_history_position(h.steps));
    CHECK(strcmp(hem_history_undo_label(&g), hem_history_undo_label(&h)) == 0);
    CHECK(hem_history_redo(&g, &t) == 0);
    CHECK_NEAR(t.courant, 0.44, 0);
    while (hem_history_undo(&g, &t) == 0) {
    }
    CHECK_NEAR(t.courant, first, 0); /* the example's own value, before the first step */
    /* the scene changed elsewhere: the history is refused, the open scene kept as is */
    HemScene u;
    CHECK(hem_scene_parse_json(q.scene, &u, err, sizeof err) == 0);
    u.courant = 0.2;
    HemHistory k;
    memset(&k, 0, sizeof k);
    hem_history_reset(&k, &u);
    CHECK(hem_history_load(&k, q.history, &u, err, sizeof err) == -1);
    printf("  refused: %s\n", err);
    CHECK(!hem_history_can_undo(&k));
    hem_history_free(&k);
    hem_scene_free(&u);
    hem_history_free(&g);
    hem_scene_free(&t);
    hem_project_free(&q);
    hem_file_close(f);
    free(data);
    data = NULL;
    /* a partial save keeps the newest steps that fit */
    cJSON *part = hem_history_save(&h, 600);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(part, "steps")) < hem_doc_history_count(h.steps));
    HemHistory pp;
    memset(&pp, 0, sizeof pp);
    hem_history_reset(&pp, &s);
    CHECK(hem_history_load(&pp, part, &s, err, sizeof err) == 0);
    hem_history_free(&pp);
    cJSON_Delete(part);
    /* without the chunk: no history, nothing else changes */
    cJSON_Delete(p.history);
    p.history = NULL;
    w = hem_project_begin_memory(&p, err, sizeof err);
    CHECK(w && hem_file_writer_take(w, NULL, &data, &size, err, sizeof err) == 0);
    f = hem_file_open_memory(data, size, err, sizeof err);
    hem_project_init(&q);
    warn[0] = 0;
    CHECK(f && hem_project_read(f, &q, warn, sizeof warn, err, sizeof err) == 0);
    CHECK(!q.history && !warn[0] && q.scene && strcmp(q.scene, p.scene) == 0);
    CHECK(hem_file_find(f, HEM_PROJECT_HISTORY) < 0);
    hem_project_free(&q);
    hem_file_close(f);
    free(data);
    data = NULL;
    /* a history chunk that is not one is left out with a warning */
    p.history = cJSON_Parse("{\"version\":9}");
    w = hem_project_begin_memory(&p, err, sizeof err);
    CHECK(w && hem_file_writer_take(w, NULL, &data, &size, err, sizeof err) == 0);
    f = hem_file_open_memory(data, size, err, sizeof err);
    CHECK(f && hem_project_read(f, &q, warn, sizeof warn, err, sizeof err) == 0);
    CHECK(!q.history && strstr(warn, "history.json ignored"));
    hem_project_free(&q);
    hem_file_close(f);
    free(data);
    data = NULL;
    hem_project_free(&p);
    hem_history_free(&h);
    hem_scene_free(&s);
}

/* Memory per step: the old history kept the whole scene per step (up to 100); the new one
 * keeps the change. Printed for the pull request and docs/architecture.md. */
static void test_memory_per_step(void) {
    static const char *const files[] = {"dipole_freespace.json", "demo_tactical.json",
                                        "stl_corner_reflector.json"};
    for (size_t k = 0; k < sizeof files / sizeof files[0]; ++k) {
        HemScene s;
        if (!g_examples_dir || load(&s, files[k]) != 0) {
            CHECK(0);
            return;
        }
        HemHistory h;
        memset(&h, 0, sizeof h);
        hem_history_reset(&h, &s);
        enum { N = 100 };
        size_t old_bytes = 0;
        for (int i = 1; i <= N; ++i) {
            s.courant = 0.5 - 0.001 * i; /* one value, as a drag ends in one step */
            char *t = text_of(&s);
            old_bytes += t ? strlen(t) + 1 : 0; /* the old history held this state whole */
            free(t);
            hem_history_track(&h, &s);
        }
        const size_t new_bytes = hem_doc_history_bytes(h.steps);
        const char *bt = hem_doc_history_base(h.steps);
        const size_t base = bt ? strlen(bt) + 1 : 0;
        printf("  %-26s %d steps: full states %8zu B (%6.0f B/step); patches %7zu B "
               "(%4.0f B/step, base %zu B)\n",
               files[k], N, old_bytes, (double)old_bytes / N, new_bytes - base,
               (double)(new_bytes - base) / N, base);
        CHECK(new_bytes < old_bytes);
        hem_history_free(&h);
        hem_scene_free(&s);
    }
}

int main(int argc, char **argv) {
    g_examples_dir = argc > 1 ? argv[1] : NULL;
    RUN_TEST(test_undo_redo);
    RUN_TEST(test_app_budget);
    RUN_TEST(test_app_labels);
    RUN_TEST(test_change_labels);
    RUN_TEST(test_doc_budget);
    RUN_TEST(test_batch_step);
    RUN_TEST(test_project_chunk);
    RUN_TEST(test_memory_per_step);
    return TEST_EXIT();
}
