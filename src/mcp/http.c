#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "mcp/http.h"

#include <cJSON.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/thread.h"

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Sock;
#define BAD_SOCK   INVALID_SOCKET
#define close_sock closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
typedef int Sock;
#define BAD_SOCK   (-1)
#define close_sock close
#endif

/* body size, connections and read time-out: McpLimits (http_max_body, http_max_conns,
 * http_read_timeout_s), configurable, generous by default */

struct McpHttp {
    McpServer *srv;
    Sock listener;
    int port;
    char token[256];
    volatile int stop;
    volatile long requests;
    HemThread thread;
    HemMutex lock;
    HemCond cond;
    int conns; /* connection threads alive */
    McpLimits limits;
};

/* ------------------------------------------------------------------ socket helpers */

static int send_all(Sock s, const char *data, size_t n) {
    while (n > 0) {
        const int k = (int)send(s, data, (int)(n > 65536 ? 65536 : n), 0);
        if (k <= 0) {
            return -1;
        }
        data += k;
        n -= (size_t)k;
    }
    return 0;
}

/* Finish sending, then read and drop what the client still sends (an unread request body)
 * before closing: closing with unread data resets the connection on some systems, and the
 * client would lose the answer. */
static void close_gracefully(Sock s) {
#if defined(_WIN32)
    shutdown(s, SD_SEND);
    DWORD ms = 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof ms);
#else
    shutdown(s, SHUT_WR);
    struct timeval tv = {1, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof tv);
#endif
    char sink[4096];
    for (int i = 0; i < 4096; ++i) {
        if ((int)recv(s, sink, (int)sizeof sink, 0) <= 0) {
            break;
        }
    }
    close_sock(s);
}

static void send_status(Sock s, int code, const char *reason, const char *body) {
    char head[512];
    const size_t n = body ? strlen(body) : 0;
    snprintf(head, sizeof head,
             "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n"
             "Connection: close\r\n\r\n",
             code, reason, n);
    (void)send_all(s, head, strlen(head));
    if (n) {
        (void)send_all(s, body, n);
    }
}

/* Case-insensitive header lookup in the raw header block; copies the value. */
static int header(const char *head, const char *name, char *out, size_t size) {
    const size_t n = strlen(name);
    for (const char *p = head; p && *p;) {
        const char *eol = strstr(p, "\r\n");
        if (!eol) {
            break;
        }
        size_t i = 0;
        while (i < n && p + i < eol &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)name[i])) {
            ++i;
        }
        if (i == n && p[n] == ':') {
            const char *v = p + n + 1;
            while (v < eol && (*v == ' ' || *v == '\t')) {
                ++v;
            }
            size_t len = (size_t)(eol - v);
            if (len >= size) {
                len = size - 1;
            }
            memcpy(out, v, len);
            out[len] = '\0';
            return 1;
        }
        p = eol + 2;
    }
    return 0;
}

/* The Host header names this computer (with or without a port): a page that reached us by
 * rebinding its own domain name to 127.0.0.1 still sends its own name here. */
static int local_host(const char *host) {
    static const char *const ok[] = {"localhost", "127.0.0.1", "[::1]"};
    for (size_t i = 0; i < sizeof ok / sizeof ok[0]; ++i) {
        const size_t n = strlen(ok[i]);
        if (strncmp(host, ok[i], n) == 0 && (host[n] == '\0' || host[n] == ':')) {
            return 1;
        }
    }
    return 0;
}

/* Compare without stopping at the first difference, so the time taken says nothing about
 * how much of a guessed token was right. */
static int same_secret(const char *a, const char *b) {
    const size_t na = strlen(a), nb = strlen(b);
    unsigned char diff = (unsigned char)(na != nb);
    for (size_t i = 0; i < nb; ++i) {
        diff |= (unsigned char)(b[i] ^ (i < na ? a[i] : 0));
    }
    return diff == 0;
}

static void set_read_timeout(Sock s, int seconds) {
#if defined(_WIN32)
    DWORD ms = (DWORD)seconds * 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof ms);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&ms, sizeof ms);
#else
    struct timeval tv = {seconds, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&tv, sizeof tv);
#endif
}

