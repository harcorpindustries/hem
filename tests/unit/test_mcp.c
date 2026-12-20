/*
 * MCP server, end to end in memory: protocol, every tool group, resources, prompts, jobs with
 * progress and cancellation, and the --root restriction. Runs on the CPU reference solver.
 *
 * usage: test_mcp EXAMPLES_DIR OUT_DIR
 */
#include "hem_test.h"

#include <cJSON.h>
#include <stdlib.h>
#include <string.h>

#include "mcp/mcp.h"
#include "platform/thread.h"

typedef struct Cap {
    McpChannel ch;
    HemMutex lock;
    HemCond cond;
    cJSON *msgs;
    int bad; /* messages that were not valid JSON (counted on server threads) */
} Cap;

static void cap_send(McpChannel *ch, const char *json) {
    Cap *c = (Cap *)ch;
    cJSON *m = cJSON_Parse(json);
    hem_mutex_lock(&c->lock);
    if (m) {
        cJSON_AddItemToArray(c->msgs, m);
    } else {
        c->bad++; /* checked on the main thread: CHECK is not thread-safe */
    }
    hem_cond_broadcast(&c->cond);
    hem_mutex_unlock(&c->lock);
}

static void cap_init(Cap *c) {
    memset(c, 0, sizeof *c);
    c->ch.send = cap_send;
    hem_mutex_init(&c->lock);
    hem_cond_init(&c->cond);
    c->msgs = cJSON_CreateArray();
}

static void cap_free(Cap *c) {
    CHECK(c->bad == 0); /* every message was valid JSON */
    cJSON_Delete(c->msgs);
    hem_cond_destroy(&c->cond);
    hem_mutex_destroy(&c->lock);
}

/* Wait for the response with this id; returns a copy (caller deletes) or NULL on time-out. */
static cJSON *wait_response(Cap *c, int id, double timeout_s) {
    const double end = hem_clock_seconds() + timeout_s;
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    while (!found && hem_clock_seconds() < end) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id &&
                !cJSON_GetObjectItemCaseSensitive(m, "method")) {
                found = cJSON_Duplicate(m, 1);
                break;
            }
        }
        if (!found) {
            hem_cond_wait(&c->cond, &c->lock, 200);
        }
    }
    hem_mutex_unlock(&c->lock);
    return found;
}

static int count_method(Cap *c, const char *method) {
    int n = 0;
    hem_mutex_lock(&c->lock);
    for (cJSON *m = c->msgs->child; m; m = m->next) {
        const cJSON *mm = cJSON_GetObjectItemCaseSensitive(m, "method");
        n += cJSON_IsString(mm) && strcmp(mm->valuestring, method) == 0;
    }
    hem_mutex_unlock(&c->lock);
    return n;
}

static int g_id = 100;

static void send_raw(McpServer *srv, Cap *c, int id, const char *method, const char *params) {
    const size_t n = strlen(params ? params : "") + 256;
    char *msg = (char *)malloc(n);
    snprintf(msg, n, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"%s\"%s%s}", id, method,
             params ? ",\"params\":" : "", params ? params : "");
    mcp_server_handle(srv, msg, &c->ch);
    free(msg);
}

/* Request and wait; returns the whole response (caller deletes). */
static cJSON *request(McpServer *srv, Cap *c, const char *method, const char *params) {
    const int id = ++g_id;
    send_raw(srv, c, id, method, params);
    cJSON *r = wait_response(c, id, 600.0);
    CHECK(r != NULL);
    return r;
}

static const cJSON *result_of(const cJSON *resp) {
    return cJSON_GetObjectItemCaseSensitive(resp, "result");
}

/* tools/call; returns the response. *data = structuredContent (owned by the response). */
static cJSON *tool(McpServer *srv, Cap *c, const char *name, const char *args, int expect_ok,
                   const cJSON **data) {
    const size_t n = strlen(args) + 128;
    char *params = (char *)malloc(n);
    snprintf(params, n, "{\"name\":\"%s\",\"arguments\":%s}", name, args);
    cJSON *r = request(srv, c, "tools/call", params);
    free(params);
    const cJSON *res = result_of(r);
    const int err = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
    if (err == expect_ok) {
        char *s = cJSON_PrintUnformatted(r);
        fprintf(stderr, "tool %s %s: %.600s\n", name, expect_ok ? "failed" : "did not fail",
                s ? s : "");
        free(s);
    }
    CHECK(res != NULL);
    CHECK(err != expect_ok);
    if (data) {
        *data = cJSON_GetObjectItemCaseSensitive(res, "structuredContent");
    }
    return r;
}

static int contains(const cJSON *o, const char *text) {
    char *s = cJSON_PrintUnformatted(o);
    const int found = s && strstr(s, text) != NULL;
    free(s);
    return found;
}

static const char *str(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}

static double num(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : -1.0;
}

/* small free-space scene: plane wave on a sphere, far-field box, DFT plane, probes */
static const char *k_scene =
    "{\"schema_version\":1,\"name\":\"mcp\","
    "\"domain\":{\"min\":[-0.012,-0.012,-0.012],\"max\":[0.012,0.012,0.012],\"cell\":0.001},"
    "\"time\":{\"steps\":240},\"boundaries\":\"cpml\",\"pml\":{\"cells\":8},"
    "\"materials\":[{\"name\":\"diel\",\"eps_r\":4.0}],"
    "\"objects\":[{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"diel\","
    "\"center\":[0,0,0],\"radius\":0.004}],"
    "\"plane_wave\":{\"direction\":\"+z\",\"polarization\":\"x\","
    "\"box\":{\"min\":[-0.007,-0.007,-0.007],\"max\":[0.007,0.007,0.007]},"
    "\"waveform\":{\"type\":\"modulated_gaussian\",\"f0\":10e9,\"bandwidth\":10e9}},"
    "\"far_field\":{\"box\":{\"min\":[-0.009,-0.009,-0.009],\"max\":[0.009,0.009,0.009]},"
    "\"frequencies\":[8e9,12e9]},"
    "\"monitors\":[{\"name\":\"mid\",\"type\":\"dft_plane\",\"normal\":\"z\",\"position\":0.0,"
    "\"frequencies\":[10e9]}],"
    "\"probes\":[{\"name\":\"a\",\"component\":\"Ex\",\"position\":[0,0,0.006]}]}";

