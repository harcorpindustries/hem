/*
 * MCP structures tools (src/mcp/tools_struct.c), end to end in memory: struct_setup on an
 * entity and on a region (one undo step each), a world with a dynamic, a static and a modal
 * module opened and run, struct_report, struct_series (paged), struct_slice (paged),
 * struct_modes (listing, showing a mode in the fields and the scene), struct_setup with
 * temperature_from (a coupling from a heat module), options edited by their paths, refusals,
 * and undo.
 *
 * usage: test_mcp_struct OUT_DIR
 */
#include "hem_test.h"

#include "mcp/mcp.h"
#include "platform/thread.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static cJSON *wait_response(Cap *c, int id) {
    const double end = hem_clock_seconds() + 600.0;
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    while (!found && hem_clock_seconds() < end) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id &&
                !cJSON_GetObjectItemCaseSensitive(m, "method")) {
                found = cJSON_Duplicate(m, 1);
                cJSON_Delete(cJSON_DetachItemViaPointer(c->msgs, m));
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

static int g_id = 1;

/* tools/call with an argument object (consumed); structuredContent of the response, which the
 * caller deletes through *resp. */
static const cJSON *call(McpServer *srv, Cap *c, const char *tool, cJSON *args, int expect_ok,
                         cJSON **resp) {
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "name", tool);
    cJSON_AddItemToObject(params, "arguments", args ? args : cJSON_CreateObject());
    cJSON *msg = cJSON_CreateObject();
    const int id = ++g_id;
    cJSON_AddStringToObject(msg, "jsonrpc", "2.0");
    cJSON_AddNumberToObject(msg, "id", id);
    cJSON_AddStringToObject(msg, "method", "tools/call");
    cJSON_AddItemToObject(msg, "params", params);
    char *text = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    mcp_server_handle(srv, text, &c->ch);
    free(text);
    cJSON *r = wait_response(c, id);
    *resp = r;
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(r, "result");
    const int err = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
    CHECK(res != NULL);
    if (err == expect_ok) {
        char *s = cJSON_PrintUnformatted(r);
        fprintf(stderr, "tool %s %s: %.800s\n", tool, expect_ok ? "failed" : "did not fail",
                s ? s : "");
        free(s);
    }
    CHECK(err != expect_ok);
    return cJSON_GetObjectItemCaseSensitive(res, "structuredContent");
}

static void call0(McpServer *srv, Cap *c, const char *tool, const char *args_json, int expect_ok) {
    cJSON *resp = NULL;
    call(srv, c, tool, cJSON_Parse(args_json), expect_ok, &resp);
    cJSON_Delete(resp);
}

static double num(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : NAN;
}

static const cJSON *arr(const cJSON *o, const char *key) {
    return cJSON_GetObjectItemCaseSensitive(o, key);
}

static const char k_scene[] =
    "{\"schema_version\":2,\"name\":\"bracket\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
    "\"time\":{\"steps\":1},\"materials\":[{\"name\":\"steel\",\"library\":\"structural_steel\"},"
    "{\"name\":\"concrete\",\"library\":\"concrete\"}],"
    "\"objects\":[{\"name\":\"wall\",\"type\":\"box\",\"material\":\"concrete\","
    "\"min\":[-0.05,-0.01,-0.01],\"max\":[0,0.03,0.03]},{\"name\":\"beam\",\"type\":\"box\","
    "\"material\":\"steel\",\"min\":[0,0,0],\"max\":[0.1,0.02,0.02]}],"
    "\"regions\":[{\"name\":\"r\",\"min\":[-0.01,0,0],\"max\":[0.1,0.02,0.02],\"cell\":0.005}],"
    "\"world\":{\"window\":1e-5,\"end_time\":5e-5}}";

/* The scene's document (caller deletes). */
static cJSON *scene_doc(McpServer *srv, Cap *c, const char *scene) {
    char args[128];
    snprintf(args, sizeof args, "{\"scene\":\"%s\"}", scene);
    cJSON *resp = NULL;
    const cJSON *d = call(srv, c, "scene_get", cJSON_Parse(args), 1, &resp);
    const cJSON *j = arr(d, "json");
    cJSON *doc = cJSON_IsString(j) ? cJSON_Parse(j->valuestring) : cJSON_Duplicate(j, 1);
    cJSON_Delete(resp);
    return doc;
}