static int local_origin(const char *origin) {
    static const char *const ok[] = {"http://localhost", "http://127.0.0.1", "http://[::1]",
                                     "https://localhost", "https://127.0.0.1"};
    for (size_t i = 0; i < sizeof ok / sizeof ok[0]; ++i) {
        const size_t n = strlen(ok[i]);
        if (strncmp(origin, ok[i], n) == 0 &&
            (origin[n] == '\0' || origin[n] == ':' || origin[n] == '/')) {
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ channel */

typedef struct Conn {
    McpChannel ch; /* first: the server sees &conn->ch */
    McpHttp *http;
    Sock s;
    int sse;     /* answer as an event stream */
    int quiet;   /* answered 202 already: drop messages */
    int pending; /* messages not yet finished */
    cJSON *collected;
    HemMutex lock;
    HemCond cond;
} Conn;

static void conn_send(McpChannel *ch, const char *json) {
    Conn *c = (Conn *)ch;
    if (c->quiet) {
        return;
    }
    if (c->sse) {
        const size_t n = strlen(json);
        char *buf = (char *)malloc(n + 32);
        if (buf) {
            memcpy(buf, "event: message\ndata: ", 21);
            memcpy(buf + 21, json, n);
            memcpy(buf + 21 + n, "\n\n", 2);
            (void)send_all(c->s, buf, n + 23);
            free(buf);
        }
        return;
    }
    /* JSON mode: keep responses only (notifications cannot be delivered) */
    cJSON *m = cJSON_Parse(json);
    if (m && cJSON_GetObjectItemCaseSensitive(m, "id") &&
        !cJSON_GetObjectItemCaseSensitive(m, "method")) {
        hem_mutex_lock(&c->lock);
        cJSON_AddItemToArray(c->collected, m);
        hem_mutex_unlock(&c->lock);
    } else {
        cJSON_Delete(m);
    }
}

static void conn_done(McpChannel *ch) {
    Conn *c = (Conn *)ch;
    hem_mutex_lock(&c->lock);
    c->pending--;
    hem_cond_broadcast(&c->cond);
    hem_mutex_unlock(&c->lock);
}

/* ------------------------------------------------------------------ requests */

static void handle_post(Conn *c, const char *head, const char *body, size_t len) {
    (void)len;
    char accept[256] = "";
    header(head, "Accept", accept, sizeof accept);
    cJSON *parsed = cJSON_Parse(body);
    int messages = 1, requests = 0;
    if (cJSON_IsArray(parsed)) {
        messages = cJSON_GetArraySize(parsed) > 0 ? cJSON_GetArraySize(parsed) : 1;
        for (const cJSON *m = parsed->child; m; m = m->next) {
            const cJSON *id = cJSON_GetObjectItemCaseSensitive(m, "id");
            requests += id && !cJSON_IsNull(id) && cJSON_GetObjectItemCaseSensitive(m, "method");
        }
    } else if (parsed) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(parsed, "id");
        requests = id && !cJSON_IsNull(id) && cJSON_GetObjectItemCaseSensitive(parsed, "method");
    } else {
        requests = 1; /* parse error: answered with an error */
    }
    cJSON_Delete(parsed);

    c->pending = messages;
    if (requests == 0) {
        /* notifications or responses only */
        c->quiet = 1;
        send_status(c->s, 202, "Accepted", NULL);
    } else if (strstr(accept, "text/event-stream")) {
        c->sse = 1;
        static const char head_sse[] =
            "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-cache\r\n"
            "Connection: close\r\n\r\n";
        (void)send_all(c->s, head_sse, sizeof head_sse - 1);
    } else {
        c->collected = cJSON_CreateArray();
    }
    mcp_server_handle(c->http->srv, body, &c->ch);
    hem_mutex_lock(&c->lock);
    while (c->pending > 0) {
        hem_cond_wait(&c->cond, &c->lock, 1000);
    }
    hem_mutex_unlock(&c->lock);
    if (c->collected) {
        cJSON *out = cJSON_GetArraySize(c->collected) == 1
                         ? cJSON_DetachItemFromArray(c->collected, 0)
                         : cJSON_Duplicate(c->collected, 1);
        char *text = cJSON_PrintUnformatted(out);
        send_status(c->s, 200, "OK", text ? text : "{}");
        free(text);
        cJSON_Delete(out);
        cJSON_Delete(c->collected);
        c->collected = NULL;
    }
}

static void conn_thread(void *arg) {
    Conn *c = (Conn *)arg;
    McpHttp *h = c->http;
    size_t cap = 65536, len = 0;
    char *buf = (char *)malloc(cap + 1);
    char *body = NULL;
    size_t need = 0;
    /* read the head */
    while (buf) {
        const int k = (int)recv(c->s, buf + len, (int)(cap - len), 0);
        if (k <= 0) {
            break;
        }
        len += (size_t)k;
        buf[len] = '\0';
        char *end = strstr(buf, "\r\n\r\n");
        if (end) {
            body = end + 4;
            char cl[32] = "0";
            /* end the block after the last header's line break so that header is seen */
            const char keep = end[2];
            end[2] = '\0';
            header(buf, "Content-Length", cl, sizeof cl);
            end[2] = keep;
            need = (size_t)strtoull(cl, NULL, 10);
            break;
        }
        if (len == cap) {
            break; /* header too long */
        }
    }
    if (!buf || !body) {
        if (buf) {
            send_status(c->s, 400, "Bad Request", "{\"error\":\"bad request\"}");
        }
        goto done;
    }
    {
        const size_t head_len = (size_t)(body - buf);
        char *head = (char *)malloc(head_len + 1);
        if (!head) {
            goto done;
        }
        memcpy(head, buf, head_len);
        head[head_len] = '\0';
        char method[16] = "", path[256] = "";
        /* the request line: a method and a target, or the request is refused */
        const int line_ok = sscanf(head, "%15s %255s", method, path) == 2;
        char *q = strchr(path, '?');
        if (q) {
            *q = '\0';
        }
        char value[512];
        h->requests++;
        if (!line_ok) {
            send_status(c->s, 400, "Bad Request", NULL);
        } else if (header(head, "Origin", value, sizeof value) && !local_origin(value)) {
            send_status(c->s, 403, "Forbidden", "{\"error\":\"origin not allowed\"}");
        } else if (header(head, "Host", value, sizeof value) && !local_host(value)) {
            send_status(c->s, 403, "Forbidden", "{\"error\":\"host not allowed\"}");
        } else if (h->token[0] &&
                   (!header(head, "Authorization", value, sizeof value) ||
                    strncmp(value, "Bearer ", 7) != 0 || !same_secret(value + 7, h->token))) {
            send_status(c->s, 401, "Unauthorized", "{\"error\":\"missing or wrong token\"}");
        } else if (strcmp(path, "/mcp") != 0 && strcmp(path, "/") != 0) {
            send_status(c->s, 404, "Not Found", "{\"error\":\"the MCP endpoint is /mcp\"}");
        } else if (strcmp(method, "POST") != 0) {
            /* no server-initiated stream (GET) and no sessions to end (DELETE) */
            send_status(c->s, 405, "Method Not Allowed", NULL);
        } else if ((long long)need > h->limits.http_max_body) {
            send_status(c->s, 413, "Payload Too Large", NULL);
        } else {
            /* read the rest of the body */
            /* the buffer grows as data arrives: a large Content-Length alone reserves nothing */
            size_t have = len - head_len;
            size_t room = need < 1048576 ? need : 1048576;
            room = room > have ? room : have;
            char *data = (char *)malloc(room + 1);
            if (data) {
                memcpy(data, body, have < need ? have : need);
                while (have < need) {
                    if (have == room) {
                        const size_t grown_size = room * 2 < need ? room * 2 : need;
                        char *grown = (char *)realloc(data, grown_size + 1);
                        if (!grown) {
                            break;
                        }
                        data = grown;
                        room = grown_size;
                    }
                    const size_t want = room - have > 1048576 ? 1048576 : room - have;
                    const int k = (int)recv(c->s, data + have, (int)want, 0);
                    if (k <= 0) {
                        break;
                    }
                    have += (size_t)k;
                }
                data[have < need ? have : need] = '\0';
                if (have >= need) {
                    handle_post(c, head, data, need);
                } else {
                    send_status(c->s, 400, "Bad Request", NULL);
                }
                free(data);
            }
        }
        free(head);
    }
done:
    free(buf);
    close_gracefully(c->s);
    hem_cond_destroy(&c->cond);
    hem_mutex_destroy(&c->lock);
    free(c);
    hem_mutex_lock(&h->lock);
    h->conns--;
    hem_cond_broadcast(&h->cond);
    hem_mutex_unlock(&h->lock);
}

static void accept_thread(void *arg) {
    McpHttp *h = (McpHttp *)arg;
    while (!h->stop) {
        Sock s = accept(h->listener, NULL, NULL);
        if (s == BAD_SOCK) {
            if (h->stop) {
                break;
            }
            hem_sleep_ms(10);
            continue;
        }
        Conn *c = (Conn *)calloc(1, sizeof *c);
        if (!c) {
            close_sock(s);
            continue;
        }
        hem_mutex_lock(&h->lock);
        const int busy = h->conns >= h->limits.http_max_conns;
        hem_mutex_unlock(&h->lock);
        if (busy) {
            send_status(s, 503, "Service Unavailable", "{\"error\":\"too many connections\"}");
            close_sock(s);
            free(c);
            continue;
        }
        set_read_timeout(s, h->limits.http_read_timeout_s);
        c->ch.send = conn_send;
        c->ch.done = conn_done;
        c->http = h;
        c->s = s;
        hem_mutex_init(&c->lock);
        hem_cond_init(&c->cond);
        hem_mutex_lock(&h->lock);
        h->conns++;
        hem_mutex_unlock(&h->lock);
        if (hem_thread_start_detached(conn_thread, c) != 0) {
            close_sock(s);
            hem_mutex_lock(&h->lock);
            h->conns--;
            hem_mutex_unlock(&h->lock);
            free(c);
        }
    }
}

/* ------------------------------------------------------------------ start / stop */

McpHttp *mcp_http_start(const McpConfig *cfg, int port, const char *token, char *err,
                        size_t err_size) {
#if defined(_WIN32)
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        snprintf(err, err_size, "network start-up failed");
        return NULL;
    }
#else
    /* a client that hangs up must not end the process; this cannot fail for SIGPIPE */
    (void)signal(SIGPIPE, SIG_IGN);
#endif
    Sock s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == BAD_SOCK) {
        snprintf(err, err_size, "cannot create a socket");
        return NULL;
    }
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(s, 16) != 0) {
        close_sock(s);
        snprintf(err, err_size, "cannot listen on 127.0.0.1:%d (in use?)", port);
        return NULL;
    }
    socklen_t alen = sizeof addr;
    getsockname(s, (struct sockaddr *)&addr, &alen);
    McpHttp *h = (McpHttp *)calloc(1, sizeof *h);
    if (!h) {
        close_sock(s);
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    h->listener = s;
    h->port = ntohs(addr.sin_port);
    snprintf(h->token, sizeof h->token, "%s", token ? token : "");
    h->limits = cfg->limits;
    mcp_limits_resolve(&h->limits);
    hem_mutex_init(&h->lock);
    hem_cond_init(&h->cond);
    h->srv = mcp_server_create(cfg, NULL);
    if (!h->srv || hem_thread_start(&h->thread, accept_thread, h) != 0) {
        mcp_server_destroy(h->srv);
        close_sock(s);
        free(h);
        snprintf(err, err_size, "cannot start the server");
        return NULL;
    }
    return h;
}

