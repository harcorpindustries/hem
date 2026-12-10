/*
 * MCP protocol revision 2026-07-28 next to the handshake revisions (src/mcp/server.c):
 *   - server/discover; per-request _meta (version, client capabilities, log level) and the
 *     errors for a missing field, an unsupported version and a method of the earlier revisions
 *   - resultType and serverInfo on results; ttlMs and cacheScope on list and read results
 *   - resource not found: -32602 for a modern request, -32002 for a handshake-era one
 *   - subscriptions/listen: acknowledged first, notifications tagged with the subscription id,
 *     cancellation ends it, server shutdown answers it
 *   - the transport pre-check (HTTP statuses)
 *   - every tool's inputSchema, and every option set's schema, is valid JSON Schema 2020-12
 *     (a structural check of the keywords and their values)
 *
 * usage: test_mcp_modern OUT_DIR
 */
#include "hem_test.h"

#include <cJSON.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "mcp/mcp.h"
#include "platform/thread.h"

typedef struct Cap {
    McpChannel ch;
    HemMutex lock;
    HemCond cond;
    cJSON *msgs;
} Cap;

static void cap_send(McpChannel *ch, const char *json) {
    Cap *c = (Cap *)ch;
    cJSON *m = cJSON_Parse(json);
    hem_mutex_lock(&c->lock);
    if (m) {
        cJSON_AddItemToArray(c->msgs, m);
    }
    hem_cond_broadcast(&c->cond);
    hem_mutex_unlock(&c->lock);
}

static int g_id = 1;

static const char *k_meta = "\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\","
                            "\"io.modelcontextprotocol/clientInfo\":{\"name\":\"t\",\"version\":"
                            "\"1\"},\"io.modelcontextprotocol/clientCapabilities\":{}}";

/* Send {id, method, params} and wait for its response (detached from the log). */
static cJSON *send_wait(McpServer *srv, Cap *c, int id, const char *method, const char *params) {
    const size_t n = strlen(params) + strlen(method) + 128;
    char *msg = (char *)malloc(n);
    snprintf(msg, n, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"%s\",\"params\":%s}", id, method,
             params);
    mcp_server_handle(srv, msg, &c->ch);
    free(msg);
    const double end = hem_clock_seconds() + 300.0;
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    while (!found && hem_clock_seconds() < end) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id &&
                !cJSON_GetObjectItemCaseSensitive(m, "method")) {
                found = cJSON_DetachItemViaPointer(c->msgs, m);
                break;
            }
        }
        if (!found) {
            hem_cond_wait(&c->cond, &c->lock, 200);
        }
    }
    hem_mutex_unlock(&c->lock);
    CHECK(found != NULL);
    return found;
}

/* A modern request: `fields` are the params' other members (may be ""). */
static cJSON *modern(McpServer *srv, Cap *c, const char *method, const char *fields) {
    char params[4096];
    snprintf(params, sizeof params, "{%s%s%s}", k_meta, fields[0] ? "," : "", fields);
    return send_wait(srv, c, ++g_id, method, params);
}

static const cJSON *get(const cJSON *o, const char *key) {
    return cJSON_GetObjectItemCaseSensitive(o, key);
}

