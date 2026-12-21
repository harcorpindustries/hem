/*
 * Coupling detection (src/world/advisor.c; docs/world.md, "Couplings found, not only
 * declared"), on fixtures, each with the advice it must give and no other:
 *
 *   wired      a lossy slab in a 2.45 GHz plane wave with EM and heat on and no coupling: the
 *              coupler wires em.loss_density -> heat.source when the world is built, and the
 *              power estimated before the run is within 10 % of what the coupled run carries;
 *              an electron beam on a copper anode with particles and heat on: p.wall_heat ->
 *              heat.source, estimated at I V. Not now keeps them apart; with
 *              world.auto_couplings false they are only proposed.
 *   proposed   heat into a temperature-dependent slab for EM, thermal stress in a heated block
 *              under static structures, the speed of sound around a heated block, conjugate
 *              heat transfer with a flow: offered with the estimate, applied only on a yes;
 *              after applying, the advice is gone and the coupling is there.
 *   suggested  the lossy slab with heat off: "Turn on Heat" with its estimate; the world built
 *              from the scene has no heat module until the person (or agent) says yes.
 *   none       decoupled cases: a lossless slab, a field too weak to warm anything, static
 *              structures whose material does not expand, dynamic structures, a temperature
 *              table that is flat, a heat module that neither heats nor starts away from the
 *              ambient.
 *
 * Then MCP parity: coupling_advice lists the same ids as the C API, coupling_apply leaves the
 * same scene as the operator calls applied directly, undo restores it, coupling_dismiss hides
 * an item until its estimate changes by an order of magnitude.
 *
 * usage: test_coupling_advice OUT_DIR
 */
#include "hem_test.h"

#include "hem/hem.h"
#include "hem/world.h"
#include "mcp/mcp.h"
#include "platform/thread.h"
#include "world/advisor.h"
#include "world/modules.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_c0 = 299792458.0;
static const double k_mu0 = 1.25663706127e-6;

/* ------------------------------------------------------------------ fixtures */

/* The microwave slab of unit.heat_em: 2 cm, eps_r 10, sigma 0.5 S/m, a 2.45 GHz plane wave of
 * amplitude e0 along z on a 4 mm x 4 mm periodic cross-section. `physics` and `extra` are
 * spliced into the scene. */
static void slab(char *buf, size_t size, double sigma, double e0, const char *physics,
                 const char *extra) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"slab\","
             "\"domain\":{\"min\":[0,0,0],\"max\":[0.004,0.004,0.15],\"cell\":0.001},"
             "\"time\":{\"steps\":1,\"courant\":0.99},"
             "\"boundaries\":{\"x-\":\"periodic\",\"x+\":\"periodic\",\"y-\":\"periodic\","
             "\"y+\":\"periodic\",\"z-\":\"cpml\",\"z+\":\"cpml\"},\"pml\":{\"cells\":12},"
             "\"materials\":[{\"name\":\"food\",\"eps_r\":10,\"sigma\":%g,"
             "\"thermal\":{\"density\":1000,\"conductivity\":0.5,\"heat_capacity\":3600}}],"
             "\"objects\":[{\"name\":\"slab\",\"type\":\"box\",\"material\":\"food\","
             "\"min\":[0,0,0.06],\"max\":[0.004,0.004,0.08]}],"
             "\"plane_wave\":{\"direction\":\"+z\",\"polarization\":\"x\","
             "\"box\":{\"min\":[0,0,0.03],\"max\":[0.004,0.004,10]},"
             "\"waveform\":{\"type\":\"sine\",\"f0\":2.45e9,\"amplitude\":%g}},"
             "\"regions\":[{\"name\":\"slab\",\"min\":[0,0,0.06],\"max\":[0.004,0.004,0.08],"
             "\"cell\":0.001}],"
             "\"physics\":[%s]%s}",
             sigma, e0, physics, extra);
}

#define EM_P "{\"name\":\"em\",\"kind\":\"em\",\"device\":\"cpu\"}"
#define HEAT_P                                                                                     \
    "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"slab\",\"device\":\"cpu\",\"background\":"  \
    "\"food\",\"scheme\":\"crank_nicolson\",\"initial_temperature\":300,\"tolerance\":1e-12}"

