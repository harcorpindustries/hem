/*
 * The collisions of a scene's charged particles with a background gas (particles.collisions),
 * ready for the particle-in-cell solvers: one MccSpecies per colliding species (built-in argon
 * cross-sections or an LXCat file), the gas, the collision probability per step, and the random
 * numbers each particle's test uses.
 *
 * Random numbers: Philox4x32-10 (src/numerics/philox.h) with the counter (slot, step, block, 0)
 * and the key (seed, MCC_KEY); block 0 gives r[0..3] (r[0] decides whether the particle
 * collides), blocks 1 and 2 the rest. The GPU (shaders/pic_mcc.wgsl) makes the same words for
 * the same counter and key, so a seed gives a reproducible run on either device. The CPU keys
 * by the particle's index in its store and the GPU by its slot, so the two devices draw
 * different samples of the same distributions: their totals agree statistically, not bit for
 * bit.
 */
#ifndef HEM_PIC_MCC_SETUP_H
#define HEM_PIC_MCC_SETUP_H

#include "hem/scene.h"
#include "pic/mcc.h"

#include <stddef.h>
#include <stdint.h>

#define MCC_KEY 0x4D434331u /* "MCC1": the second Philox key word */

typedef struct MccSetup {
    MccGas gas;
    uint32_t seed;
    double dt;                       /* s, the PIC step */
    int nspecies;                    /* the PIC species */
    MccSpecies *sp[HEM_MAX_SPECIES]; /* NULL: the species does not collide */
    int ion_of[HEM_MAX_SPECIES];     /* ionisation: the species of the ions made, -1 */
    double prob[HEM_MAX_SPECIES];    /* probability of a collision test passing per step */
    double weight[HEM_MAX_SPECIES];  /* real particles per macro-particle */
    char gas_name[HEM_NAME_MAX];
} MccSetup;

/** The collisions of `scene` for a PIC step dt: NULL in *out when the scene has none (or they
 *  are switched off). LXCat files are read here. 0, or -1 with a message. */
int mcc_setup_build(const HemScene *scene, double dt, MccSetup **out, char *err, size_t err_size);
void mcc_setup_free(MccSetup *m);

/** Four uniform numbers in [0, 1) of block `block` (0, 1, 2) of a particle's test. */
void mcc_randoms(uint32_t seed, uint32_t slot, uint32_t step, uint32_t block, float r[4]);

/** The built-in argon cross-sections (mcc_argon.c): electron elastic (momentum transfer),
 *  excitation and ionisation, or Ar+ isotropic and charge exchange, each only when its flag is
 *  set. Tables on a logarithmic energy grid from the published analytic fits; s->mass is set by
 *  the caller. 0, or -1 when a table does not fit. */
int mcc_argon_electron(MccSpecies *s, int elastic, int excitation, int ionisation);
int mcc_argon_ion(MccSpecies *s, int isotropic, int charge_exchange);

#endif
