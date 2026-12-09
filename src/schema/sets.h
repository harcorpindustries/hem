/*
 * The tables behind the option schema registry (schema/options.c): the scene item sets bound to
 * their structs (sets_items.c) and the world model's sets (sets_world.c). Only the registry
 * includes this; everything else asks hem_option_set_* for a set.
 */
#ifndef HEM_SCHEMA_SETS_H
#define HEM_SCHEMA_SETS_H

#include "schema/options.h"

const HemOptionSet *hem_schema_item_sets(int *count);
const HemOptionSet *hem_schema_world_sets(int *count);

#endif
