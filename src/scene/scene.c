#include "hem/scene.h"

#include "scene/scene_world.h"

#include "io/text_safe.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEM_PI 3.14159265358979323846

/* The monitor layout keeps its 1.0 size: photon detector fields took the reserved space. */
_Static_assert(sizeof(HemMonitor) == 168, "HemMonitor must keep its size");

static void set_err(char *err, size_t n, const char *fmt, ...) {
    if (!err || n == 0) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

static void copy_name(char dst[HEM_NAME_MAX], const char *src) {
    hem_utf8_copy(dst, HEM_NAME_MAX, src); /* never inside a character */
}

void hem_scene_init(HemScene *s) {
    memset(s, 0, sizeof *s);
    snprintf(s->name, sizeof s->name, "untitled");
    s->courant = 0.99;
    for (int i = 0; i < 6; ++i) {
        s->boundary[i] = HEM_BC_PEC;
    }
    s->pml.cells = 10;
    s->pml.order = 3.0;
    s->pml.sigma_factor = 1.0;
    s->pml.kappa_max = 1.0;
    s->pml.alpha_max = 0.05;
    HemMaterial vac;
    memset(&vac, 0, sizeof vac);
    copy_name(vac.name, "vacuum");
    vac.eps_r = 1.0;
    vac.mu_r = 1.0;
    hem_scene_add_material(s, &vac);
    HemMaterial pec = vac;
    copy_name(pec.name, "pec");
    pec.pec = 1;
    hem_scene_add_material(s, &pec);
}

void hem_scene_free(HemScene *s) {
    for (int i = 0; i < s->n_shapes; ++i) {
        hem_mesh_release(s->shapes[i].mesh);
    }
    free(s->materials);
    free(s->shapes);
    free(s->sources);
    free(s->probes);
    free(s->monitors);
    free(s->ports);
    if (s->particles) {
        free(s->particles->species);
        free(s->particles->sources);
        if (s->particles->collisions) {
            free(s->particles->collisions->sets);
            free(s->particles->collisions);
        }
        if (s->particles->emission) {
            free(s->particles->emission->rules);
            free(s->particles->emission);
        }
        free(s->particles);
    }
    hem_scene_world_free(s->world);
    free(s->design);
    memset(s, 0, sizeof *s);
}

static int grow(void **ptr, int *cap, int count, size_t elem) {
    if (count < *cap) {
        return 0;
    }
    int ncap = *cap ? *cap * 2 : 8;
    void *p = realloc(*ptr, (size_t)ncap * elem);
    if (!p) {
        return -1;
    }
    *ptr = p;
    *cap = ncap;
    return 0;
}

int hem_scene_add_material(HemScene *s, const HemMaterial *m) {
    if (s->n_materials >= HEM_MAX_MATERIALS ||
        grow((void **)&s->materials, &s->cap_materials, s->n_materials, sizeof *m) != 0) {
        return -1;
    }
    /* memcpy, not assignment: padding bytes are copied too, so equal materials compare equal
     * byte for byte (struct assignment may leave the padding of the destination as it was) */
    memcpy(&s->materials[s->n_materials], m, sizeof *m);
    return s->n_materials++;
}

int hem_scene_find_material(const HemScene *s, const char *name) {
    for (int i = 0; i < s->n_materials; ++i) {
        if (strcmp(s->materials[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

int hem_scene_add_shape(HemScene *s, const HemShape *shape) {
    if (grow((void **)&s->shapes, &s->cap_shapes, s->n_shapes, sizeof *shape) != 0) {
        return -1;
    }
    s->shapes[s->n_shapes] = *shape;
    hem_mesh_retain(shape->mesh);
    return s->n_shapes++;
}

int hem_scene_add_source(HemScene *s, const HemSource *src) {
    if (grow((void **)&s->sources, &s->cap_sources, s->n_sources, sizeof *src) != 0) {
        return -1;
    }
    s->sources[s->n_sources] = *src;
    return s->n_sources++;
}

int hem_scene_add_probe(HemScene *s, const HemProbe *probe) {
    if (grow((void **)&s->probes, &s->cap_probes, s->n_probes, sizeof *probe) != 0) {
        return -1;
    }
    s->probes[s->n_probes] = *probe;
    return s->n_probes++;
}

int hem_scene_add_monitor(HemScene *s, const HemMonitor *m) {
    if (grow((void **)&s->monitors, &s->cap_monitors, s->n_monitors, sizeof *m) != 0) {
        return -1;
    }
    s->monitors[s->n_monitors] = *m;
    return s->n_monitors++;
}

int hem_scene_add_port(HemScene *s, const HemPort *p) {
    if (s->n_ports >= HEM_MAX_PORTS ||
        grow((void **)&s->ports, &s->cap_ports, s->n_ports, sizeof *p) != 0) {
        return -1;
    }
    s->ports[s->n_ports] = *p;
    return s->n_ports++;
}

/* ------------------------------------------------------------- editing */

/* ---------------------------------------------------------------- particles */

HemParticles *hem_scene_particles(HemScene *s) {
    if (!s->particles) {
        HemParticles *p = (HemParticles *)calloc(1, sizeof *p);
        if (!p) {
            return NULL;
        }
        p->max = HEM_PARTICLES_DEFAULT_MAX;
        p->seed = 1u;
        s->particles = p;
    }
    return s->particles;
}

int hem_scene_has_particles(const HemScene *s) {
    return s && s->particles && s->particles->n_species > 0;
}

int hem_scene_add_species(HemScene *s, const HemSpecies *sp) {
    HemParticles *p = hem_scene_particles(s);
    if (!p || p->n_species >= HEM_MAX_SPECIES ||
        grow((void **)&p->species, &p->cap_species, p->n_species, sizeof *sp) != 0) {
        return -1;
    }
    p->species[p->n_species] = *sp;
    return p->n_species++;
}

int hem_scene_find_species(const HemScene *s, const char *name) {
    if (!s->particles || !name) {
        return -1;
    }
    for (int i = 0; i < s->particles->n_species; ++i) {
        if (strcmp(s->particles->species[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

int hem_scene_add_particle_source(HemScene *s, const HemParticleSource *src) {
    HemParticles *p = hem_scene_particles(s);
    if (!p || grow((void **)&p->sources, &p->cap_sources, p->n_sources, sizeof *src) != 0) {
        return -1;
    }
    p->sources[p->n_sources] = *src;
    return p->n_sources++;
}

HemCollisions *hem_scene_collisions(HemScene *s) {
    HemParticles *p = hem_scene_particles(s);
    if (!p) {
        return NULL;
    }
    if (!p->collisions) {
        HemCollisions *c = (HemCollisions *)calloc(1, sizeof *c);
        if (!c) {
            return NULL;
        }
        snprintf(c->gas, sizeof c->gas, "Ar");
        c->pressure = 133.322; /* 1 Torr */
        c->temperature = 300.0;
        c->mass_amu = 39.948; /* argon, IUPAC 2021 abridged value */
        c->seed = 1u;
        p->collisions = c;
    }
    return p->collisions;
}

void hem_collision_set_defaults(HemCollisionSet *cs, HemCollisionKind kind) {
    memset(cs, 0, sizeof *cs);
    cs->kind = (int)kind;
    cs->data = HEM_XS_ARGON;
    cs->elastic = cs->excitation = cs->ionisation = 1;
    cs->isotropic = cs->charge_exchange = 1;
}

int hem_scene_add_collision_set(HemScene *s, const HemCollisionSet *cs) {
    HemCollisions *c = hem_scene_collisions(s);
    if (!c || c->n_sets >= HEM_MAX_COLLISION_SETS ||
        grow((void **)&c->sets, &c->cap_sets, c->n_sets, sizeof *cs) != 0) {
        return -1;
    }
    c->sets[c->n_sets] = *cs;
    return c->n_sets++;
}

HemEmission *hem_scene_emission(HemScene *s) {
    HemParticles *p = hem_scene_particles(s);
    if (!p) {
        return NULL;
    }
    if (!p->emission) {
        p->emission = (HemEmission *)calloc(1, sizeof *p->emission);
    }
    return p->emission;
}

void hem_emission_rule_defaults(HemEmissionRule *r) {
    memset(r, 0, sizeof *r);
    r->model = HEM_YIELD_CONSTANT;
    r->energy = HEM_EMIT_MAXWELLIAN;
    r->gamma = 0.07;
    r->yield_max = 2.0;
    r->energy_max_ev = 400.0;
    r->emit_ev = 2.0;
}

int hem_scene_add_emission_rule(HemScene *s, const HemEmissionRule *r) {
    HemEmission *e = hem_scene_emission(s);
    if (!e || e->n_rules >= HEM_MAX_EMISSION_RULES ||
        grow((void **)&e->rules, &e->cap_rules, e->n_rules, sizeof *r) != 0) {
        return -1;
    }
    e->rules[e->n_rules] = *r;
    return e->n_rules++;
}

double hem_collisions_density(const HemCollisions *c) {
    if (!c) {
        return 0.0;
    }
    return c->pressure > 0.0 ? c->pressure / (HEM_KB * c->temperature) : c->density;
}

int hem_species_preset(const char *preset, int charge_state, double mass_amu, HemSpecies *out) {
    if (!preset || !out) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    out->weight = 1.0;
    if (strcmp(preset, "electron") == 0) {
        out->charge = -HEM_QE;
        out->mass = HEM_ME;
    } else if (strcmp(preset, "positron") == 0) {
        out->charge = HEM_QE;
        out->mass = HEM_ME;
    } else if (strcmp(preset, "proton") == 0) {
        out->charge = HEM_QE;
        out->mass = HEM_MP;
    } else if (strcmp(preset, "ion") == 0) {
        if (!(mass_amu > 0.0) || charge_state == 0) {
            return -1;
        }
        out->charge = (double)charge_state * HEM_QE;
        out->mass = mass_amu * HEM_AMU;
    } else {
        return -1;
    }
    snprintf(out->name, sizeof out->name, "%s", preset);
    return 0;
}

static void remove_at(void *base, int *count, int index, size_t elem) {
    char *b = (char *)base;
    memmove(b + (size_t)index * elem, b + (size_t)(index + 1) * elem,
            (size_t)(*count - index - 1) * elem);
    --*count;
}

int hem_scene_item_count(const HemScene *s, HemSceneItem kind) {
    switch (kind) {
    case HEM_ITEM_MATERIAL:
        return s->n_materials;
    case HEM_ITEM_SHAPE:
        return s->n_shapes;
    case HEM_ITEM_SOURCE:
        return s->n_sources;
    case HEM_ITEM_PROBE:
        return s->n_probes;
    case HEM_ITEM_SPECIES:
        return s->particles ? s->particles->n_species : 0;
    case HEM_ITEM_PARTICLE_SOURCE:
        return s->particles ? s->particles->n_sources : 0;
    }
    return 0;
}

static const char *item_name(const HemScene *s, HemSceneItem kind, int i) {
    switch (kind) {
    case HEM_ITEM_MATERIAL:
        return s->materials[i].name;
    case HEM_ITEM_SHAPE:
        return s->shapes[i].name;
    case HEM_ITEM_SOURCE:
        return s->sources[i].name;
    case HEM_ITEM_PROBE:
        return s->probes[i].name;
    case HEM_ITEM_SPECIES:
        return s->particles->species[i].name;
    case HEM_ITEM_PARTICLE_SOURCE:
        return s->particles->sources[i].name;
    }
    return "";
}

int hem_scene_remove_item(HemScene *s, HemSceneItem kind, int index, char *err, size_t err_size) {
    if (index < 0 || index >= hem_scene_item_count(s, kind)) {
        set_err(err, err_size, "no such item");
        return -1;
    }
    switch (kind) {
    case HEM_ITEM_MATERIAL:
        if (index < 2) {
            set_err(err, err_size, "'%s' is built in and cannot be deleted",
                    s->materials[index].name);
            return -1;
        }
        for (int i = 0; i < s->n_shapes; ++i) {
            if (s->shapes[i].material == index) {
                set_err(err, err_size, "'%s' is used by object '%s'", s->materials[index].name,
                        s->shapes[i].name);
                return -1;
            }
        }
        remove_at(s->materials, &s->n_materials, index, sizeof *s->materials);
        for (int i = 0; i < s->n_shapes; ++i) {
            if (s->shapes[i].material > index) {
                s->shapes[i].material--;
            }
        }
        return 0;
    case HEM_ITEM_SHAPE:
        hem_mesh_release(s->shapes[index].mesh);
        remove_at(s->shapes, &s->n_shapes, index, sizeof *s->shapes);
        return 0;
    case HEM_ITEM_SOURCE:
        remove_at(s->sources, &s->n_sources, index, sizeof *s->sources);
        return 0;
    case HEM_ITEM_PROBE:
        remove_at(s->probes, &s->n_probes, index, sizeof *s->probes);
        return 0;
    case HEM_ITEM_SPECIES: {
        HemParticles *p = s->particles;
        for (int i = 0; i < p->n_sources; ++i) {
            if (p->sources[i].species == index) {
                set_err(err, err_size, "'%s' is used by particle source '%s'",
                        p->species[index].name, p->sources[i].name);
                return -1;
            }
        }
        for (int i = 0; p->collisions && i < p->collisions->n_sets; ++i) {
            const HemCollisionSet *cs = &p->collisions->sets[i];
            if (strcmp(cs->species, p->species[index].name) == 0 ||
                strcmp(cs->ion_species, p->species[index].name) == 0) {
                set_err(err, err_size, "'%s' is used by the collisions with the gas",
                        p->species[index].name);
                return -1;
            }
        }
        for (int i = 0; p->emission && i < p->emission->n_rules; ++i) {
            const HemEmissionRule *r = &p->emission->rules[i];
            if (strcmp(r->species, p->species[index].name) == 0 ||
                strcmp(r->electrons, p->species[index].name) == 0) {
                set_err(err, err_size, "'%s' is used by the secondary emission",
                        p->species[index].name);
                return -1;
            }
        }
        remove_at(p->species, &p->n_species, index, sizeof *p->species);
        for (int i = 0; i < p->n_sources; ++i) {
            if (p->sources[i].species > index) {
                p->sources[i].species--;
            }
        }
        return 0;
    }
    case HEM_ITEM_PARTICLE_SOURCE:
        remove_at(s->particles->sources, &s->particles->n_sources, index,
                  sizeof *s->particles->sources);
        return 0;
    }
    return -1;
}

static int name_used(const HemScene *s, HemSceneItem kind, const char *name) {
    const int n = hem_scene_item_count(s, kind);
    for (int i = 0; i < n; ++i) {
        if (strcmp(item_name(s, kind, i), name) == 0) {
            return 1;
        }
    }
    return 0;
}

void hem_scene_unique_name(const HemScene *s, HemSceneItem kind, const char *base,
                           char out[HEM_NAME_MAX]) {
    char stem[HEM_NAME_MAX];
    hem_utf8_copy(stem, HEM_NAME_MAX - 11, base[0] ? base : "item"); /* whole characters */
    if (!name_used(s, kind, stem)) {
        memcpy(out, stem, HEM_NAME_MAX);
        return;
    }
    size_t len = strlen(stem);
    while (len > 1 && isdigit((unsigned char)stem[len - 1])) {
        stem[--len] = '\0';
    }
    char cand[HEM_NAME_MAX + 16];
    for (int k = 2;; ++k) {
        snprintf(cand, sizeof cand, "%s%d", stem, k); /* stem <= HEM_NAME_MAX - 12 chars */
        if (!name_used(s, kind, cand)) {
            memcpy(out, cand, HEM_NAME_MAX);
            return;
        }
    }
}

int hem_scene_duplicate_item(HemScene *s, HemSceneItem kind, int index) {
    if (index < 0 || index >= hem_scene_item_count(s, kind)) {
        return -1;
    }
    char name[HEM_NAME_MAX];
    switch (kind) {
    case HEM_ITEM_MATERIAL: {
        HemMaterial m = s->materials[index];
        hem_scene_unique_name(s, kind, m.name, name);
        memcpy(m.name, name, sizeof name);
        return hem_scene_add_material(s, &m);
    }
    case HEM_ITEM_SHAPE: {
        HemShape sh = s->shapes[index];
        hem_scene_unique_name(s, kind, sh.name, name);
        memcpy(sh.name, name, sizeof name);
        return hem_scene_add_shape(s, &sh);
    }
    case HEM_ITEM_SOURCE: {
        HemSource src = s->sources[index];
        hem_scene_unique_name(s, kind, src.name, name);
        memcpy(src.name, name, sizeof name);
        return hem_scene_add_source(s, &src);
    }
    case HEM_ITEM_PROBE: {
        HemProbe p = s->probes[index];
        hem_scene_unique_name(s, kind, p.name, name);
        memcpy(p.name, name, sizeof name);
        return hem_scene_add_probe(s, &p);
    }
    case HEM_ITEM_SPECIES: {
        HemSpecies sp = s->particles->species[index];
        hem_scene_unique_name(s, kind, sp.name, name);
        memcpy(sp.name, name, sizeof name);
        return hem_scene_add_species(s, &sp);
    }
    case HEM_ITEM_PARTICLE_SOURCE: {
        HemParticleSource src = s->particles->sources[index];
        hem_scene_unique_name(s, kind, src.name, name);
        memcpy(src.name, name, sizeof name);
        return hem_scene_add_particle_source(s, &src);
    }
    }
    return -1;
}

static int waveform_ok(const HemWaveform *w) {
    switch (w->type) {
    case HEM_WAVE_GAUSSIAN:
        return w->f_max > 0.0;
    case HEM_WAVE_MOD_GAUSSIAN:
        return w->f0 > 0.0 && w->bandwidth > 0.0;
    case HEM_WAVE_RICKER:
    case HEM_WAVE_SINE:
        return w->f0 > 0.0;
    }
    return 0;
}

double hem_scene_dt(const HemScene *s) {
    double inv = 1.0 / (s->cell[0] * s->cell[0]) + 1.0 / (s->cell[1] * s->cell[1]) +
                 1.0 / (s->cell[2] * s->cell[2]);
    return s->courant / (HEM_C0 * sqrt(inv));
}

long hem_scene_step_count(const HemScene *s) {
    if (s->steps > 0) {
        return s->steps;
    }
    double dt = hem_scene_dt(s);
    if (!(dt > 0.0)) {
        return 0;
    }
    const double n = ceil(s->duration / dt);
    if (!(n > 0.0)) {
        return 0;
    }
    return n > (double)HEM_MAX_STEPS ? -1 : (long)n; /* -1: too many (validate says so) */
}

void hem_scene_grid_nodes(const HemScene *s, int nodes[3]) {
    for (int a = 0; a < 3; ++a) {
        const double cells = (s->domain_max[a] - s->domain_min[a]) / s->cell[a];
        /* clamped so absurd sizes stay representable (validate rejects them) */
        if (!(cells >= 0.0)) {
            nodes[a] = 1;
        } else if (cells > (double)HEM_MAX_GRID_NODES) {
            nodes[a] = HEM_MAX_GRID_NODES + 1;
        } else {
            nodes[a] = (int)floor(cells + 0.5) + 1;
        }
    }
}

static int inside_domain(const HemScene *s, const double p[3]) {
    for (int a = 0; a < 3; ++a) {
        if (p[a] < s->domain_min[a] || p[a] > s->domain_max[a]) {
            return 0;
        }
    }
    return 1;
}

static int finite3(const double v[3]) {
    return isfinite(v[0]) && isfinite(v[1]) && isfinite(v[2]);
}

/* Particle species and sources (a separate block of hem_scene_validate). */
static int validate_particles(const HemScene *s, char *err, size_t err_size) {
    const HemParticles *p = s->particles;
    if (!p) {
        return 0;
    }
    if (p->n_species < 0 || p->n_species > HEM_MAX_SPECIES || p->n_sources < 0) {
        set_err(err, err_size, "particles: at most %d species", HEM_MAX_SPECIES);
        return -1;
    }
    if (p->n_sources > 0 && p->n_species == 0) {
        set_err(err, err_size, "particles: sources need a species");
        return -1;
    }
    if (p->max < 1 || p->max > HEM_PARTICLES_MAX) {
        set_err(err, err_size, "particles: 'max' must be 1 .. %ld", HEM_PARTICLES_MAX);
        return -1;
    }
    if (!finite3(p->static_e) || !finite3(p->static_b)) {
        set_err(err, err_size, "particles: static fields must be finite");
        return -1;
    }
    if (p->hold_voltage && p->static_e[0] == 0.0 && p->static_e[1] == 0.0 &&
        p->static_e[2] == 0.0) {
        set_err(err, err_size, "particles: hold_voltage needs a static_e (the held field)");
        return -1;
    }
    for (int i = 0; i < p->n_species; ++i) {
        const HemSpecies *sp = &p->species[i];
        if (!isfinite(sp->charge) || sp->charge == 0.0 || !(sp->mass > 0.0) ||
            !isfinite(sp->mass) || !(sp->weight > 0.0) || !isfinite(sp->weight)) {
            set_err(err, err_size,
                    "species '%s': needs a non-zero charge, a positive mass and a positive "
                    "weight",
                    sp->name);
            return -1;
        }
    }
    for (int i = 0; i < p->n_sources; ++i) {
        const HemParticleSource *ps = &p->sources[i];
        if (ps->species < 0 || ps->species >= p->n_species) {
            set_err(err, err_size, "particle source '%s': unknown species", ps->name);
            return -1;
        }
        if (ps->type == HEM_PSRC_BEAM) {
            if (ps->axis < 0 || ps->axis > 2 || (ps->direction != 1 && ps->direction != -1)) {
                set_err(err, err_size, "particle source '%s': direction must be +x .. -z",
                        ps->name);
                return -1;
            }
            if (!finite3(ps->center) || !inside_domain(s, ps->center)) {
                set_err(err, err_size, "particle source '%s': center outside domain", ps->name);
                return -1;
            }
            if (!(ps->radius >= 0.0) || !isfinite(ps->radius) || !(ps->energy_ev > 0.0) ||
                !isfinite(ps->energy_ev) || !(ps->current >= 0.0) || !isfinite(ps->current)) {
                set_err(err, err_size,
                        "particle source '%s': needs radius >= 0, energy_ev > 0 and current "
                        ">= 0",
                        ps->name);
                return -1;
            }
            if (ps->has_waveform && !waveform_ok(&ps->wave)) {
                set_err(err, err_size,
                        "particle source '%s': waveform frequency parameters "
                        "missing",
                        ps->name);
                return -1;
            }
        } else if (ps->type == HEM_PSRC_PLASMA) {
            for (int a = 0; a < 3; ++a) {
                if (!(ps->box_max[a] > ps->box_min[a]) || !isfinite(ps->box_min[a]) ||
                    !isfinite(ps->box_max[a])) {
                    set_err(err, err_size, "particle source '%s': box max must exceed min",
                            ps->name);
                    return -1;
                }
            }
            const double v2 = ps->drift[0] * ps->drift[0] + ps->drift[1] * ps->drift[1] +
                              ps->drift[2] * ps->drift[2];
            if (!(ps->density > 0.0) || !isfinite(ps->density) || !(ps->temperature_ev >= 0.0) ||
                !isfinite(ps->temperature_ev) || !finite3(ps->drift) || !(v2 < HEM_C0 * HEM_C0)) {
                set_err(err, err_size,
                        "particle source '%s': needs density > 0, temperature_ev >= 0 and a "
                        "drift below the speed of light",
                        ps->name);
                return -1;
            }
        } else if (ps->type == HEM_PSRC_EMISSION) {
            const int a = ps->axis;
            if (a < 0 || a > 2 || (ps->direction != 1 && ps->direction != -1)) {
                set_err(err, err_size, "particle source '%s': direction must be +x .. -z",
                        ps->name);
                return -1;
            }
            if (!isfinite(ps->center[a]) || !(ps->center[a] > s->domain_min[a]) ||
                !(ps->center[a] < s->domain_max[a])) {
                set_err(err, err_size, "particle source '%s': position outside the domain",
                        ps->name);
                return -1;
            }
            for (int b = 0; b < 3; ++b) {
                if (b != a && (!(ps->box_max[b] > ps->box_min[b]) || !isfinite(ps->box_min[b]) ||
                               !isfinite(ps->box_max[b]))) {
                    set_err(err, err_size,
                            "particle source '%s': the emitting box needs max > min across",
                            ps->name);
                    return -1;
                }
            }
            if (!(ps->energy_ev >= 0.0) || !isfinite(ps->energy_ev)) {
                set_err(err, err_size, "particle source '%s': needs energy_ev >= 0", ps->name);
                return -1;
            }
        } else {
            set_err(err, err_size, "particle source '%s': unknown type", ps->name);
            return -1;
        }
    }
    return 0;
}

/* particles.collisions: the gas and each set (names of species, processes on). */
static int validate_collisions(const HemScene *s, char *err, size_t err_size) {
    const HemCollisions *c = s->particles ? s->particles->collisions : NULL;
    if (!c) {
        return 0;
    }
    if (c->n_sets < 0 || c->n_sets > HEM_MAX_COLLISION_SETS) {
        set_err(err, err_size, "collisions: at most %d sets", HEM_MAX_COLLISION_SETS);
        return -1;
    }
    if (!(c->temperature > 0.0) || !(c->temperature <= 1e5) || !(c->mass_amu > 0.0) ||
        !(c->mass_amu <= 1e4) || !(c->pressure >= 0.0) || !(c->pressure <= 1e8) ||
        !(c->density >= 0.0) || !(c->density <= 1e30)) {
        set_err(err, err_size,
                "collisions: the gas needs a temperature in (0, 1e5] K, a mass in (0, 1e4] u, "
                "a pressure in [0, 1e8] Pa and a density in [0, 1e30] per m^3");
        return -1;
    }
    if (c->enabled && !(hem_collisions_density(c) > 0.0)) {
        set_err(err, err_size, "collisions: the gas needs a pressure or a density above zero");
        return -1;
    }
    for (int i = 0; i < c->n_sets; ++i) {
        const HemCollisionSet *cs = &c->sets[i];
        const int sp = hem_scene_find_species(s, cs->species);
        if (sp < 0) {
            set_err(err, err_size, "collisions: set %d names species '%s', which does not exist", i,
                    cs->species);
            return -1;
        }
        for (int j = 0; j < i; ++j) {
            if (strcmp(c->sets[j].species, cs->species) == 0) {
                set_err(err, err_size, "collisions: species '%s' has two sets", cs->species);
                return -1;
            }
        }
        if ((cs->kind != HEM_COLL_ELECTRON && cs->kind != HEM_COLL_ION) ||
            (cs->data != HEM_XS_ARGON && cs->data != HEM_XS_LXCAT)) {
            set_err(err, err_size, "collisions: set of '%s' has an unknown kind or data",
                    cs->species);
            return -1;
        }
        if (cs->data == HEM_XS_LXCAT && (cs->kind != HEM_COLL_ELECTRON || !cs->file[0])) {
            set_err(err, err_size,
                    "collisions: LXCat cross-sections (set of '%s') are for electrons and need "
                    "a file",
                    cs->species);
            return -1;
        }
        if (cs->kind == HEM_COLL_ELECTRON && cs->ionisation) {
            const int ion = hem_scene_find_species(s, cs->ion_species);
            if (ion < 0 || ion == sp) {
                set_err(err, err_size,
                        "collisions: ionisation by '%s' needs ion_species, the species of the "
                        "ions it makes",
                        cs->species);
                return -1;
            }
            /* one ion per electron made: the pair is neutral only when both macro-particles
             * carry the same charge */
            const HemSpecies *el = &s->particles->species[sp], *io = &s->particles->species[ion];
            const double qe = el->charge * el->weight, qi = io->charge * io->weight;
            if (!(qe * qi < 0.0) || fabs(qe + qi) > 1e-9 * fabs(qe)) {
                set_err(err, err_size,
                        "collisions: the ions '%s' that ionisation by '%s' makes need the "
                        "opposite charge per macro-particle (charge x weight)",
                        io->name, el->name);
                return -1;
            }
        }
    }
    return 0;
}

/* The names a rule's surface may take besides objects and materials. */
static const char *const k_wall_names[6] = {"x_min", "x_max", "y_min", "y_max", "z_min", "z_max"};

/* particles.secondary_emission: species, surfaces and the yield's numbers of each rule. */
static int validate_emission(const HemScene *s, char *err, size_t err_size) {
    const HemEmission *e = s->particles ? s->particles->emission : NULL;
    if (!e) {
        return 0;
    }
    if (e->n_rules < 0 || e->n_rules > HEM_MAX_EMISSION_RULES) {
        set_err(err, err_size, "secondary emission: at most %d rules", HEM_MAX_EMISSION_RULES);
        return -1;
    }
    for (int i = 0; i < e->n_rules; ++i) {
        const HemEmissionRule *r = &e->rules[i];
        const int sp = hem_scene_find_species(s, r->species);
        const int el = hem_scene_find_species(s, r->electrons);
        if (sp < 0 || el < 0) {
            set_err(err, err_size,
                    "secondary emission: rule %d needs the impacting species and the species of "
                    "the electrons it releases (names of species)",
                    i);
            return -1;
        }
        if (!(s->particles->species[el].charge < 0.0)) {
            set_err(err, err_size,
                    "secondary emission: rule %d releases '%s', which is not negatively charged", i,
                    r->electrons);
            return -1;
        }
        if (r->model < HEM_YIELD_CONSTANT || r->model > HEM_YIELD_ELECTRON ||
            (r->energy != HEM_EMIT_MAXWELLIAN && r->energy != HEM_EMIT_CHUNG_EVERHART)) {
            set_err(err, err_size, "secondary emission: rule %d has an unknown yield or energy", i);
            return -1;
        }
        if (!(r->gamma >= 0.0 && r->gamma <= 100.0) ||
            !(r->yield_max >= 0.0 && r->yield_max <= 100.0) ||
            !(r->energy_max_ev > 12.5 && r->energy_max_ev <= 1e5) ||
            !(r->emit_ev > 0.0 && r->emit_ev <= 100.0)) {
            set_err(err, err_size,
                    "secondary emission: rule %d needs a yield in [0, 100], an energy of the "
                    "largest yield in (12.5, 1e5] eV and an emission energy in (0, 100] eV",
                    i);
            return -1;
        }
        int found = !r->surface[0] || strcmp(r->surface, "walls") == 0;
        for (int w = 0; w < 6 && !found; ++w) {
            found = strcmp(r->surface, k_wall_names[w]) == 0;
        }
        for (int k = 0; k < s->n_shapes && !found; ++k) {
            found = strcmp(r->surface, s->shapes[k].name) == 0;
        }
        for (int k = 0; k < s->n_materials && !found; ++k) {
            found = strcmp(r->surface, s->materials[k].name) == 0;
        }
        if (!found) {
            set_err(err, err_size,
                    "secondary emission: rule %d names surface '%s', which is not an object, a "
                    "material, \"walls\" or a wall (x_min .. z_max)",
                    i, r->surface);
            return -1;
        }
    }
    return 0;
}

int hem_scene_validate(const HemScene *s, char *err, size_t err_size) {
    for (int a = 0; a < 3; ++a) {
        if (!(s->domain_max[a] > s->domain_min[a])) {
            set_err(err, err_size, "domain: max must be greater than min on axis %d", a);
            return -1;
        }
        if (!(s->cell[a] > 0.0)) {
            set_err(err, err_size, "domain: cell size must be positive");
            return -1;
        }
    }
    for (int a = 0; a < 3; ++a) {
        if (!isfinite(s->domain_min[a]) || !isfinite(s->domain_max[a]) || !isfinite(s->cell[a])) {
            set_err(err, err_size, "domain: bounds and cell size must be finite");
            return -1;
        }
    }
    int nodes[3];
    hem_scene_grid_nodes(s, nodes);
    double total = 1.0;
    for (int a = 0; a < 3; ++a) {
        if (nodes[a] < 3) {
            set_err(err, err_size, "domain: at least 2 cells are required on every axis");
            return -1;
        }
        if (nodes[a] > HEM_MAX_GRID_NODES) {
            set_err(err, err_size, "domain: more than %d cells on axis %d", HEM_MAX_GRID_NODES, a);
            return -1;
        }
        total *= (double)nodes[a];
    }
    if (total > (double)HEM_MAX_GRID_TOTAL) {
        set_err(err, err_size, "domain: the grid has %.3g nodes (at most %.3g)", total,
                (double)HEM_MAX_GRID_TOTAL);
        return -1;
    }
    if (s->pml.cells < 1 || s->pml.cells > 64 || !(s->pml.order >= 0.0) ||
        !(s->pml.sigma_factor >= 0.0) || !(s->pml.kappa_max >= 1.0) || !(s->pml.alpha_max >= 0.0)) {
        set_err(err, err_size, "pml: invalid settings");
        return -1;
    }
    if (!(s->courant > 0.0 && s->courant <= 1.0)) {
        set_err(err, err_size, "time: courant must be in (0, 1]");
        return -1;
    }
    if (s->dft_decimation < 0 || s->dft_decimation > HEM_MAX_DFT_DECIMATION) {
        set_err(err, err_size, "time: dft_decimation must be 0 (auto) to %d",
                HEM_MAX_DFT_DECIMATION);
        return -1;
    }
    if (hem_scene_step_count(s) < 0 || s->steps > HEM_MAX_STEPS) {
        set_err(err, err_size, "time: more than %ld steps", (long)HEM_MAX_STEPS);
        return -1;
    }
    if (hem_scene_step_count(s) <= 0) {
        set_err(err, err_size, "time: steps or duration must be positive");
        return -1;
    }
    /* counts: the struct is public, so callers can set them past what the solver holds */
    if (s->n_materials < 1 || s->n_materials > HEM_MAX_MATERIALS || s->n_ports < 0 ||
        s->n_ports > HEM_MAX_PORTS || s->n_shapes < 0 || s->n_sources < 0 || s->n_probes < 0 ||
        s->n_monitors < 0) {
        set_err(err, err_size, "scene: at most %d materials and %d ports", HEM_MAX_MATERIALS,
                HEM_MAX_PORTS);
        return -1;
    }
    for (int i = 0; i < s->n_materials; ++i) {
        const HemMaterial *m = &s->materials[i];
        if (!m->pec &&
            (!(m->eps_r > 0.0) || !(m->mu_r > 0.0) || m->sigma < 0.0 || m->sigma_m < 0.0)) {
            set_err(err, err_size, "material '%s': invalid parameters", m->name);
            return -1;
        }
        if (m->npoles < 0 || m->npoles > HEM_MAX_POLES) {
            set_err(err, err_size, "material '%s': at most %d poles", m->name, HEM_MAX_POLES);
            return -1;
        }
        for (int k = 0; k < m->npoles; ++k) {
            const HemPole *q = &m->poles[k];
            int ok = 0;
            switch (q->type) {
            case HEM_POLE_LORENTZ:
                ok = q->f0 > 0.0 && q->gamma >= 0.0 && isfinite(q->delta_eps);
                break;
            case HEM_POLE_DRUDE:
                ok = q->fp > 0.0 && q->gamma >= 0.0;
                break;
            case HEM_POLE_DEBYE:
                ok = q->tau > 0.0 && isfinite(q->delta_eps);
                break;
            }
            if (!ok) {
                set_err(err, err_size,
                        "material '%s': pole %d needs f0 > 0, gamma >= 0 (Lorentz), fp > 0, "
                        "gamma >= 0 (Drude) or tau > 0 (Debye)",
                        m->name, k + 1);
                return -1;
            }
        }
    }
    for (int i = 0; i < s->n_shapes; ++i) {
        const HemShape *sh = &s->shapes[i];
        if (sh->material < 0 || sh->material >= s->n_materials) {
            set_err(err, err_size, "object '%s': invalid material", sh->name);
            return -1;
        }
        if (sh->type == HEM_SHAPE_MESH && (!sh->mesh || !(sh->scale > 0.0))) {
            set_err(err, err_size, "object '%s': mesh needs geometry and a positive scale",
                    sh->name);
            return -1;
        }
        if (sh->type == HEM_SHAPE_WIRE || sh->type == HEM_SHAPE_SHEET) {
            int flat = 0;
            for (int a = 0; a < 3; ++a) {
                flat += sh->min[a] == sh->max[a];
            }
            if (sh->type == HEM_SHAPE_WIRE &&
                (flat != 2 || !(sh->radius > 0.0) || !s->materials[sh->material].pec)) {
                set_err(err, err_size,
                        "wire '%s': needs a PEC material, a positive radius and start/end that "
                        "differ along exactly one axis",
                        sh->name);
                return -1;
            }
            for (int a = 0; a < 3 && sh->type == HEM_SHAPE_WIRE; ++a) {
                if (sh->min[a] == sh->max[a] && !(sh->radius < 0.5 * s->cell[a])) {
                    set_err(err, err_size,
                            "wire '%s': radius must be below half a cell (use a cylinder for "
                            "thicker conductors)",
                            sh->name);
                    return -1;
                }
            }
            if (sh->type == HEM_SHAPE_SHEET) {
                if (flat != 1) {
                    set_err(err, err_size,
                            "sheet '%s': min and max must be equal along exactly one axis",
                            sh->name);
                    return -1;
                }
                if (!(sh->sheet_resistance >= 0.0) ||
                    (sh->sheet_resistance == 0.0 && !s->materials[sh->material].pec)) {
                    set_err(err, err_size,
                            "sheet '%s': needs a PEC material or a positive sheet resistance",
                            sh->name);
                    return -1;
                }
            }
        }
        if ((sh->type == HEM_SHAPE_SPHERE || sh->type == HEM_SHAPE_CYLINDER) &&
            !(sh->radius > 0.0)) {
            set_err(err, err_size, "object '%s': radius must be positive", sh->name);
            return -1;
        }
    }
    for (int a = 0; a < 3; ++a) {
        int lo = s->boundary[2 * a] == HEM_BC_PERIODIC,
            hi = s->boundary[2 * a + 1] == HEM_BC_PERIODIC;
        if (lo != hi) {
            set_err(err, err_size, "boundaries: periodic must be set on both %c faces", "xyz"[a]);
            return -1;
        }
    }
    if (s->plane_wave.enabled) {
        const HemPlaneWave *pw = &s->plane_wave;
        if (pw->axis < 0 || pw->axis > 2 || pw->polarization < 0 || pw->polarization > 2 ||
            pw->axis == pw->polarization || (pw->direction != 1 && pw->direction != -1)) {
            set_err(err, err_size, "plane_wave: invalid direction or polarization");
            return -1;
        }
        if (s->boundary[2 * pw->axis] == HEM_BC_PERIODIC) {
            set_err(err, err_size, "plane_wave: propagation axis cannot be periodic");
            return -1;
        }
        if (!waveform_ok(&pw->wave)) {
            set_err(err, err_size, "plane_wave: waveform frequency parameters missing");
            return -1;
        }
        if (pw->has_box) {
            for (int a = 0; a < 3; ++a) {
                if (!(pw->box_max[a] > pw->box_min[a])) {
                    set_err(err, err_size, "plane_wave: box max must exceed min");
                    return -1;
                }
            }
        }
    }
    if (s->far_field.enabled) {
        const HemFarField *ff = &s->far_field;
        if (!s->plane_wave.enabled) {
            set_err(err, err_size, "far_field: requires a plane_wave (RCS is normalised to it)");
            return -1;
        }
        if (ff->nfreq < 1 || ff->nfreq > HEM_MAX_DFT_FREQS) {
            set_err(err, err_size, "far_field: 1 to %d frequencies", HEM_MAX_DFT_FREQS);
            return -1;
        }
        for (int a = 0; a < 3; ++a) {
            if (!(ff->box_max[a] > ff->box_min[a])) {
                set_err(err, err_size, "far_field: box max must exceed min");
                return -1;
            }
        }
        for (int f = 0; f < ff->nfreq; ++f) {
            if (!(ff->freq[f] > 0.0) || !isfinite(ff->freq[f])) {
                set_err(err, err_size, "far_field: frequencies must be positive and finite");
                return -1;
            }
        }
    }
    for (int i = 0; i < s->n_ports; ++i) {
        const HemPort *p = &s->ports[i];
        if (p->axis < 0 || p->axis > 2 || !(p->impedance > 0.0) ||
            !(p->max[p->axis] > p->min[p->axis])) {
            set_err(err, err_size,
                    "port '%s': needs an axis, impedance > 0 and a non-zero "
                    "length along the axis",
                    p->name);
            return -1;
        }
        for (int a = 0; a < 3; ++a) {
            if (p->min[a] > p->max[a] || p->min[a] < s->domain_min[a] ||
                p->max[a] > s->domain_max[a]) {
                set_err(err, err_size, "port '%s': box outside the domain", p->name);
                return -1;
            }
        }
        if ((p->excite || s->sparams.nfreq > 0) && !waveform_ok(&p->wave)) {
            set_err(err, err_size, "port '%s': waveform needed", p->name);
            return -1;
        }
    }
    if (s->sparams.nfreq > 0 &&
        (s->n_ports < 1 || !(s->sparams.f_start > 0.0) || s->sparams.f_stop < s->sparams.f_start)) {
        set_err(err, err_size, "sparams: needs ports and 0 < start <= stop");
        return -1;
    }
    for (int i = 0; i < s->n_monitors; ++i) {
        const HemMonitor *m = &s->monitors[i];
        if (m->axis < 0 || m->axis > 2 || m->nfreq < 1 || m->nfreq > HEM_MAX_DFT_FREQS ||
            m->position < s->domain_min[m->axis] || m->position > s->domain_max[m->axis]) {
            set_err(err, err_size, "monitor '%s': invalid plane or frequencies", m->name);
            return -1;
        }
        for (int f = 0; f < m->nfreq; ++f) {
            if (!(m->freq[f] > 0.0) || !isfinite(m->freq[f])) {
                set_err(err, err_size, "monitor '%s': frequencies must be positive and finite",
                        m->name);
                return -1;
            }
        }
        if (m->type == HEM_MONITOR_PHOTON_DETECTOR &&
            (m->nfreq != 1 || !(m->photons >= 1.0 && m->photons <= HEM_MAX_PHOTONS) ||
             (m->has_rect &&
              !(m->rect[1] > m->rect[0] && m->rect[3] > m->rect[2] && isfinite(m->rect[0]) &&
                isfinite(m->rect[1]) && isfinite(m->rect[2]) && isfinite(m->rect[3]))))) {
            set_err(err, err_size,
                    "detector '%s': needs one frequency, 1 to %d photons and finite min < max",
                    m->name, HEM_MAX_PHOTONS);
            return -1;
        }
        if (m->type != HEM_MONITOR_DFT_PLANE && m->type != HEM_MONITOR_PHOTON_DETECTOR) {
            set_err(err, err_size, "monitor '%s': unknown type", m->name);
            return -1;
        }
    }
    for (int i = 0; i < s->n_sources; ++i) {
        const HemSource *src = &s->sources[i];
        if ((int)src->component < 0 || src->component > HEM_EZ) {
            set_err(err, err_size, "source '%s': component must be Ex, Ey or Ez", src->name);
            return -1;
        }
        if (!inside_domain(s, src->position)) {
            set_err(err, err_size, "source '%s': position outside domain", src->name);
            return -1;
        }
        if (!waveform_ok(&src->wave)) {
            set_err(err, err_size, "source '%s': waveform frequency parameters missing", src->name);
            return -1;
        }
    }
    for (int i = 0; i < s->n_probes; ++i) {
        if ((int)s->probes[i].component < 0 || s->probes[i].component > HEM_HZ) {
            set_err(err, err_size, "probe '%s': component must be Ex .. Hz", s->probes[i].name);
            return -1;
        }
        if (!inside_domain(s, s->probes[i].position)) {
            set_err(err, err_size, "probe '%s': position outside domain", s->probes[i].name);
            return -1;
        }
    }
    if (validate_particles(s, err, err_size) != 0 || validate_collisions(s, err, err_size) != 0 ||
        validate_emission(s, err, err_size) != 0) {
        return -1;
    }
    return hem_scene_world_validate(s, err, err_size);
}

/* ---------------------------------------------------------------- waveforms */

static double gaussian_tau(double f20db) {
    /* |FT{exp(-(t/tau)^2)}| ~ exp(-(pi f tau)^2): -20 dB when (pi f tau)^2 = ln 10 */
    return sqrt(log(10.0)) / (HEM_PI * f20db);
}

double hem_waveform_delay(const HemWaveform *w) {
    if (w->delay > 0.0) {
        return w->delay;
    }
    switch (w->type) {
    case HEM_WAVE_GAUSSIAN:
        return 4.5 * gaussian_tau(w->f_max);
    case HEM_WAVE_MOD_GAUSSIAN:
        return 4.5 * gaussian_tau(0.5 * w->bandwidth);
    case HEM_WAVE_RICKER:
        return 1.5 / w->f0;
    case HEM_WAVE_SINE:
        return 0.0;
    }
    return 0.0;
}

double hem_waveform_eval(const HemWaveform *w, double t) {
    const double t0 = hem_waveform_delay(w);
    const double a = w->amplitude;
    switch (w->type) {
    case HEM_WAVE_GAUSSIAN: {
        double x = (t - t0) / gaussian_tau(w->f_max);
        return a * exp(-x * x);
    }
    case HEM_WAVE_MOD_GAUSSIAN: {
        double x = (t - t0) / gaussian_tau(0.5 * w->bandwidth);
        return a * exp(-x * x) * sin(2.0 * HEM_PI * w->f0 * (t - t0));
    }
    case HEM_WAVE_RICKER: {
        double x = HEM_PI * w->f0 * (t - t0);
        return a * (1.0 - 2.0 * x * x) * exp(-x * x);
    }
    case HEM_WAVE_SINE: {
        if (t <= 0.0) {
            return 0.0;
        }
        double ramp_t = 3.0 / w->f0;
        double ramp = t < ramp_t ? 0.5 * (1.0 - cos(HEM_PI * t / ramp_t)) : 1.0;
        return a * ramp * sin(2.0 * HEM_PI * w->f0 * t);
    }
    }
    return 0.0;
}

void hem_material_eps(const HemMaterial *m, double f, double *re, double *im) {
    const double w = 2.0 * HEM_PI * f;
    double r = m->eps_r, i = 0.0;
    for (int p = 0; p < m->npoles; ++p) {
        const HemPole *q = &m->poles[p];
        double num, dr, di; /* num / (dr + j di) */
        if (q->type == HEM_POLE_DEBYE) {
            num = q->delta_eps;
            dr = 1.0;
            di = w * q->tau;
        } else if (q->type == HEM_POLE_DRUDE) {
            const double wp = 2.0 * HEM_PI * q->fp;
            num = wp * wp;
            dr = -w * w;
            di = w * q->gamma;
        } else {
            const double w0 = 2.0 * HEM_PI * q->f0;
            num = q->delta_eps * w0 * w0;
            dr = w0 * w0 - w * w;
            di = w * q->gamma;
        }
        const double den = dr * dr + di * di;
        r += num * dr / den;
        i -= num * di / den;
    }
    if (m->sigma > 0.0 && w > 0.0) {
        i -= m->sigma / (w * HEM_EPS0);
    }
    *re = r;
    *im = i;
}

/* ---------------------------------------------------------------- misc */

static const char *const k_comp_names[6] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz"};

const char *hem_component_name(HemComponent c) {
    return ((int)c >= 0 && (int)c < 6) ? k_comp_names[c] : "?";
}

int hem_component_from_name(const char *name) {
    for (int i = 0; i < 6; ++i) {
        if (name && (strcmp(name, k_comp_names[i]) == 0 ||
                     (name[0] == (k_comp_names[i][0] | 0x20) && name[1] == k_comp_names[i][1] &&
                      name[2] == '\0'))) {
            return i;
        }
    }
    return -1;
}

int hem_shape_contains(const HemShape *sh, const double p[3]) {
    switch (sh->type) {
    case HEM_SHAPE_BOX: {
        /* faces are closed, with a 1 pm margin so a face that lies on a grid plane always
         * includes that plane's nodes (node positions carry rounding error) */
        const double t = 1e-12;
        return p[0] >= sh->min[0] - t && p[0] <= sh->max[0] + t && p[1] >= sh->min[1] - t &&
               p[1] <= sh->max[1] + t && p[2] >= sh->min[2] - t && p[2] <= sh->max[2] + t;
    }
    case HEM_SHAPE_SPHERE: {
        double dx = p[0] - sh->center[0], dy = p[1] - sh->center[1], dz = p[2] - sh->center[2];
        return dx * dx + dy * dy + dz * dz <= sh->radius * sh->radius;
    }
    case HEM_SHAPE_CYLINDER: {
        int ax = sh->axis;
        int u = (ax + 1) % 3, v = (ax + 2) % 3;
        double h = p[ax] - sh->center[ax];
        if (h < 0.0 || h > sh->height) {
            return 0;
        }
        double du = p[u] - sh->center[u], dv = p[v] - sh->center[v];
        return du * du + dv * dv <= sh->radius * sh->radius;
    }
    case HEM_SHAPE_MESH:
        return hem_mesh_contains(sh->mesh, sh->scale, sh->translate, p);
    case HEM_SHAPE_WIRE:
    case HEM_SHAPE_SHEET:
        return 0; /* sub-cell: applied to grid edges by the solver setup */
    }
    return 0;
}
