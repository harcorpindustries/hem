/*
 * MCP document tools (src/mcp/tools_doc.c): every edit tool makes an undo step through the
 * operators; undo / redo restore the stored scene exactly; batches are all or nothing; any
 * property can be read and set by path, checked against its option.
 *
 * usage: test_mcp_doc OUT_DIR
 */
#include "hem_test.h"

#include <cJSON.h>
#include <stdlib.h>
#include <string.h>

#include "mcp/mcp.h"
#include "platform/thread.h"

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

/* the stored scene as text (caller frees) */
static char *stored(McpServer *srv, Cap *c) {
    cJSON *r = call(srv, c, "scene_get", "{}", 1);
    char *s = cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(data(r), "json"));
    cJSON_Delete(r);
    return s;
}

static void test_all(McpServer *srv, Cap *c) {
    cJSON *r = call(srv, c, "scene_new", "{\"id\":\"d\",\"size\":0.1,\"steps\":10}", 1);
    cJSON_Delete(r);
    char *s0 = stored(srv, c);
    /* every edit tool is an undo step */
    r = call(srv, c, "item_add",
             "{\"list\":\"materials\",\"item\":{\"name\":\"glass\",\"eps_r\":4}}", 1);
    cJSON_Delete(r);
    char *s1 = stored(srv, c);
    r = call(srv, c, "material_physics",
             "{\"material\":\"glass\",\"set\":{\"thermal\":{\"conductivity\":1.4}}}", 1);
    cJSON_Delete(r);
    char *s2 = stored(srv, c);
    r = call(srv, c, "prop_set", "{\"path\":\"materials/glass/eps_r\",\"value\":6}", 1);
    cJSON_Delete(r);
    char *s3 = stored(srv, c);
    r = call(srv, c, "history", "{}", 1);
    const cJSON *h = cJSON_GetObjectItemCaseSensitive(data(r), "history");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(h, "steps")) == 3);
    cJSON_Delete(r);
    /* undo one by one, exactly back */
    r = call(srv, c, "undo", "{}", 1);
    cJSON_Delete(r);
    char *u = stored(srv, c);
    CHECK(strcmp(u, s2) == 0);
    free(u);
    r = call(srv, c, "undo", "{\"steps\":2}", 1);
    cJSON_Delete(r);
    u = stored(srv, c);
    CHECK(strcmp(u, s0) == 0);
    free(u);
    r = call(srv, c, "undo", "{}", 0); /* nothing left */
    cJSON_Delete(r);
    r = call(srv, c, "redo", "{\"steps\":3}", 1);
    cJSON_Delete(r);
    u = stored(srv, c);
    CHECK(strcmp(u, s3) == 0);
    free(u);
    r = call(srv, c, "redo", "{}", 0);
    cJSON_Delete(r);
    /* a batch: all or nothing, one step */
    r = call(srv, c, "batch",
             "{\"calls\":[{\"op\":\"item.add\",\"params\":{\"list\":\"materials\",\"item\":{"
             "\"name\":\"a\",\"eps_r\":2}}},{\"op\":\"property.set\",\"params\":{\"path\":"
             "\"materials/a/thermal/emissivity\",\"value\":7}}]}",
             0);
    CHECK(
        strstr(cJSON_GetObjectItemCaseSensitive(
                   cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(
                                          cJSON_GetObjectItemCaseSensitive(r, "result"), "content"),
                                      0),
                   "text")
                   ->valuestring,
               "nothing was changed") != NULL);
    cJSON_Delete(r);
    u = stored(srv, c);
    CHECK(strcmp(u, s3) == 0);
    free(u);
    /* the loader refusing the result is all-or-nothing too: an object of a missing material */
    r = call(srv, c, "batch",
             "{\"calls\":[{\"op\":\"item.add\",\"params\":{\"list\":\"objects\",\"item\":{"
             "\"type\":\"sphere\",\"material\":\"unobtainium\",\"center\":[0,0,0],\"radius\":"
             "0.01}}}]}",
             0);
    cJSON_Delete(r);
    u = stored(srv, c);
    CHECK(strcmp(u, s3) == 0);
    free(u);
    r = call(srv, c, "batch",
             "{\"label\":\"two materials\",\"calls\":[{\"op\":\"item.add\",\"params\":{\"list\":"
             "\"materials\",\"item\":{\"name\":\"a\",\"eps_r\":2}}},{\"op\":\"item.add\","
             "\"params\":{\"list\":\"materials\",\"item\":{\"name\":\"b\",\"eps_r\":3}}}]}",
             1);
    CHECK(cJSON_GetObjectItemCaseSensitive(data(r), "operations")->valuedouble == 2.0);
    cJSON_Delete(r);
    r = call(srv, c, "undo", "{}", 1);
    const cJSON *und = cJSON_GetObjectItemCaseSensitive(data(r), "undone");
    CHECK(strcmp(cJSON_GetArrayItem(und, 0)->valuestring, "two materials") == 0);
    cJSON_Delete(r);
    u = stored(srv, c);
    CHECK(strcmp(u, s3) == 0);
    free(u);
    /* properties by path, with their option */
    r = call(srv, c, "prop_get", "{\"path\":\"materials/glass/thermal/conductivity\"}", 1);
    CHECK(cJSON_GetObjectItemCaseSensitive(data(r), "value")->valuedouble == 1.4);
    const cJSON *opt = cJSON_GetObjectItemCaseSensitive(data(r), "option");
    CHECK(opt &&
          strcmp(cJSON_GetObjectItemCaseSensitive(opt, "unit")->valuestring, "W/(m K)") == 0);
    cJSON_Delete(r);
    r = call(srv, c, "prop_get", "{\"path\":\"materials/zinc\"}", 0);
    cJSON_Delete(r);
    r = call(srv, c, "prop_set", "{\"path\":\"materials/glass/thermal/emissivity\",\"value\":5}",
             0);
    cJSON_Delete(r);
    r = call(srv, c, "prop_set",
             "{\"path\":\"materials/glass/thermal/conductivity\",\"value\":null}",
             1); /* removes it */
    cJSON_Delete(r);
    r = call(srv, c, "prop_get", "{\"path\":\"materials/glass/thermal/conductivity\"}", 0);
    cJSON_Delete(r);
    /* operators listed with their parameter schemas, callable by name */
    r = call(srv, c, "op_list", "{}", 1);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(data(r), "operators")) >= 8);
    cJSON_Delete(r);
    r = call(srv, c, "op_call", "{\"op\":\"scene.patch\",\"params\":{\"patch\":{\"name\":\"z\"}}}",
             1);
    cJSON_Delete(r);
    r = call(srv, c, "op_call", "{\"op\":\"teleport\"}", 0);
    cJSON_Delete(r);
    /* a new edit after an undo drops the redo */
    r = call(srv, c, "undo", "{}", 1);
    cJSON_Delete(r);
    r = call(srv, c, "scene_patch", "{\"patch\":{\"name\":\"y\"}}", 1);
    cJSON_Delete(r);
    r = call(srv, c, "redo", "{}", 0);
    cJSON_Delete(r);
    free(s0);
    free(s1);
    free(s2);
    free(s3);
}

int main(int argc, char **argv) {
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
        test_all(srv, &c);
        printf("[%s] test_all\n", hem_test_failures == before ? " OK " : "FAIL");
        mcp_server_destroy(srv);
    }
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    return TEST_EXIT();
}
