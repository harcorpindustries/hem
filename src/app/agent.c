#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "app/agent.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/app.h"
#include "mcp/http.h"
#include "platform/thread.h"

#define HEM_AGENT_DEFAULT_PORT 47800

typedef struct HemAgent {
    McpHttp *http;
    McpHostScene host;
    HemMutex serial; /* one request at a time */
    HemMutex lock;
    HemCond cond;
    /* the request waiting for the main loop */
    HemAgentKind kind;
    const char *in;
    const char *step; /* HEM_AGENT_SET: {label, calls}, or NULL */
    char *out;
    size_t out_size;
    char path[1024];
    char err[512];
    int rc, done;
    volatile int alive; /* the main loop serves requests */
    int port;
    char token[40];
    double last_use;
    /* the UI tree (agent_ui.c) */
    int deferred;      /* the request waits for more frames */
    double ui_until;   /* build the trees until then (an agent read them lately) */
    int ui_watched;    /* a client subscribes to hem://ui/tree */
    double ui_checked; /* when that was last looked up */
    int ui_dirty;      /* a tree changed since subscribers were last told */
    double ui_told;    /* when they were last told */
} HemAgent;

#define UI_WANTED_S   30.0 /* the trees are built this long after an agent last read them */
#define UI_DEBOUNCE_S 0.25 /* subscribers are told at most this often (s) */

static HemAgent *g_agent; /* one link per app */

/* Hand a request to the main loop and wait for it (`step`: what a scene change is, or NULL). */
static int marshal_step(HemAgentKind kind, const char *in, const char *step, char **out,
                        size_t *out_size, char *path, size_t path_size, char *err,
                        size_t err_size) {
    HemAgent *a = g_agent;
    if (!a) {
        snprintf(err, err_size, "the app is closing");
        return -1;
    }
    hem_mutex_lock(&a->serial);
    hem_mutex_lock(&a->lock);
    a->kind = kind;
    a->in = in;
    a->step = step;
    a->out = NULL;
    a->out_size = 0;
    a->path[0] = '\0';
    a->err[0] = '\0';
    a->rc = -1;
    a->done = 0;
    a->last_use = hem_clock_seconds();
    glfwPostEmptyEvent(); /* wake the main loop */
    while (!a->done && a->alive) {
        hem_cond_wait(&a->cond, &a->lock, 500);
    }
    const int rc = a->done ? a->rc : -1;
    if (out) {
        *out = a->out;
    } else {
        free(a->out);
    }
    if (out_size) {
        *out_size = a->out_size;
    }
    if (path) {
        snprintf(path, path_size, "%s", a->path);
    }
    snprintf(err, err_size, "%s", a->done ? a->err : "the app is closing");
    a->kind = HEM_AGENT_NONE;
    a->in = NULL;
    a->step = NULL;
    a->out = NULL;
    hem_mutex_unlock(&a->lock);
    hem_mutex_unlock(&a->serial);
    return rc;
}

static int marshal(HemAgentKind kind, const char *in, char **out, size_t *out_size, char *path,
                   size_t path_size, char *err, size_t err_size) {
    return marshal_step(kind, in, NULL, out, out_size, path, path_size, err, err_size);
}

const char *hem_agent_step(void) {
    return g_agent && g_agent->kind == HEM_AGENT_SET ? g_agent->step : NULL;
}

static char *host_get(void *user, char *path, size_t path_size) {
    (void)user;
    char *out = NULL;
    char err[512];
    if (marshal(HEM_AGENT_GET, NULL, &out, NULL, path, path_size, err, sizeof err) != 0) {
        free(out);
        return NULL;
    }
    return out;
}

static int host_set(void *user, const char *json, char *err, size_t err_size) {
    (void)user;
    return marshal(HEM_AGENT_SET, json, NULL, NULL, NULL, 0, err, err_size);
}

static int host_set_step(void *user, const char *json, const char *step, char *err,
                         size_t err_size) {
    (void)user;
    return marshal_step(HEM_AGENT_SET, json, step, NULL, NULL, NULL, 0, err, err_size);
}

