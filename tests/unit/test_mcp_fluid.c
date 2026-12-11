/*
 * MCP fluid tools (src/mcp/tools_fluid.c), end to end in memory: fluid_setup on an entity (one
 * undo step), a world opened and run, fluid_report, fluid_series (probes and forces, paged),
 * fluid_slice (a plane of any quantity, paged), fluid_setup with conjugate_with (a heat module
 * coupled both ways), options edited by their paths, refusals, and undo.
 *
 * usage: test_mcp_fluid OUT_DIR
 */
#include "hem_test.h"

#include "fluid/fluid.h"
#include "mcp/mcp.h"
#include "platform/thread.h"

#include <cJSON.h>
#include <math.h>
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

static cJSON *wait_response(Cap *c, int id) {
    const double end = hem_clock_seconds() + 600.0;
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    while (!found && hem_clock_seconds() < end) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id &&
                !cJSON_GetObjectItemCaseSensitive(m, "method")) {
                found = cJSON_Duplicate(m, 1);
                cJSON_Delete(cJSON_DetachItemViaPointer(c->msgs, m));
                break;
            }
        }
        if (!found) {
            hem_cond_wait(&c->cond, &c->lock, 200);
        }
    }
    hem_mutex_unlock(&c->lock);
    return found;
}

static int g_id = 1;

/* tools/call with an argument object (consumed); structuredContent of the response, which the
 * caller deletes through *resp. */
static const cJSON *call(McpServer *srv, Cap *c, const char *tool, cJSON *args, int expect_ok,
                         cJSON **resp) {
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "name", tool);
    cJSON_AddItemToObject(params, "arguments", args ? args : cJSON_CreateObject());
    cJSON *msg = cJSON_CreateObject();
    const int id = ++g_id;
    cJSON_AddStringToObject(msg, "jsonrpc", "2.0");
    cJSON_AddNumberToObject(msg, "id", id);
    cJSON_AddStringToObject(msg, "method", "tools/call");
    cJSON_AddItemToObject(msg, "params", params);
    char *text = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    mcp_server_handle(srv, text, &c->ch);
    free(text);
    cJSON *r = wait_response(c, id);
    *resp = r;
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(r, "result");
    const int err = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
    CHECK(res != NULL);
    if (err == expect_ok) {
        char *s = cJSON_PrintUnformatted(r);
        fprintf(stderr, "tool %s %s: %.800s\n", tool, expect_ok ? "failed" : "did not fail",
                s ? s : "");
        free(s);
    }
    CHECK(err != expect_ok);
    return cJSON_GetObjectItemCaseSensitive(res, "structuredContent");
}

static void call0(McpServer *srv, Cap *c, const char *tool, const char *args_json, int expect_ok) {
    cJSON *resp = NULL;
    call(srv, c, tool, cJSON_Parse(args_json), expect_ok, &resp);
    cJSON_Delete(resp);
}

static double num(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : NAN;
}

static const cJSON *arr(const cJSON *o, const char *key) {
    return cJSON_GetObjectItemCaseSensitive(o, key);
}

static const char k_tunnel[] =
    "{\"schema_version\":2,\"name\":\"tunnel\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.1},"
    "\"time\":{\"steps\":1},\"materials\":[{\"name\":\"air\",\"library\":\"air\"},"
    "{\"name\":\"steel\",\"eps_r\":1}],"
    "\"objects\":[{\"name\":\"duct\",\"type\":\"box\",\"material\":\"air\","
    "\"min\":[0,0,0],\"max\":[0.2,0.08,0.01]},{\"name\":\"post\",\"type\":\"cylinder\","
    "\"material\":\"steel\",\"center\":[0.05,0.04,-1],\"radius\":0.01,\"height\":2,"
    "\"axis\":\"z\"}],"
    "\"world\":{\"window\":0.05,\"end_time\":0.2}}";

