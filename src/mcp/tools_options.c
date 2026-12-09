/*
 * The options_schema tool: every option set of the option schema (schema/options.h) — scene
 * items and settings, materials and their physical groups, the world model and the operators'
 * parameters — as JSON schema, with the labels, units, ranges and flags the app's editors use.
 */
#include "mcp/internal.h"

#include "schema/options.h"

#include <stdio.h>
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
    (void)c;
    const char *id = mcp_arg_str(args, "set");
    cJSON *arr = cJSON_AddArrayToObject(r->data, "sets");
    for (int i = 0; i < hem_option_set_count(); ++i) {
        const HemOptionSet *set = hem_option_set_at(i);
        if (!set || (id && strcmp(id, set->id) != 0)) {
            continue;
        }
        cJSON_AddItemToArray(arr, option_set_json(set));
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
