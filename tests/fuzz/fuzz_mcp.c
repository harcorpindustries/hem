/*
 * Fuzz target: the MCP server's JSON-RPC handling (mcp_server_handle, src/mcp/server.c) with
 * both protocol shapes: the handshake revisions (initialize, then requests) and revision
 * 2026-07-28 (the version, client and capabilities in every request's _meta). Each input is
 * one or more messages, one per line, handed to a fresh server in order, as the stdio
 * transport does; batches (JSON arrays) are single lines.
 *
 * Tool calls run on threads of their own. After each line the target waits until every
 * request on it has finished, so a run is repeatable. Only tools that answer from the session
 * (scene editing, checks, schemas, lists) are called: a call to a tool that starts a
 * simulation, uses the GPU or writes files is left out, since those would measure the solver,
 * not the parser. Files are confined to a scratch folder (the server's --root).
 *
 * The app's UI tree (app_ui_tree, the resource hem://ui/tree) is called too: this server has
 * no app behind it, as hem-mcp has none, so the calls must be refused the same way whatever
 * their arguments. app_ui_act, which acts on the app's window, stays out like the other tools
 * that change something outside the session.
 */
#include "fuzz.h"

#include <cJSON.h>

#include "mcp/mcp.h"
#include "platform/thread.h"

#define MAX_LINES 16

static const char *const k_tools[] = {
    "examples",    "options_schema", "scene_new",    "scene_open",       "scene_list",
    "scene_get",   "scene_set",      "scene_patch",  "item_add",         "item_update",
    "item_remove", "item_duplicate", "waveform",     "material_eps",     "geometry_at",
    "scene_close", "scene_check",    "scene_fix",    "mesh_info",        "op_list",
    "op_call",     "batch",          "prop_get",     "prop_set",         "entity_get",
    "undo",        "redo",           "history",      "job_status",       "job_list",
    "job_cancel",  "job_close",      "world_schema", "material_physics", "material_library",
    "world_list",  "world_status",   "world_fields", "validation_list",  "app_ui_tree",
};

typedef struct Sink {
    McpChannel ch; /* first: the server sees &sink->ch */
    HemMutex lock;
    HemCond cond;
    int done;
} Sink;

static Sink g_sink;
static char g_root[1024];

static void sink_send(McpChannel *ch, const char *json) {
    (void)ch;
    (void)json;
}

static void sink_done(McpChannel *ch) {
    Sink *s = (Sink *)ch;
    hem_mutex_lock(&s->lock);
    s->done++;
    hem_cond_broadcast(&s->cond);
    hem_mutex_unlock(&s->lock);
}

static void remove_root(void) {
#if defined(_WIN32)
    (void)_rmdir(g_root);
#else
    (void)rmdir(g_root);
#endif
}

static void setup(void) {
    g_sink.ch.send = sink_send;
    g_sink.ch.done = sink_done;
    hem_mutex_init(&g_sink.lock);
    hem_cond_init(&g_sink.cond);
    fuzz_temp_path(g_root, sizeof g_root, "mcp");
    if (fuzz_make_dir(g_root) != 0) {
        fprintf(stderr, "cannot make the scratch folder %s\n", g_root);
        abort();
    }
    (void)atexit(remove_root);
}

static int tool_allowed(const char *name) {
    for (size_t i = 0; i < sizeof k_tools / sizeof k_tools[0]; ++i) {
        if (strcmp(name, k_tools[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

/* 1 when the message may be handed over (a call of a tool left out may not). */
static int message_allowed(const cJSON *m) {
    const cJSON *method = cJSON_GetObjectItemCaseSensitive(m, "method");
    if (!cJSON_IsString(method) || strcmp(method->valuestring, "tools/call") != 0) {
        return 1;
    }
    const cJSON *name =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(m, "params"), "name");
    return !cJSON_IsString(name) || tool_allowed(name->valuestring);
}

/* How many times the server calls done for this line: once per message, except for a
 * subscriptions/listen stream, which ends when the server closes. -1: leave the line out. */
static int expected_done(const char *line) {
    cJSON *msg = cJSON_Parse(line);
    if (!msg) {
        return 1; /* answered with a parse error */
    }
    int n = 0;
    if (cJSON_IsArray(msg)) {
        n = cJSON_GetArraySize(msg) == 0 ? 1 : 0;
        for (const cJSON *it = msg->child; it && n >= 0; it = it->next) {
            if (!message_allowed(it)) {
                n = -1;
            } else {
                const cJSON *method = cJSON_GetObjectItemCaseSensitive(it, "method");
                n += cJSON_IsString(method) &&
                             strcmp(method->valuestring, "subscriptions/listen") == 0
                         ? 0
                         : 1;
            }
        }
    } else if (!message_allowed(msg)) {
        n = -1;
    } else {
        const cJSON *method = cJSON_GetObjectItemCaseSensitive(msg, "method");
        n = cJSON_IsString(method) && strcmp(method->valuestring, "subscriptions/listen") == 0 ? 0
                                                                                               : 1;
    }
    cJSON_Delete(msg);
    return n;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static HemOnce once = HEM_ONCE_INIT;
    hem_once(&once, setup);
    char *text = fuzz_text(data, size);
    if (!text) {
        return 0;
    }
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.root = g_root;
    cfg.out_dir = g_root;
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    cfg.limits.page_size = 1000;
    cfg.limits.max_worlds = 2;
    McpServer *srv = mcp_server_create(&cfg, &g_sink.ch);
    if (!srv) {
        free(text);
        return 0;
    }
    char *line = text;
    for (int k = 0; k < MAX_LINES && line; ++k) {
        char *next = strchr(line, '\n');
        if (next) {
            *next++ = '\0';
        }
        const int want = expected_done(line);
        if (want >= 0) {
            hem_mutex_lock(&g_sink.lock);
            g_sink.done = 0;
            hem_mutex_unlock(&g_sink.lock);
            mcp_server_handle(srv, line, &g_sink.ch);
            /* bounded: a miscount must not stall the run (destroy waits for the calls) */
            const double until = hem_clock_seconds() + 20.0;
            hem_mutex_lock(&g_sink.lock);
            while (g_sink.done < want && hem_clock_seconds() < until) {
                (void)hem_cond_wait(&g_sink.cond, &g_sink.lock, 200);
            }
            hem_mutex_unlock(&g_sink.lock);
        }
        line = next;
    }
    mcp_server_destroy(srv);
    free(text);
    return 0;
}
