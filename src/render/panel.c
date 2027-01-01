#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/palette.h"
#include "render/lcd.h"
#include "render/panel.h"
#include "render/render.h"

#define PAPER   COLOR(RAMP_PANEL, 3)
#define BEZEL   COLOR(RAMP_PANEL, 10)
#define FACE    COLOR(RAMP_GREY, 1)
#define INK     COLOR(RAMP_GREY, 15)
#define LABEL   COLOR(RAMP_GREY, 9)
#define RED     COLOR(RAMP_SIGNAL, 0)
#define GREEN   COLOR(RAMP_SIGNAL, 15)
#define YELLOW  COLOR(RAMP_SAND, 14)
#define CLEAR   (-1)                    /* paper that lets what is there show through */

#define R       24                      /* of a dial, with its bezel */
#define DIAL_Y  (VIEW_H + 2 + R)
#define TEXT_Y  (VIEW_H + 53)
#define TURN(d) ((angle_t)((int32_t)(d) * 8192 / 45))

enum { SPEED, ATTITUDE, ALTITUDE, SLIP, HEADING, CLIMB, DIALS,
       POWER = DIALS, FLAPS, TRIM, NOTE, FPS, READOUTS };

static int32_t shown[READOUTS];         /* what each shows now, in steps too small to see */
static uint8_t blank[DIALS][2 * R + 1][2 * R + 1];      /* the dials without their hands */
static uint8_t half[2 * R + 1];         /* half the width of the attitude's window, by line */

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

/* 3x5 letters, `size` times as big */
static void text(uint8_t *frame, int x, int y, const char *s, int size, uint8_t ink, int paper)
{
	for (; *s; s++, x += 4 * size) {
		uint16_t g = glyph(*s);
		uint8_t *d = frame + y * SCREEN_W + x;
		int row, col;

		for (row = 0; row < 5 * size; row++, d += SCREEN_W)
			for (col = 0; col < 3 * size; col++)
				if (g & (040000 >> (row / size * 3 + col / size)))
					d[col] = ink;
				else if (paper != CLEAR)
					d[col] = (uint8_t)paper;
	}
}

/* right-aligned number, tenths = 1 puts a point before the last digit */
static void number(uint8_t *frame, int x, int32_t v, int width, int tenths)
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
	text(frame, x, TEXT_Y, s, 2, INK, PAPER);
}

static uint8_t *centre(uint8_t *frame, int dial)
{
	return frame + DIAL_Y * SCREEN_W + 27 + dial * 53;
}

/* Part of a radius, from r0 to r1 pixels out, clockwise from the top. */
static void hand(uint8_t *mid, angle_t a, int r0, int r1, uint8_t color, int wide)
{
	int32_t dx = fx_sin(a), dy = -fx_cos(a), x, y;
	int32_t major = labs(dx) > labs(dy) ? labs(dx) : labs(dy);
	int beside = labs(dx) > labs(dy) ? SCREEN_W : 1;
	int n = (int)((r1 - r0) * major >> 14);

	x = dx * r0 * 4 + 0x8000;
	y = dy * r0 * 4 + 0x8000;
	dx = dx * 65536 / major;
	dy = dy * 65536 / major;
	for (; n >= 0; n--, x += dx, y += dy) {
		uint8_t *d = mid + (y >> 16) * SCREEN_W + (x >> 16);

		*d = color;
		if (wide)
			d[beside] = color;
	}
}

static void mark(uint8_t *mid, angle_t a, int r, const char *s, uint8_t color)
{
	int x = ((fx_sin(a) * r + 0x2000) >> 14) - 2 * (int)strlen(s) + 1;
	int y = ((-fx_cos(a) * r + 0x2000) >> 14) - 2;

	/* text() counts from the start of a frame, and only adds */
	text(mid + y * SCREEN_W + x, 0, 0, s, 1, color, CLEAR);
}

static void arc(uint8_t *mid, int from, int to, int r, uint8_t color)
{
	for (; from < to; from++)
		hand(mid, TURN(from), r, r, color, 0);
}

static void ticks(uint8_t *mid, int from, int step, int count)
{
	for (; count > 0; count--, from += step)
		hand(mid, TURN(from), 19, 21, INK, 0);
}

