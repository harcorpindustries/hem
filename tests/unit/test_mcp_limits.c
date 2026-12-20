/*
 * MCP server limits, paging and subscriptions (src/mcp/limits.c, server.c):
 *   - limits by name, defaults, bad values; reported in the initialize capabilities with no rate
 *     limit
 *   - tools/list and world_field_read paged with cursors: every item arrives, none twice
 *   - resources/subscribe: a scene edit and a world step send notifications/resources/updated;
 *     unsubscribe stops them; hem://world/{id} reads
 *   - a configured cap (max_worlds) is enforced
 *
 * usage: test_mcp_limits OUT_DIR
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

static cJSON *request(McpServer *srv, Cap *c, const char *method, cJSON *params) {
    const int id = ++g_id;
    cJSON *msg = cJSON_CreateObject();
    cJSON_AddStringToObject(msg, "jsonrpc", "2.0");
    cJSON_AddNumberToObject(msg, "id", id);
    cJSON_AddStringToObject(msg, "method", method);
    if (params) {
        cJSON_AddItemToObject(msg, "params", params);
    }
    char *text = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    mcp_server_handle(srv, text, &c->ch);
    free(text);
    const double end = hem_clock_seconds() + 300.0;
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    while (!found && hem_clock_seconds() < end) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id &&
                !cJSON_GetObjectItemCaseSensitive(m, "method")) {
                found = cJSON_DetachItemViaPointer(c->msgs, m);
                break;
            }
        }
        if (!found) {
            hem_cond_wait(&c->cond, &c->lock, 200);
        }
    }
    hem_mutex_unlock(&c->lock);
    CHECK(found != NULL);
    return found;
}

static const cJSON *result(const cJSON *r) {
    return cJSON_GetObjectItemCaseSensitive(r, "result");
}

/* tools/call: structuredContent, response in *resp */
static const cJSON *tool(McpServer *srv, Cap *c, const char *name, const char *args, int ok,
                         cJSON **resp) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "name", name);
    cJSON_AddItemToObject(p, "arguments", cJSON_Parse(args));
    *resp = request(srv, c, "tools/call", p);
    const cJSON *res = result(*resp);
    const int err = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
    if (err == ok) {
        char *s = cJSON_PrintUnformatted(*resp);
        fprintf(stderr, "tool %s: %.600s\n", name, s ? s : "");
        free(s);
    }
    CHECK(err != ok);
    return cJSON_GetObjectItemCaseSensitive(res, "structuredContent");
}

/* notifications/resources/updated for uri received so far */
static int updates(Cap *c, const char *uri) {
    int n = 0;
    hem_mutex_lock(&c->lock);
    for (cJSON *m = c->msgs->child; m; m = m->next) {
        const cJSON *meth = cJSON_GetObjectItemCaseSensitive(m, "method");
        const cJSON *u =
            cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(m, "params"), "uri");
        n += cJSON_IsString(meth) &&
             strcmp(meth->valuestring, "notifications/resources/updated") == 0 &&
             cJSON_IsString(u) && strcmp(u->valuestring, uri) == 0;
    }
    hem_mutex_unlock(&c->lock);
    return n;
}

static void test_limits_api(void) {
    McpLimits l;
    memset(&l, 0, sizeof l);
    mcp_limits_resolve(&l);
    CHECK(l.max_calls == 256 && l.page_size == 100000 && l.http_max_body == (256LL << 20));
    char err[256];
    CHECK(mcp_limits_set(&l, "max-calls", "1000", err, sizeof err) == 0 && l.max_calls == 1000);
    CHECK(mcp_limits_set(&l, "max_windows", "1e12", err, sizeof err) == 0 &&
          l.max_windows == 1000000000000LL);
    CHECK(mcp_limits_set(&l, "http-read-timeout-s", "5", err, sizeof err) == 0 &&
          l.http_read_timeout_s == 5);
    CHECK(mcp_limits_set(&l, "max-calls", "0", err, sizeof err) != 0);
    CHECK(mcp_limits_set(&l, "max-calls", "2.5", err, sizeof err) != 0);
    CHECK(mcp_limits_set(&l, "max-calls", "many", err, sizeof err) != 0);
    CHECK(mcp_limits_set(&l, "max-coffee", "1", err, sizeof err) != 0);
    int n = 0;
    while (mcp_limit_names[n]) {
        McpLimits t;
        memset(&t, 0, sizeof t);
        CHECK(mcp_limits_set(&t, mcp_limit_names[n], "7", err, sizeof err) == 0);
        ++n;
    }
    CHECK(n == 12);
    /* the undo history's budget, in bytes (docs/mcp.md) */
    CHECK(l.max_history == 256LL << 20);
    CHECK(mcp_limits_set(&l, "max-history", "16777216", err, sizeof err) == 0 &&
          l.max_history == 16777216LL);
}

