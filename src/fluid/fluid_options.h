/*
 * Option sets of the fluid module: module.fluid and the sets of its lists (boundaries, forces,
 * probes, planes). They live with the module and join the option registry (schema/options.h), so
 * the scene loader, the MCP tools and the app's editors read them like every other set.
 */
#ifndef HEM_FLUID_OPTIONS_H
#define HEM_FLUID_OPTIONS_H

#include "schema/options.h"

/* The fluid module's sets, for the registry. */
const HemOptionSet *hem_fluid_option_sets(int *count);

#endif
