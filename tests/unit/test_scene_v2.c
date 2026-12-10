/*
 * Scene format version 2 (src/scene/scene_world.c): material physics groups, the built-in
 * material library (every value with a source), the world block, round trips, version 1 files
 * unchanged, and the errors.
 *
 * usage: test_scene_v2 EXAMPLES_DIR
 */
#include "hem_test.h"

#include "embed/library_json.h"
#include "hem/hem.h"

#include <cJSON.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *k_v2 =
    "{\"schema_version\":2,\"name\":\"microwave oven\","
    "\"domain\":{\"min\":0,\"max\":0.3,\"cell\":0.01},\"time\":{\"steps\":100},"
    "\"materials\":["
    "{\"name\":\"food\",\"eps_r\":40,\"sigma\":1.2,"
    " \"thermal\":{\"density\":1000,\"conductivity\":{\"T\":[273,373],\"value\":[0.5,0.6]},"
    "  \"heat_capacity\":3600,\"emissivity\":0.9},"
    " \"phase_change\":{\"melting_point\":273.15,\"latent_fusion\":{\"value\":334000}}},"
    "{\"name\":\"wall\",\"library\":\"stainless_steel_304\",\"eps_r\":1.5},"
    "{\"name\":\"gas\",\"fluid\":{\"eos\":\"ideal_gas\",\"molar_mass\":0.029,\"gamma\":1.4,"
    "  \"viscosity\":1.8e-5,\"density\":1.2},\"acoustic\":{\"sound_speed\":343}}],"
    "\"objects\":[{\"name\":\"plate\",\"type\":\"box\",\"material\":\"food\","
    " \"min\":[0.1,0.1,0.1],\"max\":[0.2,0.2,0.15]}],"
    "\"sources\":[{\"name\":\"feed\",\"position\":[0.15,0.15,0.25],\"component\":\"Ez\","
    " \"waveform\":{\"type\":\"sine\",\"f0\":2.45e9,\"amplitude\":1}}],"
    "\"world\":{\"end_time\":60,\"window\":0.5},"
    "\"regions\":[{\"name\":\"cavity\",\"min\":0,\"max\":0.3,\"cell\":0.005}],"
    "\"physics\":[{\"name\":\"em\",\"kind\":\"em\"},"
    " {\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"cavity\",\"initial_temperature\":293,"
    "  \"scheme\":\"backward_euler\"}],"
    "\"couplings\":[{\"from\":\"em.loss_density\",\"to\":\"heat.source\","
    " \"kind\":\"time_averaged\",\"transfer\":\"conservative\"},"
    " {\"from\":\"heat.T\",\"to\":\"em.temperature\",\"kind\":\"picard\",\"tolerance\":1e-4,"
    " \"theta\":0.5,\"max_iterations\":30}],"
    "\"outputs\":[{\"field\":\"heat.T\",\"kind\":\"series\",\"at\":[0.15,0.15,0.12],"
    " \"every\":1,\"file\":\"temperature.csv\"},"
    " {\"field\":\"heat.T\",\"kind\":\"slice\",\"axis\":\"z\",\"position\":0.12,"
    " \"file\":\"slices/t.vti\",\"every\":10}]}";

static void test_property_eval(void) {
    HemProperty p;
    memset(&p, 0, sizeof p);
    CHECK(hem_property_eval(&p, 300.0) == 0.0);
    p.n = 1;
    p.v[0] = 5.0;
    CHECK(hem_property_eval(&p, 1000.0) == 5.0);
    p.n = 3;
    p.T[0] = 200;
    p.T[1] = 400;
    p.T[2] = 600;
    p.v[0] = 10;
    p.v[1] = 20;
    p.v[2] = 0;
    CHECK_NEAR(hem_property_eval(&p, 300.0), 15.0, 1e-12);
    CHECK_NEAR(hem_property_eval(&p, 500.0), 10.0, 1e-12);
    CHECK(hem_property_eval(&p, 100.0) == 10.0); /* clamped */
    CHECK(hem_property_eval(&p, 900.0) == 0.0);
    CHECK(hem_property_eval(NULL, 1.0) == 0.0);
}

