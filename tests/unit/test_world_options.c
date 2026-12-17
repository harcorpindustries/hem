/*
 * The option schema (src/schema): every set is well formed (unique keys, enums with
 * choices, nested sets and references that resolve, defaults inside their ranges), the JSON
 * export carries types, units, ranges, flags and references, and values of every type are
 * checked: numbers, integers, enums, names, references, fields, paths, vec3, properties,
 * nested objects, maps, arrays, unsigned numbers, frequency lists and rectangles. The one
 * registry holds the scene item sets and the world's, each id once.
 */
#include "hem_test.h"

#include "schema/options.h"

#include <cJSON.h>
#include <math.h>
#include <string.h>

static void test_sets_well_formed(void) {
    CHECK(hem_option_set_count() >= 20);
    int animatable = 0, refs = 0;
    for (int i = 0; i < hem_option_set_count(); ++i) {
        const HemOptionSet *s = hem_option_set_at(i);
        CHECK(s->id && s->title && s->location && s->description);
        CHECK(hem_option_set_find(s->id) == s);
        for (int k = 0; k < s->count; ++k) {
            const HemOption *o = &s->options[k];
            CHECK(o->key && o->help && o->help[0]);
            for (int j = 0; j < k && !s->bound; ++j) {
                /* (bound sets may give one key several parts: a direction's axis and sign) */
                CHECK(strcmp(o->key, s->options[j].key) != 0);
            }
            if (o->type == HEM_OPT_ENUM) {
                CHECK(hem_option_choice_count(o) > 0);
            }
            if (o->type == HEM_OPT_OBJECT) {
                CHECK(hem_option_subset(o) != NULL);
            }
            if (o->type == HEM_OPT_ARRAY && o->ref) {
                CHECK(hem_option_set_find(o->ref) != NULL);
            }
            if (o->type == HEM_OPT_REF) {
                CHECK(o->ref && o->ref[0]);
                ++refs;
            }
            if ((o->type == HEM_OPT_NUMBER || o->type == HEM_OPT_INTEGER) && !o->required &&
                !s->bound) {
                const int ok = o->def <= o->max &&
                               (o->min_open ? o->def > o->min || o->def == 0.0 : o->def >= o->min);
                if (!ok) {
                    fprintf(stderr, "%s.%s: default %g outside %g .. %g\n", s->id, o->key, o->def,
                            o->min, o->max);
                }
                /* a zero default with an open minimum means "not set" */
                CHECK(ok);
            }
            animatable += (o->flags & HEM_OPTF_ANIMATABLE) != 0;
        }
    }
    CHECK(animatable >= 10);
    CHECK(refs >= 4);
}

static void test_json(void) {
    const HemOptionSet *f = hem_option_set_find("frame");
    cJSON *j = hem_option_set_json(f);
    const cJSON *opts = cJSON_GetObjectItemCaseSensitive(j, "options");
    int saw_anim = 0, saw_ref = 0;
    const cJSON *o;
    cJSON_ArrayForEach(o, opts) {
        saw_anim |= cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "animatable"));
        const cJSON *r = cJSON_GetObjectItemCaseSensitive(o, "references");
        saw_ref |= cJSON_IsString(r) && strcmp(r->valuestring, "frame") == 0;
    }
    CHECK(saw_anim && saw_ref);
    cJSON_Delete(j);
    cJSON *schema = hem_option_set_json_schema(hem_option_set_find("environment.gravity"));
    const cJSON *model = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(schema, "properties"), "model");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(model, "enum")) == 3);
    cJSON_Delete(schema);
}

static int ok_value(const HemOption *o, const char *json) {
    cJSON *v = cJSON_Parse(json);
    char err[256];
    const int rc = v ? hem_option_check_value(o, v, "t", err, sizeof err) : -1;
    cJSON_Delete(v);
    return rc == 0;
}

