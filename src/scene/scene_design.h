/*
 * The design sections of a scene document (scene_design.c). Internal to the scene loader and
 * writer.
 */
#ifndef HEM_SCENE_DESIGN_H
#define HEM_SCENE_DESIGN_H

#include "hem/scene.h"

#include <cJSON.h>
#include <stddef.h>

/* 1 when the top-level key is a design section. */
int hem_scene_design_key(const char *key);
/* Check the design sections of root and keep them in s->design. 0, or -1 with a message. */
int hem_scene_design_parse(const cJSON *root, HemScene *s, char *err, size_t err_size);
/* 1 when the scene has any of the CAD sections (variables, datums, sketches): it is then
 * written as schema_version 3. */
int hem_scene_design_present(const HemScene *s);
/* Add s->design's sections to root. */
void hem_scene_design_write(cJSON *root, const HemScene *s);

#endif
