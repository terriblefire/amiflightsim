/* The sound of the flight: a small task makes it, a piece ahead of what is heard, so that it goes on whatever the frame rate. It
 * takes one channel on each side and leaves the others to the radio's voice. Without free channels there is no sound. */
#include <clib/alib_protos.h>
#include <devices/audio.h>
#include <dos/dostags.h>
#include <exec/memory.h>
#include <graphics/gfxbase.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <string.h>

#include "amiga/amiga.h"
#include "core/engine.h"

#define PIECE  512                      /* samples: 46 ms */
#define PIECES 2
#define LOUD   40                       /* of 64 */
#define SOFT   16                       /* while somebody speaks on the radio */

static engine_t engine;
static volatile int volume;             /* 0 = silent */
static volatile int quit, running;
static struct Process *player;
static struct Task *boss;
static BYTE done = -1;
static int off;                         /* by the key */
static ULONG ticks, made, late;        /* E-clock spent, samples, and how often there was nothing left to hear */

static void send(struct IOAudio *io, int command)
{
	io->ioa_Request.io_Command = (UWORD)command;
	io->ioa_Request.io_Flags = IOF_QUICK;
	BeginIO((struct IORequest *)io);
	WaitIO((struct IORequest *)io);
}

static void play(struct IOAudio *control, struct IOAudio part[PIECES][2], UBYTE *chip, struct MsgPort *port)
{
	static engine_sound_t sound;
	const ULONG clock = GfxBase->DisplayFlags & PAL ? 3546895 : 3579545;
	const ULONG both = (ULONG)control->ioa_Request.io_Unit;
	int piece, side, loud = 0;

	memset(&sound, 0, sizeof sound);
	send(control, CMD_STOP);        /* so that both sides start together */
	for (piece = 0; !quit; piece = (piece + 1) % PIECES) {
		UBYTE *at = chip + piece * PIECE;
		ULONG began;

		for (side = 0; side < 2; side++) {
			struct IOAudio *io = &part[piece][side];

			if (io->ioa_Length)             /* heard to its end? */
				WaitIO((struct IORequest *)io);
		}
		if (made >= 2 * PIECES * PIECE && CheckIO((struct IORequest *)&part[(piece + 1) % PIECES][1]))
			late++;
		began = timer_ticks();
		engine_make(&sound, &engine, (int8_t *)at, PIECE);
		ticks += timer_ticks() - began;
		made += PIECE;
		loud = (loud + volume + (volume > loud)) / 2;   /* not at once: that clicks */
		for (side = 0; side < 2; side++) {
			struct IOAudio *io = &part[piece][side];

			*io = *control;
			io->ioa_Request.io_Message.mn_ReplyPort = port;
			io->ioa_Request.io_Unit = (struct Unit *)(both & (side ? 6 : 9));       /* 0 and 3 are left, 1 and 2 right */
			io->ioa_Request.io_Command = CMD_WRITE;
			io->ioa_Request.io_Flags = ADIOF_PERVOL;
			io->ioa_Data = at;
			io->ioa_Length = PIECE;
			io->ioa_Period = (UWORD)(clock / ENGINE_RATE);
			io->ioa_Volume = (UWORD)loud;
			io->ioa_Cycles = 1;
			BeginIO((struct IORequest *)io);
		}
		if (piece == PIECES - 1)
			send(control, CMD_START);
	}
	send(control, CMD_START);
	send(control, CMD_FLUSH);
	for (piece = 0; piece < PIECES; piece++)
		for (side = 0; side < 2; side++)
			if (part[piece][side].ioa_Length)
				WaitIO((struct IORequest *)&part[piece][side]);
}

static void work(void)
{
	static UBYTE pairs[] = { 3, 5, 10, 12 };
	static struct IOAudio part[PIECES][2];
	struct MsgPort *own = CreateMsgPort(), *port = CreateMsgPort();
	struct IOAudio *control = (struct IOAudio *)CreateIORequest(own, sizeof *control);
	UBYTE *chip = AllocVec(PIECES * PIECE, MEMF_CHIP | MEMF_CLEAR);

	memset(part, 0, sizeof part);
	if (own && port && control && chip) {
		control->ioa_Request.io_Message.mn_Node.ln_Pri = 30;    /* the voice's are worth more */
		control->ioa_Data = pairs;
		control->ioa_Length = sizeof pairs;
		if (!OpenDevice((STRPTR)AUDIONAME, 0, (struct IORequest *)control, 0)) {
			play(control, part, chip, port);
			CloseDevice((struct IORequest *)control);
		}
	}
	FreeVec(chip);
	DeleteIORequest((struct IORequest *)control);
	DeleteMsgPort(port);
	DeleteMsgPort(own);
	Forbid();                       /* until we are gone */
	running = 0;
	Signal(boss, 1UL << done);
}

void sound_open(void)
{
	boss = FindTask(NULL);
	if ((done = AllocSignal(-1)) < 0)
		return;
	quit = volume = 0;
	running = 1;
	/* it does little, but in time */
	player = CreateNewProcTags(NP_Entry, (ULONG)work, NP_StackSize, 8192, NP_Priority, 10, NP_Name, (ULONG)"AmiFS sound",
	                           NP_Input, 0, NP_Output, 0, TAG_DONE);
	if (!player)
		running = 0;
}

void sound_close(void)
{
	if (done < 0)
		return;
	quit = 1;
	while (running)
		Wait(1UL << done);
	FreeSignal(done);
	done = -1;
}

/* How much of the processor it took, in tenths of a percent, and how many gaps there were. */
int sound_share(unsigned long *gaps)
{
	const ULONG pieces = made / PIECE;

	*gaps = late;
	return pieces ? (int)(timer_ticks_to_us(ticks / pieces) * (ENGINE_RATE / 100) / PIECE / 10) : 0;
}

void sound_toggle(void) { off = !off; }

void sound_update(const flight_t *f, int speaking)
{
	engine_hear(&engine, f);
	volume = off ? 0 : speaking ? SOFT : LOUD;
}

void sound_quiet(void) { volume = 0; }