/* A 2 cm aluminium block heated by `power` W; `mech` its mechanical group (or ""), `others`
 * more physics entries on the "room" region around it. */
static void block(char *buf, size_t size, double power, const char *mech, const char *others) {
    char src[128] = "";
    if (power > 0.0) {
        snprintf(src, sizeof src, ",\"sources\":[{\"entity\":\"blk\",\"power\":%g}]", power);
    }
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"block\","
             "\"domain\":{\"min\":0,\"max\":0.06,\"cell\":0.004},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"al\",\"thermal\":{\"density\":2700,\"conductivity\":200,"
             "\"heat_capacity\":900}%s%s}],"
             "\"objects\":[{\"name\":\"blk\",\"type\":\"box\",\"material\":\"al\","
             "\"min\":[0.02,0.02,0.02],\"max\":[0.04,0.04,0.04]}],"
             "\"environment\":{\"ambient\":{\"pressure\":101325,\"temperature\":293.15}},"
             "\"regions\":[{\"name\":\"b\",\"min\":[0.02,0.02,0.02],\"max\":[0.04,0.04,0.04],"
             "\"cell\":0.004},{\"name\":\"room\",\"min\":0,\"max\":0.06,\"cell\":0.004}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"b\",\"background\":"
             "\"al\",\"initial_temperature\":293.15%s}%s]}",
             mech[0] ? "," : "", mech, src, others);
}

#define MECH                                                                                       \
    "\"mechanical\":{\"youngs_modulus\":7e10,\"poisson_ratio\":0.33,\"thermal_expansion\":2.3e-5," \
    "\"yield_strength\":2.7e8}"
#define MECH_NO_EXPANSION                                                                          \
    "\"mechanical\":{\"youngs_modulus\":7e10,\"poisson_ratio\":0.33,\"yield_strength\":2.7e8}"

static const char k_anode[] =
    "{\"schema_version\":2,\"name\":\"anode\",\"domain\":{\"min\":0,\"max\":0.02,\"cell\":"
    "0.001},\"time\":{\"steps\":1},\"boundaries\":{\"x-\":\"cpml\",\"x+\":\"cpml\",\"y-\":"
    "\"cpml\",\"y+\":\"cpml\",\"z-\":\"cpml\",\"z+\":\"pec\"},"
    "\"materials\":[{\"name\":\"cu\",\"pec\":true,\"thermal\":{\"density\":8960,"
    "\"conductivity\":400,\"heat_capacity\":385}}],"
    "\"objects\":[{\"name\":\"anode\",\"type\":\"box\",\"material\":\"cu\",\"min\":[0.004,0.004,"
    "0.014],\"max\":[0.016,0.016,0.02]}],"
    "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1000}],"
    "\"particle_sources\":[{\"name\":\"gun\",\"type\":\"beam\",\"species\":\"e\",\"center\":"
    "[0.01,0.01,0.004],\"radius\":0.002,\"direction\":\"+z\",\"energy_ev\":2000,\"current\":"
    "0.001}],\"particles\":{\"max\":200000,\"seed\":3},\"world\":{\"window\":1},"
    "\"regions\":[{\"name\":\"a\",\"min\":[0.004,0.004,0.014],\"max\":[0.016,0.016,0.02],"
    "\"cell\":0.001}],"
    "\"physics\":[{\"name\":\"p\",\"kind\":\"particles\",\"device\":\"cpu\",\"settle_time\":1e-9,"
    "\"average_time\":1e-9},{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"a\",\"device\":"
    "\"cpu\",\"background\":\"cu\",\"scheme\":\"backward_euler\",\"initial_temperature\":300,"
    "\"tolerance\":1e-12}]}";

/* ------------------------------------------------------------------ helpers */

static int parse(const char *json, HemScene *s) {
    char err[1024] = "";
    if (hem_scene_parse_json(json, s, err, sizeof err) != 0) {
        printf("  scene refused: %s\n", err);
        CHECK(0);
        return -1;
    }
    return 0;
}

