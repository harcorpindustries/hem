/*
 * Operator parity (src/doc/ops.c, src/doc/capability.c, src/mcp/tools_doc.c): the operator
 * registry is complete and described, and MCP runs every operator exactly as a direct call does.
 *
 *   - every operator has a unique name, a title, a description, an undo label, a known
 *     capability and category, and a parameter set that exists and is an operator set;
 *   - every operator parameter set (op.*) belongs to an operator, except the sets of tools that
 *     are not document edits (listed below with their reason);
 *   - every metadata row names an operator;
 *   - op_list lists every operator with its capability and category, and the capabilities;
 *   - on a fixture scene, each operator with no parameters and with a typical set of them gives
 *     the same outcome through MCP op_call as run directly and loaded: both refuse, or both give
 *     the same scene;
 *   - a capability that is off refuses its operators with a message naming it, and the usage
 *     hook hears of each operator that ran;
 *   - relevance to a selection: object operators with an object selected, others without.
 *
 * usage: test_operator_parity OUT_DIR
 */
#include "hem_test.h"

#include "doc/doc.h"
#include "hem/hem.h"
#include "mcp/mcp.h"
#include "platform/thread.h"
#include "schema/options.h"

#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static cJSON *call(McpServer *srv, Cap *c, const char *tool, const char *args, int ok) {
    const int id = ++g_id;
    const size_t n = strlen(args) + 160;
    char *msg = (char *)malloc(n);
    snprintf(msg, n,
             "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/call\",\"params\":{\"name\":\"%s\","
             "\"arguments\":%s}}",
             id, tool, args);
    mcp_server_handle(srv, msg, &c->ch);
    free(msg);
    const double end = hem_clock_seconds() + 300.0;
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
    const int err = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
    if (err == ok) {
        char *s = cJSON_PrintUnformatted(found);
        fprintf(stderr, "tool %s %s: %.600s\n", tool, ok ? "failed" : "did not fail", s ? s : "");
        free(s);
    }
    CHECK(found != NULL && err != ok);
    return found;
}

static const cJSON *data(const cJSON *resp) {
    return cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(resp, "result"),
                                            "structuredContent");
}

/* Operator parameter sets that are not document edits, and why. */
static const char *const k_tool_sets[] = {
    "op.project.save", /* File > Save As and MCP project_save: a file, not a scene edit */
    "op.project.open", /* File > Open and MCP project_open: replaces the document */
};

static int tool_set(const char *id) {
    for (size_t i = 0; i < sizeof k_tool_sets / sizeof k_tool_sets[0]; ++i) {
        if (strcmp(k_tool_sets[i], id) == 0) {
            return 1;
        }
    }
    return 0;
}

static void test_registry(void) {
    const int n = hem_operator_count();
    CHECK(n > 10);
    for (int i = 0; i < n; ++i) {
        const HemOperator *op = hem_operator_at(i);
        for (int j = 0; j < i; ++j) {
            CHECK(strcmp(hem_operator_at(j)->name, op->name) != 0);
        }
        CHECK(op->title && op->title[0] && op->description && op->description[0]);
        CHECK(hem_operator_label(op)[0] != '\0');
        CHECK(hem_operator_category(op)[0] != '\0');
        const char *cap = hem_operator_capability(op);
        if (!hem_capability_find(cap)) {
            fprintf(stderr, "  %s: unknown capability %s\n", op->name, cap);
        }
        CHECK(hem_capability_find(cap) != NULL);
        if (op->params) {
            const HemOptionSet *set = hem_option_set_find(op->params);
            CHECK(set != NULL && hem_option_set_is_operator(set));
        }
        CHECK(hem_operator_find(op->name) == op);
    }
    for (int k = 0; k < hem_option_set_count(); ++k) {
        const HemOptionSet *set = hem_option_set_at(k);
        if (!hem_option_set_is_operator(set) || tool_set(set->id)) {
            continue;
        }
        int used = 0;
        for (int i = 0; i < n; ++i) {
            used |= hem_operator_at(i)->params && strcmp(hem_operator_at(i)->params, set->id) == 0;
        }
        if (!used) {
            fprintf(stderr, "  %s belongs to no operator\n", set->id);
        }
        CHECK(used);
    }
    /* capabilities: unique ids, core first */
    CHECK(hem_capability_count() >= 10);
    CHECK(strcmp(hem_capability_at(0)->id, "core") == 0);
    for (int i = 0; i < hem_capability_count(); ++i) {
        for (int j = 0; j < i; ++j) {
            CHECK(strcmp(hem_capability_at(i)->id, hem_capability_at(j)->id) != 0);
        }
    }
    CHECK(strcmp(hem_operator_capability(hem_operator_find("heat.setup")), "physics.heat") == 0);
    CHECK(strcmp(hem_operator_capability(hem_operator_find("item.add")), "core") == 0);
}

