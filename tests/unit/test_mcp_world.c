/*
 * MCP world tools (src/mcp/tools_world.c), end to end in memory:
 *   - every option of every option set (schema/options.h) can be set through MCP and reads back
 *     from the stored scene, and every key of a stored version 2 scene is described by an
 *     option set: the schema, the scene format and the tools agree in both directions
 *   - the material library (built-in and session) and material physics with evaluation at a
 *     temperature
 *   - worlds: open, step, run, status with the energy budget, field registry and reads, checkpoint
 *     save / load continuing bit for bit, close, and the errors
 *
 * usage: test_mcp_world OUT_DIR
 */
#include "hem_test.h"

#include <cJSON.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "mcp/mcp.h"
#include "platform/thread.h"
#include "schema/options.h"

typedef struct Cap {
    McpChannel ch;
    HemMutex lock;
    HemCond cond;
    cJSON *msgs;
    int bad;
} Cap;

static void cap_send(McpChannel *ch, const char *json) {
    Cap *c = (Cap *)ch;
    cJSON *m = cJSON_Parse(json);
    hem_mutex_lock(&c->lock);
    if (m) {
        cJSON_AddItemToArray(c->msgs, m);
    } else {
        c->bad++;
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

/* tools/call with an argument object (consumed); returns structuredContent (caller deletes the
 * returned response through *resp). */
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

/* call and discard */
static void call0(McpServer *srv, Cap *c, const char *tool, const char *args_json, int expect_ok) {
    cJSON *resp = NULL;
    call(srv, c, tool, cJSON_Parse(args_json), expect_ok, &resp);
    cJSON_Delete(resp);
}

static const char *error_text(const cJSON *resp) {
    const cJSON *content = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(resp, "result"), "content");
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(content, 0), "text");
    return cJSON_IsString(t) ? t->valuestring : "";
}

static double num(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : NAN;
}

/* The stored scene (caller deletes). */
static cJSON *scene(McpServer *srv, Cap *c) {
    cJSON *resp = NULL;
    const cJSON *d = call(srv, c, "scene_get", NULL, 1, &resp);
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(d, "json");
    cJSON *out = cJSON_IsString(j) ? cJSON_Parse(j->valuestring) : cJSON_Duplicate(j, 1);
    cJSON_Delete(resp);
    return out;
}

static const char *k_base =
    "{\"schema_version\":2,\"name\":\"world\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.25},"
    "\"time\":{\"steps\":10},\"materials\":[{\"name\":\"m\",\"eps_r\":2,"
    "\"fluid\":{\"molar_mass\":0.029,\"gamma\":1.4}}],"
    "\"world\":{\"window\":0.1,\"end_time\":1},"
    "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":1,\"cell\":0.25},"
    "{\"name\":\"fine\",\"min\":0.25,\"max\":0.75,\"cell\":0.125}],"
    "\"physics\":[{\"name\":\"a\",\"kind\":\"source\",\"region\":\"fine\",\"max_step\":0.02},"
    "{\"name\":\"b\",\"kind\":\"relaxation\",\"region\":\"r\"}],"
    "\"couplings\":[{\"from\":\"a.q\",\"to\":\"b.source\",\"transfer\":\"conservative\"}],"
    "\"frames\":[{\"name\":\"f1\"}],"
    "\"objects\":[{\"name\":\"ob\",\"type\":\"box\",\"material\":\"m\",\"min\":[0.1,0.1,0.1],"
    "\"max\":[0.2,0.2,0.2]}]}";

/* ------------------------------------------------------------------ reachability */

#define BIG 1e299

static cJSON *sample(const HemOption *o) {
    const double lo = o->min > -BIG ? o->min : -1.0;
    const double hi = o->max < BIG ? o->max : lo + 3.0;
    double mid = 0.5 * (lo + hi);
    if (mid == 0.0) {
        mid = 0.25 * hi;
    }
    switch (o->type) {
    case HEM_OPT_NUMBER:
        return cJSON_CreateNumber(o->min > -BIG || o->max < BIG ? mid : 1.5);
    case HEM_OPT_INTEGER:
        return cJSON_CreateNumber(floor(mid) > 0 ? floor(mid) : 1);
    case HEM_OPT_BOOL:
        return cJSON_CreateTrue();
    case HEM_OPT_ENUM: {
        const char *last = strrchr(o->choices, '|');
        return cJSON_CreateString(last ? last + 1 : o->choices);
    }
    case HEM_OPT_VEC3: {
        const double v[3] = {0.1, 0.2, 0.3};
        return cJSON_CreateDoubleArray(v, 3);
    }
    case HEM_OPT_PROPERTY: {
        cJSON *p = cJSON_CreateObject();
        const double T[2] = {250.0, 350.0}, val[2] = {mid, mid};
        cJSON_AddItemToObject(p, "T", cJSON_CreateDoubleArray(T, 2));
        cJSON_AddItemToObject(p, "value", cJSON_CreateDoubleArray(val, 2));
        return p;
    }
    case HEM_OPT_NAME:
        return cJSON_CreateString(o->choices ? o->choices : "x2");
    case HEM_OPT_FIELD:
        return cJSON_CreateString(strcmp(o->key, "to") == 0 ? "b.other" : "a.other");
    case HEM_OPT_PATH:
        return cJSON_CreateString("out/x.csv");
    case HEM_OPT_STRING:
        return cJSON_CreateString("text");
    case HEM_OPT_MAP: {
        cJSON *m = cJSON_CreateObject();
        cJSON_AddNumberToObject(m, "N2", 0.5);
        return m;
    }
    case HEM_OPT_OBJECT:
    case HEM_OPT_ANY:
        return NULL; /* covered by its own set, or free-form */
    case HEM_OPT_REF:
        if (o->ref && strcmp(o->ref, "object") == 0) {
            return cJSON_CreateString("ob");
        }
        return cJSON_CreateString(o->ref && strcmp(o->ref, "region") == 0 ? "fine" : "f1");
    case HEM_OPT_UINT:
    case HEM_OPT_FREQS:
    case HEM_OPT_RECT:
        return NULL; /* bound sets only: checked by unit.option_parity */
    case HEM_OPT_ARRAY: {
        if (o->ref) {
            return NULL; /* lists of objects: their set is checked on its own */
        }
        const double v[2] = {mid, mid};
        return cJSON_CreateDoubleArray(v, 2);
    }
    }
    return cJSON_CreateNull();
}

static int same(const cJSON *a, const cJSON *b) {
    if (cJSON_IsNumber(a) && cJSON_IsNumber(b)) {
        return fabs(a->valuedouble - b->valuedouble) <= 1e-12 * fabs(a->valuedouble) + 1e-300;
    }
    if (cJSON_IsArray(a) && cJSON_IsArray(b)) {
        if (cJSON_GetArraySize(a) != cJSON_GetArraySize(b)) {
            return 0;
        }
        for (int i = 0; i < cJSON_GetArraySize(a); ++i) {
            if (!same(cJSON_GetArrayItem(a, i), cJSON_GetArrayItem(b, i))) {
                return 0;
            }
        }
        return 1;
    }
    if (cJSON_IsObject(a) && cJSON_IsObject(b)) {
        for (const cJSON *it = a->child; it; it = it->next) {
            if (!same(it, cJSON_GetObjectItemCaseSensitive(b, it->string))) {
                return 0;
            }
        }
        return 1;
    }
    return cJSON_Compare(a, b, 1);
}

