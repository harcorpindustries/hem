/*
 * Cross-domain integration: one entity with a shape, a material with physical properties and a
 * physics aspect, edited only through document operators and the document history, with the
 * scene loader and the world re-validating after every step:
 *
 *   attach physics (region follows the object, two modules, a coupling)  -> world builds
 *   move the shape                                                       -> the region follows
 *   undo / redo / undo                                                   -> the region follows
 *   remove the object with the generic list operator                     -> loader refuses
 *   rename and remove it with the entity operators                       -> no dangling refs
 *   undo everything                                                      -> the first document
 *
 * and the shared time axis (simulation time to playback time and back).
 */
#include "hem_test.h"

#include "doc/doc.h"
#include "hem/hem.h"
#include "hem/world.h"
#include "world/modules.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *k_doc =
    "{\"schema_version\":2,\"name\":\"plate\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.05},"
    "\"time\":{\"steps\":10},"
    "\"materials\":[{\"name\":\"al\",\"eps_r\":1,\"thermal\":{\"density\":2700,\"conductivity\":"
    "237,"
    "\"heat_capacity\":900}}],"
    "\"objects\":[{\"name\":\"plate\",\"type\":\"box\",\"material\":\"al\","
    "\"min\":[0.2,0.2,0.4],\"max\":[0.6,0.4,0.5]}],"
    "\"world\":{\"end_time\":1,\"window\":0.1,\"playback_rate\":1000,\"time_offset\":2}}";

/* Run one operator; 0 on success. */
static int op(cJSON *doc, const char *name, const char *params) {
    cJSON *p = cJSON_Parse(params), *res = cJSON_CreateObject();
    char err[256] = "";
    const int rc = hem_operator_run(hem_operator_find(name), doc, p, res, err, sizeof err);
    if (rc != 0) {
        printf("  %s: %s\n", name, err);
    }
    cJSON_Delete(p);
    cJSON_Delete(res);
    return rc;
}

/* Load the document as a scene and build its world. Returns the cells along x of region 0
 * (0 when there is no physics to build a world from, -1 when the scene or the world is
 * refused). */
static int world_cells_x(const cJSON *doc) {
    char *text = cJSON_PrintUnformatted(doc);
    HemScene s; /* the parser initialises it, and frees it when it refuses the text */
    char err[256] = "";
    int out = -1;
    if (text && hem_scene_parse_json(text, &s, err, sizeof err) == 0) {
        HemWorld *w = NULL;
        if (!s.world || s.world->n_physics == 0) {
            out = 0; /* nothing to simulate yet: the scene alone is valid */
        } else {
            w = hem_world_from_scene(&s, err, sizeof err);
        }
        if (w) {
            const HemGridSpec *g = hem_world_region_grid(w, 0);
            out = g ? (int)g->n[0] : 0;
            hem_world_destroy(w);
        }
        hem_scene_free(&s);
    }
    if (out < 0) {
        printf("  refused: %s\n", err);
    }
    free(text);
    return out;
}

/* One undoable step: the operators in `ops` (name, params pairs) as one transaction. */
static int step(HemDocHistory *h, cJSON *doc, const char *label, const char *const *ops,
                int n_ops) {
    cJSON *before = cJSON_Duplicate(doc, 1);
    int rc = 0;
    for (int i = 0; rc == 0 && i < n_ops; ++i) {
        rc = op(doc, ops[2 * i], ops[2 * i + 1]);
    }
    if (rc == 0) {
        hem_doc_history_record(h, label, before, doc);
    }
    cJSON_Delete(before);
    return rc;
}

static cJSON *undo(HemDocHistory *h, cJSON *doc) {
    cJSON *out = hem_json_merge(doc, hem_doc_history_undo_patch(h, NULL));
    hem_doc_history_moved(h, 1);
    return out;
}

