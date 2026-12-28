/* The ground under a point, from the finest meshes of the scene. */
#ifndef CORE_GROUND_H
#define CORE_GROUND_H

#include "core/scene.h"

typedef struct {
	fix8 x, y, z;                   /* a point on it */
	int32_t slope_x, slope_y;       /* Q14, height gained per metre east and north */
	int water;
} ground_t;

/* 0 = off the map, which is taken to be the sea */
int ground_find(const scene_t *s, fix8 x, fix8 y, ground_t *g);
fix8 ground_height(const ground_t *g, fix8 x, fix8 y);

#endif