static cJSON *find_by(cJSON *arr, const char *key, const char *value) {
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(it, key);
        if (cJSON_IsString(v) && strcmp(v->valuestring, value) == 0) {
            return it;
        }
    }
    return NULL;
}

/* A valid list item for a set, with `key` set to `v` (consumed). */
static cJSON *item_for(const HemOptionSet *set, const char *key, cJSON *v, const char **list) {
    cJSON *it = NULL;
    if (strcmp(set->id, "frame") == 0) {
        *list = "frames";
        it = cJSON_Parse("{\"name\":\"ft\"}");
    } else if (strcmp(set->id, "object") == 0) {
        *list = "objects";
        it = cJSON_Parse("{\"name\":\"ob2\",\"type\":\"box\",\"material\":\"m\","
                         "\"min\":[0.1,0.1,0.1],\"max\":[0.3,0.3,0.3]}");
    } else if (strcmp(set->id, "units") == 0) {
        *list = "physics";
        it = cJSON_Parse("{\"name\":\"pu\",\"kind\":\"source\",\"region\":\"r\"}");
        cJSON *u = cJSON_AddObjectToObject(it, "units");
        cJSON_AddItemToObject(u, key, v);
        return it;
    } else if (strcmp(set->id, "region") == 0) {
        *list = "regions";
        it = cJSON_Parse("{\"name\":\"rt\",\"min\":0,\"max\":1,\"cell\":0.1}");
    } else if (strcmp(set->id, "physics") == 0 || strncmp(set->id, "module.", 7) == 0) {
        *list = "physics";
        it = cJSON_Parse("{\"name\":\"pt\",\"kind\":\"unknown_kind\",\"region\":\"r\"}");
        if (strncmp(set->id, "module.", 7) == 0) {
            cJSON_ReplaceItemInObjectCaseSensitive(it, "kind", cJSON_CreateString(set->id + 7));
        }
        if (strcmp(key, "region") == 0) {
            cJSON_Delete(v);
            v = cJSON_CreateString("fine");
        }
    } else if (strcmp(set->id, "feature_type") == 0) {
        *list = "feature_types";
        it = cJSON_Parse("{\"name\":\"ftx\",\"body\":{\"nodes\":[],\"outputs\":[]}}");
    } else if (strcmp(set->id, "feature") == 0) {
        /* a call of the type "x2" test_reachable defines for it */
        *list = "features";
        it = cJSON_Parse("{\"type\":\"x2\",\"params\":{}}");
    } else if (strcmp(set->id, "coupling") == 0) {
        *list = "couplings";
        it = cJSON_Parse("{\"from\":\"a.q\",\"to\":\"b.source\"}");
    } else if (strcmp(set->id, "output") == 0) {
        *list = "outputs";
        it = cJSON_Parse("{\"field\":\"b.u\",\"kind\":\"volume\",\"file\":\"u.vti\"}");
        if (strcmp(key, "at") == 0) {
            cJSON_ReplaceItemInObjectCaseSensitive(it, "kind", cJSON_CreateString("series"));
        } else if (strcmp(key, "axis") == 0 || strcmp(key, "position") == 0 ||
                   strcmp(key, "kind") == 0) {
            cJSON_ReplaceItemInObjectCaseSensitive(it, "kind", cJSON_CreateString("slice"));
            cJSON_AddStringToObject(it, "axis", "y");
            cJSON_AddNumberToObject(it, "position", 0.5);
            if (strcmp(key, "kind") == 0) {
                cJSON_Delete(v);
                v = cJSON_CreateString("slice");
            }
        }
    }
    if (it) {
        cJSON_DeleteItemFromObjectCaseSensitive(it, key);
        cJSON_AddItemToObject(it, key, v);
    } else {
        cJSON_Delete(v);
    }
    return it;
}

