/*
 * JSON-RPC 2.0 and the MCP lifecycle: initialize, ping, tools, resources, prompts, logging,
 * progress and cancellation. Tool calls run on their own threads.
 */
#include "mcp/internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const mcp_protocol_versions[] = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05",
                                             NULL};

enum {
    RPC_PARSE_ERROR = -32700,
    RPC_INVALID_REQUEST = -32600,
    RPC_METHOD_NOT_FOUND = -32601,
    RPC_INVALID_PARAMS = -32602,
    RPC_INTERNAL_ERROR = -32603
};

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

static void respond_error(McpServer *srv, McpChannel *ch, const cJSON *id, int code,
                          const char *text) {
    cJSON *m = message();
    cJSON_AddItemToObject(m, "id", id ? cJSON_Duplicate(id, 1) : cJSON_CreateNull());
    cJSON *e = cJSON_AddObjectToObject(m, "error");
    cJSON_AddNumberToObject(e, "code", code);
    cJSON_AddStringToObject(e, "message", text);
    mcp_send_json(srv, ch, m);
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

void mcp_log_to_client(McpServer *srv, HemLogLevel level, const char *text) {
    if (!srv->def || !srv->initialized || srv->log_level < 0 ||
        level_rank(level) < srv->log_level) {
        return;
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "level", k_levels[level_rank(level)]);
    cJSON_AddStringToObject(p, "logger", "hem");
    cJSON_AddStringToObject(p, "data", text);
    notify(srv, srv->def, "notifications/message", p);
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
    {mcp_tools_acoustics, &mcp_tools_acoustics_count},
    {mcp_tools_fluid, &mcp_tools_fluid_count},
    {mcp_tools_doc, &mcp_tools_doc_count},
    {mcp_tools_validation, &mcp_tools_validation_count},
    {mcp_tools_app, &mcp_tools_app_count},
};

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
            /* schemas are written with single quotes in the source */
            char *text = (char *)malloc(strlen(t->input_schema) + 1);
            cJSON *schema = NULL;
            if (text) {
                memcpy(text, t->input_schema, strlen(t->input_schema) + 1);
                for (char *q = text; *q; ++q) {
                    if (*q == '\'') {
                        *q = '"';
                    }
                }
                schema = cJSON_Parse(text);
                free(text);
            }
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
    int rc = t->fn(c, args, &r);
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
        respond(c->srv, c->ch, c->id, res);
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
static int tools_call(McpServer *srv, const cJSON *id, const cJSON *params, McpChannel *ch) {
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
}

/* ------------------------------------------------------------------ lifecycle */

static cJSON *initialize(McpServer *srv, const cJSON *params) {
    const cJSON *ver = cJSON_GetObjectItemCaseSensitive(params, "protocolVersion");
    const char *use = mcp_protocol_versions[0];
    for (int i = 0; cJSON_IsString(ver) && mcp_protocol_versions[i]; ++i) {
        if (strcmp(ver->valuestring, mcp_protocol_versions[i]) == 0) {
            use = mcp_protocol_versions[i];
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
    cJSON *caps = cJSON_AddObjectToObject(res, "capabilities");
    cJSON_AddBoolToObject(cJSON_AddObjectToObject(caps, "tools"), "listChanged", 0);
    cJSON *rc = cJSON_AddObjectToObject(caps, "resources");
    cJSON_AddBoolToObject(rc, "subscribe", 1);
    cJSON_AddBoolToObject(rc, "listChanged", 0);
    cJSON_AddBoolToObject(cJSON_AddObjectToObject(caps, "prompts"), "listChanged", 0);
    cJSON_AddObjectToObject(caps, "logging");
    /* what this server allows: safety limits (no rate limits), cursors on long answers */
    cJSON *hem = cJSON_AddObjectToObject(cJSON_AddObjectToObject(caps, "experimental"), "hem");
    cJSON_AddItemToObject(hem, "limits", mcp_limits_json(&srv->limits));
    cJSON_AddStringToObject(hem, "rate_limit", "none");
    cJSON_AddStringToObject(hem, "pagination", "cursor");
    cJSON *si = cJSON_AddObjectToObject(res, "serverInfo");
    cJSON_AddStringToObject(si, "name", "hem");
    cJSON_AddStringToObject(si, "title", "HEM by Harcorp Industries");
    cJSON_AddStringToObject(si, "websiteUrl", "https://harcorp.ai");
    cJSON_AddStringToObject(si, "version", hem_version_string());
    cJSON_AddStringToObject(res, "instructions", k_instructions);
    return res;
}

static int set_level(McpServer *srv, const cJSON *params) {
    const cJSON *lv = cJSON_GetObjectItemCaseSensitive(params, "level");
    for (int i = 0; cJSON_IsString(lv) && i < 8; ++i) {
        if (strcmp(lv->valuestring, k_levels[i]) == 0) {
            srv->log_level = i;
            if (!srv->has_host) {
                /* debug asks the library for its debug messages too */
                hem_log_set_level(i == 0 ? HEM_LOG_DEBUG : HEM_LOG_INFO);
            }
            return 0;
        }
    }
    return -1;
}

/* One message (not a batch). */
static void handle_one(McpServer *srv, const cJSON *msg, McpChannel *ch) {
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
    if (!cJSON_IsString(id) && !cJSON_IsNumber(id)) {
        respond_error(srv, ch, NULL, RPC_INVALID_REQUEST, "id must be a string or a number");
    } else if (strcmp(m, "initialize") == 0) {
        respond(srv, ch, id, initialize(srv, params));
    } else if (strcmp(m, "ping") == 0) {
        respond(srv, ch, id, cJSON_CreateObject());
    } else if (strcmp(m, "tools/list") == 0) {
        respond(srv, ch, id, tools_list(srv, params));
    } else if (strcmp(m, "tools/call") == 0) {
        if (tools_call(srv, id, params, ch)) {
            return; /* the call thread answers and calls done */
        }
    } else if (strcmp(m, "resources/list") == 0) {
        respond(srv, ch, id, mcp_resources_list(srv));
    } else if (strcmp(m, "resources/templates/list") == 0) {
        cJSON *res = cJSON_CreateObject();
        cJSON_AddItemToObject(res, "resourceTemplates", mcp_resource_templates());
        respond(srv, ch, id, res);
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
            respond(srv, ch, id, res);
        } else {
            respond_error(srv, ch, id, -32002, err[0] ? err : "resource not found");
        }
    } else if (strcmp(m, "prompts/list") == 0) {
        cJSON *res = cJSON_CreateObject();
        cJSON_AddItemToObject(res, "prompts", mcp_prompts_list());
        respond(srv, ch, id, res);
    } else if (strcmp(m, "prompts/get") == 0) {
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(params, "name");
        char err[256] = "";
        cJSON *res = cJSON_IsString(name)
                         ? mcp_prompt_get(name->valuestring,
                                          cJSON_GetObjectItemCaseSensitive(params, "arguments"),
                                          err, sizeof err)
                         : NULL;
        if (res) {
            respond(srv, ch, id, res);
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
        respond(srv, ch, id, res);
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
            handle_one(srv, it, ch);
        }
    } else {
        handle_one(srv, msg, ch);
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

int mcp_subscribed_locked(const McpServer *srv, const char *uri) {
    for (int i = 0; i < srv->n_subs; ++i) {
        if (strcmp(srv->subs[i], uri) == 0) {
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

void mcp_send_updated(McpServer *srv, const char *uri) {
    McpChannel *ch = srv->def;
    if (!ch) {
        return;
    }
    cJSON *msg = cJSON_CreateObject();
    cJSON_AddStringToObject(msg, "jsonrpc", "2.0");
    cJSON_AddStringToObject(msg, "method", "notifications/resources/updated");
    cJSON_AddStringToObject(cJSON_AddObjectToObject(msg, "params"), "uri", uri);
    mcp_send_json(srv, ch, msg);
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
    for (int i = 0; i < srv->n_scenes; ++i) {
        free(srv->scenes[i].json);
    }
    free(srv->scenes);
    hem_cond_destroy(&srv->cond);
    hem_mutex_destroy(&srv->lock);
    hem_mutex_destroy(&srv->send_lock);
    free(srv);
}
