/*
 * Option parity: every option of the one option schema (src/schema) is reachable both from the
 * app and from MCP.
 *
 *   - Every set that is part of a scene is shown by the app's inspector (a World page, an item's
 *     editor, or nested in one) and listed by the MCP options_schema tool.
 *   - Settings kept as JSON (world, environment, frames, regions, physics modules and their
 *     units, couplings, outputs, material physics groups, object placement): for every option,
 *     one value is set through the app's inspector (app/inspect.c, the code the panels call)
 *     and through MCP prop_set on the same scene. Both must accept or refuse it alike and give
 *     the same scene; unit.mcp_world shows each one reaches the stored scene through MCP.
 *   - Bound sets (scene items the app edits as structs): every option the editors write
 *     (unit.options) is read back by MCP prop_get at its path and set again by prop_set.
 *
 * usage: test_option_parity OUT_DIR
 */
#include "hem_test.h"

#include "app/inspect.h"
#include "doc/doc.h"
#include "hem/hem.h"
#include "mcp/mcp.h"
#include "platform/thread.h"
#include "schema/options.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ MCP harness */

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

/* Call a tool; *ok says whether it succeeded. The response (caller deletes). */
static cJSON *call(McpServer *srv, Cap *c, const char *tool, const cJSON *args, int *ok) {
    const int id = ++g_id;
    cJSON *msg = cJSON_CreateObject();
    cJSON_AddStringToObject(msg, "jsonrpc", "2.0");
    cJSON_AddNumberToObject(msg, "id", id);
    cJSON_AddStringToObject(msg, "method", "tools/call");
    cJSON *p = cJSON_AddObjectToObject(msg, "params");
    cJSON_AddStringToObject(p, "name", tool);
    cJSON_AddItemToObject(p, "arguments", args ? cJSON_Duplicate(args, 1) : cJSON_CreateObject());
    char *text = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    mcp_server_handle(srv, text, &c->ch);
    free(text);
    const double end = hem_clock_seconds() + 300.0;
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    while (!found && hem_clock_seconds() < end) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id) {
                found = cJSON_DetachItemViaPointer(c->msgs, m);
                break;
            }
        }
        if (!found) {
            hem_cond_wait(&c->cond, &c->lock, 200);
        }
    }
    hem_mutex_unlock(&c->lock);
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(found, "result");
    *ok = found && res && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
    return found;
}

static const cJSON *data(const cJSON *resp) {
    return cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(resp, "result"),
                                            "structuredContent");
}

/* The stored scene as a document (caller deletes). */
static cJSON *mcp_doc(McpServer *srv, Cap *c) {
    int ok;
    cJSON *r = call(srv, c, "scene_get", NULL, &ok);
    cJSON *doc = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(data(r), "json"), 1);
    cJSON_Delete(r);
    return doc;
}

static int mcp_open(McpServer *srv, Cap *c, const char *json, const char *id) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddItemToObject(a, "json", cJSON_Parse(json));
    cJSON_AddStringToObject(a, "id", id);
    int ok;
    cJSON *r = call(srv, c, "scene_open", a, &ok);
    if (!ok) {
        char *t = cJSON_PrintUnformatted(r);
        fprintf(stderr, "scene_open failed: %.800s\n", t ? t : "");
        free(t);
    }
    cJSON_Delete(r);
    cJSON_Delete(a);
    return ok;
}

/* ------------------------------------------------------------------ the JSON-kept sets */

