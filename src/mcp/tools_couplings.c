/*
 * Cross-domain tools: the field catalogue every module's fields map to (field_catalogue).
 * docs/world.md, "Field catalogue".
 */
#include "mcp/internal.h"

#include "world/modules.h"
#include "world/quantities.h"

#include <stdio.h>
#include <string.h>

static const char *const k_transfer[] = {"trilinear", "conservative"};

static cJSON *quantity_json(const HemQuantity *q) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", q->id);
    cJSON_AddStringToObject(o, "title", q->title);
    cJSON_AddStringToObject(o, "symbol", q->symbol);
    cJSON_AddStringToObject(o, "unit", q->unit[0] ? q->unit : "any");
    cJSON_AddNumberToObject(o, "components", q->components);
    cJSON_AddStringToObject(o, "standard", q->standard);
    cJSON_AddStringToObject(o, "transfer", k_transfer[q->transfer & 1]);
    cJSON_AddBoolToObject(o, "power_density", q->power);
    return o;
}

static int t_field_catalogue(McpCall *c, const cJSON *args, McpResult *r) {
    (void)c;
    const char *want = mcp_arg_str(args, "quantity");
    const char *kind = mcp_arg_str(args, "kind");
    if (want && !hem_quantity_find(want)) {
        return mcp_fail(r, "no quantity '%s' in the catalogue (field_catalogue lists them)", want);
    }
    if (kind && !hem_module_kind_find(kind)) {
        return mcp_fail(r, "no module kind '%s' (world_schema lists them)", kind);
    }
    cJSON *qs = cJSON_AddArrayToObject(r->data, "quantities");
    for (int i = 0; i < hem_quantity_count(); ++i) {
        const HemQuantity *q = hem_quantity_at(i);
        if (want && strcmp(q->id, want) != 0) {
            continue;
        }
        cJSON *o = quantity_json(q);
        cJSON *pub = cJSON_AddArrayToObject(o, "published_by");
        cJSON *need = cJSON_AddArrayToObject(o, "needed_by");
        for (int k = 0; k < hem_field_port_count(); ++k) {
            const HemFieldPort *p = hem_field_port_at(k);
            if (strcmp(p->quantity, q->id) != 0 || (kind && strcmp(p->kind, kind) != 0)) {
                continue;
            }
            char name[96];
            snprintf(name, sizeof name, "%s.%s", p->kind, p->field);
            cJSON_AddItemToArray(p->provided ? pub : need, cJSON_CreateString(name));
        }
        if (kind && cJSON_GetArraySize(pub) == 0 && cJSON_GetArraySize(need) == 0) {
            cJSON_Delete(o);
            continue;
        }
        cJSON_AddItemToArray(qs, o);
    }
    cJSON *ports = cJSON_AddArrayToObject(r->data, "ports");
    for (int k = 0; k < hem_field_port_count(); ++k) {
        const HemFieldPort *p = hem_field_port_at(k);
        if ((kind && strcmp(p->kind, kind) != 0) || (want && strcmp(p->quantity, want) != 0)) {
            continue;
        }
        const HemQuantity *q = hem_quantity_find(p->quantity);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "kind", p->kind);
        cJSON_AddStringToObject(o, "field", p->field);
        cJSON_AddStringToObject(o, "quantity", p->quantity);
        cJSON_AddStringToObject(o, "unit", q && q->unit[0] ? q->unit : "any");
        cJSON_AddStringToObject(o, "direction", p->provided ? "publishes" : "needs");
        cJSON_AddStringToObject(o, "when", p->when);
        cJSON_AddItemToArray(ports, o);
    }
    cJSON_AddStringToObject(r->data, "aliases",
                            "A coupling end or field read may name the quantity instead of the "
                            "module's own field: heat.temperature is heat.T, "
                            "em.heat_source_density is em.loss_density.");
    return 0;
}

const McpTool mcp_tools_couplings[] = {
    {"field_catalogue", "Field catalogue",
     "The canonical quantities modules exchange (temperature, heat_source_density, "
     "displacement, velocity, stress, pressure, density, electric_field_rms, "
     "current_density_rms, amount_concentration, ...) with SI unit, components, defining "
     "standard and transfer, and every module kind's ports: which field publishes or needs "
     "which quantity, and when. Filter by quantity or kind. Coupling ends may use the "
     "quantity's name (heat.temperature).",
     "{'type':'object','properties':{'quantity':{'type':'string','description':'Catalogue id'},"
     "'kind':{'type':'string','description':'Module kind (heat, em, fluid, ...)'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_field_catalogue},
};
const int mcp_tools_couplings_count =
    (int)(sizeof mcp_tools_couplings / sizeof mcp_tools_couplings[0]);
