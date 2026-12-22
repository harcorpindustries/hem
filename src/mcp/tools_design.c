/*
 * Design tools (docs/mcp.md, "Design"): read a sketch with its solved geometry, solve report
 * and curves for display (sketch_get), and the design at a glance: variables with their values,
 * datums with their frames, the sketches and their state (design_get). Changes go through the
 * operators (op_call, batch: variable.*, datum.*, sketch.*), so the app and agents edit alike.
 */
#include "mcp/internal.h"

#include "cad/design.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *sget(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static cJSON *load_doc(McpCall *c, const cJSON *args, char id[64], McpResult *r) {
    char *json = mcp_scene_json(c->srv, mcp_arg_str(args, "scene"), id, r);
    if (!json) {
        return NULL;
    }
    cJSON *doc = cJSON_Parse(json);
    free(json);
    if (!doc) {
        mcp_fail(r, "stored scene is not valid JSON");
    }
    return doc;
}

static const char *name_of(const cJSON *list, const char *id) {
    const char *nm = sget(hem_design_find(list, id), "name");
    return nm ? nm : id;
}

/* The constraints with the names of what they hold and their values as people read them. */
static cJSON *constraint_rows(const cJSON *sk) {
    const cJSON *ents = cJSON_GetObjectItemCaseSensitive(sk, "entities");
    const cJSON *solve = cJSON_GetObjectItemCaseSensitive(sk, "solve");
    cJSON *rows = cJSON_CreateArray();
    const cJSON *k;
    cJSON_ArrayForEach(k, cJSON_GetObjectItemCaseSensitive(sk, "constraints")) {
        cJSON *row = cJSON_CreateObject();
        const char *id = sget(k, "id");
        cJSON_AddStringToObject(row, "id", id ? id : "");
        cJSON_AddStringToObject(row, "name", sget(k, "name") ? sget(k, "name") : "");
        cJSON_AddStringToObject(row, "kind", sget(k, "kind") ? sget(k, "kind") : "");
        cJSON *of = cJSON_AddArrayToObject(row, "of");
        const cJSON *ref;
        cJSON_ArrayForEach(ref, cJSON_GetObjectItemCaseSensitive(k, "of")) {
            if (cJSON_IsString(ref)) {
                cJSON_AddItemToArray(of, cJSON_CreateString(name_of(ents, ref->valuestring)));
            }
        }
        const int kind = hem_sketch_con_from_name(sget(k, "kind"));
        if (kind >= 0 && hem_design_con_is_dimension((HemSkCon)kind)) {
            const cJSON *m = cJSON_GetObjectItemCaseSensitive(k, "measured");
            const int driving = !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(k, "driving"));
            cJSON_AddBoolToObject(row, "driving", driving);
            if (sget(k, "value")) {
                cJSON_AddStringToObject(row, "value", sget(k, "value"));
            }
            if (cJSON_IsNumber(m)) {
                char text[64];
                hem_design_format(m->valuedouble, hem_design_con_qty((HemSkCon)kind), text,
                                  sizeof text);
                cJSON_AddNumberToObject(row, "measured", m->valuedouble);
                cJSON_AddStringToObject(row, "text", text);
            }
        }
        const char *lists[2] = {"redundant", "conflicting"};
        for (int l = 0; l < 2; ++l) {
            int hit = 0;
            const cJSON *x;
            cJSON_ArrayForEach(x, cJSON_GetObjectItemCaseSensitive(solve, lists[l])) {
                hit |= cJSON_IsString(x) && id && strcmp(x->valuestring, id) == 0;
            }
            cJSON_AddBoolToObject(row, lists[l], hit);
        }
        cJSON_AddItemToArray(rows, row);
    }
    return rows;
}

static int t_sketch_get(McpCall *c, const cJSON *args, McpResult *r) {
    const char *ref = mcp_arg_str(args, "sketch");
    char id[64];
    cJSON *doc = load_doc(c, args, id, r);
    if (!doc) {
        return -1;
    }
    const cJSON *sk = hem_design_find(cJSON_GetObjectItemCaseSensitive(doc, "sketches"), ref);
    if (!sk) {
        cJSON_Delete(doc);
        return mcp_fail(r, "no sketch '%s' in the scene (design_get lists them)", ref ? ref : "");
    }
    double tol = 1e-5;
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(args, "chord_tolerance");
    if (cJSON_IsNumber(t) && t->valuedouble > 0.0) {
        tol = t->valuedouble < 1e-9 ? 1e-9 : t->valuedouble;
    }
    cJSON_AddStringToObject(r->data, "scene", id);
    cJSON_AddItemToObject(r->data, "sketch", cJSON_Duplicate(sk, 1));
    const cJSON *solve = cJSON_GetObjectItemCaseSensitive(sk, "solve");
    cJSON_AddItemToObject(r->data, "solve", solve ? cJSON_Duplicate(solve, 1) : cJSON_CreateNull());
    cJSON_AddItemToObject(r->data, "constraints", constraint_rows(sk));
    cJSON *curves = hem_design_sketch_curves(doc, sk, tol);
    cJSON_AddItemToObject(r->data, "curves", curves ? curves : cJSON_CreateNull());
    cJSON_Delete(doc);
    return 0;
}

