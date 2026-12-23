/*
 * The design sections in the document (PLAN.md C1.5; docs/suite/cad.md, "The Sketcher's data"):
 *
 *   - every design operator undoes exactly (its undo patch gives back the document byte for
 *     byte) and each leaves the document solved;
 *   - a batch that builds a whole sketch through MCP is one undo step;
 *   - a variable's change solves again only the sketches that use it;
 *   - a rectangle is under-defined (4 DOF), then fully defined, then a wrong fifth dimension
 *     conflicts: stored with its report, geometry unchanged;
 *   - renaming a variable renames it in every expression; removing a used one is refused;
 *   - the loader refuses bad design sections with messages naming the item;
 *   - schema_version 3 only for documents with a design section; every example is written as
 *     before (same version, no new key, the same text twice);
 *   - a .hem project keeps the design sections;
 *   - MCP sketch_get and design_get.
 *
 * usage: test_cad_doc OUT_DIR EXAMPLES_DIR
 */
#include "hem_test.h"

#include "cad/design.h"
#include "cad/sketch_ops.h"
#include "doc/doc.h"
#include "hem/hem.h"
#include "mcp/mcp.h"
#include "platform/thread.h"
#include "project/project.h"

#include <cJSON.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *k_base =
    "{\"schema_version\":1,\"name\":\"design\",\"domain\":{\"min\":0,\"max\":0.1,\"cell\":0.01},"
    "\"time\":{\"steps\":10},\"ids\":{\"seed\":\"00000000000c0ffe\",\"next\":1}}";

/* The document as HEM writes it after loading (NULL when the loader refuses it). */
static char *canonical(const cJSON *doc, char *err, size_t n) {
    char *text = cJSON_PrintUnformatted(doc);
    HemScene s;
    char *out = NULL;
    if (text && hem_scene_parse_json(text, &s, err, n) == 0) {
        out = hem_scene_to_json(&s);
        hem_scene_free(&s);
    }
    cJSON_free(text);
    return out;
}

/* Run an operator on doc; prints the message when it fails and expect_ok says it should not. */
static int run(cJSON *doc, const char *op, const char *params, cJSON **result, int expect_ok) {
    cJSON *p = cJSON_Parse(params);
    if (!p) {
        fprintf(stderr, "  bad test params: %s\n", params);
        return -1;
    }
    cJSON *res = cJSON_CreateObject();
    char err[1024] = "";
    const HemOperator *o = hem_operator_find(op);
    const int rc = o ? hem_operator_run(o, doc, p, res, err, sizeof err) : -1;
    if ((rc == 0) != expect_ok) {
        fprintf(stderr, "  %s %s: %s (%s)\n", op, params, rc == 0 ? "accepted" : "refused", err);
    }
    if (result) {
        *result = res;
    } else {
        cJSON_Delete(res);
    }
    cJSON_Delete(p);
    return rc;
}

static const cJSON *get(const cJSON *doc, const char *path) {
    return hem_doc_get(doc, path);
}

static const char *getstr(const cJSON *doc, const char *path) {
    const cJSON *v = hem_doc_get(doc, path);
    return cJSON_IsString(v) ? v->valuestring : "";
}

static double getn(const cJSON *doc, const char *path) {
    const cJSON *v = hem_doc_get(doc, path);
    return cJSON_IsNumber(v) ? v->valuedouble : NAN;
}

/* ------------------------------------------------------------------ operators and undo */