static void test_reachable(McpServer *srv, Cap *c) {
    int checked = 0;
    for (int si = 0; si < hem_option_set_count(); ++si) {
        const HemOptionSet *set = hem_option_set_at(si);
        if (hem_option_set_is_operator(set) || set->bound || hem_option_set_is_project(set) ||
            strcmp(set->id, "variable") == 0 || strcmp(set->id, "datum") == 0 ||
            strncmp(set->id, "sketch", 6) == 0) {
            continue; /* operator parameters; bound sets: unit.option_parity; project settings
                         (not in the scene): unit.project; the design sets, whose items carry
                         ids and references the loader checks: unit.option_parity and
                         unit.cad_doc */
        }
        for (int k = 0; k < set->count; ++k) {
            const HemOption *o = &set->options[k];
            cJSON *v = sample(o);
            if (!v) {
                continue; /* a nested object: its own set is checked */
            }
            if (strcmp(o->key, "frame") == 0 || strcmp(o->key, "parent") == 0) {
                cJSON_Delete(v);
                v = cJSON_CreateString("f1"); /* must name a frame that exists */
            }
            int ok = 0;
            cJSON *doc = NULL;
            if (strncmp(set->id, "environment", 11) == 0) {
                /* environment and its sub-objects: through scene_patch */
                const char *sub = set->id[11] == '.' ? set->id + 12 : NULL;
                cJSON *a = cJSON_CreateObject();
                cJSON *e =
                    cJSON_AddObjectToObject(cJSON_AddObjectToObject(a, "patch"), "environment");
                cJSON *dst = sub ? cJSON_AddObjectToObject(e, sub) : e;
                cJSON_AddItemToObject(dst, o->key, cJSON_Duplicate(v, 1));
                cJSON *resp = NULL;
                call(srv, c, "scene_patch", a, 1, &resp);
                cJSON_Delete(resp);
                doc = scene(srv, c);
                const cJSON *env = cJSON_GetObjectItemCaseSensitive(doc, "environment");
                const cJSON *holder = sub ? cJSON_GetObjectItemCaseSensitive(env, sub) : env;
                ok = same(v, cJSON_GetObjectItemCaseSensitive(holder, o->key));
            } else if (strcmp(set->id, "units") == 0) {
                const char *list = NULL;
                const int calls = strcmp(set->id, "feature") == 0;
                if (calls) { /* a feature calls a feature type: one named "x2" (sample()) */
                    call0(srv, c, "item_add",
                          "{\"list\":\"feature_types\",\"item\":{\"name\":\"x2\",\"body\":"
                          "{\"nodes\":[],\"outputs\":[]}}}",
                          1);
                }
                cJSON *item = item_for(set, o->key, cJSON_Duplicate(v, 1), &list);
                cJSON *a = cJSON_CreateObject();
                cJSON_AddStringToObject(a, "list", list);
                cJSON_AddItemToObject(a, "item", item);
                cJSON *resp = NULL;
                const cJSON *d = call(srv, c, "item_add", a, 1, &resp);
                const int index = (int)num(d, "index");
                doc = scene(srv, c);
                const cJSON *stored =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, list), index);
                ok = same(v, cJSON_GetObjectItemCaseSensitive(
                                 cJSON_GetObjectItemCaseSensitive(stored, "units"), o->key));
                cJSON_Delete(resp);
                char rm[128];
                snprintf(rm, sizeof rm, "{\"list\":\"%s\",\"index\":%d}", list, index);
                call0(srv, c, "item_remove", rm, 1);
            } else if (strncmp(set->id, "heat.", 5) == 0 || strcmp(set->id, "em.dependence") == 0) {
                /* an entry of one of a module's lists, with the key set */
                static const char *const lists[5][4] = {
                    {"heat.boundary", "boundaries", "{\"where\":\"xmin\",\"type\":\"convection\"}",
                     "heat"},
                    {"heat.source", "sources", "{\"power\":1}", "heat"},
                    {"heat.contact", "contacts", "{\"a\":\"ob\",\"b\":\"m\",\"resistance\":1e-4}",
                     "heat"},
                    {"heat.anisotropy", "anisotropy", "{\"material\":\"m\",\"factors\":[1,2,3]}",
                     "heat"},
                    {"em.dependence", "dependence", "{\"material\":\"m\"}", "em"}};
                int li = 0;
                while (li < 4 && strcmp(lists[li][0], set->id) != 0) {
                    ++li;
                }
                cJSON *el = cJSON_Parse(lists[li][2]);
                cJSON_DeleteItemFromObjectCaseSensitive(el, o->key);
                cJSON_AddItemToObject(el, o->key, cJSON_Duplicate(v, 1));
                cJSON *item = cJSON_Parse("{\"name\":\"ht\",\"region\":\"r\"}");
                cJSON_AddStringToObject(item, "kind", lists[li][3]);
                cJSON_AddItemToArray(cJSON_AddArrayToObject(item, lists[li][1]), el);
                cJSON *a = cJSON_CreateObject();
                cJSON_AddStringToObject(a, "list", "physics");
                cJSON_AddItemToObject(a, "item", item);
                cJSON *resp = NULL;
                const cJSON *d = call(srv, c, "item_add", a, 1, &resp);
                const int index = (int)num(d, "index");
                doc = scene(srv, c);
                const cJSON *stored =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, "physics"), index);
                const cJSON *entry =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(stored, lists[li][1]), 0);
                ok = same(v, cJSON_GetObjectItemCaseSensitive(entry, o->key));
                cJSON_Delete(resp);
                char rm[128];
                snprintf(rm, sizeof rm, "{\"list\":\"physics\",\"index\":%d}", index);
                call0(srv, c, "item_remove", rm, 1);
            } else if (strncmp(set->id, "acoustics.", 10) == 0) {
                /* an entry of one of an acoustics module's lists, with the key set */
                static const char *const lists[4][3] = {
                    {"acoustics.boundary", "boundaries",
                     "{\"where\":\"xmin\",\"type\":\"impedance\"}"},
                    {"acoustics.source", "sources", "{\"kind\":\"monopole\"}"},
                    {"acoustics.probe", "probes", "{\"name\":\"mic\"}"},
                    {"acoustics.monitor", "monitors", "{\"name\":\"map\",\"frequencies\":[100]}"}};
                int li = 0;
                while (li < 3 && strcmp(lists[li][0], set->id) != 0) {
                    ++li;
                }
                cJSON *el = cJSON_Parse(lists[li][2]);
                cJSON_DeleteItemFromObjectCaseSensitive(el, o->key);
                cJSON_AddItemToObject(el, o->key, cJSON_Duplicate(v, 1));
                cJSON *item =
                    cJSON_Parse("{\"name\":\"act\",\"kind\":\"acoustics\",\"region\":\"r\"}");
                cJSON_AddItemToArray(cJSON_AddArrayToObject(item, lists[li][1]), el);
                cJSON *a = cJSON_CreateObject();
                cJSON_AddStringToObject(a, "list", "physics");
                cJSON_AddItemToObject(a, "item", item);
                cJSON *resp = NULL;
                const cJSON *d = call(srv, c, "item_add", a, 1, &resp);
                const int index = (int)num(d, "index");
                doc = scene(srv, c);
                const cJSON *stored =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, "physics"), index);
                const cJSON *entry =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(stored, lists[li][1]), 0);
                ok = same(v, cJSON_GetObjectItemCaseSensitive(entry, o->key));
                cJSON_Delete(resp);
                char rm[128];
                snprintf(rm, sizeof rm, "{\"list\":\"physics\",\"index\":%d}", index);
                call0(srv, c, "item_remove", rm, 1);
            } else if (strncmp(set->id, "struct.", 7) == 0) {
                /* an entry of one of a structures module's lists, with the key set */
                static const char *const lists[4][3] = {
                    {"struct.boundary", "boundaries", "{\"where\":\"xmin\",\"type\":\"fixed\"}"},
                    {"struct.source", "sources", "{\"kind\":\"force\"}"},
                    {"struct.load", "loads", "{\"kind\":\"force\"}"},
                    {"struct.probe", "probes", "{\"name\":\"rx\"}"}};
                int li = 0;
                while (li < 3 && strcmp(lists[li][0], set->id) != 0) {
                    ++li;
                }
                cJSON *el = cJSON_Parse(lists[li][2]);
                cJSON_DeleteItemFromObjectCaseSensitive(el, o->key);
                cJSON_AddItemToObject(el, o->key, cJSON_Duplicate(v, 1));
                cJSON *item =
                    cJSON_Parse("{\"name\":\"stt\",\"kind\":\"struct\",\"region\":\"r\"}");
                cJSON_AddItemToArray(cJSON_AddArrayToObject(item, lists[li][1]), el);
                cJSON *a = cJSON_CreateObject();
                cJSON_AddStringToObject(a, "list", "physics");
                cJSON_AddItemToObject(a, "item", item);
                cJSON *resp = NULL;
                const cJSON *d = call(srv, c, "item_add", a, 1, &resp);
                const int index = (int)num(d, "index");
                doc = scene(srv, c);
                const cJSON *stored =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, "physics"), index);
                const cJSON *entry =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(stored, lists[li][1]), 0);
                ok = same(v, cJSON_GetObjectItemCaseSensitive(entry, o->key));
                cJSON_Delete(resp);
                char rm[128];
                snprintf(rm, sizeof rm, "{\"list\":\"physics\",\"index\":%d}", index);
                call0(srv, c, "item_remove", rm, 1);
            } else if (strncmp(set->id, "rigid.", 6) == 0) {
                /* an entry of one of a rigid-body module's lists, with the key set */
                static const char *const lists[2][3] = {
                    {"rigid.body", "bodies", "{\"entity\":\"ob\"}"},
                    {"rigid.joint", "joints", "{\"kind\":\"ball\",\"body\":\"ob\"}"}};
                const int li = strcmp(set->id, lists[0][0]) == 0 ? 0 : 1;
                cJSON *el = cJSON_Parse(lists[li][2]);
                cJSON_DeleteItemFromObjectCaseSensitive(el, o->key);
                cJSON_AddItemToObject(el, o->key, cJSON_Duplicate(v, 1));
                cJSON *item = cJSON_Parse("{\"name\":\"rbt\",\"kind\":\"rigid\",\"region\":\"r\"}");
                cJSON_AddItemToArray(cJSON_AddArrayToObject(item, lists[li][1]), el);
                cJSON *a = cJSON_CreateObject();
                cJSON_AddStringToObject(a, "list", "physics");
                cJSON_AddItemToObject(a, "item", item);
                cJSON *resp = NULL;
                const cJSON *d = call(srv, c, "item_add", a, 1, &resp);
                const int index = (int)num(d, "index");
                doc = scene(srv, c);
                const cJSON *stored =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, "physics"), index);
                const cJSON *entry =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(stored, lists[li][1]), 0);
                ok = same(v, cJSON_GetObjectItemCaseSensitive(entry, o->key));
                cJSON_Delete(resp);
                char rm[128];
                snprintf(rm, sizeof rm, "{\"list\":\"physics\",\"index\":%d}", index);
                call0(srv, c, "item_remove", rm, 1);
            } else if (strncmp(set->id, "lagrangian.", 11) == 0) {
                /* an entry of one of a particle module's lists, with the key set */
                static const char *const lists[3][3] = {
                    {"lagrangian.species", "species", "{\"name\":\"s\"}"},
                    {"lagrangian.source", "sources", "{\"species\":\"s\",\"min\":0,\"max\":0}"},
                    {"lagrangian.boundary", "boundaries",
                     "{\"where\":\"all\",\"type\":\"reflect\"}"}};
                int li = 0;
                for (int lk = 0; lk < 3; ++lk) {
                    li = strcmp(set->id, lists[lk][0]) == 0 ? lk : li;
                }
                cJSON *el = cJSON_Parse(lists[li][2]);
                cJSON_DeleteItemFromObjectCaseSensitive(el, o->key);
                cJSON_AddItemToObject(el, o->key, cJSON_Duplicate(v, 1));
                cJSON *item =
                    cJSON_Parse("{\"name\":\"lgt\",\"kind\":\"lagrangian\",\"region\":\"r\"}");
                cJSON_AddItemToArray(cJSON_AddArrayToObject(item, lists[li][1]), el);
                cJSON *a = cJSON_CreateObject();
                cJSON_AddStringToObject(a, "list", "physics");
                cJSON_AddItemToObject(a, "item", item);
                cJSON *resp = NULL;
                const cJSON *d = call(srv, c, "item_add", a, 1, &resp);
                const int index = (int)num(d, "index");
                doc = scene(srv, c);
                const cJSON *stored =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, "physics"), index);
                const cJSON *entry =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(stored, lists[li][1]), 0);
                ok = same(v, cJSON_GetObjectItemCaseSensitive(entry, o->key));
                cJSON_Delete(resp);
                char rm[128];
                snprintf(rm, sizeof rm, "{\"list\":\"physics\",\"index\":%d}", index);
                call0(srv, c, "item_remove", rm, 1);
            } else if (strncmp(set->id, "fluid.", 6) == 0) {
                /* an entry of one of a fluid module's lists, with the key set */
                static const char *const lists[7][3] = {
                    {"fluid.boundary", "boundaries", "{\"where\":\"xmin\",\"type\":\"velocity\"}"},
                    {"fluid.force", "forces", "{\"name\":\"drag\"}"},
                    {"fluid.probe", "probes", "{\"name\":\"pr\"}"},
                    {"fluid.plane", "planes", "{\"name\":\"pl\"}"},
                    {"fluid.scalar", "scalars", "{\"name\":\"smoke\"}"},
                    {"fluid.source", "sources", "{\"quantity\":\"smoke\"}"},
                    {"fluid.initial", "initial", "{\"temperature\":300}"}};
                int li = 0;
                while (li < 6 && strcmp(lists[li][0], set->id) != 0) {
                    ++li;
                }
                cJSON *el = cJSON_Parse(lists[li][2]);
                cJSON_DeleteItemFromObjectCaseSensitive(el, o->key);
                cJSON_AddItemToObject(el, o->key, cJSON_Duplicate(v, 1));
                cJSON *item = cJSON_Parse("{\"name\":\"flt\",\"kind\":\"fluid\",\"region\":\"r\"}");
                cJSON_AddItemToArray(cJSON_AddArrayToObject(item, lists[li][1]), el);
                cJSON *a = cJSON_CreateObject();
                cJSON_AddStringToObject(a, "list", "physics");
                cJSON_AddItemToObject(a, "item", item);
                cJSON *resp = NULL;
                const cJSON *d = call(srv, c, "item_add", a, 1, &resp);
                const int index = (int)num(d, "index");
                doc = scene(srv, c);
                const cJSON *stored =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, "physics"), index);
                const cJSON *entry =
                    cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(stored, lists[li][1]), 0);
                ok = same(v, cJSON_GetObjectItemCaseSensitive(entry, o->key));
                cJSON_Delete(resp);
                char rm[128];
                snprintf(rm, sizeof rm, "{\"list\":\"physics\",\"index\":%d}", index);
                call0(srv, c, "item_remove", rm, 1);
            } else if (strncmp(set->id, "material.", 9) == 0) {
                const char *group = set->id + 9;
                cJSON *a = cJSON_CreateObject();
                cJSON_AddStringToObject(a, "material", "m");
                cJSON *g = cJSON_AddObjectToObject(cJSON_AddObjectToObject(a, "set"), group);
                cJSON_AddItemToObject(g, o->key, cJSON_Duplicate(v, 1));
                cJSON *resp = NULL;
                call(srv, c, "material_physics", a, 1, &resp);
                cJSON_Delete(resp);
                doc = scene(srv, c);
                const cJSON *m =
                    find_by(cJSON_GetObjectItemCaseSensitive(doc, "materials"), "name", "m");
                const cJSON *got = cJSON_GetObjectItemCaseSensitive(
                    cJSON_GetObjectItemCaseSensitive(m, group), o->key);
                if (!got && strcmp(o->key, "density") == 0) { /* shared: in the first group */
                    for (const cJSON *gg = m ? m->child : NULL; gg && !got; gg = gg->next) {
                        got = cJSON_GetObjectItemCaseSensitive(gg, "density");
                    }
                }
                ok = got && same(v, got);
            } else if (strcmp(set->id, "world.dismissed") == 0) {
                /* one dismissed coupling advice, patched into the world block */
                cJSON *entry = cJSON_Parse("{\"id\":\"suggest:heat@ob\",\"key\":\"-\"}");
                cJSON_ReplaceItemInObjectCaseSensitive(entry, o->key, cJSON_Duplicate(v, 1));
                cJSON *a = cJSON_CreateObject();
                cJSON *list = cJSON_AddArrayToObject(
                    cJSON_AddObjectToObject(cJSON_AddObjectToObject(a, "patch"), "world"),
                    "dismissed");
                cJSON_AddItemToArray(list, entry);
                cJSON *resp = NULL;
                call(srv, c, "scene_patch", a, 1, &resp);
                cJSON_Delete(resp);
                doc = scene(srv, c);
                const cJSON *got = cJSON_GetArrayItem(
                    cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(doc, "world"),
                                                     "dismissed"),
                    0);
                ok = same(v, cJSON_GetObjectItemCaseSensitive(got, o->key));
                call0(srv, c, "scene_patch", "{\"patch\":{\"world\":{\"dismissed\":null}}}", 1);
            } else if (strcmp(set->id, "world") == 0) {
                cJSON *a = cJSON_CreateObject();
                cJSON_AddItemToObject(
                    cJSON_AddObjectToObject(cJSON_AddObjectToObject(a, "patch"), "world"), o->key,
                    cJSON_Duplicate(v, 1));
                cJSON *resp = NULL;
                call(srv, c, "scene_patch", a, 1, &resp);
                cJSON_Delete(resp);
                doc = scene(srv, c);
                ok = same(v, cJSON_GetObjectItemCaseSensitive(
                                 cJSON_GetObjectItemCaseSensitive(doc, "world"), o->key));
                /* put the window back for the runs below */
                call0(srv, c, "scene_patch",
                      "{\"patch\":{\"world\":{\"window\":0.1,\"end_time\":1}}}", 1);
            } else {
                const char *list = NULL;
                const int calls = strcmp(set->id, "feature") == 0;
                if (calls) { /* a feature calls a feature type: one named "x2" (sample()) */
                    call0(srv, c, "item_add",
                          "{\"list\":\"feature_types\",\"item\":{\"name\":\"x2\",\"body\":"
                          "{\"nodes\":[],\"outputs\":[]}}}",
                          1);
                }
                cJSON *item = item_for(set, o->key, cJSON_Duplicate(v, 1), &list);
                if (item) {
                    const cJSON *want = cJSON_GetObjectItemCaseSensitive(item, o->key);
                    cJSON *want_copy = cJSON_Duplicate(want, 1);
                    cJSON *a = cJSON_CreateObject();
                    cJSON_AddStringToObject(a, "list", list);
                    cJSON_AddItemToObject(a, "item", item);
                    cJSON *resp = NULL;
                    const cJSON *d = call(srv, c, "item_add", a, 1, &resp);
                    const double index = num(d, "index");
                    doc = scene(srv, c);
                    const cJSON *stored =
                        cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(doc, list), (int)index);
                    ok = same(want_copy, cJSON_GetObjectItemCaseSensitive(stored, o->key));
                    cJSON_Delete(want_copy);
                    cJSON_Delete(resp);
                    char rm[128];
                    snprintf(rm, sizeof rm, "{\"list\":\"%s\",\"index\":%d}", list, (int)index);
                    call0(srv, c, "item_remove", rm, 1);
                }
                if (calls) {
                    call0(srv, c, "item_remove", "{\"list\":\"feature_types\",\"index\":0}", 1);
                }
            }
            if (!ok) {
                char *vs = cJSON_PrintUnformatted(v);
                fprintf(stderr, "not reachable through MCP: %s.%s = %s\n", set->id, o->key,
                        vs ? vs : "");
                free(vs);
            }
            CHECK(ok);
            checked += ok;
            cJSON_Delete(v);
            cJSON_Delete(doc);
        }
    }
    printf("  %d options set through MCP and read back\n", checked);
    CHECK(checked > 50);
}

