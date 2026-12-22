/*
 * JSON-RPC 2.0 and MCP: tools, resources, prompts, logging, progress, cancellation and
 * subscriptions. Tool calls run on their own threads.
 *
 * Two eras of the protocol are served side by side, request by request:
 *   - revision 2026-07-28 and later ("modern"): every request carries its protocol version,
 *     client capabilities and (optionally) log level in _meta; server/discover describes the
 *     server; subscriptions/listen opens a stream of change notifications; every result
 *     carries resultType and the server's identity.
 *   - revisions 2025-11-25 and earlier: an initialize handshake, ping, logging/setLevel and
 *     resources/subscribe, answered exactly as before.
 */
#include "mcp/internal.h"
#include "schema/options.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const mcp_modern_versions[] = {"2026-07-28", NULL};
const char *const mcp_handshake_versions[] = {"2025-11-25", "2025-06-18", "2025-03-26",
                                              "2024-11-05", NULL};
const char *const mcp_protocol_versions[] = {"2026-07-28", "2025-11-25", "2025-06-18",
                                             "2025-03-26", "2024-11-05", NULL};

enum {
    RPC_PARSE_ERROR = -32700,
    RPC_INVALID_REQUEST = -32600,
    RPC_METHOD_NOT_FOUND = -32601,
    RPC_INVALID_PARAMS = -32602,
    RPC_INTERNAL_ERROR = -32603,
    MCP_UNSUPPORTED_VERSION = -32022 /* revision 2026-07-28 */
};

/* _meta keys of revision 2026-07-28 */
#define META_VERSION "io.modelcontextprotocol/protocolVersion"
#define META_CAPS    "io.modelcontextprotocol/clientCapabilities"
#define META_LOG     "io.modelcontextprotocol/logLevel"
#define META_SERVER  "io.modelcontextprotocol/serverInfo"
#define META_SUB     "io.modelcontextprotocol/subscriptionId"

/* how long a client may keep a list or read result (ttlMs of revision 2026-07-28) */
#define TTL_STATIC_MS 3600000.0 /* tools, prompts, templates: fixed while the server runs */
#define TTL_LIVE_MS   0.0       /* open scenes, jobs and files change at any time */

/* What a request asked for: its era and, for a modern request, its log level. */
typedef struct Rq {
    int modern;
    int log_level; /* rank in k_levels, or -1 */
} Rq;

static const Rq k_legacy = {0, -1};

/* the call whose tool is running on this thread (per-request log messages) */
#if defined(_MSC_VER)
static __declspec(thread) McpCall *t_call;
#else
static _Thread_local McpCall *t_call;
#endif

static const char k_instructions[] =
    "HEM is a GPU 3D FDTD electromagnetic simulator. Typical flow: scene_open (an example, a "
    "file or JSON) or scene_new; edit with scene_patch and item_add / item_update / "
    "item_remove; scene_check for advice before running; run (returns a job); then read "
    "results from the job: probes, field_slice (a picture), field_at, monitor, far_field, "
    "sparams, export. The scene format is the resource hem://docs/scene-format; read it "
    "before writing scenes. Units are SI (metres, seconds, hertz). Long runs report progress "
    "and can be cancelled; run with wait=false to keep working while a job runs.";

/* ------------------------------------------------------------------ sending */

/* One message at a time per server: requests, jobs and notifications send from their own
 * threads (srv->send_lock, made and freed with the server). */
void mcp_send_json(McpServer *srv, McpChannel *ch, cJSON *msg) {
    char *text = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    if (!text || !ch) {
        free(text);
        return;
    }
    hem_mutex_lock(&srv->send_lock);
    ch->send(ch, text);
    hem_mutex_unlock(&srv->send_lock);
    free(text);
}

static cJSON *message(void) {
    cJSON *m = cJSON_CreateObject();
    cJSON_AddStringToObject(m, "jsonrpc", "2.0");
    return m;
}

static void respond(McpServer *srv, McpChannel *ch, const cJSON *id, cJSON *result) {
    cJSON *m = message();
    cJSON_AddItemToObject(m, "id", id ? cJSON_Duplicate(id, 1) : cJSON_CreateNull());
    cJSON_AddItemToObject(m, "result", result);
    mcp_send_json(srv, ch, m);
}

/* An error response; takes `data` (may be NULL). */
static cJSON *error_message(const cJSON *id, int code, const char *text, cJSON *data) {
    cJSON *m = message();
    cJSON_AddItemToObject(m, "id", id ? cJSON_Duplicate(id, 1) : cJSON_CreateNull());
    cJSON *e = cJSON_AddObjectToObject(m, "error");
    cJSON_AddNumberToObject(e, "code", code);
    cJSON_AddStringToObject(e, "message", text);
    if (data) {
        cJSON_AddItemToObject(e, "data", data);
    }
    return m;
}

static void respond_error(McpServer *srv, McpChannel *ch, const cJSON *id, int code,
                          const char *text) {
    mcp_send_json(srv, ch, error_message(id, code, text, NULL));
}

static void server_info(cJSON *parent, const char *key) {
    cJSON *si = cJSON_AddObjectToObject(parent, key);
    cJSON_AddStringToObject(si, "name", "hem");
    cJSON_AddStringToObject(si, "title", "HEM by Harcorp Industries");
    cJSON_AddStringToObject(si, "websiteUrl", "https://harcorp.ai");
    cJSON_AddStringToObject(si, "version", hem_version_string());
}

/* A modern result says it is complete and who answered (revision 2026-07-28). */
static void decorate(cJSON *res, const Rq *rq) {
    if (!rq || !rq->modern || !cJSON_IsObject(res)) {
        return;
    }
    cJSON_DeleteItemFromObjectCaseSensitive(res, "resultType");
    cJSON_AddStringToObject(res, "resultType", "complete");
    cJSON *meta = cJSON_GetObjectItemCaseSensitive(res, "_meta");
    if (!cJSON_IsObject(meta)) {
        cJSON_DeleteItemFromObjectCaseSensitive(res, "_meta");
        meta = cJSON_AddObjectToObject(res, "_meta");
    }
    server_info(meta, META_SERVER);
}

/* ttlMs and cacheScope of a cacheable modern result. The server is local and behind a token,
 * so nothing it says is for shared caches. */