static int host_save(void *user, const char *path, char *err, size_t err_size) {
    (void)user;
    return marshal(HEM_AGENT_SAVE, path, NULL, NULL, NULL, 0, err, err_size);
}

static char *host_control(void *user, const char *request, char *err, size_t err_size) {
    (void)user;
    char *out = NULL;
    if (marshal(HEM_AGENT_CONTROL, request, &out, NULL, NULL, 0, err, err_size) != 0) {
        free(out);
        return NULL;
    }
    return out;
}

static unsigned char *host_shot(void *user, size_t *size, char *err, size_t err_size) {
    (void)user;
    char *out = NULL;
    if (marshal(HEM_AGENT_SHOT, NULL, &out, size, NULL, 0, err, err_size) != 0) {
        free(out);
        return NULL;
    }
    return (unsigned char *)out;
}

static char *host_ui(void *user, const char *request, char *err, size_t err_size) {
    (void)user;
    char *out = NULL;
    if (marshal(HEM_AGENT_UI, request, &out, NULL, NULL, 0, err, err_size) != 0) {
        free(out);
        return NULL;
    }
    return out;
}

int hem_agent_start(App *app, int port) {
    if (g_agent) {
        return 0;
    }
    HemAgent *a = (HemAgent *)calloc(1, sizeof *a);
    if (!a) {
        return -1;
    }
    hem_mutex_init(&a->serial);
    hem_mutex_init(&a->lock);
    hem_cond_init(&a->cond);
    a->alive = 1;
    a->last_use = -1.0;
    /* HEM_AGENT_TOKEN fixes the token (scripts, and clients that keep their configuration
     * across launches); otherwise a new random one per start */
    const char *fixed = getenv("HEM_AGENT_TOKEN");
    const size_t fixed_len = fixed ? strlen(fixed) : 0;
    if (fixed_len >= 16 && fixed_len < sizeof a->token) {
        memcpy(a->token, fixed, fixed_len + 1);
    } else if (mcp_random_token(a->token, sizeof a->token) != 0) {
        HEM_FAIL("agent link: no random source for the access token");
        hem_cond_destroy(&a->cond);
        hem_mutex_destroy(&a->lock);
        hem_mutex_destroy(&a->serial);
        free(a);
        return -1;
    }
    a->host.id = "app";
    a->host.get_json = host_get;
    a->host.set_json = host_set;
    a->host.set_step = host_set_step;
    a->host.save = host_save;
    a->host.control = host_control;
    a->host.screenshot = host_shot;
    a->host.ui = host_ui;
    a->host.user = app;
    g_agent = a;

    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    char out_dir[1024];
    const char *home = getenv("HOME");
#if defined(_WIN32)
    if (!home || !home[0]) {
        home = getenv("USERPROFILE");
    }
#endif
    snprintf(out_dir, sizeof out_dir, "%s/hem-results", home && home[0] ? home : ".");
    cfg.out_dir = out_dir;
    cfg.examples_dir = app->examples_dir[0] ? app->examples_dir : NULL;
    cfg.backend = HEM_BACKEND_AUTO;
    cfg.max_jobs = 1;
    cfg.host = &a->host;
    char err[256];
    const int want = port > 0 ? port : HEM_AGENT_DEFAULT_PORT;
    a->http = mcp_http_start(&cfg, want, a->token, err, sizeof err);
    if (!a->http && port <= 0) {
        a->http = mcp_http_start(&cfg, 0, a->token, err, sizeof err); /* any free port */
    }
    if (!a->http) {
        HEM_FAIL("agent link: %s", err);
        g_agent = NULL;
        hem_cond_destroy(&a->cond);
        hem_mutex_destroy(&a->lock);
        hem_mutex_destroy(&a->serial);
        free(a);
        return -1;
    }
    a->port = mcp_http_port(a->http);
    /* the token is shown in the agent card, not written to the log */
    HEM_INFO("agent link on http://127.0.0.1:%d/mcp", a->port);
    return 0;
}