static const char *k_base =
    "{\"schema_version\":2,\"name\":\"parity\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.25},"
    "\"time\":{\"steps\":10},"
    "\"materials\":[{\"name\":\"m\",\"eps_r\":2,\"thermal\":{\"density\":1000,"
    "\"conductivity\":1},\"fluid\":{\"molar_mass\":0.029,\"gamma\":1.4},\"mechanical\":{"
    "\"youngs_modulus\":1e9},\"acoustic\":{\"sound_speed\":340},\"phase_change\":{"
    "\"melting_point\":300}}],"
    "\"objects\":[{\"name\":\"ob\",\"type\":\"box\",\"material\":\"m\",\"min\":[0.1,0.1,0.1],"
    "\"max\":[0.2,0.2,0.2]}],"
    "\"world\":{\"window\":0.1,\"end_time\":1,\"dismissed\":[{\"id\":\"suggest:heat@ob\"}]},"
    "\"frames\":[{\"name\":\"f1\"}],"
    "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[0,0,-9.8]},\"ambient\":{"
    "\"pressure\":100000},\"radiation\":{\"irradiance\":1},\"magnetic_field\":{\"model\":"
    "\"uniform\",\"vector\":[0,0,1e-5]}},"
    "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":1,\"cell\":0.25},{\"name\":\"fine\","
    "\"min\":0.25,\"max\":0.75,\"cell\":0.125}],"
    "\"physics\":[{\"name\":\"a\",\"kind\":\"source\",\"region\":\"fine\"},{\"name\":\"b\","
    "\"kind\":\"relaxation\",\"region\":\"r\"},{\"name\":\"e\",\"kind\":\"em\",\"dependence\":[{"
    "\"material\":\"m\"}]},"
    "{\"name\":\"h\",\"kind\":\"heat\",\"region\":\"r\",\"background\":\"m\","
    "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"convection\"}],\"sources\":[{\"power\":1}],"
    "\"contacts\":[{\"a\":\"ob\",\"b\":\"m\",\"resistance\":1e-4}],"
    "\"anisotropy\":[{\"material\":\"m\",\"factors\":[1,2,3]}]},"
    "{\"name\":\"p\",\"kind\":\"particles\"},"
    "{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"r\","
    "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"impedance\"}],"
    "\"sources\":[{\"kind\":\"monopole\"}],\"probes\":[{\"name\":\"mic\"}],"
    "\"monitors\":[{\"name\":\"map\",\"frequencies\":[100]}]},"
    "{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"r\","
    "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"velocity\"}],"
    "\"forces\":[{\"name\":\"drag\"}],\"probes\":[{\"name\":\"pr\"}],"
    "\"planes\":[{\"name\":\"pl\"}],\"scalars\":[{\"name\":\"smoke\"}],"
    "\"sources\":[{\"quantity\":\"smoke\"}],\"initial\":[{\"temperature\":300}]},"
    "{\"name\":\"st\",\"kind\":\"struct\",\"region\":\"r\","
    "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"fixed\"}],"
    "\"sources\":[{\"kind\":\"force\"}],\"loads\":[{\"kind\":\"force\"}],"
    "\"probes\":[{\"name\":\"rx\"}]},"
    "{\"name\":\"rb\",\"kind\":\"rigid\",\"region\":\"r\","
    "\"bodies\":[{\"entity\":\"ob\"}],\"joints\":[{\"kind\":\"ball\",\"body\":\"ob\"}]},"
    "{\"name\":\"lg\",\"kind\":\"lagrangian\",\"region\":\"r\","
    "\"species\":[{\"name\":\"sp\"}],\"sources\":[{\"species\":\"sp\",\"min\":0,"
    "\"max\":0}],\"boundaries\":[{\"where\":\"all\",\"type\":\"reflect\"}]}],"
    "\"couplings\":[{\"from\":\"a.q\",\"to\":\"b.source\"}],"
    "\"outputs\":[{\"field\":\"b.u\",\"kind\":\"volume\",\"file\":\"u.vti\"}],"
    "\"ids\":{\"seed\":\"00000000000c0ffe\",\"next\":20},"
    "\"variables\":[{\"id\":\"0000000000000a01\",\"name\":\"w\",\"expression\":\"3 mm\"}],"
    "\"datums\":[{\"id\":\"0000000000000a02\",\"name\":\"D1\",\"kind\":\"plane\"}],"
    "\"sketches\":[{\"id\":\"0000000000000a03\",\"name\":\"S1\",\"plane\":\"XY\","
    "\"entities\":[{\"id\":\"0000000000000a04\",\"name\":\"P1\",\"kind\":\"point\","
    "\"at\":[0,0]},{\"id\":\"0000000000000a05\",\"name\":\"P2\",\"kind\":\"point\","
    "\"at\":[0.01,0]}],\"constraints\":[{\"id\":\"0000000000000a06\",\"name\":\"K1\","
    "\"kind\":\"fix\",\"of\":[\"0000000000000a05\"]}]}],"
    "\"feature_types\":[{\"name\":\"t1\",\"options\":[{\"key\":\"v\",\"type\":\"number\","
    "\"default\":1}],\"body\":{\"nodes\":[],\"outputs\":[]}}],"
    "\"features\":[{\"type\":\"t1\",\"params\":{}}]}";

/* Where each JSON-kept set's object sits in k_base. A set missing here fails the test: add it
 * (and an entry of it to k_base) with the set. */
