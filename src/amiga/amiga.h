/* Shared by the Amiga platform files. */
#ifndef AMIGA_AMIGA_H
#define AMIGA_AMIGA_H

#include <exec/types.h>
#include <intuition/intuition.h>

#include "core/flight.h"

/* video_aga.c: shows 320x200 chunky frames. The open returns NULL or what went wrong. */
const char *video_open(void);
void video_close(void);
void video_show(const UBYTE *frame);
extern struct Window *video_window;

/* input.c */
#define KEY_ESC    0x45
#define KEY_RETURN 0x44
#define KEY_F      0x23                 /* flaps down a notch */
#define KEY_R      0x13                 /* and up */
void input_poll(void);                          /* read the window's messages */
int input_pressed(int rawkey);                  /* since last asked */
void input_controls(controls_t *c);

/* timer.c */
int timer_open(void);
void timer_close(void);
ULONG timer_ticks(void);                        /* E-clock, wraps */
ULONG timer_ms(void);                           /* since the first call */
ULONG timer_ticks_to_us(ULONG ticks);           /* for spans of up to a few seconds */

#endif
