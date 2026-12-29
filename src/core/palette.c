#include "core/palette.h"

uint8_t palette_rgb[256][3];

/* the darkest and lightest shade of each ramp */
static const uint8_t ends[RAMPS][2][3] = {
	[RAMP_GREY]   = {{   0,   0,   0 }, { 255, 255, 255 }},
	[RAMP_WATER]  = {{   8,  24,  48 }, {  72, 120, 160 }},
	[RAMP_SAND]   = {{  72,  60,  36 }, { 232, 212, 160 }},
	[RAMP_GRASS]  = {{  16,  36,  12 }, { 128, 176,  84 }},
	[RAMP_FOREST] = {{   8,  24,  12 }, {  64, 112,  60 }},
	[RAMP_MOOR]   = {{  36,  28,  20 }, { 164, 140,  96 }},
	[RAMP_TARMAC] = {{  20,  20,  24 }, { 124, 124, 128 }},
	[RAMP_WALL]   = {{  48,  44,  40 }, { 228, 220, 204 }},
	[RAMP_ROOF]   = {{  40,  16,  12 }, { 184,  96,  72 }},
	[RAMP_SKY]    = {{  56, 104, 184 }, { 208, 224, 236 }},
	[RAMP_CROP]   = {{  44,  44,  16 }, { 188, 184, 104 }},
	[RAMP_TOWN]   = {{  40,  36,  36 }, { 176, 164, 156 }},
	[RAMP_SIGNAL] = {{ 232,  40,  32 }, {  56, 200,  72 }},
	[RAMP_MAGENTA] = {{ 40,   0,  40 }, { 255,  72, 255 }},
	[RAMP_YELLOW] = {{  40,  32,   0 }, { 255, 212,   0 }},
	[RAMP_PANEL]  = {{  12,  12,  16 }, {  96,  96, 104 }},
};

void palette_init(void)
{
	int ramp, shade, c;

	for (ramp = 0; ramp < RAMPS; ramp++)
		for (shade = 0; shade < 16; shade++)
			for (c = 0; c < 3; c++) {
				int lo = ends[ramp][0][c], hi = ends[ramp][1][c];
				palette_rgb[COLOR(ramp, shade)][c] =
					(uint8_t)(lo + (hi - lo) * shade / 15);
			}
}
