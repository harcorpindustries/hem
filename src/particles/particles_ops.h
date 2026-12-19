/*
 * Document operators of the particle module (lagrangian.setup), joined into the operator
 * registry (doc/doc.h) so the app, MCP and scripts set up particles through one undo history.
 */
#ifndef HEM_PARTICLES_OPS_H
#define HEM_PARTICLES_OPS_H

#include "doc/doc.h"

const HemOperator *hem_lagrangian_operators(int *count);

#endif