static cJSON *redo(HemDocHistory *h, cJSON *doc) {
    cJSON *out = hem_json_merge(doc, hem_doc_history_redo_patch(h, NULL));
    hem_doc_history_moved(h, 0);
    return out;
}

static int count(const cJSON *o, const char *key) {
    return cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(o, key));
}

static void test_entity_round_trip(void) {
    cJSON *doc = cJSON_Parse(k_doc), *first = cJSON_Duplicate(doc, 1);
    HemDocHistory *h = hem_doc_history_new(16);
    CHECK(world_cells_x(doc) == 0); /* a world with no region yet */

    /* 1. give the plate a physics aspect: a region on its bounds, a heat source and a heat
     *    store on it, coupled */
    static const char k_attach[] =
        "{\"entity\":\"plate\",\"cell\":0.05,\"modules\":[{\"name\":\"q\",\"kind\":\"source\"},"
        "{\"name\":\"heat\",\"kind\":\"relaxation\",\"tau\":0.5}]}";
    static const char k_couple[] =
        "{\"list\":\"couplings\",\"item\":{\"from\":\"q.q\",\"to\":\"heat.source\"}}";
    const char *const attach[] = {"entity.physics.attach", k_attach, "item.add", k_couple};
    CHECK(step(h, doc, "attach", attach, 2) == 0);
    CHECK(world_cells_x(doc) == 8); /* 0.4 m / 0.05 m */
    cJSON *e = hem_doc_entity(doc, "plate");
    CHECK(e != NULL);
    const cJSON *phys = cJSON_GetObjectItemCaseSensitive(e, "physics");
    CHECK(cJSON_GetArraySize(phys) == 1);
    CHECK(count(cJSON_GetArrayItem(phys, 0), "modules") == 2);
    CHECK(count(e, "couplings") == 1);
    const cJSON *mat = cJSON_GetObjectItemCaseSensitive(e, "material");
    CHECK(mat && count(mat, "physics") == 1); /* thermal */
    cJSON_Delete(e);
    cJSON *attached = cJSON_Duplicate(doc, 1);

    /* 2. a geometry edit: the region follows the object (one graph) */
    const char *const move[] = {
        "item.update",
        "{\"list\":\"objects\",\"name\":\"plate\",\"patch\":{\"max\":[0.8,0.4,0.5]}}"};
    CHECK(step(h, doc, "stretch", move, 1) == 0);
    CHECK(world_cells_x(doc) == 12);

    /* 3. undo, redo, undo: the world re-validates each time and follows */
    doc = undo(h, doc);
    CHECK(cJSON_Compare(doc, attached, 1));
    CHECK(world_cells_x(doc) == 8);
    doc = redo(h, doc);
    CHECK(world_cells_x(doc) == 12);
    doc = undo(h, doc);
    CHECK(world_cells_x(doc) == 8);

    /* 4. removing the object with the generic list operator leaves the region's reference
     *    dangling: the operator runs, the loader refuses the document */
    cJSON *bad = cJSON_Duplicate(doc, 1);
    CHECK(op(bad, "item.remove", "{\"list\":\"objects\",\"name\":\"plate\"}") == 0);
    CHECK(world_cells_x(bad) == -1);
    cJSON_Delete(bad);

    /* 5. the entity operators follow the references */
    const char *const rename[] = {"entity.rename", "{\"entity\":\"plate\",\"new_name\":\"base\"}"};
    CHECK(step(h, doc, "rename", rename, 1) == 0);
    CHECK(world_cells_x(doc) == 8);
    CHECK(hem_doc_entity(doc, "plate") == NULL);
    e = hem_doc_entity(doc, "base");
    CHECK(e && count(e, "physics") == 1);
    cJSON_Delete(e);

    const char *const rm[] = {"entity.remove", "{\"entity\":\"base\"}"};
    CHECK(step(h, doc, "remove", rm, 1) == 0);
    CHECK(count(doc, "objects") == 0 && count(doc, "regions") == 0 && count(doc, "physics") == 0 &&
          count(doc, "couplings") == 0);
    CHECK(world_cells_x(doc) == 0);

    /* 6. a failing operator changes nothing */
    cJSON *snap = cJSON_Duplicate(doc, 1);
    CHECK(op(doc, "entity.physics.attach", "{\"entity\":\"ghost\",\"cell\":0.1}") != 0);
    CHECK(cJSON_Compare(doc, snap, 1));
    cJSON_Delete(snap);

    /* 7. undo everything: back to the first document */
    while (hem_doc_history_can_undo(h)) {
        doc = undo(h, doc);
        CHECK(world_cells_x(doc) >= 0);
    }
    CHECK(cJSON_Compare(doc, first, 1));

    cJSON_Delete(attached);
    cJSON_Delete(first);
    cJSON_Delete(doc);
    hem_doc_history_free(h);
}