static const struct {
    const char *set, *path;
} k_where[] = {
    {"world", "world"},
    {"world.dismissed", "world/dismissed/0"},
    {"environment", "environment"},
    {"environment.gravity", "environment/gravity"},
    {"environment.ambient", "environment/ambient"},
    {"environment.radiation", "environment/radiation"},
    {"environment.magnetic_field", "environment/magnetic_field"},
    {"frame", "frames/f1"},
    {"region", "regions/fine"},
    {"physics", "physics/a"},
    {"module.source", "physics/a"},
    {"module.relaxation", "physics/b"},
    {"module.em", "physics/e"},
    {"em.dependence", "physics/e/dependence/0"},
    {"module.heat", "physics/h"},
    {"heat.boundary", "physics/h/boundaries/0"},
    {"heat.source", "physics/h/sources/0"},
    {"heat.contact", "physics/h/contacts/0"},
    {"heat.anisotropy", "physics/h/anisotropy/0"},
    {"module.particles", "physics/p"},
    {"module.acoustics", "physics/ac"},
    {"acoustics.boundary", "physics/ac/boundaries/0"},
    {"acoustics.source", "physics/ac/sources/0"},
    {"acoustics.probe", "physics/ac/probes/0"},
    {"acoustics.monitor", "physics/ac/monitors/0"},
    {"module.fluid", "physics/fl"},
    {"fluid.boundary", "physics/fl/boundaries/0"},
    {"fluid.force", "physics/fl/forces/0"},
    {"fluid.probe", "physics/fl/probes/0"},
    {"fluid.plane", "physics/fl/planes/0"},
    {"fluid.scalar", "physics/fl/scalars/0"},
    {"fluid.source", "physics/fl/sources/0"},
    {"fluid.initial", "physics/fl/initial/0"},
    {"module.struct", "physics/st"},
    {"struct.boundary", "physics/st/boundaries/0"},
    {"struct.source", "physics/st/sources/0"},
    {"struct.load", "physics/st/loads/0"},
    {"struct.probe", "physics/st/probes/0"},
    {"module.rigid", "physics/rb"},
    {"rigid.body", "physics/rb/bodies/0"},
    {"rigid.joint", "physics/rb/joints/0"},
    {"module.lagrangian", "physics/lg"},
    {"lagrangian.species", "physics/lg/species/0"},
    {"lagrangian.source", "physics/lg/sources/0"},
    {"lagrangian.boundary", "physics/lg/boundaries/0"},
    {"units", "physics/a/units"},
    {"coupling", "couplings/0"},
    {"output", "outputs/0"},
    {"object", "objects/ob"},
    {"material.thermal", "materials/m/thermal"},
    {"material.fluid", "materials/m/fluid"},
    {"material.mechanical", "materials/m/mechanical"},
    {"material.acoustic", "materials/m/acoustic"},
    {"material.phase_change", "materials/m/phase_change"},
    {"variable", "variables/w"},
    {"datum", "datums/D1"},
    {"sketch", "sketches/S1"},
    {"sketch.entity", "sketches/S1/entities/P1"},
    {"sketch.constraint", "sketches/S1/constraints/K1"},
    {"sketch.solve", "sketches/S1/solve"},
    {"feature_type", "feature_types/0"},
    {"feature", "features/0"},
};

static const char *where_of(const char *set) {
    for (size_t i = 0; i < sizeof k_where / sizeof k_where[0]; ++i) {
        if (strcmp(k_where[i].set, set) == 0) {
            return k_where[i].path;
        }
    }
    return NULL;
}

/* A valid-looking value of an option, away from its default (NULL: nested or free-form). */
static cJSON *sample(const HemOption *o) {
    const double lo = o->min > -1e299 ? o->min : -1.0;
    const double hi = o->max < 1e299 ? o->max : lo + 3.0;
    double mid = 0.5 * (lo + hi);
    if (mid == 0.0) {
        mid = 0.25 * hi;
    }
    switch (o->type) {
    case HEM_OPT_NUMBER:
    case HEM_OPT_PROPERTY:
        return cJSON_CreateNumber(mid);
    case HEM_OPT_INTEGER:
    case HEM_OPT_UINT:
        return cJSON_CreateNumber(floor(mid) > 0 ? floor(mid) : 1);
    case HEM_OPT_BOOL:
        return cJSON_CreateTrue();
    case HEM_OPT_ENUM: {
        char buf[64];
        const int n = hem_option_choice_count(o);
        return cJSON_CreateString(n > 0 ? hem_option_choice(o, n - 1, buf, sizeof buf) : "");
    }
    case HEM_OPT_VEC3: {
        const double v[3] = {0.3, 0.4, 0.5};
        return cJSON_CreateDoubleArray(v, 3);
    }
    case HEM_OPT_NAME:
        if (strcmp(o->key, "kind") == 0) {
            return NULL; /* changing a module's kind changes its set: covered by its own set */
        }
        return cJSON_CreateString(o->choices ? o->choices : "x2");
    case HEM_OPT_FIELD:
        return cJSON_CreateString(strcmp(o->key, "to") == 0 ? "b.u0" : "a.q");
    case HEM_OPT_PATH:
        return cJSON_CreateString("out/x.csv");
    case HEM_OPT_STRING:
        return cJSON_CreateString("text");
    case HEM_OPT_MAP: {
        cJSON *m = cJSON_CreateObject();
        cJSON_AddNumberToObject(m, "N2", 0.5);
        return m;
    }
    case HEM_OPT_REF:
        if (o->ref && strcmp(o->ref, "region") == 0) {
            return cJSON_CreateString("fine");
        }
        return cJSON_CreateString(o->ref && strcmp(o->ref, "object") == 0 ? "ob" : "f1");
    case HEM_OPT_ARRAY:
        if (!o->ref) {
            const double v[2] = {mid, mid};
            return cJSON_CreateDoubleArray(v, 2);
        }
        return NULL;
    default:
        return NULL; /* nested objects (their own set), free-form, bound-only types */
    }
}