static int t_design_get(McpCall *c, const cJSON *args, McpResult *r) {
    char id[64];
    cJSON *doc = load_doc(c, args, id, r);
    if (!doc) {
        return -1;
    }
    cJSON_AddStringToObject(r->data, "scene", id);
    HemDesignVars vars;
    char err[512] = "";
    const int have = hem_design_vars(doc, &vars, err, sizeof err) == 0;
    cJSON *va = cJSON_AddArrayToObject(r->data, "variables");
    int i = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(doc, "variables")) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", sget(it, "id") ? sget(it, "id") : "");
        cJSON_AddStringToObject(o, "name", sget(it, "name") ? sget(it, "name") : "");
        cJSON_AddStringToObject(o, "expression",
                                sget(it, "expression") ? sget(it, "expression") : "");
        if (sget(it, "description")) {
            cJSON_AddStringToObject(o, "description", sget(it, "description"));
        }
        if (have && i < vars.n && vars.v[i].ok) {
            const HemQuantity *q = &vars.v[i].value;
            char dim[64], text[64];
            cJSON_AddNumberToObject(o, "value", q->value);
            cJSON_AddStringToObject(o, "quantity", hem_dim_name(q->dim, dim, sizeof dim));
            const int len = q->dim[0] == 1 && q->dim[1] == 0,
                      ang = q->dim[0] == 0 && q->dim[1] == 1;
            const int plain = q->dim[0] == 0 && q->dim[1] == 0;
            if (len || ang || plain) {
                hem_design_format(q->value,
                                  len   ? HEM_QTY_LENGTH
                                  : ang ? HEM_QTY_ANGLE
                                        : HEM_QTY_NUMBER,
                                  text, sizeof text);
            } else {
                hem_quantity_format(q, text, sizeof text);
            }
            cJSON_AddStringToObject(o, "text", text);
        } else {
            cJSON_AddStringToObject(o, "error",
                                    have && i < vars.n ? vars.v[i].error : (err[0] ? err : "?"));
        }
        cJSON_AddItemToArray(va, o);
        ++i;
    }
    if (have) {
        hem_design_vars_free(&vars);
    }
    cJSON *da = cJSON_AddArrayToObject(r->data, "datums");
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(doc, "datums")) {
        cJSON *o = cJSON_Duplicate(it, 1);
        const char *kind = sget(it, "kind");
        if (kind && (strcmp(kind, "plane") == 0 || strcmp(kind, "csys") == 0)) {
            double org[3], x[3], y[3], z[3];
            char msg[256];
            if (hem_design_plane(doc, sget(it, "id"), org, x, y, z, msg, sizeof msg) == 0) {
                cJSON *f = cJSON_AddObjectToObject(o, "placed");
                cJSON_AddItemToObject(f, "origin", cJSON_CreateDoubleArray(org, 3));
                cJSON_AddItemToObject(f, "x_axis", cJSON_CreateDoubleArray(x, 3));
                cJSON_AddItemToObject(f, "y_axis", cJSON_CreateDoubleArray(y, 3));
                cJSON_AddItemToObject(f, "normal", cJSON_CreateDoubleArray(z, 3));
            }
        }
        cJSON_AddItemToArray(da, o);
    }
    cJSON *sa = cJSON_AddArrayToObject(r->data, "sketches");
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(doc, "sketches")) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", sget(it, "id") ? sget(it, "id") : "");
        cJSON_AddStringToObject(o, "name", sget(it, "name") ? sget(it, "name") : "");
        const char *plane = sget(it, "plane") ? sget(it, "plane") : "XY";
        cJSON_AddStringToObject(o, "plane", plane);
        cJSON_AddStringToObject(o, "plane_name",
                                name_of(cJSON_GetObjectItemCaseSensitive(doc, "datums"), plane));
        cJSON_AddNumberToObject(
            o, "entities", cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(it, "entities")));
        cJSON_AddNumberToObject(
            o, "constraints",
            cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(it, "constraints")));
        const cJSON *solve = cJSON_GetObjectItemCaseSensitive(it, "solve");
        cJSON_AddStringToObject(o, "status", sget(solve, "status") ? sget(solve, "status") : "");
        const cJSON *dof = cJSON_GetObjectItemCaseSensitive(solve, "dof");
        cJSON_AddNumberToObject(o, "dof", cJSON_IsNumber(dof) ? dof->valuedouble : 0.0);
        cJSON_AddItemToArray(sa, o);
    }
    cJSON_Delete(doc);
    return 0;
}

#define SCENE_P "'scene':{'type':'string','description':'Scene id (default: the most recent)'}"

const McpTool mcp_tools_design[] = {
    {"sketch_get", "Get sketch",
     "One sketch of the design: its JSON (entities, constraints, plane), the solver's report "
     "(status well / under / over_redundant / over_conflicting / failed, degrees of freedom, "
     "redundant and conflicting constraints, free entities), each constraint with the names of "
     "what it holds and a dimension's value as text, and the curves tessellated for display "
     "(in the plane and in world coordinates). Edit it with op_call / batch: sketch.add_entity, "
     "sketch.constrain, sketch.set_dimension, sketch.drag, ...",
     "{'type':'object','properties':{" SCENE_P ",'sketch':{'type':'string','description':"
     "'Name or id'},'chord_tolerance':{'type':'number','description':'Largest distance of a "
     "tessellated chord from its curve, m (default 1e-5)'}},'required':['sketch']}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_sketch_get},
    {"design_get", "Get design",
     "The design sections at a glance: variables with their values and units, datums with the "
     "frames they place, and every sketch with its plane, size, status and degrees of freedom.",
     "{'type':'object','properties':{" SCENE_P "}}", MCP_READ_ONLY | MCP_IDEMPOTENT, t_design_get},
};

const int mcp_tools_design_count = (int)(sizeof mcp_tools_design / sizeof mcp_tools_design[0]);
