/*
 * Document operators of the structures module (struct.setup), joined into the operator
 * registry (doc/doc.h) so the app, MCP and scripts set up structures through one undo history.
 */
#ifndef HEM_STRUCT_OPS_H
#define HEM_STRUCT_OPS_H

#include "doc/doc.h"

const HemOperator *hem_struct_operators(int *count);

#endif