static void test_json_sets(McpServer *srv, Cap *c) {
    int checked = 0, accepted = 0, inapplicable = 0;
    for (int si = 0; si < hem_option_set_count(); ++si) {
        const HemOptionSet *set = hem_option_set_at(si);
        if (set->bound || hem_option_set_is_operator(set) || hem_option_set_is_project(set)) {
            continue; /* project settings are not in the scene: unit.project checks them */
        }
        const char *base = where_of(set->id);
        if (!base) {
            fprintf(stderr, "  set %s has no place in the parity scene\n", set->id);
        }
        CHECK(base != NULL);
        for (int k = 0; base && k < set->count; ++k) {
            const HemOption *o = &set->options[k];
            cJSON *v = sample(o);
            if (!v) {
                continue;
            }
            char path[256];
            snprintf(path, sizeof path, "%s/%s", base, o->key);
            /* the app: the inspector's edit, on the scene loaded from k_base */
            HemScene s;
            char err[256] = "";
            int ui_ok = 0;
            cJSON *ui_doc = NULL;
            if (hem_scene_parse_json(k_base, &s, err, sizeof err) == 0) {
                ui_ok = hem_inspect_set(&s, path, v, err, sizeof err) == 0;
                ui_doc = hem_inspect_doc(&s);
                hem_scene_free(&s);
            } else {
                fprintf(stderr, "  the parity scene does not load: %s\n", err);
                CHECK(0);
            }
            /* MCP: prop_set on the same scene */
            CHECK(mcp_open(srv, c, k_base, "p"));
            cJSON *a = cJSON_CreateObject();
            cJSON_AddStringToObject(a, "path", path);
            cJSON_AddItemToObject(a, "value", cJSON_Duplicate(v, 1));
            int mcp_ok = 0;
            cJSON *r = call(srv, c, "prop_set", a, &mcp_ok);
            cJSON_Delete(r);
            cJSON_Delete(a);
            cJSON *mcp = mcp_doc(srv, c);
            int closed;
            cJSON *ca = cJSON_Parse("{\"scene\":\"p\"}");
            cJSON_Delete(call(srv, c, "scene_close", ca, &closed));
            cJSON_Delete(ca);
            if (ui_ok != mcp_ok) {
                fprintf(stderr, "  %s: the app %s it, MCP %s it (%s)\n", path,
                        ui_ok ? "accepts" : "refuses", mcp_ok ? "accepts" : "refuses", err);
            }
            CHECK(ui_ok == mcp_ok);
            /* an option whose `when` rule does not hold for the entry is refused by both */
            cJSON *base_doc = NULL;
            if (hem_scene_parse_json(k_base, &s, err, sizeof err) == 0) {
                base_doc = hem_inspect_doc(&s);
                hem_scene_free(&s);
            }
            const int applies = hem_option_applies(set, o, hem_doc_get(base_doc, base), NULL, 0);
            if (!applies) {
                ++inapplicable;
                if (ui_ok || mcp_ok) {
                    fprintf(stderr, "  %s: does not apply here but was accepted\n", path);
                }
                CHECK(!ui_ok && !mcp_ok);
            }
            if (ui_ok && mcp_ok) {
                ++accepted;
                const int same = cJSON_Compare(ui_doc, mcp, 1);
                if (!same) {
                    fprintf(stderr, "  %s: the app and MCP give different scenes\n", path);
                }
                CHECK(same);
                /* and the value is in the scene, exactly (a renamed entry under its new name) */
                char at[300];
                snprintf(at, sizeof at, "%s", path);
                if (strcmp(o->key, "name") == 0 && cJSON_IsString(v)) {
                    char parent[256];
                    snprintf(parent, sizeof parent, "%s", base);
                    char *slash = strrchr(parent, '/');
                    if (slash) {
                        *slash = 0;
                    }
                    snprintf(at, sizeof at, "%s/%s/name", parent, v->valuestring);
                }
                const cJSON *got = hem_doc_get(ui_doc, at);
                const int exact = got && cJSON_Compare(got, v, 1);
                if (!exact) {
                    char *t = got ? cJSON_PrintUnformatted(got) : NULL;
                    fprintf(stderr, "  %s: accepted, but the scene holds %s\n", at,
                            t ? t : "nothing");
                    free(t);
                }
                CHECK(exact);
            }
            ++checked;
            cJSON_Delete(base_doc);
            cJSON_Delete(mcp);
            cJSON_Delete(ui_doc);
            cJSON_Delete(v);
        }
    }
    printf("  %d options set through the app and MCP alike: %d accepted and read back, %d not "
           "applicable here and refused by both\n",
           checked, accepted, inapplicable);
    CHECK(inapplicable > 0); /* the rule is exercised */
    CHECK(checked > 60);
    /* the rest are renames of entries others refer to, refused by both */
}

/* Loading stays permissive: a whole entry with a key that does not apply is stored without it,
 * and the reply names the key with the reason property.set would refuse it with. */
