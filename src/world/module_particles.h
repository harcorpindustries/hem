/*
 * The charged-particle module of the world engine: the scene's particles and fields run on the
 * FDTD solver (particle-in-cell), and the kinetic energy the particles carry into metal (the
 * scene's objects and PEC walls) is published as a heat source, wall_heat (W/m^3), on the
 * domain's cells. Couple it into heat (<heat>.source) to heat the surfaces the particles hit.
 */
#ifndef HEM_WORLD_MODULE_PARTICLES_H
#define HEM_WORLD_MODULE_PARTICLES_H

#include "hem/scene.h"
#include "hem/world.h"
#include "schema/options.h"

extern const HemModuleClass hem_particles_module;

void *hem_particles_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                                   char *err, size_t err_size);
void hem_particles_release_config(void *config);

const HemOptionSet *hem_particles_option_sets(int *count);

typedef struct HemParticlesReport {
    double power;      /* W into metal (the wall-heat rate of the last run) */
    double sampled;    /* J the particles carried into metal over the averaging window */
    double window;     /* s: the averaging window */
    long fdtd_steps;   /* FDTD steps of the last run */
    double energy_out; /* J published as wall heat so far */
    int runs;
    double reserved[3];
} HemParticlesReport;

int hem_particles_module_report(HemWorld *w, int module, HemParticlesReport *out);

#endif