typedef struct Usage {
    int runs;
    char last[64];
    const char *off;
} Usage;

static int cap_on(const char *capability, void *user) {
    const Usage *u = (const Usage *)user;
    return !u->off || strcmp(u->off, capability) != 0;
}

static void used(const char *name, void *user) {
    Usage *u = (Usage *)user;
    ++u->runs;
    snprintf(u->last, sizeof u->last, "%s", name);
}

static const char *k_scene =
    "{\"schema_version\":2,\"name\":\"ops\",\"domain\":{\"min\":0,\"max\":0.1,\"cell\":0.01},"
    "\"time\":{\"steps\":10},"
    "\"materials\":[{\"name\":\"al\",\"eps_r\":1,\"thermal\":{\"density\":2700,"
    "\"heat_capacity\":900,\"conductivity\":237}}],"
    "\"objects\":[{\"name\":\"plate\",\"type\":\"box\",\"material\":\"al\",\"min\":[0.02,0.02,"
    "0.02],\"max\":[0.08,0.08,0.04]}]}";

static void test_context(void) {
    cJSON *doc = cJSON_Parse(k_scene);
    Usage u = {0, "", "physics.heat"};
    HemOpContext ctx = {cap_on, used, &u};
    char err[512] = "";
    cJSON *res = cJSON_CreateObject();
    cJSON *p = cJSON_Parse("{\"entity\":\"plate\"}");
    CHECK(hem_operator_run_ctx(hem_operator_find("heat.setup"), doc, p, res, &ctx, err,
                               sizeof err) != 0);
    CHECK(strstr(err, "Heat is turned off") != NULL);
    CHECK(u.runs == 0);
    cJSON *q = cJSON_Parse("{\"path\":\"name\",\"value\":\"renamed\"}");
    CHECK(hem_operator_run_ctx(hem_operator_find("property.set"), doc, q, res, &ctx, err,
                               sizeof err) == 0);
    CHECK(u.runs == 1 && strcmp(u.last, "property.set") == 0);
    cJSON_Delete(q);
    cJSON_Delete(p);
    cJSON_Delete(res);
    cJSON_Delete(doc);
    /* relevance */
    const char *paths[1] = {"objects/plate"};
    const HemSelection none = {paths, 0}, one = {paths, 1};
    const HemOperator *rm = hem_operator_find("entity.remove");
    CHECK(hem_operator_relevant(rm, &one, NULL) && !hem_operator_relevant(rm, &none, NULL));
    const HemOperator *add = hem_operator_find("item.add");
    CHECK(hem_operator_relevant(add, &none, NULL) && !hem_operator_relevant(add, &one, NULL));
    CHECK(!hem_operator_relevant(hem_operator_find("scene.patch"), &none, NULL));
}

/* The scene as HEM writes it after loading (or NULL when the loader refuses it). */
static char *canonical(const cJSON *doc) {
    char *text = cJSON_PrintUnformatted(doc);
    HemScene s;
    char err[256];
    char *out = NULL;
    if (text && hem_scene_parse_json(text, &s, err, sizeof err) == 0) {
        out = hem_scene_to_json(&s);
        hem_scene_free(&s);
    }
    cJSON_free(text);
    return out;
}