static void test_warnings(McpServer *srv, Cap *c) {
    CHECK(mcp_open(srv, c, k_base, "w"));
    cJSON *a = cJSON_Parse("{\"list\":\"outputs\",\"index\":0,\"patch\":{\"axis\":\"z\"}}");
    int ok = 0;
    cJSON *r = call(srv, c, "item_update", a, &ok);
    CHECK(ok);
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(data(r), "warnings");
    const cJSON *first = cJSON_GetArrayItem(w, 0);
    CHECK(cJSON_GetArraySize(w) == 1 && cJSON_IsString(first) &&
          strstr(first->valuestring, "outputs/0/axis") &&
          strstr(first->valuestring, "applies only when kind is slice"));
    cJSON_Delete(r);
    cJSON_Delete(a);
    cJSON *doc = mcp_doc(srv, c);
    CHECK(hem_doc_get(doc, "outputs/0/axis") == NULL); /* ignored, as the warning says */
    cJSON_Delete(doc);
    /* the same words as the refusal of a single property */
    a = cJSON_Parse("{\"path\":\"outputs/0/axis\",\"value\":\"z\"}");
    r = call(srv, c, "prop_set", a, &ok);
    CHECK(!ok);
    char *t = cJSON_PrintUnformatted(r);
    CHECK(t && strstr(t, "applies only when kind is slice, not volume"));
    free(t);
    cJSON_Delete(r);
    cJSON_Delete(a);
    /* nothing to say about a scene without such keys */
    cJSON *base = cJSON_Parse(k_base);
    cJSON *none = hem_doc_warnings(base);
    CHECK(cJSON_GetArraySize(none) == 0);
    cJSON_Delete(none);
    cJSON_Delete(base);
    a = cJSON_Parse("{\"scene\":\"w\"}");
    cJSON_Delete(call(srv, c, "scene_close", a, &ok));
    cJSON_Delete(a);
}

/* How many of the material's groups hold a density, and whether they all equal `want`. */
static int densities(const cJSON *doc, double want, int *all_equal) {
    static const char *const groups[] = {"thermal", "fluid", "mechanical", "acoustic",
                                         "phase_change"};
    int n = 0;
    *all_equal = 1;
    for (size_t i = 0; i < sizeof groups / sizeof groups[0]; ++i) {
        char p[96];
        snprintf(p, sizeof p, "materials/m/%s/density", groups[i]);
        const cJSON *d = hem_doc_get(doc, p);
        if (d) {
            ++n;
            *all_equal &= cJSON_IsNumber(d) && d->valuedouble == want;
        }
    }
    return n;
}

/* A shared option (a material's density): set in one group, it is set in every group that has
 * it; removed from one, it is gone from all; each is one step, in the app and through MCP. */
static void test_shared(McpServer *srv, Cap *c) {
    char err[256] = "";
    int eq = 0;
    /* the app */
    HemScene s;
    CHECK(hem_scene_parse_json(k_base, &s, err, sizeof err) == 0);
    cJSON *seven = cJSON_CreateNumber(7.0);
    CHECK(hem_inspect_set(&s, "materials/m/fluid/density", seven, err, sizeof err) == 0);
    cJSON *ui_set = hem_inspect_doc(&s);
    CHECK(densities(ui_set, 7.0, &eq) == 4 && eq); /* thermal, fluid, mechanical, acoustic */
    CHECK(hem_inspect_set(&s, "materials/m/mechanical/density", NULL, err, sizeof err) == 0);
    cJSON *ui_cleared = hem_inspect_doc(&s);
    CHECK(densities(ui_cleared, 0.0, &eq) == 0);
    hem_scene_free(&s);
    /* MCP: the same steps, the same scenes, one undo step each */
    CHECK(mcp_open(srv, c, k_base, "sh"));
    int ok = 0;
    cJSON *a = cJSON_Parse("{\"path\":\"materials/m/fluid/density\",\"value\":7}");
    cJSON_Delete(call(srv, c, "prop_set", a, &ok));
    cJSON_Delete(a);
    CHECK(ok);
    cJSON *mcp_set = mcp_doc(srv, c);
    CHECK(cJSON_Compare(mcp_set, ui_set, 1));
    a = cJSON_Parse("{\"path\":\"materials/m/mechanical/density\",\"value\":null}");
    cJSON_Delete(call(srv, c, "prop_set", a, &ok));
    cJSON_Delete(a);
    CHECK(ok);
    cJSON *mcp_cleared = mcp_doc(srv, c);
    CHECK(cJSON_Compare(mcp_cleared, ui_cleared, 1));
    cJSON_Delete(call(srv, c, "undo", NULL, &ok));
    CHECK(ok);
    cJSON *undone = mcp_doc(srv, c);
    CHECK(cJSON_Compare(undone, mcp_set, 1)); /* the removal from every group was one step */
    a = cJSON_Parse("{\"scene\":\"sh\"}");
    cJSON_Delete(call(srv, c, "scene_close", a, &ok));
    cJSON_Delete(a);
    cJSON_Delete(undone);
    cJSON_Delete(mcp_cleared);
    cJSON_Delete(mcp_set);
    cJSON_Delete(ui_cleared);
    cJSON_Delete(ui_set);
    cJSON_Delete(seven);
}