/* The ids of the advice that is not dismissed, sorted, joined by spaces. */
static void ids_of(const HemAdviceReport *r, char *out, size_t n) {
    const char *ids[HEM_ADVICE_MAX];
    int k = 0;
    for (int i = 0; i < r->n; ++i) {
        if (!r->items[i].dismissed) {
            ids[k++] = r->items[i].id;
        }
    }
    for (int i = 1; i < k; ++i) {
        for (int j = i; j > 0 && strcmp(ids[j - 1], ids[j]) > 0; --j) {
            const char *t = ids[j];
            ids[j] = ids[j - 1];
            ids[j - 1] = t;
        }
    }
    out[0] = 0;
    for (int i = 0; i < k; ++i) {
        strncat(out, i ? " " : "", n - strlen(out) - 1);
        strncat(out, ids[i], n - strlen(out) - 1);
    }
}

/* Run the advisor on a scene and check the ids it gives (sorted, space-separated). */
static int expect(const char *label, const char *json, const char *want, HemAdviceReport *out) {
    HemScene s;
    if (parse(json, &s) != 0) {
        return -1;
    }
    HemAdviceReport r;
    hem_advice_run(&s, &r);
    char got[2048];
    ids_of(&r, got, sizeof got);
    printf("  %s: [%s]\n", label, got);
    for (int i = 0; i < r.n; ++i) {
        const HemAdvice *a = &r.items[i];
        static const char *cls[] = {"wired", "proposed", "suggested"};
        printf("    %s %s: %s; %s (%s = %.4g)\n", cls[a->cls], a->id, a->title, a->estimate,
               a->measure, a->value);
        CHECK(a->reason[0] && a->estimate[0] && a->title[0] && a->key[0]);
    }
    if (strcmp(got, want) != 0) {
        printf("  %s: expected [%s]\n", label, want);
    }
    CHECK(strcmp(got, want) == 0);
    if (out) {
        *out = r;
    }
    hem_scene_free(&s);
    return 0;
}

static const HemAdvice *find(const HemAdviceReport *r, const char *id) {
    for (int i = 0; i < r->n; ++i) {
        if (strcmp(r->items[i].id, id) == 0) {
            return &r->items[i];
        }
    }
    return NULL;
}

static int coupling_count(HemWorld *w) {
    int n = 0;
    HemCouplingStats st;
    while (hem_world_coupling_stats(w, n, &st) == 0) {
        ++n;
    }
    return n;
}

/* Apply an item's operator calls to the scene in `json`; the new scene's JSON (free it). */
static char *apply(const char *json, const char *id, int dismiss) {
    HemScene s;
    if (parse(json, &s) != 0) {
        return NULL;
    }
    HemAdviceReport r;
    hem_advice_run(&s, &r);
    const HemAdvice *a = find(&r, id);
    CHECK(a != NULL);
    char *out = NULL;
    if (a) {
        cJSON *calls = dismiss ? hem_advice_dismiss_calls(&s, a) : hem_advice_apply_calls(&s, a);
        char err[512] = "";
        CHECK(calls != NULL);
        const int rc = hem_advice_run_calls(&s, calls, err, sizeof err);
        if (rc != 0) {
            printf("  applying %s failed: %s\n", id, err);
        }
        CHECK(rc == 0);
        cJSON_Delete(calls);
        out = hem_scene_to_json(&s);
    }
    hem_scene_free(&s);
    return out;
}

/* 1 when the scene in `json` has a coupling from -> to. */
static int has_coupling(const char *json, const char *from, const char *to) {
    cJSON *doc = cJSON_Parse(json);
    int found = 0;
    const cJSON *c;
    cJSON_ArrayForEach(c, cJSON_GetObjectItemCaseSensitive(doc, "couplings")) {
        const cJSON *f = cJSON_GetObjectItemCaseSensitive(c, "from");
        const cJSON *t = cJSON_GetObjectItemCaseSensitive(c, "to");
        found |= cJSON_IsString(f) && cJSON_IsString(t) && strcmp(f->valuestring, from) == 0 &&
                 strcmp(t->valuestring, to) == 0;
    }
    cJSON_Delete(doc);
    return found;
}

/* 1 when the scene in `json` has a physics module of `kind`. */
static int has_module(const char *json, const char *kind) {
    cJSON *doc = cJSON_Parse(json);
    int found = 0;
    const cJSON *p;
    cJSON_ArrayForEach(p, cJSON_GetObjectItemCaseSensitive(doc, "physics")) {
        const cJSON *k = cJSON_GetObjectItemCaseSensitive(p, "kind");
        found |= cJSON_IsString(k) && strcmp(k->valuestring, kind) == 0;
    }
    cJSON_Delete(doc);
    return found;
}

