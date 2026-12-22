/*
 * The world: regions, modules, fields, couplings and the multi-rate scheduler (hem/world.h).
 */
#include "hem/world.h"

#include "hem/hem.h"
#include "world/quantities.h"
#include "world/transfer.h"
#include "world/world_internal.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int find_exact(const HemWorld *w, const char *name);
static int find_field_dir(const HemWorld *w, const char *name, int provided);

#define MAX_SUBSTEPS 10000000.0

int hem_world_fail(HemWorld *w, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(w->error, sizeof w->error, fmt, ap);
    va_end(ap);
    return -1;
}

#define set_error hem_world_fail

static int valid_name(const char *s) {
    if (!s || !*s || strlen(s) >= HEM_WORLD_NAME_MAX) {
        return 0;
    }
    for (const char *p = s; *p; ++p) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-')) {
            return 0;
        }
    }
    return 1;
}

HemWorld *hem_world_create(void) {
    HemWorld *w = (HemWorld *)calloc(1, sizeof *w);
    if (w) {
        w->declaring = -1;
        snprintf(w->frame[0].name, sizeof w->frame[0].name, "root");
        w->frame[0].rotation[0] = 1.0;
        w->nframes = 1;
    }
    return w;
}

void hem_world_destroy(HemWorld *w) {
    if (!w) {
        return;
    }
    for (int m = 0; m < w->nmodules; ++m) {
        if (w->module[m].state && w->module[m].cls.destroy) {
            w->module[m].cls.destroy(w->module[m].state);
        }
    }
    for (int f = 0; f < w->nfields; ++f) {
        free(w->field[f].data);
    }
    for (int c = 0; c < w->ncouples; ++c) {
        free(w->couple[c].acc);
        free(w->couple[c].start);
        free(w->couple[c].end);
        free(w->couple[c].blend);
    }
    free(w);
}

const char *hem_world_error(const HemWorld *w) {
    return w ? w->error : "no world";
}

static int grid_ok(const HemGridSpec *g) {
    double total = 1.0;
    for (int a = 0; a < 3; ++a) {
        if (!isfinite(g->origin[a]) || !(g->cell[a] > 0.0) || !isfinite(g->cell[a]) ||
            g->n[a] == 0 || g->n[a] > 1048576u) {
            return 0;
        }
        total *= (double)g->n[a] + 1.0;
    }
    return total <= 7e8;
}

int hem_world_add_region(HemWorld *w, const char *name, const HemGridSpec *grid) {
    if (!w || w->ready) {
        return w ? set_error(w, "regions must be added before setup") : -1;
    }
    if (!valid_name(name)) {
        return set_error(w, "region name '%s' is not valid (letters, digits, _ and -)",
                         name ? name : "");
    }
    if (!grid || !grid_ok(grid)) {
        return set_error(w,
                         "region '%s': bad grid (cells > 0, 1..1048576 per axis, at most "
                         "7e8 nodes)",
                         name);
    }
    if (w->nregions == HEM_WORLD_MAX_REGIONS) {
        return set_error(w, "too many regions (at most %d)", HEM_WORLD_MAX_REGIONS);
    }
    for (int r = 0; r < w->nregions; ++r) {
        if (strcmp(w->region[r].name, name) == 0) {
            return set_error(w, "region '%s' already exists", name);
        }
    }
    Region *r = &w->region[w->nregions];
    snprintf(r->name, sizeof r->name, "%s", name);
    r->g = *grid;
    return w->nregions++;
}

uint32_t hem_world_module_abi(void) {
    return HEM_MODULE_ABI_VERSION;
}