/* ------------------------------------------------------------------ the bound sets */

static void set_value(const HemOption *o, void *owner) {
    void *p = hem_option_ptr(o, owner);
    const double mid = o->min > 0.0 ? o->min * 3.0 : (o->max > 1.0 ? 1.0 : 0.5 * o->max);
    switch (o->type) {
    case HEM_OPT_NUMBER:
        *(double *)p = mid != 0.0 ? mid : 0.25;
        break;
    case HEM_OPT_INTEGER:
        *(int *)p = (int)(o->min > 1.0 ? o->min + 1.0 : 2.0);
        break;
    case HEM_OPT_UINT:
        *(unsigned *)p = 7u;
        break;
    case HEM_OPT_BOOL:
        *(int *)p = 1;
        break;
    case HEM_OPT_ENUM:
        *(int *)p = o->values[o->n_items - 1];
        break;
    case HEM_OPT_VEC3:
        for (int a = 0; a < 3; ++a) {
            ((double *)p)[a] = 0.01 * (a + 1);
        }
        break;
    case HEM_OPT_STRING:
        snprintf((char *)p, (size_t)o->max_count, "item%d", (int)(o->offset % 97));
        break;
    case HEM_OPT_FREQS:
        *(int *)((char *)owner + o->count_offset) = 2;
        ((double *)p)[0] = 1e9;
        ((double *)p)[1] = 2e9;
        break;
    case HEM_OPT_RECT:
        ((float *)p)[0] = -0.01f;
        ((float *)p)[1] = 0.01f;
        ((float *)p)[2] = -0.02f;
        ((float *)p)[3] = 0.02f;
        break;
    default:
        break;
    }
}

static void set_all(const HemOptionSet *set, void *owner) {
    for (int i = 0; set && i < set->count; ++i) {
        const HemOption *o = &set->options[i];
        if (o->type == HEM_OPT_OBJECT) {
            set_all(hem_option_subset(o), hem_option_ptr(o, owner));
        } else {
            set_value(o, owner);
        }
    }
}

/* Every key of `set` written at `path` of `doc` is read back by MCP and set again. */
static int mcp_round_trip(McpServer *srv, Cap *c, const HemOptionSet *set, const cJSON *doc,
                          const char *path, int *count) {
    int ok_all = 1;
    for (int i = 0; set && i < set->count; ++i) {
        const HemOption *o = &set->options[i];
        char p[256];
        snprintf(p, sizeof p, "%s/%s", path, o->key);
        const cJSON *v = hem_doc_get(doc, p);
        if (!v) {
            continue; /* not written for this owner (hidden, or a switch that is off) */
        }
        if (o->type == HEM_OPT_OBJECT) {
            ok_all &= mcp_round_trip(srv, c, hem_option_subset(o), doc, p, count);
            continue;
        }
        cJSON *a = cJSON_CreateObject();
        cJSON_AddStringToObject(a, "path", p);
        int ok = 0;
        cJSON *r = call(srv, c, "prop_get", a, &ok);
        const int same =
            ok && cJSON_Compare(cJSON_GetObjectItemCaseSensitive(data(r), "value"), v, 1);
        cJSON_Delete(r);
        cJSON_AddItemToObject(a, "value", cJSON_Duplicate(v, 1));
        int set_ok = 0;
        r = call(srv, c, "prop_set", a, &set_ok);
        cJSON_Delete(r);
        cJSON_Delete(a);
        if (!same || !set_ok) {
            fprintf(stderr, "  %s (%s.%s): MCP %s\n", p, set->id, o->key,
                    !same ? "reads something else" : "cannot set it");
            ok_all = 0;
        }
        ++*count;
    }
    return ok_all;
}