static void test_detach_keeps_others(void) {
    cJSON *doc = cJSON_Parse(k_doc);
    cJSON *objs = cJSON_GetObjectItemCaseSensitive(doc, "objects");
    cJSON_AddItemToArray(objs, cJSON_Parse("{\"name\":\"rod\",\"type\":\"box\",\"material\":\"al\","
                                           "\"min\":[0.1,0.1,0.1],\"max\":[0.3,0.2,0.2]}"));
    CHECK(op(doc, "entity.physics.attach",
             "{\"entity\":\"plate\",\"cell\":0.05,\"modules\":[{\"name\":\"heat\","
             "\"kind\":\"relaxation\"}]}") == 0);
    CHECK(op(doc, "entity.physics.attach",
             "{\"entity\":\"rod\",\"cell\":0.05,\"modules\":[{\"name\":\"q\",\"kind\":"
             "\"source\"}]}") == 0);
    CHECK(op(doc, "item.add",
             "{\"list\":\"couplings\",\"item\":{\"from\":\"q.q\",\"to\":\"heat.source\"}}") == 0);
    CHECK(world_cells_x(doc) == 8);
    /* a region taken by another entity is not reused */
    CHECK(op(doc, "entity.physics.attach", "{\"entity\":\"rod\",\"region\":\"plate\"}") != 0);
    /* detaching the plate drops its module and the coupling into it, and keeps the rod's
     * source, which needs no input */
    CHECK(op(doc, "entity.physics.detach", "{\"entity\":\"plate\"}") == 0);
    CHECK(count(doc, "regions") == 1 && count(doc, "physics") == 1 && count(doc, "couplings") == 0);
    CHECK(world_cells_x(doc) == 4); /* the rod: 0.2 m / 0.05 m */
    cJSON_Delete(doc);
}

static void test_time_axis(void) {
    HemWorldScene w;
    memset(&w, 0, sizeof w);
    CHECK(hem_world_playback_time(&w, 3.0) == 3.0); /* no mapping: the same clock */
    w.playback_rate = 1000.0;                       /* 1000 simulated s per playback s */
    w.time_offset = 2.0;
    CHECK(fabs(hem_world_playback_time(&w, 1000.0) - 3.0) < 1e-12);
    CHECK(fabs(hem_world_simulation_time(&w, hem_world_playback_time(&w, 0.37)) - 0.37) < 1e-9);
    /* the mapping is part of the document: it round-trips through the scene format */
    cJSON *doc = cJSON_Parse(k_doc);
    char *text = cJSON_PrintUnformatted(doc);
    HemScene s;
    char err[256] = "";
    CHECK(hem_scene_parse_json(text, &s, err, sizeof err) == 0);
    CHECK(s.world && s.world->playback_rate == 1000.0 && s.world->time_offset == 2.0);
    hem_scene_free(&s);
    free(text);
    cJSON_Delete(doc);
}

int main(void) {
    RUN_TEST(test_entity_round_trip);
    RUN_TEST(test_detach_keeps_others);
    RUN_TEST(test_time_axis);
    return TEST_EXIT();
}
