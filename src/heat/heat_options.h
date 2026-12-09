/*
 * Option sets of the heat module: module.heat and the sets of its lists (boundaries, sources,
 * contacts, anisotropy). They live with the module and join the option registry
 * (schema/options.h), so the scene loader, the MCP tools and the app's editors read them like
 * every other set.
 */
#ifndef HEM_HEAT_OPTIONS_H
#define HEM_HEAT_OPTIONS_H

#include "schema/options.h"

/* The heat module's sets, for the registry. */
const HemOptionSet *hem_heat_option_sets(int *count);

#endif