int hem_world_add_module(HemWorld *w, const HemModuleClass *cls, const char *name, int region,
                         const void *config) {
    if (!w || w->ready) {
        return w ? set_error(w, "modules must be added before setup") : -1;
    }
    if (!cls) {
        return set_error(w, "no module class");
    }
    if ((cls->abi_version >> 16) != HEM_MODULE_ABI_MAJOR) {
        return set_error(w,
                         "module class '%s' is built for module ABI %u.%u; this HEM has %u.%u "
                         "(rebuild it against this version)",
                         cls->name ? cls->name : "?", (unsigned)(cls->abi_version >> 16),
                         (unsigned)(cls->abi_version & 0xffffu), HEM_MODULE_ABI_MAJOR,
                         HEM_MODULE_ABI_MINOR);
    }
    /* every major-1 class has at least the callbacks up to destroy */
    const size_t v1 = offsetof(HemModuleClass, destroy) + sizeof cls->destroy;
    if (cls->struct_size < v1 || cls->struct_size > 65536u) {
        return set_error(w, "module class '%s': struct_size %u is not a module class",
                         cls->name ? cls->name : "?", (unsigned)cls->struct_size);
    }
    HemModuleClass copy;
    memset(&copy, 0, sizeof copy); /* callbacks an older module does not have stay NULL */
    memcpy(&copy, cls, cls->struct_size < sizeof copy ? cls->struct_size : sizeof copy);
    if (!copy.create || !copy.destroy) {
        return set_error(w, "module class '%s' needs create and destroy",
                         copy.name ? copy.name : "?");
    }
    if (!valid_name(name)) {
        return set_error(w, "module name '%s' is not valid", name ? name : "");
    }
    if (region < 0 || region >= w->nregions) {
        return set_error(w, "module '%s': no region %d", name, region);
    }
    if (w->nmodules == HEM_WORLD_MAX_MODULES) {
        return set_error(w, "too many modules (at most %d)", HEM_WORLD_MAX_MODULES);
    }
    for (int m = 0; m < w->nmodules; ++m) {
        if (strcmp(w->module[m].name, name) == 0) {
            return set_error(w, "module '%s' already exists", name);
        }
    }
    char err[256] = "";
    if (copy.validate && copy.validate(config, err, sizeof err) != 0) {
        return set_error(w, "module '%s': %s", name, err[0] ? err : "invalid configuration");
    }
    const int idx = w->nmodules;
    Module *m = &w->module[idx];
    memset(m, 0, sizeof *m);
    snprintf(m->name, sizeof m->name, "%s", name);
    m->cls = copy;
    m->region = region;
    m->scale[0] = m->scale[1] = m->scale[2] = 1.0;
    void *state = NULL;
    if (copy.create(w, idx, config, &state, err, sizeof err) != 0) {
        if (state) {
            copy.destroy(state);
        }
        memset(m, 0, sizeof *m);
        return set_error(w, "module '%s': %s", name, err[0] ? err : "could not be created");
    }
    m->state = state;
    ++w->nmodules;
    return idx;
}

static int add_field(HemWorld *w, int module, const char *name, const char *unit,
                     HemFieldLocation loc, int comps, int provided) {
    if (!w) {
        return -1;
    }
    if (w->declaring != module || module < 0 || module >= w->nmodules) {
        return set_error(w, "fields are declared from the module's declare callback");
    }
    const Module *m = &w->module[module];
    if (!valid_name(name)) {
        return set_error(w, "module '%s': field name '%s' is not valid", m->name, name ? name : "");
    }
    int dims[7];
    if (hem_unit_parse(unit, dims) != 0 || strlen(unit) >= sizeof w->field[0].info.unit) {
        return set_error(w, "field '%s.%s': unit '%s' is not understood", m->name, name,
                         unit ? unit : "");
    }
    if ((int)loc < HEM_LOC_CELL || (int)loc > HEM_LOC_FACE) {
        return set_error(w, "field '%s.%s': bad location", m->name, name);
    }
    if ((loc == HEM_LOC_EDGE || loc == HEM_LOC_FACE) && comps != 3) {
        return set_error(w, "field '%s.%s': edge and face fields have 3 components", m->name, name);
    }
    if (comps < 1 || comps > 16) {
        return set_error(w, "field '%s.%s': 1 to 16 components", m->name, name);
    }
    if (w->nfields == HEM_WORLD_MAX_FIELDS) {
        return set_error(w, "too many fields (at most %d)", HEM_WORLD_MAX_FIELDS);
    }
    char full[HEM_WORLD_NAME_MAX];
    if (strlen(m->name) + 1 + strlen(name) >= sizeof full) {
        return set_error(w, "field name '%s.%s' is too long", m->name, name);
    }
    {
        /* lengths checked above (snprintf would draw a truncation warning) */
        const size_t lm = strlen(m->name), ln = strlen(name);
        memcpy(full, m->name, lm);
        full[lm] = '.';
        memcpy(full + lm + 1, name, ln + 1);
    }
    if (find_exact(w, full) >= 0) {
        return set_error(w, "field '%s' is declared twice", full);
    }
    Field *f = &w->field[w->nfields];
    memset(f, 0, sizeof *f);
    snprintf(f->info.name, sizeof f->info.name, "%s", full);
    snprintf(f->info.unit, sizeof f->info.unit, "%s", unit);
    f->info.location = loc;
    f->info.components = comps;
    f->info.region = m->region;
    f->info.module = module;
    f->info.provided = provided;
    const HemSamples s = hem_samples(&w->region[m->region].g, loc, 0);
    for (int a = 0; a < 3; ++a) {
        f->info.count[a] = s.count[a];
    }
    /* edge / face components differ in count: store the largest box per component */
    size_t per = 0;
    for (int c = 0; c < comps; ++c) {
        const HemSamples sc = hem_samples(&w->region[m->region].g, loc, c);
        per += hem_samples_total(&sc);
    }
    f->info.values = per;
    memcpy(f->dims, dims, sizeof dims);
    f->coupling = -1;
    return w->nfields++;
}

