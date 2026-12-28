/* The reference for src/amiga/fill.s, which must fill exactly the same pixels. */
#include <string.h>

#include "render/fill.h"
#include "render/render.h"

uint32_t fill_lines(uint8_t *row, int32_t left, int32_t right, int32_t left_slope,
                    int32_t right_slope, uint32_t color4, int32_t lines)
{
	uint32_t pixels = 0;

	for (; lines; lines--, row += SCREEN_W) {
		int x = left >> 16, n = (right >> 16) - x;

		if (n > 0) {
			memset(row + x, (int)(color4 & 255), (size_t)n);
			pixels += (uint32_t)n;
		}
		left += left_slope;
		right += right_slope;
	}
	return pixels;
}