/* Typical parameters per operator (besides none at all). */
static const struct {
    const char *op;
    const char *params;
} k_params[] = {
    {"scene.patch", "{\"patch\":{\"name\":\"patched\"}}"},
    {"item.add", "{\"list\":\"materials\",\"item\":{\"name\":\"glass\",\"eps_r\":4}}"},
    {"item.update", "{\"list\":\"objects\",\"name\":\"plate\",\"patch\":{\"material\":\"pec\"}}"},
    {"item.remove", "{\"list\":\"objects\",\"name\":\"plate\"}"},
    {"item.duplicate", "{\"list\":\"objects\",\"name\":\"plate\",\"new_name\":\"plate2\"}"},
    {"property.set", "{\"path\":\"materials/al/eps_r\",\"value\":3}"},
    {"property.unset", "{\"path\":\"materials/al/thermal/conductivity\"}"},
    {"material.physics", "{\"material\":\"al\",\"set\":{\"thermal\":{\"conductivity\":200}}}"},
    {"entity.rename", "{\"entity\":\"plate\",\"new_name\":\"sheet\"}"},
    {"entity.remove", "{\"entity\":\"plate\"}"},
    {"entity.physics.attach", "{\"entity\":\"plate\",\"cell\":0.01}"},
    {"entity.physics.detach", "{\"entity\":\"plate\"}"},
    {"heat.setup", "{\"entity\":\"plate\"}"},
    {"acoustics.setup", "{\"entity\":\"plate\"}"},
    {"fluid.setup", "{\"entity\":\"plate\"}"},
    {"struct.setup", "{\"entity\":\"plate\"}"},
    {"project.capability.set", "{\"capability\":\"generate\",\"on\":true}"},
    {"project.capability.set", "{\"capability\":\"core\",\"on\":false}"},
    {"project.capability.dismiss", "{\"key\":\"physics.heat:thermal:al\"}"},
    {"project.template.apply", "{\"template\":\"cooling\"}"},
    {"variable.set", "{\"name\":\"w\",\"expression\":\"30 mm\"}"},
    {"datum.add", "{\"kind\":\"plane\",\"method\":\"offset\",\"offset\":\"5 mm\"}"},
    {"sketch.create", "{\"name\":\"S\",\"plane\":\"YZ\"}"},
};

/* A scene with a sketch, for the design operators that need one (src/cad/sketch_ops.c). */
static const char *k_design =
    "{\"schema_version\":3,\"name\":\"design\",\"domain\":{\"min\":0,\"max\":0.1,\"cell\":"
    "0.01},\"time\":{\"steps\":10},\"frames\":[{\"name\":\"f1\"}],"
    "\"ids\":{\"seed\":\"00000000000c0ffe\",\"next\":20},"
    "\"variables\":[{\"id\":\"0000000000000a01\",\"name\":\"w\",\"expression\":\"30 mm\"}],"
    "\"datums\":[{\"id\":\"0000000000000a02\",\"name\":\"D1\",\"kind\":\"plane\"}],"
    "\"sketches\":[{\"id\":\"0000000000000a03\",\"name\":\"S1\",\"plane\":\"XY\","
    "\"entities\":[{\"id\":\"0000000000000a04\",\"name\":\"P1\",\"kind\":\"point\","
    "\"at\":[0,0]},{\"id\":\"0000000000000a05\",\"name\":\"P2\",\"kind\":\"point\","
    "\"at\":[0.02,0.001]},{\"id\":\"0000000000000a06\",\"name\":\"L1\",\"kind\":\"line\","
    "\"points\":[\"0000000000000a04\",\"0000000000000a05\"]}],\"constraints\":[{\"id\":"
    "\"0000000000000a07\",\"name\":\"D1\",\"kind\":\"length\",\"of\":[\"0000000000000a06\"],"
    "\"value\":\"w\"}]}]}";