int hem_world_provide(HemWorld *w, int module, const char *name, const char *unit,
                      HemFieldLocation location, int components) {
    return add_field(w, module, name, unit, location, components, 1);
}

int hem_world_require(HemWorld *w, int module, const char *name, const char *unit,
                      HemFieldLocation location, int components) {
    return add_field(w, module, name, unit, location, components, 0);
}

int hem_world_couple(HemWorld *w, const HemCouplingDesc *d) {
    if (!w) {
        return -1;
    }
    if (w->ready) {
        return set_error(w, "couplings must be added before setup");
    }
    if (!d || !d->from || !d->to || strlen(d->from) >= sizeof w->couple[0].from ||
        strlen(d->to) >= sizeof w->couple[0].to) {
        return set_error(w, "coupling needs 'from' and 'to' fields");
    }
    if ((int)d->kind < HEM_COUPLE_DIRECT || (int)d->kind > HEM_COUPLE_PICARD ||
        (int)d->transfer < HEM_TRANSFER_TRILINEAR || (int)d->transfer > HEM_TRANSFER_CONSERVATIVE) {
        return set_error(w, "coupling %s -> %s: bad kind or transfer", d->from, d->to);
    }
    if (!isfinite(d->fill) || d->max_iterations < 0 || d->max_iterations > 1000 ||
        !(d->tolerance >= 0.0) || !(d->theta >= 0.0 && d->theta <= 1.0)) {
        return set_error(w, "coupling %s -> %s: bad fill, iterations, tolerance or theta", d->from,
                         d->to);
    }
    if (w->ncouples == HEM_WORLD_MAX_COUPLES) {
        return set_error(w, "too many couplings (at most %d)", HEM_WORLD_MAX_COUPLES);
    }
    Couple *c = &w->couple[w->ncouples];
    memset(c, 0, sizeof *c);
    c->d = *d;
    snprintf(c->from, sizeof c->from, "%s", d->from);
    snprintf(c->to, sizeof c->to, "%s", d->to);
    c->d.from = c->from;
    c->d.to = c->to;
    if (c->d.max_iterations == 0) {
        c->d.max_iterations = 20;
    }
    if (c->d.tolerance == 0.0) {
        c->d.tolerance = 1e-6;
    }
    if (c->d.theta == 0.0) {
        c->d.theta = 0.5;
    }
    c->src = c->dst = -1;
    return w->ncouples++;
}

static const int k_power_density[7] = {1, -1, -3, 0, 0, 0, 0}; /* W/m^3 */