/* Every key of a stored version 2 scene is described by an option set. */
static int described(const char *set_id, const cJSON *obj, const char *where) {
    const HemOptionSet *set = hem_option_set_find(set_id);
    int ok = set != NULL;
    for (const cJSON *it = obj ? obj->child : NULL; set && it; it = it->next) {
        const HemOption *o = hem_option_find(set, it->string);
        if (!o) {
            fprintf(stderr, "%s: key '%s' has no option in set %s\n", where, it->string, set_id);
            ok = 0;
        } else if (o->type == HEM_OPT_OBJECT) {
            const HemOptionSet *sub = hem_option_subset(o);
            ok &= described(sub ? sub->id : "", it, it->string); /* nested: its own set */
        }
    }
    return ok;
}

static void test_described(McpServer *srv, Cap *c) {
    call0(srv, c, "scene_patch",
          "{\"patch\":{\"outputs\":[{\"field\":\"b.u\",\"kind\":\"slice\",\"axis\":\"z\","
          "\"position\":0.5,\"every\":0.2,\"file\":\"u.vti\"},{\"field\":\"b.u\",\"kind\":"
          "\"series\",\"at\":[0.5,0.5,0.5],\"file\":\"u.csv\"}],"
          "\"couplings\":[{\"from\":\"a.q\",\"to\":\"b.source\",\"transfer\":\"conservative\","
          "\"fill\":0.5,\"max_iterations\":3,\"tolerance\":0.1,\"theta\":0.4}]}}",
          1);
    cJSON *resp = NULL;
    cJSON *a = cJSON_Parse("{\"material\":\"m\",\"set\":{\"thermal\":{\"density\":2,"
                           "\"conductivity\":1,\"heat_capacity\":3,\"emissivity\":0.5},"
                           "\"mechanical\":{\"youngs_modulus\":1e9,\"poisson_ratio\":0.3,"
                           "\"thermal_expansion\":1e-5,\"yield_strength\":1e6},"
                           "\"acoustic\":{\"sound_speed\":300,\"attenuation\":0.1},"
                           "\"phase_change\":{\"melting_point\":300,\"latent_fusion\":1,"
                           "\"boiling_point\":400,\"latent_vaporization\":2},"
                           "\"fluid\":{\"eos\":\"ideal_gas\",\"viscosity\":1e-5,"
                           "\"surface_tension\":0.07}}}");
    call(srv, c, "material_physics", a, 1, &resp);
    cJSON_Delete(resp);
    cJSON *doc = scene(srv, c);
    int ok = described("world", cJSON_GetObjectItemCaseSensitive(doc, "world"), "world");
    const cJSON *it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(doc, "regions")) {
        ok &= described("region", it, "regions[]");
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(doc, "physics")) {
        const cJSON *kind = cJSON_GetObjectItemCaseSensitive(it, "kind");
        char id[64];
        snprintf(id, sizeof id, "module.%s", cJSON_IsString(kind) ? kind->valuestring : "");
        ok &= described(hem_option_set_find(id) ? id : "physics", it, "physics[]");
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(doc, "couplings")) {
        ok &= described("coupling", it, "couplings[]");
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(doc, "outputs")) {
        ok &= described("output", it, "outputs[]");
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(doc, "frames")) {
        ok &= described("frame", it, "frames[]");
    }
    CHECK(cJSON_GetObjectItemCaseSensitive(doc, "environment") != NULL);
    ok &= described("environment", cJSON_GetObjectItemCaseSensitive(doc, "environment"),
                    "environment");
    static const char *const groups[] = {"thermal", "fluid", "mechanical", "acoustic",
                                         "phase_change"};
    const cJSON *m = find_by(cJSON_GetObjectItemCaseSensitive(doc, "materials"), "name", "m");
    for (size_t g = 0; g < sizeof groups / sizeof groups[0]; ++g) {
        char id[64];
        snprintf(id, sizeof id, "material.%s", groups[g]);
        const cJSON *grp = cJSON_GetObjectItemCaseSensitive(m, groups[g]);
        CHECK(grp != NULL);
        ok &= described(id, grp, groups[g]);
    }
    CHECK(ok);
    cJSON_Delete(doc);
    /* the schema tool lists every set, and gives each one in full */
    const cJSON *d = call(srv, c, "world_schema", NULL, 1, &resp);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "sets")) ==
          hem_option_set_count());
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "module_kinds")) >= 3);
    cJSON_Delete(resp);
    d = call(srv, c, "world_schema", cJSON_Parse("{\"id\":\"material.thermal\"}"), 1, &resp);
    const cJSON *set = cJSON_GetObjectItemCaseSensitive(d, "set");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(set, "options")) == 4);
    CHECK(cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(d, "json_schema")));
    cJSON_Delete(resp);
    call0(srv, c, "world_schema", "{\"id\":\"nope\"}", 0);
    /* values outside the schema are refused with its message */
    call(srv, c, "material_physics",
         cJSON_Parse("{\"material\":\"m\",\"set\":{\"thermal\":{\"emissivity\":2}}}"), 0, &resp);
    CHECK(strstr(error_text(resp), "emissivity") != NULL);
    cJSON_Delete(resp);
    call0(srv, c, "material_physics",
          "{\"material\":\"m\",\"set\":{\"thermal\":{\"conductvity\":2}}}", 0);
    call0(srv, c, "item_add",
          "{\"list\":\"physics\",\"item\":{\"name\":\"s2\",\"kind\":\"source\",\"modulation\":3}}",
          0);
    call0(srv, c, "item_add",
          "{\"list\":\"physics\",\"item\":{\"name\":\"s2\",\"kind\":\"source\",\"colour\":1}}", 0);
    /* back to the plain coupling for the runs (a fill would add energy outside the source) */
    call0(srv, c, "scene_patch",
          "{\"patch\":{\"couplings\":[{\"from\":\"a.q\",\"to\":\"b.source\","
          "\"transfer\":\"conservative\"}]}}",
          1);
}