static cJSON *cacheable(cJSON *res, const Rq *rq, double ttl_ms) {
    if (rq->modern && res) {
        cJSON_AddNumberToObject(res, "ttlMs", ttl_ms);
        cJSON_AddStringToObject(res, "cacheScope", "private");
    }
    return res;
}

static void reply(McpServer *srv, McpChannel *ch, const cJSON *id, cJSON *result, const Rq *rq) {
    decorate(result, rq);
    respond(srv, ch, id, result);
}

static void notify(McpServer *srv, McpChannel *ch, const char *method, cJSON *params) {
    cJSON *m = message();
    cJSON_AddStringToObject(m, "method", method);
    cJSON_AddItemToObject(m, "params", params);
    mcp_send_json(srv, ch, m);
}

void mcp_progress(McpCall *c, double progress, double total, const char *text) {
    if (!c->progress_token || c->cancelled) {
        return;
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddItemToObject(p, "progressToken", cJSON_Duplicate(c->progress_token, 1));
    cJSON_AddNumberToObject(p, "progress", progress);
    if (total > 0.0) {
        cJSON_AddNumberToObject(p, "total", total);
    }
    if (text) {
        cJSON_AddStringToObject(p, "message", text);
    }
    notify(c->srv, c->ch, "notifications/progress", p);
}

/* ------------------------------------------------------------------ logging */

static const char *const k_levels[] = {"debug", "info",     "notice", "warning",
                                       "error", "critical", "alert",  "emergency"};

static int level_rank(HemLogLevel l) {
    switch (l) {
    case HEM_LOG_DEBUG:
        return 0;
    case HEM_LOG_INFO:
        return 1;
    case HEM_LOG_WARN:
        return 3;
    case HEM_LOG_FAIL:
        return 4;
    }
    return 1;
}

static cJSON *log_params(HemLogLevel level, const char *text) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "level", k_levels[level_rank(level)]);
    cJSON_AddStringToObject(p, "logger", "hem");
    cJSON_AddStringToObject(p, "data", text);
    return p;
}

static int level_index(const cJSON *lv) {
    for (int i = 0; cJSON_IsString(lv) && i < 8; ++i) {
        if (strcmp(lv->valuestring, k_levels[i]) == 0) {
            return i;
        }
    }
    return -1;
}

void mcp_log_to_client(McpServer *srv, HemLogLevel level, const char *text) {
    /* revision 2026-07-28: messages go only to a request that asked for them with a log
     * level, on that request's own stream (logged on the thread running its tool) */
    McpCall *call = t_call;
    if (call && call->srv == srv && call->log_level >= 0 && !call->cancelled &&
        level_rank(level) >= call->log_level) {
        notify(srv, call->ch, "notifications/message", log_params(level, text));
    }
    /* earlier revisions: after the handshake, to the server's own channel */
    if (!srv->def || !srv->initialized || srv->log_level < 0 ||
        level_rank(level) < srv->log_level) {
        return;
    }
    notify(srv, srv->def, "notifications/message", log_params(level, text));
}

static void log_sink(HemLogLevel level, double t, const char *text, void *user) {
    (void)t;
    mcp_log_to_client((McpServer *)user, level, text);
}

/* ------------------------------------------------------------------ tools */

typedef struct ToolGroup {
    const McpTool *tools;
    const int *count;
} ToolGroup;

static const ToolGroup k_groups[] = {
    {mcp_tools_scene, &mcp_tools_scene_count},
    {mcp_tools_run, &mcp_tools_run_count},
    {mcp_tools_results, &mcp_tools_results_count},
    {mcp_tools_particles, &mcp_tools_particles_count},
    {mcp_tools_world, &mcp_tools_world_count},
    {mcp_tools_couplings, &mcp_tools_couplings_count},
    {mcp_tools_validity, &mcp_tools_validity_count},
    {mcp_tools_project, &mcp_tools_project_count},
    {mcp_tools_acoustics, &mcp_tools_acoustics_count},
    {mcp_tools_fluid, &mcp_tools_fluid_count},
    {mcp_tools_struct, &mcp_tools_struct_count},
    {mcp_tools_rigid, &mcp_tools_rigid_count},
    {mcp_tools_lagrangian, &mcp_tools_lagrangian_count},
    {mcp_tools_doc, &mcp_tools_doc_count},
    {mcp_tools_design, &mcp_tools_design_count},
    {mcp_tools_validation, &mcp_tools_validation_count},
    {mcp_tools_app, &mcp_tools_app_count},
};

cJSON *mcp_tool_schema(const McpTool *t) {
    /* "@<set>|<extra properties>": the option set's JSON Schema, with the tool's own extra
     * properties (written with single quotes) added; otherwise the schema as written */
    const char *src = t->input_schema;
    const char *extra = NULL;
    cJSON *schema = NULL;
    if (src[0] == '@') {
        char id[96];
        const char *bar = strchr(src, '|');
        const size_t n = bar ? (size_t)(bar - src - 1) : strlen(src + 1);
        if (n >= sizeof id) {
            return NULL;
        }
        memcpy(id, src + 1, n);
        id[n] = '\0';
        const HemOptionSet *set = hem_option_set_find(id);
        schema = set ? hem_option_set_json_schema(set) : NULL;
        extra = bar ? bar + 1 : NULL;
        if (!schema || !extra) {
            return schema;
        }
        src = extra;
    }
    char *text = (char *)malloc(strlen(src) + 1);
    cJSON *parsed = NULL;
    if (text) {
        memcpy(text, src, strlen(src) + 1);
        for (char *q = text; *q; ++q) {
            if (*q == '\'') {
                *q = '"';
            }
        }
        parsed = cJSON_Parse(text);
        free(text);
    }
    if (!schema) {
        return parsed;
    }
    cJSON *props = cJSON_GetObjectItemCaseSensitive(schema, "properties");
    if (!props) {
        props = cJSON_AddObjectToObject(schema, "properties");
    }
    for (cJSON *it = parsed ? parsed->child : NULL; it && props;) {
        cJSON *next = it->next;
        cJSON_AddItemToObject(props, it->string, cJSON_DetachItemViaPointer(parsed, it));
        it = next;
    }
    cJSON_Delete(parsed);
    return schema;
}

