/* What is said on the radio, and what can be, over the view or the GPS. */
#ifndef RENDER_ATCVIEW_H
#define RENDER_ATCVIEW_H

#include "core/atc.h"

void atc_draw(uint8_t *frame, const atc_t *a, const gps_t *g, const flight_t *f, int menu);

#endif
