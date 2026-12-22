/*
 * Custom features (src/doc/feature.c, PLAN.md C0.6): a feature type's parameters validate like
 * a built-in option set, its calls regenerate when an input changes (in dependency order, a
 * cycle refused), undo restores, the scene keeps the sections, the app's inspector edits the
 * calls, and MCP op_call runs it and op_list lists it.
 *
 * usage: test_custom_feature OUT_DIR
 */
#include "hem_test.h"

#include "app/inspect.h"
#include "doc/doc.h"
#include "doc/feature.h"
#include "hem/hem.h"
#include "mcp/mcp.h"
#include "platform/thread.h"
#include "schema/options.h"

#include <cJSON.h>
#include <stdlib.h>
#include <string.h>

/* A feature type "lift": a probe's height is factor times the scene's step count (a read of
 * the document), with a few parameter kinds to validate. */
static const char k_types[] =
    "[{\"name\":\"lift\",\"title\":\"Lift probe\",\"description\":\"Puts a probe at factor "
    "times the step count.\",\"options\":["
    "{\"key\":\"probe\",\"type\":\"name\",\"required\":true,\"description\":\"The probe.\"},"
    "{\"key\":\"factor\",\"type\":\"number\",\"unit\":\"m\",\"min\":0,\"max\":0.001,"
    "\"default\":0.0001,\"description\":\"Metres per step.\"},"
    "{\"key\":\"count\",\"type\":\"integer\",\"min\":1,\"max\":10,\"default\":1},"
    "{\"key\":\"mode\",\"type\":\"enum\",\"choices\":[\"up\",\"down\"],\"default\":\"up\"},"
    "{\"key\":\"offset\",\"type\":\"vec3\",\"unit\":\"m\",\"default\":0}],"
    "\"body\":{\"nodes\":["
    "{\"id\":\"f\",\"kind\":\"parameter\",\"parameter\":\"factor\"},"
    "{\"id\":\"steps\",\"kind\":\"read\",\"path\":\"time/steps\"},"
    "{\"id\":\"z\",\"kind\":\"multiply\",\"inputs\":[\"f\",\"steps\"]}],"
    "\"outputs\":[{\"node\":\"z\",\"path\":\"probes/{probe}/position/2\"}]}},"
    /* "follow": a second probe's x is the first probe's height (reads what lift writes) */
    "{\"name\":\"follow\",\"options\":[{\"key\":\"from\",\"type\":\"name\",\"required\":true},"
    "{\"key\":\"to\",\"type\":\"name\",\"required\":true}],"
    "\"body\":{\"nodes\":[{\"id\":\"p\",\"kind\":\"read\",\"path\":\"probes/{from}/position\","
    "\"type\":\"vector\"},{\"id\":\"s\",\"kind\":\"separate\",\"inputs\":[\"p\"]}],"
    "\"outputs\":[{\"node\":\"s\",\"socket\":2,\"path\":\"probes/{to}/position/0\"}]}}]";

static const char k_scene[] =
    "{\"schema_version\":1,\"name\":\"Plate\",\"domain\":{\"min\":[0,0,0],\"max\":[0.02,0.02,"
    "0.02],\"cell\":0.002},\"time\":{\"steps\":40},\"boundaries\":\"cpml\","
    "\"sources\":[{\"name\":\"s\",\"type\":\"current\",\"position\":[0.01,0.01,0.01],"
    "\"component\":\"Ez\",\"waveform\":{\"type\":\"ricker\",\"f0\":3e9,\"amplitude\":1}}],"
    "\"probes\":[{\"name\":\"p\",\"position\":[0.012,0.01,0.01],\"component\":\"Ez\"},"
    "{\"name\":\"q\",\"position\":[0.006,0.01,0.01],\"component\":\"Ez\"}]}";

static cJSON *scene_doc(void) {
    cJSON *doc = cJSON_Parse(k_scene);
    cJSON_AddItemToObject(doc, "feature_types", cJSON_Parse(k_types));
    return doc;
}

static double num_at(const cJSON *doc, const char *path) {
    const cJSON *v = hem_doc_get(doc, path);
    return cJSON_IsNumber(v) ? v->valuedouble : -1.0;
}

static int run(cJSON *doc, const char *op, const char *params, char *err, size_t n) {
    HemOperator buf;
    cJSON *p = cJSON_Parse(params);
    cJSON *res = cJSON_CreateObject();
    const int rc = hem_operator_run(hem_operator_find_doc(doc, op, &buf), doc, p, res, err, n);
    cJSON_Delete(p);
    cJSON_Delete(res);
    return rc;
}

