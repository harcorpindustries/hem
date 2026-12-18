/*
 * Option sets of the rigid-body module: module.rigid and the sets of its lists (bodies,
 * joints). They live with the module and join the option registry (schema/options.h), so the
 * scene loader, the MCP tools and the app's editors read them like every other set.
 */
#ifndef HEM_RIGID_OPTIONS_H
#define HEM_RIGID_OPTIONS_H

#include "schema/options.h"

const HemOptionSet *hem_rigid_option_sets(int *count);

#endif