/* Every design operator, in an order that builds on what came before. */
static const struct {
    const char *op, *params;
} k_steps[] = {
    {"variable.set", "{\"name\":\"w\",\"expression\":\"30 mm\"}"},
    {"variable.set", "{\"name\":\"h\",\"expression\":\"w * 2 / 3\"}"},
    {"datum.add", "{\"kind\":\"plane\",\"method\":\"offset\",\"base\":\"XY\",\"offset\":\"5 mm\"}"},
    {"datum.update", "{\"datum\":\"Plane1\",\"offset\":\"w / 3\"}"},
    {"datum.add", "{\"kind\":\"axis\",\"direction\":[1,0,0]}"},
    {"sketch.create", "{\"plane\":\"Plane1\"}"},
    {"sketch.add_rectangle",
     "{\"sketch\":\"Sketch1\",\"corner\":[0,0],\"opposite\":[0.031,0.019]}"},
    {"sketch.constrain", "{\"sketch\":\"Sketch1\",\"kind\":\"fix\",\"of\":[\"P1\"]}"},
    {"sketch.constrain",
     "{\"sketch\":\"Sketch1\",\"kind\":\"length\",\"of\":[\"L1\"],\"value\":\"w\"}"},
    {"sketch.constrain", "{\"sketch\":\"Sketch1\",\"kind\":\"length\",\"of\":[\"L2\"]}"},
    {"sketch.set_dimension", "{\"sketch\":\"Sketch1\",\"constraint\":\"D2\",\"value\":\"h\"}"},
    {"sketch.add_entity",
     "{\"sketch\":\"Sketch1\",\"kind\":\"circle\",\"points\":[[0.015,0.01]],\"radius\":0.004}"},
    {"sketch.add_entity", "{\"sketch\":\"Sketch1\",\"kind\":\"point\",\"at\":[0.05,0.05]}"},
    {"sketch.add_entity", "{\"sketch\":\"Sketch1\",\"kind\":\"arc\",\"points\":[[0.06,0],[0.07,0],"
                          "[0.06,0.01]]}"},
    {"sketch.add_entity", "{\"sketch\":\"Sketch1\",\"kind\":\"ellipse\",\"points\":[[0,0.05],"
                          "[0.01,0.05]],\"radius\":0.004}"},
    {"sketch.add_entity", "{\"sketch\":\"Sketch1\",\"kind\":\"spline\",\"points\":[[0,0.08],"
                          "[0.01,0.09],[0.02,0.08],[0.03,0.09]]}"},
    {"sketch.add_polyline", "{\"sketch\":\"Sketch1\",\"points\":[\"P1\",[-0.01,-0.01],"
                            "[-0.02,0]],\"closed\":false}"},
    {"sketch.set_construction", "{\"sketch\":\"Sketch1\",\"entity\":\"C1\"}"},
    {"sketch.move_point", "{\"sketch\":\"Sketch1\",\"point\":\"P6\",\"to\":[0.051,0.052]}"},
    {"sketch.drag", "{\"sketch\":\"Sketch1\",\"point\":\"P6\",\"to\":[0.052,0.053]}"},
    {"sketch.constrain",
     "{\"sketch\":\"Sketch1\",\"kind\":\"radius\",\"of\":[\"C1\"],\"value\":\"4 mm\"}"},
    {"sketch.remove_constraint", "{\"sketch\":\"Sketch1\",\"constraint\":\"D3\"}"},
    {"sketch.remove_entity", "{\"sketch\":\"Sketch1\",\"entity\":\"E1\"}"},
    {"sketch.solve", "{\"sketch\":\"Sketch1\"}"},
    {"sketch.rename", "{\"sketch\":\"Sketch1\",\"name\":\"Base\"}"},
    {"sketch.set_plane", "{\"sketch\":\"Base\",\"plane\":\"ZX\"}"},
    {"variable.set", "{\"name\":\"w\",\"new_name\":\"width\"}"},
    {"datum.remove", "{\"datum\":\"Axis1\"}"},
    /* the editing operators (sketch_edit.c), on a sketch of their own */
    {"sketch.create", "{\"name\":\"Edits\"}"},
    {"sketch.add_rectangle", "{\"sketch\":\"Edits\",\"corner\":[0,0],\"opposite\":[0.04,0.02]}"},
    {"sketch.add_entity", "{\"sketch\":\"Edits\",\"name\":\"Cut\",\"kind\":\"line\","
                          "\"points\":[[0.02,-0.01],[0.02,0.03]]}"},
    {"sketch.split", "{\"sketch\":\"Edits\",\"entity\":\"L1\",\"at\":[0.01,0]}"},
    {"sketch.trim", "{\"sketch\":\"Edits\",\"entity\":\"Cut\",\"at\":[0.02,0.025]}"},
    {"sketch.add_entity", "{\"sketch\":\"Edits\",\"name\":\"Ext\",\"kind\":\"line\","
                          "\"points\":[[-0.03,0.01],[-0.01,0.01]]}"},
    {"sketch.extend", "{\"sketch\":\"Edits\",\"entity\":\"Ext\",\"end\":\"end\"}"},
    {"sketch.fillet", "{\"sketch\":\"Edits\",\"entity\":[\"L2\",\"L3\"],\"radius\":\"2 mm\"}"},
    {"sketch.chamfer", "{\"sketch\":\"Edits\",\"entity\":[\"L3\",\"L4\"],\"distance\":\"3 mm\"}"},
    {"sketch.add_entity", "{\"sketch\":\"Edits\",\"name\":\"Hole\",\"kind\":\"circle\","
                          "\"points\":[[0.03,0.01]],\"radius\":0.003}"},
    {"sketch.offset", "{\"sketch\":\"Edits\",\"entity\":\"Hole\",\"distance\":\"1 mm\"}"},
    {"sketch.add_entity", "{\"sketch\":\"Edits\",\"name\":\"Q\",\"kind\":\"point\","
                          "\"at\":[0.01,0.01]}"},
    {"sketch.mirror", "{\"sketch\":\"Edits\",\"entity\":[\"Q\"],\"axis\":\"Cut\"}"},
    {"sketch.drag", "{\"sketch\":\"Edits\",\"entity\":\"Hole\",\"from\":[0.03,0.01],"
                    "\"to\":[0.031,0.011]}"},
    {"sketch.pattern", "{\"sketch\":\"Edits\",\"entity\":[\"Q\"],\"count\":3,"
                       "\"step\":[0,0.002]}"},
    {"sketch.pattern", "{\"sketch\":\"Edits\",\"entity\":[\"Hole\"],\"kind\":\"circular\","
                       "\"count\":4,\"centre\":[0.02,0.01]}"},
    {"sketch.create", "{\"name\":\"Spare\",\"plane\":\"YZ\"}"},
    {"sketch.remove", "{\"sketch\":\"Spare\"}"},
    {"variable.set", "{\"name\":\"unused\",\"expression\":\"1\"}"},
    {"variable.remove", "{\"variable\":\"unused\"}"},
};

static void test_operators_undo(void) {
    cJSON *doc = cJSON_Parse(k_base);
    HemDocHistory *h = hem_doc_history_new(0); /* the default memory budget */
    int seen[64] = {0};
    const int n_steps = (int)(sizeof k_steps / sizeof k_steps[0]);
    for (int i = 0; i < n_steps; ++i) {
        cJSON *before = cJSON_Duplicate(doc, 1);
        CHECK(run(doc, k_steps[i].op, k_steps[i].params, NULL, 1) == 0);
        /* the stored document loads and is solved */
        char err[512] = "";
        char *text = canonical(doc, err, sizeof err);
        if (!text) {
            fprintf(stderr, "  after %s: the loader refuses it: %s\n", k_steps[i].op, err);
        }
        CHECK(text != NULL);
        free(text);
        const cJSON *sk;
        cJSON_ArrayForEach(sk, cJSON_GetObjectItemCaseSensitive(doc, "sketches")) {
            CHECK(cJSON_GetObjectItemCaseSensitive(sk, "solve") != NULL);
        }
        /* its undo patch gives back the document exactly (a call that changed nothing, such
         * as solving a solved sketch again, makes no step) */
        if (cJSON_Compare(before, doc, 1)) {
            cJSON_Delete(before);
            continue;
        }
        CHECK(hem_doc_history_record(h, k_steps[i].op, before, doc) == 0);
        const char *label = NULL;
        const cJSON *undo = hem_doc_history_undo_patch(h, &label);
        CHECK(undo != NULL);
        cJSON *back = hem_json_merge(cJSON_Duplicate(doc, 1), undo);
        char *a = cJSON_PrintUnformatted(back), *b = cJSON_PrintUnformatted(before);
        const int same = cJSON_Compare(back, before, 1); /* key order aside */
        if (!same) {
            fprintf(stderr, "  %s does not undo exactly\n", k_steps[i].op);
        }
        CHECK(same);
        cJSON_free(a);
        cJSON_free(b);
        cJSON_Delete(back);
        cJSON_Delete(before);
        for (int k = 0; k < hem_operator_count() && k < 64; ++k) {
            if (strcmp(hem_operator_at(k)->name, k_steps[i].op) == 0) {
                seen[k] = 1;
            }
        }
    }
    /* every design operator was exercised */
    int ops = 0;
    const HemOperator *table = hem_sketch_operators(&ops);
    for (int i = 0; i < ops; ++i) {
        int found = 0;
        for (int k = 0; k < n_steps; ++k) {
            found |= strcmp(k_steps[k].op, table[i].name) == 0;
        }
        if (!found) {
            fprintf(stderr, "  %s is not exercised\n", table[i].name);
        }
        CHECK(found);
    }
    (void)seen;
    /* what the steps built */
    CHECK(strcmp(getstr(doc, "variables/h/expression"), "width * 2 / 3") == 0);
    CHECK(strcmp(getstr(doc, "sketches/Base/constraints/D1/value"), "width") == 0);
    CHECK(strcmp(getstr(doc, "sketches/Base/plane"), "ZX") == 0);
    CHECK(get(doc, "datums/Axis1") == NULL && get(doc, "variables/unused") == NULL);
    CHECK(get(doc, "sketches/Base/entities/E1") == NULL);
    CHECK(get(doc, "sketches/Base/entities/C1/construction") != NULL);
    CHECK(get(doc, "sketches/Spare") == NULL);
    CHECK(getn(doc, "schema_version") == 3.0);
    cJSON_Delete(doc);
    hem_doc_history_free(h);
}

