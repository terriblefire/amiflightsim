/* The instruments under the 3D window: airspeed, attitude and altimeter, then turn and slip,
 * heading and climb, with a line of readouts below. */
#ifndef RENDER_PANEL_H
#define RENDER_PANEL_H

#include "core/flight.h"

/* The first draws everything that stays put; the second only what has moved since. */
void panel_background(uint8_t *frame);
void panel_update(uint8_t *frame, const flight_t *f, uint32_t fps10);

#endif
