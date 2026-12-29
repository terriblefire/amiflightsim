/* What other aircraft look like. */
#ifndef CORE_AIRCRAFT_H
#define CORE_AIRCRAFT_H

#include "core/scene.h"

enum { LOOK_HIGH_WING, LOOK_LOW_WING, LOOK_JET, LOOK_PROP, LOOK_HEAVY, LOOKS };       /* tools/routes.py too */

/* x right, y ahead, z up; the wheels touch at -aircraft_wheels() */
const mesh_t *aircraft_mesh(int look);
fix8 aircraft_wheels(int look);
fix8 aircraft_radius(int look);

#endif