/* ------------------------------------------------------------------ solving */

/* The editing operators wrap sketch_edit.c as document steps: kept geometry keeps its id, new
 * geometry is named as drawn geometry is and records its origin, and a constraint the edit
 * breaks is removed and reported with the reason. */
static void test_edit_ops(void) {
    cJSON *doc = cJSON_Parse(k_base);
    CHECK(run(doc, "sketch.create", "{}", NULL, 1) == 0);
    CHECK(run(doc, "sketch.add_rectangle",
              "{\"sketch\":\"Sketch1\",\"corner\":[0,0],\"opposite\":[0.04,0.02]}", NULL, 1) == 0);
    CHECK(run(doc, "sketch.add_entity",
              "{\"sketch\":\"Sketch1\",\"name\":\"Cut\",\"kind\":\"line\","
              "\"points\":[[0.02,-0.01],[0.02,0.03]]}",
              NULL, 1) == 0);
    CHECK(run(doc, "sketch.constrain",
              "{\"sketch\":\"Sketch1\",\"kind\":\"length\",\"of\":\"Cut\",\"value\":\"40 mm\"}",
              NULL, 1) == 0);
    const char *cut_id = getstr(doc, "sketches/Sketch1/entities/Cut/id");
    char keep[32];
    snprintf(keep, sizeof keep, "%s", cut_id);
    /* trim the part of Cut above the top edge: Cut keeps its id, its length no longer holds */
    cJSON *res = NULL;
    CHECK(run(doc, "sketch.trim", "{\"sketch\":\"Sketch1\",\"entity\":\"Cut\",\"at\":[0.02,0.025]}",
              &res, 1) == 0);
    CHECK(strcmp(getstr(doc, "sketches/Sketch1/entities/Cut/id"), keep) == 0);
    {
        char path[128];
        snprintf(path, sizeof path, "sketches/Sketch1/entities/%s/at/1",
                 getstr(doc, "sketches/Sketch1/entities/Cut/points/1"));
        CHECK_NEAR(getn(doc, path), 0.02, 1e-9); /* its top end is on the top edge now */
    }
    const cJSON *dropped = get(res, "removed_constraints");
    CHECK(cJSON_GetArraySize(dropped) == 1);
    CHECK(strcmp(getstr(dropped, "0/kind"), "length") == 0);
    CHECK(strcmp(getstr(dropped, "0/reason"), "it no longer holds") == 0);
    cJSON_Delete(res);
    /* split the bottom edge: the new piece is a line named as the tools name them, with its
     * origin, and the document loads as stored */
    res = NULL;
    CHECK(run(doc, "sketch.split", "{\"sketch\":\"Sketch1\",\"entity\":\"L1\",\"at\":[0.01,0]}",
              &res, 1) == 0);
    const char *made = NULL;
    const cJSON *c;
    cJSON_ArrayForEach(c, get(res, "created")) {
        if (strcmp(getstr(c, "kind"), "line") == 0) {
            made = getstr(c, "name");
        }
    }
    CHECK(made && made[0] == 'L');
    if (made) {
        char path[128];
        snprintf(path, sizeof path, "sketches/Sketch1/entities/%s/origin/op", made);
        CHECK(strcmp(getstr(doc, path), "split") == 0);
        snprintf(path, sizeof path, "sketches/Sketch1/entities/%s/origin/from/0", made);
        CHECK(strcmp(getstr(doc, path), getstr(doc, "sketches/Sketch1/entities/L1/id")) == 0);
    }
    cJSON_Delete(res);
    char err[512] = "";
    char *text = canonical(doc, err, sizeof err);
    CHECK(text != NULL);
    free(text);
    /* a fillet too big for the corner is refused and changes nothing */
    cJSON *before = cJSON_Duplicate(doc, 1);
    CHECK(run(doc, "sketch.fillet",
              "{\"sketch\":\"Sketch1\",\"entity\":[\"L2\",\"L3\"],\"radius\":\"1 m\"}", NULL,
              0) != 0);
    CHECK(cJSON_Compare(before, doc, 1));
    cJSON_Delete(before);
    /* a radius from a variable */
    CHECK(run(doc, "variable.set", "{\"name\":\"r\",\"expression\":\"2 mm\"}", NULL, 1) == 0);
    CHECK(run(doc, "sketch.fillet",
              "{\"sketch\":\"Sketch1\",\"entity\":[\"L2\",\"L3\"],\"radius\":\"r\"}", NULL,
              1) == 0);
    cJSON_Delete(doc);
}

