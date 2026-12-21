/*
 * MCP (Model Context Protocol) server for HEM: JSON-RPC 2.0 messages in, responses and
 * notifications out, independent of the transport. hem-mcp drives it over stdio; the desktop
 * app can host it over HTTP so an agent works on the open scene.
 *
 * Threading: mcp_server_handle may be called from any thread. Tool calls run on their own
 * threads, so a long run never blocks pings, cancellations or other calls; messages for a
 * channel are sent one at a time.
 */
#ifndef HEM_MCP_MCP_H
#define HEM_MCP_MCP_H

#include <stddef.h>

#include "hem/hem.h"

/** Where messages go. Responses and the notifications of a request go to the request's
 *  channel; other notifications (log messages) go to the server's default channel. */
typedef struct McpChannel McpChannel;
struct McpChannel {
    /* one complete JSON-RPC message, without a trailing newline */
    void (*send)(McpChannel *ch, const char *json);
    /* the response to a request was sent (may be NULL) */
    void (*done)(McpChannel *ch);
    void *user;
};

/** A scene owned by the program hosting the server (the desktop app's open scene). The
 *  callbacks may be called from any thread; the host does the work on its own thread. */
typedef struct McpHostScene {
    const char *id; /* scene id seen by the agent, e.g. "app" */
    /* current scene as JSON (malloc'd, caller frees) and its file path ("" if unsaved) */
    char *(*get_json)(void *user, char *path, size_t path_size);
    /* replace the scene (one undo step in the app); 0 or -1 with a message in err */
    int (*set_json)(void *user, const char *json, char *err, size_t err_size);
    /* the same, saying what the step is: `step` is JSON {label, calls} (the operator calls
     * [{op, params}] that made it), so the app's Edit > Undo names it. May be NULL. */
    int (*set_step)(void *user, const char *json, const char *step, char *err, size_t err_size);
    /* save to `path` (NULL: the scene's own path); 0 or -1 with a message in err */
    int (*save)(void *user, const char *path, char *err, size_t err_size);
    /* drive the app: `request` is a JSON object (action run, pause, reset, step, view, sweep
     * or status); returns the app's state as JSON (malloc'd) or NULL with a message */
    char *(*control)(void *user, const char *request, char *err, size_t err_size);
    /* PNG of the app window (malloc'd, *size bytes) or NULL with a message */
    unsigned char *(*screenshot)(void *user, size_t *size, char *err, size_t err_size);
    /* the app's UI tree (the screen readers' accessibility tree): `request` is a JSON object
     * with op tree (read it) or act (act on a node) and the tool's arguments; returns the
     * answer as JSON (malloc'd) or NULL with a message. May be NULL. */
    char *(*ui)(void *user, const char *request, char *err, size_t err_size);
    void *user;
} McpHostScene;

/** Safety limits, not rate limits (there is no rate limiting of calls): they keep a misbehaving
 *  client from exhausting the computer. Every field may be set by a flag of hem-mcp or an
 *  environment variable; 0 takes the default. The server reports them in its capabilities.
 *  Answers that could be long are paged with cursors, so nothing is cut off. */
typedef struct McpLimits {
    int max_calls;           /* tool calls in progress at once (256) */
    int max_jobs;            /* jobs kept (1024) */
    long long max_file;      /* bytes read from one file (1 GiB) */
    int max_worlds;          /* worlds open at once (64) */
    long long max_windows;   /* windows one world_step / world_run call may take (1e9) */
    int max_library;         /* materials in the session library (4096) */
    int max_subscriptions;   /* resource subscriptions (4096) */
    int page_size;           /* items per page of a paged answer (100000) */
    int http_max_conns;      /* HTTP connections served at once (256) */
    long long http_max_body; /* bytes of one HTTP request (256 MiB) */
    int http_read_timeout_s; /* seconds before a stalled HTTP client is dropped (60) */
    long long max_history;   /* bytes of one scene's undo history (256 MiB) */
} McpLimits;

/** Every limit at its default. */
void mcp_limits_defaults(McpLimits *l);
/** Fields left at 0 take their defaults. */
void mcp_limits_resolve(McpLimits *l);
/** Set one limit by name ("max-calls", "max_calls", ...; see mcp_limit_names) from text.
 *  0 on success, -1 with a message. */
int mcp_limits_set(McpLimits *l, const char *name, const char *value, char *err, size_t err_size);
/** Read HEM_MCP_<NAME> environment variables (HEM_MCP_MAX_CALLS, ...). -1 on a bad value. */
int mcp_limits_from_env(McpLimits *l, char *err, size_t err_size);
/** Names of the limits, NULL-terminated (with underscores; flags use dashes). */
extern const char *const mcp_limit_names[];

typedef struct McpConfig {
    const char *root;         /* NULL: files anywhere; else reads and writes stay below it */
    const char *out_dir;      /* default folder for result files (created when needed) */
    const char *examples_dir; /* bundled example scenes (may be NULL) */
    HemBackend backend;       /* default solver backend */
    int max_jobs;             /* runs at the same time (>= 1) */
    const McpHostScene *host; /* NULL for the stand-alone server */
    McpLimits limits;         /* 0 fields: defaults */
} McpConfig;

typedef struct McpServer McpServer;
struct cJSON;

McpServer *mcp_server_create(const McpConfig *cfg, McpChannel *default_channel);
/** Handle one JSON-RPC message (or batch). Responses go to `ch`, which must stay valid until
 *  its `done` is called for each request it carried. */
void mcp_server_handle(McpServer *srv, const char *message, McpChannel *ch);
/** Cancel every call and job without waiting (shutting down). */
void mcp_server_cancel_all(McpServer *srv);
/** Cancel every call and job, wait for their threads, free everything. */
void mcp_server_destroy(McpServer *srv);

/** 1 when a client watches resource `uri` (resources/subscribe, or a subscriptions/listen
 *  stream of revision 2026-07-28). Any thread. */
int mcp_server_watched(McpServer *srv, const char *uri);
/** Tell the clients that watch `uri` that it changed (notifications/resources/updated). Any
 *  thread. */
void mcp_server_notify_updated(McpServer *srv, const char *uri);

/** Cancel the calls and end the subscriptions/listen streams that answer on `ch` (an HTTP
 *  client closed its stream: from revision 2026-07-28 that cancels the request). */
void mcp_server_cancel_channel(McpServer *srv, McpChannel *ch);

/** Protocol revisions this server speaks, newest first (NULL-terminated). */
extern const char *const mcp_protocol_versions[];
/** The revisions that carry the version, client and capabilities in every request's _meta
 *  (2026-07-28 and later), newest first (NULL-terminated). */
extern const char *const mcp_modern_versions[];
/** The revisions that open with an initialize handshake (2025-11-25 and earlier), newest
 *  first (NULL-terminated). initialize answers with one of these. */
extern const char *const mcp_handshake_versions[];

/** The checks a transport makes before it answers a request of revision 2026-07-28 or later:
 *  0 when `msg` (one parsed JSON-RPC message) is a handshake-era message or a well-formed
 *  modern request; otherwise the HTTP status to answer with (400 or 404), with the JSON-RPC
 *  error response in *error_json (malloc'd). *modern is set to 1 for a modern request. */
int mcp_request_precheck(const struct cJSON *msg, int *modern, char **error_json);

#endif