static void test_protocol(McpServer *srv, Cap *c) {
    cJSON *r = request(srv, c, "initialize",
                       "{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
                       "\"clientInfo\":{\"name\":\"test\",\"version\":\"1\"}}");
    const cJSON *res = result_of(r);
    CHECK(strcmp(str(res, "protocolVersion"), "2025-06-18") == 0);
    CHECK(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(res, "capabilities"),
                                           "tools") != NULL);
    CHECK(strcmp(str(cJSON_GetObjectItemCaseSensitive(res, "serverInfo"), "name"), "hem") == 0);
    cJSON_Delete(r);
    mcp_server_handle(srv, "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}",
                      &c->ch);

    r = request(srv, c, "initialize", "{\"protocolVersion\":\"1999-01-01\"}");
    CHECK(strcmp(str(result_of(r), "protocolVersion"), mcp_handshake_versions[0]) == 0);
    cJSON_Delete(r);

    r = request(srv, c, "ping", NULL);
    CHECK(cJSON_IsObject(result_of(r)));
    cJSON_Delete(r);

    r = request(srv, c, "no/such/method", "{}");
    CHECK(num(cJSON_GetObjectItemCaseSensitive(r, "error"), "code") == -32601);
    cJSON_Delete(r);

    r = request(srv, c, "tools/call", "{\"name\":\"no_such_tool\",\"arguments\":{}}");
    CHECK(num(cJSON_GetObjectItemCaseSensitive(r, "error"), "code") == -32602);
    cJSON_Delete(r);

    /* invalid JSON gets a parse error with a null id */
    const int before = cJSON_GetArraySize(c->msgs);
    mcp_server_handle(srv, "{not json", &c->ch);
    hem_mutex_lock(&c->lock);
    CHECK(cJSON_GetArraySize(c->msgs) == before + 1);
    const cJSON *last = cJSON_GetArrayItem(c->msgs, before);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(last, "error"), "code") == -32700);
    hem_mutex_unlock(&c->lock);

    /* every tool has a name, a description and an object schema */
    r = request(srv, c, "tools/list", "{}");
    const cJSON *tools = cJSON_GetObjectItemCaseSensitive(result_of(r), "tools");
    CHECK(cJSON_GetArraySize(tools) >= 30);
    for (const cJSON *t = tools ? tools->child : NULL; t; t = t->next) {
        const cJSON *schema = cJSON_GetObjectItemCaseSensitive(t, "inputSchema");
        CHECK(str(t, "name")[0] && str(t, "description")[0]);
        CHECK(strcmp(str(schema, "type"), "object") == 0);
        CHECK(cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(t, "annotations")));
        for (const cJSON *u = t->next; u; u = u->next) {
            CHECK(strcmp(str(t, "name"), str(u, "name")) != 0);
        }
    }
    cJSON_Delete(r);

    r = request(srv, c, "logging/setLevel", "{\"level\":\"info\"}");
    CHECK(cJSON_IsObject(result_of(r)));
    cJSON_Delete(r);
}

