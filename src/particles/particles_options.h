/*
 * Option sets of the particle module: module.lagrangian, the sets of its lists (species,
 * sources, boundaries) and the lagrangian.setup operator's parameters. They live with the module
 * and join the option registry (schema/options.h).
 */
#ifndef HEM_PARTICLES_OPTIONS_H
#define HEM_PARTICLES_OPTIONS_H

#include "schema/options.h"

const HemOptionSet *hem_lagrangian_option_sets(int *count);

#endif