static const struct {
    const char *op;
    const char *params;
} k_design_params[] = {
    {"variable.set", "{\"name\":\"w\",\"expression\":\"25 mm\",\"new_name\":\"width\"}"},
    {"variable.remove", "{\"variable\":\"w\"}"},
    {"datum.add", "{\"kind\":\"axis\",\"method\":\"two_points\",\"p2\":[1,1,1],"
                  "\"frame\":\"f1\"}"},
    {"datum.update", "{\"datum\":\"D1\",\"method\":\"offset\",\"offset\":\"w\"}"},
    {"datum.remove", "{\"datum\":\"D1\"}"},
    {"sketch.create", "{\"plane\":\"D1\"}"},
    {"sketch.remove", "{\"sketch\":\"S1\"}"},
    {"sketch.rename", "{\"sketch\":\"S1\",\"name\":\"Base\"}"},
    {"sketch.set_plane", "{\"sketch\":\"S1\",\"plane\":\"D1\"}"},
    {"sketch.add_entity", "{\"sketch\":\"S1\",\"kind\":\"circle\",\"points\":[\"P2\"],"
                          "\"radius\":0.005}"},
    {"sketch.add_polyline", "{\"sketch\":\"S1\",\"points\":[\"P2\",[0.03,0.01],[0.01,0.02]],"
                            "\"closed\":true}"},
    {"sketch.add_rectangle", "{\"sketch\":\"S1\",\"corner\":[0.05,0.05],\"opposite\":[0.06,"
                             "0.07],\"from\":\"centre\"}"},
    {"sketch.remove_entity", "{\"sketch\":\"S1\",\"entity\":\"P1\"}"},
    {"sketch.move_point", "{\"sketch\":\"S1\",\"point\":\"P2\",\"to\":[0.01,0.03]}"},
    {"sketch.drag", "{\"sketch\":\"S1\",\"point\":\"P2\",\"to\":[0.01,0.03]}"},
    {"sketch.set_construction", "{\"sketch\":\"S1\",\"entity\":[\"L1\"]}"},
    {"sketch.constrain", "{\"sketch\":\"S1\",\"kind\":\"horizontal\",\"of\":[\"L1\"]}"},
    {"sketch.constrain", "{\"sketch\":\"S1\",\"kind\":\"distance\",\"of\":[\"P1\",\"P2\"]}"},
    {"sketch.remove_constraint", "{\"sketch\":\"S1\",\"constraint\":\"D1\"}"},
    {"sketch.set_dimension", "{\"sketch\":\"S1\",\"constraint\":\"D1\",\"value\":\"w/2\"}"},
    {"sketch.split", "{\"sketch\":\"S1\",\"entity\":\"L1\",\"at\":[0.01,0.0005]}"},
    {"sketch.trim", "{\"sketch\":\"S1\",\"entity\":\"L1\",\"at\":[0.01,0.0005]}"},
    {"sketch.offset", "{\"sketch\":\"S1\",\"entity\":\"L1\",\"distance\":\"1 mm\"}"},
    {"sketch.pattern", "{\"sketch\":\"S1\",\"entity\":[\"L1\"],\"count\":2,"
                       "\"step\":[0,0.01]}"},
    {"sketch.solve", "{}"},
};