/* The aircraft on the attitude and turn dials. */
static void wings(uint8_t *mid, angle_t tilt, uint8_t color)
{
	hand(mid, (angle_t)(TURN(90) + tilt), 4, 13, color, 1);
	hand(mid, (angle_t)(TURN(270) + tilt), 4, 13, color, 1);
	mid[0] = mid[1] = mid[SCREEN_W] = mid[SCREEN_W + 1] = color;
}

#define KNOT  2                         /* degrees of dial to a knot */

static void face(uint8_t *mid, int dial)
{
	char s[2] = "0";
	int x, y;

	for (y = -R; y <= R; y++)
		for (x = -R; x <= R; x++)
			if (x * x + y * y <= R * R + R)
				mid[y * SCREEN_W + x] = x * x + y * y > 22 * 22 + 22 ? BEZEL : FACE;
	switch (dial) {
	case SPEED:
		ticks(mid, 0, 20 * KNOT, 9);
		arc(mid, 49 * KNOT, 128 * KNOT, 22, GREEN);     /* stall to normal cruise */
		arc(mid, 42 * KNOT, 85 * KNOT, 21, INK);        /* flaps allowed */
		arc(mid, 128 * KNOT, 160 * KNOT, 22, YELLOW);
		hand(mid, TURN(160 * KNOT), 18, 22, RED, 1);    /* never past this */
		mark(mid, TURN(40 * KNOT), 14, "40", LABEL);
		mark(mid, TURN(80 * KNOT), 14, "80", LABEL);
		mark(mid, TURN(120 * KNOT), 14, "120", LABEL);
		break;
	case ALTITUDE:
		ticks(mid, 0, 36, 10);
		for (x = 0; x < 10; x++) {
			s[0] = (char)('0' + x);
			mark(mid, TURN(x * 36), 15, s, LABEL);
		}
		break;
	case SLIP:
		for (x = 70; x <= 290; x += x == 110 ? 140 : 20)        /* level, and 3 degrees a second */
			hand(mid, TURN(x), 17, 21, INK, 0);
		mark(mid, TURN(130), 18, "R", LABEL);
		mark(mid, TURN(230), 18, "L", LABEL);
		for (y = 11; y <= 15; y++)
			memset(mid + y * SCREEN_W - 9, y == 11 || y == 15 ? LABEL : COLOR(RAMP_GREY, 4), 19);
		break;
	case CLIMB:
		ticks(mid, 270 - 160, 40, 9);           /* every 500 feet a minute */
		mark(mid, TURN(270), 14, "0", LABEL);
		mark(mid, TURN(270 + 80), 14, "1", LABEL);
		mark(mid, TURN(270 - 80), 14, "1", LABEL);
		mark(mid, TURN(270 + 160), 14, "2", LABEL);
		mark(mid, TURN(270 - 160), 14, "2", LABEL);
		break;
	case HEADING:
		hand(mid, 0, 21, 23, YELLOW, 1);
		break;
	}
}

/* Sky and ground, by lines: where the horizon crosses each moves by the same step. */
static void attitude(uint8_t *mid, angle_t roll, int up)
{
	const uint8_t sky = COLOR(RAMP_SKY, 4), ground = COLOR(RAMP_MOOR, 7);
	int32_t s = fx_sin(roll), c = fx_cos(roll), at = 0, step = 0;
	int y;

	if (s) {                        /* roll goes by 1/256 turns, so s is 402 at least */
		step = c * 65536 / s;
		at = up * 16384 / s * 65536 + 21 * step;
	}
	for (y = -21; y <= 21; y++, at -= step) {
		int w = half[y + R], split;
		uint8_t *d = mid + y * SCREEN_W - w;

		if (s)
			split = (at >> 16) + w;
		else
			split = (c > 0 ? y < up : -y < up) ? 2 * w + 1 : 0;
		split = split < 0 ? 0 : split > 2 * w + 1 ? 2 * w + 1 : split;
		memset(d, s < 0 ? ground : sky, (size_t)split);
		memset(d + split, s < 0 ? sky : ground, (size_t)(2 * w + 1 - split));
	}
	wings(mid, 0, YELLOW);
}

static int32_t clamp(int32_t v, int32_t low, int32_t high)
{
	return v < low ? low : v > high ? high : v;
}

/* Does this one need drawing again? */
static int moved(int which, int32_t to)
{
	if (shown[which] == to)
		return 0;
	shown[which] = to;
	return 1;
}

