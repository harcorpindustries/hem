/*
 * The options_schema tool: the item option sets of src/schema/options.h (what each scene item
 * and setting can hold, the description the app's editors are drawn from) as JSON schema. Kept
 * in its own file so that it is the only MCP source including that header next to the world's
 * option sets (src/world/options.h) until the two are one module.
 */
#include "mcp/internal.h"

#include "schema/options.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* One option set as {id, title, json, schema}. NULL on failure. */
static cJSON *option_set_json(const HemOptionSet *set) {
    char *text = hem_item_option_set_json_schema(set);
    cJSON *schema = text ? cJSON_Parse(text) : NULL;
    free(text);
    if (!schema) {
        return NULL;
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", set->id);
    cJSON_AddStringToObject(o, "title", set->title);
    cJSON_AddStringToObject(o, "json", set->json ? set->json : "");
    cJSON_AddItemToObject(o, "schema", schema);
    return o;
}

/* The option schema (src/schema/options.h): what each scene item and setting can hold, the
 * same description the app's editors are drawn from. */
int mcp_tool_options_schema(McpCall *c, const cJSON *args, McpResult *r) {
    (void)c;
    const char *id = mcp_arg_str(args, "set");
    cJSON *arr = cJSON_AddArrayToObject(r->data, "sets");
    for (int i = 0; i < hem_item_option_set_count(); ++i) {
        const HemOptionSet *set = hem_item_option_set_at(i);
        if (!set || (id && strcmp(id, set->id) != 0)) {
            continue;
        }
        cJSON *o = option_set_json(set);
        if (!o) {
            return mcp_fail(r, "the schema of '%s' could not be made", set->id);
        }
        cJSON_AddItemToArray(arr, o);
    }
    if (id && cJSON_GetArraySize(arr) == 0) {
        char known[1024] = "";
        size_t n = 0;
        for (int i = 0; i < hem_item_option_set_count() && n < sizeof known; ++i) {
            const HemOptionSet *set = hem_item_option_set_at(i);
            const int k =
                snprintf(known + n, sizeof known - n, "%s%s", n ? ", " : "", set ? set->id : "");
            n += k > 0 ? (size_t)k : 0;
        }
        return mcp_fail(r, "no option set '%.60s' (known: %s)", id, known);
    }
    return 0;
}