static void parity_one(McpServer *srv, Cap *c, const HemOperator *op, const char *params,
                       int *ran) {
    cJSON *r = call(srv, c, "scene_get", "{}", 1);
    cJSON *doc = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(data(r), "json"), 1);
    cJSON_Delete(r);
    cJSON *p = cJSON_Parse(params);
    cJSON *res = cJSON_CreateObject();
    char err[512] = "";
    char *orig = canonical(doc);
    const int direct = hem_operator_run(op, doc, p, res, err, sizeof err);
    char *want = direct == 0 ? canonical(doc) : NULL;
    /* through MCP: success or refusal must agree */
    const size_t n = strlen(params) + strlen(op->name) + 64;
    char *args = (char *)malloc(n);
    snprintf(args, n, "{\"op\":\"%s\",\"params\":%s}", op->name, params);
    const int id = ++g_id;
    char *msg = (char *)malloc(n + 160);
    snprintf(msg, n + 160,
             "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/call\",\"params\":{\"name\":"
             "\"op_call\",\"arguments\":%s}}",
             id, args);
    mcp_server_handle(srv, msg, &c->ch);
    free(msg);
    cJSON *found = NULL;
    const double end = hem_clock_seconds() + 300.0;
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
    const int mcp_ok = found && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
                                    cJSON_GetObjectItemCaseSensitive(found, "result"), "isError"));
    cJSON_Delete(found);
    const int direct_ok = want != NULL;
    if (mcp_ok != direct_ok) {
        fprintf(stderr, "  %s %s: direct %s, MCP %s\n", op->name, params,
                direct_ok ? "ok" : "refused", mcp_ok ? "ok" : "refused");
    }
    CHECK(mcp_ok == direct_ok);
    if (mcp_ok) {
        ++*ran;
        cJSON *g = call(srv, c, "scene_get", "{}", 1);
        char *got = canonical(cJSON_GetObjectItemCaseSensitive(data(g), "json"));
        CHECK(got && want && strcmp(got, want) == 0);
        free(got);
        cJSON_Delete(g);
        if (!orig || strcmp(orig, want) != 0) { /* a call that changed nothing left no step */
            cJSON *u = call(srv, c, "undo", "{}", 1);
            cJSON_Delete(u);
        }
    }
    free(want);
    free(orig);
    free(args);
    cJSON_Delete(p);
    cJSON_Delete(res);
    cJSON_Delete(doc);
}

static void test_mcp(McpServer *srv, Cap *c) {
    cJSON *r = call(srv, c, "scene_new", "{\"id\":\"ops\"}", 1);
    cJSON_Delete(r);
    char args[1024];
    snprintf(args, sizeof args, "{\"json\":%s}", k_scene);
    r = call(srv, c, "scene_set", args, 1);
    cJSON_Delete(r);
    r = call(srv, c, "op_list", "{\"selection\":[\"objects/plate\"]}", 1);
    const cJSON *ops = cJSON_GetObjectItemCaseSensitive(data(r), "operators");
    CHECK(cJSON_GetArraySize(ops) == hem_operator_count());
    const cJSON *o;
    cJSON_ArrayForEach(o, ops) {
        CHECK(cJSON_IsString(cJSON_GetObjectItemCaseSensitive(o, "capability")));
        CHECK(cJSON_IsString(cJSON_GetObjectItemCaseSensitive(o, "category")));
        CHECK(cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(o, "relevant")));
    }
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(data(r), "capabilities")) ==
          hem_capability_count());
    cJSON_Delete(r);
    int ran = 0;
    for (int i = 0; i < hem_operator_count(); ++i) {
        const HemOperator *op = hem_operator_at(i);
        parity_one(srv, c, op, "{}", &ran);
        for (size_t k = 0; k < sizeof k_params / sizeof k_params[0]; ++k) {
            if (strcmp(k_params[k].op, op->name) == 0) {
                parity_one(srv, c, op, k_params[k].params, &ran);
            }
        }
    }
    printf("  %d operator calls changed the scene through both paths alike\n", ran);
    CHECK(ran >= 10);
    /* the design operators on a scene with a sketch */
    {
        char *dargs = (char *)malloc(strlen(k_design) + 32);
        snprintf(dargs, strlen(k_design) + 32, "{\"json\":%s}", k_design);
        cJSON_Delete(call(srv, c, "scene_set", dargs, 1));
        free(dargs);
        int dran = 0;
        for (size_t k = 0; k < sizeof k_design_params / sizeof k_design_params[0]; ++k) {
            parity_one(srv, c, hem_operator_find(k_design_params[k].op), k_design_params[k].params,
                       &dran);
        }
        printf("  %d design operator calls changed the scene through both paths alike\n", dran);
        CHECK(dran == (int)(sizeof k_design_params / sizeof k_design_params[0]) - 1);
    }
}

int main(int argc, char **argv) {
    RUN_TEST(test_registry);
    RUN_TEST(test_context);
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