/* The same for a dial, and if so it is wiped clean. Hands go by 1/256 turns. */
static uint8_t *turned(uint8_t *frame, int dial, int32_t to)
{
	uint8_t *mid = centre(frame, dial);
	int y;

	if (!moved(dial, to))
		return NULL;
	for (y = -R; y <= R; y++)
		memcpy(mid + y * SCREEN_W - R, blank[dial][y + R], 2 * R + 1);
	return mid;
}

void panel_background(uint8_t *frame)
{
	int i, y;

	memset(frame + VIEW_H * SCREEN_W, PAPER, (SCREEN_H - VIEW_H) * SCREEN_W);
	memset(frame + VIEW_H * SCREEN_W, COLOR(RAMP_PANEL, 13), SCREEN_W);
	for (y = -21; y <= 21; y++)
		half[y + R] = (uint8_t)fx_isqrt((uint32_t)(21 * 21 + 21 - y * y));
	for (i = 0; i < DIALS; i++) {
		uint8_t *mid = centre(frame, i);

		face(mid, i);
		for (y = -R; y <= R; y++)
			memcpy(blank[i][y + R], mid + y * SCREEN_W - R, 2 * R + 1);
	}
	text(frame, 4, TEXT_Y, "PWR", 2, LABEL, PAPER);
	text(frame, 64, TEXT_Y, "FLAP", 2, LABEL, PAPER);
	text(frame, 124, TEXT_Y, "TRIM", 2, LABEL, PAPER);
	for (i = 0; i < READOUTS; i++)
		shown[i] = INT32_MIN;           /* nothing yet */
}

/* A line across the middle of a dial: turned to `along`, moved `aside` pixels to its right. */
static void bar(uint8_t *mid, angle_t along, int aside, int long_, uint8_t color)
{
	int32_t x = fx_cos(along) * aside, y = fx_sin(along) * aside;

	mid += ((y + 0x2000) >> 14) * SCREEN_W + ((x + 0x2000) >> 14);
	hand(mid, along, 0, long_, color, 1);
	hand(mid, (angle_t)(along + 0x8000), 0, long_, color, 1);
}

/* The compass card. With a course to follow it has needles too: the course with a bar that
 * shows which side of us it is, and one for the glide slope. */
static void heading(uint8_t *frame, const flight_t *f, const nav_reading *nav)
{
	static const char *const points[4] = { "N", "E", "S", "W" };
	const int kind = nav->received ? nav->kind : 0;
	const uint8_t color = kind == NAV_GPS ? COLOR(RAMP_MAGENTA, 15) : GREEN;
	const int aside = nav->needle * 9 / NAV_FULL, up = nav->has_glide ? nav->glide * 9 / NAV_FULL : 10;
	int32_t v = (uint8_t)((nav_true(f->cam.heading, &f->pos) + 128) >> 8), to;
	uint8_t *mid;
	int i;

	to = (nav_true(nav->course, &f->pos) + 128) >> 8 & 255;
	mid = turned(frame, HEADING, kind ? v | to << 8 | (aside + 16) << 16 | (up + 16) << 21 | kind << 26 : v);
	if (!mid)
		return;
	for (i = 0; i < 12; i++)
		hand(mid, (angle_t)(TURN(i * 30) - (v << 8)), 18, 20, INK, 0);
	for (i = 0; i < 4; i++)
		mark(mid, (angle_t)(TURN(i * 90) - (v << 8)), 13, points[i], i ? INK : YELLOW);
	to = (to - v) * 256;
	if (!kind) {
		hand(mid, 0, 0, 6, YELLOW, 0);          /* the aircraft from above */
		hand(mid, TURN(180), 0, 5, YELLOW, 0);
		memset(mid - 5, YELLOW, 11);
		memset(mid + 5 * SCREEN_W - 2, YELLOW, 5);
	} else {
		hand(mid, (angle_t)to, 14, 20, color, 1);
		hand(mid, (angle_t)(to + 0x8000), 17, 20, color, 0);
		if (nav->has_glide)
			bar(mid - up * SCREEN_W, TURN(90), 0, 9, YELLOW);
		bar(mid, (angle_t)to, aside, 9, color);
	}
}

