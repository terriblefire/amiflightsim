#include <string.h>

#include "core/palette.h"
#include "render/panel.h"
#include "render/render.h"

#define PAPER COLOR(RAMP_PANEL, 3)
#define INK   COLOR(RAMP_GREY, 14)
#define LABEL COLOR(RAMP_GREY, 9)

/* five rows of three pixels, an octal digit a row */
static const uint16_t digits[10] = {
	075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717
};
static const uint16_t letters[26] = {
	075755, 065656, 074447, 065556, 074747, 074744, 074557, 055755, 072227, 011157,
	055655, 044447, 057755, 065555, 075557, 075744, 075571, 075765, 074717, 072222,
	055557, 055552, 055775, 055255, 055222, 071247
};

static uint16_t glyph(char c)
{
	if (c >= '0' && c <= '9')
		return digits[c - '0'];
	if (c >= 'A' && c <= 'Z')
		return letters[c - 'A'];
	return c == '-' ? 000700 : c == '.' ? 000002 : 0;
}

int draw_text(uint8_t *frame, int x, int y, const char *s, uint8_t ink, uint8_t paper)
{
	for (; *s; s++, x += 8) {
		uint16_t g = glyph(*s);
		uint8_t *d = frame + y * SCREEN_W + x;
		int row, col;

		for (row = 0; row < 10; row++, d += SCREEN_W)
			for (col = 0; col < 6; col++)
				d[col] = g & (040000 >> (row / 2 * 3 + col / 2)) ? ink : paper;
	}
	return x;
}

/* right-aligned number, tenths = 1 puts a point before the last digit */
static void number(uint8_t *frame, int x, int y, int32_t v, int width, int tenths)
{
	char s[12];
	int i = width, minus = v < 0;

	if (minus)
		v = -v;
	s[i] = 0;
	do {
		s[--i] = (char)('0' + v % 10);
		v /= 10;
		if (tenths && i == width - 1 && i > 0)
			s[--i] = '.';
	} while (i > 0 && (v || (tenths && i == width - 2)));
	if (minus && i > 0)
		s[--i] = '-';
	while (i > 0)
		s[--i] = ' ';
	draw_text(frame, x, y, s, INK, PAPER);
}

/* where each readout is: labels on the first and third lines, values under them */
enum { X_KT = 12, X_ALT = 60, X_CLIMB = 132, X_HDG = 204, X_FPS = 252,
       X_POWER = 12, X_FLAPS = 76, X_TRIM = 140, X_NOTE = 204 };
#define LINE(n) (VIEW_H + 6 + (n) * 14)

void panel_background(uint8_t *frame)
{
	memset(frame + VIEW_H * SCREEN_W, PAPER, (SCREEN_H - VIEW_H) * SCREEN_W);
	memset(frame + VIEW_H * SCREEN_W, COLOR(RAMP_PANEL, 13), SCREEN_W);
	draw_text(frame, X_KT, LINE(0), "KT", LABEL, PAPER);
	draw_text(frame, X_ALT, LINE(0), "ALT FT", LABEL, PAPER);
	draw_text(frame, X_CLIMB, LINE(0), "FT MIN", LABEL, PAPER);
	draw_text(frame, X_HDG, LINE(0), "HDG", LABEL, PAPER);
	draw_text(frame, X_FPS, LINE(0), "FPS", LABEL, PAPER);
	draw_text(frame, X_POWER, LINE(2), "POWER", LABEL, PAPER);
	draw_text(frame, X_FLAPS, LINE(2), "FLAPS", LABEL, PAPER);
	draw_text(frame, X_TRIM, LINE(2), "TRIM", LABEL, PAPER);
}

void panel_update(uint8_t *frame, const flight_t *f, uint32_t fps10)
{
	const char *note = f->crashed ? "CRASHED" : f->stalled ? "STALL  " : "       ";

	number(frame, X_KT, LINE(1), flight_knots(f), 3, 0);
	number(frame, X_ALT, LINE(1), flight_feet(f), 6, 0);
	number(frame, X_CLIMB, LINE(1), flight_climb(f), 6, 0);
	number(frame, X_HDG, LINE(1), (int32_t)((uint32_t)f->cam.heading * 360 >> 16), 3, 0);
	number(frame, X_FPS, LINE(1), (int32_t)fps10, 4, 1);
	number(frame, X_POWER, LINE(3), f->throttle * 100 / 16384, 5, 0);
	number(frame, X_FLAPS, LINE(3), f->flap_lever * 10, 5, 0);
	number(frame, X_TRIM, LINE(3), f->trim * 100 / 16384, 4, 0);
	draw_text(frame, X_NOTE, LINE(2), note, INK, PAPER);
	draw_text(frame, X_NOTE, LINE(3), f->crashed ? "PRESS RETURN" : "            ", INK, PAPER);
}
