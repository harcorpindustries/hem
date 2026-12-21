/*
 * The electromagnetic module of the world engine, time-harmonic: it runs the FDTD solver
 * (src/fdtd, through the public solver API) on the scene's domain, materials, objects and
 * continuous-wave sources until the fields are periodic, and publishes the cycle-averaged
 * absorbed power density
 *
 *     loss_density = <(sigma + omega eps0 eps'') E^2> = 1/2 (sigma + omega eps0 eps'') |E|^2
 *
 * on the cells of the domain, for heat and other slow physics, with the root-mean-square
 * electric field of each component (e_rms, V/m: the cycle mean of E_c^2 over the four edges of
 * that component around a cell) and the loss current density j_rms = sigma_eff e_rms (A/m^2,
 * sigma_eff = sigma + omega eps0 eps'' of the material at the cell's centre). With a coupling into
 * <name>.temperature, materials listed in its `dependence` take eps_r and sigma at the mean
 * temperature of each object, and the fields are solved again when an object's temperature
 * has moved by `temperature_update` (a quasi-static loop: EM <-> heat). docs/physics/heat.md.
 */
#ifndef HEM_WORLD_MODULE_EM_H
#define HEM_WORLD_MODULE_EM_H

#include "hem/scene.h"
#include "hem/world.h"
#include "schema/options.h"

extern const HemModuleClass hem_em_module;

void *hem_em_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                            char *err, size_t err_size);
void hem_em_release_config(void *config);

/* The module's option sets (module.em, em.dependence), for the registry. */
const HemOptionSet *hem_em_option_sets(int *count);

/* What an em module did (for tools and tests). */
typedef struct HemEmReport {
    double frequency;   /* Hz */
    double power;       /* W absorbed in the domain now */
    int solves;         /* field solutions so far */
    long fdtd_steps;    /* FDTD steps of the last solution */
    double energy_out;  /* J emitted as loss so far */
    double temperature; /* K: mean temperature of the first temperature-dependent object at
                           the last solve (NAN: none) */
    double reserved[3];
} HemEmReport;

/* The report of module `module` when it is an em module; -1 otherwise. */
int hem_em_module_report(HemWorld *w, int module, HemEmReport *out);

#endif
