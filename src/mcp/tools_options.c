/*
 * The options_schema tool: every option set of the option schema (schema/options.h) — scene
 * items and settings, materials and their physical groups, the world model and the operators'
 * parameters — as JSON schema, with the labels, units, ranges and flags the app's editors use.
 */
#include "mcp/internal.h"

#include "doc/feature.h"
#include "schema/options.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* One option set as {id, title, location, json, bound, schema, options}. */
static cJSON *option_set_json(const HemOptionSet *set) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", set->id);
    cJSON_AddStringToObject(o, "title", set->title);
    cJSON_AddStringToObject(o, "location", set->location ? set->location : "");
    cJSON_AddStringToObject(o, "json", set->location ? set->location : ""); /* before 1.6 */
    cJSON_AddBoolToObject(o, "bound", set->bound);
    cJSON_AddItemToObject(o, "schema", hem_option_set_json_schema(set));
    cJSON *full = hem_option_set_json(set);
    cJSON_AddItemToObject(o, "options", cJSON_DetachItemFromObjectCaseSensitive(full, "options"));
    cJSON_Delete(full);
    return o;
}

/* The option schema: what each scene item and setting can hold, the same description the
 * app's editors are drawn from. */
int mcp_tool_options_schema(McpCall *c, const cJSON *args, McpResult *r) {
    const char *id = mcp_arg_str(args, "set");
    cJSON *arr = cJSON_AddArrayToObject(r->data, "sets");
    for (int i = 0; i < hem_option_set_count(); ++i) {
        const HemOptionSet *set = hem_option_set_at(i);
        if (!set || (id && strcmp(id, set->id) != 0)) {
            continue;
        }
        cJSON_AddItemToArray(arr, option_set_json(set));
    }
    /* a scene's custom features: the option sets its feature types define ("feature.<name>") */
    const char *scene = mcp_arg_str(args, "scene");
    if (scene) {
        char sid[64];
        char *json = mcp_scene_json(c->srv, scene, sid, r);
        if (!json) {
            return -1;
        }
        cJSON *doc = cJSON_Parse(json);
        free(json);
        const cJSON *t;
        cJSON_ArrayForEach(t, cJSON_GetObjectItemCaseSensitive(doc, "feature_types")) {
            char err[256];
            HemOptionSet *set = hem_feature_type_options(t, err, sizeof err);
            if (set && (!id || strcmp(id, set->id) == 0)) {
                cJSON_AddItemToArray(arr, option_set_json(set));
            }
            hem_option_set_free(set);
        }
        cJSON_Delete(doc);
    }
    if (id && cJSON_GetArraySize(arr) == 0) {
        char known[2048] = "";
        size_t n = 0;
        for (int i = 0; i < hem_option_set_count() && n < sizeof known; ++i) {
            const HemOptionSet *set = hem_option_set_at(i);
            const int k =
                snprintf(known + n, sizeof known - n, "%s%s", n ? ", " : "", set ? set->id : "");
            n += k > 0 ? (size_t)k : 0;
        }
        return mcp_fail(r, "no option set '%.60s' (known: %s)", id, known);
    }
    return 0;
}