static int wire(HemWorld *w) {
    for (int ci = 0; ci < w->ncouples; ++ci) {
        Couple *c = &w->couple[ci];
        c->src = find_field_dir(w, c->from, 1);
        c->dst = find_field_dir(w, c->to, 0);
        if (c->src < 0 || !w->field[c->src].info.provided) {
            return set_error(w, "coupling %s -> %s: no module provides '%s'", c->from, c->to,
                             c->from);
        }
        if (c->dst < 0 || w->field[c->dst].info.provided) {
            return set_error(w, "coupling %s -> %s: no module requires '%s'", c->from, c->to,
                             c->to);
        }
        Field *fs = &w->field[c->src], *fd = &w->field[c->dst];
        if (memcmp(fs->dims, fd->dims, sizeof fs->dims) != 0) {
            return set_error(w, "coupling %s -> %s: units differ ('%s' and '%s')", c->from, c->to,
                             fs->info.unit, fd->info.unit);
        }
        if (fs->info.components != fd->info.components) {
            return set_error(w, "coupling %s -> %s: %d and %d components", c->from, c->to,
                             fs->info.components, fd->info.components);
        }
        if (c->d.transfer == HEM_TRANSFER_CONSERVATIVE &&
            (fs->info.location != HEM_LOC_CELL || fd->info.location != HEM_LOC_CELL)) {
            return set_error(w,
                             "coupling %s -> %s: conservative transfer needs cell-centred "
                             "fields",
                             c->from, c->to);
        }
        if (fd->coupling >= 0) {
            return set_error(w, "'%s' is filled by two couplings", c->to);
        }
        if (fs->info.module == fd->info.module) {
            return set_error(w, "coupling %s -> %s: a module cannot feed itself", c->from, c->to);
        }
        fd->coupling = ci;
        c->power = fs->info.location == HEM_LOC_CELL && fs->info.components == 1 &&
                   memcmp(fs->dims, k_power_density, sizeof fs->dims) == 0;
        if (c->d.kind == HEM_COUPLE_PICARD) {
            w->module[fs->info.module].picard = 1;
            w->module[fd->info.module].picard = 1;
        }
    }
    for (int f = 0; f < w->nfields; ++f) {
        Field *fd = &w->field[f];
        if (fd->info.provided || fd->coupling >= 0) {
            continue;
        }
        /* an environment quantity with no coupling comes from the environment */
        const char *dot = strchr(fd->info.name, '.');
        const char *q = dot ? dot + 1 : fd->info.name;
        int comps = 0;
        const char *unit = hem_environment_unit(q, &comps);
        if (!unit) {
            return set_error(w, "'%s' is required but no coupling provides it", fd->info.name);
        }
        int dims[7];
        hem_unit_parse(unit, dims);
        if (memcmp(dims, fd->dims, sizeof dims) != 0 || fd->info.components != comps) {
            return set_error(w,
                             "'%s' would come from the environment, which gives it in %s with "
                             "%d component(s)",
                             fd->info.name, unit, comps);
        }
        if (w->ncouples == HEM_WORLD_MAX_COUPLES) {
            return set_error(w, "too many couplings (at most %d)", HEM_WORLD_MAX_COUPLES);
        }
        Couple *c = &w->couple[w->ncouples];
        memset(c, 0, sizeof *c);
        snprintf(c->env, sizeof c->env, "%s", q);
        snprintf(c->from, sizeof c->from, "environment.%s", q);
        snprintf(c->to, sizeof c->to, "%s", fd->info.name);
        c->d.from = c->from;
        c->d.to = c->to;
        c->d.kind = HEM_COUPLE_DIRECT;
        c->src = -1;
        c->dst = f;
        fd->coupling = w->ncouples++;
    }
    for (int m = 0; m < w->nmodules; ++m) {
        if (w->module[m].picard && (!w->module[m].cls.checkpoint || !w->module[m].cls.restore)) {
            return set_error(w,
                             "module '%s' is in a Picard coupling but cannot checkpoint and "
                             "restore",
                             w->module[m].name);
        }
    }
    for (int ci = 0; ci < w->ncouples; ++ci) {
        const Couple *c = &w->couple[ci];
        if (c->d.kind == HEM_COUPLE_TIME_AVERAGED &&
            w->module[w->field[c->src].info.module].picard) {
            return set_error(w,
                             "coupling %s -> %s: a module in a Picard group cannot provide "
                             "a time-averaged field",
                             c->from, c->to);
        }
    }
    return 0;
}

int hem_world_setup(HemWorld *w) {
    if (!w) {
        return -1;
    }
    if (w->ready) {
        return set_error(w, "the world is already set up");
    }
    if (w->nmodules == 0) {
        return set_error(w, "the world has no modules");
    }
    char err[256];
    for (int m = 0; m < w->nmodules; ++m) {
        if (w->module[m].cls.declare) {
            err[0] = 0;
            w->declaring = m;
            const int rc = w->module[m].cls.declare(w->module[m].state, w, m, err, sizeof err);
            w->declaring = -1;
            if (rc != 0) {
                if (err[0]) {
                    set_error(w, "module '%s': %s", w->module[m].name, err);
                }
                return -1;
            }
        }
    }
    if (wire(w) != 0) {
        return -1;
    }
    for (int f = 0; f < w->nfields; ++f) {
        w->field[f].data = (float *)calloc(w->field[f].info.values, sizeof(float));
        if (!w->field[f].data) {
            return set_error(w, "out of memory for field '%s'", w->field[f].info.name);
        }
    }
    for (int ci = 0; ci < w->ncouples; ++ci) {
        Couple *c = &w->couple[ci];
        if (c->src < 0) {
            continue; /* filled from the environment: no buffers of its own */
        }
        const size_t ns = w->field[c->src].info.values;
        if (c->d.kind == HEM_COUPLE_TIME_AVERAGED) {
            c->acc = (float *)calloc(ns, sizeof(float));
            if (!c->acc) {
                return set_error(w, "out of memory");
            }
        }
        if (c->d.kind == HEM_COUPLE_PICARD) {
            c->start = (float *)calloc(ns, sizeof(float));
            c->end = (float *)calloc(ns, sizeof(float));
            c->blend = (float *)calloc(ns, sizeof(float));
            if (!c->start || !c->end || !c->blend) {
                return set_error(w, "out of memory");
            }
        }
    }
    /* environment quantities are there before the modules set up */
    for (int ci = 0; ci < w->ncouples; ++ci) {
        if (w->couple[ci].env[0] &&
            hem_world_fill_environment(w, w->couple[ci].dst, w->couple[ci].env) != 0) {
            return -1;
        }
    }
    for (int m = 0; m < w->nmodules; ++m) {
        if (w->module[m].cls.setup) {
            err[0] = 0;
            if (w->module[m].cls.setup(w->module[m].state, w, err, sizeof err) != 0) {
                return set_error(w, "module '%s': %s", w->module[m].name,
                                 err[0] ? err : "setup failed");
            }
        }
    }
    w->ready = 1;
    w->error[0] = 0;
    hem_world_budget_start(w, 0);
    return 0;
}