/* Parameters validate like a built-in set: the same checks and the same messages. */
static void test_validate(void) {
    cJSON *doc = scene_doc();
    char err[512] = "";
    const cJSON *t = hem_feature_type_find(doc, "lift");
    CHECK(t && hem_feature_type_check(t, err, sizeof err) == 0);
    HemOptionSet *set = hem_feature_type_options(t, err, sizeof err);
    CHECK(set && set->count == 5 && strcmp(set->id, "feature.lift") == 0);
    if (!set) {
        cJSON_Delete(doc);
        return;
    }
    /* the same option written as a built-in table, and the same checks give the same answers */
    const HemOption builtin = {.key = "factor",
                               .type = HEM_OPT_NUMBER,
                               .unit = "m",
                               .min = 0,
                               .max = 0.001,
                               .def = 0.0001,
                               .offset = HEM_NO_OFFSET};
    static const char *const values[] = {"0.0005", "-1", "0.01", "\"x\"", "true"};
    for (size_t i = 0; i < sizeof values / sizeof values[0]; ++i) {
        cJSON *v = cJSON_Parse(values[i]);
        char e1[256] = "", e2[256] = "";
        const int a =
            hem_option_check_value(hem_option_find(set, "factor"), v, "factor", e1, sizeof e1);
        const int b = hem_option_check_value(&builtin, v, "factor", e2, sizeof e2);
        CHECK(a == b && strcmp(e1, e2) == 0);
        cJSON_Delete(v);
    }
    static const struct {
        const char *params;
        int ok;
    } calls[] = {{"{\"probe\":\"p\"}", 1},
                 {"{\"probe\":\"p\",\"factor\":0.0002,\"count\":3,\"mode\":\"down\","
                  "\"offset\":[0,0,0.001]}",
                  1},
                 {"{}", 0},                                  /* probe is required */
                 {"{\"probe\":\"p\",\"factor\":5}", 0},      /* above max */
                 {"{\"probe\":\"p\",\"count\":2.5}", 0},     /* not whole */
                 {"{\"probe\":\"p\",\"mode\":\"left\"}", 0}, /* not a choice */
                 {"{\"probe\":\"p\",\"colour\":1}", 0},      /* unknown key: strict */
                 {"{\"probe\":\"a b\"}", 0}};                /* not a name */
    for (size_t i = 0; i < sizeof calls / sizeof calls[0]; ++i) {
        cJSON *p = cJSON_Parse(calls[i].params);
        const int rc = hem_option_check(set, p, "lift", err, sizeof err);
        if ((rc == 0) != calls[i].ok) {
            fprintf(stderr, "  %s: %s\n", calls[i].params, err);
        }
        CHECK((rc == 0) == calls[i].ok);
        cJSON_Delete(p);
    }
    /* the JSON options_schema writes for it reads back as the same set */
    cJSON *js = hem_option_set_json(set);
    HemOptionSet *again = hem_option_set_from_json(cJSON_GetObjectItem(js, "options"), "again",
                                                   NULL, err, sizeof err);
    CHECK(again && again->count == set->count);
    for (int i = 0; again && i < set->count; ++i) {
        const HemOption *a = &set->options[i], *b = &again->options[i];
        CHECK(strcmp(a->key, b->key) == 0 && a->type == b->type && a->min == b->min &&
              a->max == b->max && a->def == b->def && a->required == b->required);
    }
    hem_option_set_free(again);
    cJSON_Delete(js);
    hem_option_set_free(set);
    /* broken types are refused, each with its reason */
    static const char *const bad[] = {
        "{\"name\":\"item.add\",\"body\":{\"nodes\":[],\"outputs\":[]}}", /* a built-in name */
        "{\"name\":\"x\",\"options\":[{\"key\":\"a\",\"type\":\"colour\"}],\"body\":{\"nodes\":[],"
        "\"outputs\":[]}}",
        "{\"name\":\"x\",\"options\":[{\"key\":\"a\",\"type\":\"number\",\"min\":2,\"max\":1}],"
        "\"body\":{\"nodes\":[],\"outputs\":[]}}",
        "{\"name\":\"x\",\"body\":{\"nodes\":[{\"id\":\"a\",\"kind\":\"cube\"}],\"outputs\":[]}}",
        "{\"name\":\"x\",\"body\":{\"nodes\":[{\"id\":\"a\",\"kind\":\"number\"},{\"id\":\"b\","
        "\"kind\":\"separate\",\"inputs\":[\"a\"]}],\"outputs\":[]}}", /* number into vector */
        "{\"name\":\"x\",\"body\":{\"nodes\":[{\"id\":\"a\",\"kind\":\"add\",\"inputs\":[\"a\","
        "\"a\"]}],\"outputs\":[]}}", /* a loop */
        "{\"name\":\"x\",\"body\":{\"nodes\":[{\"id\":\"a\",\"kind\":\"number\"}],\"outputs\":"
        "[{\"node\":\"a\",\"path\":\"probes/{nobody}/position/0\"}]}}",
        "{\"name\":\"x\",\"script\":\"...\",\"body\":{\"nodes\":[],\"outputs\":[]}}"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        cJSON *b = cJSON_Parse(bad[i]);
        err[0] = 0;
        CHECK(hem_feature_type_check(b, err, sizeof err) != 0 && err[0]);
        printf("  refused: %s\n", err);
        cJSON_Delete(b);
    }
    cJSON_Delete(doc);
}

