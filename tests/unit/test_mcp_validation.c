/*
 * MCP validation tools (src/mcp/tools_validation.c), in memory: validation_list (cases with
 * their standards and editions, filtered by group), validation_run on the thermodynamic cases
 * at the quick level with a report written to a folder, and refusals.
 *
 * usage: test_mcp_validation OUT_DIR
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

static void test_tools(McpServer *srv, Cap *c, const char *out) {
    cJSON *resp = NULL;
    const cJSON *d = call(srv, c, "validation_list", NULL, 1, &resp);
    const cJSON *cases = cJSON_GetObjectItemCaseSensitive(d, "cases");
    const cJSON *stds = cJSON_GetObjectItemCaseSensitive(d, "standards");
    CHECK(cJSON_GetArraySize(cases) >= 4 && cJSON_GetArraySize(stds) >= 10);
    int found = 0;
    for (const cJSON *k = cases ? cases->child : NULL; k; k = k->next) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(k, "id");
        const cJSON *st = cJSON_GetObjectItemCaseSensitive(k, "standard");
        if (cJSON_IsString(id) && strcmp(id->valuestring, "thermo.if97") == 0) {
            found = cJSON_IsString(st) && strstr(st->valuestring, "R7-97(2012)") != NULL;
        }
    }
    CHECK(found);
    cJSON_Delete(resp);
    d = call(srv, c, "validation_list", cJSON_Parse("{\"case\":\"thermo.\"}"), 1, &resp);
    cases = cJSON_GetObjectItemCaseSensitive(d, "cases");
    CHECK(cJSON_GetArraySize(cases) == 4);
    cJSON_Delete(resp);
    /* the thermodynamic cases, with the report */
    d = call(srv, c, "validation_run",
             cJSON_Parse("{\"case\":\"thermo.\",\"level\":\"quick\",\"report_dir\":"
                         "\"vv\"}"),
             1, &resp);
    const cJSON *sum = cJSON_GetObjectItemCaseSensitive(d, "summary");
    CHECK(num(sum, "cases") == 4 && num(sum, "passed") == 4);
    const cJSON *first = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "cases"), 0);
    const cJSON *checks = cJSON_GetObjectItemCaseSensitive(first, "checks");
    CHECK(cJSON_GetArraySize(checks) > 10);
    char path[1024];
    snprintf(path, sizeof path, "%s/vv/report.json", out);
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (f) {
        fclose(f);
    }
    printf("  validation_run: %g of %g thermodynamic cases passed; report in %s\n",
           num(sum, "passed"), num(sum, "cases"), path);
    cJSON_Delete(resp);
    /* refusals */
    call0(srv, c, "validation_run", "{\"case\":\"no.such\"}", 0);
    call0(srv, c, "validation_run", "{\"case\":\"thermo.if97\",\"level\":\"huge\"}", 0);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: test_mcp_validation OUT_DIR\n");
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
        test_tools(srv, &c, argv[1]);
        printf("[%s] test_tools\n", hem_test_failures == before ? " OK " : "FAIL");
        mcp_server_destroy(srv);
    }
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    return TEST_EXIT();
}
