/*
 * Scene parsing that is not part of the public API (hem/scene.h has the public calls).
 */
#ifndef HEM_SCENE_SCENE_JSON_H
#define HEM_SCENE_SCENE_JSON_H

#include "hem/scene.h"

#include <stddef.h>

/** hem_scene_parse_json, with relative mesh paths resolved against the folder of `file` (a
 *  project or scene file the text came from; NULL: the working folder). */
int hem_scene_parse_json_in(const char *text, const char *file, HemScene *s, char *err,
                            size_t err_size);

#endif