/* ------------------------------------------------------------------ wired */

static void test_wired(void) {
    char json[8192];
    const double e0 = 3000.0;
    slab(json, sizeof json, 0.5, e0, EM_P "," HEAT_P, ",\"world\":{\"window\":10}");
    HemAdviceReport r;
    if (expect("EM and heat on a lossy slab", json, "couple:em.loss_density>heat.source", &r)) {
        return;
    }
    const HemAdvice *a = find(&r, "couple:em.loss_density>heat.source");
    CHECK(a && a->cls == HEM_ADVICE_WIRED && isfinite(a->power));
    /* the coupler wires it; the coupled run carries what was estimated, within 10 % */
    HemScene s;
    parse(json, &s);
    char err[1024] = "";
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    if (!w) {
        printf("  world refused: %s\n", err);
    }
    CHECK(w != NULL);
    if (w && a) {
        CHECK(coupling_count(w) == 1);
        CHECK(hem_world_step(w, 10.0) == 0);
        HemCouplingStats cs;
        hem_world_coupling_stats(w, 0, &cs);
        const double run = cs.energy_sent / 10.0;
        printf("  slab: estimated %.6g W before the run, the coupled run carries %.6g W (%.2e)\n",
               a->power, run, (a->power - run) / run);
        CHECK(fabs(a->power - run) < 0.1 * run);
        /* and the estimate is the transfer-matrix absorbed power, which needs no run */
        const double s_inc = e0 * e0 / (2.0 * k_mu0 * k_c0);
        printf("  slab: %.4f of the incident power\n", a->power / (s_inc * 0.004 * 0.004));
    }
    hem_world_destroy(w);

    /* Not now: not wired, and the world builds without it */
    char *dj = apply(json, "couple:em.loss_density>heat.source", 1);
    if (dj) {
        expect("after Not now", dj, "", NULL);
        HemScene t;
        parse(dj, &t);
        w = hem_world_from_scene(&t, err, sizeof err);
        hem_scene_free(&t);
        CHECK(w != NULL && coupling_count(w) == 0);
        hem_world_destroy(w);
        /* Keep brings it back */
        HemScene u;
        parse(dj, &u);
        HemAdviceReport ru;
        hem_advice_run(&u, &ru);
        const HemAdvice *d = find(&ru, "couple:em.loss_density>heat.source");
        CHECK(d && d->dismissed);
        cJSON *calls = d ? hem_advice_apply_calls(&u, d) : NULL;
        CHECK(calls && hem_advice_run_calls(&u, calls, err, sizeof err) == 0);
        cJSON_Delete(calls);
        hem_advice_run(&u, &ru);
        d = find(&ru, "couple:em.loss_density>heat.source");
        CHECK(d && !d->dismissed && d->cls == HEM_ADVICE_WIRED);
        hem_scene_free(&u);
        free(dj);
    }

    /* automatic couplings off: proposed, and the world has none until a yes */
    slab(json, sizeof json, 0.5, e0, EM_P "," HEAT_P,
         ",\"world\":{\"window\":10,\"auto_couplings\":false}");
    expect("automatic couplings off", json, "couple:em.loss_density>heat.source", &r);
    a = find(&r, "couple:em.loss_density>heat.source");
    CHECK(a && a->cls == HEM_ADVICE_PROPOSED);
    HemScene t;
    parse(json, &t);
    w = hem_world_from_scene(&t, err, sizeof err);
    hem_scene_free(&t);
    CHECK(w != NULL && coupling_count(w) == 0);
    hem_world_destroy(w);

    /* particles on an anode: I V */
    expect("electron beam on an anode", k_anode, "couple:p.wall_heat>heat.source", &r);
    a = find(&r, "couple:p.wall_heat>heat.source");
    CHECK(a && a->cls == HEM_ADVICE_WIRED);
    if (a) {
        CHECK_NEAR(a->power, 0.001 * 2000.0, 1e-12);
    }
}

/* ------------------------------------------------------------------ proposed */

