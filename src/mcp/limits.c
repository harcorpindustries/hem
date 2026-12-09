/*
 * Safety limits of the MCP server (mcp.h): defaults, flags, environment variables and their
 * report in the server's capabilities.
 */
#include "mcp/internal.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const mcp_limit_names[] = {"max_calls",
                                       "max_jobs",
                                       "max_file",
                                       "max_worlds",
                                       "max_windows",
                                       "max_library",
                                       "max_subscriptions",
                                       "page_size",
                                       "http_max_conns",
                                       "http_max_body",
                                       "http_read_timeout_s",
                                       NULL};

void mcp_limits_defaults(McpLimits *l) {
    l->max_calls = 256;
    l->max_jobs = 1024;
    l->max_file = 1LL << 30;
    l->max_worlds = 64;
    l->max_windows = 1000000000LL;
    l->max_library = 4096;
    l->max_subscriptions = 4096;
    l->page_size = 100000;
    l->http_max_conns = 256;
    l->http_max_body = 256LL << 20;
    l->http_read_timeout_s = 60;
}

void mcp_limits_resolve(McpLimits *l) {
    McpLimits d;
    mcp_limits_defaults(&d);
#define FILL(f)                                                                                    \
    if (l->f <= 0) {                                                                               \
        l->f = d.f;                                                                                \
    }
    FILL(max_calls)
    FILL(max_jobs)
    FILL(max_file)
    FILL(max_worlds)
    FILL(max_windows)
    FILL(max_library)
    FILL(max_subscriptions)
    FILL(page_size)
    FILL(http_max_conns)
    FILL(http_max_body)
    FILL(http_read_timeout_s)
#undef FILL
}

/* A whole number in [1, hi]. */
static int parse_count(const char *v, long long hi, long long *out) {
    if (!v || !*v) {
        return -1;
    }
    char *end = NULL;
    errno = 0;
    const double d = strtod(v, &end); /* accepts 1e9 */
    if (errno || end == v || *end || !(d >= 1.0) || d > (double)hi || d != floor(d)) {
        return -1;
    }
    *out = (long long)d;
    return 0;
}

int mcp_limits_set(McpLimits *l, const char *name, const char *value, char *err, size_t err_size) {
    char key[64];
    size_t i = 0;
    for (; name && name[i] && i + 1 < sizeof key; ++i) {
        key[i] = name[i] == '-' ? '_' : name[i];
    }
    key[i] = 0;
    long long v = 0;
    struct {
        const char *name;
        long long hi;
    } const k[] = {
        {"max_calls", 1000000},          {"max_jobs", 1000000},          {"max_file", 1LL << 50},
        {"max_worlds", 100000},          {"max_windows", 1LL << 52},     {"max_library", 10000000},
        {"max_subscriptions", 10000000}, {"page_size", 100000000},       {"http_max_conns", 100000},
        {"http_max_body", 1LL << 50},    {"http_read_timeout_s", 86400},
    };
    for (size_t j = 0; j < sizeof k / sizeof k[0]; ++j) {
        if (strcmp(key, k[j].name) != 0) {
            continue;
        }
        if (parse_count(value, k[j].hi, &v) != 0) {
            snprintf(err, err_size, "%s must be a whole number 1 .. %lld", key, k[j].hi);
            return -1;
        }
        switch (j) {
        case 0:
            l->max_calls = (int)v;
            break;
        case 1:
            l->max_jobs = (int)v;
            break;
        case 2:
            l->max_file = v;
            break;
        case 3:
            l->max_worlds = (int)v;
            break;
        case 4:
            l->max_windows = v;
            break;
        case 5:
            l->max_library = (int)v;
            break;
        case 6:
            l->max_subscriptions = (int)v;
            break;
        case 7:
            l->page_size = (int)v;
            break;
        case 8:
            l->http_max_conns = (int)v;
            break;
        case 9:
            l->http_max_body = v;
            break;
        default:
            l->http_read_timeout_s = (int)v;
            break;
        }
        return 0;
    }
    snprintf(err, err_size, "unknown limit '%s'", name ? name : "");
    return -1;
}

int mcp_limits_from_env(McpLimits *l, char *err, size_t err_size) {
    for (int i = 0; mcp_limit_names[i]; ++i) {
        char var[96];
        snprintf(var, sizeof var, "HEM_MCP_%s", mcp_limit_names[i]);
        for (char *p = var; *p; ++p) {
            if (*p >= 'a' && *p <= 'z') {
                *p = (char)(*p - 'a' + 'A');
            }
        }
        const char *v = getenv(var);
        if (v && *v) {
            char e[256];
            if (mcp_limits_set(l, mcp_limit_names[i], v, e, sizeof e) != 0) {
                snprintf(err, err_size, "%s: %s", var, e);
                return -1;
            }
        }
    }
    return 0;
}

cJSON *mcp_limits_json(const McpLimits *l) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "max_calls", l->max_calls);
    cJSON_AddNumberToObject(o, "max_jobs", l->max_jobs);
    cJSON_AddNumberToObject(o, "max_file", (double)l->max_file);
    cJSON_AddNumberToObject(o, "max_worlds", l->max_worlds);
    cJSON_AddNumberToObject(o, "max_windows", (double)l->max_windows);
    cJSON_AddNumberToObject(o, "max_library", l->max_library);
    cJSON_AddNumberToObject(o, "max_subscriptions", l->max_subscriptions);
    cJSON_AddNumberToObject(o, "page_size", l->page_size);
    cJSON_AddNumberToObject(o, "http_max_conns", l->http_max_conns);
    cJSON_AddNumberToObject(o, "http_max_body", (double)l->http_max_body);
    cJSON_AddNumberToObject(o, "http_read_timeout_s", l->http_read_timeout_s);
    return o;
}

/* ------------------------------------------------------------------ paging */

int mcp_cursor(const cJSON *args, const char *key, long long *out, McpResult *r) {
    *out = 0;
    const cJSON *c = cJSON_GetObjectItemCaseSensitive(args, key);
    if (!c || cJSON_IsNull(c)) {
        return 0;
    }
    const char *s = cJSON_IsString(c) ? c->valuestring : NULL;
    char buf[32];
    if (cJSON_IsNumber(c)) {
        snprintf(buf, sizeof buf, "%.0f", c->valuedouble);
        s = buf;
    }
    char *end = NULL;
    const long long v = s ? strtoll(s, &end, 10) : -1;
    if (!s || end == s || *end || v < 0) {
        return mcp_fail(r, "%s must be a cursor from an earlier answer", key);
    }
    *out = v;
    return 0;
}

void mcp_next_cursor(cJSON *obj, const char *key, long long next, long long total) {
    if (next < total) {
        char buf[32];
        snprintf(buf, sizeof buf, "%lld", next);
        cJSON_AddStringToObject(obj, key, buf);
    }
}
