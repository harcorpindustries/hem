/*
 * Project capabilities in the document (src/doc/capability.c, src/scene/scene_design.c,
 * project.capability.set; DESIGN.md "One tool, not a bundle", rule A; PLAN.md 12g.1):
 *
 *   - the registry and the operator's choices agree, every operator names a known capability;
 *   - what a document uses: every example opens with the capabilities its contents use, so
 *     nothing it holds disappears (an electromagnetic scene has Electromagnetics, a heat scene
 *     Heat and not Electromagnetics, ...);
 *   - turning a capability off and on again gives the document back byte for byte, from a
 *     document that names no set and from one that does; core cannot be turned off; an unknown
 *     capability is refused;
 *   - the set survives the scene loader and writer, and a .hem project round trip;
 *   - undo restores the set (the document history of the app and MCP);
 *   - while a document names its set, an operator of a capability that is off is refused with
 *     the capability's name, and runs once it is on; a document that names none refuses nothing;
 *   - the loader refuses a malformed set and keeps ids it does not know.
 *
 * usage: test_capabilities EXAMPLES_DIR OUT_DIR
 */
#include "hem_test.h"

#include "doc/doc.h"
#include "hem/hem.h"
#include "project/project.h"
#include "schema/options.h"

#include <cJSON.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_examples = ".";
static const char *g_out = ".";

/* The example as HEM writes it after loading (so the keys are what the app holds). */
static cJSON *example(const char *rel) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", g_examples, rel);
    HemScene s;
    char err[512];
    if (hem_scene_load_json(path, &s, err, sizeof err) != 0) {
        fprintf(stderr, "  %s: %s\n", rel, err);
        return NULL;
    }
    char *text = hem_scene_to_json(&s);
    hem_scene_free(&s);
    cJSON *doc = text ? cJSON_Parse(text) : NULL;
    free(text);
    return doc;
}

static char *print(const cJSON *doc) {
    return cJSON_PrintUnformatted(doc);
}

/* Run project.capability.set on doc; 0 or -1. */
static int set_cap(cJSON *doc, const char *id, int on, char *err, size_t n) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "capability", id);
    cJSON_AddBoolToObject(p, "on", on);
    cJSON *res = cJSON_CreateObject();
    const int rc =
        hem_operator_run(hem_operator_find("project.capability.set"), doc, p, res, err, n);
    cJSON_Delete(res);
    cJSON_Delete(p);
    return rc;
}

static void test_registry(void) {
    CHECK(hem_capability_count() <= HEM_CAPABILITY_MAX);
    CHECK(hem_capability_index("core") == 0);
    CHECK(hem_capability_index("nonsense") == -1);
    /* the operator's choices are the registry's ids, in order */
    const HemOptionSet *set = hem_option_set_find("op.project.capability");
    const HemOption *o = set ? hem_option_find(set, "capability") : NULL;
    CHECK(o && o->choices);
    char want[1024] = "";
    for (int i = 0; i < hem_capability_count(); ++i) {
        strcat(want, i ? "|" : "");
        strcat(want, hem_capability_at(i)->id);
    }
    CHECK(o && o->choices && strcmp(o->choices, want) == 0);
    /* every operator names a known capability */
    for (int i = 0; i < hem_operator_count(); ++i) {
        CHECK(hem_capability_find(hem_operator_capability(hem_operator_at(i))) != NULL);
    }
    /* the operator itself is core: it can always turn a capability back on */
    CHECK(strcmp(hem_operator_capability(hem_operator_find("project.capability.set")), "core") ==
          0);
}