/* ------------------------------------------------------------------ exchange */

/* Move `values` laid out like field fs (a buffer the size of fs's data) into field fd. */
static int move(HemWorld *w, const Couple *c, const float *values) {
    const Field *fs = &w->field[c->src];
    Field *fd = &w->field[c->dst];
    const HemGridSpec *gs = &w->region[fs->info.region].g;
    const HemGridSpec *gd = &w->region[fd->info.region].g;
    size_t os = 0, od = 0;
    for (int comp = 0; comp < fs->info.components; ++comp) {
        const int cs = fs->info.location >= HEM_LOC_EDGE ? comp : 0;
        const int cd = fd->info.location >= HEM_LOC_EDGE ? comp : 0;
        const HemSamples ss = hem_samples(gs, fs->info.location, cs);
        const HemSamples sd = hem_samples(gd, fd->info.location, cd);
        if (hem_transfer(&ss, values + os, &sd, fd->data + od, c->d.transfer, c->d.fill) != 0) {
            return set_error(w, "coupling %s -> %s: transfer not supported", c->from, c->to);
        }
        os += hem_samples_total(&ss);
        od += hem_samples_total(&sd);
    }
    /* each module's own units: through SI */
    const double ratio = hem_world_field_factor(w, c->src) / hem_world_field_factor(w, c->dst);
    if (ratio != 1.0) {
        for (size_t q = 0; q < fd->info.values; ++q) {
            fd->data[q] = (float)(fd->data[q] * ratio);
        }
    }
    return 0;
}

static double power_of(HemWorld *w, int field, const float *values) {
    const Field *f = &w->field[field];
    const HemSamples s = hem_samples(&w->region[f->info.region].g, f->info.location, 0);
    return hem_cell_integral(&s, values) * hem_world_field_factor(w, field);
}

double hem_world_coupling_pending(HemWorld *w, int coupling) {
    if (!w || coupling < 0 || coupling >= w->ncouples) {
        return 0.0;
    }
    const Couple *c = &w->couple[coupling];
    if (!c->power || c->d.kind != HEM_COUPLE_TIME_AVERAGED || !c->acc || !(c->acc_t > 0.0)) {
        return 0.0;
    }
    return power_of(w, c->src, c->acc); /* acc is the integral over the window so far */
}

static int refresh(HemWorld *w, int field) {
    Field *f = &w->field[field];
    const Module *m = &w->module[f->info.module];
    f->pending = 0;
    if (m->cls.provide && m->cls.provide(m->state, w, field) != 0) {
        return set_error(w, "module '%s' could not provide '%s'", m->name, f->info.name);
    }
    return 0;
}

void hem_world_field_pending(HemWorld *w, int field) {
    if (w && field >= 0 && field < w->nfields) {
        w->field[field].pending = 1;
    }
}

/* A field about to be read from outside the exchange: its newest values first. */
static int current(HemWorld *w, int field) {
    return w->field[field].pending ? refresh(w, field) : 0;
}

int hem_world_sync(HemWorld *w) {
    int rc = 0;
    for (int f = 0; w && f < w->nfields; ++f) {
        rc |= current(w, f);
    }
    return rc ? -1 : 0;
}

static int deliver(HemWorld *w, int ci, const float *values, double dt) {
    Couple *c = &w->couple[ci];
    if (move(w, c, values) != 0) {
        return -1;
    }
    const Field *fd = &w->field[c->dst];
    const Module *m = &w->module[fd->info.module];
    if (m->cls.accept && m->cls.accept(m->state, w, c->dst) != 0) {
        return set_error(w, "module '%s' did not accept '%s'", m->name, fd->info.name);
    }
    if (c->power) {
        c->st.energy_sent += power_of(w, c->src, values) * dt;
        c->st.energy_received += power_of(w, c->dst, fd->data) * dt;
    }
    ++c->st.exchanges;
    return 0;
}