static void test_rectangle(void) {
    cJSON *doc = cJSON_Parse(k_base);
    CHECK(run(doc, "variable.set", "{\"name\":\"width\",\"expression\":\"30 mm\"}", NULL, 1) == 0);
    CHECK(run(doc, "sketch.create", "{}", NULL, 1) == 0);
    CHECK(run(doc, "sketch.add_rectangle",
              "{\"sketch\":\"Sketch1\",\"corner\":[0.001,0.002],\"opposite\":[0.029,0.021]}", NULL,
              1) == 0);
    CHECK(strcmp(getstr(doc, "sketches/Sketch1/solve/status"), "under") == 0);
    CHECK(getn(doc, "sketches/Sketch1/solve/dof") == 4.0);
    CHECK(cJSON_GetArraySize(get(doc, "sketches/Sketch1/solve/free")) == 4);
    CHECK(run(doc, "sketch.constrain",
              "{\"sketch\":\"Sketch1\",\"kind\":\"fix\",\"of\":\"P1\","
              "\"at\":[0,0]}",
              NULL, 1) == 0);
    CHECK(run(doc, "sketch.constrain",
              "{\"sketch\":\"Sketch1\",\"kind\":\"length\",\"of\":\"L1\",\"value\":\"width\"}",
              NULL, 1) == 0);
    cJSON *res = NULL;
    CHECK(run(doc, "sketch.constrain",
              "{\"sketch\":\"Sketch1\",\"kind\":\"length\",\"of\":\"L2\",\"value\":\"20 mm\"}",
              &res, 1) == 0);
    CHECK(cJSON_GetArraySize(get(res, "solved")) == 1);
    cJSON_Delete(res);
    CHECK(strcmp(getstr(doc, "sketches/Sketch1/solve/status"), "well") == 0);
    CHECK(getn(doc, "sketches/Sketch1/solve/dof") == 0.0);
    CHECK_NEAR(getn(doc, "sketches/Sketch1/entities/P3/at/0"), 0.030, 1e-12);
    CHECK_NEAR(getn(doc, "sketches/Sketch1/entities/P3/at/1"), 0.020, 1e-12);
    CHECK_NEAR(getn(doc, "sketches/Sketch1/constraints/D1/measured"), 0.030, 1e-12);
    /* a wrong fifth dimension conflicts: stored with its report, the geometry as it was */
    cJSON *before = cJSON_Duplicate(get(doc, "sketches/Sketch1/entities"), 1);
    CHECK(run(doc, "sketch.constrain",
              "{\"sketch\":\"Sketch1\",\"kind\":\"length\",\"of\":\"L3\",\"value\":\"25 mm\"}",
              NULL, 1) == 0);
    CHECK(strcmp(getstr(doc, "sketches/Sketch1/solve/status"), "over_conflicting") == 0);
    CHECK(cJSON_Compare(before, get(doc, "sketches/Sketch1/entities"), 1));
    const cJSON *conf = get(doc, "sketches/Sketch1/solve/conflicting");
    CHECK(cJSON_GetArraySize(conf) >= 2);
    int names_d3 = 0;
    const cJSON *c;
    cJSON_ArrayForEach(c, conf) {
        names_d3 |= strcmp(c->valuestring, getstr(doc, "sketches/Sketch1/constraints/D3/id")) == 0;
    }
    CHECK(names_d3);
    cJSON_Delete(before);
    /* the right value makes it redundant instead */
    CHECK(run(doc, "sketch.set_dimension",
              "{\"sketch\":\"Sketch1\",\"constraint\":\"D3\",\"value\":\"width\"}", NULL, 1) == 0);
    CHECK(strcmp(getstr(doc, "sketches/Sketch1/solve/status"), "over_redundant") == 0);
    /* driven, it measures */
    CHECK(run(doc, "sketch.set_dimension",
              "{\"sketch\":\"Sketch1\",\"constraint\":\"D3\",\"driving\":false}", NULL, 1) == 0);
    CHECK(strcmp(getstr(doc, "sketches/Sketch1/solve/status"), "well") == 0);
    CHECK_NEAR(getn(doc, "sketches/Sketch1/constraints/D3/measured"), 0.030, 1e-12);
    /* a variable change moves the geometry */
    CHECK(run(doc, "variable.set", "{\"name\":\"width\",\"expression\":\"40 mm\"}", NULL, 1) == 0);
    CHECK_NEAR(getn(doc, "sketches/Sketch1/entities/P3/at/0"), 0.040, 1e-12);
    /* a dimension of the wrong kind of quantity is refused, and so is an unknown name */
    CHECK(run(doc, "sketch.set_dimension",
              "{\"sketch\":\"Sketch1\",\"constraint\":\"D1\",\"value\":\"30 deg\"}", NULL, 0) != 0);
    CHECK(run(doc, "sketch.set_dimension",
              "{\"sketch\":\"Sketch1\",\"constraint\":\"D1\",\"value\":\"depth\"}", NULL, 0) != 0);
    /* the used variable cannot be removed; the message names its users */
    char err[512] = "";
    cJSON *p = cJSON_Parse("{\"variable\":\"width\"}");
    cJSON *r = cJSON_CreateObject();
    CHECK(hem_operator_run(hem_operator_find("variable.remove"), doc, p, r, err, sizeof err) != 0);
    CHECK(strstr(err, "sketches/Sketch1/constraints/D1") != NULL);
    cJSON_Delete(p);
    cJSON_Delete(r);
    /* drag: a free point follows; with the sketch fully defined it stays */
    CHECK(run(doc, "sketch.add_entity",
              "{\"sketch\":\"Sketch1\",\"kind\":\"point\",\"at\":[0.1,0.1]}", NULL, 1) == 0);
    CHECK(run(doc, "sketch.drag", "{\"sketch\":\"Sketch1\",\"point\":\"P5\",\"to\":[0.2,0.15]}",
              NULL, 1) == 0);
    CHECK_NEAR(getn(doc, "sketches/Sketch1/entities/P5/at/0"), 0.2, 1e-12);
    CHECK(run(doc, "sketch.drag", "{\"sketch\":\"Sketch1\",\"point\":\"P3\",\"to\":[0.5,0.5]}",
              NULL, 1) == 0);
    CHECK_NEAR(getn(doc, "sketches/Sketch1/entities/P3/at/0"), 0.040, 1e-12);
    cJSON_Delete(doc);
}

