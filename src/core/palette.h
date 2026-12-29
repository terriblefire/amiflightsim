/* The 256 colours: 16 ramps of 16 shades, dark to light. */
#ifndef CORE_PALETTE_H
#define CORE_PALETTE_H

#include <stdint.h>

enum {
	RAMP_GREY, RAMP_WATER, RAMP_SAND, RAMP_GRASS, RAMP_FOREST, RAMP_MOOR, RAMP_TARMAC,
	RAMP_WALL, RAMP_ROOF, RAMP_SKY, RAMP_PANEL, RAMP_CROP, RAMP_TOWN,
	RAMP_SIGNAL,                    /* red to green, for the instruments */
	RAMP_MAGENTA,                   /* GPS courses */
	RAMP_YELLOW,                    /* what is painted on taxiways, and its lights */
	RAMPS
};

#define COLOR(ramp, shade)  ((ramp) * 16 + (shade))

extern uint8_t palette_rgb[256][3];

void palette_init(void);

#endif