int mcp_http_port(const McpHttp *h) {
    return h->port;
}

long mcp_http_requests(const McpHttp *h) {
    return h->requests;
}

McpServer *mcp_http_server(McpHttp *h) {
    return h->srv;
}

void mcp_http_stop(McpHttp *h) {
    if (!h) {
        return;
    }
    h->stop = 1;
#if defined(_WIN32)
    closesocket(h->listener);
#else
    shutdown(h->listener, SHUT_RDWR);
    close(h->listener);
#endif
    hem_thread_join(h->thread);
    /* cancel running calls so open connections finish, wait for them, then free */
    mcp_server_cancel_all(h->srv);
    hem_mutex_lock(&h->lock);
    while (h->conns > 0) {
        hem_cond_wait(&h->cond, &h->lock, 200);
    }
    hem_mutex_unlock(&h->lock);
    mcp_server_destroy(h->srv);
    hem_cond_destroy(&h->cond);
    hem_mutex_destroy(&h->lock);
    free(h);
}

int mcp_http_serve(const McpConfig *cfg, int port, const char *token) {
    char err[256];
    McpHttp *h = mcp_http_start(cfg, port, token, err, sizeof err);
    if (!h) {
        fprintf(stderr, "hem-mcp: %s\n", err);
        return 1;
    }
    fprintf(stderr, "hem-mcp: serving MCP at http://127.0.0.1:%d/mcp%s\n", h->port,
            h->token[0] ? " (bearer token required)" : "");
    for (;;) {
        hem_sleep_ms(1000);
    }
}