/* Every number in the library carries a source that is listed. */
static int sourced(const cJSON *node, const cJSON *sources, const char *path) {
    if (cJSON_IsNumber(node)) {
        fprintf(stderr, "library: %s has no source\n", path);
        return 0;
    }
    if (!cJSON_IsObject(node)) {
        return 1;
    }
    if (cJSON_GetObjectItemCaseSensitive(node, "value")) {
        const cJSON *src = cJSON_GetObjectItemCaseSensitive(node, "source");
        if (!cJSON_IsString(src) || !cJSON_GetObjectItemCaseSensitive(sources, src->valuestring)) {
            fprintf(stderr, "library: %s has no listed source\n", path);
            return 0;
        }
        return 1;
    }
    int ok = 1;
    const cJSON *it;
    cJSON_ArrayForEach(it, node) {
        if (it->string &&
            (strcmp(it->string, "name") == 0 || strcmp(it->string, "description") == 0 ||
             strcmp(it->string, "eos") == 0)) {
            continue;
        }
        char sub[256];
        snprintf(sub, sizeof sub, "%s.%s", path, it->string ? it->string : "?");
        ok &= sourced(it, sources, sub);
    }
    return ok;
}

static void test_library(void) {
    cJSON *root = cJSON_Parse(hem_embed_library_json);
    CHECK(root != NULL);
    if (root) {
        const cJSON *sources = cJSON_GetObjectItemCaseSensitive(root, "sources");
        const cJSON *mats = cJSON_GetObjectItemCaseSensitive(root, "materials");
        CHECK(cJSON_IsObject(sources) && cJSON_IsArray(mats));
        const cJSON *m;
        cJSON_ArrayForEach(m, mats) {
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive(m, "name");
            CHECK(cJSON_IsString(nm));
            CHECK(sourced(m, sources, cJSON_IsString(nm) ? nm->valuestring : "?"));
        }
        cJSON_Delete(root);
    }
    const int n = hem_material_library_count();
    CHECK(n >= 7);
    char err[256] = "";
    for (int i = 0; i < n; ++i) {
        const char *name = hem_material_library_name(i);
        CHECK(name != NULL);
        HemMaterial em;
        HemMaterialPhysics ph;
        CHECK(name && hem_material_library_get(name, &em, &ph, err, sizeof err) == 0);
        /* every library material is valid in a scene */
        HemScene s;
        hem_scene_init(&s);
        s.domain_max[0] = s.domain_max[1] = s.domain_max[2] = 1.0;
        s.cell[0] = s.cell[1] = s.cell[2] = 0.1;
        s.steps = 10;
        CHECK(hem_scene_add_material(&s, &em) >= 0);
        CHECK(hem_scene_set_material_physics(&s, &ph) == 0);
        CHECK(hem_scene_validate(&s, err, sizeof err) == 0);
        hem_scene_free(&s);
    }
    CHECK(hem_material_library_name(n) == NULL && hem_material_library_name(-1) == NULL);
    HemMaterial cu;
    HemMaterialPhysics cp;
    CHECK(hem_material_library_get("copper", &cu, &cp, err, sizeof err) == 0);
    CHECK(cu.sigma == 5.8e7 && cu.eps_r == 1.0);
    CHECK(cp.has_thermal && cp.has_mechanical && cp.has_phase_change && !cp.has_fluid);
    CHECK_NEAR(hem_property_eval(&cp.conductivity, 300.0), 401.0, 1e-9);
    CHECK_NEAR(hem_property_eval(&cp.conductivity, 500.0), 386.0, 1e-9);
    CHECK_NEAR(cp.melting_point, 1357.77, 1e-9);
    HemMaterialPhysics air;
    CHECK(hem_material_library_get("air", NULL, &air, err, sizeof err) == 0);
    CHECK(air.eos == HEM_EOS_IDEAL_GAS && air.molar_mass > 0.028 && air.gamma == 1.4);
    /* the library's sound speed agrees with its own ideal-gas data at 300 K */
    const double c = sqrt(air.gamma * 8.314462618 * 300.0 / air.molar_mass);
    CHECK_NEAR(hem_property_eval(&air.sound_speed, 300.0), c, 0.1);
    CHECK(hem_material_library_get("unobtainium", &cu, &cp, err, sizeof err) != 0);
}