static void test_tools(McpServer *srv, Cap *c) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "tunnel");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_tunnel));
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    const cJSON *d = call(
        srv, c, "fluid_setup",
        cJSON_Parse("{\"scene\":\"tunnel\",\"entity\":\"duct\",\"cell\":0.005,\"options\":{"
                    "\"device\":\"cpu\",\"boundaries\":[{\"where\":\"xmin\",\"type\":\"velocity\","
                    "\"velocity\":[0.05,0,0]},{\"where\":\"xmax\",\"type\":\"pressure\"},"
                    "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":"
                    "\"periodic\"}],\"forces\":[{\"name\":\"drag\",\"entity\":\"post\"}],"
                    "\"probes\":[{\"name\":\"wake\",\"position\":[0.1,0.04,0.005]}],"
                    "\"planes\":[{\"name\":\"in\",\"axis\":\"x\",\"position\":0.01}],"
                    "\"scalars\":[{\"name\":\"smoke\",\"diffusivity\":2e-5}],"
                    "\"sources\":[{\"quantity\":\"smoke\",\"rate\":1e-7,\"position\":"
                    "[0.02,0.04,0.005]}]}}"),
        1, &resp);
    const cJSON *res = cJSON_GetArrayItem(arr(d, "results"), 0);
    const cJSON *mod = cJSON_GetObjectItemCaseSensitive(res, "module");
    CHECK(cJSON_IsString(mod) && strcmp(mod->valuestring, "flow") == 0);
    cJSON_Delete(resp);
    /* refused set-ups change nothing */
    call0(srv, c, "fluid_setup", "{\"scene\":\"tunnel\",\"entity\":\"nothing\",\"cell\":0.01}", 0);
    call0(srv, c, "fluid_setup",
          "{\"scene\":\"tunnel\",\"entity\":\"duct\",\"options\":{\"mach\":2}}", 0);
    call0(srv, c, "fluid_setup",
          "{\"scene\":\"tunnel\",\"entity\":\"duct\",\"conjugate_with\":\"nobody\"}", 0);
    d = call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"tunnel\"}"), 1, &resp);
    const int world = (int)num(d, "world");
    cJSON_Delete(resp);
    char args[512];
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_run", args, 1);
    d = call(srv, c, "fluid_report", cJSON_Parse(args), 1, &resp);
    const cJSON *m0 = cJSON_GetArrayItem(arr(d, "modules"), 0);
    const cJSON *f0 = cJSON_GetArrayItem(arr(m0, "forces"), 0);
    const cJSON *flow = arr(m0, "flow");
    const cJSON *pl = cJSON_GetArrayItem(arr(m0, "planes"), 0);
    printf("  fluid_report: %g fluid cells, %g steps, Re %.1f, Mach %.3f; drag %.3e N; inflow "
           "%.3e kg/s\n",
           num(m0, "fluid_cells"), num(m0, "steps"), num(flow, "reynolds"), num(flow, "mach_max"),
           cJSON_GetArrayItem(arr(f0, "force"), 0)
               ? cJSON_GetArrayItem(arr(f0, "force"), 0)->valuedouble
               : NAN,
           num(pl, "mass_flow_kg_s"));
    CHECK(num(m0, "steps") > 10.0 && num(m0, "fluid_cells") > 1000.0);
    CHECK(num(pl, "mass_flow_kg_s") > 0.0);
    CHECK(cJSON_GetArraySize(arr(m0, "scalars")) == 1);
    cJSON_Delete(resp);
    /* the series a page at a time */
    snprintf(args, sizeof args, "{\"world\":%d,\"probe\":\"wake\",\"limit\":5}", world);
    d = call(srv, c, "fluid_series", cJSON_Parse(args), 1, &resp);
    CHECK(cJSON_GetArraySize(arr(d, "rows")) == 5);
    CHECK(cJSON_GetArraySize(cJSON_GetArrayItem(arr(d, "rows"), 0)) == 5);
    const cJSON *next = arr(d, "next_cursor");
    CHECK(cJSON_IsString(next));
    char more[512];
    snprintf(more, sizeof more,
             "{\"world\":%d,\"force\":\"drag\",\"limit\":4,\"every\":2,\"cursor\":\"%s\"}", world,
             cJSON_IsString(next) ? next->valuestring : "");
    cJSON_Delete(resp);
    d = call(srv, c, "fluid_series", cJSON_Parse(more), 1, &resp);
    CHECK(num(d, "every") == 2.0 && cJSON_GetArraySize(arr(d, "rows")) == 4);
    CHECK(cJSON_GetArraySize(cJSON_GetArrayItem(arr(d, "rows"), 0)) == 4);
    cJSON_Delete(resp);
    /* a plane of speeds, and of the scalar */
    snprintf(args, sizeof args,
             "{\"world\":%d,\"quantity\":\"speed\",\"axis\":\"z\",\"limit\":5000}", world);
    d = call(srv, c, "fluid_slice", cJSON_Parse(args), 1, &resp);
    double vmax = 0.0;
    const cJSON *v;
    cJSON_ArrayForEach(v, arr(d, "values")) {
        vmax = fmax(vmax, v->valuedouble);
    }
    printf("  fluid_slice: %g values, fastest %.4f m/s\n", num(d, "total"), vmax);
    CHECK(num(d, "total") == 40.0 * 16.0 && vmax > 0.03);
    cJSON_Delete(resp);
    snprintf(args, sizeof args,
             "{\"world\":%d,\"quantity\":\"smoke\",\"axis\":\"x\",\"position\":0.02}", world);
    d = call(srv, c, "fluid_slice", cJSON_Parse(args), 1, &resp);
    CHECK(num(d, "total") == 16.0 * 2.0);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"quantity\":\"colour\"}", world);
    call0(srv, c, "fluid_slice", args, 0);
    snprintf(args, sizeof args, "{\"world\":%d,\"probe\":\"nobody\"}", world);
    call0(srv, c, "fluid_series", args, 0);
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_close", args, 1);
    call0(srv, c, "fluid_report", args, 0); /* closed */
    /* every option stays editable by its path, checked against its option */
    call0(srv, c, "prop_set",
          "{\"scene\":\"tunnel\",\"path\":\"physics/flow/boundaries/0/velocity\",\"value\":[0.04,"
          "0,0]}",
          1);
    call0(srv, c, "prop_set", "{\"scene\":\"tunnel\",\"path\":\"physics/flow/mach\",\"value\":0.9}",
          0);
    /* undo the edit and the set-up: no flow again */
    call0(srv, c, "undo", "{\"scene\":\"tunnel\",\"steps\":2}", 1);
    d = call(srv, c, "scene_get", cJSON_Parse("{\"scene\":\"tunnel\"}"), 1, &resp);
    const cJSON *j = arr(d, "json");
    cJSON *doc = cJSON_IsString(j) ? cJSON_Parse(j->valuestring) : cJSON_Duplicate(j, 1);
    CHECK(cJSON_GetArraySize(arr(doc, "physics")) == 0);
    cJSON_Delete(doc);
    cJSON_Delete(resp);
}

