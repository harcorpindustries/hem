/*
 * The world's energy budget across every coupling (hem/world.h, "energy budget"; docs/world.md,
 * "Energy bookkeeping").
 */
#include "hem/world.h"

#include "world/world_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

void hem_world_budget_start(HemWorld *w, int after_load) {
    (void)after_load;
    for (int ci = 0; w && ci < w->ncouples; ++ci) {
        w->couple[ci].startup = 0.0;
    }
    for (int m = 0; w && m < w->nmodules; ++m) {
        HemModuleStats st;
        hem_world_module_stats(w, m, &st);
        w->module[m].stored0 = st.energy_stored;
    }
}

int hem_world_coupling_count(const HemWorld *w) {
    return w ? w->ncouples : 0;
}

int hem_world_coupling_energy(const HemWorld *w, int coupling, HemCouplingEnergy *out) {
    if (!w || !out || coupling < 0 || coupling >= w->ncouples) {
        return -1;
    }
    const Couple *c = &w->couple[coupling];
    memset(out, 0, sizeof *out);
    snprintf(out->from, sizeof out->from, "%s", c->src >= 0 ? w->field[c->src].info.name : c->from);
    snprintf(out->to, sizeof out->to, "%s", c->dst >= 0 ? w->field[c->dst].info.name : c->to);
    out->environment = c->src < 0;
    const char *q = c->src >= 0 ? hem_world_field_quantity(w, c->src)
                                : (c->dst >= 0 ? hem_world_field_quantity(w, c->dst) : "");
    snprintf(out->quantity, sizeof out->quantity, "%s", q ? q : "");
    out->carries_energy = c->power;
    out->sent = c->st.energy_sent;
    out->received = c->st.energy_received;
    out->uncovered = c->power ? c->st.energy_sent - c->st.energy_received : 0.0;
    out->pending = hem_world_coupling_pending((HemWorld *)w, coupling);
    out->startup = c->power ? c->startup : 0.0;
    return 0;
}

int hem_world_module_energy(HemWorld *w, int module, HemModuleEnergy *out) {
    HemModuleStats st;
    if (!out || hem_world_module_stats(w, module, &st) != 0) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    out->stored = st.energy_stored;
    out->stored_change = st.energy_stored - w->module[module].stored0;
    out->in = st.energy_in;
    out->out = st.energy_out;
    out->lost = st.energy_lost;
    for (int ci = 0; ci < w->ncouples; ++ci) {
        const Couple *c = &w->couple[ci];
        if (!c->power) {
            continue;
        }
        if (c->src >= 0 && w->field[c->src].info.module == module) {
            out->sent += c->st.energy_sent;
            out->taken += c->st.energy_sent - c->startup + hem_world_coupling_pending(w, ci);
        }
        if (c->dst >= 0 && w->field[c->dst].info.module == module) {
            out->received += c->st.energy_received;
        }
    }
    return 0;
}

int hem_world_energy(HemWorld *w, HemWorldEnergy *out) {
    if (!w || !out) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    out->couplings = w->ncouples;
    for (int ci = 0; ci < w->ncouples; ++ci) {
        const Couple *c = &w->couple[ci];
        if (c->power) {
            ++out->energy_couplings;
            out->sent += c->st.energy_sent;
            out->received += c->st.energy_received;
            out->uncovered += c->st.energy_sent - c->st.energy_received;
            out->pending += hem_world_coupling_pending(w, ci);
        }
    }
    for (int m = 0; m < w->nmodules; ++m) {
        HemModuleEnergy e;
        if (hem_world_module_energy(w, m, &e) != 0) {
            return -1;
        }
        /* a module that sends: what it emitted beyond what its couplings took */
        if (e.sent != 0.0) {
            out->unaccounted += fabs(e.out - e.taken);
        }
        /* a module that receives: what was delivered beyond what it took in */
        if (e.received > e.in) {
            out->unaccounted += e.received - e.in;
        }
    }
    return 0;
}