static const McpTool *find_tool(const McpServer *srv, const char *name) {
    for (size_t g = 0; g < sizeof k_groups / sizeof k_groups[0]; ++g) {
        for (int i = 0; i < *k_groups[g].count; ++i) {
            const McpTool *t = &k_groups[g].tools[i];
            if ((t->hints & MCP_HOST_ONLY) && !srv->has_host) {
                continue;
            }
            if (strcmp(t->name, name) == 0) {
                return &k_groups[g].tools[i];
            }
        }
    }
    return NULL;
}

/* Tools in a fixed order (the groups, then each group's table), so a client can cache them. */
static cJSON *tools_list(const McpServer *srv, const cJSON *params) {
    cJSON *res = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(res, "tools");
    /* paged by the cursor of the last answer (an offset), page_size tools at a time */
    long long from = 0, at = 0;
    const cJSON *cur = cJSON_GetObjectItemCaseSensitive(params, "cursor");
    if (cJSON_IsString(cur)) {
        from = strtoll(cur->valuestring, NULL, 10);
    }
    for (size_t g = 0; g < sizeof k_groups / sizeof k_groups[0]; ++g) {
        for (int i = 0; i < *k_groups[g].count; ++i) {
            const McpTool *t = &k_groups[g].tools[i];
            if ((t->hints & MCP_HOST_ONLY) && !srv->has_host) {
                continue;
            }
            const long long index = at++;
            if (index < from) {
                continue;
            }
            if (index >= from + srv->limits.page_size) {
                char buf[32];
                snprintf(buf, sizeof buf, "%lld", index);
                cJSON_DeleteItemFromObjectCaseSensitive(res, "nextCursor");
                cJSON_AddStringToObject(res, "nextCursor", buf);
                return res;
            }
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", t->name);
            cJSON_AddStringToObject(o, "title", t->title);
            cJSON_AddStringToObject(o, "description", t->description);
            cJSON *schema = mcp_tool_schema(t);
            if (!schema) {
                HEM_FAIL("mcp: bad input schema for tool %s", t->name);
                schema = cJSON_Parse("{\"type\":\"object\"}");
            }
            cJSON_AddItemToObject(o, "inputSchema", schema);
            cJSON *ann = cJSON_AddObjectToObject(o, "annotations");
            cJSON_AddStringToObject(ann, "title", t->title);
            cJSON_AddBoolToObject(ann, "readOnlyHint", (t->hints & MCP_READ_ONLY) != 0);
            cJSON_AddBoolToObject(ann, "destructiveHint", (t->hints & MCP_DESTRUCTIVE) != 0);
            cJSON_AddBoolToObject(ann, "idempotentHint", (t->hints & MCP_IDEMPOTENT) != 0);
            cJSON_AddBoolToObject(ann, "openWorldHint", 0);
            cJSON_AddItemToArray(arr, o);
        }
    }
    return res;
}

static void call_unlink(McpServer *srv, McpCall *c) {
    hem_mutex_lock(&srv->lock);
    for (McpCall **p = &srv->calls; *p; p = &(*p)->next) {
        if (*p == c) {
            *p = c->next;
            break;
        }
    }
    srv->n_calls--;
    srv->threads--;
    hem_cond_broadcast(&srv->cond);
    hem_mutex_unlock(&srv->lock);
}

static void call_thread(void *arg) {
    McpCall *c = (McpCall *)arg;
    McpServer *srv = c->srv;
    const McpTool *t = find_tool(srv, c->tool);
    McpResult r;
    memset(&r, 0, sizeof r);
    r.data = cJSON_CreateObject();
    const cJSON *args = c->args ? c->args : r.data;
    t_call = c;
    int rc = t->fn(c, args, &r);
    t_call = NULL;
    mcp_job_drop_all(c); /* jobs the call looked up may be closed from here on */
    if (c->cancelled) {
        /* the client gave up on this request: no response is sent */
        cJSON_Delete(r.data);
        cJSON_Delete(r.content);
    } else {
        cJSON *res = cJSON_CreateObject();
        cJSON *content = cJSON_AddArrayToObject(res, "content");
        cJSON *text = cJSON_CreateObject();
        cJSON_AddStringToObject(text, "type", "text");
        if (rc != 0 || r.is_error) {
            cJSON_AddStringToObject(text, "text", r.error[0] ? r.error : "failed");
            cJSON_AddItemToArray(content, text);
            cJSON_AddBoolToObject(res, "isError", 1);
            cJSON_Delete(r.data);
        } else {
            char *s = cJSON_PrintUnformatted(r.data);
            cJSON_AddStringToObject(text, "text", s ? s : "{}");
            free(s);
            cJSON_AddItemToArray(content, text);
            cJSON_AddItemToObject(res, "structuredContent", r.data);
        }
        if (r.content) {
            cJSON *it = r.content->child;
            while (it) {
                cJSON *next = it->next;
                cJSON_AddItemToArray(content, cJSON_DetachItemViaPointer(r.content, it));
                it = next;
            }
            cJSON_Delete(r.content);
        }
        const Rq rq = {c->modern, c->log_level};
        reply(c->srv, c->ch, c->id, res, &rq);
    }
    if (c->ch->done) {
        c->ch->done(c->ch);
    }
    call_unlink(srv, c);
    cJSON_Delete(c->id);
    cJSON_Delete(c->progress_token);
    cJSON_Delete(c->args);
    free(c);
}