/* What each example uses. */
static void test_used(void) {
    static const struct {
        const char *file;
        const char *on;  /* space-separated: must be on */
        const char *off; /* must be off */
    } cases[] = {
        {"plane_wave_sphere.json", "core physics.em", "physics.heat physics.fluid world"},
        {"parallel_plate_ports.json", "physics.em", "physics.particles"},
        {"double_slit.json", "physics.em physics.particles", "physics.heat"},
        {"electron_beam_cavity.json", "physics.em physics.particles", "physics.fluid"},
        {"world/heat_board.json", "physics.heat world", "physics.em physics.fluid"},
        {"world/fluid_cavity.json", "physics.fluid", "physics.em physics.heat world"},
        {"world/fluid_heated_plate.json", "physics.heat physics.fluid world", "physics.em"},
        {"world/acoustics_room.json", "physics.acoustics", "physics.em"},
        {"world/struct_bracket.json", "physics.structures", "physics.em physics.acoustics"},
        {"world/rigid_playground.json", "physics.structures world", "physics.em"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        cJSON *doc = example(cases[i].file);
        CHECK(doc != NULL);
        if (!doc) {
            continue;
        }
        HemCapabilitySet used, got;
        hem_capabilities_used(doc, &used);
        hem_capabilities_get(doc, &got);
        CHECK(!got.chosen && memcmp(used.on, got.on, sizeof used.on) == 0);
        for (int pass = 0; pass < 2; ++pass) {
            char buf[256];
            snprintf(buf, sizeof buf, "%s", pass ? cases[i].off : cases[i].on);
            for (char *w = strtok(buf, " "); w; w = strtok(NULL, " ")) {
                const int on = hem_capabilities_on(&used, w);
                CHECK(on == !pass);
                if (on != !pass) {
                    fprintf(stderr, "  %s: %s should be %s\n", cases[i].file, w,
                            pass ? "off" : "on");
                }
            }
        }
        cJSON_Delete(doc);
    }
    /* a new, empty scene is an electromagnetic one, as before */
    HemScene s;
    hem_scene_init(&s);
    char *text = hem_scene_to_json(&s);
    hem_scene_free(&s);
    cJSON *doc = cJSON_Parse(text);
    free(text);
    HemCapabilitySet used;
    hem_capabilities_used(doc, &used);
    CHECK(hem_capabilities_on(&used, "physics.em") && !hem_capabilities_on(&used, "physics.heat"));
    cJSON_Delete(doc);
}

static void test_toggle(void) {
    char err[256];
    static const char *const files[] = {"plane_wave_sphere.json", "world/heat_board.json",
                                        "world/fluid_heated_plate.json"};
    for (size_t f = 0; f < sizeof files / sizeof files[0]; ++f) {
        cJSON *doc = example(files[f]);
        if (!doc) {
            CHECK(0);
            continue;
        }
        char *before = print(doc);
        /* off and on again, for every capability: the same bytes (no key appears) */
        for (int i = 1; i < hem_capability_count(); ++i) {
            const char *id = hem_capability_at(i)->id;
            HemCapabilitySet set;
            hem_capabilities_get(doc, &set);
            const int was = hem_capabilities_on(&set, id);
            CHECK(set_cap(doc, id, !was, err, sizeof err) == 0);
            hem_capabilities_get(doc, &set);
            CHECK(hem_capabilities_on(&set, id) == !was && set.chosen);
            CHECK(cJSON_GetObjectItemCaseSensitive(doc, "capabilities") != NULL);
            CHECK(set_cap(doc, id, was, err, sizeof err) == 0);
            char *after = print(doc);
            CHECK(strcmp(before, after) == 0);
            if (strcmp(before, after) != 0) {
                fprintf(stderr, "  %s: %s off and on changed the document\n", files[f], id);
            }
            free(after);
        }
        /* from a document that names its set: Generate on, then Heat off and on */
        CHECK(set_cap(doc, "generate", 1, err, sizeof err) == 0);
        char *named = print(doc);
        char *again = NULL;
        for (int i = 1; i < hem_capability_count(); ++i) { /* each off and on, or on and off */
            const char *id = hem_capability_at(i)->id;
            HemCapabilitySet cur;
            hem_capabilities_get(doc, &cur);
            const int was = hem_capabilities_on(&cur, id);
            CHECK(set_cap(doc, id, !was, err, sizeof err) == 0);
            CHECK(set_cap(doc, id, was, err, sizeof err) == 0);
            free(again);
            again = print(doc);
            CHECK(strcmp(named, again) == 0);
        }
        HemCapabilitySet set;
        hem_capabilities_get(doc, &set);
        CHECK(set.chosen && hem_capabilities_on(&set, "generate"));
        /* turning on what is on changes nothing */
        CHECK(set_cap(doc, "generate", 1, err, sizeof err) == 0);
        free(again);
        again = print(doc);
        CHECK(strcmp(named, again) == 0);
        free(again);
        free(named);
        /* core stays on; unknown ids and missing parameters are refused, nothing changes */
        CHECK(set_cap(doc, "core", 0, err, sizeof err) != 0 && strstr(err, "Core") != NULL);
        CHECK(set_cap(doc, "core", 1, err, sizeof err) == 0);
        CHECK(set_cap(doc, "physics.warp", 1, err, sizeof err) != 0);
        cJSON *res = cJSON_CreateObject();
        cJSON *p = cJSON_Parse("{\"capability\":\"generate\"}");
        CHECK(hem_operator_run(hem_operator_find("project.capability.set"), doc, p, res, err,
                               sizeof err) != 0);
        cJSON_Delete(p);
        cJSON_Delete(res);
        free(before);
        cJSON_Delete(doc);
    }
}

/* The set through the scene loader and writer, and a .hem project. */
static void test_round_trip(void) {
    char err[512];
    cJSON *doc = example("world/heat_board.json");
    if (!doc) {
        CHECK(0);
        return;
    }
    CHECK(set_cap(doc, "physics.em", 1, err, sizeof err) == 0);
    CHECK(set_cap(doc, "project", 1, err, sizeof err) == 0);
    CHECK(set_cap(doc, "physics.heat", 0, err, sizeof err) == 0);
    char *text = print(doc);
    HemScene s;
    CHECK(hem_scene_parse_json(text, &s, err, sizeof err) == 0);
    char *back = hem_scene_to_json(&s);
    cJSON *bd = back ? cJSON_Parse(back) : NULL;
    HemCapabilitySet a, b;
    hem_capabilities_get(doc, &a);
    hem_capabilities_get(bd, &b);
    CHECK(b.chosen && memcmp(a.on, b.on, sizeof a.on) == 0);
    CHECK(!hem_capabilities_on(&b, "physics.heat") && hem_capabilities_on(&b, "project"));
    /* the heat module is still there: off hides, never deletes */
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(bd, "physics")) ==
          cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(doc, "physics")));
    /* a .hem project */
    char path[1024];
    snprintf(path, sizeof path, "%s/capabilities.hem", g_out);
    HemProject p;
    hem_project_init(&p);
    p.scene = back;
    CHECK(hem_project_save(path, &p, err, sizeof err) == 0);
    p.scene = NULL;
    hem_project_free(&p);
    HemProject in;
    CHECK(hem_project_load(path, &in, NULL, NULL, 0, err, sizeof err) == 0);
    cJSON *pd = in.scene ? cJSON_Parse(in.scene) : NULL;
    HemCapabilitySet c;
    hem_capabilities_get(pd, &c);
    CHECK(c.chosen && memcmp(a.on, c.on, sizeof a.on) == 0);
    cJSON_Delete(pd);
    hem_project_free(&in);
    cJSON_Delete(bd);
    free(back);
    hem_scene_free(&s);
    free(text);
    /* a key the loader must refuse, and ids it keeps though it does not know them */
    static const char *const bad[] = {
        "{\"capabilities\":[]}",
        "{\"capabilities\":{\"on\":\"physics.heat\"}}",
        "{\"capabilities\":{\"on\":[\"Physics Heat\"]}}",
        "{\"capabilities\":{\"on\":[\"physics.heat\",\"physics.heat\"]}}",
        "{\"capabilities\":{\"on\":[3]}}",
        "{\"capabilities\":{\"off\":[]}}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        cJSON *d = cJSON_Duplicate(doc, 1);
        cJSON *k = cJSON_Parse(bad[i]);
        cJSON_DeleteItemFromObjectCaseSensitive(d, "capabilities");
        cJSON_AddItemToObject(d, "capabilities",
                              cJSON_DetachItemFromObjectCaseSensitive(k, "capabilities"));
        char *t = print(d);
        CHECK(hem_scene_parse_json(t, &s, err, sizeof err) != 0 &&
              strstr(err, "capabilities") != NULL);
        free(t);
        cJSON_Delete(k);
        cJSON_Delete(d);
    }
    cJSON *d = cJSON_Duplicate(doc, 1);
    cJSON_DeleteItemFromObjectCaseSensitive(d, "capabilities");
    cJSON_AddItemToObject(d, "capabilities",
                          cJSON_Parse("{\"on\":[\"physics.heat\",\"plugin.weather\"]}"));
    char *t = print(d);
    CHECK(hem_scene_parse_json(t, &s, err, sizeof err) == 0);
    char *w = hem_scene_to_json(&s);
    CHECK(w && strstr(w, "plugin.weather") != NULL);
    /* and an edit keeps it */
    cJSON *wd = cJSON_Parse(w);
    CHECK(set_cap(wd, "generate", 1, err, sizeof err) == 0);
    char *w2 = print(wd);
    CHECK(strstr(w2, "plugin.weather") != NULL);
    free(w2);
    cJSON_Delete(wd);
    free(w);
    hem_scene_free(&s);
    free(t);
    cJSON_Delete(d);
    cJSON_Delete(doc);
}

