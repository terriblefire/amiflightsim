/* The inner loop of the polygon filler: C on the Mac, assembly on the Amiga. */
#ifndef RENDER_FILL_H
#define RENDER_FILL_H

#include <stdint.h>

#ifdef __m68k__
#define REG(r) __asm(r)
#else
#define REG(r)
#endif

/* Fill `lines` (1 or more) lines, SCREEN_W apart, from `row` down. On each, the pixels from
 * left>>16 up to but not including right>>16 get the colour (repeated in all four bytes);
 * then both edges move by their slopes. Returns the number of pixels filled. */
uint32_t fill_lines(uint8_t *row REG("a0"), int32_t left REG("d0"), int32_t right REG("d1"),
                    int32_t left_slope REG("d2"), int32_t right_slope REG("d3"),
                    uint32_t color4 REG("d4"), int32_t lines REG("d7"));

#endif