/* ------------------------------------------------------------------ materials */

static void test_materials(McpServer *srv, Cap *c, const char *out) {
    cJSON *resp = NULL;
    const cJSON *d =
        call(srv, c, "material_library", cJSON_Parse("{\"action\":\"list\"}"), 1, &resp);
    CHECK(find_by(cJSON_GetObjectItemCaseSensitive(d, "materials"), "name", "copper") != NULL);
    cJSON_Delete(resp);
    d = call(srv, c, "material_library", cJSON_Parse("{\"action\":\"get\",\"name\":\"copper\"}"), 1,
             &resp);
    const cJSON *cu = cJSON_GetObjectItemCaseSensitive(d, "material");
    CHECK(num(cu, "sigma") == 5.8e7);
    CHECK(cJSON_GetObjectItemCaseSensitive(cu, "thermal") != NULL);
    cJSON_Delete(resp);
    call0(srv, c, "material_library",
          "{\"action\":\"put\",\"material\":{\"name\":\"foam\",\"eps_r\":1.1,"
          "\"thermal\":{\"conductivity\":0.03,\"density\":30}}}",
          1);
    call0(srv, c, "material_library",
          "{\"action\":\"put\",\"material\":{\"name\":\"bad\",\"thermal\":{\"emissivity\":2}}}", 0);
    call0(srv, c, "material_library",
          "{\"action\":\"put\",\"material\":{\"name\":\"copper\",\"eps_r\":2}}", 0);
    call0(srv, c, "material_library", "{\"action\":\"use\",\"name\":\"foam\",\"as\":\"pad\"}", 1);
    call0(srv, c, "material_library", "{\"action\":\"use\",\"name\":\"copper\",\"as\":\"cu\"}", 1);
    call0(srv, c, "material_library", "{\"action\":\"use\",\"name\":\"copper\",\"as\":\"cu\"}", 0);
    cJSON *doc = scene(srv, c);
    const cJSON *mats = cJSON_GetObjectItemCaseSensitive(doc, "materials");
    const cJSON *pad = find_by((cJSON *)mats, "name", "pad");
    const cJSON *cum = find_by((cJSON *)mats, "name", "cu");
    CHECK(pad && num(pad, "eps_r") == 1.1 && cJSON_GetObjectItemCaseSensitive(pad, "thermal"));
    CHECK(cum && num(cum, "sigma") == 5.8e7 && cJSON_GetObjectItemCaseSensitive(cum, "mechanical"));
    cJSON_Delete(doc);
    /* properties at a temperature */
    d = call(srv, c, "material_physics", cJSON_Parse("{\"material\":\"cu\",\"temperature\":500}"),
             1, &resp);
    CHECK(fabs(num(cJSON_GetObjectItemCaseSensitive(d, "at_temperature"), "conductivity") - 386.0) <
          1e-9);
    cJSON_Delete(resp);
    /* save and load the session library */
    char args[1024];
    snprintf(args, sizeof args, "{\"action\":\"save\",\"path\":\"%s/lib.json\"}", out);
    call0(srv, c, "material_library", args, 1);
    call0(srv, c, "material_library", "{\"action\":\"remove\",\"name\":\"foam\"}", 1);
    call0(srv, c, "material_library", "{\"action\":\"remove\",\"name\":\"foam\"}", 0);
    call0(srv, c, "material_library", "{\"action\":\"remove\",\"name\":\"copper\"}", 0);
    snprintf(args, sizeof args, "{\"action\":\"load\",\"path\":\"%s/lib.json\"}", out);
    call0(srv, c, "material_library", args, 1);
    call0(srv, c, "material_library", "{\"action\":\"get\",\"name\":\"foam\"}", 1);
    call0(srv, c, "material_library", "{\"action\":\"fly\"}", 0);
}