static void test_v2_parse_and_round_trip(void) {
    HemScene s;
    char err[512] = "";
    const int rc = hem_scene_parse_json(k_v2, &s, err, sizeof err);
    CHECK(rc == 0);
    if (rc != 0) {
        fprintf(stderr, "parse: %s\n", err);
        return;
    }
    CHECK(hem_scene_has_world(&s));
    const HemWorldScene *w = s.world;
    CHECK(w->end_time == 60.0 && w->window == 0.5);
    CHECK(w->n_regions == 1 && strcmp(w->regions[0].name, "cavity") == 0);
    CHECK(w->regions[0].cell[2] == 0.005);
    CHECK(w->n_physics == 2 && strcmp(w->physics[1].kind, "heat") == 0);
    CHECK(strcmp(w->physics[0].region, "domain") == 0);
    CHECK(strstr(w->physics[1].config, "\"initial_temperature\":293") != NULL);
    CHECK(w->n_couplings == 2 && w->couplings[0].kind == 1 && w->couplings[0].transfer == 1);
    CHECK(w->couplings[1].kind == 2 && w->couplings[1].max_iterations == 30);
    CHECK(w->n_outputs == 2 && w->outputs[1].axis == 2 && w->outputs[0].at[2] == 0.12);
    const HemMaterialPhysics *food = hem_scene_material_physics(&s, "food");
    CHECK(food && food->has_thermal && food->has_phase_change && !food->has_fluid);
    CHECK(food && food->conductivity.n == 2 && food->latent_fusion == 334000.0);
    const HemMaterialPhysics *wall = hem_scene_material_physics(&s, "wall");
    CHECK(wall && wall->has_mechanical && wall->youngs_modulus.v[0] == 193e9);
    const int wi = hem_scene_find_material(&s, "wall");
    CHECK(wi >= 0 && s.materials[wi].sigma == 1.39e6 && s.materials[wi].eps_r == 1.5);
    const HemMaterialPhysics *gas = hem_scene_material_physics(&s, "gas");
    CHECK(gas && gas->eos == HEM_EOS_IDEAL_GAS && gas->has_acoustic && gas->density.v[0] == 1.2);
    /* write, read back, write again: the same text */
    char *a = hem_scene_to_json(&s);
    CHECK(a != NULL);
    HemScene t;
    CHECK(a && hem_scene_parse_json(a, &t, err, sizeof err) == 0);
    char *b = a ? hem_scene_to_json(&t) : NULL;
    CHECK(a && b && strcmp(a, b) == 0);
    if (a && b && strcmp(a, b) != 0) {
        fprintf(stderr, "first:\n%s\nsecond:\n%s\n", a, b);
    }
    cJSON *root = a ? cJSON_Parse(a) : NULL;
    const cJSON *ver = root ? cJSON_GetObjectItemCaseSensitive(root, "schema_version") : NULL;
    CHECK(cJSON_IsNumber(ver) && ver->valuedouble == 2.0);
    cJSON_Delete(root);
    free(a);
    free(b);
    hem_scene_free(&t);
    hem_scene_free(&s);
}

/* Version 1 files are untouched: they load, have no world, and save as version 1 (also with
 * keys that only mean something in version 2). */
