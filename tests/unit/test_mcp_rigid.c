/*
 * MCP rigid-body tools (src/mcp/tools_rigid.c), end to end in memory: a scene with a hinged
 * rod and a ball, options edited by their paths (and refused out of range), a world opened and
 * run, rigid_report (bodies, joints, energy budget) and rigid_series (paged), refusals.
 *
 * usage: test_mcp_rigid OUT_DIR
 */
#include "hem_test.h"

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

static const char k_scene[] =
    "{\"schema_version\":2,\"name\":\"swing\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
    "\"time\":{\"steps\":1},\"materials\":[{\"name\":\"steel\",\"eps_r\":1,\"mechanical\":{"
    "\"density\":7850}}],"
    "\"objects\":[{\"name\":\"rod\",\"type\":\"box\",\"material\":\"steel\",\"min\":[-0.01,"
    "-0.01,-0.5],\"max\":[0.01,0.01,0]},{\"name\":\"ball\",\"type\":\"sphere\",\"material\":"
    "\"steel\",\"center\":[0.6,0,0.3],\"radius\":0.05}],"
    "\"regions\":[{\"name\":\"r\",\"min\":[-1,-1,-1],\"max\":[1,1,1],\"cell\":0.1}],"
    "\"world\":{\"window\":0.05,\"end_time\":0.5},"
    "\"physics\":[{\"name\":\"rb\",\"kind\":\"rigid\",\"region\":\"r\",\"gravity\":\"standard\","
    "\"ground\":true,\"ground_height\":-2,\"bodies\":[{\"entity\":\"rod\",\"angular_velocity\":"
    "[0,2,0]},{\"entity\":\"ball\",\"restitution\":0.7}],\"joints\":[{\"name\":\"pivot\","
    "\"kind\":\"hinge\",\"body\":\"rod\",\"anchor\":[0,0,0],\"axis\":[0,1,0]}]}]}";

static void test_tools(McpServer *srv, Cap *c) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "swing");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_scene));
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    /* options by their paths, checked against the schema */
    call0(srv, c, "prop_set",
          "{\"scene\":\"swing\",\"path\":\"physics/rb/bodies/1/restitution\",\"value\":0.8}", 1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"swing\",\"path\":\"physics/rb/bodies/1/restitution\",\"value\":2}", 0);
    call0(srv, c, "prop_set",
          "{\"scene\":\"swing\",\"path\":\"physics/rb/joints/0/kind\",\"value\":\"slider\"}", 0);
    const cJSON *d = call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"swing\"}"), 1, &resp);
    const int world = (int)num(d, "world");
    cJSON_Delete(resp);
    char args[512];
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_run", args, 1);
    d = call(srv, c, "rigid_report", cJSON_Parse(args), 1, &resp);
    const cJSON *m0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "modules"), 0);
    const cJSON *bodies = cJSON_GetObjectItemCaseSensitive(m0, "bodies");
    const cJSON *b1 = cJSON_GetArrayItem(bodies, 1);
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(m0, "energy");
    const cJSON *j0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(m0, "joints"), 0);
    const double samples = num(b1, "samples");
    printf("  rigid_report: %d bodies, %g steps, %g samples, joint error %.1e, residual %.1e J\n",
           cJSON_GetArraySize(bodies), num(m0, "steps"), samples, num(m0, "joint_error"),
           num(e, "residual"));
    CHECK(cJSON_GetArraySize(bodies) == 2);
    CHECK(num(m0, "steps") == 500.0 && samples == 501.0);
    CHECK(num(b1, "mass") > 4.0 && num(m0, "joint_error") < 1e-9);
    CHECK(cJSON_IsString(cJSON_GetObjectItemCaseSensitive(j0, "name")) &&
          strcmp(cJSON_GetObjectItemCaseSensitive(j0, "name")->valuestring, "pivot") == 0);
    CHECK(fabs(num(e, "residual")) < 1e-3 * fabs(num(e, "stored_at_start")) + 1e-6);
    cJSON_Delete(resp);
    /* the series a page at a time */
    snprintf(args, sizeof args, "{\"world\":%d,\"body\":\"ball\",\"limit\":10}", world);
    d = call(srv, c, "rigid_series", cJSON_Parse(args), 1, &resp);
    const cJSON *vals = cJSON_GetObjectItemCaseSensitive(d, "samples");
    CHECK(cJSON_GetArraySize(vals) == 10);
    CHECK(cJSON_GetArraySize(cJSON_GetArrayItem(vals, 0)) == 16);
    /* the ball falls freely at first: z(t) = 0.3 - g t^2 / 2 */
    const cJSON *s5 = cJSON_GetArrayItem(vals, 5);
    const double t5 = cJSON_GetArrayItem(s5, 0)->valuedouble,
                 z5 = cJSON_GetArrayItem(s5, 3)->valuedouble;
    CHECK(fabs(z5 - (0.3 - 0.5 * 9.80665 * t5 * t5)) < 1e-12);
    const cJSON *next = cJSON_GetObjectItemCaseSensitive(d, "next_cursor");
    CHECK(cJSON_IsString(next));
    char more[512];
    snprintf(more, sizeof more, "{\"world\":%d,\"body\":\"ball\",\"every\":5,\"cursor\":\"%s\"}",
             world, cJSON_IsString(next) ? next->valuestring : "");
    cJSON_Delete(resp);
    d = call(srv, c, "rigid_series", cJSON_Parse(more), 1, &resp);
    CHECK(num(d, "offset") == 10.0 && num(d, "every") == 5.0 && num(d, "total") == 101.0);
    cJSON_Delete(resp);
    /* refusals */
    snprintf(args, sizeof args, "{\"world\":%d,\"body\":\"nothing\"}", world);
    call0(srv, c, "rigid_series", args, 0);
    snprintf(args, sizeof args, "{\"world\":%d,\"module\":\"nothing\"}", world);
    call0(srv, c, "rigid_report", args, 0);
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_close", args, 1);
    call0(srv, c, "rigid_report", args, 0); /* closed */
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: test_mcp_rigid OUT_DIR\n");
        return 2;
    }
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
        const int before = hem_test_failures;
        test_tools(srv, &c);
        printf("[%s] test_tools\n", hem_test_failures == before ? " OK " : "FAIL");
        mcp_server_destroy(srv);
    }
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    return TEST_EXIT();
}