static void test_scenes(McpServer *srv, Cap *c, const char *out_dir) {
    const cJSON *d;
    cJSON *r = tool(srv, c, "examples", "{}", 1, &d);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "examples")) >= 8);
    cJSON_Delete(r);

    /* the option schema: every set, or one by id, each an object schema */
    r = tool(srv, c, "options_schema", "{}", 1, &d);
    const cJSON *sets = cJSON_GetObjectItemCaseSensitive(d, "sets");
    CHECK(cJSON_GetArraySize(sets) >= 5);
    for (const cJSON *s = sets ? sets->child : NULL; s; s = s->next) {
        const cJSON *schema = cJSON_GetObjectItemCaseSensitive(s, "schema");
        CHECK(str(s, "id")[0] && strcmp(str(schema, "type"), "object") == 0);
    }
    cJSON_Delete(r);
    r = tool(srv, c, "options_schema", "{\"set\":\"plane_wave\"}", 1, &d);
    sets = cJSON_GetObjectItemCaseSensitive(d, "sets");
    CHECK(cJSON_GetArraySize(sets) == 1 &&
          strcmp(str(cJSON_GetArrayItem(sets, 0), "json"), "plane_wave") == 0);
    cJSON_Delete(r);
    r = tool(srv, c, "options_schema", "{\"set\":\"no_such_set\"}", 0, NULL);
    cJSON_Delete(r);

    r = tool(srv, c, "scene_open", "{\"example\":\"pec_cavity\"}", 1, &d);
    CHECK(strcmp(str(d, "scene"), "s1") == 0);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "counts"), "probes") == 3);
    cJSON_Delete(r);
    r = tool(srv, c, "scene_open", "{\"example\":\"nope\"}", 0, NULL);
    cJSON_Delete(r);
    /* an example is a bare name: no way out of the examples folder */
    r = tool(srv, c, "scene_open", "{\"example\":\"../examples/pec_cavity\"}", 0, NULL);
    cJSON_Delete(r);
    /* absurd grids and run lengths are refused, not allocated */
    r = tool(srv, c, "scene_new", "{\"size\":[4194303,2097151,2097151],\"cell\":1,\"steps\":10}", 0,
             NULL);
    CHECK(contains(r, "domain"));
    cJSON_Delete(r);
    r = tool(srv, c, "scene_new", "{\"size\":0.01,\"cell\":0.001,\"steps\":1e12}", 0, NULL);
    CHECK(contains(r, "steps"));
    cJSON_Delete(r);

    /* edits: add, update, a rejected edit leaves the scene unchanged, remove */
    r = tool(srv, c, "item_add",
             "{\"list\":\"probes\",\"item\":{\"name\":\"q\",\"component\":\"Ez\","
             "\"position\":[0.1,0.07,0.05]}}",
             1, &d);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "counts"), "probes") == 4);
    CHECK(strcmp(str(cJSON_GetObjectItemCaseSensitive(d, "item"), "name"), "q") == 0);
    cJSON_Delete(r);
    r = tool(srv, c, "item_update",
             "{\"list\":\"probes\",\"name\":\"q\",\"patch\":{\"component\":\"Ey\"}}", 1, &d);
    CHECK(strcmp(str(cJSON_GetObjectItemCaseSensitive(d, "item"), "component"), "Ey") == 0);
    cJSON_Delete(r);
    r = tool(srv, c, "item_add",
             "{\"list\":\"objects\",\"item\":{\"type\":\"sphere\",\"material\":\"pec\","
             "\"center\":[0.1,0.07,0.05]}}",
             0, NULL);
    CHECK(contains(r, "radius"));
    cJSON_Delete(r);
    r = tool(srv, c, "item_remove", "{\"list\":\"probes\",\"name\":\"q\"}", 1, &d);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "counts"), "probes") == 3);
    cJSON_Delete(r);
    r = tool(srv, c, "scene_patch", "{\"patch\":{\"time\":{\"steps\":300},\"name\":\"short\"}}", 1,
             &d);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "grid"), "steps") == 300);
    CHECK(strcmp(str(d, "name"), "short") == 0);
    cJSON_Delete(r);
    r = tool(srv, c, "scene_get", "{\"scene\":\"s1\"}", 1, &d);
    CHECK(cJSON_IsObject(
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(d, "json"), "domain")));
    cJSON_Delete(r);

    /* duplicate with a patch */
    r = tool(srv, c, "item_duplicate",
             "{\"list\":\"probes\",\"index\":0,\"patch\":{\"component\":\"Ez\"}}", 1, &d);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "counts"), "probes") == 4);
    CHECK(strcmp(str(cJSON_GetObjectItemCaseSensitive(d, "item"), "name"), "p2") == 0);
    CHECK(strcmp(str(cJSON_GetObjectItemCaseSensitive(d, "item"), "component"), "Ez") == 0);
    cJSON_Delete(r);
    r = tool(srv, c, "item_remove", "{\"list\":\"probes\",\"name\":\"p2\"}", 1, NULL);
    cJSON_Delete(r);

    /* physics helpers */
    r = tool(srv, c, "waveform", "{\"source\":\"jx\",\"points\":64}", 1, &d);
    CHECK(strcmp(str(d, "type"), "ricker") == 0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "samples")) == 64);
    CHECK(fabs(num(cJSON_GetObjectItemCaseSensitive(d, "spectrum"), "peak_hz") - 1.6e9) < 0.2e9);
    cJSON_Delete(r);
    r = tool(srv, c, "waveform",
             "{\"waveform\":{\"type\":\"modulated_gaussian\",\"f0\":5e9,\"bandwidth\":2e9}}", 1,
             &d);
    CHECK(fabs(num(cJSON_GetObjectItemCaseSensitive(d, "spectrum"), "peak_hz") - 5e9) < 0.3e9);
    cJSON_Delete(r);
    r = tool(srv, c, "material_eps",
             "{\"material\":{\"name\":\"lossy\",\"eps_r\":4,\"sigma\":0.1},\"frequencies\":[1e9]}",
             1, &d);
    const cJSON *pt = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "points"), 0);
    CHECK(fabs(num(pt, "eps_real") - 4.0) < 1e-9);
    /* sigma / (w eps0) = 0.1 / (2 pi 1e9 * 8.854e-12) = 1.797 */
    CHECK(fabs(fabs(num(pt, "eps_imag")) - 1.797) < 0.01);
    CHECK(fabs(num(pt, "n") - 2.0) < 0.1);
    cJSON_Delete(r);
    r = tool(srv, c, "material_eps", "{\"material\":\"nope\"}", 0, NULL);
    cJSON_Delete(r);
    r = tool(srv, c, "geometry_at", "{\"points\":[[0.1,0.07,0.05],[9,9,9]]}", 1, &d);
    const cJSON *g0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "points"), 0);
    const cJSON *g1 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "points"), 1);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(g0, "in_domain")));
    CHECK(strcmp(str(g0, "material"), "vacuum") == 0);
    CHECK(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(g1, "in_domain")));
    cJSON_Delete(r);

    /* checks and fixes: an empty scene has no source */
    r = tool(srv, c, "scene_new", "{\"id\":\"empty\",\"size\":0.05}", 1, &d);
    CHECK(strcmp(str(d, "scene"), "empty") == 0);
    cJSON_Delete(r);
    r = tool(srv, c, "scene_check", "{\"scene\":\"empty\"}", 1, &d);
    const cJSON *checks = cJSON_GetObjectItemCaseSensitive(d, "checks");
    int fix = -1;
    for (const cJSON *k = checks ? checks->child : NULL; k; k = k->next) {
        if (strcmp(str(k, "fix"), "add_source") == 0) {
            fix = (int)num(k, "index");
        }
    }
    CHECK(fix >= 0);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "estimate"), "nodes_with_pml") > 0);
    cJSON_Delete(r);
    if (fix >= 0) {
        char args[96];
        snprintf(args, sizeof args, "{\"scene\":\"empty\",\"index\":%d}", fix);
        r = tool(srv, c, "scene_fix", args, 1, &d);
        CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "counts"), "sources") == 1);
        cJSON_Delete(r);
    }

    /* save, list, close */
    char path[1024];
    snprintf(path, sizeof path, "{\"scene\":\"empty\",\"path\":\"%s/mcp_empty.json\"}", out_dir);
    r = tool(srv, c, "scene_save", path, 1, &d);
    CHECK(strstr(str(d, "file"), "mcp_empty.json") != NULL);
    cJSON_Delete(r);
    r = tool(srv, c, "scene_list", "{}", 1, &d);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "scenes")) == 2);
    cJSON_Delete(r);
    r = tool(srv, c, "scene_close", "{\"scene\":\"empty\"}", 1, NULL);
    cJSON_Delete(r);
}

