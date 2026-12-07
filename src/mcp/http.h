/*
 * MCP "Streamable HTTP" transport: POST /mcp carries one JSON-RPC message or a batch; the
 * answer is an event stream (progress, then the response) or plain JSON when the client does
 * not accept event streams. Listens on 127.0.0.1 only, checks the Origin header against
 * DNS rebinding, and can require a bearer token.
 */
#ifndef HEM_MCP_HTTP_H
#define HEM_MCP_HTTP_H

#include "mcp/mcp.h"

typedef struct McpHttp McpHttp;

/** Start serving in the background; NULL on failure (message in err). The config is copied
 *  by the server; `host` callbacks must stay valid until mcp_http_stop. */
McpHttp *mcp_http_start(const McpConfig *cfg, int port, const char *token, char *err,
                        size_t err_size);
/** Port in use (useful when started with port 0). */
int mcp_http_port(const McpHttp *h);
/** Number of HTTP requests served so far. */
long mcp_http_requests(const McpHttp *h);
/** The server behind the transport (for mcp_log_to_client). */
McpServer *mcp_http_server(McpHttp *h);
void mcp_http_stop(McpHttp *h);

/** Serve until the process is stopped (hem-mcp --http). Returns the exit code. */
int mcp_http_serve(const McpConfig *cfg, int port, const char *token);

#endif
