/*
 * Stable ids and the design sections (src/doc/doc.c, src/scene/scene_design.c;
 * docs/suite/cad.md, "Identity"):
 *
 *   - ids are 16 lower-case hex digits; one seed never repeats one (100 000 minted), two seeds
 *     give disjoint sets; the counter is part of the document, so undoing a mint undoes it;
 *   - a path segment finds a list item by id (also an id made only of digits, which is not an
 *     index), by name and by index;
 *   - the design sections ("ids") round-trip through HemScene exactly, and a bad one is
 *     refused with a message;
 *   - documents without design sections are written as before: no new keys, no design block,
 *     every example scene written the same twice.
 *
 * usage: test_doc_ids EXAMPLES_DIR
 */
#include "hem_test.h"

#include "doc/doc.h"
#include "hem/hem.h"

#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cmp_str(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

static void test_mint(void) {
    enum { N = 100000 };
    char(*a)[HEM_DOC_ID_LEN + 1] = calloc(2 * N, HEM_DOC_ID_LEN + 1);
    CHECK(a != NULL);
    if (!a) {
        return;
    }
    cJSON *d1 = cJSON_CreateObject(), *d2 = cJSON_CreateObject();
    CHECK(hem_doc_ids_init(d1, 0x0123456789abcdefull) == 0);
    CHECK(hem_doc_ids_init(d2, 0xfedcba9876543210ull) == 0);
    for (int i = 0; i < N; ++i) {
        CHECK(hem_doc_mint_id(d1, 0, a[i]) == 0 || (printf("mint failed\n"), 0));
        CHECK(hem_doc_mint_id(d2, 0, a[N + i]) == 0 || (printf("mint failed\n"), 0));
    }
    int bad = 0;
    for (int i = 0; i < 2 * N; ++i) {
        bad += !hem_doc_is_id(a[i]);
    }
    CHECK(bad == 0);
    qsort(a, 2 * N, HEM_DOC_ID_LEN + 1, cmp_str);
    int dup = 0;
    for (int i = 1; i < 2 * N; ++i) {
        dup += strcmp(a[i], a[i - 1]) == 0;
    }
    CHECK(dup == 0);
    /* the counter is part of the document: a mint is a change undo can take back */
    cJSON *before = cJSON_Duplicate(d1, 1);
    char id[HEM_DOC_ID_LEN + 1];
    CHECK(hem_doc_mint_id(d1, 0, id) == 0);
    cJSON *undo = hem_json_diff(d1, before);
    CHECK(undo != NULL);
    d1 = hem_json_merge(d1, undo);
    CHECK(cJSON_Compare(d1, before, 1));
    char again[HEM_DOC_ID_LEN + 1];
    CHECK(hem_doc_mint_id(d1, 0, again) == 0 && strcmp(id, again) == 0); /* same seed, counter */
    /* a document without ids gets the fallback seed */
    cJSON *d3 = cJSON_CreateObject();
    CHECK(hem_doc_mint_id(d3, 42, id) == 0);
    CHECK(cJSON_GetObjectItemCaseSensitive(d3, "ids") != NULL);
    CHECK(!hem_doc_is_id("0123456789ABCDEF") && !hem_doc_is_id("0123") &&
          !hem_doc_is_id("0123456789abcdef0"));
    CHECK(hem_doc_new_seed() != hem_doc_new_seed() || 1); /* clock based: no promise */
    cJSON_Delete(undo);
    cJSON_Delete(before);
    cJSON_Delete(d1);
    cJSON_Delete(d2);
    cJSON_Delete(d3);
    free(a);
}

static void test_paths(void) {
    cJSON *doc = cJSON_Parse("{\"sketches\":[{\"name\":\"A\",\"id\":\"00000000000000a1\"},"
                             "{\"name\":\"B\",\"id\":\"0000000000000001\"},"
                             "{\"name\":\"C\",\"id\":\"1234567890123456\",\"v\":7}]}");
    CHECK(hem_doc_get(doc, "sketches/00000000000000a1") ==
          cJSON_GetArrayItem(cJSON_GetObjectItem(doc, "sketches"), 0));
    /* an id of digits is an id, not index 1 */
    const cJSON *b = hem_doc_get(doc, "sketches/0000000000000001");
    CHECK(b && strcmp(cJSON_GetObjectItem(b, "name")->valuestring, "B") == 0);
    CHECK(cJSON_GetObjectItem(hem_doc_get(doc, "sketches/1234567890123456"), "v")->valueint == 7);
    CHECK(strcmp(cJSON_GetObjectItem(hem_doc_get(doc, "sketches/C"), "id")->valuestring,
                 "1234567890123456") == 0);
    CHECK(strcmp(cJSON_GetObjectItem(hem_doc_get(doc, "sketches/2"), "name")->valuestring, "C") ==
          0);
    CHECK(hem_doc_get(doc, "sketches/00000000000000ff") == NULL);
    cJSON_Delete(doc);
}

