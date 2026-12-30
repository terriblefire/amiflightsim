/* A scenery pack made by tools/make_world.py. */
#ifndef CORE_WORLD_H
#define CORE_WORLD_H

#include "core/scene.h"

#define WORLD_VIEWS 36

/* Load a pack, NAME.world, and the NAME.nav beside it. NULL = failed, and *error says why ("" = there is no such file); if it
 * worked, *error is NULL. */
const scene_t *world_open(const char *path, const char **error);
void world_close(void);
void world_start(camera_t *cam);                /* lined up on the runway */
void world_view(int n, camera_t *cam);          /* the views the frame tests render */

#endif