static void test_proposed(void) {
    char json[8192], phys[1024];
    HemAdviceReport r;
    /* heat into a temperature-dependent slab: wired losses, proposed temperature */
    snprintf(phys, sizeof phys,
             "{\"name\":\"em\",\"kind\":\"em\",\"device\":\"cpu\",\"dependence\":[{\"material\":"
             "\"food\",\"eps_r\":{\"T\":[300,320],\"value\":[10,8]}}]}," HEAT_P);
    slab(json, sizeof json, 0.5, 3000.0, phys, "");
    expect("temperature-dependent slab", json,
           "couple:em.loss_density>heat.source couple:heat.T>em.temperature", &r);
    const HemAdvice *a = find(&r, "couple:heat.T>em.temperature");
    CHECK(a && a->cls == HEM_ADVICE_PROPOSED && a->value >= 0.01);
    char *dj = apply(json, "couple:heat.T>em.temperature", 0);
    if (dj) {
        expect("after Couple", dj, "couple:em.loss_density>heat.source", NULL);
        CHECK(has_coupling(dj, "heat.T", "em.temperature"));
        free(dj);
    }
    /* a flat table: nothing to propose */
    snprintf(phys, sizeof phys,
             "{\"name\":\"em\",\"kind\":\"em\",\"device\":\"cpu\",\"dependence\":[{\"material\":"
             "\"food\",\"eps_r\":{\"T\":[300,320],\"value\":[10,10]}}]}," HEAT_P);
    slab(json, sizeof json, 0.5, 3000.0, phys, "");
    expect("flat temperature table", json, "couple:em.loss_density>heat.source", NULL);

    /* thermal stress in a heated block under static structures */
    block(json, sizeof json, 50.0, MECH,
          ",{\"name\":\"st\",\"kind\":\"struct\",\"region\":\"b\",\"analysis\":\"static\"}");
    expect("heated block, static structures", json, "couple:heat.T>st.temperature", &r);
    a = find(&r, "couple:heat.T>st.temperature");
    CHECK(a && a->value > 0.01);
    dj = apply(json, "couple:heat.T>st.temperature", 0);
    if (dj) {
        expect("after Couple", dj, "", NULL);
        free(dj);
    }
    /* none: dynamic structures cannot take a temperature; a material that does not expand */
    block(json, sizeof json, 50.0, MECH,
          ",{\"name\":\"st\",\"kind\":\"struct\",\"region\":\"b\",\"analysis\":\"dynamic\"}");
    expect("heated block, dynamic structures", json, "", NULL);
    block(json, sizeof json, 50.0, MECH_NO_EXPANSION,
          ",{\"name\":\"st\",\"kind\":\"struct\",\"region\":\"b\",\"analysis\":\"static\"}");
    expect("block that does not expand", json, "", NULL);

    /* the speed of sound around a heated block; none when nothing heats */
    block(json, sizeof json, 50.0, "",
          ",{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"room\"}");
    expect("heated block in a sound field", json, "couple:heat.T>ac.temperature", &r);
    a = find(&r, "couple:heat.T>ac.temperature");
    CHECK(a && a->value >= 0.01);
    block(json, sizeof json, 0.0, "",
          ",{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"room\"}");
    expect("unheated block in a sound field", json, "", NULL);

    /* conjugate heat transfer with a flow */
    block(json, sizeof json, 5.0, "",
          ",{\"name\":\"air\",\"kind\":\"fluid\",\"region\":\"room\",\"thermal\":\"boussinesq\"}");
    expect("heated block in air", json, "conjugate:heat<>air", &r);
    dj = apply(json, "conjugate:heat<>air", 0);
    if (dj) {
        expect("after Couple both ways", dj, "", NULL);
        CHECK(has_coupling(dj, "heat.T", "air.wall_temperature"));
        CHECK(has_coupling(dj, "air.wall_heat", "heat.source"));
        free(dj);
    }
}

/* ------------------------------------------------------------------ suggested */