/* Advance one module over [t, t + dt] in sub-steps; time averages of its fields accumulate. */
static int advance_module(HemWorld *w, int mi, double t, double dt) {
    Module *m = &w->module[mi];
    if (!m->cls.advance) {
        return 0;
    }
    /* the module counts time in its own unit */
    const double T = m->scale[1];
    double sdt = m->cls.stable_dt ? m->cls.stable_dt(m->state) * T : 0.0;
    double nsub = 1.0;
    if (sdt > 0.0 && isfinite(sdt)) {
        nsub = ceil(dt / sdt * (1.0 - 1e-12));
        if (nsub < 1.0) {
            nsub = 1.0;
        }
    }
    if (nsub > MAX_SUBSTEPS) {
        return set_error(w, "module '%s' would need %.3g steps in one window of %g s", m->name,
                         nsub, dt);
    }
    const long n = (long)nsub;
    const double h = dt / (double)n;
    char err[256];
    for (long s = 0; s < n; ++s) {
        err[0] = 0;
        if (m->cls.advance(m->state, w, (t + (double)s * h) / T, h / T, err, sizeof err) != 0) {
            return set_error(w, "module '%s': %s", m->name, err[0] ? err : "advance failed");
        }
        for (int ci = 0; ci < w->ncouples; ++ci) {
            Couple *c = &w->couple[ci];
            if (c->d.kind != HEM_COUPLE_TIME_AVERAGED || w->field[c->src].info.module != mi) {
                continue;
            }
            if (refresh(w, c->src) != 0) {
                return -1;
            }
            const Field *f = &w->field[c->src];
            for (size_t q = 0; q < f->info.values; ++q) {
                c->acc[q] += (float)(f->data[q] * h);
            }
            c->acc_t += h;
        }
    }
    return 0;
}

static int picard_window(HemWorld *w, double dt) {
    int any = 0;
    for (int m = 0; m < w->nmodules; ++m) {
        any |= w->module[m].picard;
    }
    if (!any) {
        return 0;
    }
    void *blob[HEM_WORLD_MAX_MODULES];
    size_t size[HEM_WORLD_MAX_MODULES];
    memset(blob, 0, sizeof blob);
    int rc = 0;
    for (int ci = 0; ci < w->ncouples && rc == 0; ++ci) {
        Couple *c = &w->couple[ci];
        if (c->d.kind != HEM_COUPLE_PICARD) {
            continue;
        }
        rc = refresh(w, c->src);
        if (rc == 0) {
            const size_t bytes = w->field[c->src].info.values * sizeof(float);
            memcpy(c->start, w->field[c->src].data, bytes);
            memcpy(c->end, w->field[c->src].data, bytes);
        }
    }
    for (int m = 0; m < w->nmodules && rc == 0; ++m) {
        if (w->module[m].picard &&
            w->module[m].cls.checkpoint(w->module[m].state, &blob[m], &size[m]) != 0) {
            rc = set_error(w, "module '%s' could not checkpoint", w->module[m].name);
        }
    }
    int max_it = 1;
    for (int ci = 0; ci < w->ncouples; ++ci) {
        if (w->couple[ci].d.kind == HEM_COUPLE_PICARD && w->couple[ci].d.max_iterations > max_it) {
            max_it = w->couple[ci].d.max_iterations;
        }
    }
    for (int it = 0; it < max_it && rc == 0; ++it) {
        if (it > 0) {
            for (int m = 0; m < w->nmodules && rc == 0; ++m) {
                if (w->module[m].picard &&
                    w->module[m].cls.restore(w->module[m].state, blob[m], size[m]) != 0) {
                    rc = set_error(w, "module '%s' could not restore", w->module[m].name);
                }
            }
        }
        /* exchange the blend of start and current end estimate, then advance the group */
        for (int ci = 0; ci < w->ncouples && rc == 0; ++ci) {
            Couple *c = &w->couple[ci];
            if (c->d.kind != HEM_COUPLE_PICARD) {
                continue;
            }
            const double th = c->d.theta;
            for (size_t q = 0; q < w->field[c->src].info.values; ++q) {
                c->blend[q] = (float)((1.0 - th) * c->start[q] + th * c->end[q]);
            }
            /* energy and exchanges are counted once, for the iteration that stands (below) */
            const HemCouplingStats before = c->st;
            rc = deliver(w, ci, c->blend, dt);
            c->st.energy_sent = before.energy_sent;
            c->st.energy_received = before.energy_received;
            c->st.exchanges = before.exchanges;
        }
        for (int m = 0; m < w->nmodules && rc == 0; ++m) {
            if (w->module[m].picard) {
                rc = advance_module(w, m, w->t, dt);
            }
        }
        double change = 0.0;
        int done = 1;
        for (int ci = 0; ci < w->ncouples && rc == 0; ++ci) {
            Couple *c = &w->couple[ci];
            if (c->d.kind != HEM_COUPLE_PICARD) {
                continue;
            }
            rc = refresh(w, c->src);
            const float *now = w->field[c->src].data;
            double dmax = 0.0, vmax = 0.0;
            for (size_t q = 0; q < w->field[c->src].info.values; ++q) {
                dmax = fmax(dmax, fabs((double)now[q] - c->end[q]));
                vmax = fmax(vmax, fabs((double)now[q]));
            }
            const double rel = vmax > 0.0 ? dmax / vmax : dmax;
            memcpy(c->end, now, w->field[c->src].info.values * sizeof(float));
            c->st.last_change = rel;
            ++c->st.iterations;
            if (rel > c->d.tolerance) {
                done = 0;
            }
            change = fmax(change, rel);
        }
        if (rc == 0 && (done || it + 1 == max_it)) {
            if (!done) {
                HEM_WARN("world: Picard coupling did not converge in %d iterations (change %.3g)",
                         max_it, change);
            }
            /* count the energy of the exchange that stands */
            for (int ci = 0; ci < w->ncouples; ++ci) {
                Couple *c = &w->couple[ci];
                if (c->d.kind == HEM_COUPLE_PICARD) {
                    if (c->power) {
                        c->st.energy_sent += power_of(w, c->src, c->blend) * dt;
                        c->st.energy_received += power_of(w, c->dst, w->field[c->dst].data) * dt;
                    }
                    ++c->st.exchanges;
                }
            }
            break;
        }
    }
    for (int m = 0; m < w->nmodules; ++m) {
        free(blob[m]);
    }
    return rc;
}

