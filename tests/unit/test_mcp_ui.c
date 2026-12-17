/*
 * The MCP side of the app's UI tree (src/mcp/tools_app.c, resources.c; docs/mcp.md "The UI
 * tree"), with a stand-in for the app:
 *
 *   - app_ui_tree and app_ui_act exist only when the app hosts the server (never for the
 *     stand-alone server, whatever its transport), with their annotations: the tree is read
 *     only, an action may change anything the user could;
 *   - the arguments reach the app unchanged with op set by the tool (a caller cannot turn a
 *     read into an action), and the app's refusal comes back as a tool error;
 *   - the resource hem://ui/tree is listed and read only with the app;
 *   - subscribers (resources/subscribe, and a subscriptions/listen stream of revision
 *     2026-07-28) are seen by mcp_server_watched and told by mcp_server_notify_updated.
 *
 * usage: test_mcp_ui OUT_DIR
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

static void cap_init(Cap *c) {
    memset(c, 0, sizeof *c);
    c->ch.send = cap_send;
    hem_mutex_init(&c->lock);
    hem_cond_init(&c->cond);
    c->msgs = cJSON_CreateArray();
}

static void cap_free(Cap *c) {
    cJSON_Delete(c->msgs);
    hem_cond_destroy(&c->cond);
    hem_mutex_destroy(&c->lock);
}

static const cJSON *get(const cJSON *o, const char *k) {
    return cJSON_GetObjectItemCaseSensitive(o, k);
}

static const char *str(const cJSON *o, const char *k) {
    const cJSON *v = get(o, k);
    return cJSON_IsString(v) ? v->valuestring : "";
}

static int g_id = 10;

/* Send a request and wait for its response (caller deletes). */
static cJSON *request(McpServer *srv, Cap *c, const char *method, const char *params) {
    const int id = ++g_id;
    const size_t n = strlen(params) + strlen(method) + 128;
    char *msg = (char *)malloc(n);
    snprintf(msg, n, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"%s\",\"params\":%s}", id, method,
             params);
    mcp_server_handle(srv, msg, &c->ch);
    free(msg);
    const double end = hem_clock_seconds() + 60.0;
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    while (!found && hem_clock_seconds() < end) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = get(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id && !get(m, "method")) {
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

/* notifications/resources/updated for `uri` received so far */
static int updates(Cap *c, const char *uri) {
    int n = 0;
    hem_mutex_lock(&c->lock);
    for (cJSON *m = c->msgs->child; m; m = m->next) {
        if (strcmp(str(m, "method"), "notifications/resources/updated") == 0 &&
            strcmp(str(get(m, "params"), "uri"), uri) == 0) {
            ++n;
        }
    }
    hem_mutex_unlock(&c->lock);
    return n;
}

/* ------------------------------------------------------------------ the app, standing in */

typedef struct Fake {
    HemMutex lock;
    char last[1024]; /* the last request the app was given */
    int calls;
} Fake;

static char *fake_ui(void *user, const char *request, char *err, size_t err_size) {
    Fake *f = (Fake *)user;
    hem_mutex_lock(&f->lock);
    snprintf(f->last, sizeof f->last, "%s", request);
    f->calls++;
    hem_mutex_unlock(&f->lock);
    if (strstr(request, "\"nstale\"")) {
        snprintf(err, err_size, "no node nstale in the tree now (a stale id)");
        return NULL;
    }
    const char *answer = "{\"revision\":3,\"window\":\"main\",\"tree\":{\"id\":\"n1\","
                         "\"role\":\"window\",\"name\":\"HEM\"},\"shown\":1,\"total\":1}";
    char *out = (char *)malloc(strlen(answer) + 1);
    if (out) {
        memcpy(out, answer, strlen(answer) + 1);
    }
    return out;
}

static char *fake_json(void *user, char *path, size_t path_size) {
    (void)user;
    if (path_size) {
        path[0] = '\0';
    }
    return NULL;
}

static McpServer *make(Cap *c, const char *out, McpHostScene *host) {
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = out;
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    cfg.host = host;
    return mcp_server_create(&cfg, &c->ch);
}

static const cJSON *tool_in(const cJSON *list, const char *name) {
    for (const cJSON *t = get(get(list, "result"), "tools")->child; t; t = t->next) {
        if (strcmp(str(t, "name"), name) == 0) {
            return t;
        }
    }
    return NULL;
}

static int has_resource(const cJSON *list, const char *uri) {
    for (const cJSON *r = get(get(list, "result"), "resources")->child; r; r = r->next) {
        if (strcmp(str(r, "uri"), uri) == 0) {
            return 1;
        }
    }
    return 0;
}

static void test_without_app(const char *out) {
    Cap c;
    cap_init(&c);
    McpServer *srv = make(&c, out, NULL);
    CHECK(srv != NULL);
    if (srv) {
        cJSON *r = request(srv, &c, "tools/list", "{}");
        CHECK(!tool_in(r, "app_ui_tree") && !tool_in(r, "app_ui_act"));
        CHECK(tool_in(r, "scene_new") != NULL);
        cJSON_Delete(r);
        r = request(srv, &c, "resources/list", "{}");
        CHECK(!has_resource(r, "hem://ui/tree"));
        cJSON_Delete(r);
        r = request(srv, &c, "resources/read", "{\"uri\":\"hem://ui/tree\"}");
        CHECK(get(r, "error") != NULL);
        cJSON_Delete(r);
        r = request(srv, &c, "tools/call", "{\"name\":\"app_ui_tree\",\"arguments\":{}}");
        CHECK(get(r, "error") != NULL || cJSON_IsTrue(get(get(r, "result"), "isError")));
        cJSON_Delete(r);
        mcp_server_destroy(srv);
    }
    cap_free(&c);
}

static void test_with_app(const char *out) {
    Fake f;
    memset(&f, 0, sizeof f);
    hem_mutex_init(&f.lock);
    McpHostScene host;
    memset(&host, 0, sizeof host);
    host.id = "app";
    host.get_json = fake_json;
    host.ui = fake_ui;
    host.control = fake_ui; /* app_control and the tools on it: the request is kept */
    host.user = &f;
    Cap c;
    cap_init(&c);
    McpServer *srv = make(&c, out, &host);
    CHECK(srv != NULL);
    if (!srv) {
        cap_free(&c);
        hem_mutex_destroy(&f.lock);
        return;
    }
    cJSON *r = request(srv, &c, "tools/list", "{}");
    const cJSON *tree = tool_in(r, "app_ui_tree"), *act = tool_in(r, "app_ui_act");
    CHECK(tree && act);
    if (tree && act) {
        CHECK(cJSON_IsTrue(get(get(tree, "annotations"), "readOnlyHint")));
        CHECK(cJSON_IsFalse(get(get(act, "annotations"), "readOnlyHint")));
        CHECK(cJSON_IsTrue(get(get(act, "annotations"), "destructiveHint")));
        CHECK(strstr(str(tree, "description"), "changed_since") != NULL);
    }
    cJSON_Delete(r);

    /* the arguments reach the app, with op set by the tool */
    r = request(srv, &c, "tools/call",
                "{\"name\":\"app_ui_tree\",\"arguments\":{\"filter\":\"all\",\"max_nodes\":5,"
                "\"op\":\"act\",\"root\":\"simulation\"}}");
    const cJSON *res = get(r, "result");
    CHECK(!cJSON_IsTrue(get(res, "isError")));
    CHECK(get(get(res, "structuredContent"), "revision") &&
          get(get(res, "structuredContent"), "revision")->valuedouble == 3.0);
    {
        cJSON *sent = cJSON_Parse(f.last);
        CHECK(strcmp(str(sent, "op"), "tree") == 0 && strcmp(str(sent, "filter"), "all") == 0 &&
              strcmp(str(sent, "root"), "simulation") == 0);
        cJSON_Delete(sent);
    }
    cJSON_Delete(r);
    r = request(srv, &c, "tools/call",
                "{\"name\":\"app_ui_act\",\"arguments\":{\"id\":\"n2a\",\"action\":\"set_value\","
                "\"value\":\"40 dB\"}}");
    CHECK(!cJSON_IsTrue(get(get(r, "result"), "isError")));
    {
        cJSON *sent = cJSON_Parse(f.last);
        CHECK(strcmp(str(sent, "op"), "act") == 0 && strcmp(str(sent, "id"), "n2a") == 0 &&
              strcmp(str(sent, "value"), "40 dB") == 0);
        cJSON_Delete(sent);
    }
    cJSON_Delete(r);
    /* the app's refusal is the tool's error */
    r = request(srv, &c, "tools/call",
                "{\"name\":\"app_ui_act\",\"arguments\":{\"id\":\"nstale\",\"action\":\"click\"}}");
    res = get(r, "result");
    CHECK(cJSON_IsTrue(get(res, "isError")));
    {
        char *s = cJSON_PrintUnformatted(res);
        CHECK(s && strstr(s, "stale") != NULL);
        free(s);
    }
    cJSON_Delete(r);

    /* timeline_seek's loop and markers (DESIGN.md, "Timeline"): in the schema, and passed to
     * the app's timeline action unchanged */
    r = request(srv, &c, "tools/list", "{}");
    {
        const cJSON *seek = tool_in(r, "timeline_seek");
        const cJSON *props = get(get(seek, "inputSchema"), "properties");
        CHECK(seek && props);
        static const char *const keys[] = {"loop_in",    "loop_out",      "clear_loop",
                                           "add_marker", "remove_marker", "clear_markers",
                                           "marker"};
        for (size_t k = 0; props && k < sizeof keys / sizeof keys[0]; ++k) {
            CHECK(get(props, keys[k]) != NULL);
        }
        CHECK(props && cJSON_GetArraySize(get(get(props, "marker"), "enum")) == 2);
        CHECK(props && get(get(props, "loop_in"), "minimum")->valuedouble == -1.0);
        CHECK(strstr(str(seek, "description"), "timeline.markers") != NULL);
    }
    cJSON_Delete(r);
    r = request(srv, &c, "tools/call",
                "{\"name\":\"timeline_seek\",\"arguments\":{\"loop_in\":40,\"loop_out\":-1,"
                "\"add_marker\":80,\"marker\":\"next\",\"clear_markers\":false}}");
    CHECK(!cJSON_IsTrue(get(get(r, "result"), "isError")));
    {
        cJSON *sent = cJSON_Parse(f.last);
        CHECK(strcmp(str(sent, "action"), "timeline") == 0);
        CHECK(get(sent, "loop_in") && get(sent, "loop_in")->valuedouble == 40.0);
        CHECK(get(sent, "loop_out") && get(sent, "loop_out")->valuedouble == -1.0);
        CHECK(get(sent, "add_marker") && get(sent, "add_marker")->valuedouble == 80.0);
        CHECK(strcmp(str(sent, "marker"), "next") == 0);
        CHECK(cJSON_IsFalse(get(sent, "clear_markers")));
        cJSON_Delete(sent);
    }
    cJSON_Delete(r);

    /* the resource */
    r = request(srv, &c, "resources/list", "{}");
    CHECK(has_resource(r, "hem://ui/tree"));
    cJSON_Delete(r);
    r = request(srv, &c, "resources/read", "{\"uri\":\"hem://ui/tree\"}");
    const cJSON *contents = get(get(r, "result"), "contents");
    CHECK(cJSON_GetArraySize(contents) == 1 &&
          strstr(str(cJSON_GetArrayItem(contents, 0), "text"), "\"revision\":3") != NULL);
    {
        cJSON *sent = cJSON_Parse(f.last);
        CHECK(strcmp(str(sent, "op"), "tree") == 0);
        cJSON_Delete(sent);
    }
    cJSON_Delete(r);

    /* subscribers: none, then one by resources/subscribe, told of a change */
    CHECK(!mcp_server_watched(srv, "hem://ui/tree"));
    r = request(srv, &c, "initialize",
                "{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":"
                "{\"name\":\"t\",\"version\":\"1\"}}");
    cJSON_Delete(r);
    r = request(srv, &c, "resources/subscribe", "{\"uri\":\"hem://ui/tree\"}");
    CHECK(get(r, "result") != NULL);
    cJSON_Delete(r);
    CHECK(mcp_server_watched(srv, "hem://ui/tree"));
    CHECK(!mcp_server_watched(srv, "hem://ui/other"));
    mcp_server_notify_updated(srv, "hem://ui/tree");
    CHECK(updates(&c, "hem://ui/tree") == 1);
    r = request(srv, &c, "resources/unsubscribe", "{\"uri\":\"hem://ui/tree\"}");
    cJSON_Delete(r);
    CHECK(!mcp_server_watched(srv, "hem://ui/tree"));
    mcp_server_notify_updated(srv, "hem://ui/tree"); /* nobody listens: nothing sent */
    CHECK(updates(&c, "hem://ui/tree") == 1);

    /* a subscriptions/listen stream (revision 2026-07-28) watches it too */
    mcp_server_handle(srv,
                      "{\"jsonrpc\":\"2.0\",\"id\":900,\"method\":\"subscriptions/listen\","
                      "\"params\":{\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":"
                      "\"2026-07-28\",\"io.modelcontextprotocol/clientInfo\":{\"name\":\"t\","
                      "\"version\":\"1\"},\"io.modelcontextprotocol/clientCapabilities\":{}},"
                      "\"notifications\":{\"resourceSubscriptions\":[\"hem://ui/tree\"]}}}",
                      &c.ch);
    CHECK(mcp_server_watched(srv, "hem://ui/tree"));
    mcp_server_notify_updated(srv, "hem://ui/tree");
    CHECK(updates(&c, "hem://ui/tree") == 2);
    mcp_server_destroy(srv);
    cap_free(&c);
    hem_mutex_destroy(&f.lock);
}

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : "mcp-ui-out";
    test_without_app(out);
    test_with_app(out);
    return TEST_EXIT();
}
