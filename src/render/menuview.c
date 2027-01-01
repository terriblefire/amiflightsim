#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "core/palette.h"
#include "render/lcd.h"
#include "render/menuview.h"

#define PAPER COLOR(RAMP_PANEL, 1)
#define BAR   COLOR(RAMP_PANEL, 6)
#define INK   COLOR(RAMP_GREY, 15)
#define DIM   COLOR(RAMP_GREY, 9)
#define HEAD  COLOR(RAMP_SKY, 12)
#define VALUE COLOR(RAMP_SIGNAL, 14)
#define WARN  COLOR(RAMP_YELLOW, 14)
#define LEFT  10
#define ACROSS ((SCREEN_W - 2 * LEFT) / LCD_W)          /* letters */

static uint8_t *paper;

static void put(int x, int y, uint8_t ink, const char *format, ...)
{
	char s[ACROSS + 1];
	va_list args;

	if (y > SCREEN_H - 8)
		return;
	va_start(args, format);
	vsnprintf(s, sizeof s - (size_t)((x - LEFT) / LCD_W), format, args);
	va_end(args);
	lcd_text(paper, x, y, s, 1, ink);
}

static void bar(int y, int here)
{
	const rect_t r = { LEFT - 4, y - 2, SCREEN_W - LEFT + 4, y + 9 };

	if (here)
		lcd_fill(paper, &r, BAR);
}

/* Which part of a list to show, so that the line is in it. */
static int first_row(int line, int rows)
{
	int first = line - MENU_ROWS / 2;

	if (first > rows - MENU_ROWS)
		first = rows - MENU_ROWS;
	return first < 0 ? 0 : first;
}

/* over the picture */
static void put_shadowed(int x, int y, uint8_t ink, const char *s)
{
	put(x + 1, y + 1, COLOR(RAMP_GREY, 0), "%s", s);
	put(x, y, ink, "%s", s);
}

static void draw_main(const menu_t *m)
{
	static const char *const lines[MAIN_LINES] = {
		"CONTINUE FLIGHT", "NEW FLIGHT", "SAVE FLIGHT", "LOAD FLIGHT", "CONTROLS (LATER)", "QUIT TO WORKBENCH"
	};
	int i;

	memcpy(paper, title_picture, SCREEN_W * SCREEN_H);
	for (i = 0; i < MAIN_LINES; i++) {
		const int y = 84 + i * 16;
		const rect_t r = { LEFT - 4, y - 3, LEFT + 18 * LCD_W, y + 10 };

		if (i == m->line)
			lcd_fill(paper, &r, PAPER);
		put_shadowed(LEFT, y, i == m->line ? WARN : INK, lines[i]);
	}
}

static void draw_field(const menu_t *m, int y, const char *label, const char *ident)
{
	const int n = m->plans ? plan_field(m->plans, ident) : -1;

	put(LEFT, y, DIM, "%s", label);
	if (n < 0)
		put(LEFT + 60, y, WARN, "RETURN TO CHOOSE, OR TYPE");
	else
		put(LEFT + 60, y, VALUE, "%s  %s", ident, m->plans->field[n].name);
}

/* A word of the way, on the next line if there is no room. */
static void add_word(int *x, int *y, const char *word, uint8_t ink)
{
	const int wide = (int)strlen(word) * LCD_W;

	if (*x + wide > SCREEN_W - LEFT) {
		*x = LEFT;
		*y += 10;
	}
	put(*x, *y, ink, "%s", word);
	*x += wide + LCD_W;
}

/* Name after name, with the airways or lanes they are on. Returns where the next line goes. */
static int draw_way(const plan_t *p, int y)
{
	int i, x = LEFT;

	for (i = 0; i < p->points; i++) {
		if (i && p->point[i].way[0] && strcmp(p->point[i].way, p->point[i - 1].way))
			add_word(&x, &y, p->point[i].way, DIM);
		if (p->point[i].name[0])
			add_word(&x, &y, p->point[i].name, INK);
	}
	return y + 10;
}

