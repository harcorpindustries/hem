/*
 * MCP acoustics tools (src/mcp/tools_acoustics.c), end to end in memory: acoustics_setup on
 * an entity (one undo step), a world opened and run, acoustics_report, acoustics_probe (paged
 * series and spectra), acoustics_map, acoustics_room and acoustics_auralise (a WAV file read
 * back), options edited by their paths, refusals, and undo.
 *
 * usage: test_mcp_acoustics OUT_DIR
 */
#include "hem_test.h"

#include "acoustics/acoustics.h"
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

static const char k_room[] =
    "{\"schema_version\":2,\"name\":\"room\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.1},"
    "\"time\":{\"steps\":1},\"materials\":[{\"name\":\"air\",\"library\":\"air\"}],"
    "\"objects\":[{\"name\":\"room\",\"type\":\"box\",\"material\":\"air\","
    "\"min\":[0,0,0],\"max\":[0.6,0.5,0.4]}],"
    "\"world\":{\"window\":0.01,\"end_time\":0.06}}";

static void test_tools(McpServer *srv, Cap *c, const char *out) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "room");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_room));
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    const cJSON *d = call(
        srv, c, "acoustics_setup",
        cJSON_Parse("{\"scene\":\"room\",\"entity\":\"room\",\"cell\":0.05,\"options\":{"
                    "\"device\":\"cpu\",\"boundaries\":[{\"where\":\"all\",\"type\":"
                    "\"absorption\",\"absorption\":0.2}],\"sources\":[{\"kind\":\"monopole\","
                    "\"position\":[0.12,0.13,0.11],\"signal\":\"gaussian\",\"frequency\":1000}],"
                    "\"probes\":[{\"name\":\"mic\",\"position\":[0.45,0.35,0.3]}],"
                    "\"monitors\":[{\"name\":\"level\",\"kind\":\"spl\",\"extent\":\"volume\"},"
                    "{\"name\":\"map\",\"axis\":\"z\",\"position\":0.2,\"frequencies\":[500,800]}"
                    "]}}"),
        1, &resp);
    const cJSON *res = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "results"), 0);
    const cJSON *mod = cJSON_GetObjectItemCaseSensitive(res, "module");
    CHECK(cJSON_IsString(mod) && strcmp(mod->valuestring, "acoustics") == 0);
    cJSON_Delete(resp);
    /* refused set-ups change nothing */
    call0(srv, c, "acoustics_setup", "{\"scene\":\"room\",\"entity\":\"nothing\",\"cell\":0.05}",
          0);
    call0(srv, c, "acoustics_setup",
          "{\"scene\":\"room\",\"entity\":\"room\",\"options\":{\"courant\":2}}", 0);
    d = call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"room\"}"), 1, &resp);
    const int world = (int)num(d, "world");
    cJSON_Delete(resp);
    char args[512];
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_run", args, 1);
    d = call(srv, c, "acoustics_report", cJSON_Parse(args), 1, &resp);
    const cJSON *m0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "modules"), 0);
    const cJSON *pr = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(m0, "probes"), 0);
    const double samples = num(pr, "samples"), dt = num(m0, "time_step");
    printf("  acoustics_report: %g cells on the %s, %g samples of %.3g s, sound %.2f m/s\n",
           num(m0, "cells"),
           cJSON_IsString(cJSON_GetObjectItemCaseSensitive(m0, "device"))
               ? cJSON_GetObjectItemCaseSensitive(m0, "device")->valuestring
               : "?",
           samples, dt, num(cJSON_GetObjectItemCaseSensitive(m0, "sound_speed"), "max"));
    CHECK(num(m0, "cells") == 12.0 * 10.0 * 8.0);
    CHECK(samples > 100.0 && fabs(samples * dt - 0.06) < 2.0 * dt);
    cJSON_Delete(resp);
    /* the series a page at a time */
    snprintf(args, sizeof args, "{\"world\":%d,\"probe\":\"mic\",\"limit\":10}", world);
    d = call(srv, c, "acoustics_probe", cJSON_Parse(args), 1, &resp);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "values")) == 10);
    const cJSON *next = cJSON_GetObjectItemCaseSensitive(d, "next_cursor");
    CHECK(cJSON_IsString(next));
    char more[512];
    snprintf(more, sizeof more,
             "{\"world\":%d,\"probe\":\"mic\",\"limit\":10,\"every\":5,\"cursor\":\"%s\"}", world,
             cJSON_IsString(next) ? next->valuestring : "");
    cJSON_Delete(resp);
    d = call(srv, c, "acoustics_probe", cJSON_Parse(more), 1, &resp);
    CHECK(num(d, "offset") == 10.0 && num(d, "every") == 5.0);
    cJSON_Delete(resp);
    snprintf(args, sizeof args,
             "{\"world\":%d,\"quantity\":\"spectrum\",\"f_min\":100,\"f_max\":2000,"
             "\"points\":20}",
             world);
    d = call(srv, c, "acoustics_probe", cJSON_Parse(args), 1, &resp);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "level_db")) == 20);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"quantity\":\"velocity\"}", world);
    call0(srv, c, "acoustics_probe", args, 0); /* the probe records no velocity */
    /* maps */
    snprintf(args, sizeof args, "{\"world\":%d,\"monitor\":\"map\",\"frequency_index\":1}", world);
    d = call(srv, c, "acoustics_map", cJSON_Parse(args), 1, &resp);
    CHECK(num(d, "total") == 120.0 && num(d, "frequency") == 800.0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "phase")) ==
          cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "values")));
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"monitor\":\"level\",\"limit\":5000}", world);
    d = call(srv, c, "acoustics_map", cJSON_Parse(args), 1, &resp);
    double loud = -1e9;
    const cJSON *v;
    cJSON_ArrayForEach(v, cJSON_GetObjectItemCaseSensitive(d, "values")) {
        loud = fmax(loud, v->valuedouble);
    }
    printf("  acoustics_map: %g cells, loudest Leq %.1f dB\n", num(d, "total"), loud);
    CHECK(num(d, "total") == 960.0 && loud > 40.0);
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d,\"monitor\":\"map\",\"frequency_index\":2}", world);
    call0(srv, c, "acoustics_map", args, 0);
    /* room acoustics, with the classical predictions */
    snprintf(args, sizeof args,
             "{\"world\":%d,\"probe\":\"mic\",\"volume\":0.12,\"surface\":1.48,"
             "\"absorption\":0.3}",
             world);
    d = call(srv, c, "acoustics_room", cJSON_Parse(args), 1, &resp);
    const cJSON *bb = cJSON_GetObjectItemCaseSensitive(d, "broadband");
    const cJSON *pred = cJSON_GetObjectItemCaseSensitive(d, "prediction");
    printf("  acoustics_room: EDT %.4f s, C80 %.2f dB, D50 %.3f; Sabine %.4f s, Eyring %.4f s\n",
           num(bb, "edt"), num(bb, "c80"), num(bb, "d50"), num(pred, "sabine"),
           num(pred, "eyring"));
    CHECK(num(bb, "d50") > 0.0 && num(bb, "d50") <= 1.0);
    CHECK(num(pred, "eyring") < num(pred, "sabine"));
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "bands")) > 0);
    cJSON_Delete(resp);
    /* auralisation */
    snprintf(args, sizeof args,
             "{\"world\":%d,\"probe\":\"mic\",\"path\":\"aur/listener.wav\",\"rate\":44100}",
             world);
    d = call(srv, c, "acoustics_auralise", cJSON_Parse(args), 1, &resp);
    CHECK(num(d, "rate") == 44100.0);
    cJSON_Delete(resp);
    char path[1024];
    snprintf(path, sizeof path, "%s/aur/listener.wav", out);
    float *s = NULL;
    size_t n = 0;
    double rate = 0.0;
    char err[256] = "";
    CHECK(ac_wav_read(path, 0, &s, &n, &rate, err, sizeof err) == 0);
    printf("  acoustics_auralise: %zu samples at %.0f Hz\n", n, rate);
    CHECK(rate == 44100.0 && fabs((double)n / rate - 0.06) < 0.002);
    free(s);
    snprintf(args, sizeof args, "{\"world\":%d,\"probe\":\"mic\",\"rate\":100}", world);
    call0(srv, c, "acoustics_auralise", args, 0);
    snprintf(args, sizeof args, "{\"world\":%d,\"probe\":\"nobody\"}", world);
    call0(srv, c, "acoustics_room", args, 0);
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_close", args, 1);
    call0(srv, c, "acoustics_report", args, 0); /* closed */
    /* every option stays editable by its path, checked against its option */
    call0(srv, c, "prop_set",
          "{\"scene\":\"room\",\"path\":\"physics/acoustics/boundaries/0/absorption\","
          "\"value\":0.3}",
          1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"room\",\"path\":\"physics/acoustics/boundaries/0/absorption\","
          "\"value\":1.5}",
          0);
    /* undo the edit and the set-up: no acoustics again */
    call0(srv, c, "undo", "{\"scene\":\"room\",\"steps\":2}", 1);
    d = call(srv, c, "scene_get", cJSON_Parse("{\"scene\":\"room\"}"), 1, &resp);
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(d, "json");
    cJSON *doc = cJSON_IsString(j) ? cJSON_Parse(j->valuestring) : cJSON_Duplicate(j, 1);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(doc, "physics")) == 0);
    cJSON_Delete(doc);
    cJSON_Delete(resp);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: test_mcp_acoustics OUT_DIR\n");
        return 2;
    }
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
        const int before = hem_test_failures;
        test_tools(srv, &c, argv[1]);
        printf("[%s] test_tools\n", hem_test_failures == before ? " OK " : "FAIL");
        mcp_server_destroy(srv);
    }
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    return TEST_EXIT();
}