/* A call regenerates when its input changes, in dependency order; undo restores. */
static void test_regenerate(void) {
    cJSON *doc = scene_doc();
    char err[512] = "";
    HemDocHistory *h = hem_doc_history_new(0);
    cJSON *before = cJSON_Duplicate(doc, 1);
    /* follow first (it reads p, which lift writes): the order is by dependency, not by list */
    CHECK(run(doc, "follow", "{\"from\":\"p\",\"to\":\"q\"}", err, sizeof err) == 0);
    CHECK(run(doc, "lift", "{\"probe\":\"p\",\"factor\":0.0002}", err, sizeof err) == 0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(doc, "features")) == 2);
    CHECK_NEAR(num_at(doc, "probes/p/position/2"), 0.0002 * 40, 1e-15);
    CHECK_NEAR(num_at(doc, "probes/q/position/0"), 0.0002 * 40, 1e-15);
    hem_doc_history_record(h, "features", before, doc);
    /* the input changes: both follow it, as one step */
    cJSON *mid = cJSON_Duplicate(doc, 1);
    CHECK(run(doc, "property.set", "{\"path\":\"time/steps\",\"value\":50}", err, sizeof err) == 0);
    CHECK_NEAR(num_at(doc, "probes/p/position/2"), 0.0002 * 50, 1e-15);
    CHECK_NEAR(num_at(doc, "probes/q/position/0"), 0.0002 * 50, 1e-15);
    hem_doc_history_record(h, "steps", mid, doc);
    /* a parameter edited in place regenerates too */
    CHECK(run(doc, "property.set", "{\"path\":\"features/1/params/factor\",\"value\":0.0001}", err,
              sizeof err) == 0);
    CHECK_NEAR(num_at(doc, "probes/p/position/2"), 0.0001 * 50, 1e-15);
    /* ... and one its type refuses is refused, the document unchanged */
    cJSON *snap = cJSON_Duplicate(doc, 1);
    CHECK(run(doc, "property.set", "{\"path\":\"features/1/params/factor\",\"value\":3}", err,
              sizeof err) != 0);
    printf("  refused: %s\n", err);
    CHECK(cJSON_Compare(doc, snap, 1));
    cJSON_Delete(snap);
    /* undo restores exactly */
    cJSON *u = cJSON_Duplicate(doc, 1);
    u = hem_json_merge(u, hem_doc_history_undo_patch(h, NULL)); /* "steps" undone */
    hem_doc_history_moved(h, 1);
    u = hem_json_merge(u, hem_doc_history_undo_patch(h, NULL)); /* the features undone */
    hem_doc_history_moved(h, 1);
    cJSON_DeleteItemFromObjectCaseSensitive(u, "features"); /* the in-place edit was not recorded */
    CHECK(num_at(u, "probes/p/position/2") == 0.01 && num_at(u, "probes/q/position/0") == 0.006);
    cJSON_Delete(u);
    /* a cycle is refused, naming it */
    snap = cJSON_Duplicate(doc, 1);
    CHECK(run(doc, "follow", "{\"from\":\"q\",\"to\":\"p\"}", err, sizeof err) != 0);
    printf("  refused: %s\n", err);
    CHECK(strstr(err, "cycle") != NULL || strstr(err, "reads what it writes") != NULL);
    CHECK(cJSON_Compare(doc, snap, 1));
    cJSON_Delete(snap);
    /* a call of a type that does not exist is refused */
    CHECK(run(doc, "nosuch", "{}", err, sizeof err) != 0);
    cJSON_Delete(mid);
    cJSON_Delete(before);
    hem_doc_history_free(h);
    cJSON_Delete(doc);
}

