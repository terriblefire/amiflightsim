#include <stdio.h>
#include <string.h>

#include "core/palette.h"
#include "render/atcview.h"
#include "render/lcd.h"

#define ACROSS 52                       /* letters */
#define PAPER  COLOR(RAMP_PANEL, 1)
#define OURS   COLOR(RAMP_SKY, 12)
#define THEIRS COLOR(RAMP_SIGNAL, 14)
#define INK    COLOR(RAMP_GREY, 15)
#define DIM    COLOR(RAMP_GREY, 10)

/* The next line of a text, broken at a space; returns where the one after it begins. */
static const char *line_of(const char *s, char line[ACROSS + 1])
{
	size_t n = strlen(s);

	if (n > ACROSS) {
		n = ACROSS;
		while (n > 0 && s[n] != ' ')
			n--;
		if (!n)
			n = ACROSS;
	}
	memcpy(line, s, n);
	line[n] = 0;
	s += n;
	return *s == ' ' ? s + 1 : s;
}

static void draw_text(uint8_t *frame, const char *text, uint8_t ink)
{
	char line[ACROSS + 1];
	const char *s;
	rect_t box = { 0, 0, SCREEN_W, VIEW_H };
	int lines = 0, y;

	for (s = text; *s; lines++)
		s = line_of(s, line);
	y = VIEW_H - lines * 10 - 3;
	box.y0 = y;
	lcd_fill(frame, &box, PAPER);
	for (s = text; *s; y += 10) {
		s = line_of(s, line);
		lcd_text(frame, 4, y + 3, line, 1, ink);
	}
}

static void draw_menu(uint8_t *frame, const atc_t *a, const gps_t *g, const flight_t *f)
{
	static const char *const kinds[] = { "NOBODY HEARS YOU", "INFORMATION", "TOWER", "APPROACH", "GROUND", "RADIO", "" };
	const char *item[ATC_ITEMS];
	const int n = atc_menu(a, g, f, item);
	const rect_t box = { 30, 14, 290, 14 + 18 + (n ? n : 1) * 11 };
	char text[64];
	int i;

	lcd_fill(frame, &box, PAPER);
	snprintf(text, sizeof text, "%ld.%03ld %.23s%s%s", (long)g->com / 1000, (long)g->com % 1000,
	         a->airport ? a->airport->name : a->area ? a->area->area.control : "", a->airport ? " " : "", kinds[a->kind]);
	lcd_text(frame, 36, 18, text, 1, OURS);
	if (!n)
		lcd_text(frame, 36, 31, a->kind == ATC_ATIS ? "A RECORDING: JUST LISTEN" : "TUNE THE COM RADIO: M", 1, DIM);
	for (i = 0; i < n; i++) {
		snprintf(text, sizeof text, "%d  %s", i + 1, item[i]);
		lcd_text(frame, 36, 31 + i * 11, text, 1, INK);
	}
}

void atc_draw(uint8_t *frame, const atc_t *a, const gps_t *g, const flight_t *f, int menu)
{
	char hint[ATC_TEXT];

	if (a->text[0])
		draw_text(frame, a->text, a->who == ATC_WE ? OURS : a->who == ATC_THEY ? THEIRS : DIM);
	else if (!menu && atc_hint(a, g, hint))
		draw_text(frame, hint, INK);
	if (menu)
		draw_menu(frame, a, g, f);
}