/* A variable's change solves again only the sketches that use it. */
static void test_variable_scope(void) {
    cJSON *doc = cJSON_Parse(k_base);
    CHECK(run(doc, "variable.set", "{\"name\":\"a\",\"expression\":\"10 mm\"}", NULL, 1) == 0);
    CHECK(run(doc, "variable.set", "{\"name\":\"b\",\"expression\":\"a + 5 mm\"}", NULL, 1) == 0);
    CHECK(run(doc, "variable.set", "{\"name\":\"c\",\"expression\":\"7 mm\"}", NULL, 1) == 0);
    const char *names[3] = {"UsesB", "UsesC", "Plain"};
    for (int i = 0; i < 3; ++i) {
        char p[256];
        snprintf(p, sizeof p, "{\"name\":\"%s\"}", names[i]);
        CHECK(run(doc, "sketch.create", p, NULL, 1) == 0);
        snprintf(p, sizeof p, "{\"sketch\":\"%s\",\"kind\":\"line\",\"points\":[[0,0],[0.01,0]]}",
                 names[i]);
        CHECK(run(doc, "sketch.add_entity", p, NULL, 1) == 0);
    }
    CHECK(run(doc, "sketch.constrain",
              "{\"sketch\":\"UsesB\",\"kind\":\"length\",\"of\":\"L1\",\"value\":\"b\"}", NULL,
              1) == 0);
    CHECK(run(doc, "sketch.constrain",
              "{\"sketch\":\"UsesC\",\"kind\":\"length\",\"of\":\"L1\",\"value\":\"2 * c\"}", NULL,
              1) == 0);
    /* a changes b, which UsesB uses: only UsesB is solved */
    cJSON *res = NULL;
    CHECK(run(doc, "variable.set", "{\"name\":\"a\",\"expression\":\"12 mm\"}", &res, 1) == 0);
    const cJSON *solved = get(res, "solved");
    CHECK(cJSON_GetArraySize(solved) == 1);
    CHECK(strcmp(getstr(cJSON_GetArrayItem(solved, 0), "sketch"), "UsesB") == 0);
    cJSON_Delete(res);
    CHECK_NEAR(getn(doc, "sketches/UsesB/constraints/D1/measured"), 0.017, 1e-12);
    /* c: only UsesC */
    CHECK(run(doc, "variable.set", "{\"name\":\"c\",\"expression\":\"8 mm\"}", &res, 1) == 0);
    solved = get(res, "solved");
    CHECK(cJSON_GetArraySize(solved) == 1);
    CHECK(strcmp(getstr(cJSON_GetArrayItem(solved, 0), "sketch"), "UsesC") == 0);
    cJSON_Delete(res);
    /* the same value again: nothing is solved */
    CHECK(run(doc, "variable.set", "{\"name\":\"c\",\"expression\":\"0.008 m\"}", &res, 1) == 0);
    CHECK(get(res, "solved") == NULL);
    cJSON_Delete(res);
    /* a cycle is refused and named */
    char err[512] = "";
    cJSON *p = cJSON_Parse("{\"name\":\"a\",\"expression\":\"b\"}");
    cJSON *r = cJSON_CreateObject();
    CHECK(hem_operator_run(hem_operator_find("variable.set"), doc, p, r, err, sizeof err) != 0);
    CHECK(strstr(err, "cycle") != NULL);
    cJSON_Delete(p);
    cJSON_Delete(r);
    cJSON_Delete(doc);
}

/* ------------------------------------------------------------------ the loader */

static void expect_refused(const char *json, const char *fragment) {
    HemScene s;
    char err[512] = "";
    const int rc = hem_scene_parse_json(json, &s, err, sizeof err);
    if (rc == 0) {
        hem_scene_free(&s);
        fprintf(stderr, "  accepted: %.300s\n", json);
    } else if (!strstr(err, fragment)) {
        fprintf(stderr, "  refused with '%s', expected '%s'\n", err, fragment);
    }
    CHECK(rc != 0 && strstr(err, fragment) != NULL);
}

#define HEAD                                                                                       \
    "{\"schema_version\":3,\"name\":\"bad\",\"domain\":{\"min\":0,\"max\":0.1,\"cell\":0.01},"     \
    "\"time\":{\"steps\":10},"
#define ID1 "\"id\":\"0000000000000001\""
#define ID2 "\"id\":\"0000000000000002\""
#define ID3 "\"id\":\"0000000000000003\""
#define ID4 "\"id\":\"0000000000000004\""
#define ID5 "\"id\":\"0000000000000005\""

