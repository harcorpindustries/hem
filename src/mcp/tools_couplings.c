/*
 * Cross-domain tools: the field catalogue every module's fields map to (field_catalogue), and
 * coupling detection (coupling_advice, coupling_apply, coupling_dismiss): the same advice, the
 * same operator calls and the same undo step as the app's health list. docs/world.md, "Field
 * catalogue" and "Couplings found, not only declared".
 */
#include "mcp/internal.h"

#include "world/advisor.h"
#include "world/modules.h"
#include "world/quantities.h"

#include <math.h>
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

/* ------------------------------------------------------------------ coupling advice */

static const char *const k_class[] = {"wired", "proposed", "suggested"};
static const char *const k_ckind[] = {"direct", "time_averaged", "picard"};
static const char *const k_ctransfer[] = {"trilinear", "conservative"};

static cJSON *advice_json(const HemScene *s, const HemAdvice *a) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", a->id);
    cJSON_AddStringToObject(o, "class", k_class[a->cls]);
    cJSON_AddStringToObject(o, "title", a->title);
    cJSON_AddStringToObject(o, "reason", a->reason);
    cJSON_AddStringToObject(o, "estimate", a->estimate);
    cJSON_AddStringToObject(o, "object", a->object);
    if (a->from[0]) {
        cJSON_AddStringToObject(o, "from", a->from);
    }
    if (a->to[0]) {
        cJSON_AddStringToObject(o, "to", a->to);
        cJSON_AddStringToObject(o, "kind", k_ckind[a->kind % 3]);
        cJSON_AddStringToObject(o, "transfer", k_ctransfer[a->transfer & 1]);
    }
    if (a->module_kind[0]) {
        cJSON_AddStringToObject(o, "turn_on", a->module_kind);
    }
    cJSON_AddStringToObject(o, "measure", a->measure);
    if (isfinite(a->value)) {
        cJSON_AddNumberToObject(o, "value", a->value);
    }
    if (isfinite(a->power)) {
        cJSON_AddNumberToObject(o, "power_w", a->power);
    }
    cJSON_AddStringToObject(o, "action", a->action);
    cJSON_AddStringToObject(o, "key", a->key);
    cJSON_AddBoolToObject(o, "dismissed", a->dismissed);
    cJSON *calls = hem_advice_apply_calls(s, a);
    if (calls) {
        cJSON_AddItemToObject(o, "apply_calls", calls);
    }
    return o;
}

static int t_coupling_advice(McpCall *c, const cJSON *args, McpResult *r) {
    HemScene s;
    char id[64];
    if (mcp_scene_read(c->srv, mcp_arg_str(args, "scene"), &s, id, r) != 0) {
        return -1;
    }
    const cJSON *all = cJSON_GetObjectItemCaseSensitive(args, "include_dismissed");
    HemAdviceReport rep;
    hem_advice_run(&s, &rep);
    cJSON_AddStringToObject(r->data, "scene", id);
    cJSON_AddBoolToObject(r->data, "auto_couplings", !(s.world && s.world->auto_couplings == 2));
    cJSON *arr = cJSON_AddArrayToObject(r->data, "advice");
    int hidden = 0;
    for (int i = 0; i < rep.n; ++i) {
        if (rep.items[i].dismissed && !cJSON_IsTrue(all)) {
            ++hidden;
            continue;
        }
        cJSON_AddItemToArray(arr, advice_json(&s, &rep.items[i]));
    }
    cJSON_AddNumberToObject(r->data, "dismissed_hidden", hidden);
    hem_scene_free(&s);
    return 0;
}

/* The advice `args.id` of the scene, into *out. 0, or -1 with r failed. */
static int advice_find(McpCall *c, const cJSON *args, HemScene *s, char id[64], HemAdvice *out,
                       McpResult *r) {
    const char *want = mcp_arg_str(args, "id");
    if (!want) {
        return mcp_fail(r, "give the advice's id (coupling_advice lists them)");
    }
    if (mcp_scene_read(c->srv, mcp_arg_str(args, "scene"), s, id, r) != 0) {
        return -1;
    }
    HemAdviceReport rep;
    hem_advice_run(s, &rep);
    for (int i = 0; i < rep.n; ++i) {
        if (strcmp(rep.items[i].id, want) == 0) {
            *out = rep.items[i];
            return 0;
        }
    }
    hem_scene_free(s);
    return mcp_fail(r, "no advice '%s' for this scene now (coupling_advice lists them)", want);
}

static int t_coupling_apply(McpCall *c, const cJSON *args, McpResult *r) {
    HemScene s;
    char id[64];
    HemAdvice a;
    if (advice_find(c, args, &s, id, &a, r) != 0) {
        return -1;
    }
    cJSON *calls = hem_advice_apply_calls(&s, &a);
    hem_scene_free(&s);
    if (!calls) {
        return mcp_fail(r, "'%s' is wired already; nothing to apply", a.id);
    }
    char label[128];
    snprintf(label, sizeof label, "%s", a.action[0] ? a.action : "Couple");
    const int rc = mcp_run_ops(c, id, calls, label, r);
    cJSON_Delete(calls);
    if (rc == 0) {
        cJSON_AddStringToObject(r->data, "applied", a.id);
    }
    return rc;
}

static int t_coupling_dismiss(McpCall *c, const cJSON *args, McpResult *r) {
    HemScene s;
    char id[64];
    HemAdvice a;
    if (advice_find(c, args, &s, id, &a, r) != 0) {
        return -1;
    }
    cJSON *calls = hem_advice_dismiss_calls(&s, &a);
    hem_scene_free(&s);
    const int rc = mcp_run_ops(c, id, calls, "Not now", r);
    cJSON_Delete(calls);
    if (rc == 0) {
        cJSON_AddStringToObject(r->data, "dismissed", a.id);
    }
    return rc;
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
    {"coupling_advice", "Coupling advice",
     "Where the scene's physics interact (docs/world.md, 'Couplings found, not only declared'): "
     "wired (both modules on, one object, a heat source one publishes and the other reads: "
     "the coupler wires it when the world is built), proposed (both on, but whether it "
     "matters depends on size: temperature-dependent EM, thermal stress, sound speed, "
     "conjugate heat transfer) and suggested (it needs a module that is off; never turned on "
     "by itself). Each with its reason, an estimate in words and as a number (measure, value, "
     "power_w), and the operator calls that apply it. Dismissed items are left out unless "
     "include_dismissed.",
     "{'type':'object','properties':{'scene':{'type':'string','description':'Scene id "
     "(default: the most recent)'},'include_dismissed':{'type':'boolean'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_coupling_advice},
    {"coupling_apply", "Apply coupling advice",
     "Apply one advice by its id, as one undo step: add the proposed coupling, set up the "
     "suggested module with its coupling, or bring back a wired coupling that was dismissed. "
     "The same operator calls as the app's button.",
     "{'type':'object','properties':{'scene':{'type':'string'},'id':{'type':'string'}},"
     "'required':['id']}",
     MCP_DESTRUCTIVE, t_coupling_apply},
    {"coupling_dismiss", "Dismiss coupling advice",
     "Not now: set one advice aside (world.dismissed), one undo step. It stays hidden until its "
     "estimate changes by an order of magnitude; a dismissed wired coupling is not wired.",
     "{'type':'object','properties':{'scene':{'type':'string'},'id':{'type':'string'}},"
     "'required':['id']}",
     MCP_DESTRUCTIVE, t_coupling_dismiss},
};
const int mcp_tools_couplings_count =
    (int)(sizeof mcp_tools_couplings / sizeof mcp_tools_couplings[0]);