int hem_world_step(HemWorld *w, double dt) {
    if (!w) {
        return -1;
    }
    if (!w->ready) {
        return set_error(w, "set the world up before stepping");
    }
    if (!(dt > 0.0) || !isfinite(dt)) {
        return set_error(w, "window length must be a positive number of seconds");
    }
    for (int ci = 0; ci < w->ncouples; ++ci) {
        Couple *c = &w->couple[ci];
        if (c->env[0]) {
            const Field *fe = &w->field[c->dst];
            const Module *me = &w->module[fe->info.module];
            if (hem_world_fill_environment(w, c->dst, c->env) != 0) {
                return -1;
            }
            if (me->cls.accept && me->cls.accept(me->state, w, c->dst) != 0) {
                return set_error(w, "module '%s' did not accept '%s'", me->name, fe->info.name);
            }
            ++c->st.exchanges;
        } else if (c->d.kind == HEM_COUPLE_DIRECT) {
            if (refresh(w, c->src) != 0 || deliver(w, ci, w->field[c->src].data, dt) != 0) {
                return -1;
            }
        } else if (c->d.kind == HEM_COUPLE_TIME_AVERAGED) {
            const Field *f = &w->field[c->src];
            if (c->have_avg && c->acc_t > 0.0) {
                for (size_t q = 0; q < f->info.values; ++q) {
                    c->acc[q] = (float)(c->acc[q] / c->acc_t);
                }
                if (deliver(w, ci, c->acc, dt) != 0) {
                    return -1;
                }
            } else {
                const double before = c->st.energy_sent;
                if (refresh(w, c->src) != 0 || deliver(w, ci, f->data, dt) != 0) {
                    return -1;
                }
                c->startup += c->st.energy_sent - before;
            }
            memset(c->acc, 0, f->info.values * sizeof(float));
            c->acc_t = 0.0;
            c->have_avg = 1;
        }
    }
    for (int m = 0; m < w->nmodules; ++m) {
        if (!w->module[m].picard && advance_module(w, m, w->t, dt) != 0) {
            return -1;
        }
    }
    if (picard_window(w, dt) != 0) {
        return -1;
    }
    w->t += dt;
    return 0;
}

double hem_world_time(const HemWorld *w) {
    return w ? w->t : 0.0;
}

/* ------------------------------------------------------------------ queries */

int hem_world_field_count(const HemWorld *w) {
    return w ? w->nfields : 0;
}

