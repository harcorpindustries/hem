/*
 * Secondary electron emission at surfaces: yields, emitted energies and directions, and the rule
 * table (see.h). The formulas and their sources are in docs/physics/particles.md, "Breakdown and
 * secondary emission".
 */
#include "pic/see.h"

#include "numerics/philox.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEE_PI 3.14159265358979323846

static void set_err(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

static const char *const k_walls[SEE_WALLS] = {"x_min", "x_max", "y_min",
                                               "y_max", "z_min", "z_max"};

/* Does rule surface name `want` cover surface f? */
static int covers(const HemScene *scene, const char *want, int npec, const int *pec_index, int f) {
    if (!want[0]) {
        return 1;
    }
    if (f >= npec) {
        return strcmp(want, "walls") == 0 || strcmp(want, k_walls[f - npec]) == 0;
    }
    const HemShape *sh = &scene->shapes[pec_index[f]];
    if (strcmp(want, sh->name) == 0) {
        return 1;
    }
    return sh->material >= 0 && sh->material < scene->n_materials &&
           strcmp(want, scene->materials[sh->material].name) == 0;
}

int see_setup_build(const HemScene *scene, int npec, const int *pec_index, SeeSetup **out,
                    char *err, size_t err_size) {
    *out = NULL;
    const HemParticles *pp = scene->particles;
    const HemEmission *e = pp ? pp->emission : NULL;
    if (!e || !e->enabled || e->n_rules == 0) {
        return 0;
    }
    SeeSetup *m = (SeeSetup *)calloc(1, sizeof *m);
    if (!m) {
        set_err(err, err_size, "out of memory (secondary emission)");
        return -1;
    }
    m->nspecies = pp->n_species;
    m->npec = npec;
    m->nsurf = npec + SEE_WALLS;
    m->seed = pp->seed;
    for (int s = 0; s < pp->n_species && s < HEM_MAX_SPECIES; ++s) {
        m->mass[s] = pp->species[s].mass;
        m->weight[s] = pp->species[s].weight;
        m->charge[s] = pp->species[s].charge;
    }
    m->rule_of = (int *)malloc((size_t)m->nspecies * (size_t)m->nsurf * sizeof(int));
    if (!m->rule_of) {
        free(m);
        set_err(err, err_size, "out of memory (secondary emission)");
        return -1;
    }
    for (int k = 0; k < m->nspecies * m->nsurf; ++k) {
        m->rule_of[k] = -1;
    }
    for (int i = 0; i < e->n_rules && i < HEM_MAX_EMISSION_RULES; ++i) {
        const HemEmissionRule *r = &e->rules[i];
        const int s = hem_scene_find_species(scene, r->species);
        const int el = hem_scene_find_species(scene, r->electrons);
        if (s < 0 || el < 0) {
            see_setup_free(m);
            set_err(err, err_size,
                    "secondary emission: rule %d names a species that does not exist", i);
            return -1;
        }
        SeeRule *q = &m->rule[m->nrules];
        q->model = r->model;
        q->energy = r->energy;
        q->electrons = el;
        q->gamma = r->gamma;
        q->yield_max = r->yield_max;
        q->energy_max_ev = r->energy_max_ev;
        q->emit_ev = r->emit_ev;
        for (int f = 0; f < m->nsurf; ++f) {
            int *slot = &m->rule_of[s * m->nsurf + f];
            if (*slot < 0 && covers(scene, r->surface, npec, pec_index, f)) {
                *slot = m->nrules; /* the first rule that matches applies */
            }
        }
        ++m->nrules;
    }
    *out = m;
    return 0;
}

void see_setup_free(SeeSetup *m) {
    if (!m) {
        return;
    }
    free(m->rule_of);
    free(m);
}

/* ------------------------------------------------------------------ yields */

double see_argon_ion_dirty(double e_ev) {
    /* Phelps and Petrovic 1999 as corrected by Phelps et al. 1999 (PSST 8, B1), in the form of
     * Derzsi et al. 2015, eq. (2): Ar+ on "dirty" (practical, not baked) metal */
    if (!(e_ev > 0.0)) {
        return 0.0;
    }
    double g = 0.006 * e_ev / (1.0 + e_ev / 10.0);
    if (e_ev > 80.0) {
        g += 1.05e-4 * pow(e_ev - 80.0, 1.2) / pow(1.0 + e_ev / 8000.0, 1.5);
    }
    return g;
}

double see_argon_ion_clean(double e_ev) {
    /* Phelps and Petrovic 1999, eq. (B10), as given by Bojarov et al. 2010, eq. (1): Ar+ on
     * atomically clean metal (heated to 2000 K in high vacuum) */
    if (!(e_ev > 0.0)) {
        return 0.0;
    }
    double g = 0.07;
    if (e_ev > 500.0) {
        g += 1e-5 * pow(e_ev - 500.0, 1.2) / pow(1.0 + e_ev / 70000.0, 0.7);
    }
    return g;
}

double see_vaughan(double e_ev, double yield_max, double energy_max_ev) {
    if (!(e_ev > SEE_E0_EV) || !(energy_max_ev > SEE_E0_EV)) {
        return 0.0;
    }
    const double v = (e_ev - SEE_E0_EV) / (energy_max_ev - SEE_E0_EV);
    const double k = v < 1.0 ? 0.62 : 0.25;
    return yield_max * pow(v * exp(1.0 - v), k);
}

double see_yield(const SeeRule *r, double e_ev) {
    switch (r->model) {
    case HEM_YIELD_ARGON_ION:
        return r->gamma * see_argon_ion_dirty(e_ev);
    case HEM_YIELD_ARGON_ION_CLEAN:
        return r->gamma * see_argon_ion_clean(e_ev);
    case HEM_YIELD_ELECTRON:
        return see_vaughan(e_ev, r->yield_max, r->energy_max_ev);
    default:
        return r->gamma;
    }
}

int see_count(const SeeSetup *m, int s, const SeeRule *r, double e_ev, float u) {
    const double want = see_yield(r, e_ev) * m->weight[s] / m->weight[r->electrons];
    if (!(want > 0.0)) {
        return 0;
    }
    const double n = floor(want + (double)u);
    return n > SEE_MAX_EMIT ? SEE_MAX_EMIT : (int)n;
}

/* ------------------------------------------------------------------ emitted electrons */

double see_energy(const SeeRule *r, float u1, float u2) {
    const double a = 1.0 - (double)u1, b = 1.0 - (double)u2; /* (0, 1] */
    if (r->energy == HEM_EMIT_CHUNG_EVERHART) {
        /* dN/dE ~ E / (E + phi)^4: with y = phi / (E + phi) the distribution function is
         * F = 1 - 3 y^2 + 2 y^3, whose root in [0, 1] is y = 1/2 + cos(acos(2F - 1) / 3 - 2 pi /
         * 3); F is drawn below its value at 50 eV, the upper end of true secondaries */
        const double phi = r->emit_ev;
        const double yc = phi / (SEE_SECONDARY + phi);
        const double fmax = 1.0 - 3.0 * yc * yc + 2.0 * yc * yc * yc;
        const double f = (double)u1 * fmax;
        const double y = 0.5 + cos(acos(2.0 * f - 1.0) / 3.0 - 2.0 * SEE_PI / 3.0);
        return y > 0.0 ? phi * (1.0 / y - 1.0) : SEE_SECONDARY;
    }
    /* the flux of a Maxwellian of temperature T: E / T^2 exp(-E / T), a sum of two exponentials */
    return -r->emit_ev * log(a * b);
}

void see_direction(const double n[3], float u1, float u2, double out[3]) {
    const double c = sqrt((double)u1), s = sqrt(1.0 - (double)u1);
    const double ph = 2.0 * SEE_PI * (double)u2;
    /* an orthonormal pair across n (the same construction as the GPU) */
    double a[3] = {0.0, 0.0, 1.0};
    if (fabs(n[0]) < 0.6) {
        a[0] = 1.0;
        a[2] = 0.0;
    } else if (fabs(n[1]) < 0.6) {
        a[1] = 1.0;
        a[2] = 0.0;
    }
    double e1[3] = {n[1] * a[2] - n[2] * a[1], n[2] * a[0] - n[0] * a[2],
                    n[0] * a[1] - n[1] * a[0]};
    const double l = sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
    for (int k = 0; k < 3; ++k) {
        e1[k] /= l;
    }
    const double e2[3] = {n[1] * e1[2] - n[2] * e1[1], n[2] * e1[0] - n[0] * e1[2],
                          n[0] * e1[1] - n[1] * e1[0]};
    for (int k = 0; k < 3; ++k) {
        out[k] = c * n[k] + s * (cos(ph) * e1[k] + sin(ph) * e2[k]);
    }
}

void see_randoms(uint32_t seed, uint32_t impact, uint32_t step, uint32_t block, float r[4]) {
    const HemPhilox4 c = {{impact, step, block, 0u}};
    const HemPhilox4 w = hem_philox4x32_10(c, seed, SEE_KEY);
    for (int i = 0; i < 4; ++i) {
        r[i] = hem_u01(w.v[i]);
    }
}