static void test_v1_unchanged(const char *examples) {
    static const char *const files[] = {"pec_cavity.json", "dipole_freespace.json",
                                        "electron_beam_cavity.json", "plane_wave_sphere.json"};
    char err[512] = "";
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", examples, files[i]);
        HemScene s;
        CHECK(hem_scene_load_json(path, &s, err, sizeof err) == 0);
        CHECK(!hem_scene_has_world(&s));
        char *t = hem_scene_to_json(&s);
        cJSON *root = t ? cJSON_Parse(t) : NULL;
        const cJSON *ver = root ? cJSON_GetObjectItemCaseSensitive(root, "schema_version") : NULL;
        CHECK(cJSON_IsNumber(ver) && ver->valuedouble == 1.0);
        CHECK(root && !cJSON_GetObjectItemCaseSensitive(root, "regions"));
        cJSON_Delete(root);
        free(t);
        hem_scene_free(&s);
    }
    static const char *v1_with_groups =
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":1,\"cell\":0.1},"
        "\"time\":{\"steps\":10},\"materials\":[{\"name\":\"m\",\"eps_r\":2,"
        "\"thermal\":{\"conductivity\":1},\"library\":\"copper\"}],\"regions\":[{\"name\":\"x\"}]}";
    HemScene s;
    CHECK(hem_scene_parse_json(v1_with_groups, &s, err, sizeof err) == 0);
    CHECK(!hem_scene_has_world(&s) && hem_scene_material_physics(&s, "m") == NULL);
    const int mi = hem_scene_find_material(&s, "m");
    CHECK(mi >= 0 && s.materials[mi].sigma == 0.0); /* "library" means nothing in version 1 */
    hem_scene_free(&s);
}

/* Replace `from` (first occurrence) in the v2 document and expect the parse to fail with a
 * message containing `want`. */
static void expect_error(const char *from, const char *to, const char *want) {
    const char *at = strstr(k_v2, from);
    CHECK(at != NULL);
    if (!at) {
        fprintf(stderr, "test bug: '%s' not in the document\n", from);
        return;
    }
    const size_t n = strlen(k_v2) - strlen(from) + strlen(to) + 1;
    char *doc = (char *)malloc(n);
    if (!doc) {
        return;
    }
    const size_t pre = (size_t)(at - k_v2);
    memcpy(doc, k_v2, pre);
    snprintf(doc + pre, n - pre, "%s%s", to, at + strlen(from));
    HemScene s;
    char err[512] = "";
    const int rc = hem_scene_parse_json(doc, &s, err, sizeof err);
    CHECK(rc != 0);
    CHECK(strstr(err, want) != NULL);
    if (rc == 0 || !strstr(err, want)) {
        fprintf(stderr, "replacing '%s' with '%s': rc %d, error '%s' (wanted '%s')\n", from, to, rc,
                err, want);
    }
    if (rc == 0) {
        hem_scene_free(&s);
    }
    free(doc);
}