/* ------------------------------------------------------------------ worlds */

static double read_at(McpServer *srv, Cap *c, const char *field) {
    char args[256];
    snprintf(args, sizeof args, "{\"field\":\"%s\",\"at\":[0.5,0.5,0.5]}", field);
    cJSON *resp = NULL;
    const cJSON *d = call(srv, c, "world_field_read", cJSON_Parse(args), 1, &resp);
    const double v = num(d, "value");
    cJSON_Delete(resp);
    return v;
}

static void test_worlds(McpServer *srv, Cap *c, const char *out) {
    cJSON *resp = NULL;
    const cJSON *d = call(srv, c, "world_open", NULL, 1, &resp);
    CHECK(num(d, "world") >= 1);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "fields")) == 3);
    cJSON_Delete(resp);
    d = call(srv, c, "world_step", cJSON_Parse("{\"windows\":10}"), 1, &resp);
    CHECK(fabs(num(d, "time") - 1.0) < 1e-9);
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(d, "energy");
    /* the fine source region covers a quarter of... its emission is what the store took in */
    CHECK(fabs(num(e, "coupling_sent") / num(e, "emitted") - 1.0) < 1e-5);
    CHECK(fabs(num(e, "coupling_received") / num(e, "coupling_sent") - 1.0) < 1e-5);
    CHECK(fabs(num(e, "received") / num(e, "coupling_received") - 1.0) < 1e-9);
    CHECK(fabs(num(e, "balance")) <= 1e-9 * num(e, "received"));
    cJSON_Delete(resp);
    d = call(srv, c, "world_fields", NULL, 1, &resp);
    const cJSON *fu = find_by(cJSON_GetObjectItemCaseSensitive(d, "fields"), "name", "b.u");
    CHECK(fu && num(fu, "max") > 0.0 &&
          strcmp(cJSON_GetObjectItemCaseSensitive(fu, "unit")->valuestring, "J/m^3") == 0);
    cJSON_Delete(resp);
    /* the store's centre cell is inside the source region: q = 1e6 W/m^3 there (default), a
     * quarter... it averages the fine cells it covers, all inside: u = q tau (1 - e^-t) */
    const double u1 = read_at(srv, c, "b.u");
    CHECK(fabs(u1 / (1e6 * (1.0 - exp(-1.0))) - 1.0) < 1e-4);
    d = call(srv, c, "world_field_read", cJSON_Parse("{\"field\":\"b.u\",\"max_values\":10}"), 1,
             &resp);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "values")) <= 10);
    cJSON_Delete(resp);
    /* checkpoint: save, step, load, step: the same values */
    char args[1024];
    snprintf(args, sizeof args, "{\"action\":\"save\",\"path\":\"%s/w.hwc\"}", out);
    call0(srv, c, "world_checkpoint", args, 1);
    call0(srv, c, "world_step", "{\"windows\":5}", 1);
    const double ua = read_at(srv, c, "b.u");
    snprintf(args, sizeof args, "{\"action\":\"load\",\"path\":\"%s/w.hwc\"}", out);
    call0(srv, c, "world_checkpoint", args, 1);
    CHECK(read_at(srv, c, "b.u") == u1);
    call0(srv, c, "world_step", "{\"windows\":5}", 1);
    CHECK(read_at(srv, c, "b.u") == ua);
    /* run to a time, with progress */
    d = call(srv, c, "world_run", cJSON_Parse("{\"until\":2.0}"), 1, &resp);
    CHECK(fabs(num(d, "time") - 2.0) < 1e-9);
    cJSON_Delete(resp);
    call0(srv, c, "world_run", "{\"until\":1.0}", 0);    /* not later than now */
    call0(srv, c, "world_step", "{\"windows\":0}", 0);   /* at least one */
    call0(srv, c, "world_step", "{\"windows\":1e9}", 0); /* over the cap */
    call0(srv, c, "world_field_read", "{\"field\":\"b.nothing\"}", 0);
    call0(srv, c, "world_field_read", "{\"field\":\"b.u\",\"component\":3}", 0);
    snprintf(args, sizeof args, "{\"action\":\"load\",\"path\":\"%s/lib.json\"}", out);
    call0(srv, c, "world_checkpoint", args, 0); /* not a checkpoint */
    d = call(srv, c, "world_status", NULL, 1, &resp);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "modules")) == 2);
    cJSON_Delete(resp);
    call0(srv, c, "world_list", "{}", 1);
    d = call(srv, c, "world_frames", cJSON_Parse("{\"to\":\"f1\",\"point\":[1,2,3]}"), 1, &resp);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "frames")) >= 2);
    CHECK(cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(d, "point")));
    cJSON_Delete(resp);
    call0(srv, c, "world_frames", "{\"to\":\"nowhere\"}", 0);
    d = call(srv, c, "world_environment", cJSON_Parse("{\"at\":[0,0,0]}"), 1, &resp);
    CHECK(cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(d, "values")));
    cJSON_Delete(resp);
    call0(srv, c, "world_close", "{}", 1);
    call0(srv, c, "world_status", "{}", 0);
    call0(srv, c, "world_close", "{\"world\":99}", 0);
    /* electromagnetics in the world needs a continuous-wave source (or a frequency) */
    call0(
        srv, c, "scene_open",
        "{\"id\":\"emonly\",\"json\":{\"schema_version\":2,\"domain\":{\"min\":0,\"max\":1,"
        "\"cell\":0.25},\"time\":{\"steps\":10},\"physics\":[{\"name\":\"em\",\"kind\":\"em\"}]}}",
        1);
    call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"emonly\"}"), 0, &resp);
    CHECK(strstr(error_text(resp), "continuous-wave") != NULL);
    cJSON_Delete(resp);
    call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"base\"}"), 1, &resp);
    cJSON_Delete(resp);
    /* the cap on open worlds */
    int refused = 0;
    for (int i = 0; i < 20; ++i) {
        call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"base\"}"), i < 15, &resp);
        refused += strstr(error_text(resp), "at most") != NULL;
        cJSON_Delete(resp);
    }
    CHECK(refused == 5);
}