static void test_values(void) {
    HemOption num;
    memset(&num, 0, sizeof num);
    num.key = "x";
    num.type = HEM_OPT_NUMBER;
    num.unit = "m";
    num.max = 10.0;
    num.min_open = 1;
    num.def = 1.0;
    num.help = "x";
    num.offset = HEM_NO_OFFSET;
    CHECK(ok_value(&num, "5") && !ok_value(&num, "0") && !ok_value(&num, "11"));
    CHECK(!ok_value(&num, "\"5\""));
    HemOption in = num;
    in.type = HEM_OPT_INTEGER;
    CHECK(ok_value(&in, "3") && !ok_value(&in, "3.5"));
    HemOption en = num;
    en.type = HEM_OPT_ENUM;
    en.choices = "a|bb|c";
    CHECK(ok_value(&en, "\"bb\"") && !ok_value(&en, "\"b\"") && !ok_value(&en, "1"));
    HemOption ref = num;
    ref.type = HEM_OPT_REF;
    ref.max = 47;
    ref.ref = "frame";
    CHECK(ok_value(&ref, "\"f1\"") && ok_value(&ref, "\"\"") && !ok_value(&ref, "\"a b\""));
    HemOption fld = num;
    fld.type = HEM_OPT_FIELD;
    CHECK(ok_value(&fld, "\"a.b\"") && !ok_value(&fld, "\"a\"") && !ok_value(&fld, "\"a.b.c\""));
    HemOption path = num;
    path.type = HEM_OPT_PATH;
    CHECK(ok_value(&path, "\"out/a.csv\"") && !ok_value(&path, "\"../a\"") &&
          !ok_value(&path, "\"/etc/x\""));
    HemOption v3 = num;
    v3.type = HEM_OPT_VEC3;
    CHECK(ok_value(&v3, "[1,2,3]") && ok_value(&v3, "2") && !ok_value(&v3, "[1,2]") &&
          !ok_value(&v3, "[1,2,30]"));
    HemOption prop = num;
    prop.type = HEM_OPT_PROPERTY;
    CHECK(ok_value(&prop, "4") && ok_value(&prop, "{\"value\":4}") &&
          ok_value(&prop, "{\"T\":[1,2],\"value\":[3,4]}") &&
          !ok_value(&prop, "{\"T\":[2,1],\"value\":[3,4]}") &&
          !ok_value(&prop, "{\"T\":[1,2],\"value\":[3,40]}"));
    HemOption map = num;
    map.type = HEM_OPT_MAP;
    map.min = 0.0;
    map.min_open = 0;
    CHECK(ok_value(&map, "{\"N2\":0.5}") && !ok_value(&map, "{\"N2\":\"a\"}") &&
          !ok_value(&map, "{\"averyveryverylongname\":1}"));
    HemOption arr = num;
    arr.type = HEM_OPT_ARRAY;
    CHECK(ok_value(&arr, "[1,2,3]") && ok_value(&arr, "[]") && !ok_value(&arr, "[1,20]"));
    arr.ref = "region"; /* a list of regions */
    CHECK(ok_value(&arr, "[{\"name\":\"a\",\"min\":0,\"max\":1,\"cell\":0.5}]"));
    CHECK(!ok_value(&arr, "[{\"name\":\"a\"}]"));
    HemOption obj = num;
    obj.type = HEM_OPT_OBJECT;
    obj.choices = "units";
    CHECK(ok_value(&obj, "{\"length\":1e-9}") && !ok_value(&obj, "{\"length\":0}") &&
          !ok_value(&obj, "{\"mass\":1}"));
    /* a whole set: required keys and strictness */
    const HemOptionSet *g = hem_option_set_find("environment.gravity");
    char err[256];
    cJSON *o = cJSON_Parse("{\"model\":\"uniform\",\"vector\":[0,0,-9.8]}");
    CHECK(hem_option_check(g, o, "g", err, sizeof err) == 0);
    cJSON_AddNumberToObject(o, "strength", 1);
    CHECK(hem_option_check(g, o, "g", err, sizeof err) != 0 && strstr(err, "strength"));
    cJSON_Delete(o);
    o = cJSON_Parse("{\"min\":0}");
    CHECK(hem_option_check(hem_option_set_find("region"), o, "r", err, sizeof err) != 0);
    cJSON_Delete(o);
    CHECK(hem_option_number(g, NULL, "mu") == 0.0);
    /* the types of bound sets, checked as JSON too */
    HemOption u = num;
    u.type = HEM_OPT_UINT;
    CHECK(ok_value(&u, "7") && !ok_value(&u, "-1") && !ok_value(&u, "1.5"));
    HemOption fr = num;
    fr.type = HEM_OPT_FREQS;
    fr.max_count = 2;
    CHECK(ok_value(&fr, "[1,2]") && !ok_value(&fr, "[]") && !ok_value(&fr, "[1,2,3]") &&
          !ok_value(&fr, "[1,20]"));
    HemOption rc = num;
    rc.type = HEM_OPT_RECT;
    CHECK(ok_value(&rc, "[1,2,3,4]") && !ok_value(&rc, "[1,2,3]"));
    static const char *const labels[2] = {"Up", "Down"};
    static const char *const json[2] = {"+", "-"};
    static const int vals[2] = {1, -1};
    HemOption be = num;
    be.type = HEM_OPT_ENUM;
    be.n_items = 2;
    be.items = labels;
    be.json_items = json;
    be.values = vals;
    CHECK(ok_value(&be, "\"-\"") && !ok_value(&be, "\"Down\""));
}

static void test_registry(void) {
    /* one registry: the scene items' bound sets and the world's, each id once */
    int bound = 0, world = 0, ops = 0;
    for (int i = 0; i < hem_option_set_count(); ++i) {
        const HemOptionSet *s = hem_option_set_at(i);
        bound += s->bound;
        world += !s->bound && !hem_option_set_is_operator(s) && !hem_option_set_is_project(s);
        ops += hem_option_set_is_operator(s);
        for (int j = 0; j < i; ++j) {
            CHECK(strcmp(s->id, hem_option_set_at(j)->id) != 0);
        }
        for (int k = 0; k < s->count; ++k) {
            const HemOption *o = &s->options[k];
            /* bound sets say where each value lives; the others do not, except material groups */
            if (s->bound) {
                CHECK(o->offset != HEM_NO_OFFSET && o->label && o->label[0]);
            } else if (strncmp(s->id, "material.", 9) != 0) {
                CHECK(o->offset == HEM_NO_OFFSET);
            }
        }
    }
    CHECK(bound >= 12 && world >= 20 && ops >= 5);
    CHECK(hem_option_set_find("plane_wave") && hem_option_set_find("region") &&
          hem_option_set_find("op.item"));
    CHECK(hem_option_set_at(hem_option_set_count()) == NULL && hem_option_set_at(-1) == NULL);
    /* labels for options that have none */
    const HemOption *ms = hem_option_find(hem_option_set_find("module.source"), "max_step");
    char buf[64];
    CHECK(ms && strcmp(hem_option_label(ms, buf, sizeof buf), "Max step") == 0);
    /* nested sets are part of the JSON schema */
    cJSON *env = hem_option_set_json_schema(hem_option_set_find("environment"));
    const cJSON *grav = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(env, "properties"), "gravity");
    CHECK(cJSON_GetObjectItemCaseSensitive(grav, "properties") != NULL);
    cJSON_Delete(env);
}

int main(void) {
    RUN_TEST(test_sets_well_formed);
    RUN_TEST(test_json);
    RUN_TEST(test_values);
    RUN_TEST(test_registry);
    return TEST_EXIT();
}