static void test_errors(void) {
    expect_error("\"schema_version\":2", "\"schema_version\":3", "unsupported schema_version");
    expect_error("\"heat_capacity\":3600", "\"heat_capacty\":3600", "unknown key 'heat_capacty'");
    expect_error("[273,373]", "[373,273]", "increasing");
    expect_error("[0.5,0.6]", "[0.5]", "same length");
    expect_error("\"emissivity\":0.9", "\"emissivity\":1.5", "emissivity");
    expect_error("\"melting_point\":273.15", "\"melting_point\":1e999", "finite");
    expect_error("\"molar_mass\":0.029,", "", "ideal gas needs molar_mass");
    expect_error("\"eos\":\"ideal_gas\"", "\"eos\":\"plasma\"", "unknown eos");
    expect_error("\"library\":\"stainless_steel_304\"", "\"library\":\"mithril\"",
                 "no material 'mithril'");
    expect_error("{\"name\":\"cavity\"", "{\"name\":\"domain\"", "electromagnetic domain");
    expect_error("\"region\":\"cavity\"", "\"region\":\"kitchen\"", "no region 'kitchen'");
    expect_error("\"to\":\"heat.source\"", "\"to\":\"steam.source\"", "both ends");
    expect_error("\"to\":\"heat.source\"", "\"to\":\"em.source\"", "cannot feed itself");
    expect_error("\"to\":\"heat.source\"", "\"to\":\"heat\"", "module.field");
    expect_error("\"kind\":\"time_averaged\"", "\"kind\":\"sometimes\"", "unknown kind");
    expect_error("\"transfer\":\"conservative\"", "\"transfer\":\"magic\"", "unknown transfer");
    expect_error("\"max_iterations\":30", "\"max_iterations\":3000", "max_iterations");
    expect_error("\"theta\":0.5", "\"theta\":2", "theta");
    expect_error("\"temperature.csv\"", "\"../etc/passwd\"", "relative path");
    expect_error("\"temperature.csv\"", "\"/tmp/x.csv\"", "relative path");
    expect_error("\"temperature.csv\"", "\"C:x.csv\"", "relative path");
    expect_error("\"axis\":\"z\"", "\"axis\":\"w\"", "axis");
    expect_error("\"kind\":\"series\"", "\"kind\":\"movie\"", "series, slice or volume");
    expect_error("\"cell\":0.005", "\"cell\":1e-9", "cells along an axis");
    expect_error("\"end_time\":60", "\"end_time\":-1", "end_time");
    expect_error("{\"name\":\"heat\",\"kind\":\"heat\"", "{\"name\":\"em\",\"kind\":\"heat\"",
                 "defined twice");
    expect_error("\"regions\":[", "\"regions\":{\"a\":1},\"x\":[", "must be an array");
}

/* The API builds the same structures: a scene made in code saves as version 2. */
static void test_api(void) {
    HemScene s;
    hem_scene_init(&s);
    s.domain_max[0] = s.domain_max[1] = s.domain_max[2] = 1.0;
    s.cell[0] = s.cell[1] = s.cell[2] = 0.1;
    s.steps = 10;
    CHECK(!hem_scene_has_world(&s));
    HemMaterial m;
    HemMaterialPhysics p;
    char err[256] = "";
    CHECK(hem_material_library_get("water", &m, &p, err, sizeof err) == 0);
    CHECK(hem_scene_add_material(&s, &m) >= 0);
    CHECK(hem_scene_set_material_physics(&s, &p) == 0);
    CHECK(hem_scene_set_material_physics(&s, &p) == 0); /* replaces */
    CHECK(s.world && s.world->n_materials == 1);
    CHECK(hem_scene_has_world(&s));
    char *t = hem_scene_to_json(&s);
    CHECK(t && strstr(t, "\"schema_version\":\t2") != NULL);
    HemScene back;
    CHECK(t && hem_scene_parse_json(t, &back, err, sizeof err) == 0);
    const HemMaterialPhysics *q = hem_scene_material_physics(&back, "water");
    CHECK(q && q->has_acoustic && q->latent_vaporization == 2256400.0);
    hem_scene_free(&back);
    free(t);
    /* physics of a removed material is ignored */
    char e2[256];
    CHECK(hem_scene_remove_item(&s, HEM_ITEM_MATERIAL, hem_scene_find_material(&s, "water"), e2,
                                sizeof e2) == 0);
    CHECK(!hem_scene_has_world(&s));
    hem_scene_free(&s);
}

int main(int argc, char **argv) {
    const char *examples = argc > 1 ? argv[1] : "examples";
    RUN_TEST(test_property_eval);
    RUN_TEST(test_library);
    RUN_TEST(test_v2_parse_and_round_trip);
    {
        int before = hem_test_failures;
        test_v1_unchanged(examples);
        printf("[%s] test_v1_unchanged\n", hem_test_failures == before ? " OK " : "FAIL");
    }
    RUN_TEST(test_errors);
    RUN_TEST(test_api);
    return TEST_EXIT();
}
