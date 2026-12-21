/*
 * Documents, operators and undo (src/doc): merge patches and diffs round-trip on random
 * documents, property paths, every built-in operator (and that a failing one leaves the
 * document unchanged), properties checked against their options, and the history (undo, redo,
 * a new step dropping the redo steps, a full history forgetting the oldest).
 */
#include "hem_test.h"

#include "doc/doc.h"
#include "numerics/philox.h"
#include "schema/options.h"

#include <cJSON.h>
#include <stdlib.h>
#include <string.h>

static int same(const cJSON *a, const cJSON *b) {
    return cJSON_Compare(a, b, 1);
}

/* A random nested object (keys a..e, values numbers, strings, arrays or objects). */
static cJSON *random_obj(uint32_t seed, int depth) {
    uint32_t w[16];
    hem_philox_fill(seed, (uint32_t)depth, 3u, 16, w);
    cJSON *o = cJSON_CreateObject();
    static const char *const keys[] = {"a", "b", "c", "d", "e"};
    for (int k = 0; k < 5; ++k) {
        switch (w[k] % 5) {
        case 0:
            break; /* absent */
        case 1:
            cJSON_AddNumberToObject(o, keys[k], (double)(w[k + 5] % 7));
            break;
        case 2:
            cJSON_AddStringToObject(o, keys[k], w[k + 5] % 2 ? "x" : "y");
            break;
        case 3: {
            const double v[2] = {(double)(w[k + 5] % 3), 1.0};
            cJSON_AddItemToObject(o, keys[k], cJSON_CreateDoubleArray(v, 2));
            break;
        }
        default:
            if (depth < 3) {
                cJSON_AddItemToObject(o, keys[k], random_obj(w[k + 10], depth + 1));
            }
            break;
        }
    }
    return o;
}

static void test_diff_merge(void) {
    int ok = 1;
    for (uint32_t t = 0; t < 500; ++t) {
        cJSON *a = random_obj(t * 2, 0), *b = random_obj(t * 2 + 1, 0);
        cJSON *d = hem_json_diff(a, b);
        cJSON *r = d ? hem_json_merge(cJSON_Duplicate(a, 1), d) : cJSON_Duplicate(a, 1);
        ok &= same(r, b);
        cJSON *back = hem_json_diff(b, a);
        cJSON *r2 = back ? hem_json_merge(cJSON_Duplicate(b, 1), back) : cJSON_Duplicate(b, 1);
        ok &= same(r2, a);
        ok &= (d == NULL) == same(a, b);
        cJSON_Delete(a);
        cJSON_Delete(b);
        cJSON_Delete(d);
        cJSON_Delete(r);
        cJSON_Delete(back);
        cJSON_Delete(r2);
    }
    CHECK(ok);
}

static const char *k_doc = "{\"schema_version\":2,\"materials\":[{\"name\":\"cu\",\"eps_r\":1,"
                           "\"thermal\":{\"conductivity\":401}}],"
                           "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":1,\"cell\":0.5}],"
                           "\"world\":{\"end_time\":1}}";

static void test_paths(void) {
    cJSON *doc = cJSON_Parse(k_doc);
    const cJSON *k = hem_doc_get(doc, "materials/cu/thermal/conductivity");
    CHECK(cJSON_IsNumber(k) && k->valuedouble == 401.0);
    CHECK(hem_doc_get(doc, "materials/0/eps_r") != NULL);
    CHECK(hem_doc_get(doc, "/world/end_time/") != NULL);
    CHECK(hem_doc_get(doc, "materials/zinc") == NULL);
    char err[256];
    cJSON *v = cJSON_CreateNumber(2.5);
    CHECK(hem_doc_set(doc, "world/window", v, err, sizeof err) == 0);
    CHECK(hem_doc_set(doc, "environment/ambient/pressure", v, err, sizeof err) == 0);
    CHECK(hem_doc_get(doc, "environment/ambient/pressure")->valuedouble == 2.5);
    CHECK(hem_doc_set(doc, "materials/zinc/eps_r", v, err, sizeof err) != 0);
    CHECK(hem_doc_set(doc, "regions/r/cell", v, err, sizeof err) == 0);
    CHECK(hem_doc_unset(doc, "world/window", err, sizeof err) == 0);
    CHECK(hem_doc_unset(doc, "world/window", err, sizeof err) != 0);
    cJSON_Delete(v);
    /* options of paths */
    const HemOptionSet *set = NULL;
    const HemOption *o = hem_doc_option(doc, "materials/cu/thermal/conductivity", &set);
    CHECK(o && set && strcmp(set->id, "material.thermal") == 0);
    CHECK(hem_doc_option(doc, "world/end_time", &set) && strcmp(set->id, "world") == 0);
    CHECK(hem_doc_option(doc, "environment/gravity/mu", &set) &&
          strcmp(set->id, "environment.gravity") == 0);
    CHECK(hem_doc_option(doc, "regions/r/frame", &set) && strcmp(set->id, "region") == 0);
    CHECK(hem_doc_option(doc, "materials/cu/eps_r", &set) == NULL);
    cJSON_Delete(doc);
}

static int run(cJSON *doc, const char *op, const char *params, char *err) {
    cJSON *p = cJSON_Parse(params);
    cJSON *res = cJSON_CreateObject();
    const int rc = hem_operator_run(hem_operator_find(op), doc, p, res, err, 512);
    cJSON_Delete(p);
    cJSON_Delete(res);
    return rc;
}

