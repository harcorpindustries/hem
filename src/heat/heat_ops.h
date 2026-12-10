/*
 * Document operators of the heat module (heat.setup), joined into the operator registry
 * (doc/doc.h) so the app, MCP and scripts edit heat physics through one undo history.
 */
#ifndef HEM_HEAT_OPS_H
#define HEM_HEAT_OPS_H

#include "doc/doc.h"

const HemOperator *hem_heat_operators(int *count);

#endif