/* Undo restores the set, through the document history the app and MCP use. */
static void test_undo(void) {
    char err[256];
    cJSON *doc = example("plane_wave_sphere.json");
    if (!doc) {
        CHECK(0);
        return;
    }
    char *start = print(doc);
    HemDocHistory *h = hem_doc_history_new(16);
    cJSON *before = cJSON_Duplicate(doc, 1);
    CHECK(set_cap(doc, "physics.heat", 1, err, sizeof err) == 0);
    CHECK(hem_doc_history_record(h, "Change capabilities", before, doc) == 0);
    cJSON_Delete(before);
    const char *label = NULL;
    const cJSON *undo = hem_doc_history_undo_patch(h, &label);
    CHECK(undo != NULL && label && strcmp(label, "Change capabilities") == 0);
    if (undo) {
        doc = hem_json_merge(doc, undo);
        hem_doc_history_moved(h, 1);
    }
    char *back = print(doc);
    CHECK(strcmp(start, back) == 0);
    HemCapabilitySet set;
    hem_capabilities_get(doc, &set);
    CHECK(!set.chosen && !hem_capabilities_on(&set, "physics.heat"));
    free(back);
    free(start);
    hem_doc_history_free(h);
    cJSON_Delete(doc);
}

/* Operators of a capability that is off are refused while the document names its set. */
static void test_gate(void) {
    char err[512];
    cJSON *doc = example("plane_wave_sphere.json");
    if (!doc) {
        CHECK(0);
        return;
    }
    const HemOperator *heat = hem_operator_find("heat.setup");
    cJSON *p = cJSON_Parse("{\"entity\":\"sphere\",\"cell\":[0.002,0.002,0.002]}");
    const cJSON *first = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, "objects"), 0);
    const cJSON *nm = cJSON_GetObjectItemCaseSensitive(first, "name");
    if (cJSON_IsString(nm)) {
        cJSON_ReplaceItemInObjectCaseSensitive(p, "entity", cJSON_CreateString(nm->valuestring));
    }
    /* no set named: every operator runs, as before */
    cJSON *d = cJSON_Duplicate(doc, 1);
    HemCapabilitySet set;
    hem_capabilities_get(d, &set);
    HemOpContext ctx = hem_capabilities_context(&set);
    cJSON *res = cJSON_CreateObject();
    const int free_run = hem_operator_run_ctx(heat, d, p, res, &ctx, err, sizeof err);
    CHECK(free_run == 0 || strstr(err, "turned off") == NULL);
    cJSON_Delete(res);
    cJSON_Delete(d);
    /* a set named without Heat: refused with its name; with Heat on it runs as before */
    CHECK(set_cap(doc, "generate", 1, err, sizeof err) == 0);
    hem_capabilities_get(doc, &set);
    ctx = hem_capabilities_context(&set);
    res = cJSON_CreateObject();
    char *before = print(doc);
    CHECK(hem_operator_run_ctx(heat, doc, p, res, &ctx, err, sizeof err) != 0);
    CHECK(strstr(err, "Heat is turned off in this project") != NULL);
    char *after = print(doc);
    CHECK(strcmp(before, after) == 0);
    free(after);
    free(before);
    cJSON_Delete(res);
    /* the capability operator itself is never refused */
    res = cJSON_CreateObject();
    cJSON *on = cJSON_Parse("{\"capability\":\"physics.heat\",\"on\":true}");
    CHECK(hem_operator_run_ctx(hem_operator_find("project.capability.set"), doc, on, res, &ctx, err,
                               sizeof err) == 0);
    cJSON_Delete(on);
    cJSON_Delete(res);
    hem_capabilities_get(doc, &set);
    ctx = hem_capabilities_context(&set);
    res = cJSON_CreateObject();
    err[0] = '\0';
    const int rc = hem_operator_run_ctx(heat, doc, p, res, &ctx, err, sizeof err);
    CHECK(rc == free_run);
    CHECK(strstr(err, "turned off") == NULL);
    cJSON_Delete(res);
    cJSON_Delete(p);
    cJSON_Delete(doc);
}