static void test_operators(void) {
    CHECK(hem_operator_count() >= 8);
    for (int i = 0; i < hem_operator_count(); ++i) {
        const HemOperator *op = hem_operator_at(i);
        CHECK(hem_operator_find(op->name) == op && hem_option_set_find(op->params) != NULL);
    }
    cJSON *doc = cJSON_Parse(k_doc);
    char err[512];
    CHECK(run(doc, "item.add",
              "{\"list\":\"regions\",\"item\":{\"name\":\"s\",\"min\":0,"
              "\"max\":2,\"cell\":1}}",
              err) == 0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(doc, "regions")) == 2);
    CHECK(run(doc, "item.update", "{\"list\":\"regions\",\"name\":\"s\",\"patch\":{\"max\":3}}",
              err) == 0);
    CHECK(hem_doc_get(doc, "regions/s/max")->valuedouble == 3.0);
    CHECK(run(doc, "item.duplicate", "{\"list\":\"regions\",\"name\":\"s\"}", err) == 0);
    CHECK(hem_doc_get(doc, "regions/s2") != NULL);
    CHECK(run(doc, "item.remove", "{\"list\":\"regions\",\"index\":1}", err) == 0);
    CHECK(hem_doc_get(doc, "regions/s") == NULL && hem_doc_get(doc, "regions/s2") != NULL);
    CHECK(run(doc, "scene.patch", "{\"patch\":{\"world\":{\"window\":0.5}}}", err) == 0);
    CHECK(hem_doc_get(doc, "world/window")->valuedouble == 0.5);
    CHECK(run(doc, "property.set", "{\"path\":\"world/end_time\",\"value\":9}", err) == 0);
    CHECK(run(doc, "material.physics",
              "{\"material\":\"cu\",\"set\":{\"thermal\":{\"heat_capacity\":385}}}", err) == 0);
    CHECK(hem_doc_get(doc, "materials/cu/thermal/heat_capacity") != NULL);
    /* failures leave the document exactly as it was */
    cJSON *snap = cJSON_Duplicate(doc, 1);
    CHECK(run(doc, "property.set", "{\"path\":\"world/end_time\",\"value\":-1}", err) != 0);
    CHECK(strstr(err, "end_time") != NULL);
    CHECK(run(doc, "property.set", "{\"path\":\"materials/cu/thermal/emissivity\",\"value\":3}",
              err) != 0);
    CHECK(run(doc, "item.update", "{\"list\":\"regions\",\"name\":\"nope\",\"patch\":{}}", err) !=
          0);
    CHECK(run(doc, "item.add", "{\"list\":\"bananas\",\"item\":{}}", err) != 0);
    CHECK(run(doc, "material.physics", "{\"material\":\"cu\",\"set\":{\"thermal\":{\"k\":1}}}",
              err) != 0);
    CHECK(run(doc, "scene.patch", "{}", err) != 0); /* patch is required */
    CHECK(same(doc, snap));
    cJSON_Delete(snap);
    cJSON_Delete(doc);
}

static void test_history(void) {
    HemDocHistory *h = hem_doc_history_new(0);
    cJSON *v0 = cJSON_Parse("{\"x\":0}"), *v1 = cJSON_Parse("{\"x\":1}"),
          *v2 = cJSON_Parse("{\"x\":2,\"y\":true}");
    CHECK(!hem_doc_history_can_undo(h));
    CHECK(hem_doc_history_record(h, "same", v0, v0) == 0 && !hem_doc_history_can_undo(h));
    hem_doc_history_record(h, "one", v0, v1);
    hem_doc_history_record(h, "two", v1, v2);
    const char *label = NULL;
    const cJSON *u = hem_doc_history_undo_patch(h, &label);
    CHECK(u && strcmp(label, "two") == 0);
    cJSON *cur = hem_json_merge(cJSON_Duplicate(v2, 1), u);
    CHECK(same(cur, v1));
    hem_doc_history_moved(h, 1);
    CHECK(hem_doc_history_can_redo(h));
    cJSON *again = hem_json_merge(cJSON_Duplicate(cur, 1), hem_doc_history_redo_patch(h, NULL));
    CHECK(same(again, v2));
    /* a new step after an undo drops the redo */
    hem_doc_history_record(h, "three", v1, v0);
    CHECK(!hem_doc_history_can_redo(h) && hem_doc_history_position(h) == 2);
    hem_doc_history_record(h, "four", v0, v1);
    hem_doc_history_record(h, "five", v1, v2);
    cJSON *js = hem_doc_history_json(h);
    CHECK(cJSON_GetArraySize(js) == 4);
    CHECK(strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(js, 1), "label")->valuestring, "three") ==
          0);
    cJSON_Delete(js);
    /* a history over its budget folds its oldest steps (unit.history checks it in depth) */
    const size_t held = hem_doc_history_bytes(h);
    hem_doc_history_set_budget(h, held - 1);
    CHECK(hem_doc_history_bytes(h) < held && hem_doc_history_folded(h) >= 1);
    js = hem_doc_history_json(h);
    CHECK(cJSON_GetArraySize(js) <= 3);
    CHECK(strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(js, cJSON_GetArraySize(js) - 1), "label")
                     ->valuestring,
                 "five") == 0);
    cJSON_Delete(js);
    cJSON_Delete(cur);
    cJSON_Delete(again);
    cJSON_Delete(v0);
    cJSON_Delete(v1);
    cJSON_Delete(v2);
    hem_doc_history_free(h);
}

int main(void) {
    RUN_TEST(test_diff_merge);
    RUN_TEST(test_paths);
    RUN_TEST(test_operators);
    RUN_TEST(test_history);
    return TEST_EXIT();
}
