/*
 * Generic document tools: the operators (doc/doc.h) by name, any property by its path, atomic
 * batches of operators, and undo / redo. Every scene edit of every tool is an operator and an
 * undo step, so the app, scripts and agents share one set of actions and one history.
 */
#include "mcp/internal.h"

#include "doc/doc.h"
#include "doc/feature.h"
#include "doc/tools.h"
#include "schema/options.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *scene_of(const cJSON *args) {
    return mcp_arg_str(args, "scene");
}

/* The custom features of a scene's document (doc/feature.h) as op_list entries. */
static void list_features(McpCall *c, const cJSON *args, cJSON *arr, const HemSelection *sel) {
    char id[64];
    McpResult quiet;
    memset(&quiet, 0, sizeof quiet);
    quiet.data = cJSON_CreateObject();
    char *json = mcp_scene_json(c->srv, scene_of(args), id, &quiet);
    cJSON_Delete(quiet.data);
    cJSON *doc = json ? cJSON_Parse(json) : NULL;
    free(json);
    const cJSON *t;
    cJSON_ArrayForEach(t, cJSON_GetObjectItemCaseSensitive(doc, "feature_types")) {
        HemOperator buf;
        const HemOperator *op = hem_feature_operator(
            doc, cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(t, "name")), &buf);
        char err[256];
        HemOptionSet *set = op ? hem_feature_type_options(t, err, sizeof err) : NULL;
        if (!set) {
            continue;
        }
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", op->name);
        cJSON_AddStringToObject(o, "title", op->title);
        cJSON_AddStringToObject(o, "description", op->description);
        cJSON_AddStringToObject(o, "capability", hem_operator_capability(op));
        cJSON_AddStringToObject(o, "category", hem_operator_category(op));
        cJSON_AddStringToObject(o, "label", hem_operator_label(op));
        cJSON_AddStringToObject(o, "scene", id);
        cJSON_AddBoolToObject(o, "custom", 1);
        if (sel) {
            cJSON_AddBoolToObject(o, "relevant", sel->count == 0);
        }
        cJSON_AddItemToObject(o, "params", hem_option_set_json_schema(set));
        hem_option_set_free(set);
        cJSON_AddItemToArray(arr, o);
    }
    cJSON_Delete(doc);
}