static void test_loader(void) {
    expect_refused(HEAD "\"variables\":{}}", "variables: must be a list");
    expect_refused(HEAD "\"variables\":[{\"name\":\"w\",\"expression\":\"1\"}]}", "'id'");
    expect_refused(HEAD "\"variables\":[{" ID1 ",\"name\":\"mm\",\"expression\":\"1\"}]}",
                   "not starting with a digit");
    expect_refused(HEAD "\"variables\":[{" ID1 ",\"name\":\"w\",\"expression\":\"1 +\"}]}",
                   "variables/w");
    expect_refused(HEAD "\"variables\":[{" ID1 ",\"name\":\"a\",\"expression\":\"b\"},{" ID2
                        ",\"name\":\"b\",\"expression\":\"a\"}]}",
                   "cycle");
    expect_refused(HEAD "\"variables\":[{" ID1 ",\"name\":\"w\",\"expression\":\"1\"},{" ID1
                        ",\"name\":\"v\",\"expression\":\"1\"}]}",
                   "used twice");
    expect_refused(HEAD "\"variables\":[{" ID1 ",\"name\":\"w\",\"expression\":\"1\"},{" ID2
                        ",\"name\":\"w\",\"expression\":\"2\"}]}",
                   "called 'w'");
    expect_refused(HEAD "\"variables\":[{" ID1 ",\"name\":\"w\",\"expression\":\"1\",\"unit\":"
                        "\"mm\"}]}",
                   "unknown key 'unit'");
    expect_refused(HEAD "\"datums\":[{" ID1 ",\"name\":\"D\",\"kind\":\"cone\"}]}",
                   "'kind' must be plane");
    expect_refused(HEAD "\"datums\":[{" ID1 ",\"name\":\"D\",\"kind\":\"axis\",\"method\":"
                        "\"offset\"}]}",
                   "'method' is one of");
    expect_refused(HEAD "\"datums\":[{" ID1 ",\"name\":\"D\",\"kind\":\"plane\",\"normal\":[0,0,"
                        "0]}]}",
                   "normal must not be zero");
    expect_refused(HEAD "\"datums\":[{" ID1 ",\"name\":\"D\",\"kind\":\"plane\",\"method\":"
                        "\"offset\",\"base\":\"0000000000000001\"}]}",
                   "itself");
    expect_refused(HEAD "\"datums\":[{" ID1 ",\"name\":\"D\",\"kind\":\"plane\",\"method\":"
                        "\"offset\",\"offset\":\"30 deg\"}]}",
                   "a length is needed");
    expect_refused(HEAD "\"datums\":[{" ID1 ",\"name\":\"D\",\"kind\":\"point\",\"frame\":"
                        "\"nowhere\"}]}",
                   "no frame 'nowhere'");
    expect_refused(HEAD "\"datums\":[{" ID1 ",\"name\":\"D\",\"kind\":\"plane\",\"method\":"
                        "\"three_points\",\"p1\":[0,0,0],\"p2\":[1,0,0],\"p3\":[2,0,0]}]}",
                   "one line");
    expect_refused(HEAD "\"sketches\":[{" ID1 ",\"name\":\"S\",\"plane\":\"XZ\"}]}", "'plane'");
    expect_refused(HEAD "\"datums\":[{" ID2
                        ",\"name\":\"A\",\"kind\":\"axis\"}],\"sketches\":[{" ID1
                        ",\"name\":\"S\",\"plane\":\"0000000000000002\"}]}",
                   "not a plane");
    expect_refused(HEAD "\"sketches\":[{" ID1 ",\"name\":\"S\",\"entities\":[{" ID2
                        ",\"name\":\"P\",\"kind\":\"blob\"}]}]}",
                   "unknown kind 'blob'");
    expect_refused(HEAD "\"sketches\":[{" ID1 ",\"name\":\"S\",\"entities\":[{" ID2
                        ",\"name\":\"P\",\"kind\":\"point\"}]}]}",
                   "needs 'at'");
    expect_refused(HEAD "\"sketches\":[{" ID1 ",\"name\":\"S\",\"entities\":[{" ID2
                        ",\"name\":\"P\",\"kind\":\"point\",\"at\":[0,0]},{" ID3
                        ",\"name\":\"L\",\"kind\":\"line\",\"points\":[\"0000000000000002\","
                        "\"0000000000000009\"]}]}]}",
                   "is not the id of a point");
    expect_refused(HEAD
                   "\"sketches\":[{" ID1 ",\"name\":\"S\",\"entities\":[{" ID2
                   ",\"name\":\"P\",\"kind\":\"point\",\"at\":[0,0]},{" ID3
                   ",\"name\":\"C\",\"kind\":\"circle\",\"points\":[\"0000000000000002\"]}]}]}",
                   "'radius'");
    expect_refused(HEAD "\"sketches\":[{" ID1 ",\"name\":\"S\",\"entities\":[{" ID2
                        ",\"name\":\"P\",\"kind\":\"point\",\"at\":[0,0]}],\"constraints\":[{" ID3
                        ",\"name\":\"K\",\"kind\":\"glue\",\"of\":[\"0000000000000002\"]}]}]}",
                   "unknown kind 'glue'");
    expect_refused(HEAD
                   "\"sketches\":[{" ID1 ",\"name\":\"S\",\"entities\":[{" ID2
                   ",\"name\":\"P\",\"kind\":\"point\",\"at\":[0,0]}],\"constraints\":[{" ID3
                   ",\"name\":\"K\",\"kind\":\"horizontal\",\"of\":[\"0000000000000002\"]}]}]}",
                   "needs a line");
    expect_refused(HEAD "\"sketches\":[{" ID1 ",\"name\":\"S\",\"entities\":[{" ID2
                        ",\"name\":\"P\",\"kind\":\"point\",\"at\":[0,0]},{" ID3
                        ",\"name\":\"Q\",\"kind\":\"point\",\"at\":[1,0]}],\"constraints\":[{" ID4
                        ",\"name\":\"D\",\"kind\":\"distance\",\"of\":[\"0000000000000002\","
                        "\"0000000000000003\"],\"value\":\"w\"}]}]}",
                   "w");
    expect_refused(HEAD "\"sketches\":[{" ID1 ",\"name\":\"S\",\"entities\":[{" ID2
                        ",\"name\":\"P\",\"kind\":\"point\",\"at\":[0,0]},{" ID3
                        ",\"name\":\"Q\",\"kind\":\"point\",\"at\":[1,0]}],\"constraints\":[{" ID4
                        ",\"name\":\"D\",\"kind\":\"distance\",\"of\":[\"0000000000000002\","
                        "\"0000000000000003\"]}]}]}",
                   "needs a 'value'");
    expect_refused(HEAD "\"sketches\":[{" ID1 ",\"name\":\"S\",\"entities\":[{" ID2
                        ",\"name\":\"P\",\"kind\":\"point\",\"at\":[0,0]},{" ID2
                        ",\"name\":\"Q\",\"kind\":\"point\",\"at\":[1,0]}]}]}",
                   "used twice");
    expect_refused(HEAD "\"sketches\":[{" ID1 ",\"name\":\"S\",\"entities\":[{" ID2
                        ",\"name\":\"P\",\"kind\":\"point\",\"at\":[0,0]},{" ID5
                        ",\"name\":\"P\",\"kind\":\"point\",\"at\":[1,0]}]}]}",
                   "called 'P'");
    /* and a good one loads */
    HemScene s;
    char err[256] = "";
    const char *good =
        HEAD "\"variables\":[{" ID1 ",\"name\":\"w\",\"expression\":\"1 m\"}],"
             "\"sketches\":[{" ID2 ",\"name\":\"S\",\"entities\":[{" ID3
             ",\"name\":\"P\",\"kind\":\"point\",\"at\":[0,0]},{" ID4
             ",\"name\":\"Q\",\"kind\":\"point\",\"at\":[1,0]}],\"constraints\":[{" ID5
             ",\"name\":\"D\",\"kind\":\"distance\",\"of\":[\"0000000000000003\","
             "\"0000000000000004\"],\"value\":\"w\"}]}]}";
    CHECK(hem_scene_parse_json(good, &s, err, sizeof err) == 0 || (printf("%s\n", err), 0));
    hem_scene_free(&s);
}

