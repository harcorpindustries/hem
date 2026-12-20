/*
 * hem-mcp: HEM as an MCP server. Speaks JSON-RPC over stdio (one message per line), or over
 * HTTP with --http. Logs go to stderr; stdout carries only protocol messages.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

#include "mcp/http.h"
#include "io/parse_num.h"
#include "mcp/mcp.h"
#include "platform/cmdline_utf8.h"
#include "platform/paths.h"

static void usage(FILE *f) {
    fprintf(f,
            "hem-mcp %s - HEM electromagnetic simulator as an MCP server\n"
            "\n"
            "usage: hem-mcp [options]\n"
            "\n"
            "  (no options)       serve MCP over stdio: start it from an MCP client\n"
            "  --http PORT        serve MCP over HTTP at http://127.0.0.1:PORT/mcp instead (0: any "
            "port)\n"
            "  --token TOKEN      HTTP: require 'Authorization: Bearer TOKEN' (default: a random\n"
            "                     token, printed at start)\n"
            "  --no-token         HTTP: accept requests without a token (any program on this\n"
            "                     computer can then use the server)\n"
            "  --out-dir DIR      folder for result files and relative paths\n"
            "                     (default: hem-results in your home folder)\n"
            "  --root DIR         only read and write files below DIR (default: anywhere)\n"
            "  --backend B        auto (default), gpu or cpu\n"
            "  --jobs N           simulations running at the same time (default 1)\n"
            "\n"
            "safety limits (no rate limits; 0 or absent: the default; also HEM_MCP_<NAME>):\n"
            "  --max-calls N          tool calls in progress at once (256)\n"
            "  --max-jobs N           jobs kept (1024)\n"
            "  --max-file BYTES       bytes read from one file (1 GiB)\n"
            "  --max-worlds N         worlds open at once (64)\n"
            "  --max-windows N        windows per world_step / world_run call (1e9)\n"
            "  --max-library N        materials in the session library (4096)\n"
            "  --max-subscriptions N  resource subscriptions (4096)\n"
            "  --page-size N          items per page of a long answer (100000)\n"
            "  --http-max-conns N     HTTP connections at once (256)\n"
            "  --http-max-body BYTES  bytes of one HTTP request (256 MiB)\n"
            "  --http-read-timeout-s S  seconds before a stalled HTTP client is dropped (60)\n"
            "  --max-history BYTES    bytes of one scene's undo history (256 MiB)\n"
            "\n"
            "  --print-config     print a client configuration for this install and exit\n"
            "  --version          print the version and exit\n"
            "  --help             show this help\n",
            hem_version_string());
}

static void print_config(void) {
    char dir[1024] = ".";
    (void)hem_path_exe_dir(dir, sizeof dir);
    char exe[1200];
#if defined(_WIN32)
    snprintf(exe, sizeof exe, "%s\\hem-mcp.exe", dir);
#else
    snprintf(exe, sizeof exe, "%s/hem-mcp", dir);
#endif
    /* JSON string escaping of the path (Windows backslashes) */
    char esc[2400];
    size_t o = 0;
    for (const char *p = exe; *p && o + 2 < sizeof esc; ++p) {
        if (*p == '\\' || *p == '"') {
            esc[o++] = '\\';
        }
        esc[o++] = *p;
    }
    esc[o] = '\0';
    printf("{\n  \"mcpServers\": {\n    \"hem\": {\n      \"command\": \"%s\",\n"
           "      \"args\": []\n    }\n  }\n}\n",
           esc);
}

static void default_out_dir(char *out, size_t size) {
    const char *home = getenv("HOME");
#if defined(_WIN32)
    if (!home || !home[0]) {
        home = getenv("USERPROFILE");
    }
#endif
    snprintf(out, size, "%s/hem-results", home && home[0] ? home : ".");
    for (char *p = out; *p; ++p) {
        if (*p == '\\') {
            *p = '/';
        }
    }
}

/* ------------------------------------------------------------------ stdio */

static void stdio_send(McpChannel *ch, const char *json) {
    (void)ch;
    fputs(json, stdout);
    fputc('\n', stdout);
    (void)fflush(stdout); /* a failure means the client has gone; the end of stdin follows */
}