/* 1 when text holds word, in any case. */
static int has_ci(const char *text, const char *word) {
    const size_t n = strlen(word);
    for (const char *t = text; *t; ++t) {
        size_t i = 0;
        while (i < n && t[i] && tolower((unsigned char)t[i]) == tolower((unsigned char)word[i])) {
            ++i;
        }
        if (i == n) {
            return 1;
        }
    }
    return 0;
}

/* Suggestions: a detector suggests, nothing turns on by itself, a dismissal holds until its
 * reason changes; templates set exactly their capabilities. */
static void test_suggest(void) {
    char err[256];
    cJSON *doc = example("plane_wave_sphere.json");
    if (!doc) {
        CHECK(0);
        return;
    }
    HemCapabilitySuggestion sg[8];
    CHECK(hem_capabilities_suggest(doc, sg, 8) == 0);
    cJSON *mats = cJSON_GetObjectItemCaseSensitive(doc, "materials");
    cJSON *m = NULL;
    cJSON *it;
    cJSON_ArrayForEach(it, mats) {
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
        if (!m && cJSON_IsString(nm)) {
            m = it;
        }
    }
    CHECK(m != NULL);
    if (!m) {
        cJSON_Delete(doc);
        return;
    }
    const char *mname = cJSON_GetObjectItemCaseSensitive(m, "name")->valuestring;
    cJSON_AddItemToObject(m, "thermal", cJSON_Parse("{\"conductivity\":400}"));
    HemCapabilitySet before, after;
    hem_capabilities_get(doc, &before);
    CHECK(hem_capabilities_suggest(doc, sg, 8) == 1);
    CHECK(strcmp(sg[0].capability, "physics.heat") == 0);
    CHECK(has_ci(sg[0].reason, mname) && strstr(sg[0].reason, "Heat") != NULL);
    fprintf(stderr, "  suggestion: %s (key %s)\n", sg[0].reason, sg[0].key);
    hem_capabilities_get(doc, &after);
    CHECK(memcmp(&before, &after, sizeof before) == 0); /* never turned on by itself */
    /* Not now: kept, and the suggestion is gone */
    char key[96];
    snprintf(key, sizeof key, "%s", sg[0].key);
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "key", key);
    cJSON *res = cJSON_CreateObject();
    CHECK(hem_operator_run(hem_operator_find("project.capability.dismiss"), doc, p, res, err,
                           sizeof err) == 0);
    cJSON_Delete(res);
    cJSON_Delete(p);
    CHECK(hem_capabilities_suggest(doc, sg, 8) == 0);
    /* survives the loader and the writer */
    char *text = cJSON_PrintUnformatted(doc);
    HemScene s;
    CHECK(hem_scene_parse_json(text, &s, err, sizeof err) == 0);
    char *back = hem_scene_to_json(&s);
    cJSON *bd = back ? cJSON_Parse(back) : NULL;
    CHECK(bd && hem_capabilities_suggest(bd, sg, 8) == 0);
    cJSON_Delete(bd);
    free(back);
    hem_scene_free(&s);
    free(text);
    /* a new reason (a second material with thermal properties): suggested again */
    cJSON *m2 =
        cJSON_Parse("{\"name\":\"heatsink\",\"eps_r\":1,\"thermal\":{\"conductivity\":200}}");
    /* (the operator replaced the document's items: look the list up again) */
    cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(doc, "materials"), m2);
    const int again = hem_capabilities_suggest(doc, sg, 8);
    CHECK(again == 1 && has_ci(sg[0].reason, "heatsink"));
    if (again > 0) {
        fprintf(stderr, "  again: %s (key %s)\n", sg[0].reason, sg[0].key);
    }
    /* with Heat on, nothing to suggest */
    CHECK(set_cap(doc, "physics.heat", 1, err, sizeof err) == 0);
    CHECK(hem_capabilities_suggest(doc, sg, 8) == 0);
    /* templates: exactly their capabilities; ids agree with the operator's choices */
    const HemOptionSet *ts = hem_option_set_find("op.project.template");
    const HemOption *o = ts ? hem_option_find(ts, "template") : NULL;
    char want[512] = "";
    for (int i = 0; i < hem_project_template_count(); ++i) {
        strcat(want, i ? "|" : "");
        strcat(want, hem_project_template_at(i)->id);
    }
    CHECK(o && o->choices && strcmp(o->choices, want) == 0);
    for (int i = 0; i < hem_project_template_count(); ++i) {
        const HemProjectTemplate *t = hem_project_template_at(i);
        CHECK(t->title[0] && t->description[0]);
        CHECK(hem_project_template_apply(doc, t->id, err, sizeof err) == 0);
        HemCapabilitySet got;
        hem_capabilities_get(doc, &got);
        for (int c = 1; c < hem_capability_count(); ++c) {
            const char *id = hem_capability_at(c)->id;
            const char *at = strstr(t->capabilities, id);
            int listed = 0;
            for (; at; at = strstr(at + 1, id)) {
                const size_t n = strlen(id);
                listed |= (at == t->capabilities || at[-1] == ' ') && (at[n] == ' ' || !at[n]);
            }
            CHECK(hem_capabilities_on(&got, id) == listed);
        }
    }
    CHECK(hem_project_template_apply(doc, "spaceship", err, sizeof err) != 0);
    cJSON_Delete(doc);
}

int main(int argc, char **argv) {
    if (argc > 1) {
        g_examples = argv[1];
    }
    if (argc > 2) {
        g_out = argv[2];
    }
    RUN_TEST(test_registry);
    RUN_TEST(test_used);
    RUN_TEST(test_toggle);
    RUN_TEST(test_round_trip);
    RUN_TEST(test_undo);
    RUN_TEST(test_gate);
    if (argc > 3 && strcmp(argv[3], "suggest") == 0) {
        RUN_TEST(test_suggest);
    }
    return TEST_EXIT();
}