/* ------------------------------------------------------------------ heat */

/* Heat physics on an entity through heat_setup (one undo step), run, reported, probed, edited
 * by its property path, and undone. */
static void close_worlds(McpServer *srv, Cap *c) {
    cJSON *resp = NULL;
    const cJSON *d = call(srv, c, "world_list", NULL, 1, &resp);
    const cJSON *it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(d, "worlds")) {
        char args[64];
        snprintf(args, sizeof args, "{\"world\":%d}", (int)num(it, "world"));
        call0(srv, c, "world_close", args, 1);
    }
    cJSON_Delete(resp);
}

static void test_heat_tools(McpServer *srv, Cap *c) {
    close_worlds(srv, c); /* the cap test before filled every slot */
    static const char k_board[] =
        "{\"schema_version\":2,\"name\":\"board\",\"domain\":{\"min\":0,\"max\":0.1,"
        "\"cell\":0.01},\"time\":{\"steps\":1},"
        "\"materials\":[{\"name\":\"cu\",\"library\":\"copper\"}],"
        "\"objects\":[{\"name\":\"plate\",\"type\":\"box\",\"material\":\"cu\","
        "\"min\":[0,0,0],\"max\":[0.04,0.02,0.004]}],"
        "\"environment\":{\"ambient\":{\"temperature\":250}},\"world\":{\"window\":5}}";
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "heat");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_board));
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    const cJSON *d = call(
        srv, c, "heat_setup",
        cJSON_Parse("{\"scene\":\"heat\",\"entity\":\"plate\",\"cell\":0.002,\"options\":{"
                    "\"scheme\":\"steady\",\"device\":\"cpu\",\"sources\":[{\"entity\":\"plate\","
                    "\"power\":1}],\"boundaries\":[{\"where\":\"all\",\"type\":\"convection\","
                    "\"h\":10}]}}"),
        1, &resp);
    const cJSON *res = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "results"), 0);
    const cJSON *mod = cJSON_GetObjectItemCaseSensitive(res, "module");
    CHECK(cJSON_IsString(mod) && strcmp(mod->valuestring, "heat") == 0);
    cJSON_Delete(resp);
    /* refused edits change nothing */
    call0(srv, c, "heat_setup", "{\"scene\":\"heat\",\"entity\":\"nothing\",\"cell\":0.01}", 0);
    call0(srv, c, "heat_setup",
          "{\"scene\":\"heat\",\"entity\":\"plate\",\"options\":{\"scheme\":\"sideways\"}}", 0);
    d = call(srv, c, "world_open", cJSON_Parse("{\"scene\":\"heat\"}"), 1, &resp);
    const int world = (int)num(d, "world");
    cJSON_Delete(resp);
    char args[256];
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_step", args, 1);
    d = call(srv, c, "heat_report", cJSON_Parse(args), 1, &resp);
    const cJSON *m0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(d, "modules"), 0);
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(m0, "temperature");
    /* lumped: 250 K + 1 W / (10 W/(m^2 K) * area) */
    const double area = 2.0 * (0.04 * 0.02 + 0.04 * 0.004 + 0.02 * 0.004);
    const double want = 250.0 + 1.0 / (10.0 * area);
    printf("  heat_report: mean %.3f K (lumped %.3f K), %g cells on the %s\n", num(t, "mean"), want,
           num(m0, "cells"),
           cJSON_GetObjectItemCaseSensitive(m0, "device")
               ? cJSON_GetObjectItemCaseSensitive(m0, "device")->valuestring
               : "?");
    CHECK(fabs(num(t, "mean") - want) < 0.01 * (want - 250.0));
    CHECK(num(m0, "cells") == 20.0 * 10.0 * 2.0);
    cJSON_Delete(resp);
    snprintf(args, sizeof args,
             "{\"world\":%d,\"points\":[[0.01,0.01,0.001],[0.03,0.01,0.003],[1,1,1]],"
             "\"limit\":2}",
             world);
    d = call(srv, c, "heat_probe", cJSON_Parse(args), 1, &resp);
    const cJSON *vals = cJSON_GetObjectItemCaseSensitive(d, "values");
    CHECK(cJSON_GetArraySize(vals) == 2);
    CHECK(fabs(cJSON_GetArrayItem(vals, 0)->valuedouble - want) < 0.02 * (want - 250.0));
    const cJSON *next = cJSON_GetObjectItemCaseSensitive(d, "next_cursor");
    CHECK(cJSON_IsString(next));
    char more[256];
    snprintf(more, sizeof more,
             "{\"world\":%d,\"points\":[[0.01,0.01,0.001],[0.03,0.01,0.003],[1,1,1]],"
             "\"cursor\":\"%s\"}",
             world, cJSON_IsString(next) ? next->valuestring : "");
    cJSON_Delete(resp);
    d = call(srv, c, "heat_probe", cJSON_Parse(more), 1, &resp);
    vals = cJSON_GetObjectItemCaseSensitive(d, "values");
    CHECK(cJSON_GetArraySize(vals) == 1 && cJSON_IsNull(cJSON_GetArrayItem(vals, 0)));
    cJSON_Delete(resp);
    snprintf(args, sizeof args, "{\"world\":%d}", world);
    call0(srv, c, "world_close", args, 1);
    /* every option stays editable by its path */
    call0(srv, c, "prop_set",
          "{\"scene\":\"heat\",\"path\":\"physics/heat/boundaries/0/h\",\"value\":25}", 1);
    call0(srv, c, "prop_set",
          "{\"scene\":\"heat\",\"path\":\"physics/heat/boundaries/0/h\",\"value\":-1}", 0);
    /* undo the edit, then the set-up: the scene has no heat physics again */
    call0(srv, c, "undo", "{\"scene\":\"heat\",\"steps\":2}", 1);
    cJSON *doc = NULL;
    {
        cJSON *r2 = NULL;
        const cJSON *g = call(srv, c, "scene_get", cJSON_Parse("{\"scene\":\"heat\"}"), 1, &r2);
        const cJSON *j = cJSON_GetObjectItemCaseSensitive(g, "json");
        doc = cJSON_IsString(j) ? cJSON_Parse(j->valuestring) : cJSON_Duplicate(j, 1);
        cJSON_Delete(r2);
    }
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(doc, "physics")) == 0);
    cJSON_Delete(doc);
}