/* The scene keeps the sections; the app's inspector adds and edits calls. */
static void test_scene_and_app(void) {
    cJSON *doc = scene_doc();
    char *text = cJSON_PrintUnformatted(doc);
    HemScene s;
    char err[512] = "";
    CHECK(hem_scene_parse_json(text, &s, err, sizeof err) == 0);
    free(text);
    cJSON *back = hem_inspect_doc(&s);
    CHECK(cJSON_Compare(cJSON_GetObjectItem(back, "feature_types"),
                        cJSON_GetObjectItem(doc, "feature_types"), 1));
    cJSON_Delete(back);
    /* the app's Features page: a call of the first type, its parameters edited */
    const int at = hem_inspect_add(&s, HEM_PAGE_FEATURES, NULL, err, sizeof err);
    /* lift needs its probe: the default call is refused until it is given one */
    CHECK(at < 0);
    printf("  app add refused: %s\n", err);
    cJSON *item = cJSON_Parse("{\"type\":\"lift\",\"params\":{\"probe\":\"p\"}}");
    const int at2 = hem_inspect_add(&s, HEM_PAGE_FEATURES, item, err, sizeof err);
    cJSON_Delete(item);
    CHECK(at2 == 0);
    cJSON *d2 = hem_inspect_doc(&s);
    CHECK_NEAR(num_at(d2, "probes/p/position/2"), 0.0001 * 40, 1e-12);
    HemOptionSet *ps =
        hem_inspect_feature_params(d2, cJSON_GetArrayItem(cJSON_GetObjectItem(d2, "features"), 0));
    CHECK(ps && hem_option_find(ps, "factor") &&
          hem_inspect_reaches(hem_option_set_find("feature")));
    hem_option_set_free(ps);
    cJSON_Delete(d2);
    cJSON *v = cJSON_CreateNumber(0.0003);
    CHECK(hem_inspect_set(&s, "features/0/params/factor", v, err, sizeof err) == 0);
    cJSON_Delete(v);
    d2 = hem_inspect_doc(&s);
    CHECK_NEAR(num_at(d2, "probes/p/position/2"), 0.0003 * 40, 1e-12);
    cJSON_Delete(d2);
    hem_scene_free(&s);
    /* a scene with a broken type does not load */
    cJSON *bad = scene_doc();
    cJSON_ReplaceItemInObject(bad, "feature_types",
                              cJSON_Parse("[{\"name\":\"x\",\"body\":{\"nodes\":[{\"id\":\"a\","
                                          "\"kind\":\"cube\"}],\"outputs\":[]}}]"));
    text = cJSON_PrintUnformatted(bad);
    CHECK(hem_scene_parse_json(text, &s, err, sizeof err) != 0);
    printf("  scene refused: %s\n", err);
    free(text);
    cJSON_Delete(bad);
    cJSON_Delete(doc);
}

/* ------------------------------------------------------------------ MCP */

typedef struct Cap {
    McpChannel ch;
    HemMutex lock;
    HemCond cond;
    cJSON *msgs;
} Cap;

static void cap_send(McpChannel *ch, const char *json) {
    Cap *c = (Cap *)ch;
    cJSON *m = cJSON_Parse(json);
    hem_mutex_lock(&c->lock);
    if (m) {
        cJSON_AddItemToArray(c->msgs, m);
    }
    hem_cond_broadcast(&c->cond);
    hem_mutex_unlock(&c->lock);
}

static int g_id = 1;

/* tools/call: the structured content (caller deletes the response in *resp) */
static const cJSON *call(McpServer *srv, Cap *c, const char *tool, cJSON *args, int ok,
                         cJSON **resp) {
    const int id = ++g_id;
    cJSON *msg = cJSON_CreateObject();
    cJSON_AddStringToObject(msg, "jsonrpc", "2.0");
    cJSON_AddNumberToObject(msg, "id", id);
    cJSON_AddStringToObject(msg, "method", "tools/call");
    cJSON *p = cJSON_AddObjectToObject(msg, "params");
    cJSON_AddStringToObject(p, "name", tool);
    cJSON_AddItemToObject(p, "arguments", args);
    char *text = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    mcp_server_handle(srv, text, &c->ch);
    free(text);
    const double end = hem_clock_seconds() + 120.0;
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    while (!found && hem_clock_seconds() < end) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id) {
                found = cJSON_DetachItemViaPointer(c->msgs, m);
                break;
            }
        }
        if (!found) {
            hem_cond_wait(&c->cond, &c->lock, 200);
        }
    }
    hem_mutex_unlock(&c->lock);
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(found, "result");
    const int failed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
    if (failed == ok) {
        char *s = cJSON_PrintUnformatted(found);
        fprintf(stderr, "%s %s: %.800s\n", tool, ok ? "failed" : "did not fail", s ? s : "");
        free(s);
    }
    CHECK(found && failed != ok);
    *resp = found;
    return cJSON_GetObjectItemCaseSensitive(res, "structuredContent");
}

