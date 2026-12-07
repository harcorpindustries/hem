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
    /* save to `path` (NULL: the scene's own path); 0 or -1 with a message in err */
    int (*save)(void *user, const char *path, char *err, size_t err_size);
    /* drive the app: `request` is a JSON object (action run, pause, reset, step, view, sweep
     * or status); returns the app's state as JSON (malloc'd) or NULL with a message */
    char *(*control)(void *user, const char *request, char *err, size_t err_size);
    /* PNG of the app window (malloc'd, *size bytes) or NULL with a message */
    unsigned char *(*screenshot)(void *user, size_t *size, char *err, size_t err_size);
    void *user;
} McpHostScene;

typedef struct McpConfig {
    const char *root;         /* NULL: files anywhere; else reads and writes stay below it */
    const char *out_dir;      /* default folder for result files (created when needed) */
    const char *examples_dir; /* bundled example scenes (may be NULL) */
    HemBackend backend;       /* default solver backend */
    int max_jobs;             /* runs at the same time (>= 1) */
    const McpHostScene *host; /* NULL for the stand-alone server */
} McpConfig;

typedef struct McpServer McpServer;

McpServer *mcp_server_create(const McpConfig *cfg, McpChannel *default_channel);
/** Handle one JSON-RPC message (or batch). Responses go to `ch`, which must stay valid until
 *  its `done` is called for each request it carried. */
void mcp_server_handle(McpServer *srv, const char *message, McpChannel *ch);
/** Cancel every call and job without waiting (shutting down). */
void mcp_server_cancel_all(McpServer *srv);
/** Cancel every call and job, wait for their threads, free everything. */
void mcp_server_destroy(McpServer *srv);

/** Protocol revisions this server speaks, newest first (NULL-terminated). */
extern const char *const mcp_protocol_versions[];

#endif
