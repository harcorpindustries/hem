/*
 * Secondary electron emission where charged particles of the particle-in-cell solver hit metal
 * (particles.secondary_emission): the yield models, the energy and direction of the released
 * electrons, and the table that says which rule applies to an impact of a species on a surface.
 * The CPU solver (src/fdtd/pic.c) and the GPU (shaders/pic_see.wgsl, src/fdtd/pic_see_gpu.c)
 * use the same formulas and the same random-number layout.
 *
 * Surfaces: the metal objects of the particle solver (its metal list, 0 .. npec - 1), then the
 * six faces of the domain, x_min, x_max, y_min, y_max, z_min, z_max (npec .. npec + 5), which
 * absorb particles only when they are PEC walls.
 *
 * Random numbers: Philox4x32-10 (src/numerics/philox.h) with the counter (impact, step, block,
 * 0) and the key (seed, SEE_KEY). Block 0: r[0] rounds the expected number of electrons; block
 * 1 + k: the energy (r[0], r[1]) and the direction (r[2], r[3]) of electron k. The CPU numbers
 * impacts in the order it removes particles, the GPU by the impacting particle's slot.
 */
#ifndef HEM_PIC_SEE_H
#define HEM_PIC_SEE_H

#include "hem/scene.h"

#include <stddef.h>
#include <stdint.h>

#define SEE_KEY       0x53454531u /* "SEE1": the second Philox key word */
#define SEE_WALLS     6
#define SEE_MAX_EMIT  8    /* electrons one impact may release (macro-particles) */
#define SEE_E0_EV     12.5 /* Vaughan's threshold of electron-induced emission, eV */
#define SEE_SECONDARY 50.0 /* true secondaries leave below 50 eV (Chung-Everhart cut) */

typedef struct SeeRule {
    int model;     /* HemYieldModel */
    int energy;    /* HemEmitEnergy */
    int electrons; /* species index of the released electrons */
    double gamma, yield_max, energy_max_ev, emit_ev;
} SeeRule;

typedef struct SeeSetup {
    int nspecies;
    int npec;  /* metal objects of the particle solver */
    int nsurf; /* npec + SEE_WALLS */
    int nrules;
    SeeRule rule[HEM_MAX_EMISSION_RULES];
    int *rule_of; /* [nspecies * nsurf]: the rule of an impact of species s on surface f, or -1 */
    double mass[HEM_MAX_SPECIES];   /* kg per real particle */
    double weight[HEM_MAX_SPECIES]; /* real particles per macro-particle */
    double charge[HEM_MAX_SPECIES]; /* C per real particle */
    uint32_t seed;
} SeeSetup;

/** The emission of `scene` (NULL in *out when it has none or it is switched off). `pec_index`
 *  gives the scene object of each of the solver's `npec` metal objects. 0, or -1 with a
 *  message. */
int see_setup_build(const HemScene *scene, int npec, const int *pec_index, SeeSetup **out,
                    char *err, size_t err_size);
void see_setup_free(SeeSetup *m);

/** Electrons per real impacting particle at impact energy e_ev (eV). */
double see_yield(const SeeRule *r, double e_ev);
/** Macro-particles of electrons released by one macro-particle impact of species s: the yield
 *  times the weight ratio, rounded with the uniform number u; at most SEE_MAX_EMIT. */
int see_count(const SeeSetup *m, int s, const SeeRule *r, double e_ev, float u);
/** Energy (eV) of a released electron from two uniform numbers. */
double see_energy(const SeeRule *r, float u1, float u2);
/** A direction drawn from the cosine law about the unit normal n (pointing out of the metal). */
void see_direction(const double n[3], float u1, float u2, double out[3]);
/** Four uniform numbers in [0, 1) of block `block` of impact `impact` in step `step`. */
void see_randoms(uint32_t seed, uint32_t impact, uint32_t step, uint32_t block, float r[4]);

/** The published fits for Ar+ (Phelps and Petrovic 1999), electrons per ion, at the ion's
 *  laboratory energy e_ev (eV). */
double see_argon_ion_dirty(double e_ev);
double see_argon_ion_clean(double e_ev);
/** Vaughan's (1989) electron-induced yield at normal incidence. */
double see_vaughan(double e_ev, double yield_max, double energy_max_ev);

#endif