/* Returns 1 when the call was started (it answers by itself). */
static int tools_call(McpServer *srv, const cJSON *id, const cJSON *params, McpChannel *ch,
                      const Rq *rq) {
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(params, "name");
    if (!cJSON_IsString(name)) {
        respond_error(srv, ch, id, RPC_INVALID_PARAMS, "tools/call needs a tool name");
        return 0;
    }
    if (!find_tool(srv, name->valuestring)) {
        char msg[160];
        snprintf(msg, sizeof msg, "unknown tool '%.100s'", name->valuestring);
        respond_error(srv, ch, id, RPC_INVALID_PARAMS, msg);
        return 0;
    }
    const cJSON *args = cJSON_GetObjectItemCaseSensitive(params, "arguments");
    if (args && !cJSON_IsObject(args) && !cJSON_IsNull(args)) {
        respond_error(srv, ch, id, RPC_INVALID_PARAMS, "tool arguments must be an object");
        return 0;
    }
    McpCall *c = (McpCall *)calloc(1, sizeof *c);
    if (!c) {
        respond_error(srv, ch, id, RPC_INTERNAL_ERROR, "out of memory");
        return 0;
    }
    c->srv = srv;
    c->ch = ch;
    c->id = cJSON_Duplicate(id, 1);
    snprintf(c->tool, sizeof c->tool, "%s", name->valuestring);
    c->args = cJSON_IsObject(args) ? cJSON_Duplicate(args, 1) : NULL;
    c->modern = rq->modern;
    c->log_level = rq->log_level;
    const cJSON *meta = cJSON_GetObjectItemCaseSensitive(params, "_meta");
    const cJSON *tok = cJSON_GetObjectItemCaseSensitive(meta, "progressToken");
    if (cJSON_IsString(tok) || cJSON_IsNumber(tok)) {
        c->progress_token = cJSON_Duplicate(tok, 1);
    }
    hem_mutex_lock(&srv->lock);
    if (srv->n_calls >= srv->limits.max_calls) {
        hem_mutex_unlock(&srv->lock);
        respond_error(srv, ch, id, RPC_INTERNAL_ERROR,
                      "too many tool calls in progress; wait for some to finish");
        cJSON_Delete(c->id);
        cJSON_Delete(c->progress_token);
        cJSON_Delete(c->args);
        free(c);
        return 0;
    }
    c->next = srv->calls;
    srv->calls = c;
    srv->n_calls++;
    srv->threads++;
    hem_mutex_unlock(&srv->lock);
    if (hem_thread_start_detached(call_thread, c) != 0) {
        call_unlink(srv, c);
        respond_error(srv, ch, id, RPC_INTERNAL_ERROR, "cannot start a thread");
        cJSON_Delete(c->id);
        cJSON_Delete(c->progress_token);
        cJSON_Delete(c->args);
        free(c);
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ subscriptions/listen */

static void listener_free(McpListener *l) {
    for (int i = 0; i < l->n_uris; ++i) {
        free(l->uris[i]);
    }
    free(l->uris);
    cJSON_Delete(l->id);
    free(l);
}

/* Take listener `l` out of the list once no notification is being sent on it (srv->lock
 * held; the lock is released while waiting). Returns 1 when this caller removed it. */
static int listener_unlink_locked(McpServer *srv, McpListener *l) {
    l->gone = 1;
    while (l->busy > 0) {
        hem_cond_wait(&srv->cond, &srv->lock, 200);
    }
    for (int i = 0; i < srv->n_listeners; ++i) {
        if (srv->listeners[i] == l) {
            srv->listeners[i] = srv->listeners[--srv->n_listeners];
            return 1;
        }
    }
    return 0;
}

/* End a stream: with `graceful` the listen request gets its (empty) result first; then the
 * request is finished on its channel. */
static void listener_end(McpServer *srv, McpListener *l, int graceful) {
    if (graceful) {
        cJSON *res = cJSON_CreateObject();
        cJSON_AddStringToObject(res, "resultType", "complete");
        cJSON_AddItemToObject(cJSON_AddObjectToObject(res, "_meta"), META_SUB,
                              cJSON_Duplicate(l->id, 1));
        respond(srv, l->ch, l->id, res);
    }
    if (l->ch->done) {
        l->ch->done(l->ch);
    }
    listener_free(l);
}

/* End the streams with this request id and/or on this channel (NULL matches any). */
static void listeners_end(McpServer *srv, const cJSON *id, const McpChannel *ch, int graceful) {
    for (;;) {
        McpListener *l = NULL;
        hem_mutex_lock(&srv->lock);
        for (int i = 0; i < srv->n_listeners && !l; ++i) {
            McpListener *it = srv->listeners[i];
            if (!it->gone && (!id || cJSON_Compare(it->id, id, 1)) && (!ch || it->ch == ch)) {
                l = it;
            }
        }
        const int mine = l ? listener_unlink_locked(srv, l) : 0;
        hem_mutex_unlock(&srv->lock);
        if (!l) {
            return;
        }
        if (mine) {
            listener_end(srv, l, graceful);
        }
    }
}

/* subscriptions/listen: acknowledge what will be sent, then keep the request open. Only
 * resource updates are offered (the tool, prompt and resource lists do not change while the
 * server runs). Returns 1 when the stream was opened (it is answered when it ends). */
static int listen_start(McpServer *srv, const cJSON *id, const cJSON *params, McpChannel *ch) {
    const cJSON *want = cJSON_GetObjectItemCaseSensitive(params, "notifications");
    const cJSON *uris = cJSON_GetObjectItemCaseSensitive(want, "resourceSubscriptions");
    if ((want && !cJSON_IsObject(want)) || (uris && !cJSON_IsArray(uris))) {
        respond_error(srv, ch, id, RPC_INVALID_PARAMS,
                      "notifications must be an object; resourceSubscriptions an array of URIs");
        return 0;
    }
    McpListener *l = (McpListener *)calloc(1, sizeof *l);
    const int n = uris ? cJSON_GetArraySize(uris) : 0;
    if (l && n > 0) {
        l->uris = (char **)calloc((size_t)n, sizeof *l->uris);
    }
    if (!l || (n > 0 && !l->uris)) {
        free(l);
        respond_error(srv, ch, id, RPC_INTERNAL_ERROR, "out of memory");
        return 0;
    }
    l->id = cJSON_Duplicate(id, 1);
    l->ch = ch;
    for (const cJSON *u = uris ? uris->child : NULL; u; u = u->next) {
        if (!cJSON_IsString(u) || strlen(u->valuestring) >= 1024) {
            listener_free(l);
            respond_error(srv, ch, id, RPC_INVALID_PARAMS,
                          "resourceSubscriptions must hold resource URIs");
            return 0;
        }
        const size_t len = strlen(u->valuestring) + 1;
        l->uris[l->n_uris] = (char *)malloc(len);
        if (!l->uris[l->n_uris]) {
            listener_free(l);
            respond_error(srv, ch, id, RPC_INTERNAL_ERROR, "out of memory");
            return 0;
        }
        memcpy(l->uris[l->n_uris++], u->valuestring, len);
    }
    hem_mutex_lock(&srv->lock);
    int total = srv->n_subs + l->n_uris;
    for (int i = 0; i < srv->n_listeners; ++i) {
        total += srv->listeners[i]->n_uris;
    }
    McpListener **a =
        total <= srv->limits.max_subscriptions
            ? (McpListener **)realloc(srv->listeners, (size_t)(srv->n_listeners + 1) * sizeof *a)
            : NULL;
    if (a) {
        srv->listeners = a;
    }
    hem_mutex_unlock(&srv->lock);
    if (!a) {
        listener_free(l);
        respond_error(srv, ch, id, RPC_INVALID_PARAMS,
                      "too many subscriptions (the max_subscriptions limit)");
        return 0;
    }
    /* the acknowledgement is the stream's first message: sent before the stream is listed */
    cJSON *p = cJSON_CreateObject();
    cJSON_AddItemToObject(cJSON_AddObjectToObject(p, "_meta"), META_SUB, cJSON_Duplicate(id, 1));
    cJSON *got = cJSON_AddObjectToObject(p, "notifications");
    if (uris) {
        cJSON *arr = cJSON_AddArrayToObject(got, "resourceSubscriptions");
        for (int i = 0; i < l->n_uris; ++i) {
            cJSON_AddItemToArray(arr, cJSON_CreateString(l->uris[i]));
        }
    }
    notify(srv, ch, "notifications/subscriptions/acknowledged", p);
    hem_mutex_lock(&srv->lock);
    /* grown above for this stream; another listen may have taken the slot meanwhile */
    McpListener **b =
        (McpListener **)realloc(srv->listeners, (size_t)(srv->n_listeners + 1) * sizeof *b);
    if (b) {
        srv->listeners = b;
        srv->listeners[srv->n_listeners++] = l;
    }
    hem_mutex_unlock(&srv->lock);
    if (!b) {
        listener_end(srv, l, 1);
    }
    return 1;
}

static void cancel_request(McpServer *srv, const cJSON *params) {
    const cJSON *rid = cJSON_GetObjectItemCaseSensitive(params, "requestId");
    if (!rid) {
        return;
    }
    hem_mutex_lock(&srv->lock);
    for (McpCall *c = srv->calls; c; c = c->next) {
        if (cJSON_Compare(c->id, rid, 1)) {
            c->cancelled = 1;
        }
    }
    hem_mutex_unlock(&srv->lock);
    /* a cancelled subscriptions/listen ends without a response */
    listeners_end(srv, rid, NULL, 0);
}

void mcp_server_cancel_channel(McpServer *srv, McpChannel *ch) {
    hem_mutex_lock(&srv->lock);
    for (McpCall *c = srv->calls; c; c = c->next) {
        if (c->ch == ch) {
            c->cancelled = 1;
        }
    }
    hem_mutex_unlock(&srv->lock);
    listeners_end(srv, NULL, ch, 0);
}

/* ------------------------------------------------------------------ lifecycle */

static cJSON *capabilities(const McpServer *srv, int modern) {
    cJSON *caps = cJSON_CreateObject();
    cJSON_AddBoolToObject(cJSON_AddObjectToObject(caps, "tools"), "listChanged", 0);
    cJSON *rc = cJSON_AddObjectToObject(caps, "resources");
    cJSON_AddBoolToObject(rc, "subscribe", 1);
    cJSON_AddBoolToObject(rc, "listChanged", 0);
    cJSON_AddBoolToObject(cJSON_AddObjectToObject(caps, "prompts"), "listChanged", 0);
    cJSON_AddObjectToObject(caps, "logging");
    if (modern) {
        cJSON_AddObjectToObject(caps, "completions");
    }
    /* what this server allows: safety limits (no rate limits), cursors on long answers */
    cJSON *hem = cJSON_AddObjectToObject(cJSON_AddObjectToObject(caps, "experimental"), "hem");
    cJSON_AddItemToObject(hem, "limits", mcp_limits_json(&srv->limits));
    cJSON_AddStringToObject(hem, "rate_limit", "none");
    cJSON_AddStringToObject(hem, "pagination", "cursor");
    return caps;
}

/* server/discover (revision 2026-07-28): versions, capabilities, identity, instructions. */
static cJSON *discover(const McpServer *srv, const Rq *rq) {
    cJSON *res = cJSON_CreateObject();
    cJSON *v = cJSON_AddArrayToObject(res, "supportedVersions");
    for (int i = 0; mcp_protocol_versions[i]; ++i) {
        cJSON_AddItemToArray(v, cJSON_CreateString(mcp_protocol_versions[i]));
    }
    cJSON_AddItemToObject(res, "capabilities", capabilities(srv, 1));
    cJSON_AddStringToObject(res, "instructions", k_instructions);
    return cacheable(res, rq, TTL_STATIC_MS);
}

static cJSON *initialize(McpServer *srv, const cJSON *params) {
    /* a handshake always settles on a handshake revision (2026-07-28 has none) */
    const cJSON *ver = cJSON_GetObjectItemCaseSensitive(params, "protocolVersion");
    const char *use = mcp_handshake_versions[0];
    for (int i = 0; cJSON_IsString(ver) && mcp_handshake_versions[i]; ++i) {
        if (strcmp(ver->valuestring, mcp_handshake_versions[i]) == 0) {
            use = mcp_handshake_versions[i];
        }
    }
    const cJSON *info = cJSON_GetObjectItemCaseSensitive(params, "clientInfo");
    const cJSON *cname = cJSON_GetObjectItemCaseSensitive(info, "name");
    hem_mutex_lock(&srv->lock);
    snprintf(srv->protocol, sizeof srv->protocol, "%s", use);
    snprintf(srv->client, sizeof srv->client, "%s",
             cJSON_IsString(cname) ? cname->valuestring : "unknown");
    hem_mutex_unlock(&srv->lock);

    cJSON *res = cJSON_CreateObject();
    cJSON_AddStringToObject(res, "protocolVersion", use);
    cJSON_AddItemToObject(res, "capabilities", capabilities(srv, 0));
    server_info(res, "serverInfo");
    cJSON_AddStringToObject(res, "instructions", k_instructions);
    return res;
}

static int set_level(McpServer *srv, const cJSON *params) {
    const int i = level_index(cJSON_GetObjectItemCaseSensitive(params, "level"));
    if (i < 0) {
        return -1;
    }
    srv->log_level = i;
    if (!srv->has_host) {
        /* debug asks the library for its debug messages too */
        hem_log_set_level(i == 0 ? HEM_LOG_DEBUG : HEM_LOG_INFO);
    }
    return 0;
}

/* ------------------------------------------------------------------ eras */

/* the methods of revision 2026-07-28 this server implements */
static const char *const k_modern_methods[] = {"server/discover",
                                               "tools/list",
                                               "tools/call",
                                               "resources/list",
                                               "resources/templates/list",
                                               "resources/read",
                                               "prompts/list",
                                               "prompts/get",
                                               "completion/complete",
                                               "subscriptions/listen",
                                               NULL};

static int in_list(const char *const *list, const char *s) {
    for (int i = 0; list[i]; ++i) {
        if (strcmp(list[i], s) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Which era a request belongs to, and whether a modern one is well formed. A request is
 * modern when its _meta names a protocol version, or when its method exists only in the
 * modern revisions. Returns 0 (rq filled) or a JSON-RPC error code with a message, optional
 * data (caller owns) and the HTTP status a transport answers with. */
static int classify(const char *method, const cJSON *params, Rq *rq, char *text, size_t n,
                    cJSON **data, int *http) {
    *rq = k_legacy;
    *data = NULL;
    *http = 0;
    const cJSON *meta = cJSON_GetObjectItemCaseSensitive(params, "_meta");
    const cJSON *ver = cJSON_GetObjectItemCaseSensitive(meta, META_VERSION);
    const int modern_only =
        strcmp(method, "server/discover") == 0 || strcmp(method, "subscriptions/listen") == 0;
    if (!ver && !modern_only) {
        return 0;
    }
    rq->modern = 1;
    *http = 400;
    if (!cJSON_IsString(ver)) {
        snprintf(text, n, "params._meta needs \"%s\" (a string)", META_VERSION);
        return RPC_INVALID_PARAMS;
    }
    if (!in_list(mcp_modern_versions, ver->valuestring)) {
        snprintf(text, n, "Unsupported protocol version");
        *data = cJSON_CreateObject();
        cJSON *sup = cJSON_AddArrayToObject(*data, "supported");
        for (int i = 0; mcp_protocol_versions[i]; ++i) {
            cJSON_AddItemToArray(sup, cJSON_CreateString(mcp_protocol_versions[i]));
        }
        cJSON_AddStringToObject(*data, "requested", ver->valuestring);
        return MCP_UNSUPPORTED_VERSION;
    }
    if (!cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(meta, META_CAPS))) {
        snprintf(text, n, "params._meta needs \"%s\" (an object)", META_CAPS);
        return RPC_INVALID_PARAMS;
    }
    const cJSON *lv = cJSON_GetObjectItemCaseSensitive(meta, META_LOG);
    if (lv) {
        rq->log_level = level_index(lv);
        if (rq->log_level < 0) {
            snprintf(text, n, "unknown log level in \"%s\"", META_LOG);
            return RPC_INVALID_PARAMS;
        }
    }
    if (!in_list(k_modern_methods, method)) {
        *http = 404;
        snprintf(text, n, "method not found: %.100s", method);
        return RPC_METHOD_NOT_FOUND;
    }
    *http = 0;
    return 0;
}

int mcp_request_precheck(const cJSON *msg, int *modern, char **error_json) {
    *modern = 0;
    *error_json = NULL;
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(msg, "id");
    const cJSON *method = cJSON_GetObjectItemCaseSensitive(msg, "method");
    if (!cJSON_IsObject(msg) || !cJSON_IsString(method) || !id || cJSON_IsNull(id)) {
        return 0; /* notifications, responses and junk: the server answers as usual */
    }
    Rq rq;
    char text[256] = "";
    cJSON *data = NULL;
    int http = 0;
    const int code = classify(method->valuestring, cJSON_GetObjectItemCaseSensitive(msg, "params"),
                              &rq, text, sizeof text, &data, &http);
    *modern = rq.modern;
    if (code == 0) {
        return 0;
    }
    cJSON *m = error_message(id, code, text, data);
    *error_json = cJSON_PrintUnformatted(m);
    cJSON_Delete(m);
    return http ? http : 400;
}

/* One message; `batched` when it came in a batch (earlier revisions only). */
static void handle_one(McpServer *srv, const cJSON *msg, McpChannel *ch, int batched) {
    if (!cJSON_IsObject(msg)) {
        respond_error(srv, ch, NULL, RPC_INVALID_REQUEST, "a message must be a JSON object");
        if (ch->done) {
            ch->done(ch);
        }
        return;
    }
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(msg, "id");
    const cJSON *method = cJSON_GetObjectItemCaseSensitive(msg, "method");
    const cJSON *params = cJSON_GetObjectItemCaseSensitive(msg, "params");
    const int is_request = id && !cJSON_IsNull(id);
    if (!cJSON_IsString(method)) {
        /* responses to server requests (none are sent) or junk */
        if (is_request) {
            respond_error(srv, ch, id, RPC_INVALID_REQUEST, "missing method");
        }
        if (ch->done) {
            ch->done(ch);
        }
        return;
    }
    const char *m = method->valuestring;
    if (!is_request) {
        if (strcmp(m, "notifications/initialized") == 0) {
            srv->initialized = 1;
        } else if (strcmp(m, "notifications/cancelled") == 0) {
            cancel_request(srv, params);
        }
        if (ch->done) {
            ch->done(ch);
        }
        return;
    }
    Rq rq = k_legacy;
    char why[256] = "";
    cJSON *why_data = NULL;
    int http = 0;
    int code = 0;
    if (cJSON_IsString(id) || cJSON_IsNumber(id)) {
        code = classify(m, params, &rq, why, sizeof why, &why_data, &http);
    }
    if (!cJSON_IsString(id) && !cJSON_IsNumber(id)) {
        respond_error(srv, ch, NULL, RPC_INVALID_REQUEST, "id must be a string or a number");
    } else if (code != 0) {
        mcp_send_json(srv, ch, error_message(id, code, why, why_data));
    } else if (rq.modern && batched) {
        respond_error(srv, ch, id, RPC_INVALID_REQUEST,
                      "batches are not part of protocol revision 2026-07-28");
    } else if (strcmp(m, "server/discover") == 0) {
        reply(srv, ch, id, discover(srv, &rq), &rq);
    } else if (strcmp(m, "subscriptions/listen") == 0) {
        if (listen_start(srv, id, params, ch)) {
            return; /* answered (and done) when the stream ends */
        }
    } else if (strcmp(m, "initialize") == 0) {
        respond(srv, ch, id, initialize(srv, params));
    } else if (strcmp(m, "ping") == 0) {
        respond(srv, ch, id, cJSON_CreateObject());
    } else if (strcmp(m, "tools/list") == 0) {
        reply(srv, ch, id, cacheable(tools_list(srv, params), &rq, TTL_STATIC_MS), &rq);
    } else if (strcmp(m, "tools/call") == 0) {
        if (tools_call(srv, id, params, ch, &rq)) {
            return; /* the call thread answers and calls done */
        }
    } else if (strcmp(m, "resources/list") == 0) {
        reply(srv, ch, id, cacheable(mcp_resources_list(srv), &rq, TTL_LIVE_MS), &rq);
    } else if (strcmp(m, "resources/templates/list") == 0) {
        cJSON *res = cJSON_CreateObject();
        cJSON_AddItemToObject(res, "resourceTemplates", mcp_resource_templates());
        reply(srv, ch, id, cacheable(res, &rq, TTL_STATIC_MS), &rq);
    } else if (strcmp(m, "resources/subscribe") == 0 || strcmp(m, "resources/unsubscribe") == 0) {
        const cJSON *uri = cJSON_GetObjectItemCaseSensitive(params, "uri");
        const int on = strcmp(m, "resources/subscribe") == 0;
        int rc = cJSON_IsString(uri) && strlen(uri->valuestring) < 1024 ? 0 : -1;
        hem_mutex_lock(&srv->lock);
        int found = -1;
        for (int i = 0; rc == 0 && i < srv->n_subs; ++i) {
            if (strcmp(srv->subs[i], uri->valuestring) == 0) {
                found = i;
            }
        }
        if (rc == 0 && on && found < 0) {
            char **a = srv->n_subs < srv->limits.max_subscriptions
                           ? (char **)realloc(srv->subs, (size_t)(srv->n_subs + 1) * sizeof *a)
                           : NULL;
            char *copy = a ? (char *)malloc(strlen(uri->valuestring) + 1) : NULL;
            if (a) {
                srv->subs = a;
            }
            if (copy) {
                memcpy(copy, uri->valuestring, strlen(uri->valuestring) + 1);
                srv->subs[srv->n_subs++] = copy;
            } else {
                rc = -2;
            }
        } else if (rc == 0 && !on && found >= 0) {
            free(srv->subs[found]);
            srv->subs[found] = srv->subs[--srv->n_subs];
        }
        hem_mutex_unlock(&srv->lock);
        if (rc == 0) {
            respond(srv, ch, id, cJSON_CreateObject());
        } else {
            respond_error(srv, ch, id, RPC_INVALID_PARAMS,
                          rc == -1 ? "uri must be a resource URI"
                                   : "too many subscriptions (the max_subscriptions limit)");
        }
    } else if (strcmp(m, "resources/read") == 0) {
        const cJSON *uri = cJSON_GetObjectItemCaseSensitive(params, "uri");
        char err[512] = "";
        cJSON *contents =
            cJSON_IsString(uri) ? mcp_resource_read(srv, uri->valuestring, err, sizeof err) : NULL;
        if (contents) {
            cJSON *res = cJSON_CreateObject();
            cJSON_AddItemToObject(res, "contents", contents);
            reply(srv, ch, id, cacheable(res, &rq, TTL_LIVE_MS), &rq);
        } else {
            /* -32002 until 2025-11-25; invalid params from 2026-07-28 */
            respond_error(srv, ch, id, rq.modern ? RPC_INVALID_PARAMS : -32002,
                          err[0] ? err : "resource not found");
        }
    } else if (strcmp(m, "prompts/list") == 0) {
        cJSON *res = cJSON_CreateObject();
        cJSON_AddItemToObject(res, "prompts", mcp_prompts_list());
        reply(srv, ch, id, cacheable(res, &rq, TTL_STATIC_MS), &rq);
    } else if (strcmp(m, "prompts/get") == 0) {
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(params, "name");
        char err[256] = "";
        cJSON *res = cJSON_IsString(name)
                         ? mcp_prompt_get(name->valuestring,
                                          cJSON_GetObjectItemCaseSensitive(params, "arguments"),
                                          err, sizeof err)
                         : NULL;
        if (res) {
            reply(srv, ch, id, res, &rq);
        } else {
            respond_error(srv, ch, id, RPC_INVALID_PARAMS, err[0] ? err : "prompt name needed");
        }
    } else if (strcmp(m, "logging/setLevel") == 0) {
        if (set_level(srv, params) == 0) {
            respond(srv, ch, id, cJSON_CreateObject());
        } else {
            respond_error(srv, ch, id, RPC_INVALID_PARAMS, "unknown log level");
        }
    } else if (strcmp(m, "completion/complete") == 0) {
        cJSON *res = cJSON_CreateObject();
        cJSON *c = cJSON_AddObjectToObject(res, "completion");
        cJSON_AddArrayToObject(c, "values");
        reply(srv, ch, id, res, &rq);
    } else {
        char text[160];
        snprintf(text, sizeof text, "method not found: %.100s", m);
        respond_error(srv, ch, id, RPC_METHOD_NOT_FOUND, text);
    }
    if (ch->done) {
        ch->done(ch);
    }
}

void mcp_server_handle(McpServer *srv, const char *text, McpChannel *ch) {
    cJSON *msg = cJSON_Parse(text);
    if (!msg) {
        respond_error(srv, ch, NULL, RPC_PARSE_ERROR, "invalid JSON");
        if (ch->done) {
            ch->done(ch);
        }
        return;
    }
    if (cJSON_IsArray(msg)) {
        /* batches (2025-03-26): each element answered on its own */
        if (cJSON_GetArraySize(msg) == 0) {
            respond_error(srv, ch, NULL, RPC_INVALID_REQUEST, "empty batch");
            if (ch->done) {
                ch->done(ch);
            }
        }
        for (const cJSON *it = msg->child; it; it = it->next) {
            handle_one(srv, it, ch, 1);
        }
    } else {
        handle_one(srv, msg, ch, 0);
    }
    cJSON_Delete(msg);
}

/* ------------------------------------------------------------------ create / destroy */

McpServer *mcp_server_create(const McpConfig *cfg, McpChannel *def) {
    McpServer *srv = (McpServer *)calloc(1, sizeof *srv);
    if (!srv) {
        return NULL;
    }
    hem_mutex_init(&srv->send_lock);
    hem_mutex_init(&srv->lock);
    hem_cond_init(&srv->cond);
    srv->def = def;
    srv->backend = cfg->backend;
    srv->max_jobs = cfg->max_jobs > 0 ? cfg->max_jobs : 1;
    srv->limits = cfg->limits;
    mcp_limits_resolve(&srv->limits);
    srv->log_level = 3; /* warning and above until the client sets a level */
    srv->next_scene = 1;
    srv->next_job = 1;
    snprintf(srv->out_dir, sizeof srv->out_dir, "%s", cfg->out_dir ? cfg->out_dir : ".");
    snprintf(srv->examples_dir, sizeof srv->examples_dir, "%s",
             cfg->examples_dir ? cfg->examples_dir : "");
    if (cfg->root && cfg->root[0]) {
        McpResult r;
        memset(&r, 0, sizeof r);
        char abs[MCP_PATH_MAX];
        if (mcp_path(srv, cfg->root, abs, sizeof abs, &r) == 0) {
            snprintf(srv->root, sizeof srv->root, "%s", abs);
            mcp_resolve_root(srv->root, sizeof srv->root);
        }
    }
    if (cfg->host) {
        srv->host = *cfg->host;
        srv->has_host = 1;
    } else {
        /* the hosting app keeps its own sink and forwards with mcp_log_to_client */
        hem_log_set_sink(log_sink, srv);
    }
    return srv;
}

static int listener_wants(const McpListener *l, const char *uri) {
    for (int i = 0; !l->gone && i < l->n_uris; ++i) {
        if (strcmp(l->uris[i], uri) == 0) {
            return 1;
        }
    }
    return 0;
}

static int legacy_subscribed_locked(const McpServer *srv, const char *uri) {
    for (int i = 0; i < srv->n_subs; ++i) {
        if (strcmp(srv->subs[i], uri) == 0) {
            return 1;
        }
    }
    return 0;
}

int mcp_subscribed_locked(const McpServer *srv, const char *uri) {
    if (legacy_subscribed_locked(srv, uri)) {
        return 1;
    }
    for (int i = 0; i < srv->n_listeners; ++i) {
        if (listener_wants(srv->listeners[i], uri)) {
            return 1;
        }
    }
    return 0;
}

void mcp_notify_updated(McpServer *srv, const char *uri) {
    hem_mutex_lock(&srv->lock);
    const int hit = mcp_subscribed_locked(srv, uri);
    hem_mutex_unlock(&srv->lock);
    if (hit) {
        mcp_send_updated(srv, uri);
    }
}

int mcp_server_watched(McpServer *srv, const char *uri) {
    if (!srv || !uri) {
        return 0;
    }
    hem_mutex_lock(&srv->lock);
    const int hit = mcp_subscribed_locked(srv, uri);
    hem_mutex_unlock(&srv->lock);
    return hit;
}

void mcp_server_notify_updated(McpServer *srv, const char *uri) {
    if (srv && uri) {
        mcp_notify_updated(srv, uri);
    }
}

void mcp_send_updated(McpServer *srv, const char *uri) {
    /* the streams that want it are held (busy) while their notification is sent */
    hem_mutex_lock(&srv->lock);
    const int legacy = legacy_subscribed_locked(srv, uri);
    int n = 0;
    McpListener **to =
        srv->n_listeners > 0
            ? (McpListener **)malloc((size_t)srv->n_listeners * sizeof(McpListener *))
            : NULL;
    for (int i = 0; to && i < srv->n_listeners; ++i) {
        if (listener_wants(srv->listeners[i], uri)) {
            srv->listeners[i]->busy++;
            to[n++] = srv->listeners[i];
        }
    }
    hem_mutex_unlock(&srv->lock);
    if (legacy && srv->def) {
        cJSON *msg = message();
        cJSON_AddStringToObject(msg, "method", "notifications/resources/updated");
        cJSON_AddStringToObject(cJSON_AddObjectToObject(msg, "params"), "uri", uri);
        mcp_send_json(srv, srv->def, msg);
    }
    for (int i = 0; i < n; ++i) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddItemToObject(cJSON_AddObjectToObject(p, "_meta"), META_SUB,
                              cJSON_Duplicate(to[i]->id, 1));
        cJSON_AddStringToObject(p, "uri", uri);
        notify(srv, to[i]->ch, "notifications/resources/updated", p);
    }
    if (n > 0) {
        hem_mutex_lock(&srv->lock);
        for (int i = 0; i < n; ++i) {
            to[i]->busy--;
        }
        hem_cond_broadcast(&srv->cond);
        hem_mutex_unlock(&srv->lock);
    }
    free(to);
}

void mcp_server_cancel_all(McpServer *srv) {
    hem_mutex_lock(&srv->lock);
    srv->closing = 1;
    for (McpCall *c = srv->calls; c; c = c->next) {
        c->cancelled = 1;
    }
    for (int i = 0; i < srv->n_jobs; ++i) {
        srv->jobs[i]->cancel = 1;
    }
    hem_cond_broadcast(&srv->cond);
    hem_mutex_unlock(&srv->lock);
    /* open subscriptions/listen streams end with their result */
    listeners_end(srv, NULL, NULL, 1);
}

void mcp_server_destroy(McpServer *srv) {
    if (!srv) {
        return;
    }
    if (!srv->has_host) {
        hem_log_set_sink(NULL, NULL);
    }
    mcp_server_cancel_all(srv);
    hem_mutex_lock(&srv->lock);
    while (srv->threads > 0) {
        hem_cond_wait(&srv->cond, &srv->lock, 200);
    }
    hem_mutex_unlock(&srv->lock);
    mcp_jobs_free(srv);
    mcp_worlds_free(srv);
    mcp_scene_history_free(srv);
    for (int i = 0; i < srv->n_subs; ++i) {
        free(srv->subs[i]);
    }
    free(srv->subs);
    free(srv->listeners);
    for (int i = 0; i < srv->n_scenes; ++i) {
        mcp_scene_free(&srv->scenes[i]);
    }
    free(srv->scenes);
    hem_cond_destroy(&srv->cond);
    hem_mutex_destroy(&srv->lock);
    hem_mutex_destroy(&srv->send_lock);
    free(srv);
}
