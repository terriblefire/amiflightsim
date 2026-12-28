/* Keyboard from the window's messages, digital joystick from the hardware. */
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
#define KEY_A     0x20                  /* more power */
#define KEY_Z     0x31                  /* less */
#define KEY_COMMA 0x38                  /* left pedal */
#define KEY_POINT 0x39                  /* right pedal */
#define KEY_T     0x14                  /* trim nose down: the upper key, as with the stick */
#define KEY_G     0x24                  /* and up */
#define KEY_B     0x35                  /* brakes */

static UBYTE held[128], pressed[128];

void input_poll(void)
{
	struct IntuiMessage *msg;

	while ((msg = (struct IntuiMessage *)GetMsg(video_window->UserPort))) {
		if (msg->Class == IDCMP_RAWKEY) {
			int key = msg->Code & 127, down = !(msg->Code & IECODE_UP_PREFIX);

			if (down && !held[key])         /* not a repeat */
				pressed[key] = 1;
			held[key] = (UBYTE)down;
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

void input_controls(controls_t *c)
{
	UWORD joy = custom.joy1dat;
	int right = joy >> 1 & 1, left = joy >> 9 & 1;
	int back = (joy ^ joy >> 1) & 1, forward = (joy >> 8 ^ joy >> 9) & 1;

	right |= held[KEY_RIGHT];
	left |= held[KEY_LEFT];
	back |= held[KEY_DOWN];                 /* stick back = nose up */
	forward |= held[KEY_UP];
	c->pull = back - forward;
	c->right = right - left;
	c->rudder = held[KEY_POINT] - held[KEY_COMMA];
	c->throttle = held[KEY_A] - held[KEY_Z];
	c->trim = held[KEY_G] - held[KEY_T];
	c->brake = held[KEY_B];
}