static void test_mcp(McpServer *srv, Cap *c) {
    cJSON *r = NULL;
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "plate");
    cJSON_AddItemToObject(a, "json", scene_doc());
    call(srv, c, "scene_open", a, 1, &r);
    cJSON_Delete(r);
    /* op_list lists it with its parameters' schema */
    a = cJSON_Parse("{\"scene\":\"plate\"}");
    const cJSON *d = call(srv, c, "op_list", a, 1, &r);
    const cJSON *lift = NULL, *o;
    cJSON_ArrayForEach(o, cJSON_GetObjectItem(d, "operators")) {
        if (strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(o, "name")), "lift") == 0) {
            lift = o;
        }
    }
    CHECK(lift && cJSON_IsTrue(cJSON_GetObjectItem(lift, "custom")) &&
          strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(lift, "label")), "Lift probe") == 0);
    const cJSON *props = cJSON_GetObjectItem(cJSON_GetObjectItem(lift, "params"), "properties");
    CHECK(cJSON_GetObjectItem(props, "factor") && cJSON_GetObjectItem(props, "probe"));
    cJSON_Delete(r);
    /* options_schema describes its set */
    a = cJSON_Parse("{\"scene\":\"plate\",\"set\":\"feature.lift\"}");
    d = call(srv, c, "options_schema", a, 1, &r);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(d, "sets")) == 1);
    cJSON_Delete(r);
    /* op_call runs it: one undo step under its title */
    a = cJSON_Parse("{\"scene\":\"plate\",\"op\":\"lift\",\"params\":{\"probe\":\"p\","
                    "\"factor\":0.0002}}");
    call(srv, c, "op_call", a, 1, &r);
    cJSON_Delete(r);
    a = cJSON_Parse("{\"scene\":\"plate\",\"path\":\"probes/p/position/2\"}");
    d = call(srv, c, "prop_get", a, 1, &r);
    CHECK_NEAR(cJSON_GetObjectItem(d, "value")->valuedouble, 0.0002 * 40, 1e-15);
    cJSON_Delete(r);
    /* parameters it refuses */
    a = cJSON_Parse("{\"scene\":\"plate\",\"op\":\"lift\",\"params\":{\"probe\":\"p\","
                    "\"factor\":7}}");
    call(srv, c, "op_call", a, 0, &r);
    cJSON_Delete(r);
    /* the input changes through MCP: the stored scene follows */
    a = cJSON_Parse("{\"scene\":\"plate\",\"path\":\"time/steps\",\"value\":45}");
    call(srv, c, "prop_set", a, 1, &r);
    cJSON_Delete(r);
    a = cJSON_Parse("{\"scene\":\"plate\",\"path\":\"probes/p/position/2\"}");
    d = call(srv, c, "prop_get", a, 1, &r);
    CHECK_NEAR(cJSON_GetObjectItem(d, "value")->valuedouble, 0.0002 * 45, 1e-15);
    cJSON_Delete(r);
    /* undo twice: the probe back where it was and no call left */
    a = cJSON_Parse("{\"scene\":\"plate\",\"steps\":2}");
    d = call(srv, c, "undo", a, 1, &r);
    cJSON_Delete(r);
    a = cJSON_Parse("{\"scene\":\"plate\"}");
    d = call(srv, c, "scene_get", a, 1, &r);
    const cJSON *json = cJSON_GetObjectItem(d, "json");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(json, "features")) == 0);
    CHECK_NEAR(num_at(json, "probes/p/position/2"), 0.01, 1e-15);
    CHECK(num_at(json, "time/steps") == 40);
    cJSON_Delete(r);
}

int main(int argc, char **argv) {
    RUN_TEST(test_validate);
    RUN_TEST(test_regenerate);
    RUN_TEST(test_scene_and_app);
    Cap c;
    memset(&c, 0, sizeof c);
    c.ch.send = cap_send;
    hem_mutex_init(&c.lock);
    hem_cond_init(&c.cond);
    c.msgs = cJSON_CreateArray();
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = argc > 1 ? argv[1] : ".";
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    CHECK(srv != NULL);
    if (srv) {
        const int before = hem_test_failures;
        test_mcp(srv, &c);
        printf("[%s] test_mcp\n", hem_test_failures == before ? " OK " : "FAIL");
        mcp_server_destroy(srv);
    }
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    return TEST_EXIT();
}