static void dials(uint8_t *frame, const flight_t *f, const nav_reading *nav)
{
	int32_t feet = flight_feet(f), tilt, ball, v;
	uint8_t *mid;
	int i;

	v = clamp(flight_knots(f), 0, 175) * KNOT * 32 / 45;
	if ((mid = turned(frame, SPEED, v)))
		hand(mid, (angle_t)(v << 8), 0, 19, INK, 1);

	v = clamp((int16_t)f->cam.pitch * 216 / 65536, -17, 17);
	tilt = (uint8_t)((f->cam.roll + 128) >> 8);
	if (moved(ATTITUDE, tilt << 8 | (v + 32)))
		attitude(centre(frame, ATTITUDE), (angle_t)(tilt << 8), (int)v);

	v = feet * 32 / 125;
	if ((mid = turned(frame, ALTITUDE, v))) {
		hand(mid, (angle_t)(v / 10 * 256), 0, 10, YELLOW, 1);  /* thousands */
		hand(mid, (angle_t)(v * 256), 0, 19, INK, 1);           /* hundreds */
	}

	/* wings on the mark = 3 degrees a second, to the nearest step; the ball rolls away from the push */
	tilt = clamp((f->turning + (f->turning < 0 ? -120 : 120)) / 241, -28, 28);
	ball = clamp(-f->slip / 8192, -7, 7);
	if ((mid = turned(frame, SLIP, tilt * 256 + ball))) {
		wings(mid, (angle_t)(tilt * 256), INK);
		for (i = 12; i <= 14; i++)
			memset(mid + i * SCREEN_W + ball - 1, INK, 3);
	}

	heading(frame, f, nav);

	v = clamp(flight_climb(f), -2100, 2100) * 64 / 1125;    /* 80 degrees to 1000 */
	if ((mid = turned(frame, CLIMB, v)))
		hand(mid, (angle_t)(TURN(270) + v * 256), 0, 19, INK, 1);
}

void panel_update(uint8_t *frame, const flight_t *f, const nav_reading *nav, uint32_t fps10)
{
	int32_t v;

	dials(frame, f, nav);
	if (moved(POWER, v = f->throttle * 100 / 16384))
		number(frame, 30, v, 3, 0);
	if (moved(FLAPS, v = f->flap_lever * 10))
		number(frame, 98, v, 2, 0);
	if (moved(TRIM, v = clamp(f->trim * 1000 / 16384, -999, 1000)))         /* room for 5 */
		number(frame, 156, v, 5, 1);
	if (moved(NOTE, v = f->crashed ? 2 : f->stalled ? 1 : f->shear ? 3 : 0)) {
		/* letters leave gaps: what takes turns here must stay 8 pixels, or 16 and so on, apart */
		text(frame, 200, TEXT_Y, v == 2 ? "CRASHED  RETURN" : v == 1 ? "STALL " : v ? "SHEAR " : "      ", 2, RED, PAPER);
		if (v != 2)
			text(frame, 248, TEXT_Y, "FPS  ", 2, LABEL, PAPER);
		shown[FPS] = INT32_MIN;
	}
	if (!f->crashed && moved(FPS, (int32_t)fps10))
		number(frame, 280, clamp((int32_t)fps10, 0, 9999), 5, 1);
}

void panel_radio(uint8_t *frame, const nav_reading *nav)
{
	static const char *const kinds[] = { "", "", "VOR ", "ILS ", "GPS " };
	char line[80];
	int n;

	if (!nav->kind)
		return;
	n = snprintf(line, sizeof line, "%s%.7s", kinds[nav->kind], nav->name);
	if (nav->frequency)
		n += snprintf(line + n, sizeof line - (size_t)n, " %ld.%02ld", (long)nav->frequency / 100, (long)nav->frequency % 100);
	if (!nav->received)
		n += snprintf(line + n, sizeof line - (size_t)n, " NO SIGNAL");
	else if (nav->kind != NAV_ILS)
		n += snprintf(line + n, sizeof line - (size_t)n, " %s %03lu", nav->from ? "FROM" : "TO", (unsigned long)nav->shown * 360 >> 16);
	if (nav->miles10 >= 0)
		n += snprintf(line + n, sizeof line - (size_t)n, "  %ld.%ld NM", (long)nav->miles10 / 10, (long)nav->miles10 % 10);
	if (nav->missed)
		snprintf(line + n, sizeof line - (size_t)n, "  GO ROUND: O");
	else if (nav->feet && nav->kind == NAV_GPS)
		snprintf(line + n, sizeof line - (size_t)n, "  %ld FT", (long)nav->feet);
	lcd_text(frame, 5, 5, line, 1, COLOR(RAMP_GREY, 0));
	lcd_text(frame, 4, 4, line, 1, INK);
}
