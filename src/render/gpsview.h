/* The GPS navigator of core/gps.h, in place of the view out of the window. */
#ifndef RENDER_GPSVIEW_H
#define RENDER_GPSVIEW_H

#include "core/gps.h"

/* All of it. nav = what the needles show. */
/* over the view, while the GPS is not on the screen: that there is a message */
void gps_message(uint8_t *frame, const gps_t *g);
void gps_draw(uint8_t *frame, const gps_t *g, const scene_t *s, const flight_t *f, const nav_reading *nav, int squawk);

#endif
