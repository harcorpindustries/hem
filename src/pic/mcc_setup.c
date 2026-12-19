/*
 * The collisions of a scene's charged particles with a background gas (mcc_setup.h).
 */
#include "pic/mcc_setup.h"

#include "numerics/philox.h"
#include "scene/mesh_gate.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LXCAT_MAX_BYTES (16u * 1024u * 1024u)

static int serr(char *err, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
    return -1;
}

void mcc_randoms(uint32_t seed, uint32_t slot, uint32_t step, uint32_t block, float r[4]) {
    const HemPhilox4 c = {{slot, step, block, 0u}};
    const HemPhilox4 w = hem_philox4x32_10(c, seed, MCC_KEY);
    for (int i = 0; i < 4; ++i) {
        r[i] = hem_u01(w.v[i]);
    }
}

void mcc_setup_free(MccSetup *m) {
    if (!m) {
        return;
    }
    for (int i = 0; i < HEM_MAX_SPECIES; ++i) {
        free(m->sp[i]);
    }
    free(m);
}

/* The whole text of an LXCat file (caller frees). */
static char *read_text(const char *path, char *err, size_t n) {
    char why[256];
    FILE *f = hem_open_regular(path, why, sizeof why);
    if (!f) {
        serr(err, n, "cannot open the LXCat file '%s': %s", path, why);
        return NULL;
    }
    char *buf = NULL;
    size_t len = 0, cap = 0;
    for (;;) {
        if (len + 4096u + 1u > cap) {
            if (cap >= LXCAT_MAX_BYTES) {
                free(buf);
                (void)fclose(f); /* read only: nothing to flush */
                serr(err, n, "the LXCat file '%s' is larger than 16 MiB", path);
                return NULL;
            }
            cap = cap ? 2u * cap : 65536u;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) {
                free(buf);
                (void)fclose(f); /* read only: nothing to flush */
                serr(err, n, "out of memory");
                return NULL;
            }
            buf = nb;
        }
        const size_t got = fread(buf + len, 1, 4096u, f);
        len += got;
        if (got < 4096u) {
            break;
        }
    }
    (void)fclose(f); /* read only: nothing to flush */
    buf[len] = '\0';
    return buf;
}

/* Keep only the processes the set switches on (an LXCat file has them all). */
static void keep_switched_on(MccSpecies *s, const HemCollisionSet *cs) {
    int k = 0;
    for (int i = 0; i < s->nproc; ++i) {
        const MccKind kind = s->proc[i].kind;
        const int on = (kind == MCC_ELASTIC && cs->elastic) ||
                       (kind == MCC_EXCITATION && cs->excitation) ||
                       (kind == MCC_IONISATION && cs->ionisation);
        if (on) {
            if (k != i) {
                s->proc[k] = s->proc[i];
            }
            ++k;
        }
    }
    s->nproc = k;
}

int mcc_setup_build(const HemScene *scene, double dt, MccSetup **out, char *err, size_t n) {
    *out = NULL;
    const HemParticles *pp = scene->particles;
    const HemCollisions *c = pp ? pp->collisions : NULL;
    if (!c || !c->enabled || c->n_sets == 0) {
        return 0;
    }
    MccSetup *m = (MccSetup *)calloc(1, sizeof *m);
    if (!m) {
        return serr(err, n, "out of memory (collisions)");
    }
    m->gas.density = hem_collisions_density(c);
    m->gas.temperature = c->temperature;
    m->gas.mass = c->mass_amu * HEM_AMU;
    m->seed = c->seed;
    m->dt = dt;
    m->nspecies = pp->n_species;
    snprintf(m->gas_name, sizeof m->gas_name, "%s", c->gas);
    for (int i = 0; i < HEM_MAX_SPECIES; ++i) {
        m->ion_of[i] = -1;
    }
    for (int i = 0; i < pp->n_species && i < HEM_MAX_SPECIES; ++i) {
        m->weight[i] = pp->species[i].weight;
    }
    for (int k = 0; k < c->n_sets; ++k) {
        const HemCollisionSet *cs = &c->sets[k];
        const int sp = hem_scene_find_species(scene, cs->species);
        if (sp < 0 || sp >= HEM_MAX_SPECIES || m->sp[sp]) {
            mcc_setup_free(m);
            return serr(err, n, "collisions: species '%s' is unknown or has two sets", cs->species);
        }
        MccSpecies *s = (MccSpecies *)calloc(1, sizeof *s);
        if (!s) {
            mcc_setup_free(m);
            return serr(err, n, "out of memory (collisions)");
        }
        m->sp[sp] = s;
        s->mass = pp->species[sp].mass;
        int rc = 0;
        if (cs->kind == HEM_COLL_ION) {
            rc = mcc_argon_ion(s, cs->isotropic, cs->charge_exchange);
        } else if (cs->data == HEM_XS_ARGON) {
            rc = mcc_argon_electron(s, cs->elastic, cs->excitation, cs->ionisation);
        } else {
            char *text = read_text(cs->file, err, n);
            if (!text) {
                mcc_setup_free(m);
                return -1;
            }
            char why[256];
            rc = mcc_parse_lxcat(text, cs->target[0] ? cs->target : NULL, s, why, sizeof why);
            free(text);
            if (rc != 0) {
                mcc_setup_free(m);
                return serr(err, n, "collisions of '%s': %s", cs->species, why);
            }
            keep_switched_on(s, cs);
        }
        if (rc != 0) {
            mcc_setup_free(m);
            return serr(err, n, "collisions of '%s': the cross-section tables do not fit",
                        cs->species);
        }
        int ionises = 0;
        for (int i = 0; i < s->nproc; ++i) {
            ionises |= s->proc[i].kind == MCC_IONISATION;
        }
        if (ionises) {
            const int ion = hem_scene_find_species(scene, cs->ion_species);
            if (ion < 0 || ion == sp) {
                mcc_setup_free(m);
                return serr(err, n, "collisions of '%s': ionisation needs ion_species",
                            cs->species);
            }
            m->ion_of[sp] = ion;
        }
        mcc_prepare(s, &m->gas);
        m->prob[sp] = mcc_probability(s, dt);
    }
    *out = m;
    return 0;
}