static void test_runs(McpServer *srv, Cap *c) {
    const cJSON *d;
    /* the cavity, with progress */
    cJSON *r = request(srv, c, "tools/call",
                       "{\"name\":\"run\",\"arguments\":{\"scene\":\"s1\",\"backend\":\"cpu\"},"
                       "\"_meta\":{\"progressToken\":\"p1\"}}");
    d = cJSON_GetObjectItemCaseSensitive(result_of(r), "structuredContent");
    CHECK(strcmp(str(d, "state"), "done") == 0);
    CHECK(num(d, "steps_done") == 300);
    cJSON_Delete(r);

    r = tool(srv, c, "probes", "{\"max_points\":50}", 1, &d);
    const cJSON *p0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "probes"), 0);
    CHECK(num(p0, "peak") > 0.0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(p0, "samples")) <= 50);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(
              cJSON_GetObjectItemCaseSensitive(p0, "spectrum"), "peaks_hz")) > 0);
    cJSON_Delete(r);

    /* field picture */
    r = tool(srv, c, "field_slice", "{\"component\":\"Ex\",\"axis\":\"z\",\"values\":true}", 1, &d);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "stats"), "max_abs") > 0.0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(
              cJSON_GetObjectItemCaseSensitive(d, "plane"), "values")) > 0);
    const cJSON *content = cJSON_GetObjectItemCaseSensitive(result_of(r), "content");
    int images = 0;
    for (const cJSON *b = content ? content->child : NULL; b; b = b->next) {
        if (strcmp(str(b, "type"), "image") == 0) {
            ++images;
            CHECK(strncmp(str(b, "data"), "iVBORw0KGgo", 11) == 0); /* PNG signature */
        }
    }
    CHECK(images == 1);
    cJSON_Delete(r);
    r = tool(srv, c, "field_slice", "{\"axis\":\"q\"}", 0, NULL);
    cJSON_Delete(r);

    r = tool(srv, c, "field_at", "{\"points\":[[0.1,0.075,0.05],[5,5,5]]}", 1, &d);
    const cJSON *vals = cJSON_GetObjectItemCaseSensitive(d, "values");
    CHECK(cJSON_GetArraySize(vals) == 2);
    CHECK(num(cJSON_GetArrayItem(vals, 0), "|E|") >= 0.0);
    CHECK(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(vals, 1), "Ex")));
    cJSON_Delete(r);

    r = tool(srv, c, "export", "{\"kind\":\"probes_csv\",\"path\":\"cavity_probes.csv\"}", 1, &d);
    FILE *f = fopen(str(d, "file"), "rb");
    CHECK(f != NULL);
    if (f) {
        fclose(f);
    }
    cJSON_Delete(r);

    /* pause at a step and continue */
    r = tool(srv, c, "run", "{\"scene\":\"s1\",\"backend\":\"cpu\",\"steps\":120}", 1, &d);
    CHECK(strcmp(str(d, "state"), "paused") == 0 && num(d, "steps_done") == 120);
    const int job = (int)num(d, "job");
    cJSON_Delete(r);
    char args[96];
    snprintf(args, sizeof args, "{\"job\":%d,\"steps\":60}", job);
    r = tool(srv, c, "job_continue", args, 1, &d);
    CHECK(strcmp(str(d, "state"), "paused") == 0 && num(d, "steps_done") == 180);
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"job\":%d}", job);
    r = tool(srv, c, "job_continue", args, 1, &d);
    CHECK(strcmp(str(d, "state"), "done") == 0 && num(d, "steps_done") == 300);
    cJSON_Delete(r);

    /* plane wave scene: monitor and far field */
    const size_t open_n = strlen(k_scene) + 64;
    char *open = (char *)malloc(open_n);
    snprintf(open, open_n, "{\"id\":\"pw\",\"json\":%s}", k_scene);
    r = tool(srv, c, "scene_open", open, 1, NULL);
    free(open);
    cJSON_Delete(r);
    r = tool(srv, c, "run", "{\"scene\":\"pw\",\"backend\":\"cpu\"}", 1, &d);
    CHECK(strcmp(str(d, "state"), "done") == 0);
    cJSON_Delete(r);
    r = tool(srv, c, "monitor", "{\"monitor\":\"mid\",\"image\":false,\"values\":true}", 1, &d);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "stats"), "max_abs") > 0.0);
    CHECK(fabs(num(d, "frequency_hz") - 10e9) < 1.0);
    cJSON_Delete(r);
    r = tool(srv, c, "far_field", "{\"frequency\":12e9,\"step_deg\":1e-6}", 0, NULL);
    CHECK(contains(r, "step_deg"));
    cJSON_Delete(r);
    r = tool(srv, c, "far_field", "{\"frequency\":12e9,\"step_deg\":30}", 1, &d);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "backscatter"), "rcs_m2") > 0.0);
    CHECK(cJSON_GetArraySize(
              cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "points"), 0)) == 6);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "points")) == 14);
    CHECK(fabs(num(d, "frequency_hz") - 12e9) < 1.0);
    /* the points come from one batch: a list of directions gives the grid's values */
    double grid[2][6];
    for (int q = 0; q < 2; ++q) {
        const cJSON *row =
            cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "points"), q == 0 ? 3 : 8);
        for (int k = 0; k < 6; ++k) {
            grid[q][k] = cJSON_GetArrayItem(row, k)->valuedouble;
        }
    }
    CHECK(grid[0][0] == 90.0 && grid[0][1] == 0.0 && grid[1][0] == 30.0 && grid[1][1] == 90.0);
    cJSON_Delete(r);
    r = tool(srv, c, "far_field", "{\"frequency\":12e9,\"directions\":[[90,0],[30,90]]}", 1, &d);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "points")) == 2);
    for (int q = 0; q < 2; ++q) {
        const cJSON *row = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "points"), q);
        for (int k = 0; k < 6; ++k) {
            CHECK(fabs(cJSON_GetArrayItem(row, k)->valuedouble - grid[q][k]) <=
                  1e-9 * fmax(fabs(grid[q][k]), 1e-30));
        }
    }
    cJSON_Delete(r);
    r = tool(srv, c, "far_field", "{\"frequency\":12e9,\"directions\":[[90,0],[\"x\",1]]}", 0,
             NULL);
    CHECK(contains(r, "directions must be"));
    cJSON_Delete(r);
    /* the sphere (material diel) in the material map, and field values in a box */
    r = tool(srv, c, "material_slice", "{\"axis\":\"z\",\"position\":0,\"image\":false}", 1, &d);
    int has_diel = 0;
    const cJSON *legend = cJSON_GetObjectItemCaseSensitive(d, "materials");
    for (const cJSON *m = legend ? legend->child : NULL; m; m = m->next) {
        has_diel |= strcmp(str(m, "name"), "diel") == 0 && num(m, "nodes") > 10;
    }
    CHECK(has_diel);
    cJSON_Delete(r);
    r = tool(srv, c, "field_box",
             "{\"component\":\"Ex\",\"min\":[-0.003,-0.003,-0.003],\"max\":[0.003,0.003,0.003]}", 1,
             &d);
    const cJSON *dims = cJSON_GetObjectItemCaseSensitive(d, "dims");
    const int nbox = cJSON_GetArrayItem(dims, 0)->valueint * cJSON_GetArrayItem(dims, 1)->valueint *
                     cJSON_GetArrayItem(dims, 2)->valueint;
    CHECK(nbox > 100 && cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "values")) == nbox);
    CHECK(num(d, "max_abs") > 0.0);
    cJSON_Delete(r);
    r = tool(srv, c, "field_box", "{\"component\":\"H\",\"max_points\":50}", 1, &d);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "values")) <= 50);
    cJSON_Delete(r);
    r = tool(srv, c, "export", "{\"kind\":\"fields_vti\"}", 1, &d);
    CHECK(strstr(str(d, "file"), ".vti") != NULL);
    cJSON_Delete(r);

    /* cancelling the request cancels the run; no response is sent for it */
    const int id = ++g_id;
    send_raw(srv, c, id, "tools/call",
             "{\"name\":\"run\",\"arguments\":{\"scene\":\"s1\",\"backend\":\"cpu\"}}");
    char cancel[160];
    snprintf(cancel, sizeof cancel,
             "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":"
             "{\"requestId\":%d,\"reason\":\"test\"}}",
             id);
    mcp_server_handle(srv, cancel, &c->ch);
    cJSON *none = wait_response(c, id, 2.0);
    CHECK(none == NULL);
    cJSON_Delete(none);
    r = tool(srv, c, "job_wait", "{\"timeout_s\":60}", 1, &d);
    CHECK(strcmp(str(d, "state"), "cancelled") == 0 || strcmp(str(d, "state"), "done") == 0);
    cJSON_Delete(r);

    r = tool(srv, c, "job_list", "{}", 1, &d);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "jobs")) == 4);
    cJSON_Delete(r);
    r = tool(srv, c, "job_close", "{\"job\":1}", 1, NULL);
    cJSON_Delete(r);
    r = tool(srv, c, "job_status", "{\"job\":1}", 0, NULL);
    cJSON_Delete(r);

    /* S-parameters */
    r = tool(srv, c, "scene_open", "{\"example\":\"parallel_plate_ports\",\"id\":\"line\"}", 1,
             NULL);
    cJSON_Delete(r);
    r = tool(srv, c, "sparams_run", "{\"scene\":\"line\",\"backend\":\"cpu\"}", 1, &d);
    CHECK(strcmp(str(d, "state"), "done") == 0);
    cJSON_Delete(r);
    r = tool(srv, c, "run",
             "{\"scene\":\"line\",\"backend\":\"cpu\",\"steps\":200,"
             "\"gpu_api\":\"vulkan\",\"fallback_adapter\":true}",
             1, NULL);
    cJSON_Delete(r);
    r = tool(srv, c, "ports", "{\"max_points\":40}", 1, &d);
    const cJSON *p0v = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "ports"), 0);
    CHECK(num(p0v, "peak_v") > 0.0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(p0v, "voltage")) <= 40);
    cJSON_Delete(r);
    r = tool(srv, c, "run", "{\"scene\":\"line\",\"gpu_api\":\"glide\"}", 0, NULL);
    cJSON_Delete(r);
    r = tool(srv, c, "sparams", "{\"job\":5,\"max_points\":20}", 1, &d);
    const cJSON *s11 =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(d, "s"), "S11");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(s11, "db")) > 0);
    cJSON_Delete(r);
    r = tool(srv, c, "export", "{\"job\":5,\"kind\":\"sparams_csv\"}", 1, NULL);
    cJSON_Delete(r);
    r = tool(srv, c, "sparams_run", "{\"scene\":\"s1\",\"backend\":\"cpu\"}", 0, NULL);
    cJSON_Delete(r);

    CHECK(count_method(c, "notifications/progress") >= 1);
}