/* ------------------------------------------------------------------ versions and examples */

static int file_text(const char *path, char **out) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    *out = (char *)malloc((size_t)n + 1);
    const size_t got = *out ? fread(*out, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!*out || got != (size_t)n) {
        free(*out);
        return -1;
    }
    (*out)[n] = 0;
    return 0;
}

static void test_versions(const char *examples) {
    /* no design: version 1 stays 1 */
    HemScene s;
    char err[256] = "";
    CHECK(hem_scene_parse_json(k_base, &s, err, sizeof err) == 0);
    char *t = hem_scene_to_json(&s);
    cJSON *j = cJSON_Parse(t);
    CHECK(getn(j, "schema_version") == 1.0);
    cJSON_Delete(j);
    free(t);
    hem_scene_free(&s);
    /* with a sketch: version 3, and back to 1 without it */
    cJSON *doc = cJSON_Parse(k_base);
    CHECK(run(doc, "sketch.create", "{}", NULL, 1) == 0);
    char *c3 = canonical(doc, err, sizeof err);
    j = cJSON_Parse(c3);
    CHECK(getn(j, "schema_version") == 3.0);
    CHECK(get(j, "sketches/Sketch1/solve/status") != NULL);
    cJSON_Delete(j);
    free(c3);
    CHECK(run(doc, "sketch.remove", "{\"sketch\":\"Sketch1\"}", NULL, 1) == 0);
    cJSON_DeleteItemFromObjectCaseSensitive(doc, "sketches");
    char *c1 = canonical(doc, err, sizeof err);
    j = cJSON_Parse(c1);
    CHECK(getn(j, "schema_version") == 1.0);
    cJSON_Delete(j);
    free(c1);
    cJSON_Delete(doc);
    /* every example: written with its version, no design key, the same text twice */
    char names[64][256];
    int nn = 0;
#if defined(_WIN32)
    char pattern[1024];
    snprintf(pattern, sizeof pattern, "%s\\*.json", examples);
    WIN32_FIND_DATAA fd;
    HANDLE hf = FindFirstFileA(pattern, &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            snprintf(names[nn++], sizeof names[0], "%s", fd.cFileName);
        } while (nn < 64 && FindNextFileA(hf, &fd));
        FindClose(hf);
    }
#else
    DIR *d = opendir(examples);
    struct dirent *e;
    while (d && nn < 64 && (e = readdir(d)) != NULL) {
        const size_t len = strlen(e->d_name);
        if (len >= 6 && strcmp(e->d_name + len - 5, ".json") == 0) {
            snprintf(names[nn++], sizeof names[0], "%s", e->d_name);
        }
    }
    if (d) {
        closedir(d);
    }
#endif
    int count = 0;
    for (int k = 0; k < nn; ++k) {
        char path[1024];
        snprintf(path, sizeof path, "%.760s/%.255s", examples, names[k]);
        char *text = NULL;
        if (file_text(path, &text) != 0) {
            continue;
        }
        cJSON *orig = cJSON_Parse(text);
        HemScene a;
        if (hem_scene_parse_json(text, &a, err, sizeof err) == 0) {
            char *w1 = hem_scene_to_json(&a);
            HemScene b;
            CHECK(hem_scene_parse_json(w1, &b, err, sizeof err) == 0);
            char *w2 = hem_scene_to_json(&b);
            CHECK(w1 && w2 && strcmp(w1, w2) == 0);
            cJSON *wj = cJSON_Parse(w1);
            CHECK(getn(wj, "schema_version") == getn(orig, "schema_version"));
            for (int l = 0; l < HEM_DESIGN_LIST_COUNT; ++l) {
                CHECK(get(wj, hem_design_list(l)) == NULL);
            }
            cJSON_Delete(wj);
            free(w1);
            free(w2);
            hem_scene_free(&b);
            hem_scene_free(&a);
            ++count;
        }
        cJSON_Delete(orig);
        free(text);
    }
    printf("  %d examples written as before\n", count);
    CHECK(count >= 10);
}

/* ------------------------------------------------------------------ .hem */

static void test_project(const char *out_dir) {
    cJSON *doc = cJSON_Parse(k_base);
    for (int i = 0; i < 12; ++i) {
        CHECK(run(doc, k_steps[i].op, k_steps[i].params, NULL, 1) == 0);
    }
    char err[512] = "";
    char *scene = canonical(doc, err, sizeof err);
    CHECK(scene != NULL);
    HemProject p;
    hem_project_init(&p);
    p.scene = scene;
    char path[1024];
    snprintf(path, sizeof path, "%s/design.hem", out_dir);
    CHECK(hem_project_save(path, &p, err, sizeof err) == 0 || (printf("%s\n", err), 0));
    HemProject q;
    char warn[256] = "";
    CHECK(hem_project_load(path, &q, NULL, warn, sizeof warn, err, sizeof err) == 0);
    CHECK(q.scene && strcmp(q.scene, scene) == 0);
    HemScene s;
    CHECK(q.scene && hem_scene_parse_json(q.scene, &s, err, sizeof err) == 0);
    char *again = hem_scene_to_json(&s);
    CHECK(again && strcmp(again, scene) == 0);
    free(again);
    hem_scene_free(&s);
    hem_project_free(&q);
    hem_project_free(&p); /* frees scene */
    cJSON_Delete(doc);
}