static int find_exact(const HemWorld *w, const char *name) {
    for (int f = 0; f < w->nfields; ++f) {
        if (strcmp(w->field[f].info.name, name) == 0) {
            return f;
        }
    }
    return -1;
}

/* A field by "module.field", where field may also be a catalogue quantity the module has a port
 * for ("heat.temperature" is heat.T): provided 1 a published field, 0 a needed one, -1 either
 * (published first). */
static int find_field_dir(const HemWorld *w, const char *name, int provided) {
    if (!w || !name) {
        return -1;
    }
    const int f = find_exact(w, name);
    if (f >= 0) {
        return f;
    }
    const char *dot = strchr(name, '.');
    if (!dot || (size_t)(dot - name) >= HEM_WORLD_NAME_MAX) {
        return -1;
    }
    for (int m = 0; m < w->nmodules; ++m) {
        const Module *md = &w->module[m];
        if (strlen(md->name) != (size_t)(dot - name) || strncmp(md->name, name, dot - name) != 0) {
            continue;
        }
        const char *local = hem_field_port_resolve(md->cls.name, dot + 1, provided);
        char full[2 * HEM_WORLD_NAME_MAX];
        if (!local) {
            return -1;
        }
        snprintf(full, sizeof full, "%s.%s", md->name, local);
        return find_exact(w, full);
    }
    return -1;
}

int hem_world_find_field(const HemWorld *w, const char *name) {
    return find_field_dir(w, name, -1);
}

int hem_world_field_info(const HemWorld *w, int field, HemFieldInfo *out) {
    if (!w || !out || field < 0 || field >= w->nfields) {
        return -1;
    }
    *out = w->field[field].info;
    return 0;
}

float *hem_world_field_data(HemWorld *w, int field) {
    if (!w || field < 0 || field >= w->nfields) {
        return NULL;
    }
    current(w, field); /* a failure is in the world's error; the last values stay */
    return w->field[field].data;
}

int hem_world_field_set_gpu(HemWorld *w, int field, void *gpu_buffer) {
    if (!w || field < 0 || field >= w->nfields) {
        return -1;
    }
    w->field[field].info.gpu_buffer = gpu_buffer;
    return 0;
}

int hem_world_module_stats(HemWorld *w, int module, HemModuleStats *out) {
    if (!w || !out || module < 0 || module >= w->nmodules) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    if (w->module[module].cls.stats) {
        w->module[module].cls.stats(w->module[module].state, out);
    }
    return 0;
}

int hem_world_coupling_stats(const HemWorld *w, int coupling, HemCouplingStats *out) {
    if (!w || !out || coupling < 0 || coupling >= w->ncouples) {
        return -1;
    }
    *out = w->couple[coupling].st;
    return 0;
}

void *hem_world_module_state(HemWorld *w, int module) {
    if (!w || module < 0 || module >= w->nmodules) {
        return NULL;
    }
    return w->module[module].state;
}

const HemGridSpec *hem_world_region_grid(const HemWorld *w, int region) {
    if (!w || region < 0 || region >= w->nregions) {
        return NULL;
    }
    return &w->region[region].g;
}

int hem_world_module_count(const HemWorld *w) {
    return w ? w->nmodules : 0;
}

const char *hem_world_module_name(const HemWorld *w, int module) {
    return w && module >= 0 && module < w->nmodules ? w->module[module].name : "";
}

int hem_world_field_at(HemWorld *w, int field, int component, const double p[3], double *out) {
    if (!w || !out || !p || field < 0 || field >= w->nfields) {
        return -1;
    }
    const Field *f = &w->field[field];
    if (component < 0 || component >= f->info.components || !f->data || current(w, field) != 0) {
        return -1;
    }
    const HemGridSpec *g = &w->region[f->info.region].g;
    const int staggered = f->info.location >= HEM_LOC_EDGE;
    size_t off = 0;
    for (int k = 0; k < component; ++k) {
        const HemSamples sk = hem_samples(g, f->info.location, staggered ? k : 0);
        off += hem_samples_total(&sk);
    }
    const HemSamples s = hem_samples(g, f->info.location, staggered ? component : 0);
    size_t idx[3];
    for (int a = 0; a < 3; ++a) {
        double q = floor((p[a] - s.origin[a]) / s.cell[a] - s.off[a] + 0.5);
        q = q < 0.0 ? 0.0 : (q > (double)(s.count[a] - 1) ? (double)(s.count[a] - 1) : q);
        idx[a] = (size_t)q;
    }
    const size_t q = idx[0] + s.count[0] * (idx[1] + s.count[1] * idx[2]);
    *out = (double)f->data[off + q] * hem_world_field_factor(w, field);
    return 0;
}
