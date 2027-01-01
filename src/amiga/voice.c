/* The radio's voice: AmiFS-voice, a program of its own with its own tasks, so that we never wait for it. Without it, and
 * until it is there, the radio is text only. */
#include <dos/dostags.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>

#include "amiga/amiga.h"
#include "voice/voice.h"

#define PROGRAM  "AmiFS-voice"
#define TOO_LONG 30000                  /* ms: then we show the text without it */

static struct MsgPort *port;            /* ours: its hello and its answers */
static struct MsgPort *voice;           /* where it listens; NULL = it is not there yet */
static int started;
static ULONG session;

static voice_msg make, order;           /* a sound to be made; to play, to stop */
static int making, ordered;             /* they are out */
static ULONG since;                     /* when */
static char wanted[ATC_TEXT];           /* what make is or was for, "" = nothing */
static int32_t ready;                   /* its ms, 0 = not yet, -1 = without sound */
static char heard[ATC_TEXT];            /* what is played, or "" */

void voice_open(void)
{
	static char command[40];
	const BPTR lock = Lock((STRPTR)PROGRAM, ACCESS_READ);

	if (!lock)
		return;
	UnLock(lock);
	if (!(port = CreateMsgPort()))
		return;
	session = timer_ticks();
	snprintf(command, sizeof command, PROGRAM " PORT %lx", (unsigned long)port);
	started = SystemTags((STRPTR)command, SYS_Asynch, TRUE, SYS_Input, Open((STRPTR)"NIL:", MODE_OLDFILE),
	                     SYS_Output, Open((STRPTR)"NIL:", MODE_NEWFILE), NP_Priority, 0, TAG_DONE) == 0;
}

static void listen(void)
{
	voice_msg *m;

	while (port && (m = (voice_msg *)GetMsg(port))) {
		if (m->what == VOICE_HELLO) {
			if (!(voice = m->m.mn_ReplyPort))
				started = 0;    /* it has given up */
			FreeVec(m);
		}
		else if (m == &make) {
			making = 0;
			if (!ready)
				ready = make.ms > 0 ? make.ms : -1;
		} else
			ordered = 0;
	}
}

static void send(voice_msg *m, int what)
{
	m->m.mn_ReplyPort = port;
	m->m.mn_Length = sizeof *m;
	m->what = what;
	PutMsg(voice, &m->m);
}

static int tell(int what)
{
	if (ordered)
		return 0;
	ordered = 1;
	send(&order, what);
	return 1;
}

void voice_before(atc_t *a)
{
	listen();
	a->voiced = voice != NULL;
	if (!voice)
		return;
	a->made = 0;
	if (!a->queued)
		return;
	if (strcmp(wanted, a->queue[0].text)) {
		char key[48];

		if (making)             /* the one before, which nobody wants now */
			return;
		strcpy(wanted, a->queue[0].text);
		speech_words(wanted, make.text, sizeof make.text);
		speech_voice(atc_voice(a, a->queue[0].who, wanted, key), session, &make.how);
		ready = 0;
		making = 1;
		since = timer_ms();
		send(&make, VOICE_MAKE);
	} else if (!ready && timer_ms() - since > TOO_LONG)
		ready = -1;
	/* what is playing must have been told to, or the new sound would not be */
	if (!ordered)
		a->made = ready;
}

void voice_after(const atc_t *a)
{
	if (!voice || !strcmp(a->text, heard))
		return;
	if (a->text[0] && !strcmp(a->text, wanted)) {
		if (ready > 0 && !tell(VOICE_PLAY))
			return;
		wanted[0] = 0;          /* it can only be played once */
	} else if (heard[0] && !tell(VOICE_STOP))
		return;
	strcpy(heard, a->text);
}

void voice_quiet(void)
{
	if (voice && heard[0] && tell(VOICE_STOP))
		heard[0] = 0;
}

void voice_close(void)
{
	static voice_msg quit;
	int i;

	if (!port)
		return;
	/* it may still be loading */
	for (i = 0; started && !voice && i < 250; i++) {
		listen();
		if (!voice)
			Delay(2);
	}
	if (started && !voice)
		return;                 /* it never came. The port stays, in case it still does */
	if (voice) {
		quit.what = VOICE_QUIT;
		send(&quit, VOICE_QUIT);
		for (;;) {
			struct Message *m;

			WaitPort(port);
			while ((m = GetMsg(port)))
				if (m == &quit.m)
					goto gone;
		}
	}
gone:
	while (GetMsg(port))
		;
	DeleteMsgPort(port);
	port = voice = NULL;
	started = 0;
}