static void test_suggested(void) {
    char json[8192];
    HemAdviceReport r;
    slab(json, sizeof json, 0.5, 3000.0, EM_P, "");
    expect("lossy slab, heat off", json, "suggest:heat@slab", &r);
    const HemAdvice *a = find(&r, "suggest:heat@slab");
    CHECK(a && a->cls == HEM_ADVICE_SUGGESTED && strcmp(a->module_kind, "heat") == 0);
    CHECK(a && a->value >= 1.0);
    /* never turned on by itself: the world has EM only */
    HemScene s;
    parse(json, &s);
    char err[1024] = "";
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    CHECK(w != NULL && hem_world_module_count(w) == 1);
    hem_world_destroy(w);
    /* on a yes: heat on the slab, fed by the losses (wired by the operator itself) */
    char *dj = apply(json, "suggest:heat@slab", 0);
    if (dj) {
        CHECK(has_module(dj, "heat"));
        CHECK(has_coupling(dj, "em.loss_density", "heat.source"));
        expect("after Turn on Heat", dj, "", NULL);
        free(dj);
    }
    /* none: lossless; a field too weak to warm it by a kelvin */
    slab(json, sizeof json, 0.0, 3000.0, EM_P, "");
    expect("lossless slab", json, "", NULL);
    slab(json, sizeof json, 0.5, 1.0, EM_P, "");
    expect("weak field", json, "", NULL);
    /* structures off, a block heated hard: suggested */
    block(json, sizeof json, 50.0, MECH, "");
    expect("heated block, structures off", json, "suggest:struct@blk", &r);
    dj = apply(json, "suggest:struct@blk", 0);
    if (dj) {
        CHECK(has_module(dj, "struct"));
        CHECK(has_coupling(dj, "heat.T", "struct.temperature"));
        free(dj);
    }
}

/* ------------------------------------------------------------------ dismissal */

static void test_dismissal(void) {
    char json[8192];
    slab(json, sizeof json, 0.5, 3000.0, EM_P, "");
    char *dj = apply(json, "suggest:heat@slab", 1);
    if (!dj) {
        return;
    }
    expect("after Not now", dj, "", NULL);
    /* kept through a save */
    HemScene s;
    parse(dj, &s);
    char *again = hem_scene_to_json(&s);
    CHECK(again && strcmp(again, dj) == 0);
    CHECK(s.world && s.world->n_dismissed == 1);
    free(again);
    hem_scene_free(&s);
    /* a field ten times as strong is a new reason: it comes back */
    cJSON *doc = cJSON_Parse(dj);
    cJSON *pw = cJSON_GetObjectItemCaseSensitive(doc, "plane_wave");
    cJSON *wf = cJSON_GetObjectItemCaseSensitive(pw, "waveform");
    cJSON_ReplaceItemInObjectCaseSensitive(wf, "amplitude", cJSON_CreateNumber(30000.0));
    char *stronger = cJSON_PrintUnformatted(doc);
    expect("stronger field after Not now", stronger, "suggest:heat@slab", NULL);
    cJSON_free(stronger);
    cJSON_Delete(doc);
    free(dj);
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

static cJSON *wait_response(Cap *c, int id) {
    const double end = hem_clock_seconds() + 600.0;
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    while (!found && hem_clock_seconds() < end) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id &&
                !cJSON_GetObjectItemCaseSensitive(m, "method")) {
                found = cJSON_Duplicate(m, 1);
                cJSON_Delete(cJSON_DetachItemViaPointer(c->msgs, m));
                break;
            }
        }
        if (!found) {
            hem_cond_wait(&c->cond, &c->lock, 200);
        }
    }
    hem_mutex_unlock(&c->lock);
    return found;
}

static int g_id = 1;

static const cJSON *call(McpServer *srv, Cap *c, const char *tool, cJSON *args, int expect_ok,
                         cJSON **resp) {
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "name", tool);
    cJSON_AddItemToObject(params, "arguments", args ? args : cJSON_CreateObject());
    cJSON *msg = cJSON_CreateObject();
    const int id = ++g_id;
    cJSON_AddStringToObject(msg, "jsonrpc", "2.0");
    cJSON_AddNumberToObject(msg, "id", id);
    cJSON_AddStringToObject(msg, "method", "tools/call");
    cJSON_AddItemToObject(msg, "params", params);
    char *text = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    mcp_server_handle(srv, text, &c->ch);
    free(text);
    cJSON *r = wait_response(c, id);
    *resp = r;
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(r, "result");
    const int err = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
    CHECK(res != NULL);
    if (err == expect_ok) {
        char *s = cJSON_PrintUnformatted(r);
        fprintf(stderr, "tool %s %s: %.800s\n", tool, expect_ok ? "failed" : "did not fail",
                s ? s : "");
        free(s);
    }
    CHECK(err != expect_ok);
    return cJSON_GetObjectItemCaseSensitive(res, "structuredContent");
}