static void test_bound_sets(McpServer *srv, Cap *c) {
    HemScene s;
    hem_scene_init(&s);
    snprintf(s.name, sizeof s.name, "bound");
    for (int a = 0; a < 3; ++a) {
        s.domain_min[a] = -0.05;
        s.domain_max[a] = 0.05;
        s.cell[a] = 1e-3;
    }
    s.courant = 0.9;
    s.steps = 100;
    HemMaterial m;
    memset(&m, 0, sizeof m);
    snprintf(m.name, sizeof m.name, "glass");
    m.eps_r = 4.0;
    m.mu_r = 1.0;
    m.npoles = 1;
    const int mi = hem_scene_add_material(&s, &m);
    HemSource src;
    memset(&src, 0, sizeof src);
    snprintf(src.name, sizeof src.name, "src");
    hem_scene_add_source(&s, &src);
    HemProbe pr;
    memset(&pr, 0, sizeof pr);
    snprintf(pr.name, sizeof pr.name, "probe");
    hem_scene_add_probe(&s, &pr);
    HemPort port;
    memset(&port, 0, sizeof port);
    snprintf(port.name, sizeof port.name, "p1");
    hem_scene_add_port(&s, &port);
    HemMonitor mon;
    memset(&mon, 0, sizeof mon);
    snprintf(mon.name, sizeof mon.name, "mon");
    hem_scene_add_monitor(&s, &mon);
    mon.type = HEM_MONITOR_PHOTON_DETECTOR;
    snprintf(mon.name, sizeof mon.name, "det");
    hem_scene_add_monitor(&s, &mon);
    s.plane_wave.enabled = 1;
    s.far_field.enabled = 1;
    /* charged particles with collisions with a gas: an electron set that ionises */
    HemSpecies sp;
    hem_species_preset("electron", 1, 0.0, &sp);
    snprintf(sp.name, sizeof sp.name, "e");
    hem_scene_add_species(&s, &sp);
    hem_species_preset("ion", 1, 39.948, &sp);
    snprintf(sp.name, sizeof sp.name, "ion1");
    hem_scene_add_species(&s, &sp);
    HemCollisionSet cset;
    hem_collision_set_defaults(&cset, HEM_COLL_ELECTRON);
    hem_scene_add_collision_set(&s, &cset);
    HemCollisions *col = hem_scene_collisions(&s);
    /* secondary emission: one rule */
    HemEmissionRule erule;
    hem_emission_rule_defaults(&erule);
    hem_scene_add_emission_rule(&s, &erule);
    HemEmission *emi = hem_scene_emission(&s);
    struct {
        const char *id;
        void *owner;
        const char *path; /* in the scene file, by index: names change below */
    } map[] = {
        {"source", &s.sources[0], "sources/0"},
        {"probe", &s.probes[0], "probes/0"},
        {"plane_wave", &s.plane_wave, "plane_wave"},
        {"port", &s.ports[0], "ports/0"},
        {"sparams", &s.sparams, "sparams"},
        {"monitor", &s.monitors[0], "monitors/0"},
        {"photon_detector", &s.monitors[1], "monitors/1"},
        {"far_field", &s.far_field, "far_field"},
        {"boundaries", &s, "boundaries"},
        {"pml", &s.pml, "pml"},
        {"solver", &s, "solver"},
        {"material", &s.materials[mi], "materials/0"},
        {"pole", &s.materials[mi].poles[0], "materials/0/poles/0"},
        {"collisions", col, "particles/collisions"},
        {"collision_set", &col->sets[0], "particles/collisions/sets/0"},
        {"emission", emi, "particles/secondary_emission"},
        {"emission_rule", &emi->rules[0], "particles/secondary_emission/rules/0"},
    };
    const int nmap = (int)(sizeof map / sizeof map[0]);
    for (int k = 0; k < nmap; ++k) {
        set_all(hem_option_set_find(map[k].id), map[k].owner);
    }
    /* the set must name species that exist, and the built-in data needs no file */
    snprintf(col->sets[0].species, sizeof col->sets[0].species, "e");
    snprintf(col->sets[0].ion_species, sizeof col->sets[0].ion_species, "ion1");
    col->sets[0].kind = HEM_COLL_ELECTRON;
    col->sets[0].data = HEM_XS_ARGON;
    /* the rule must name species and a surface that exist */
    snprintf(emi->rules[0].species, sizeof emi->rules[0].species, "ion1");
    snprintf(emi->rules[0].electrons, sizeof emi->rules[0].electrons, "e");
    emi->rules[0].surface[0] = '\0';
    emi->rules[0].model = HEM_YIELD_CONSTANT;
    s.monitors[0].type = HEM_MONITOR_DFT_PLANE;
    s.monitors[1].type = HEM_MONITOR_PHOTON_DETECTOR;
    s.materials[mi].pec = 0;
    s.plane_wave.polarization = (s.plane_wave.axis + 1) % 3;
    s.boundary[0] = HEM_BC_CPML;
    char *text = hem_scene_to_json(&s);
    cJSON *doc = text ? cJSON_Parse(text) : NULL;
    CHECK(doc != NULL);
    /* every bound set the registry has is covered here */
    for (int i = 0; i < hem_option_set_count(); ++i) {
        const HemOptionSet *set = hem_option_set_at(i);
        int found = !set->bound || strcmp(set->id, "waveform") == 0; /* inside sources */
        for (int k = 0; k < nmap; ++k) {
            found |= strcmp(map[k].id, set->id) == 0;
        }
        if (!found) {
            fprintf(stderr, "  bound set %s is not in the parity scene\n", set->id);
        }
        CHECK(found);
    }
    if (doc && text && mcp_open(srv, c, text, "b")) {
        cJSON *stored = mcp_doc(srv, c);
        int count = 0;
        for (int k = 0; k < nmap; ++k) {
            CHECK(mcp_round_trip(srv, c, hem_option_set_find(map[k].id), stored, map[k].path,
                                 &count));
        }
        printf("  %d struct-bound options read and set through MCP\n", count);
        CHECK(count > 40);
        cJSON_Delete(stored);
    }
    cJSON_Delete(doc);
    free(text);
    hem_scene_free(&s);
}

/* ------------------------------------------------------------------ both surfaces list them */