void hem_agent_stop(App *app) {
    (void)app;
    HemAgent *a = g_agent;
    if (!a) {
        return;
    }
    /* release a request that waits for the main loop, then stop the server */
    hem_mutex_lock(&a->lock);
    a->alive = 0;
    hem_cond_broadcast(&a->cond);
    hem_mutex_unlock(&a->lock);
    mcp_http_stop(a->http);
    g_agent = NULL;
    hem_cond_destroy(&a->cond);
    hem_mutex_destroy(&a->lock);
    hem_mutex_destroy(&a->serial);
    free(a);
    HEM_INFO("agent link stopped");
}

int hem_agent_running(const App *app) {
    (void)app;
    return g_agent != NULL;
}

int hem_agent_port(const App *app) {
    (void)app;
    return g_agent ? g_agent->port : 0;
}

const char *hem_agent_token(const App *app) {
    (void)app;
    return g_agent ? g_agent->token : "";
}

long hem_agent_requests(const App *app) {
    (void)app;
    return g_agent ? mcp_http_requests(g_agent->http) : 0;
}

double hem_agent_idle(const App *app) {
    (void)app;
    if (!g_agent || g_agent->last_use < 0.0) {
        return 1e9;
    }
    return hem_clock_seconds() - g_agent->last_use;
}

void hem_agent_config(const App *app, char *out, size_t size) {
    snprintf(out, size,
             "{\n  \"mcpServers\": {\n    \"hem-app\": {\n      \"type\": \"http\",\n"
             "      \"url\": \"http://127.0.0.1:%d/mcp\",\n      \"headers\": {\n"
             "        \"Authorization\": \"Bearer %s\"\n      }\n    }\n  }\n}\n",
             hem_agent_port(app), hem_agent_token(app));
}

void hem_agent_frame(App *app) {
    HemAgent *a = g_agent;
    if (!a) {
        return;
    }
    const double now = hem_clock_seconds();
    hem_mutex_lock(&a->lock);
    if (a->kind != HEM_AGENT_NONE && !a->done) {
        char *out = NULL;
        size_t out_size = 0;
        if (a->kind == HEM_AGENT_UI) {
            a->ui_until = now + UI_WANTED_S;
            a->rc = hem_app_agent_ui(app, a->in, !a->deferred, &out, a->err, sizeof a->err);
            out_size = out ? strlen(out) : 0;
        } else {
            a->rc = hem_app_agent_request(app, a->kind, a->in, &out, &out_size, a->path,
                                          sizeof a->path, a->err, sizeof a->err);
        }
        if (a->rc == 1) { /* it needs another frame: draw one soon */
            a->deferred = 1;
            app->t_active = glfwGetTime();
            glfwPostEmptyEvent();
        } else {
            a->deferred = 0;
            a->out = out;
            a->out_size = out_size;
            a->done = 1;
            a->last_use = hem_clock_seconds();
            hem_cond_broadcast(&a->cond);
        }
    }
    hem_mutex_unlock(&a->lock);
    /* subscribers of the UI tree: who watches (looked up twice a second), and the news */
    McpServer *srv = mcp_http_server(a->http);
    if (now - a->ui_checked >= 0.5) {
        a->ui_checked = now;
        a->ui_watched = srv && mcp_server_watched(srv, HEM_AGENT_UI_URI);
    }
    if (a->ui_dirty && !a->ui_watched) {
        a->ui_dirty = 0;
    } else if (a->ui_dirty && now - a->ui_told >= UI_DEBOUNCE_S) {
        a->ui_dirty = 0;
        a->ui_told = now;
        mcp_server_notify_updated(srv, HEM_AGENT_UI_URI);
    } else if (a->ui_dirty) {
        app->t_active = glfwGetTime(); /* keep drawing frames until the news goes out */
    }
}

int hem_agent_wants_ui(const App *app) {
    (void)app;
    const HemAgent *a = g_agent;
    return a && (a->ui_watched || hem_clock_seconds() < a->ui_until || a->deferred);
}

void hem_agent_ui_changed(App *app) {
    (void)app;
    if (g_agent && g_agent->ui_watched) {
        g_agent->ui_dirty = 1;
    }
}
