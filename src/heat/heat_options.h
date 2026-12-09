/*
 * Option sets of the heat module: module.heat and the sets of its lists (boundaries, sources,
 * contacts, anisotropy). They live with the module and join the option registry
 * (world/options.h), so the scene loader, the MCP tools and the app's editors read them like
 * every other set.
 */
#ifndef HEM_HEAT_OPTIONS_H
#define HEM_HEAT_OPTIONS_H

#include "world/options.h"

int hem_heat_option_set_count(void);
const HemOptionSet *hem_heat_option_set_at(int index);

#endif