/* Light as particles: a small detector scene, run, then the photons tool. */
static void test_photons(McpServer *srv, Cap *c, const char *out_dir) {
    static const char scene[] =
        "{\"schema_version\":1,\"domain\":{\"min\":[-0.03,0,0],\"max\":[0.03,0.002,0.06],"
        "\"cell\":0.001},\"time\":{\"steps\":600,\"courant\":0.99},"
        "\"boundaries\":{\"x-\":\"cpml\",\"x+\":\"cpml\",\"y-\":\"periodic\","
        "\"y+\":\"periodic\",\"z-\":\"cpml\",\"z+\":\"cpml\"},\"pml\":{\"cells\":8},"
        "\"sources\":[{\"name\":\"line\",\"component\":\"Ey\",\"position\":[0,0.0005,0.01],"
        "\"waveform\":{\"type\":\"modulated_gaussian\",\"f0\":20e9,\"bandwidth\":10e9}}],"
        "\"monitors\":[{\"name\":\"screen\",\"type\":\"photon_detector\",\"normal\":\"z\","
        "\"position\":0.045,\"frequency\":20e9,\"photons\":4000,\"seed\":2}]}";
    /* the tool is listed with a schema that parses */
    cJSON *list = request(srv, c, "tools/list", "{}");
    int listed = 0;
    const cJSON *tools = cJSON_GetObjectItemCaseSensitive(result_of(list), "tools");
    for (const cJSON *t = tools ? tools->child : NULL; t; t = t->next) {
        listed |= strcmp(str(t, "name"), "photons") == 0 &&
                  cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(t, "inputSchema"));
    }
    CHECK(listed);
    cJSON_Delete(list);
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "json", scene);
    cJSON_AddStringToObject(a, "id", "photons");
    char *args = cJSON_PrintUnformatted(a);
    cJSON_Delete(a);
    const cJSON *d;
    cJSON *r = tool(srv, c, "scene_open", args ? args : "{}", 1, NULL);
    free(args);
    cJSON_Delete(r);
    r = tool(srv, c, "photons", "{}", 0, NULL); /* the most recent job has no detector */
    cJSON_Delete(r);
    r = tool(srv, c, "run", "{\"scene\":\"photons\",\"backend\":\"cpu\"}", 1, &d);
    CHECK(strcmp(str(d, "state"), "done") == 0);
    cJSON_Delete(r);
    char call[1200];
    snprintf(call, sizeof call, "{\"bins\":20,\"max_hits\":10,\"file\":\"%s/photons.csv\"}",
             out_dir);
    r = tool(srv, c, "photons", call, 1, &d);
    CHECK(strcmp(str(d, "detector"), "screen") == 0);
    CHECK(num(d, "photons") == 4000);
    CHECK(num(d, "energy_per_hz_j") > 0.0 && num(d, "photons_per_hz") > 0.0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "hits_uv_m")) == 10);
    const cJSON *h = cJSON_GetObjectItemCaseSensitive(d, "histogram");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(h, "counts")) == 20);
    const double dof = num(h, "degrees_of_freedom");
    CHECK(dof >= 10 && num(h, "chi_square") < dof + 6.0 * sqrt(2.0 * dof));
    CHECK(contains(d, "photons.csv"));
    int images = 0;
    const cJSON *content = cJSON_GetObjectItemCaseSensitive(result_of(r), "content");
    for (const cJSON *b = content ? content->child : NULL; b; b = b->next) {
        images += strcmp(str(b, "type"), "image") == 0;
    }
    CHECK(images == 1);
    cJSON_Delete(r);
    /* the same seed gives the same photons; another seed others */
    cJSON *r1 = tool(srv, c, "photons", "{\"seed\":7,\"image\":false,\"max_hits\":5}", 1, &d);
    char *h1 = cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(d, "hits_uv_m"));
    cJSON *r2 = tool(srv, c, "photons", "{\"seed\":7,\"image\":false,\"max_hits\":5}", 1, &d);
    char *h2 = cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(d, "hits_uv_m"));
    cJSON *r3 = tool(srv, c, "photons", "{\"seed\":8,\"image\":false,\"max_hits\":5}", 1, &d);
    char *h3 = cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(d, "hits_uv_m"));
    CHECK(h1 && h2 && h3 && strcmp(h1, h2) == 0 && strcmp(h1, h3) != 0);
    free(h1);
    free(h2);
    free(h3);
    cJSON_Delete(r1);
    cJSON_Delete(r2);
    cJSON_Delete(r3);
}

