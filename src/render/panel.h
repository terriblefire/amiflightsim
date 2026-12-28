/* The strip under the 3D window: plain readouts for now, no dials. */
#ifndef RENDER_PANEL_H
#define RENDER_PANEL_H

#include "core/flight.h"

void panel_background(uint8_t *frame);
void panel_update(uint8_t *frame, const flight_t *f, uint32_t fps10);

/* 3x5 letters at twice the size, 8 pixels apart; returns the x after the text */
int draw_text(uint8_t *frame, int x, int y, const char *s, uint8_t ink, uint8_t paper);

#endif