static int serve_stdio(const McpConfig *cfg) {
#if defined(_WIN32)
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    static McpChannel ch = {stdio_send, NULL, NULL};
    McpServer *srv = mcp_server_create(cfg, &ch);
    if (!srv) {
        fprintf(stderr, "hem-mcp: out of memory\n");
        return 1;
    }
    size_t cap = 1 << 16, len = 0;
    char *line = (char *)malloc(cap);
    if (!line) {
        fprintf(stderr, "hem-mcp: out of memory\n");
        mcp_server_destroy(srv);
        return 1;
    }
    int c;
    while ((c = fgetc(stdin)) != EOF) {
        if (c == '\n') {
            line[len] = '\0';
            size_t start = 0;
            while (start < len &&
                   (line[start] == ' ' || line[start] == '\t' || line[start] == '\r')) {
                ++start;
            }
            if (start < len) {
                mcp_server_handle(srv, line + start, &ch);
            }
            len = 0;
            continue;
        }
        if (len + 2 > cap) {
            cap *= 2;
            char *p = (char *)realloc(line, cap);
            if (!p) {
                break;
            }
            line = p;
        }
        line[len++] = (char)c;
    }
    free(line);
    mcp_server_destroy(srv);
    return 0;
}

/* ------------------------------------------------------------------ main */

int main(int argc, char **argv) {
#ifdef _WIN32
    /* the arguments as UTF-8, not in the legacy code page (platform/cmdline_utf8.h) */
    hem_cmdline_utf8(&argc, &argv);
#endif
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.backend = HEM_BACKEND_AUTO;
    cfg.max_jobs = 1;
    char out_dir[1024], examples[1024];
    default_out_dir(out_dir, sizeof out_dir);
    cfg.out_dir = out_dir;
    if (hem_path_examples_dir(examples, sizeof examples) == 0) {
        cfg.examples_dir = examples;
    }
    {
        /* limits: environment first, flags override */
        char lerr[256];
        if (mcp_limits_from_env(&cfg.limits, lerr, sizeof lerr) != 0) {
            fprintf(stderr, "hem-mcp: %s\n", lerr);
            return 2;
        }
    }
    int http_port = -1;
    const char *token = NULL;
    int no_token = 0;
    char made_token[40];
    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        const int more = i + 1 < argc;
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(a, "--version") == 0) {
            printf("hem-mcp %s (%s)\nHEM by Harcorp Industries - https://harcorp.ai\n",
                   hem_version_string(), hem_git_sha());
            return 0;
        } else if (strcmp(a, "--print-config") == 0) {
            print_config();
            return 0;
        } else if (more && (strncmp(a, "--max-", 6) == 0 || strcmp(a, "--page-size") == 0 ||
                            strncmp(a, "--http-", 7) == 0)) {
            char lerr[256];
            if (mcp_limits_set(&cfg.limits, a + 2, argv[++i], lerr, sizeof lerr) != 0) {
                fprintf(stderr, "hem-mcp: %s\n", lerr);
                return 2;
            }
        } else if (strcmp(a, "--out-dir") == 0 && more) {
            cfg.out_dir = argv[++i];
        } else if (strcmp(a, "--root") == 0 && more) {
            cfg.root = argv[++i];
        } else if (strcmp(a, "--jobs") == 0 && more) {
            if (hem_parse_int(argv[++i], 1, 1 << 20, &cfg.max_jobs) != 0) {
                fprintf(stderr, "hem-mcp: --jobs needs a number >= 1\n");
                return 2;
            }
        } else if (strcmp(a, "--backend") == 0 && more) {
            const char *b = argv[++i];
            if (strcmp(b, "auto") == 0) {
                cfg.backend = HEM_BACKEND_AUTO;
            } else if (strcmp(b, "gpu") == 0) {
                cfg.backend = HEM_BACKEND_GPU;
            } else if (strcmp(b, "cpu") == 0) {
                cfg.backend = HEM_BACKEND_CPU;
            } else {
                fprintf(stderr, "hem-mcp: --backend must be auto, gpu or cpu\n");
                return 2;
            }
        } else if (strcmp(a, "--http") == 0 && more) {
            if (hem_parse_int(argv[++i], 0, 65535, &http_port) != 0) {
                fprintf(stderr, "hem-mcp: --http needs a port number\n");
                return 2;
            }
        } else if (strcmp(a, "--token") == 0 && more) {
            token = argv[++i];
            if (strlen(token) < 8) {
                fprintf(stderr, "hem-mcp: --token needs at least 8 characters\n");
                return 2;
            }
        } else if (strcmp(a, "--no-token") == 0) {
            no_token = 1;
        } else {
            fprintf(stderr, "hem-mcp: unknown option '%s'\n\n", a);
            usage(stderr);
            return 2;
        }
    }
    if (http_port >= 0) {
        if (!token && !no_token) {
            if (mcp_random_token(made_token, sizeof made_token) != 0) {
                fprintf(stderr, "hem-mcp: no random source for a token; pass --token\n");
                return 1;
            }
            token = made_token;
            fprintf(stderr, "hem-mcp: token %s (send 'Authorization: Bearer %s')\n", token, token);
        }
        return mcp_http_serve(&cfg, http_port, no_token ? NULL : token);
    }
    return serve_stdio(&cfg);
}
