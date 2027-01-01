/* Shared by the Amiga platform files. */
#ifndef AMIGA_AMIGA_H
#define AMIGA_AMIGA_H

#include <exec/types.h>
#include <intuition/intuition.h>

#include "core/atc.h"
#include "core/flight.h"
#include "core/menu.h"
#include "render/render.h"

/* video_aga.c: shows chunky frames of SCREEN_W by SCREEN_H. The open returns NULL or what went wrong. */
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
#define KEY_SPACE  0x40                 /* what to say on the radio; then the digits */
#define KEY_1      0x01
#define KEY_S      0x21                 /* the sound off, and on; not the radio */
#define KEY_M      0x37                 /* the GPS on the screen, and off */
int input_knob(knob *k);                        /* the GPS's next one turned; 0 = no more */
int input_key(void);                            /* the next one typed, as the menu has it; 0 = no more */
void input_forget(void);                        /* what was pressed so far */
int input_course(void);                         /* turning the course knob: -1, 0, 1 */
int input_pressed(int rawkey);                  /* since last asked */
void input_controls(controls_t *c);
int input_glance(void);                         /* GLANCE_...: while Shift and one or two arrows are held */

/* files.c */
#define FILES_PATH 48
int files_list(char (**names)[MENU_NAME + 1]);  /* the saved flights, by name; how many. *names is its own, or NULL */
const char *files_path(const char *name, char path[FILES_PATH]);
void files_make_drawer(void);

/* voice.c: AmiFS-voice, which speaks, if it is there */
void voice_open(void);                          /* does not wait for it */
void voice_close(void);
void voice_before(atc_t *a);                    /* around each atc_update() */
void voice_after(const atc_t *a);
void voice_quiet(void);

/* sound.c: the engine, the air and the wheels, if there are channels free */
void sound_open(void);
void sound_close(void);
void sound_update(const flight_t *f, int speaking);     /* softer while somebody speaks */
void sound_quiet(void);
void sound_toggle(void);                        /* off, and on again */
int sound_share(unsigned long *gaps);

/* timer.c */
int timer_open(void);
void timer_close(void);
ULONG timer_ticks(void);                        /* E-clock, wraps */
ULONG timer_ms(void);                           /* since the first call */
ULONG timer_ticks_to_us(ULONG ticks);           /* for spans of up to a few seconds */

#endif