/* conjugate_with: a heat module coupled both ways in one step */
static void test_conjugate(McpServer *srv, Cap *c) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "cht");
    cJSON *doc = cJSON_Parse(k_tunnel);
    cJSON_AddItemToObject(doc, "regions",
                          cJSON_Parse("[{\"name\":\"postr\",\"min\":[0.04,0.03,0],\"max\":[0.06,"
                                      "0.05,0.01],\"cell\":0.005}]"));
    cJSON_AddItemToObject(doc, "physics",
                          cJSON_Parse("[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":"
                                      "\"postr\"}]"));
    cJSON_AddItemToObject(a, "json", doc);
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    call0(srv, c, "fluid_setup",
          "{\"scene\":\"cht\",\"entity\":\"duct\",\"cell\":0.005,\"conjugate_with\":\"heat\"}", 1);
    const cJSON *d = call(srv, c, "scene_get", cJSON_Parse("{\"scene\":\"cht\"}"), 1, &resp);
    const cJSON *j = arr(d, "json");
    cJSON *got = cJSON_IsString(j) ? cJSON_Parse(j->valuestring) : cJSON_Duplicate(j, 1);
    int to_wall = 0, to_heat = 0, coupled = 0, thermal = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, arr(got, "couplings")) {
        const cJSON *from = arr(it, "from"), *to = arr(it, "to");
        to_wall |= cJSON_IsString(from) && cJSON_IsString(to) &&
                   strcmp(from->valuestring, "heat.T") == 0 &&
                   strcmp(to->valuestring, "flow.wall_temperature") == 0;
        to_heat |= cJSON_IsString(from) && cJSON_IsString(to) &&
                   strcmp(from->valuestring, "flow.wall_heat") == 0 &&
                   strcmp(to->valuestring, "heat.source") == 0;
    }
    cJSON_ArrayForEach(it, arr(got, "physics")) {
        const cJSON *nm = arr(it, "name");
        if (!cJSON_IsString(nm) || strcmp(nm->valuestring, "flow") != 0) {
            continue;
        }
        const cJSON *th = arr(it, "thermal");
        thermal = cJSON_IsString(th) && strcmp(th->valuestring, "boussinesq") == 0;
        const cJSON *b;
        cJSON_ArrayForEach(b, arr(it, "boundaries")) {
            const cJSON *t = arr(b, "thermal");
            coupled |= cJSON_IsString(t) && strcmp(t->valuestring, "coupled") == 0;
        }
    }
    CHECK(to_wall && to_heat && coupled && thermal);
    cJSON_Delete(got);
    cJSON_Delete(resp);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: test_mcp_fluid OUT_DIR\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    Cap c;
    memset(&c, 0, sizeof c);
    c.ch.send = cap_send;
    hem_mutex_init(&c.lock);
    hem_cond_init(&c.cond);
    c.msgs = cJSON_CreateArray();
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = argv[1];
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    CHECK(srv != NULL);
    if (srv) {
        int before = hem_test_failures;
        test_tools(srv, &c);
        printf("[%s] test_tools\n", hem_test_failures == before ? " OK " : "FAIL");
        before = hem_test_failures;
        test_conjugate(srv, &c);
        printf("[%s] test_conjugate\n", hem_test_failures == before ? " OK " : "FAIL");
        mcp_server_destroy(srv);
    }
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    return TEST_EXIT();
}
