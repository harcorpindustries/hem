/*
 * Schema version 2 of the scene format: material physics groups, the material library and the
 * world block (regions, physics, couplings, outputs). Internal to the scene loader and writer.
 */
#ifndef HEM_SCENE_WORLD_H
#define HEM_SCENE_WORLD_H

#include "hem/scene.h"

#include <cJSON.h>
#include <stddef.h>

/* The world block and every material's physics groups of a version 2 document. */
int hem_scene_world_parse(const cJSON *root, HemScene *s, char *err, size_t err_size);
/* Ranges and consistency of the world block (part of hem_scene_validate). */
int hem_scene_world_validate(const HemScene *s, char *err, size_t err_size);
void hem_scene_world_free(HemWorldScene *w);

/* Writer side: the world sections, and one material's physics groups. */
void hem_scene_world_write(cJSON *root, const HemScene *s);
void hem_scene_material_write_physics(cJSON *material, const HemScene *s, const char *name);

/* Frames, the environment and frame placements (scene_frames.c). */
int hem_scene_frames_parse(const cJSON *root, HemScene *s, char *err, size_t err_size);
int hem_scene_frames_validate(const HemScene *s, char *err, size_t err_size);
void hem_scene_frames_write(cJSON *root, const HemScene *s);
void hem_scene_object_write_frame(cJSON *obj, const HemScene *s, const char *name);
int hem_scene_frames_used(const HemScene *s);
void hem_scene_frames_free(HemWorldScene *w);

/* A number given as 1.5 or as {"value": 1.5, ...}: 0 when found, 1 when absent, -1 when bad. */
int hem_scene_number_or_value(const cJSON *obj, const char *key, double *out);

#endif