static void test_resources(McpServer *srv, Cap *c) {
    cJSON *r = request(srv, c, "resources/list", "{}");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(result_of(r), "resources")) >= 2);
    cJSON_Delete(r);
    r = request(srv, c, "resources/read", "{\"uri\":\"hem://docs/scene-format\"}");
    const cJSON *ct =
        cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(result_of(r), "contents"), 0);
    CHECK(strstr(str(ct, "text"), "schema_version") != NULL);
    cJSON_Delete(r);
    r = request(srv, c, "resources/read", "{\"uri\":\"hem://examples/pec_cavity\"}");
    ct = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(result_of(r), "contents"), 0);
    CHECK(strstr(str(ct, "text"), "cavity") != NULL);
    cJSON_Delete(r);
    r = request(srv, c, "resources/read", "{\"uri\":\"hem://scene/s1\"}");
    CHECK(result_of(r) != NULL);
    cJSON_Delete(r);
    r = request(srv, c, "resources/read", "{\"uri\":\"hem://nothing\"}");
    CHECK(cJSON_GetObjectItemCaseSensitive(r, "error") != NULL);
    cJSON_Delete(r);
    r = request(srv, c, "resources/templates/list", "{}");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(result_of(r), "resourceTemplates")) ==
          5); /* examples, scene, job, world, file */
    cJSON_Delete(r);

    r = request(srv, c, "prompts/list", "{}");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(result_of(r), "prompts")) == 5);
    cJSON_Delete(r);
    r = request(srv, c, "prompts/get", "{\"name\":\"antenna_design\",\"arguments\":{}}");
    CHECK(cJSON_GetObjectItemCaseSensitive(r, "error") != NULL); /* frequency is required */
    cJSON_Delete(r);
    r = request(srv, c, "prompts/get",
                "{\"name\":\"antenna_design\",\"arguments\":{\"frequency\":\"2.45 GHz\"}}");
    const cJSON *msg =
        cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(result_of(r), "messages"), 0);
    CHECK(strstr(str(cJSON_GetObjectItemCaseSensitive(msg, "content"), "text"), "2.45 GHz") !=
          NULL);
    cJSON_Delete(r);
}