static void draw_plan(const menu_t *m)
{
	const plan_t *p = &m->plan;
	char s[PLAN_HEIGHT];
	int y, i;

	for (i = 0; i < PLAN_LINES; i++)
		bar(34 + i * 13, i == m->line);
	draw_field(m, 34, "FROM", p->from);
	draw_field(m, 47, "TO", p->to);
	put(LEFT, 60, DIM, "RULES");
	put(LEFT + 60, 60, VALUE, "%s", p->ifr ? "IFR" : "VFR");
	put(LEFT, 73, DIM, "%s", p->feet > PLAN_LEVELS ? "LEVEL" : "ALTITUDE");
	put(LEFT, 86, DIM, "ROUTE");
	put(LEFT, 99, INK, "FILE AND FLY");
	if (!p->points)
		return;
	put(LEFT + 60, 73, VALUE, "%s", plan_height(p->feet, s));
	if (!p->ifr && p->routes) {
		put(LEFT + 60, 86, VALUE, "< %d OF %d >  %s", p->route + 1, p->routes, p->points == 2 ? "STRAIGHT THERE" : "BY THE LANES OR POINTS");
		if (p->high && p->feet > p->high)
			put(LEFT + 126, 73, WARN, "IN THE ZONE: UP TO %s", plan_height(p->high, s));
	} else if (p->route >= 0) {
		put(LEFT + 60, 86, VALUE, "< %d OF %d >  NATS STANDARD ROUTE", p->route + 1, p->routes);
		if (p->feet > p->high)
			put(LEFT + 126, 73, WARN, "THIS ROUTE: UP TO %s", plan_height(p->high, s));
		else if (p->feet < p->low)
			put(LEFT + 126, 73, WARN, "THIS ROUTE: FROM %s", plan_height(p->low, s));
	} else
		put(LEFT + 60, 86, p->ifr ? WARN : VALUE, "%s", p->ifr ? "NONE PUBLISHED: STRAIGHT THERE" : "STRAIGHT THERE");
	y = draw_way(p, 120) + 2;
	if (p->departure[0]) {
		put(LEFT, y, DIM, "DEPARTURE TO %s", p->departure);
		y += 10;
	}
	if (p->arrival[0]) {
		put(LEFT, y, DIM, "ARRIVAL %s", p->arrival);
		y += 10;
	}
	if (p->rnav1 > 0) {
		put(LEFT, y, WARN, "NEEDS RNAV1, WHICH THIS AIRCRAFT DOES NOT HAVE");
		y += 10;
	}
	for (i = 0; i < m->spaces && i < (int)(sizeof m->space / sizeof *m->space); i++, y += 10) {
		const airspace_t *z = &m->scene->airspace[m->space[i]];

		put(LEFT, y, WARN, "CLEARANCE: %.27s", z->name);
		if (z->khz)
			put(LEFT + 41 * LCD_W, y, WARN, "%ld.%03ld", (long)z->khz / 1000, (long)z->khz % 1000);
	}
	if (m->spaces > i) {
		put(LEFT, y, WARN, "AND %d MORE", m->spaces - i);
		y += 10;
	}
	put(LEFT, y + 3, INK, "%ld NM   %ld:%02ld   FUEL %ld L", (long)(m->total.metres + 926) / 1852,
	    (long)m->total.seconds / 3600, (long)m->total.seconds / 60 % 60, (long)plan_litres(m->total.seconds));
}

static void draw_airports(const menu_t *m)
{
	const int first = first_row(m->line, m->rows);
	int i;

	put(LEFT, 34, DIM, "NAME OR CODE");
	put(LEFT + 84, 34, VALUE, "%s_", m->text);
	for (i = 0; i < MENU_ROWS && first + i < m->rows; i++) {
		const field_t *f = &m->plans->field[m->found[first + i]];

		bar(52 + i * 11, first + i == m->line);
		put(LEFT, 52 + i * 11, INK, "%-5s %s", f->ident, f->name);
		if (flying_can_begin(m->scene, f->ident))
			put(LEFT + 37 * LCD_W, 52 + i * 11, VALUE, "SCENERY");
	}
	if (!m->rows)
		put(LEFT, 52, WARN, "NONE");
}

static void draw_files(const menu_t *m)
{
	const int load = m->screen == SCREEN_LOAD, first = first_row(m->line, m->saves);
	int i;

	if (!load) {
		put(LEFT, 34, DIM, "NAME");
		put(LEFT + 36, 34, VALUE, "%s_", m->text);
	} else if (!m->saves)
		put(LEFT, 52, WARN, "NONE SAVED");
	for (i = 0; i < MENU_ROWS && first + i < m->saves; i++) {
		bar(52 + i * 11, load && first + i == m->line);
		put(LEFT, 52 + i * 11, load ? INK : DIM, "%s", m->saved[first + i]);
	}
}

void menu_draw(uint8_t *frame, const menu_t *m)
{
	static const char *const titles[] = { "", "NEW FLIGHT", "CHOOSE AN AIRPORT", "SAVE FLIGHT", "LOAD FLIGHT", "CONTROLS" };
	static const char *const helps[] = {
		"UP DOWN RETURN   ESC: BACK TO THE FLIGHT", "UP DOWN, LEFT RIGHT TO CHANGE   ESC: BACK", "TYPE, UP DOWN RETURN   ESC: BACK",
		"TYPE, THEN RETURN   ESC: BACK", "UP DOWN RETURN   ESC: BACK", "ESC: BACK"
	};

	paper = frame;
	memset(frame, PAPER, SCREEN_W * SCREEN_H);
	lcd_text(frame, LEFT, 10, titles[m->screen], 2, HEAD);
	if (m->screen == SCREEN_PLAN)
		draw_plan(m);
	else if (m->screen == SCREEN_AIRPORT)
		draw_airports(m);
	else if (m->screen == SCREEN_SAVE || m->screen == SCREEN_LOAD)
		draw_files(m);
	else if (m->screen == SCREEN_CONTROLS)
		put(LEFT, 52, INK, "TO COME: CHOOSING YOUR OWN KEYS");
	else
		draw_main(m);
	put_shadowed(LEFT, SCREEN_H - 12, m->message ? WARN : m->screen == SCREEN_MAIN ? INK : DIM,
	             m->message ? m->message : helps[m->screen]);
}
