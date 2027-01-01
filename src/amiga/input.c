/* Keyboard from the window's messages, digital joystick from the hardware. */
#include <stddef.h>
#include <string.h>

#include <devices/inputevent.h>
#include <hardware/cia.h>
#include <hardware/custom.h>
#include <proto/exec.h>
#include <proto/intuition.h>

#include "amiga/amiga.h"

extern volatile struct Custom custom;

#define KEY_UP    0x4c
#define KEY_DOWN  0x4d
#define KEY_RIGHT 0x4e
#define KEY_LEFT  0x4f
#define KEY_LSHIFT 0x60
#define KEY_RSHIFT 0x61
#define KEY_A     0x20                  /* more power */
#define KEY_Z     0x31                  /* less */
#define KEY_COMMA 0x38                  /* left pedal */
#define KEY_POINT 0x39                  /* right pedal */
#define KEY_T     0x14                  /* trim nose down: the upper key, as with the stick */
#define KEY_G     0x24                  /* and up */
#define KEY_B     0x35                  /* brakes */

#define KEY_OPEN  0x1a                  /* [ and ]: the course knob */
#define KEY_CLOSE 0x1b

static UBYTE held[128], pressed[128];
static UBYTE looking[128];              /* arrows pressed with Shift: they are not the stick until let go, whichever comes up first */
static UBYTE typed[32];                 /* the last keys, repeats too, in order */
static unsigned typed_in, typed_out;

void input_poll(void)
{
	struct IntuiMessage *msg;

	while ((msg = (struct IntuiMessage *)GetMsg(video_window->UserPort))) {
		if (msg->Class == IDCMP_RAWKEY) {
			int key = msg->Code & 127, down = !(msg->Code & IECODE_UP_PREFIX);
			const int once = held[key] && (key == KEY_RETURN || key == KEY_ESC);

			if (down && !held[key]) {       /* not a repeat */
				pressed[key] = 1;
				looking[key] = key >= KEY_UP && key <= KEY_LEFT && (msg->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT));
			}
			held[key] = (UBYTE)down;
			if (down && !once) {    /* what Return and Esc do in the menu must not go on after it */
				typed[typed_in++ % sizeof typed] = (UBYTE)key;
				if (typed_in - typed_out > sizeof typed)
					typed_out++;    /* full: forget the oldest */
			}
		}
		ReplyMsg((struct Message *)msg);
	}
}

int input_pressed(int rawkey)
{
	int was = pressed[rawkey];

	pressed[rawkey] = 0;
	return was;
}

int input_knob(knob *k)
{
	static const struct { UBYTE key, knob; } keys[] = {
		{ 0x50, KNOB_MHZ_DOWN }, { 0x51, KNOB_MHZ_UP }, { 0x52, KNOB_KHZ_DOWN }, { 0x53, KNOB_KHZ_UP },
		{ 0x54, KNOB_RADIO }, { 0x55, KNOB_SWAP }, { 0x56, KNOB_PAGE_DOWN }, { 0x57, KNOB_PAGE_UP },
		{ 0x0b, KNOB_LESS }, { 0x0c, KNOB_MORE }, { KEY_RETURN, KNOB_ENTER }, { 0x22, KNOB_DIRECT },
		{ 0x17, KNOB_SOURCE }, { 0x33, KNOB_COURSE }, { 0x19, KNOB_PROC }, { 0x18, KNOB_OBS },
		{ 0x11, KNOB_WIND }, { 0x41, KNOB_CLEAR }, { 0x46, KNOB_CLEAR }, { 0x36, KNOB_MESSAGE },
		{ 0x28, KNOB_PLAN },
	};
	size_t i;

	while (typed_out != typed_in) {
		const UBYTE key = typed[typed_out++ % sizeof typed];

		for (i = 0; i < sizeof keys / sizeof keys[0]; i++)
			if (key == keys[i].key) {
				*k = (knob)keys[i].knob;
				return 1;
			}
	}
	return 0;
}

int input_key(void)
{
	/* from raw key 0, by the letters on British and American ones */
	static const char keys[] = " 1234567890-=   QWERTYUIOP[]    ASDFGHJKL        ZXCVBNM,./     ";
	int key;

	while (typed_out != typed_in) {
		key = typed[typed_out++ % sizeof typed];
		if (key > 0 && key < 0x40 && keys[key] != ' ')
			return keys[key];
		switch (key) {
		case KEY_SPACE:
			return ' ';
		case 0x41:
		case 0x46:
			return MENU_RUBOUT;
		case 0x43:
		case KEY_RETURN:
			return MENU_RETURN;
		case KEY_ESC:
			return MENU_ESC;
		case KEY_UP:
			return MENU_UP;
		case KEY_DOWN:
			return MENU_DOWN;
		case KEY_RIGHT:
			return MENU_RIGHT;
		case KEY_LEFT:
			return MENU_LEFT;
		}
	}
	return 0;
}

void input_forget(void)
{
	memset(pressed, 0, sizeof pressed);
	typed_out = typed_in;
}

int input_course(void)
{
	return held[KEY_CLOSE] - held[KEY_OPEN];
}

static int stick(int key) { return held[key] && !looking[key]; }

static int look(int key) { return held[key] && looking[key]; }

int input_glance(void)
{
	static const UBYTE way[3][3] = {
		{ GLANCE_AHEAD_LEFT, GLANCE_AHEAD, GLANCE_AHEAD_RIGHT },
		{ GLANCE_LEFT, GLANCE_AHEAD, GLANCE_RIGHT },
		{ GLANCE_BACK_LEFT, GLANCE_BACK, GLANCE_BACK_RIGHT },
	};

	if (!held[KEY_LSHIFT] && !held[KEY_RSHIFT])
		return GLANCE_AHEAD;
	return way[1 + look(KEY_DOWN) - look(KEY_UP)][1 + look(KEY_RIGHT) - look(KEY_LEFT)];
}

void input_controls(controls_t *c)
{
	UWORD joy = custom.joy1dat;
	int right = joy >> 1 & 1, left = joy >> 9 & 1;
	int back = (joy ^ joy >> 1) & 1, forward = (joy >> 8 ^ joy >> 9) & 1;

	right |= stick(KEY_RIGHT);
	left |= stick(KEY_LEFT);
	back |= stick(KEY_DOWN);                /* stick back = nose up */
	forward |= stick(KEY_UP);
	c->pull = back - forward;
	c->right = right - left;
	c->rudder = held[KEY_POINT] - held[KEY_COMMA];
	c->throttle = held[KEY_A] - held[KEY_Z];
	c->trim = held[KEY_G] - held[KEY_T];
	c->brake = held[KEY_B];
}