static void test_root(const char *examples, const char *out_dir) {
    Cap c;
    cap_init(&c);
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = out_dir;
    cfg.root = out_dir;
    cfg.examples_dir = examples;
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    char args[1200];
    snprintf(args, sizeof args, "{\"path\":\"%s/pec_cavity.json\"}", examples);
    cJSON *r = tool(srv, &c, "scene_open", args, 0, NULL);
    CHECK(contains(r, "outside"));
    cJSON_Delete(r);
    r = tool(srv, &c, "scene_open", "{\"path\":\"../../escape.json\"}", 0, NULL);
    cJSON_Delete(r);
    r = tool(srv, &c, "scene_new", "{}", 1, NULL);
    cJSON_Delete(r);
    r = tool(srv, &c, "scene_save", "{\"path\":\"inside/ok.json\"}", 1, NULL);
    cJSON_Delete(r);
    mcp_server_destroy(srv);
    cap_free(&c);
}

/* Charged particles: a small electron beam onto an anode; the particles and particle_trace
 * tools, and the species / particle_sources lists through the item tools. */
static void test_particles(McpServer *srv, Cap *c) {
    static const char scene[] =
        "{\"schema_version\":1,\"name\":\"beam\",\"domain\":{\"min\":0,\"max\":0.02,"
        "\"cell\":0.001},\"time\":{\"steps\":300},\"boundaries\":\"cpml\","
        "\"objects\":[{\"name\":\"anode\",\"type\":\"box\",\"material\":\"pec\","
        "\"min\":[0.002,0.002,0.014],\"max\":[0.018,0.018,0.016]}],"
        "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1000}],"
        "\"particle_sources\":[{\"name\":\"gun\",\"type\":\"beam\",\"species\":\"e\","
        "\"center\":[0.01,0.01,0.004],\"radius\":0.002,\"direction\":\"+z\","
        "\"energy_ev\":2000,\"current\":0.01}],\"particles\":{\"max\":200000,\"seed\":3}}";
    /* both tools are listed with schemas that parse */
    cJSON *list = request(srv, c, "tools/list", "{}");
    int listed = 0;
    const cJSON *tools = cJSON_GetObjectItemCaseSensitive(result_of(list), "tools");
    for (const cJSON *t = tools ? tools->child : NULL; t; t = t->next) {
        const int named = strcmp(str(t, "name"), "particles") == 0 ||
                          strcmp(str(t, "name"), "particle_trace") == 0;
        listed += named && cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(t, "inputSchema"));
    }
    CHECK(listed == 2);
    cJSON_Delete(list);

    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "json", scene);
    cJSON_AddStringToObject(a, "id", "beam");
    char *args = cJSON_PrintUnformatted(a);
    cJSON_Delete(a);
    const cJSON *d;
    cJSON *r = tool(srv, c, "scene_open", args ? args : "{}", 1, &d);
    free(args);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "counts"), "species") == 1);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "counts"), "particle_sources") == 1);
    cJSON_Delete(r);

    /* species and particle sources through the item tools */
    r = tool(srv, c, "item_add",
             "{\"scene\":\"beam\",\"list\":\"species\",\"item\":{\"name\":\"p\","
             "\"preset\":\"proton\"}}",
             1, &d);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "counts"), "species") == 2);
    cJSON_Delete(r);
    r = tool(srv, c, "item_update",
             "{\"scene\":\"beam\",\"list\":\"particle_sources\",\"name\":\"gun\","
             "\"patch\":{\"energy_ev\":2500}}",
             1, NULL);
    cJSON_Delete(r);
    r = tool(srv, c, "item_remove", "{\"scene\":\"beam\",\"list\":\"species\",\"name\":\"p\"}", 1,
             &d);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "counts"), "species") == 1);
    cJSON_Delete(r);
    r = tool(srv, c, "scene_patch", "{\"scene\":\"beam\",\"patch\":{\"particles\":{\"seed\":4}}}",
             1, NULL);
    CHECK(contains(r, "\"seed\":4"));
    cJSON_Delete(r);

    /* the most recent job (photons) has no particles */
    r = tool(srv, c, "particles", "{}", 0, NULL);
    CHECK(contains(r, "no particles"));
    cJSON_Delete(r);

    r = tool(srv, c, "run", "{\"scene\":\"beam\",\"backend\":\"cpu\"}", 1, &d);
    CHECK(strcmp(str(d, "state"), "done") == 0);
    const int job = (int)num(d, "job");
    cJSON_Delete(r);

    char q[256];
    snprintf(q, sizeof q, "{\"job\":%d,\"bins\":20,\"phase_points\":100}", job);
    r = tool(srv, c, "particles", q, 1, &d);
    const cJSON *tot = cJSON_GetObjectItemCaseSensitive(d, "totals");
    CHECK(num(tot, "injected") > 0 && num(tot, "count") > 0);
    CHECK(num(tot, "kinetic_energy_j") > 0.0);
    const cJSON *objs = cJSON_GetObjectItemCaseSensitive(d, "objects");
    CHECK(cJSON_GetArraySize(objs) == 1);
    const cJSON *anode = cJSON_GetArrayItem(objs, 0);
    CHECK(strcmp(str(anode, "name"), "anode") == 0);
    CHECK(num(anode, "collected_charge_c") < 0.0); /* electrons reached it */
    const cJSON *hist = cJSON_GetObjectItemCaseSensitive(d, "history");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(hist, "step")) >= 2);
    const cJSON *eh = cJSON_GetObjectItemCaseSensitive(d, "energy_histogram");
    const cJSON *counts = cJSON_GetObjectItemCaseSensitive(eh, "counts");
    CHECK(cJSON_GetArraySize(counts) == 20);
    double sum = 0.0;
    for (const cJSON *v = counts ? counts->child : NULL; v; v = v->next) {
        sum += v->valuedouble;
    }
    const cJSON *sel = cJSON_GetObjectItemCaseSensitive(d, "selection");
    CHECK(sum == num(sel, "selected") && sum > 0.0);
    /* injected at 2500 eV (the edited source), accelerated or slowed only a little */
    CHECK(num(sel, "mean_energy_ev") > 1500.0 && num(sel, "mean_energy_ev") < 3500.0);
    const cJSON *ps = cJSON_GetObjectItemCaseSensitive(d, "phase_space");
    const int ns = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(ps, "samples"));
    CHECK(ns > 0 && ns <= 100);
    CHECK(contains(r, "image/png"));
    cJSON_Delete(r);
    snprintf(q, sizeof q, "{\"job\":%d,\"species\":\"nope\"}", job);
    r = tool(srv, c, "particles", q, 0, NULL);
    cJSON_Delete(r);
    /* a region with no particles selects none */
    snprintf(q, sizeof q, "{\"job\":%d,\"region_min\":[0,0,0],\"region_max\":[0.001,0.001,0.001]}",
             job);
    r = tool(srv, c, "particles", q, 1, &d);
    CHECK(num(cJSON_GetObjectItemCaseSensitive(d, "selection"), "selected") == 0);
    cJSON_Delete(r);

    /* trajectories: beam electrons move along +z */
    r = tool(srv, c, "particle_trace",
             "{\"scene\":\"beam\",\"backend\":\"cpu\",\"n\":4,\"start_step\":60,\"steps\":40,"
             "\"every\":5}",
             1, &d);
    const cJSON *tracks = cJSON_GetObjectItemCaseSensitive(d, "tracks");
    CHECK(cJSON_GetArraySize(tracks) == 4);
    const cJSON *t0 = cJSON_GetArrayItem(tracks, 0);
    const cJSON *p = cJSON_GetObjectItemCaseSensitive(t0, "position_m");
    const int np = cJSON_GetArraySize(p);
    CHECK(np == 9); /* steps 60, 65, ..., 100 */
    if (np >= 2) {
        const double z0 = cJSON_GetArrayItem(cJSON_GetArrayItem(p, 0), 2)->valuedouble;
        const double z1 = cJSON_GetArrayItem(cJSON_GetArrayItem(p, np - 1), 2)->valuedouble;
        /* 2.5 keV electrons: about 3e7 m/s, 40 steps of 1.9 ps = 2.3 mm */
        CHECK(z1 - z0 > 1.5e-3 && z1 - z0 < 3.5e-3);
    }
    const cJSON *e0 = cJSON_GetObjectItemCaseSensitive(t0, "energy_ev");
    CHECK(cJSON_GetArrayItem(e0, 0) && cJSON_GetArrayItem(e0, 0)->valuedouble > 1500.0);
    CHECK(contains(r, "image/png"));
    cJSON_Delete(r);
    r = tool(srv, c, "particle_trace", "{\"scene\":\"beam\",\"backend\":\"cpu\",\"plane\":\"xx\"}",
             0, NULL);
    cJSON_Delete(r);

    /* job_close while particles calls on the same job are in flight (each call runs on its own
     * thread): every call keeps the job alive until it ends, so none reads freed memory (the
     * sanitizer and thread-sanitizer jobs run this), and the close still goes through */
    int ids[7];
    char params[256];
    for (int k = 0; k < 6; ++k) {
        ids[k] = ++g_id;
        snprintf(params, sizeof params,
                 "{\"name\":\"particles\",\"arguments\":{\"job\":%d,\"bins\":10}}", job);
        send_raw(srv, c, ids[k], "tools/call", params);
        if (k == 2) {
            ids[6] = ++g_id;
            snprintf(params, sizeof params, "{\"name\":\"job_close\",\"arguments\":{\"job\":%d}}",
                     job);
            send_raw(srv, c, ids[6], "tools/call", params);
        }
    }
    int closed = 0;
    for (int k = 0; k < 7; ++k) {
        cJSON *resp = wait_response(c, ids[k], 600.0);
        CHECK(resp != NULL);
        const cJSON *res = result_of(resp);
        if (k == 6) {
            closed = res && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
        }
        cJSON_Delete(resp);
    }
    CHECK(closed);
    snprintf(q, sizeof q, "{\"job\":%d}", job);
    r = tool(srv, c, "particles", q, 0, NULL); /* gone now */
    cJSON_Delete(r);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: test_mcp EXAMPLES_DIR OUT_DIR\n");
        return 2;
    }
    Cap c;
    cap_init(&c);
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = argv[2];
    cfg.examples_dir = argv[1];
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    CHECK(srv != NULL);
    if (!srv) {
        return 1;
    }
    test_protocol(srv, &c);
    test_scenes(srv, &c, argv[2]);
    test_runs(srv, &c);
    test_resources(srv, &c);
    test_photons(srv, &c, argv[2]);
    test_particles(srv, &c);
    mcp_server_destroy(srv);
    cap_free(&c);
    test_root(argv[1], argv[2]);
    return TEST_EXIT();
}
