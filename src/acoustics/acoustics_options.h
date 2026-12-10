/*
 * Option sets of the acoustics module: module.acoustics and the sets of its lists (boundaries,
 * sources, probes, monitors). They live with the module and join the option registry
 * (schema/options.h), so the scene loader, the MCP tools and the app's editors read them like
 * every other set.
 */
#ifndef HEM_ACOUSTICS_OPTIONS_H
#define HEM_ACOUSTICS_OPTIONS_H

#include "schema/options.h"

/* The acoustics module's sets, for the registry. */
const HemOptionSet *hem_acoustics_option_sets(int *count);

#endif