static const cJSON *module_named(const cJSON *mods, const char *name) {
    const cJSON *m;
    cJSON_ArrayForEach(m, mods) {
        const cJSON *nm = arr(m, "name");
        if (cJSON_IsString(nm) && strcmp(nm->valuestring, name) == 0) {
            return m;
        }
    }
    return NULL;
}

static void test_tools(McpServer *srv, Cap *c) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "bracket");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_scene));
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    /* waves in the beam: a region of its own */
    const cJSON *d = call(
        srv, c, "struct_setup",
        cJSON_Parse("{\"scene\":\"bracket\",\"entity\":\"beam\",\"name\":\"dyn\",\"cell\":0.005,"
                    "\"options\":{\"device\":\"cpu\",\"background\":\"none\",\"boundaries\":"
                    "[{\"where\":\"xmin\",\"type\":\"fixed\"}],\"sources\":[{\"name\":\"hit\","
                    "\"kind\":\"force\",\"position\":[0.095,0.01,0.01],\"force\":100,"
                    "\"signal\":\"ricker\",\"frequency\":50000}],\"probes\":[{\"name\":\"tip\","
                    "\"position\":[0.09,0.01,0.01]},{\"name\":\"root\",\"position\":"
                    "[0.01,0.01,0.01]}]}}"),
        1, &resp);
    const cJSON *res = cJSON_GetArrayItem(arr(d, "results"), 0);
    const cJSON *mod = arr(res, "module");
    CHECK(cJSON_IsString(mod) && strcmp(mod->valuestring, "dyn") == 0);
    cJSON_Delete(resp);
    /* statics and modes of the beam held by the wall, on the region around both */
    call0(srv, c, "struct_setup",
          "{\"scene\":\"bracket\",\"region\":\"r\",\"name\":\"stat\",\"options\":{\"analysis\":"
          "\"static\",\"device\":\"cpu\",\"background\":\"none\",\"gravity\":\"standard\","
          "\"tolerance\":1e-10,\"boundaries\":[{\"where\":\"object\",\"entity\":\"wall\","
          "\"type\":\"fixed\"}],\"loads\":[{\"kind\":\"force\",\"position\":[0.095,0.01,0.015],"
          "\"direction\":[0,0,-1],\"amount\":200}]}}",
          1);
    call0(srv, c, "struct_setup",
          "{\"scene\":\"bracket\",\"region\":\"r\",\"name\":\"modes\",\"options\":{\"analysis\":"
          "\"modal\",\"modes\":4,\"device\":\"cpu\",\"background\":\"none\",\"boundaries\":"
          "[{\"where\":\"object\",\"entity\":\"wall\",\"type\":\"fixed\"}]}}",
          1);
    /* refused set-ups change nothing */
    call0(srv, c, "struct_setup", "{\"scene\":\"bracket\",\"entity\":\"nothing\",\"cell\":0.01}",
          0);
    call0(srv, c, "struct_setup", "{\"scene\":\"bracket\",\"region\":\"nowhere\"}", 0);
    call0(srv, c, "struct_setup", "{\"scene\":\"bracket\",\"name\":\"dyn\"}", 0);
    call0(srv, c, "struct_setup",
          "{\"scene\":\"bracket\",\"entity\":\"beam\",\"name\":\"dyn\",\"options\":{\"courant\":"
          "2}}",
          0);
    call0(srv, c, "struct_setup",
          "{\"scene\":\"bracket\",\"entity\":\"beam\",\"name\":\"dyn\",\"options\":3}", 0);
    d = call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"bracket\"}"), 1, &resp);
    const int world = (int)num(d, "world");
    cJSON_Delete(resp);
    char args[512];
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_run", args, 1);
    /* the report of all three */
    d = call(srv, c, "struct_report", cJSON_Parse(args), 1, &resp);
    const cJSON *mods = arr(d, "modules");
    CHECK(cJSON_GetArraySize(mods) == 3);
    const cJSON *dyn = module_named(mods, "dyn"), *stat = module_named(mods, "stat");
    const cJSON *modal = module_named(mods, "modes");
    printf("  struct_report: dyn %g steps, cp %.1f m/s, %.3g J put in; stat u_max %.4g m, vm "
           "%.4g Pa, %g CG iterations; %d modes\n",
           num(dyn, "steps"), num(dyn, "cp_max"), num(arr(dyn, "energy"), "put_in"),
           num(stat, "u_max"), num(stat, "vm_max"), num(arr(stat, "solver"), "iterations"),
           cJSON_GetArraySize(arr(arr(modal, "modal"), "modes")));
    CHECK(num(dyn, "steps") > 50.0 && num(dyn, "cp_max") > 5000.0);
    CHECK(num(arr(dyn, "energy"), "put_in") > 0.0 && num(dyn, "solid_cells") == 320.0);
    CHECK(cJSON_IsFalse(arr(dyn, "on_gpu")) && cJSON_GetArraySize(arr(dyn, "probes")) == 2);
    CHECK(num(stat, "solves") >= 1.0 && num(stat, "u_max") > 0.0 && num(stat, "vm_max") > 0.0);
    CHECK(num(arr(stat, "solver"), "iterations") > 0.0);
    CHECK(num(arr(stat, "solver"), "residual") <= 1e-10);
    CHECK(num(stat, "yield_ratio_max") > 0.0 && num(stat, "yield_ratio_max") < 1.0);
    const cJSON *ml = arr(arr(modal, "modal"), "modes");
    CHECK(cJSON_GetArraySize(ml) == 4);
    double fprev = 0.0;
    const cJSON *mo;
    cJSON_ArrayForEach(mo, ml) {
        /* the beam's square section: its two lowest bending modes are a pair */
        CHECK(num(mo, "frequency") > 0.0 && num(mo, "frequency") >= fprev * (1.0 - 1e-6));
        fprev = num(mo, "frequency");
        CHECK(cJSON_GetArraySize(arr(mo, "participation")) == 3);
        CHECK(cJSON_GetArraySize(arr(mo, "effective_mass")) == 3);
    }
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"module\":\"stat\"}", world);
    d = call(srv, c, "struct_report", cJSON_Parse(args), 1, &resp);
    CHECK(cJSON_GetArraySize(arr(d, "modules")) == 1);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"module\":\"nobody\"}", world);
    call0(srv, c, "struct_report", args, 0);
    /* a probe's series a page at a time */
    snprintf(args, sizeof args, "{\"world\":%d,\"probe\":\"tip\",\"limit\":5}", world);
    d = call(srv, c, "struct_series", cJSON_Parse(args), 1, &resp);
    CHECK(cJSON_GetArraySize(arr(d, "rows")) == 5);
    CHECK(cJSON_GetArraySize(cJSON_GetArrayItem(arr(d, "rows"), 0)) == 7);
    const double total = num(d, "total");
    const cJSON *next = arr(d, "next_cursor");
    CHECK(cJSON_IsString(next) && total > 50.0);
    char more[512];
    snprintf(more, sizeof more,
             "{\"world\":%d,\"probe\":\"root\",\"quantity\":\"displacement\",\"limit\":4,"
             "\"every\":2,\"cursor\":\"%s\"}",
             world, cJSON_IsString(next) ? next->valuestring : "");
    cJSON_Delete(resp);
    d = call(srv, c, "struct_series", cJSON_Parse(more), 1, &resp);
    CHECK(num(d, "every") == 2.0 && num(d, "offset") == 5.0);
    CHECK(cJSON_GetArraySize(arr(d, "rows")) == 4);
    CHECK(cJSON_GetArraySize(cJSON_GetArrayItem(arr(d, "rows"), 0)) == 4);
    CHECK(fabs(num(d, "total") - ceil(total / 2.0)) < 0.5);
    cJSON_Delete(resp);
    /* the last page: the whole series, the peak tip velocity */
    snprintf(args, sizeof args,
             "{\"world\":%d,\"module\":\"dyn\",\"quantity\":\"velocity\",\"limit\":100000}", world);
    d = call(srv, c, "struct_series", cJSON_Parse(args), 1, &resp);
    double vpeak = 0.0;
    const cJSON *row;
    cJSON_ArrayForEach(row, arr(d, "rows")) {
        vpeak = fmax(vpeak, fabs(cJSON_GetArrayItem(row, 3)->valuedouble));
    }
    printf("  struct_series: %g samples, the tip moves at up to %.4g m/s\n", total, vpeak);
    CHECK(vpeak > 0.0);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"probe\":\"nobody\"}", world);
    call0(srv, c, "struct_series", args, 0);
    snprintf(args, sizeof args, "{\"world\":%d,\"quantity\":\"heat\"}", world);
    call0(srv, c, "struct_series", args, 0);
    snprintf(args, sizeof args, "{\"world\":%d,\"module\":\"stat\"}", world);
    call0(srv, c, "struct_series", args, 0); /* statics records no series */
    /* a plane of von Mises stress of the loaded beam, a page at a time */
    snprintf(args, sizeof args,
             "{\"world\":%d,\"module\":\"stat\",\"axis\":\"y\",\"position\":0.01,\"limit\":10}",
             world);
    d = call(srv, c, "struct_slice", cJSON_Parse(args), 1, &resp);
    CHECK(num(d, "total") == 22.0 * 4.0 && cJSON_GetArraySize(arr(d, "values")) == 10);
    CHECK(cJSON_IsString(arr(d, "next_cursor")));
    const cJSON *unit = arr(d, "unit");
    CHECK(cJSON_IsString(unit) && strcmp(unit->valuestring, "Pa") == 0);
    cJSON_Delete(resp);
    snprintf(args, sizeof args,
             "{\"world\":%d,\"module\":\"stat\",\"quantity\":\"uz\",\"axis\":\"y\"}", world);
    d = call(srv, c, "struct_slice", cJSON_Parse(args), 1, &resp);
    double uz_min = 0.0;
    const cJSON *v;
    cJSON_ArrayForEach(v, arr(d, "values")) {
        uz_min = fmin(uz_min, v->valuedouble);
    }
    printf("  struct_slice: %g values, the beam sags %.4g mm\n", num(d, "total"), 1e3 * uz_min);
    CHECK(uz_min < 0.0 && num(d, "total") == 88.0);
    cJSON_Delete(resp);
    snprintf(args, sizeof args,
             "{\"world\":%d,\"module\":\"stat\",\"quantity\":\"sxy\",\"axis\":\"x\"}", world);
    call0(srv, c, "struct_slice", args, 1);
    snprintf(args, sizeof args, "{\"world\":%d,\"quantity\":\"colour\"}", world);
    call0(srv, c, "struct_slice", args, 0);
    /* the modes, one shown */
    snprintf(args, sizeof args, "{\"world\":%d,\"module\":\"modes\"}", world);
    d = call(srv, c, "struct_modes", cJSON_Parse(args), 1, &resp);
    CHECK(cJSON_GetArraySize(arr(d, "modes")) == 4 && num(d, "mode_shown") == 1.0);
    cJSON_Delete(resp);
    snprintf(args, sizeof args,
             "{\"world\":%d,\"module\":\"modes\",\"quantity\":\"u\",\"limit\":100000}", world);
    d = call(srv, c, "struct_slice", cJSON_Parse(args), 1, &resp);
    double first = 0.0;
    cJSON_ArrayForEach(v, arr(d, "values")) {
        first += v->valuedouble;
    }
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"module\":\"modes\",\"show\":3}", world);
    d = call(srv, c, "struct_modes", cJSON_Parse(args), 1, &resp);
    CHECK(num(d, "mode_shown") == 3.0);
    cJSON_Delete(resp);
    snprintf(args, sizeof args,
             "{\"world\":%d,\"module\":\"modes\",\"quantity\":\"u\",\"limit\":100000}", world);
    d = call(srv, c, "struct_slice", cJSON_Parse(args), 1, &resp);
    double second = 0.0;
    cJSON_ArrayForEach(v, arr(d, "values")) {
        second += v->valuedouble;
    }
    cJSON_Delete(resp);
    CHECK(first > 0.0 && second > 0.0 && fabs(first - second) > 1e-6 * first);
    cJSON *doc = scene_doc(srv, c, "bracket");
    const cJSON *pm;
    double shown = 0.0;
    cJSON_ArrayForEach(pm, arr(doc, "physics")) {
        const cJSON *nm = arr(pm, "name");
        if (cJSON_IsString(nm) && strcmp(nm->valuestring, "modes") == 0) {
            shown = num(pm, "mode_shown");
        }
    }
    CHECK(shown == 3.0);
    cJSON_Delete(doc);
    snprintf(args, sizeof args, "{\"world\":%d,\"module\":\"modes\",\"show\":9}", world);
    call0(srv, c, "struct_modes", args, 0);
    snprintf(args, sizeof args, "{\"world\":%d,\"module\":\"stat\"}", world);
    call0(srv, c, "struct_modes", args, 0); /* not modal */
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_close", args, 1);
    call0(srv, c, "struct_report", args, 0); /* closed */
    call0(srv, c, "struct_slice", args, 0);
    /* every option stays editable by its path, checked against its option */
    call0(srv, c, "prop_set",
          "{\"scene\":\"bracket\",\"path\":\"physics/stat/loads/0/amount\",\"value\":300}", 1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"bracket\",\"path\":\"physics/dyn/courant\",\"value\":2}", 0);
    /* undo the edit, the mode shown and the three set-ups: no structures again */
    call0(srv, c, "undo", "{\"scene\":\"bracket\",\"steps\":5}", 1);
    doc = scene_doc(srv, c, "bracket");
    CHECK(cJSON_GetArraySize(arr(doc, "physics")) == 0);
    CHECK(cJSON_GetArraySize(arr(doc, "regions")) == 1);
    cJSON_Delete(doc);
}

