/*
 * Module kinds the world can build from a scene (scene format version 2, "physics" entries),
 * each with its option set (schema/options.h), and the builder that turns a scene's world block
 * into a set-up HemWorld.
 *
 * Built in so far: "source" and "relaxation", small reference modules with exact solutions that
 * exercise regions, couplings, checkpoints and the energy budget end to end. The physics modules
 * (electromagnetics, heat, ...) register here as they arrive.
 */
#ifndef HEM_WORLD_MODULES_H
#define HEM_WORLD_MODULES_H

#include "hem/scene.h"
#include "hem/world.h"

#include <stddef.h>

typedef struct HemModuleKind {
    const char *kind;
    const HemModuleClass *cls; /* NULL: known but not available yet (create fails clearly) */
    const char *option_set;    /* id in schema/options.h */
    /* Optional: the configuration create() gets, built from the scene for the module's grid
     * (materials and objects painted on its cells, ...) instead of the entry's JSON alone;
     * release frees it once the module is created. */
    void *(*prepare)(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *grid, char *err,
                     size_t err_size);
    void (*release)(void *config);
} HemModuleKind;

int hem_module_kind_count(void);
const HemModuleKind *hem_module_kind_at(int index);
const HemModuleKind *hem_module_kind_find(const char *kind);

/* A set-up world from the scene's world block: regions ("domain" is the electromagnetic
 * domain), physics modules (configuration: each entry's JSON, checked against its option set)
 * and couplings. NULL with a message in err. */
HemWorld *hem_world_from_scene(const HemScene *s, char *err, size_t err_size);

/* The grid of a region given as min / max / cell size: whole cells, the cell size kept, the
 * upper bound rounded to the nearest whole cell. */
HemGridSpec hem_region_grid(const double min[3], const double max[3], const double cell[3]);

#endif
