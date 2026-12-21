/*
 * The knowledge layer through MCP (docs/world.md, "Validity limits"): every module's model card
 * (model_card) and the validity warnings of a scene before it runs or of an open world after
 * steps (validity_check), the same list the app shows under the pre-run checks.
 */
#include "mcp/internal.h"

#include "world/validity.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static cJSON *card_json(const HemModelCard *c) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "kind", c->kind);
    cJSON_AddStringToObject(o, "title", c->title);
    cJSON_AddStringToObject(o, "assumptions", c->assumptions);
    cJSON_AddStringToObject(o, "standards", c->standards);
    cJSON_AddStringToObject(o, "evidence", c->evidence);
    cJSON *ls = cJSON_AddArrayToObject(o, "limits");
    for (int k = 0; k < c->nlimits; ++k) {
        const HemValidityLimit *l = &c->limits[k];
        cJSON *j = cJSON_CreateObject();
        cJSON_AddStringToObject(j, "id", l->id);
        cJSON_AddStringToObject(j, "measure", l->measure);
        cJSON_AddStringToObject(j, "holds", l->holds);
        cJSON_AddStringToObject(j, "alternative", l->alternative);
        cJSON_AddStringToObject(j, "source", l->source);
        cJSON_AddItemToArray(ls, j);
    }
    return o;
}

static int t_model_card(McpCall *c, const cJSON *args, McpResult *r) {
    (void)c;
    const char *kind = mcp_arg_str(args, "kind");
    if (kind && !hem_model_card_find(kind)) {
        return mcp_fail(r, "no model card for '%s' (model_card without kind lists them)", kind);
    }
    cJSON *arr = cJSON_AddArrayToObject(r->data, "cards");
    for (int i = 0; i < hem_model_card_count(); ++i) {
        const HemModelCard *mc = hem_model_card_at(i);
        if (!kind || strcmp(kind, mc->kind) == 0) {
            cJSON_AddItemToArray(arr, card_json(mc));
        }
    }
    return 0;
}

static void warnings_into(cJSON *arr, const HemValidityReport *rep) {
    for (int i = 0; i < rep->n; ++i) {
        const HemValidityWarning *w = &rep->items[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "limit", w->limit);
        cJSON_AddStringToObject(o, "module", w->module);
        if (w->where[0]) {
            cJSON_AddStringToObject(o, "where", w->where);
        }
        cJSON_AddStringToObject(o, "text", w->text);
        cJSON_AddStringToObject(o, "alternative", w->alternative);
        if (isfinite(w->value)) {
            cJSON_AddNumberToObject(o, "value", w->value);
        }
        cJSON_AddNumberToObject(o, "bound", w->bound);
        cJSON_AddStringToObject(o, "found", w->after_run ? "after steps" : "before the run");
        cJSON_AddItemToArray(arr, o);
    }
}

static int t_validity_check(McpCall *c, const cJSON *args, McpResult *r) {
    HemValidityReport rep;
    const cJSON *wa = cJSON_GetObjectItemCaseSensitive(args, "world");
    if (wa) {
        void *h = NULL;
        HemWorld *w = mcp_world_lock(c, args, r, &h);
        if (!w) {
            return -1;
        }
        HemScene s;
        char id[64];
        const int ok = mcp_scene_read(c->srv, mcp_world_scene(h), &s, id, r) == 0;
        if (ok) {
            hem_validity_scene(&s, &rep);
            hem_validity_world(&s, w, &rep);
            cJSON_AddNumberToObject(r->data, "world", mcp_world_id(h));
            cJSON_AddStringToObject(r->data, "scene", id);
            hem_scene_free(&s);
        }
        mcp_world_unlock(c->srv, h);
        if (!ok) {
            return -1;
        }
    } else {
        HemScene s;
        char id[64];
        if (mcp_scene_read(c->srv, mcp_arg_str(args, "scene"), &s, id, r) != 0) {
            return -1;
        }
        hem_validity_scene(&s, &rep);
        cJSON_AddStringToObject(r->data, "scene", id);
        hem_scene_free(&s);
    }
    warnings_into(cJSON_AddArrayToObject(r->data, "warnings"), &rep);
    cJSON_AddBoolToObject(r->data, "inside_every_limit", rep.n == 0);
    return 0;
}

const McpTool mcp_tools_validity[] = {
    {"model_card", "Model card",
     "What each physics model assumes, its validity limits (measure, where it holds, the "
     "higher-fidelity alternative outside, the source of the limit), the standards it follows "
     "and its validation evidence. Without kind: every card.",
     "{'type':'object','properties':{'kind':{'type':'string','description':'fdtd, em, particles, "
     "acoustics, struct, fluid, heat or rigid'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_model_card},
    {"validity_check", "Validity check",
     "Where a scene leaves a model's validity range before it runs (lumped ports against the "
     "wavelength, unresolved skin depth, Debye length and plasma period, cells per sound or "
     "shear wavelength, linear-acoustics amplitude, Mach number), or, with world, also what "
     "an open world's fields have reached after steps (Mach number, the Boussinesq range, "
     "strain and yield, boiling, property tables). Each warning names the limit, the value and "
     "bound, and the alternative.",
     "{'type':'object','properties':{'scene':{'type':'string','description':'Scene id "
     "(default: the most recent)'},'world':{'type':'integer','description':'An open world: "
     "its fields too'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_validity_check},
};
const int mcp_tools_validity_count =
    (int)(sizeof mcp_tools_validity / sizeof mcp_tools_validity[0]);