static void test_listed(McpServer *srv, Cap *c) {
    int ok;
    cJSON *r = call(srv, c, "options_schema", NULL, &ok);
    CHECK(ok);
    const cJSON *sets = cJSON_GetObjectItemCaseSensitive(data(r), "sets");
    for (int i = 0; i < hem_option_set_count(); ++i) {
        const HemOptionSet *set = hem_option_set_at(i);
        int listed = 0;
        const cJSON *it;
        cJSON_ArrayForEach(it, sets) {
            const cJSON *id = cJSON_GetObjectItemCaseSensitive(it, "id");
            listed |= cJSON_IsString(id) && strcmp(id->valuestring, set->id) == 0;
        }
        /* operator parameters and project settings are not in the scene the inspector shows
         * (the app writes and reads the project settings: unit.project) */
        const int shown = hem_option_set_is_operator(set) || hem_option_set_is_project(set) ||
                          hem_inspect_reaches(set);
        if (!listed || !shown) {
            fprintf(stderr, "  set %s:%s%s\n", set->id, listed ? "" : " not listed by MCP",
                    shown ? "" : " not shown by the app");
        }
        CHECK(listed && shown);
    }
    cJSON_Delete(r);
    /* the app's World pages and editors name sets that exist */
    for (int p = 0; p < HEM_PAGE_COUNT; ++p) {
        CHECK(hem_option_set_find(hem_world_page(p)->set) != NULL);
    }
    for (int i = 0; i < hem_inspect_bound_set_count(); ++i) {
        const HemOptionSet *set = hem_option_set_find(hem_inspect_bound_set(i));
        CHECK(set && set->bound);
    }
    for (int i = 0; i < hem_inspect_json_set_count(); ++i) {
        const HemOptionSet *set = hem_option_set_find(hem_inspect_json_set(i));
        CHECK(set && !set->bound);
    }
}

/* ------------------------------------------------------------------ lists through the app */

static void test_lists(void) {
    HemScene s;
    char err[256] = "";
    CHECK(hem_scene_parse_json(k_base, &s, err, sizeof err) == 0);
    /* the parity scene's sketch as the operators keep it: solved */
    CHECK(hem_inspect_op(&s, "sketch.solve", NULL, NULL, err, sizeof err) == 0);
    for (int p = 0; p < HEM_PAGE_COUNT; ++p) {
        if (!hem_world_page(p)->is_list) {
            continue;
        }
        cJSON *before = hem_inspect_doc(&s);
        const int n =
            cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(before, hem_world_page(p)->key));
        const int at = hem_inspect_add(&s, p, NULL, err, sizeof err);
        if (at < 0) {
            fprintf(stderr, "  add %s: %s\n", hem_world_page(p)->noun, err);
        }
        CHECK(at == n);
        cJSON *after = hem_inspect_doc(&s);
        CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(after, hem_world_page(p)->key)) ==
              n + 1);
        CHECK(hem_inspect_remove(&s, p, at, err, sizeof err) == 0);
        cJSON *again = hem_inspect_doc(&s);
        CHECK(cJSON_Compare(again, before, 1));
        cJSON_Delete(before);
        cJSON_Delete(after);
        cJSON_Delete(again);
    }
    /* a refused edit changes nothing: a region the physics needs cannot go */
    cJSON *before = hem_inspect_doc(&s);
    CHECK(hem_inspect_remove(&s, HEM_PAGE_REGIONS, 1, err, sizeof err) != 0);
    cJSON *after = hem_inspect_doc(&s);
    CHECK(cJSON_Compare(before, after, 1));
    cJSON_Delete(before);
    cJSON_Delete(after);
    hem_scene_free(&s);
}

int main(int argc, char **argv) {
    Cap c;
    memset(&c, 0, sizeof c);
    c.ch.send = cap_send;
    hem_mutex_init(&c.lock);
    hem_cond_init(&c.cond);
    c.msgs = cJSON_CreateArray();
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = argc > 1 ? argv[1] : ".";
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    CHECK(srv != NULL);
    if (srv) {
        int before = hem_test_failures;
        test_listed(srv, &c);
        printf("[%s] test_listed\n", hem_test_failures == before ? " OK " : "FAIL");
        before = hem_test_failures;
        test_json_sets(srv, &c);
        printf("[%s] test_json_sets\n", hem_test_failures == before ? " OK " : "FAIL");
        before = hem_test_failures;
        test_shared(srv, &c);
        printf("[%s] test_shared\n", hem_test_failures == before ? " OK " : "FAIL");
        before = hem_test_failures;
        test_warnings(srv, &c);
        printf("[%s] test_warnings\n", hem_test_failures == before ? " OK " : "FAIL");
        before = hem_test_failures;
        test_bound_sets(srv, &c);
        printf("[%s] test_bound_sets\n", hem_test_failures == before ? " OK " : "FAIL");
        mcp_server_destroy(srv);
    }
    RUN_TEST(test_lists);
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    return TEST_EXIT();
}