/* temperature_from: a heat module's temperature coupled in for thermal stress, in one step */
static void test_thermal(McpServer *srv, Cap *c) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "hot");
    cJSON *doc = cJSON_Parse(k_scene);
    cJSON_AddItemToObject(doc, "physics",
                          cJSON_Parse("[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\"}]"));
    cJSON_AddItemToObject(a, "json", doc);
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    /* a heat module's name is taken */
    call0(srv, c, "struct_setup", "{\"scene\":\"hot\",\"region\":\"r\",\"name\":\"heat\"}", 0);
    call0(srv, c, "struct_setup",
          "{\"scene\":\"hot\",\"region\":\"r\",\"name\":\"s\",\"temperature_from\":\"heat.T\","
          "\"options\":{\"boundaries\":[{\"where\":\"object\",\"entity\":\"wall\",\"type\":"
          "\"fixed\"}]}}",
          1);
    cJSON *got = scene_doc(srv, c, "hot");
    int coupled = 0, ok = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, arr(got, "couplings")) {
        const cJSON *from = arr(it, "from"), *to = arr(it, "to");
        coupled |= cJSON_IsString(from) && cJSON_IsString(to) &&
                   strcmp(from->valuestring, "heat.T") == 0 &&
                   strcmp(to->valuestring, "s.temperature") == 0;
    }
    cJSON_ArrayForEach(it, arr(got, "physics")) {
        const cJSON *nm = arr(it, "name"), *an = arr(it, "analysis");
        const cJSON *ts = arr(it, "temperature_source");
        if (cJSON_IsString(nm) && strcmp(nm->valuestring, "s") == 0) {
            ok = cJSON_IsString(an) && strcmp(an->valuestring, "static") == 0 &&
                 cJSON_IsString(ts) && strcmp(ts->valuestring, "coupling") == 0;
        }
    }
    CHECK(coupled && ok);
    cJSON_Delete(got);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: test_mcp_struct OUT_DIR\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    Cap c;
    memset(&c, 0, sizeof c);
    c.ch.send = cap_send;
    hem_mutex_init(&c.lock);
    hem_cond_init(&c.cond);
    c.msgs = cJSON_CreateArray();
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = argv[1];
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    CHECK(srv != NULL);
    if (srv) {
        int before = hem_test_failures;
        test_tools(srv, &c);
        printf("[%s] test_tools\n", hem_test_failures == before ? " OK " : "FAIL");
        before = hem_test_failures;
        test_thermal(srv, &c);
        printf("[%s] test_thermal\n", hem_test_failures == before ? " OK " : "FAIL");
        mcp_server_destroy(srv);
    }
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    return TEST_EXIT();
}
