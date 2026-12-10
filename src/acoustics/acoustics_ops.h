/*
 * Document operators of the acoustics module (acoustics.setup), joined into the operator
 * registry (doc/doc.h) so the app, MCP and scripts set up acoustics through one undo history.
 */
#ifndef HEM_ACOUSTICS_OPS_H
#define HEM_ACOUSTICS_OPS_H

#include "doc/doc.h"

const HemOperator *hem_acoustics_operators(int *count);

#endif
