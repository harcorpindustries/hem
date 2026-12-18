/*
 * Option sets of the structures module: module.struct and the sets of its lists (boundaries,
 * sources, probes). They live with the module and join the option registry (schema/options.h),
 * so the scene loader, the MCP tools and the app's editors read them like every other set.
 */
#ifndef HEM_STRUCT_OPTIONS_H
#define HEM_STRUCT_OPTIONS_H

#include "schema/options.h"

const HemOptionSet *hem_struct_option_sets(int *count);

#endif