static int t_op_list(McpCall *c, const cJSON *args, McpResult *r) {
    /* an optional selection: each operator then says whether it belongs with it (the app's
     * Tools tab lists the relevant ones) */
    const cJSON *sel = cJSON_GetObjectItemCaseSensitive(args, "selection");
    const char *paths[64];
    HemSelection selection = {paths, 0};
    const cJSON *it;
    cJSON_ArrayForEach(it, sel) {
        if (cJSON_IsString(it) && selection.count < 64) {
            paths[selection.count++] = it->valuestring;
        }
    }
    cJSON *arr = cJSON_AddArrayToObject(r->data, "operators");
    for (int i = 0; i < hem_operator_count(); ++i) {
        const HemOperator *op = hem_operator_at(i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", op->name);
        cJSON_AddStringToObject(o, "title", op->title);
        cJSON_AddStringToObject(o, "description", op->description);
        cJSON_AddStringToObject(o, "capability", hem_operator_capability(op));
        cJSON_AddStringToObject(o, "category", hem_operator_category(op));
        cJSON_AddStringToObject(o, "label", hem_operator_label(op));
        if (hem_operator_shortcut(op)[0]) {
            cJSON_AddStringToObject(o, "shortcut", hem_operator_shortcut(op));
        }
        if (hem_operator_flags(op) & HEM_OPF_INTERNAL) {
            cJSON_AddBoolToObject(o, "internal", 1);
        }
        if (sel) {
            cJSON_AddBoolToObject(o, "relevant", hem_operator_relevant(op, &selection, NULL));
        }
        /* the selection kinds it applies to ("none": with nothing selected) */
        cJSON *kinds = cJSON_AddArrayToObject(o, "applies_to");
        if (hem_operator_applies(op, "none")) {
            cJSON_AddItemToArray(kinds, cJSON_CreateString("none"));
        }
        for (int k = 0; k < hem_selection_kind_count(); ++k) {
            const char *id = hem_selection_kind_at(k)->id;
            if (hem_operator_applies(op, id)) {
                cJSON_AddItemToArray(kinds, cJSON_CreateString(id));
            }
        }
        const HemOptionSet *set = hem_option_set_find(op->params);
        if (set) {
            cJSON_AddItemToObject(o, "params", hem_option_set_json_schema(set));
        }
        cJSON_AddItemToArray(arr, o);
    }
    list_features(c, args, arr, sel ? &selection : NULL);
    if (sel) {
        /* the Tools tab's first section for this selection */
        char title[96];
        hem_selection_title(&selection, NULL, title, sizeof title);
        cJSON *s = cJSON_AddObjectToObject(r->data, "selection");
        cJSON_AddStringToObject(s, "kind", hem_selection_kind_id(&selection, NULL));
        cJSON_AddStringToObject(s, "title", title);
    }
    cJSON *kinds = cJSON_AddArrayToObject(r->data, "selection_kinds");
    for (int i = 0; i < hem_selection_kind_count(); ++i) {
        const HemSelectionKind *k = hem_selection_kind_at(i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", k->id);
        cJSON_AddStringToObject(o, "capability", k->capability);
        cJSON_AddStringToObject(o, "one", k->one);
        cJSON_AddStringToObject(o, "many", k->many);
        cJSON_AddItemToArray(kinds, o);
    }
    cJSON *caps = cJSON_AddArrayToObject(r->data, "capabilities");
    for (int i = 0; i < hem_capability_count(); ++i) {
        const HemCapability *cap = hem_capability_at(i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", cap->id);
        cJSON_AddStringToObject(o, "title", cap->title);
        cJSON_AddStringToObject(o, "description", cap->description);
        cJSON_AddItemToArray(caps, o);
    }
    return 0;
}

/* Apply calls [{op, params}] to the scene as one transaction: all or nothing, one undo step. */
int mcp_run_ops(McpCall *c, const char *scene, const cJSON *calls, const char *label,
                McpResult *r) {
    if (!cJSON_IsArray(calls) || cJSON_GetArraySize(calls) == 0) {
        return mcp_fail(r, "calls must be a list of {op, params}");
    }
    char cur[64], id[64];
    char *json = mcp_scene_json(c->srv, scene, cur, r);
    if (!json) {
        return -1;
    }
    cJSON *doc = cJSON_Parse(json);
    free(json);
    if (!doc) {
        return mcp_fail(r, "stored scene is not valid JSON");
    }
    cJSON *before = cJSON_Duplicate(doc, 1);
    cJSON *results = cJSON_CreateArray();
    char named[96];
    int i = 0, rc = 0;
    const cJSON *call;
    cJSON_ArrayForEach(call, calls) {
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(call, "op");
        HemOperator custom;
        const HemOperator *op =
            cJSON_IsString(name) ? hem_operator_find_doc(doc, name->valuestring, &custom) : NULL;
        if (!op) {
            rc = mcp_fail(r, "call %d: no operator '%s' (op_list lists them); nothing was changed",
                          i, cJSON_IsString(name) ? name->valuestring : "");
            break;
        }
        cJSON *res = cJSON_CreateObject();
        char err[1024] = "";
        if (!label) { /* the first call's undo label (a custom feature's title) */
            snprintf(named, sizeof named, "%s", hem_operator_label(op));
            label = named;
        }
        /* the project's capabilities as they are now (an earlier call may have turned one on):
         * an operator of one that is off is refused, naming it */
        HemCapabilitySet caps;
        hem_capabilities_get(doc, &caps);
        const HemOpContext ctx = hem_capabilities_context(&caps);
        if (hem_operator_run_ctx(op, doc, cJSON_GetObjectItemCaseSensitive(call, "params"), res,
                                 &ctx, err, sizeof err) != 0) {
            cJSON_Delete(res);
            rc = mcp_fail(r, "call %d (%s): %s; nothing was changed", i, op->name, err);
            break;
        }
        cJSON_AddItemToArray(results, res);
        ++i;
    }
    cJSON *out = NULL;
    if (rc == 0) {
        out = mcp_scene_commit(c->srv, cur, doc, before, label, calls, id, r);
        if (!out) {
            /* the loader refused the result: the stored scene is unchanged */
            char msg[sizeof r->error];
            snprintf(msg, sizeof msg, "%s", r->error);
            r->is_error = 0;
            rc = mcp_fail(r, "%s; nothing was changed", msg);
        }
    }
    if (rc == 0) {
        cJSON_AddStringToObject(r->data, "scene", id);
        cJSON_AddNumberToObject(r->data, "operations", i);
        cJSON_AddItemToObject(r->data, "results", results);
        results = NULL;
        cJSON *hist = mcp_scene_history(c->srv, id);
        if (hist) {
            cJSON_AddItemToObject(r->data, "history", hist);
        }
    }
    cJSON_Delete(results);
    cJSON_Delete(out);
    cJSON_Delete(before);
    cJSON_Delete(doc);
    return rc;
}

static int t_op_call(McpCall *c, const cJSON *args, McpResult *r) {
    const char *op = mcp_arg_str(args, "op");
    if (!op) {
        return mcp_fail(r, "give the operator's name (op_list lists them)");
    }
    cJSON *calls = cJSON_CreateArray();
    cJSON *one = cJSON_CreateObject();
    cJSON_AddStringToObject(one, "op", op);
    const cJSON *params = cJSON_GetObjectItemCaseSensitive(args, "params");
    cJSON_AddItemToObject(one, "params",
                          params ? cJSON_Duplicate(params, 1) : cJSON_CreateObject());
    cJSON_AddItemToArray(calls, one);
    const HemOperator *found = hem_operator_find(op);
    const int rc =
        mcp_run_ops(c, scene_of(args), calls, found ? hem_operator_label(found) : NULL, r);
    cJSON_Delete(calls);
    return rc;
}

static int t_batch(McpCall *c, const cJSON *args, McpResult *r) {
    const char *label = mcp_arg_str(args, "label");
    const cJSON *calls = cJSON_GetObjectItemCaseSensitive(args, "calls");
    char named[96] = "";
    if (!label || !label[0]) {
        /* the first call's undo label, and how many more: "Add line and 2 more" */
        const cJSON *first = cJSON_GetArrayItem(calls, 0);
        const HemOperator *op =
            hem_operator_find(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(first, "op")));
        const int more = cJSON_GetArraySize(calls) - 1;
        if (op && more > 0) {
            snprintf(named, sizeof named, "%s and %d more", hem_operator_label(op), more);
        } else {
            snprintf(named, sizeof named, "%s", op ? hem_operator_label(op) : "Batch");
        }
        /* a single custom feature is named by its title (mcp_run_ops finds it in the scene) */
        label = op || more > 0 ? named : NULL;
    }
    return mcp_run_ops(c, scene_of(args), calls, label, r);
}

static int t_prop_get(McpCall *c, const cJSON *args, McpResult *r) {
    const char *path = mcp_arg_str(args, "path");
    char id[64];
    char *json = mcp_scene_json(c->srv, scene_of(args), id, r);
    if (!json) {
        return -1;
    }
    cJSON *doc = cJSON_Parse(json);
    free(json);
    const cJSON *v = doc ? hem_doc_get(doc, path ? path : "") : NULL;
    int rc = 0;
    if (!v) {
        rc = mcp_fail(r, "no property at '%s'", path ? path : "");
    } else {
        cJSON_AddStringToObject(r->data, "path", path ? path : "");
        cJSON_AddItemToObject(r->data, "value", cJSON_Duplicate(v, 1));
        const HemOptionSet *set = NULL;
        const HemOption *o = hem_doc_option(doc, path ? path : "", &set);
        if (o) {
            /* the option, as world_schema describes it */
            cJSON *sj = hem_option_set_json(set);
            const cJSON *it;
            cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(sj, "options")) {
                const cJSON *k = cJSON_GetObjectItemCaseSensitive(it, "key");
                if (cJSON_IsString(k) && strcmp(k->valuestring, o->key) == 0) {
                    cJSON_AddItemToObject(r->data, "option", cJSON_Duplicate(it, 1));
                }
            }
            cJSON_AddStringToObject(r->data, "option_set", set->id);
            cJSON_Delete(sj);
        }
    }
    cJSON_Delete(doc);
    return rc;
}

/* One object with all its aspects, or every object's when no name is given. */
static int t_entity_get(McpCall *c, const cJSON *args, McpResult *r) {
    const char *name = mcp_arg_str(args, "entity");
    char id[64];
    char *json = mcp_scene_json(c->srv, scene_of(args), id, r);
    if (!json) {
        return -1;
    }
    cJSON *doc = cJSON_Parse(json);
    free(json);
    int rc = 0;
    if (name) {
        cJSON *e = doc ? hem_doc_entity(doc, name) : NULL;
        if (!e) {
            rc = mcp_fail(r, "no object '%s' in the scene", name);
        } else {
            cJSON_AddItemToObject(r->data, "entity", e);
        }
    } else {
        cJSON *arr = cJSON_AddArrayToObject(r->data, "entities");
        const cJSON *objs = doc ? cJSON_GetObjectItemCaseSensitive(doc, "objects") : NULL;
        const cJSON *o;
        cJSON_ArrayForEach(o, objs) {
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive(o, "name");
            cJSON *e = cJSON_IsString(nm) ? hem_doc_entity(doc, nm->valuestring) : NULL;
            if (e) {
                cJSON_AddItemToArray(arr, e);
            }
        }
    }
    cJSON_AddStringToObject(r->data, "scene", id);
    cJSON_Delete(doc);
    return rc;
}

static int t_prop_set(McpCall *c, const cJSON *args, McpResult *r) {
    const char *path = mcp_arg_str(args, "path");
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(args, "value");
    cJSON *calls = cJSON_CreateArray();
    cJSON *one = cJSON_CreateObject();
    cJSON *params = cJSON_AddObjectToObject(one, "params");
    if (value && !cJSON_IsNull(value)) {
        cJSON_AddStringToObject(one, "op", "property.set");
        cJSON_AddItemToObject(params, "value", cJSON_Duplicate(value, 1));
    } else {
        cJSON_AddStringToObject(one, "op", "property.unset");
    }
    cJSON_AddStringToObject(params, "path", path ? path : "");
    cJSON_AddItemToArray(calls, one);
    const int rc = mcp_run_ops(c, scene_of(args), calls, "property", r);
    cJSON_Delete(calls);
    return rc;
}

static int steps_of(const cJSON *args, int *steps, McpResult *r) {
    double n = 1.0;
    if (mcp_arg_num(args, "steps", &n, r) < 0) {
        return -1;
    }
    *steps = mcp_clamp_int(n, 1, 1000000);
    return 0;
}

static int t_undo(McpCall *c, const cJSON *args, McpResult *r) {
    int steps = 1;
    return steps_of(args, &steps, r) != 0 ? -1 : mcp_scene_undo(c, scene_of(args), 1, steps, r);
}

static int t_redo(McpCall *c, const cJSON *args, McpResult *r) {
    int steps = 1;
    return steps_of(args, &steps, r) != 0 ? -1 : mcp_scene_undo(c, scene_of(args), 0, steps, r);
}

static int t_history(McpCall *c, const cJSON *args, McpResult *r) {
    char id[64];
    char *json = mcp_scene_json(c->srv, scene_of(args), id, r);
    if (!json) {
        return -1;
    }
    free(json);
    cJSON *h = mcp_scene_history(c->srv, id);
    cJSON_AddStringToObject(r->data, "scene", id);
    cJSON_AddItemToObject(r->data, "history", h ? h : cJSON_CreateObject());
    return 0;
}

/* The scene's capabilities: each with whether it is on, and whether the contents use it. */
static int t_capabilities_get(McpCall *c, const cJSON *args, McpResult *r) {
    char id[64];
    char *json = mcp_scene_json(c->srv, scene_of(args), id, r);
    if (!json) {
        return -1;
    }
    cJSON *doc = cJSON_Parse(json);
    free(json);
    if (!doc) {
        return mcp_fail(r, "stored scene is not valid JSON");
    }
    HemCapabilitySet set, used;
    hem_capabilities_get(doc, &set);
    hem_capabilities_used(doc, &used);
    cJSON_AddStringToObject(r->data, "scene", id);
    cJSON_AddBoolToObject(r->data, "chosen", set.chosen);
    cJSON *arr = cJSON_AddArrayToObject(r->data, "capabilities");
    for (int i = 0; i < hem_capability_count(); ++i) {
        const HemCapability *cap = hem_capability_at(i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", cap->id);
        cJSON_AddStringToObject(o, "title", cap->title);
        cJSON_AddStringToObject(o, "description", cap->description);
        cJSON_AddBoolToObject(o, "on", hem_capabilities_on(&set, cap->id));
        cJSON_AddBoolToObject(o, "used", hem_capabilities_on(&used, cap->id));
        cJSON_AddItemToArray(arr, o);
    }
    HemCapabilitySuggestion sg[16];
    const int ns = hem_capabilities_suggest(doc, sg, 16);
    cJSON *sa = cJSON_AddArrayToObject(r->data, "suggestions");
    for (int i = 0; i < ns && i < 16; ++i) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "capability", sg[i].capability);
        cJSON_AddStringToObject(o, "reason", sg[i].reason);
        cJSON_AddStringToObject(o, "key", sg[i].key);
        cJSON_AddItemToArray(sa, o);
    }
    cJSON *ta = cJSON_AddArrayToObject(r->data, "templates");
    for (int i = 0; i < hem_project_template_count(); ++i) {
        const HemProjectTemplate *t = hem_project_template_at(i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", t->id);
        cJSON_AddStringToObject(o, "title", t->title);
        cJSON_AddStringToObject(o, "description", t->description);
        cJSON_AddStringToObject(o, "capabilities", t->capabilities);
        cJSON_AddItemToArray(ta, o);
    }
    cJSON_Delete(doc);
    return 0;
}

#define SCENE_P "'scene':{'type':'string','description':'Scene id (default: the most recent)'}"

const McpTool mcp_tools_doc[] = {
    {"op_list", "List operators",
     "Every operator that changes a scene (the same actions the app and scripts use), with a "
     "JSON Schema of its parameters, its project capability (Modelling, a physics, ...), "
     "category, undo label, default shortcut and the selection kinds it applies to "
     "(applies_to; 'none' is nothing selected), the list of capabilities and of selection kinds. "
     "With selection (property paths, as prop_get takes), each operator also says whether it is "
     "relevant to that selection, and 'selection' gives its kind and title, as the app's Tools "
     "tab lists them. Call one with op_call, several at once with batch. The custom features a "
     "scene defines (its feature_types: operators with their own parameters and a node-graph "
     "body) are listed too, with custom true and their scene (scene: which one; default the most "
     "recent).",
     "{'type':'object','properties':{"
     "'scene':{'type':'string','description':'Scene id whose "
     "custom features to list (default: the most recent)'},"
     "'selection':{'type':'array','items':{'type':'string'}}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_op_list},
    {"capabilities_get", "Project capabilities",
     "The scene's project capabilities (Modelling, Electronics, each physics, World, ...): each "
     "with whether it is on and whether the scene's contents use it, and whether the scene names "
     "its set (chosen) or follows its contents. What is off leaves no trace in the app, and "
     "operators of it are refused. Turn one on or off with op_call project.capability.set "
     "{capability, on}: one undo step, the same as in the app. suggestions: what the design "
     "holds that a capability that is off would help with (reason, key); never acted on by "
     "itself: turn it on, or op_call project.capability.dismiss {key} (Not now). templates: "
     "kinds of project and their capabilities (op_call project.template.apply {template}).",
     "{'type':'object','properties':{" SCENE_P "}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_capabilities_get},
    {"op_call", "Call operator",
     "Run one operator on a scene: one undo step. The result is checked by the scene loader; "
     "when it is refused, nothing changes.",
     "{'type':'object','properties':{" SCENE_P ",'op':{'type':'string'},'params':{'type':"
     "'object'}},'required':['op']}",
     MCP_DESTRUCTIVE, t_op_call},
    {"batch", "Batch of operators",
     "Run several operators as one transaction: all of them or none (the first failure, or the "
     "loader refusing the result, leaves the scene as it was), recorded as one undo step.",
     "{'type':'object','properties':{" SCENE_P ",'calls':{'type':'array','items':{'type':"
     "'object','properties':{'op':{'type':'string'},'params':{'type':'object'}},'required':"
     "['op']}},'label':{'type':'string','description':'Name of the undo step'}},"
     "'required':['calls']}",
     MCP_DESTRUCTIVE, t_batch},
    {"prop_get", "Get property",
     "Any property of a scene by its path (segments separated by '/', list entries by index or "
     "name: materials/copper/thermal/conductivity, regions/0/cell, world/end_time), with its "
     "option (type, unit, range, flags) when the schema describes it.",
     "{'type':'object','properties':{" SCENE_P ",'path':{'type':'string'}},'required':['path']}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_prop_get},
    {"prop_set", "Set property",
     "Set any property by its path (null removes it), checked against its option when it has "
     "one and by the scene loader; one undo step.",
     "{'type':'object','properties':{" SCENE_P ",'path':{'type':'string'},'value':{}},"
     "'required':['path']}",
     MCP_DESTRUCTIVE, t_prop_set},
    {"entity_get", "Get entity",
     "An object with all its aspects in one place: shape, material and its physical property "
     "groups, placement, the physics regions attached to it with their modules, and the "
     "couplings that use them. Without 'entity', every object. Change aspects with the entity.* "
     "operators (op_call) or any other operator.",
     "{'type':'object','properties':{" SCENE_P ",'entity':{'type':'string'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_entity_get},
    {"undo", "Undo", "Undo the last steps of a scene's history (every edit tool makes one).",
     "{'type':'object','properties':{" SCENE_P ",'steps':{'type':'integer','minimum':1}}}",
     MCP_DESTRUCTIVE, t_undo},
    {"redo", "Redo", "Redo steps undone before (a new edit drops them).",
     "{'type':'object','properties':{" SCENE_P ",'steps':{'type':'integer','minimum':1}}}",
     MCP_DESTRUCTIVE, t_redo},
    {"history", "Undo history",
     "The steps of a scene's history and where it stands: each step's label (what Edit > Undo "
     "names), operator calls, site, time and size in bytes, the labels Undo and Redo would "
     "take, the bytes held against the budget (hem-mcp --max-history; the app's Settings > "
     "Projects) and how many old steps were folded away. One history for the app and MCP: on "
     "the app's scene these are the app's own steps.",
     "{'type':'object','properties':{" SCENE_P "}}", MCP_READ_ONLY | MCP_IDEMPOTENT, t_history},
};

const int mcp_tools_doc_count = (int)(sizeof mcp_tools_doc / sizeof mcp_tools_doc[0]);