/* ------------------------------------------------------------------ MCP */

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

/* Call a tool; the structured result (caller deletes), *ok whether it succeeded. */
static cJSON *call(McpServer *srv, Cap *c, const char *tool, const char *args, int *ok) {
    const int id = ++g_id;
    const size_t n = strlen(args) + 200;
    char *msg = (char *)malloc(n);
    snprintf(msg, n,
             "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/call\",\"params\":{\"name\":\"%s\","
             "\"arguments\":%s}}",
             id, tool, args);
    mcp_server_handle(srv, msg, &c->ch);
    free(msg);
    cJSON *found = NULL;
    const double end = hem_clock_seconds() + 300.0;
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
    if (!*ok) {
        char *t = cJSON_PrintUnformatted(found);
        fprintf(stderr, "  %s failed: %.600s\n", tool, t ? t : "");
        free(t);
    }
    cJSON *data = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(res, "structuredContent"), 1);
    cJSON_Delete(found);
    return data;
}

static void test_mcp(McpServer *srv, Cap *c) {
    int ok = 0;
    char args[1024];
    snprintf(args, sizeof args, "{\"id\":\"d\",\"json\":%s}", k_base);
    cJSON_Delete(call(srv, c, "scene_open", args, &ok));
    CHECK(ok);
    /* a whole sketch in one batch: one undo step */
    const char *batch =
        "{\"scene\":\"d\",\"label\":\"Bracket\",\"calls\":["
        "{\"op\":\"variable.set\",\"params\":{\"name\":\"w\",\"expression\":\"30 mm\"}},"
        "{\"op\":\"sketch.create\",\"params\":{\"name\":\"Bracket\"}},"
        "{\"op\":\"sketch.add_rectangle\",\"params\":{\"sketch\":\"Bracket\",\"corner\":[0,0],"
        "\"opposite\":[0.03,0.02]}},"
        "{\"op\":\"sketch.constrain\",\"params\":{\"sketch\":\"Bracket\",\"kind\":\"fix\","
        "\"of\":\"P1\"}},"
        "{\"op\":\"sketch.constrain\",\"params\":{\"sketch\":\"Bracket\",\"kind\":\"length\","
        "\"of\":\"L1\",\"value\":\"w\"}},"
        "{\"op\":\"sketch.constrain\",\"params\":{\"sketch\":\"Bracket\",\"kind\":\"length\","
        "\"of\":\"L2\",\"value\":\"w * 2 / 3\"}}]}";
    cJSON *r = call(srv, c, "batch", batch, &ok);
    CHECK(ok);
    CHECK(getn(r, "operations") == 6.0);
    cJSON_Delete(r);
    r = call(srv, c, "history", "{\"scene\":\"d\"}", &ok);
    CHECK(ok && cJSON_GetArraySize(get(r, "history/steps")) == 1);
    cJSON_Delete(r);
    /* sketch_get: the sketch, its report and its curves */
    r = call(srv, c, "sketch_get", "{\"scene\":\"d\",\"sketch\":\"Bracket\"}", &ok);
    CHECK(ok);
    CHECK(strcmp(getstr(r, "solve/status"), "well") == 0);
    CHECK(getn(r, "solve/dof") == 0.0);
    CHECK(cJSON_GetArraySize(get(r, "curves/curves")) == 4);
    CHECK(cJSON_GetArraySize(get(r, "curves/points")) == 4);
    CHECK(strcmp(getstr(r, "sketch/name"), "Bracket") == 0);
    CHECK(cJSON_GetArraySize(get(r, "constraints")) == 7);
    CHECK(strcmp(getstr(r, "constraints/D2/text"), "20 mm") == 0);
    cJSON_Delete(r);
    r = call(srv, c, "sketch_get", "{\"scene\":\"d\",\"sketch\":\"Nope\"}", &ok);
    CHECK(!ok);
    cJSON_Delete(r);
    /* design_get */
    r = call(srv, c, "design_get", "{\"scene\":\"d\"}", &ok);
    CHECK(ok);
    CHECK_NEAR(getn(r, "variables/0/value"), 0.03, 1e-15);
    CHECK(strcmp(getstr(r, "variables/0/text"), "30 mm") == 0);
    CHECK(strcmp(getstr(r, "sketches/0/status"), "well") == 0);
    cJSON_Delete(r);
    /* undo takes the whole sketch away */
    cJSON_Delete(call(srv, c, "undo", "{\"scene\":\"d\"}", &ok));
    CHECK(ok);
    r = call(srv, c, "design_get", "{\"scene\":\"d\"}", &ok);
    CHECK(ok && cJSON_GetArraySize(get(r, "sketches")) == 0);
    cJSON_Delete(r);
}

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : ".";
    const char *examples = argc > 2 ? argv[2] : "examples";
    RUN_TEST(test_operators_undo);
    RUN_TEST(test_rectangle);
    RUN_TEST(test_edit_ops);
    RUN_TEST(test_variable_scope);
    RUN_TEST(test_loader);
    {
        const int before = hem_test_failures;
        test_versions(examples);
        printf("[%s] test_versions\n", hem_test_failures == before ? " OK " : "FAIL");
    }
    {
        const int before = hem_test_failures;
        test_project(out);
        printf("[%s] test_project\n", hem_test_failures == before ? " OK " : "FAIL");
    }
    Cap c;
    memset(&c, 0, sizeof c);
    c.ch.send = cap_send;
    hem_mutex_init(&c.lock);
    hem_cond_init(&c.cond);
    c.msgs = cJSON_CreateArray();
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = out;
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    CHECK(srv != NULL);
    if (srv) {
        const int before = hem_test_failures;
        test_mcp(srv, &c);
        printf("[%s] test_mcp\n", hem_test_failures == before ? " OK " : "FAIL");
        mcp_server_destroy(srv);
    }
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    return TEST_EXIT();
}