/* ------------------------------------------------------------------ thermodynamics */

static void test_thermo_tools(McpServer *srv, Cap *c) {
    cJSON *resp = NULL;
    const cJSON *d =
        call(srv, c, "thermo_state",
             cJSON_Parse("{\"fluid\":\"water\",\"temperature\":300,\"pressure\":3e6}"), 1, &resp);
    CHECK(fabs(num(d, "specific_volume") - 0.100215168e-2) < 1e-11);
    const cJSON *ph = cJSON_GetObjectItemCaseSensitive(d, "phase");
    CHECK(cJSON_IsString(ph) && strcmp(ph->valuestring, "liquid") == 0);
    CHECK(num(d, "saturation_pressure") > 3536.0 && num(d, "saturation_pressure") < 3537.0);
    cJSON_Delete(resp);
    d = call(srv, c, "thermo_state",
             cJSON_Parse("{\"fluid\":\"carbon_dioxide\",\"eos\":\"peng_robinson\","
                         "\"temperature\":320,\"pressure\":8e6}"),
             1, &resp);
    CHECK(num(d, "compressibility") > 0.2 && num(d, "compressibility") < 0.9);
    cJSON_Delete(resp);
    d = call(srv, c, "thermo_state",
             cJSON_Parse("{\"fluid\":\"custom\",\"molar_mass\":0.004,\"gamma\":1.6667,"
                         "\"temperature\":300}"),
             1, &resp);
    CHECK(fabs(num(d, "density") - 101325.0 * 0.004 / (8.314462618 * 300.0)) < 1e-9);
    cJSON_Delete(resp);
    call0(srv, c, "thermo_state", "{\"fluid\":\"unobtainium\",\"temperature\":300}", 0);
    call0(srv, c, "thermo_state", "{\"fluid\":\"water\",\"temperature\":650,\"pressure\":25e6}", 0);
    d = call(srv, c, "psychrometrics",
             cJSON_Parse("{\"temperature\":298.15,\"relative_humidity\":0.5}"), 1, &resp);
    CHECK(fabs(num(d, "humidity_ratio") - 0.009883) < 2e-5);
    CHECK(fabs(num(d, "wet_bulb") - 291.05) < 0.1);
    cJSON_Delete(resp);
    call0(srv, c, "psychrometrics", "{\"temperature\":298.15,\"relative_humidity\":2}", 0);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: test_mcp_world OUT_DIR\n");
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
    cfg.limits.max_worlds = 16; /* the caps the test checks */
    cfg.limits.max_windows = 10000000;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    CHECK(srv != NULL);
    if (!srv) {
        return TEST_EXIT();
    }
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "base");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(k_base));
    cJSON *resp = NULL;
    call(srv, &c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    {
        int before = hem_test_failures;
        test_reachable(srv, &c);
        printf("[%s] test_reachable\n", hem_test_failures == before ? " OK " : "FAIL");
        before = hem_test_failures;
        test_described(srv, &c);
        printf("[%s] test_described\n", hem_test_failures == before ? " OK " : "FAIL");
        before = hem_test_failures;
        test_materials(srv, &c, argv[1]);
        printf("[%s] test_materials\n", hem_test_failures == before ? " OK " : "FAIL");
        before = hem_test_failures;
        test_worlds(srv, &c, argv[1]);
        printf("[%s] test_worlds\n", hem_test_failures == before ? " OK " : "FAIL");
        before = hem_test_failures;
        test_heat_tools(srv, &c);
        printf("[%s] test_heat_tools\n", hem_test_failures == before ? " OK " : "FAIL");
        before = hem_test_failures;
        test_thermo_tools(srv, &c);
        printf("[%s] test_thermo_tools\n", hem_test_failures == before ? " OK " : "FAIL");
    }
    mcp_server_destroy(srv);
    CHECK(c.bad == 0);
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    return TEST_EXIT();
}
