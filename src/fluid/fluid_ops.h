/*
 * Document operators of the fluid module (fluid.setup), joined into the operator registry
 * (doc/doc.h) so the app, MCP and scripts set up flow through one undo history.
 */
#ifndef HEM_FLUID_OPS_H
#define HEM_FLUID_OPS_H

#include "doc/doc.h"

const HemOperator *hem_fluid_operators(int *count);

#endif