/* The scene as MCP stores it, normalised by the scene loader. */
static char *mcp_scene(McpServer *srv, Cap *c) {
    cJSON *resp = NULL;
    const cJSON *d = call(srv, c, "scene_get", cJSON_Parse("{\"scene\":\"x\"}"), 1, &resp);
    const cJSON *sc = cJSON_GetObjectItemCaseSensitive(d, "json");
    char *text = sc ? cJSON_PrintUnformatted(sc) : NULL;
    cJSON_Delete(resp);
    HemScene s;
    char *norm = NULL;
    if (text && parse(text, &s) == 0) {
        norm = hem_scene_to_json(&s);
        hem_scene_free(&s);
    }
    cJSON_free(text);
    return norm;
}

static void test_mcp(McpServer *srv, Cap *c) {
    char json[8192];
    slab(json, sizeof json, 0.5, 3000.0, EM_P, "");
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", "x");
    cJSON_AddItemToObject(a, "json", cJSON_Parse(json));
    cJSON *resp = NULL;
    call(srv, c, "scene_open", a, 1, &resp);
    cJSON_Delete(resp);
    /* the same advice as the C API */
    const cJSON *d = call(srv, c, "coupling_advice", cJSON_Parse("{\"scene\":\"x\"}"), 1, &resp);
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(d, "advice");
    CHECK(cJSON_GetArraySize(arr) == 1);
    const cJSON *first = cJSON_GetArrayItem(arr, 0);
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(first, "id");
    CHECK(cJSON_IsString(id) && strcmp(id->valuestring, "suggest:heat@slab") == 0);
    CHECK(strcmp(cJSON_GetObjectItemCaseSensitive(first, "class")->valuestring, "suggested") == 0);
    CHECK(cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(first, "apply_calls")));
    cJSON_Delete(resp);
    /* apply: the same scene as the operator calls applied directly */
    char *before = mcp_scene(srv, c);
    char *direct = before ? apply(before, "suggest:heat@slab", 0) : NULL;
    call(srv, c, "coupling_apply", cJSON_Parse("{\"scene\":\"x\",\"id\":\"suggest:heat@slab\"}"), 1,
         &resp);
    cJSON_Delete(resp);
    char *after = mcp_scene(srv, c);
    CHECK(direct && after && strcmp(direct, after) == 0);
    /* one undo step back */
    call(srv, c, "undo", cJSON_Parse("{\"scene\":\"x\"}"), 1, &resp);
    cJSON_Delete(resp);
    char *undone = mcp_scene(srv, c);
    CHECK(before && undone && strcmp(before, undone) == 0);
    /* dismiss, then it is gone from the list; unknown ids are refused */
    call(srv, c, "coupling_dismiss", cJSON_Parse("{\"scene\":\"x\",\"id\":\"suggest:heat@slab\"}"),
         1, &resp);
    cJSON_Delete(resp);
    d = call(srv, c, "coupling_advice", cJSON_Parse("{\"scene\":\"x\"}"), 1, &resp);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(d, "advice")) == 0);
    CHECK(cJSON_GetObjectItemCaseSensitive(d, "dismissed_hidden")->valueint == 1);
    cJSON_Delete(resp);
    call(srv, c, "coupling_apply", cJSON_Parse("{\"scene\":\"x\",\"id\":\"nothing\"}"), 0, &resp);
    cJSON_Delete(resp);
    printf("  MCP: coupling_advice, coupling_apply (equal to the direct operator calls), undo and "
           "coupling_dismiss\n");
    free(before);
    free(direct);
    free(after);
    free(undone);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: test_coupling_advice OUT_DIR\n");
        return 2;
    }
    RUN_TEST(test_wired);
    RUN_TEST(test_proposed);
    RUN_TEST(test_suggested);
    RUN_TEST(test_dismissal);
    Cap c;
    memset(&c, 0, sizeof c);
    c.ch.send = cap_send;
    hem_mutex_init(&c.lock);
    hem_cond_init(&c.cond);
    c.msgs = cJSON_CreateArray();
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = argv[1];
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
