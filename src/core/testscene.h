/* A made-up coast with an airfield, standing in for real scenery until there is some. */
#ifndef CORE_TESTSCENE_H
#define CORE_TESTSCENE_H

#include "core/scene.h"

#define TEST_POSES 48

const scene_t *testscene_open(void);            /* NULL = out of memory */
void testscene_close(void);
void testscene_start(camera_t *cam);            /* on the runway, ready to go */
void testscene_pose(int n, camera_t *cam);      /* the views the frame tests render */

#endif
