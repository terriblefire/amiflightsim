/* A scenery pack made by tools/make_world.py. */
#ifndef CORE_WORLD_H
#define CORE_WORLD_H

#include "core/scene.h"

#define WORLD_VIEWS 41

/* Open all the packs in a drawer and those in it, *.world, and the .nav that goes with them. NULL = failed,
 * and *error says why ("" = there are none); if it worked, *error is NULL. */
const scene_t *world_open(const char *drawer, const char **error);
void world_close(void);
/* Have the scenery round a place in memory, as fine as it is seen from there, and a little more each time for
 * what comes next. To be told of every move. */
void world_near(const vec3 *pos);
/* The tile that is there, NULL = open sea; and its finest level, wherever it is, NULL = cannot be read. */
const object_t *world_tile(fix8 x, fix8 y);
const mesh_t *world_finest(const object_t *o);
int world_loaded(void);                         /* 0 = there is no pack */
int world_lists(void);                          /* how many packs have something near enough for their list to be in memory */
extern uint32_t w_reads, w_bytes;               /* how often it went to the disk since the start, and for how much */
void world_start(camera_t *cam);                /* lined up on the runway */
void world_view(int n, camera_t *cam);          /* the views the frame tests render */

#endif