static double num(const cJSON *o, const char *key) {
    const cJSON *v = get(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : -1.0;
}

static const char *str(const cJSON *o, const char *key) {
    const cJSON *v = get(o, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}

static int error_code(const cJSON *r) {
    return (int)num(get(r, "error"), "code");
}

/* resultType complete and the server's identity in _meta */
static void check_modern_result(const cJSON *r) {
    const cJSON *res = get(r, "result");
    CHECK(strcmp(str(res, "resultType"), "complete") == 0);
    CHECK(strcmp(str(get(get(res, "_meta"), "io.modelcontextprotocol/serverInfo"), "name"),
                 "hem") == 0);
}

static void check_cacheable(const cJSON *r) {
    const cJSON *res = get(r, "result");
    CHECK(num(res, "ttlMs") >= 0.0);
    CHECK(strcmp(str(res, "cacheScope"), "private") == 0);
}

static int count_method(Cap *c, const char *method) {
    int n = 0;
    hem_mutex_lock(&c->lock);
    for (cJSON *m = c->msgs->child; m; m = m->next) {
        n += strcmp(str(m, "method"), method) == 0;
    }
    hem_mutex_unlock(&c->lock);
    return n;
}

/* notifications/resources/updated for uri tagged with subscription id `sub` */
static int updates(Cap *c, const char *uri, int sub) {
    int n = 0;
    hem_mutex_lock(&c->lock);
    for (cJSON *m = c->msgs->child; m; m = m->next) {
        const cJSON *p = get(m, "params");
        n += strcmp(str(m, "method"), "notifications/resources/updated") == 0 &&
             strcmp(str(p, "uri"), uri) == 0 &&
             num(get(p, "_meta"), "io.modelcontextprotocol/subscriptionId") == sub;
    }
    hem_mutex_unlock(&c->lock);
    return n;
}

/* ------------------------------------------------------------------ JSON Schema 2020-12 */

static const char *const k_types[] = {"null",   "boolean", "object",  "array",
                                      "number", "string",  "integer", NULL};

static int in(const char *const *list, const char *s) {
    for (int i = 0; list[i]; ++i) {
        if (strcmp(list[i], s) == 0) {
            return 1;
        }
    }
    return 0;
}

static int g_schema_errors;

static void bad(const char *path, const char *what) {
    fprintf(stderr, "schema %s: %s\n", path, what);
    g_schema_errors++;
}

static int is_nonneg_int(const cJSON *v) {
    return cJSON_IsNumber(v) && v->valuedouble >= 0.0 && floor(v->valuedouble) == v->valuedouble;
}

/* A value fits a single declared type. */
static int fits(const char *type, const cJSON *v) {
    if (strcmp(type, "null") == 0) {
        return cJSON_IsNull(v);
    }
    if (strcmp(type, "boolean") == 0) {
        return cJSON_IsBool(v);
    }
    if (strcmp(type, "object") == 0) {
        return cJSON_IsObject(v);
    }
    if (strcmp(type, "array") == 0) {
        return cJSON_IsArray(v);
    }
    if (strcmp(type, "number") == 0) {
        return cJSON_IsNumber(v);
    }
    if (strcmp(type, "integer") == 0) {
        return cJSON_IsNumber(v) && floor(v->valuedouble) == v->valuedouble;
    }
    return cJSON_IsString(v);
}

static void check_schema(const cJSON *s, const char *path, int strict, int depth);

static void check_sub(const cJSON *s, const char *path, const char *key, int strict, int depth) {
    char p[512];
    snprintf(p, sizeof p, "%s/%s", path, key);
    check_schema(s, p, strict, depth + 1);
}

static void check_schema_map(const cJSON *m, const char *path, const char *key, int strict,
                             int depth) {
    if (!cJSON_IsObject(m)) {
        bad(path, "a map of schemas must be an object");
        return;
    }
    for (const cJSON *e = m->child; e; e = e->next) {
        char p[512];
        snprintf(p, sizeof p, "%s/%s/%s", path, key, e->string);
        check_schema(e, p, strict, depth + 1);
    }
}

static void check_schema_list(const cJSON *a, const char *path, const char *key, int strict,
                              int depth) {
    if (!cJSON_IsArray(a) || cJSON_GetArraySize(a) == 0) {
        bad(path, "a list of schemas must be a non-empty array");
        return;
    }
    int i = 0;
    for (const cJSON *e = a->child; e; e = e->next, ++i) {
        char p[512];
        snprintf(p, sizeof p, "%s/%s/%d", path, key, i);
        check_schema(e, p, strict, depth + 1);
    }
}

/* `strict`: keywords outside the 2020-12 vocabularies (other than x-...) are errors. Without
 * it they are annotations, which the dialect allows. */
static void check_schema(const cJSON *s, const char *path, int strict, int depth) {
    static const char *const k_strings[] = {
        "title", "description", "$comment", "$id",    "$anchor",         "$dynamicAnchor",
        "$ref",  "$dynamicRef", "pattern",  "format", "contentEncoding", "contentMediaType",
        NULL};
    static const char *const k_counts[] = {"maxLength",     "minLength",     "maxItems",
                                           "minItems",      "maxContains",   "minContains",
                                           "maxProperties", "minProperties", NULL};
    static const char *const k_bounds[] = {"maximum", "exclusiveMaximum", "minimum",
                                           "exclusiveMinimum", NULL};
    static const char *const k_flags[] = {"uniqueItems", "deprecated", "readOnly", "writeOnly",
                                          NULL};
    static const char *const k_one[] = {"additionalProperties",
                                        "propertyNames",
                                        "items",
                                        "contains",
                                        "unevaluatedItems",
                                        "unevaluatedProperties",
                                        "not",
                                        "if",
                                        "then",
                                        "else",
                                        "contentSchema",
                                        NULL};
    static const char *const k_lists[] = {"prefixItems", "allOf", "anyOf", "oneOf", NULL};
    static const char *const k_maps[] = {"properties", "patternProperties", "$defs",
                                         "dependentSchemas", NULL};
    static const char *const k_any[] = {"const", "default", NULL};
    if (depth > 32) {
        bad(path, "nested too deeply");
        return;
    }
    if (cJSON_IsBool(s)) {
        return; /* true / false are schemas */
    }
    if (!cJSON_IsObject(s)) {
        bad(path, "a schema must be an object or a boolean");
        return;
    }
    for (const cJSON *k = s->child; k; k = k->next) {
        const char *key = k->string;
        if (in(k_strings, key)) {
            if (!cJSON_IsString(k)) {
                bad(path, key);
            }
        } else if (strcmp(key, "$schema") == 0) {
            if (strcmp(cJSON_IsString(k) ? k->valuestring : "",
                       "https://json-schema.org/draft/2020-12/schema") != 0) {
                bad(path, "$schema names another dialect");
            }
        } else if (in(k_counts, key)) {
            if (!is_nonneg_int(k)) {
                bad(path, key);
            }
        } else if (in(k_bounds, key)) {
            if (!cJSON_IsNumber(k)) {
                bad(path, "bounds are numbers (a boolean exclusive bound is draft 4)");
            }
        } else if (strcmp(key, "multipleOf") == 0) {
            if (!cJSON_IsNumber(k) || k->valuedouble <= 0.0) {
                bad(path, "multipleOf must be a number above zero");
            }
        } else if (in(k_flags, key)) {
            if (!cJSON_IsBool(k)) {
                bad(path, key);
            }
        } else if (strcmp(key, "type") == 0) {
            if (cJSON_IsString(k)) {
                if (!in(k_types, k->valuestring)) {
                    bad(path, "unknown type");
                }
            } else if (cJSON_IsArray(k) && cJSON_GetArraySize(k) > 0) {
                for (const cJSON *t = k->child; t; t = t->next) {
                    if (!cJSON_IsString(t) || !in(k_types, t->valuestring)) {
                        bad(path, "unknown type in a type list");
                    }
                    for (const cJSON *u = t->next; u; u = u->next) {
                        if (cJSON_Compare(t, u, 1)) {
                            bad(path, "type list with a repeat");
                        }
                    }
                }
            } else {
                bad(path, "type must be a type name or a list of them");
            }
        } else if (strcmp(key, "enum") == 0 || strcmp(key, "examples") == 0) {
            if (!cJSON_IsArray(k)) {
                bad(path, key);
            }
        } else if (strcmp(key, "required") == 0) {
            if (!cJSON_IsArray(k)) {
                bad(path, "required must be an array");
                continue;
            }
            const cJSON *props = get(s, "properties");
            const int patterned = get(s, "patternProperties") != NULL;
            for (const cJSON *r = k->child; r; r = r->next) {
                if (!cJSON_IsString(r)) {
                    bad(path, "required holds names");
                    continue;
                }
                for (const cJSON *u = r->next; u; u = u->next) {
                    if (cJSON_Compare(r, u, 1)) {
                        bad(path, "required names a property twice");
                    }
                }
                if (props && !patterned && !get(props, r->valuestring)) {
                    bad(path, "required names a property that is not in properties");
                }
            }
        } else if (strcmp(key, "dependentRequired") == 0) {
            if (!cJSON_IsObject(k)) {
                bad(path, key);
            }
        } else if (in(k_one, key)) {
            if (strcmp(key, "items") == 0 && cJSON_IsArray(k)) {
                bad(path, "items as an array is draft 7 (prefixItems in 2020-12)");
                continue;
            }
            check_sub(k, path, key, strict, depth);
        } else if (in(k_lists, key)) {
            check_schema_list(k, path, key, strict, depth);
        } else if (in(k_maps, key)) {
            check_schema_map(k, path, key, strict, depth);
        } else if (in(k_any, key) || strncmp(key, "x-", 2) == 0) {
            /* any value */
        } else if (strcmp(key, "definitions") == 0 || strcmp(key, "dependencies") == 0) {
            bad(path, "draft 7 keyword (2020-12: $defs, dependentRequired/dependentSchemas)");
        } else if (strict) {
            bad(path, key);
        }
    }
    /* a single declared type: default and enum values fit it */
    const cJSON *type = get(s, "type");
    if (cJSON_IsString(type) && in(k_types, type->valuestring)) {
        const cJSON *def = get(s, "default");
        if (def && !fits(type->valuestring, def)) {
            bad(path, "default does not fit the type");
        }
        const cJSON *e = get(s, "enum");
        for (const cJSON *v = cJSON_IsArray(e) ? e->child : NULL; v; v = v->next) {
            if (!fits(type->valuestring, v)) {
                bad(path, "enum value does not fit the type");
            }
        }
    }
}

static void test_schema_checker(void) {
    /* the checker itself tells good from bad */
    static const char *const good[] = {
        "{\"properties\":{\"a\":{\"type\":\"integer\",\"minimum\":0}},\"required\":[\"a\"]}",
        "{\"type\":[\"string\",\"null\"],\"enum\":[\"x\",null]}",
        "{\"prefixItems\":[{\"type\":\"number\"}],\"items\":false}",
        "{\"$defs\":{\"v\":{\"type\":\"number\"}},\"$ref\":\"#/$defs/v\"}", "true"};
    static const char *const nope[] = {
        "{\"type\":\"object\",\"properties\":{},\"required\":[\"a\"]}",
        "{\"type\":\"float\"}",
        "{\"items\":[{\"type\":\"number\"}]}",
        "{\"exclusiveMinimum\":true,\"minimum\":0}",
        "{\"type\":\"integer\",\"default\":0.5}",
        "{\"definitions\":{}}",
        "{\"minLength\":-1}",
        "{\"required\":[\"a\",\"a\"],\"properties\":{\"a\":{}}}",
        "{\"typo\":1}"};
    for (size_t i = 0; i < sizeof good / sizeof good[0]; ++i) {
        cJSON *s = cJSON_Parse(good[i]);
        g_schema_errors = 0;
        check_schema(s, "good", 1, 0);
        CHECK(g_schema_errors == 0);
        cJSON_Delete(s);
    }
    for (size_t i = 0; i < sizeof nope / sizeof nope[0]; ++i) {
        cJSON *s = cJSON_Parse(nope[i]);
        g_schema_errors = 0;
        check_schema(s, "bad", 1, 0);
        CHECK(g_schema_errors > 0);
        cJSON_Delete(s);
    }
    g_schema_errors = 0;
}

/* ------------------------------------------------------------------ tests */

static McpServer *make_server(Cap *c, const char *out) {
    memset(c, 0, sizeof *c);
    c->ch.send = cap_send;
    hem_mutex_init(&c->lock);
    hem_cond_init(&c->cond);
    c->msgs = cJSON_CreateArray();
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = out;
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    return mcp_server_create(&cfg, &c->ch);
}

static void cap_free(Cap *c) {
    cJSON_Delete(c->msgs);
    hem_cond_destroy(&c->cond);
    hem_mutex_destroy(&c->lock);
}

static void test_versions(void) {
    CHECK(strcmp(mcp_protocol_versions[0], "2026-07-28") == 0);
    CHECK(strcmp(mcp_modern_versions[0], "2026-07-28") == 0);
    CHECK(strcmp(mcp_handshake_versions[0], "2025-11-25") == 0);
}

static void test_discover_and_errors(McpServer *srv, Cap *c) {
    cJSON *r = modern(srv, c, "server/discover", "");
    const cJSON *res = get(r, "result");
    check_modern_result(r);
    check_cacheable(r);
    const cJSON *sup = get(res, "supportedVersions");
    int has_modern = 0, has_handshake = 0;
    for (const cJSON *v = sup ? sup->child : NULL; v; v = v->next) {
        has_modern += strcmp(v->valuestring, "2026-07-28") == 0;
        has_handshake += strcmp(v->valuestring, "2025-11-25") == 0;
    }
    CHECK(has_modern == 1 && has_handshake == 1);
    CHECK(cJSON_IsObject(get(get(res, "capabilities"), "tools")));
    CHECK(cJSON_IsTrue(get(get(get(res, "capabilities"), "resources"), "subscribe")));
    CHECK(str(res, "instructions")[0] != '\0');
    cJSON_Delete(r);

    /* server/discover without the per-request fields */
    r = send_wait(srv, c, ++g_id, "server/discover", "{}");
    CHECK(error_code(r) == -32602);
    cJSON_Delete(r);
    /* a version this server does not speak */
    r = send_wait(srv, c, ++g_id, "tools/list",
                  "{\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"1900-01-01\","
                  "\"io.modelcontextprotocol/clientCapabilities\":{}}}");
    CHECK(error_code(r) == -32022);
    const cJSON *data = get(get(r, "error"), "data");
    CHECK(strcmp(str(data, "requested"), "1900-01-01") == 0);
    CHECK(cJSON_GetArraySize(get(data, "supported")) >= 2);
    cJSON_Delete(r);
    /* client capabilities are required */
    r = send_wait(srv, c, ++g_id, "tools/list",
                  "{\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\"}}");
    CHECK(error_code(r) == -32602);
    cJSON_Delete(r);
    /* a log level that does not exist */
    r = modern(srv, c, "tools/list", "\"cursor\":\"0\"");
    CHECK(get(r, "result") != NULL);
    cJSON_Delete(r);
    r = send_wait(srv, c, ++g_id, "tools/list",
                  "{\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\","
                  "\"io.modelcontextprotocol/clientCapabilities\":{},"
                  "\"io.modelcontextprotocol/logLevel\":\"chatty\"}}");
    CHECK(error_code(r) == -32602);
    cJSON_Delete(r);
    /* methods of the handshake revisions are not part of 2026-07-28 */
    static const char *const gone[] = {"ping", "initialize", "logging/setLevel",
                                       "resources/subscribe"};
    for (size_t i = 0; i < sizeof gone / sizeof gone[0]; ++i) {
        r = modern(srv, c, gone[i], "");
        CHECK(error_code(r) == -32601);
        cJSON_Delete(r);
    }
    /* a batch is a handshake-era form */
    char batch[1024];
    snprintf(batch, sizeof batch,
             "[{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/list\",\"params\":{%s}}]", 900,
             k_meta);
    mcp_server_handle(srv, batch, &c->ch);
    r = send_wait(srv, c, ++g_id, "tools/list", "{}"); /* legacy request: answers in order */
    cJSON_Delete(r);
    int found = 0;
    hem_mutex_lock(&c->lock);
    for (cJSON *m = c->msgs->child; m; m = m->next) {
        if (num(m, "id") == 900) {
            found = error_code(m) == -32600;
        }
    }
    hem_mutex_unlock(&c->lock);
    CHECK(found);
}

static void test_precheck(void) {
    static const struct {
        const char *msg;
        int status, modern;
    } k_cases[] = {
        {"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}", 0, 0},
        {"{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}", 0, 0},
        {"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"server/discover\",\"params\":{}}", 400, 1},
        {"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\",\"params\":{\"_meta\":{"
         "\"io.modelcontextprotocol/protocolVersion\":\"1900-01-01\","
         "\"io.modelcontextprotocol/clientCapabilities\":{}}}}",
         400, 1},
        {"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"no/such\",\"params\":{\"_meta\":{"
         "\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\","
         "\"io.modelcontextprotocol/clientCapabilities\":{}}}}",
         404, 1},
        {"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\",\"params\":{\"_meta\":{"
         "\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\","
         "\"io.modelcontextprotocol/clientCapabilities\":{}}}}",
         0, 1},
    };
    for (size_t i = 0; i < sizeof k_cases / sizeof k_cases[0]; ++i) {
        cJSON *m = cJSON_Parse(k_cases[i].msg);
        int modern_req = -1;
        char *err = NULL;
        const int status = mcp_request_precheck(m, &modern_req, &err);
        CHECK(status == k_cases[i].status);
        CHECK(modern_req == k_cases[i].modern);
        CHECK((status != 0) == (err != NULL));
        if (err) {
            cJSON *e = cJSON_Parse(err);
            CHECK(num(e, "id") == 1 && error_code(e) != 0);
            cJSON_Delete(e);
        }
        free(err);
        cJSON_Delete(m);
    }
}

static void test_tools(McpServer *srv, Cap *c) {
    cJSON *r = modern(srv, c, "tools/list", "");
    check_modern_result(r);
    check_cacheable(r);
    const cJSON *tools = get(get(r, "result"), "tools");
    CHECK(cJSON_GetArraySize(tools) >= 30);
    /* every input schema is JSON Schema 2020-12, an object schema, with annotations */
    g_schema_errors = 0;
    for (const cJSON *t = tools ? tools->child : NULL; t; t = t->next) {
        char path[160];
        snprintf(path, sizeof path, "%s.inputSchema", str(t, "name"));
        const cJSON *schema = get(t, "inputSchema");
        CHECK(strcmp(str(schema, "type"), "object") == 0);
        check_schema(schema, path, 1, 0);
        const cJSON *out = get(t, "outputSchema");
        if (out) {
            snprintf(path, sizeof path, "%s.outputSchema", str(t, "name"));
            check_schema(out, path, 1, 0);
        }
        const cJSON *ann = get(t, "annotations");
        CHECK(cJSON_IsBool(get(ann, "readOnlyHint")) && cJSON_IsBool(get(ann, "destructiveHint")));
    }
    CHECK(g_schema_errors == 0);
    /* the same order every time (clients cache the list) */
    cJSON *r2 = modern(srv, c, "tools/list", "");
    const cJSON *again = get(get(r2, "result"), "tools");
    CHECK(cJSON_GetArraySize(again) == cJSON_GetArraySize(tools));
    for (const cJSON *a = tools ? tools->child : NULL, *b = again ? again->child : NULL; a && b;
         a = a->next, b = b->next) {
        CHECK(strcmp(str(a, "name"), str(b, "name")) == 0);
    }
    cJSON_Delete(r2);
    cJSON_Delete(r);

    /* every option set's schema too (annotations such as unit are allowed there) */
    r = modern(srv, c, "tools/call", "\"name\":\"options_schema\",\"arguments\":{}");
    check_modern_result(r);
    const cJSON *sets = get(get(get(r, "result"), "structuredContent"), "sets");
    CHECK(cJSON_GetArraySize(sets) >= 5);
    g_schema_errors = 0;
    for (const cJSON *s = sets ? sets->child : NULL; s; s = s->next) {
        check_schema(get(s, "schema"), str(s, "id"), 0, 0);
    }
    CHECK(g_schema_errors == 0);
    cJSON_Delete(r);

    /* a modern tool call: structured result, no log messages without a log level */
    r = modern(srv, c, "tools/call", "\"name\":\"examples\",\"arguments\":{}");
    check_modern_result(r);
    CHECK(cJSON_GetArraySize(get(get(get(r, "result"), "structuredContent"), "examples")) >= 1);
    cJSON_Delete(r);
    CHECK(count_method(c, "notifications/message") == 0);
    r = modern(srv, c, "tools/call", "\"name\":\"no_such_tool\",\"arguments\":{}");
    CHECK(error_code(r) == -32602);
    cJSON_Delete(r);
}

static void test_resources(McpServer *srv, Cap *c) {
    cJSON *r = modern(srv, c, "resources/list", "");
    check_modern_result(r);
    check_cacheable(r);
    CHECK(num(get(r, "result"), "ttlMs") == 0.0); /* open scenes come and go */
    cJSON_Delete(r);
    r = modern(srv, c, "resources/templates/list", "");
    check_cacheable(r);
    cJSON_Delete(r);
    r = modern(srv, c, "resources/read", "\"uri\":\"hem://docs/mcp\"");
    check_modern_result(r);
    check_cacheable(r);
    CHECK(cJSON_GetArraySize(get(get(r, "result"), "contents")) == 1);
    cJSON_Delete(r);
    r = modern(srv, c, "prompts/list", "");
    check_modern_result(r);
    check_cacheable(r);
    cJSON_Delete(r);
    /* not found: invalid params now, -32002 for a handshake-era client */
    r = modern(srv, c, "resources/read", "\"uri\":\"hem://no/such\"");
    CHECK(error_code(r) == -32602);
    cJSON_Delete(r);
    r = send_wait(srv, c, ++g_id, "resources/read", "{\"uri\":\"hem://no/such\"}");
    CHECK(error_code(r) == -32002);
    cJSON_Delete(r);
}

static const char *k_scene =
    "{\"schema_version\":1,\"name\":\"m\","
    "\"domain\":{\"min\":[-0.01,-0.01,-0.01],\"max\":[0.01,0.01,0.01],\"cell\":0.002},"
    "\"time\":{\"steps\":10},\"boundaries\":\"pec\"}";

static void test_listen(McpServer *srv, Cap *c) {
    char fields[1024];
    snprintf(fields, sizeof fields,
             "\"name\":\"scene_open\",\"arguments\":{\"id\":\"m\",\"json\":%s}", k_scene);
    cJSON *r = modern(srv, c, "tools/call", fields);
    CHECK(!cJSON_IsTrue(get(get(r, "result"), "isError")));
    cJSON_Delete(r);

    /* open a stream for the scene: acknowledged first, with the subscription id */
    const int sub = 700;
    char msg[1024];
    snprintf(msg, sizeof msg,
             "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"subscriptions/listen\",\"params\":{%s,"
             "\"notifications\":{\"toolsListChanged\":true,"
             "\"resourceSubscriptions\":[\"hem://scene/m\"]}}}",
             sub, k_meta);
    mcp_server_handle(srv, msg, &c->ch);
    int acks = 0;
    hem_mutex_lock(&c->lock);
    for (cJSON *m = c->msgs->child; m; m = m->next) {
        if (strcmp(str(m, "method"), "notifications/subscriptions/acknowledged") == 0) {
            const cJSON *p = get(m, "params");
            acks +=
                num(get(p, "_meta"), "io.modelcontextprotocol/subscriptionId") == sub &&
                cJSON_GetArraySize(get(get(p, "notifications"), "resourceSubscriptions")) == 1 &&
                get(get(p, "notifications"), "toolsListChanged") == NULL; /* not offered */
        }
    }
    hem_mutex_unlock(&c->lock);
    CHECK(acks == 1);

    /* an edit notifies on the stream */
    r = modern(srv, c, "tools/call",
               "\"name\":\"scene_patch\",\"arguments\":{\"scene\":\"m\",\"patch\":{\"name\":"
               "\"n1\"}}");
    CHECK(!cJSON_IsTrue(get(get(r, "result"), "isError")));
    cJSON_Delete(r);
    CHECK(updates(c, "hem://scene/m", sub) == 1);

    /* cancelled: no more notifications and no response */
    snprintf(msg, sizeof msg,
             "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":"
             "{\"requestId\":%d}}",
             sub);
    mcp_server_handle(srv, msg, &c->ch);
    r = modern(srv, c, "tools/call",
               "\"name\":\"scene_patch\",\"arguments\":{\"scene\":\"m\",\"patch\":{\"name\":"
               "\"n2\"}}");
    cJSON_Delete(r);
    CHECK(updates(c, "hem://scene/m", sub) == 1);
    int answered = 0;
    hem_mutex_lock(&c->lock);
    for (cJSON *m = c->msgs->child; m; m = m->next) {
        answered += num(m, "id") == sub && get(m, "method") == NULL;
    }
    hem_mutex_unlock(&c->lock);
    CHECK(answered == 0);

    /* a bad filter is refused */
    r = modern(srv, c, "subscriptions/listen", "\"notifications\":{\"resourceSubscriptions\":3}");
    CHECK(error_code(r) == -32602);
    cJSON_Delete(r);

    /* a second stream stays open until the server shuts down, which answers it */
    snprintf(msg, sizeof msg,
             "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"subscriptions/listen\",\"params\":{%s,"
             "\"notifications\":{\"resourceSubscriptions\":[\"hem://scene/m\"]}}}",
             sub + 1, k_meta);
    mcp_server_handle(srv, msg, &c->ch);
}

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : "mcp-modern-out";
    test_versions();
    test_schema_checker();
    test_precheck();
    Cap c;
    McpServer *srv = make_server(&c, out);
    CHECK(srv != NULL);
    if (srv) {
        test_discover_and_errors(srv, &c);
        test_tools(srv, &c);
        test_resources(srv, &c);
        test_listen(srv, &c);
        mcp_server_destroy(srv);
        /* the open stream was answered on shutdown, tagged with its id */
        int closed = 0;
        for (cJSON *m = c.msgs->child; m; m = m->next) {
            const cJSON *res = get(m, "result");
            closed += num(m, "id") == 701 && strcmp(str(res, "resultType"), "complete") == 0 &&
                      num(get(res, "_meta"), "io.modelcontextprotocol/subscriptionId") == 701;
        }
        CHECK(closed == 1);
    }
    cap_free(&c);
    return TEST_EXIT();
}