static const char *k_scene =
    "{\"schema_version\":2,\"domain\":{\"min\":0,\"max\":1,\"cell\":0.25},\"time\":{\"steps\":1},"
    "\"world\":{\"window\":0.1},"
    "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":1,\"cell\":0.25}],"
    "\"physics\":[{\"name\":\"a\",\"kind\":\"source\",\"region\":\"r\"},"
    "{\"name\":\"b\",\"kind\":\"relaxation\",\"region\":\"r\"}],"
    "\"couplings\":[{\"from\":\"a.q\",\"to\":\"b.source\"}]}";

static void test_server(const char *out) {
    Cap c;
    memset(&c, 0, sizeof c);
    c.ch.send = cap_send;
    hem_mutex_init(&c.lock);
    hem_cond_init(&c.cond);
    c.msgs = cJSON_CreateArray();
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = out;
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    cfg.limits.page_size = 5;
    cfg.limits.max_worlds = 2;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    CHECK(srv != NULL);
    if (!srv) {
        return;
    }
    /* capabilities */
    cJSON *r = request(srv, &c, "initialize",
                       cJSON_Parse("{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
                                   "\"clientInfo\":{\"name\":\"t\",\"version\":\"1\"}}"));
    const cJSON *caps = cJSON_GetObjectItemCaseSensitive(result(r), "capabilities");
    const cJSON *hem = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(caps, "experimental"), "hem");
    const cJSON *lim = cJSON_GetObjectItemCaseSensitive(hem, "limits");
    CHECK(cJSON_GetObjectItemCaseSensitive(lim, "page_size")->valuedouble == 5.0);
    CHECK(cJSON_GetObjectItemCaseSensitive(lim, "max_calls")->valuedouble == 256.0);
    CHECK(strcmp(cJSON_GetObjectItemCaseSensitive(hem, "rate_limit")->valuestring, "none") == 0);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(caps, "resources"), "subscribe")));
    cJSON_Delete(r);
    /* tools/list in pages of 5 */
    int total = 0, pages = 0;
    char cursor[32] = "";
    cJSON *names = cJSON_CreateArray();
    do {
        cJSON *p = cJSON_CreateObject();
        if (cursor[0]) {
            cJSON_AddStringToObject(p, "cursor", cursor);
        }
        r = request(srv, &c, "tools/list", p);
        const cJSON *tools = cJSON_GetObjectItemCaseSensitive(result(r), "tools");
        CHECK(cJSON_GetArraySize(tools) <= 5);
        const cJSON *t;
        cJSON_ArrayForEach(t, tools) {
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive(t, "name");
            for (const cJSON *o = names->child; o; o = o->next) {
                CHECK(strcmp(o->valuestring, nm->valuestring) != 0); /* none twice */
            }
            cJSON_AddItemToArray(names, cJSON_CreateString(nm->valuestring));
            ++total;
        }
        const cJSON *next = cJSON_GetObjectItemCaseSensitive(result(r), "nextCursor");
        snprintf(cursor, sizeof cursor, "%s", cJSON_IsString(next) ? next->valuestring : "");
        cJSON_Delete(r);
        ++pages;
    } while (cursor[0] && pages < 100);
    printf("  %d tools in %d pages\n", total, pages);
    CHECK(total >= 40 && pages == (total + 4) / 5);
    cJSON_Delete(names);
    /* subscriptions: a scene edit notifies */
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "w");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_scene));
    char *as = cJSON_PrintUnformatted(a);
    cJSON_Delete(a);
    tool(srv, &c, "scene_open", as, 1, &r);
    free(as);
    cJSON_Delete(r);
    r = request(srv, &c, "resources/subscribe", cJSON_Parse("{\"uri\":\"hem://scene/w\"}"));
    CHECK(result(r) != NULL);
    cJSON_Delete(r);
    tool(srv, &c, "scene_patch", "{\"patch\":{\"name\":\"renamed\"}}", 1, &r);
    cJSON_Delete(r);
    CHECK(updates(&c, "hem://scene/w") == 1);
    r = request(srv, &c, "resources/unsubscribe", cJSON_Parse("{\"uri\":\"hem://scene/w\"}"));
    cJSON_Delete(r);
    tool(srv, &c, "scene_patch", "{\"patch\":{\"name\":\"again\"}}", 1, &r);
    cJSON_Delete(r);
    CHECK(updates(&c, "hem://scene/w") == 1);
    /* worlds: a step notifies, the resource reads, values page without gaps */
    const cJSON *d = tool(srv, &c, "world_open", "{}", 1, &r);
    const int wid = (int)cJSON_GetObjectItemCaseSensitive(d, "world")->valuedouble;
    cJSON_Delete(r);
    char uri[64];
    snprintf(uri, sizeof uri, "hem://world/%d", wid);
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "uri", uri);
    r = request(srv, &c, "resources/subscribe", p);
    cJSON_Delete(r);
    tool(srv, &c, "world_step", "{\"windows\":3}", 1, &r);
    cJSON_Delete(r);
    CHECK(updates(&c, uri) == 1);
    p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "uri", uri);
    r = request(srv, &c, "resources/read", p);
    const cJSON *contents = cJSON_GetObjectItemCaseSensitive(result(r), "contents");
    const cJSON *text = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(contents, 0), "text");
    CHECK(cJSON_IsString(text) && strstr(text->valuestring, "\"time\"") != NULL);
    cJSON_Delete(r);
    int got = 0, rounds = 0;
    double totalv = -1;
    char cur[32] = "";
    do {
        char args[128];
        snprintf(args, sizeof args, "{\"field\":\"b.u\",\"limit\":3%s%s%s}",
                 cur[0] ? ",\"cursor\":\"" : "", cur, cur[0] ? "\"" : "");
        d = tool(srv, &c, "world_field_read", args, 1, &r);
        const cJSON *vals = cJSON_GetObjectItemCaseSensitive(d, "values");
        CHECK(cJSON_GetArraySize(vals) <= 3);
        CHECK((int)cJSON_GetObjectItemCaseSensitive(d, "offset")->valuedouble == got);
        got += cJSON_GetArraySize(vals);
        totalv = cJSON_GetObjectItemCaseSensitive(d, "total")->valuedouble;
        const cJSON *next = cJSON_GetObjectItemCaseSensitive(d, "next_cursor");
        snprintf(cur, sizeof cur, "%s", cJSON_IsString(next) ? next->valuestring : "");
        cJSON_Delete(r);
        ++rounds;
    } while (cur[0] && rounds < 1000);
    CHECK(got == (int)totalv && totalv == 64.0);
    /* the configured cap: two worlds */
    tool(srv, &c, "world_open", "{}", 1, &r);
    cJSON_Delete(r);
    tool(srv, &c, "world_open", "{}", 0, &r);
    cJSON_Delete(r);
    r = request(srv, &c, "resources/subscribe", cJSON_Parse("{\"uri\":3}"));
    CHECK(cJSON_GetObjectItemCaseSensitive(r, "error") != NULL);
    cJSON_Delete(r);
    mcp_server_destroy(srv);
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
}

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : ".";
    RUN_TEST(test_limits_api);
    {
        const int before = hem_test_failures;
        test_server(out);
        printf("[%s] test_server\n", hem_test_failures == before ? " OK " : "FAIL");
    }
    return TEST_EXIT();
}