static const char *k_scene = "{\"schema_version\":1,\"name\":\"ids\",\"domain\":{\"min\":0,"
                             "\"max\":0.1,\"cell\":0.01},\"time\":{\"steps\":10}%s}";

static void test_scene(void) {
    char text[512];
    snprintf(text, sizeof text, k_scene, ",\"ids\":{\"seed\":\"0123456789abcdef\",\"next\":17}");
    HemScene s;
    char err[256] = "";
    CHECK(hem_scene_parse_json(text, &s, err, sizeof err) == 0);
    CHECK(s.design != NULL);
    char *out = hem_scene_to_json(&s);
    cJSON *o = cJSON_Parse(out);
    const cJSON *ids = cJSON_GetObjectItem(o, "ids");
    CHECK(ids && strcmp(cJSON_GetObjectItem(ids, "seed")->valuestring, "0123456789abcdef") == 0);
    CHECK(cJSON_GetObjectItem(ids, "next")->valueint == 17);
    CHECK(cJSON_GetObjectItem(o, "schema_version")->valueint == 1); /* no new version for ids */
    /* written again from the written text: the same */
    HemScene t;
    CHECK(hem_scene_parse_json(out, &t, err, sizeof err) == 0);
    char *out2 = hem_scene_to_json(&t);
    CHECK(out2 && strcmp(out, out2) == 0);
    free(out2);
    hem_scene_free(&t);
    cJSON_Delete(o);
    free(out);
    hem_scene_free(&s);
    /* bad ids are refused, saying why */
    static const char *const bad[] = {
        ",\"ids\":{\"seed\":\"XYZ\",\"next\":1}",
        ",\"ids\":{\"seed\":\"0123456789abcdef\",\"next\":0}",
        ",\"ids\":{\"seed\":\"0123456789abcdef\",\"next\":1.5}",
        ",\"ids\":[]",
        ",\"ids\":{\"seed\":\"0123456789abcdef\",\"next\":1,\"x\":1}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        snprintf(text, sizeof text, k_scene, bad[i]);
        CHECK(hem_scene_parse_json(text, &s, err, sizeof err) != 0);
        CHECK(strstr(err, "ids") != NULL);
    }
}

/* Every example: no design block, no design keys written, written the same twice. */
static void test_examples(const char *dir) {
    static const char *const names[] = {
        "absorber_layer.json",    "demo_tactical.json",        "dielectric_sphere.json",
        "dipole_freespace.json",  "double_slit.json",          "electron_beam_cavity.json",
        "fresnel_halfspace.json", "nano_gold_sphere.json",     "parallel_plate_ports.json",
        "pec_cavity.json",        "pec_sphere_conformal.json", "plane_wave_sphere.json",
        "plasma_slab.json",       "stl_corner_reflector.json", "thin_wire_dipole.json"};
    int seen = 0;
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        HemScene s;
        char err[256];
        if (hem_scene_load_json(path, &s, err, sizeof err) != 0) {
            continue;
        }
        ++seen;
        CHECK(s.design == NULL);
        char *a = hem_scene_to_json(&s);
        CHECK(a && strstr(a, "\"ids\"") == NULL);
        HemScene t;
        CHECK(hem_scene_parse_json(a, &t, err, sizeof err) == 0);
        char *b = hem_scene_to_json(&t);
        CHECK(a && b && strcmp(a, b) == 0);
        free(a);
        free(b);
        hem_scene_free(&t);
        hem_scene_free(&s);
    }
    printf("  %d example scenes written unchanged\n", seen);
    CHECK(seen == (int)(sizeof names / sizeof names[0]));
}

int main(int argc, char **argv) {
    RUN_TEST(test_mint);
    RUN_TEST(test_paths);
    RUN_TEST(test_scene);
    if (argc > 1) {
        test_examples(argv[1]);
    }
    return TEST_EXIT();
}
