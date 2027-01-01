/* AmiFS-voice: speaks what is said on the radio. AmiFS starts it when it is there, and tells it what to say (voice.h).
 * Two tasks: the worker makes the sound, and this one keeps it to its share of the processor, plays the sound and listens
 * to AmiFS. A sound is made whole before it is played, so it cannot break up.
 *   AmiFS-voice "some words"     says them
 *   AmiFS-voice TEST LINES FILE  writes the sound of the lines of a text to a file */
#include <clib/alib_protos.h>
#include <devices/audio.h>
#include <devices/timer.h>
#include <dos/dostags.h>
#include <exec/memory.h>
#include <graphics/gfxbase.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "voice/say.h"
#include "voice/voice.h"

/* The worker comes before AmiFS for ON of each ON + OFF microseconds, and otherwise only gets what nobody else wants. */
#define ON     4000
#define OFF    14000
#define STACK  (128 * 1024)
#define LONGEST 131070                  /* samples in one go of the audio.device */
#define PARTS  4                        /* of a sound: a minute */

unsigned long __stack = STACK;

typedef struct { signed char *at; long samples; int rate; } sound_t;

/* the worker: one job at a time */
static struct {
	struct Process *task;
	struct Task *boss;
	ULONG done;                     /* the signal for it */
	volatile int busy, quit, works;
	const char *text;
	const speech_t *how;
	sound_t sound;
} worker;

static struct MsgPort *port, *timer_port, *audio_port;
static struct timerequest *timer;
static struct IOAudio *audio;
static struct IOAudio *part[PARTS * 2];
static int timing, on, playing;         /* playing: how many parts are out */
static sound_t made, heard;

static signed char *get_chip(long samples) { return AllocVec((ULONG)samples, MEMF_CHIP); }

static void work(void)
{
	worker.works = say_open();
	for (;;) {
		worker.busy = 0;
		Signal(worker.boss, worker.done);
		Wait(SIGBREAKF_CTRL_E);
		if (worker.quit)
			break;
		worker.sound.rate = worker.how->rate;
		worker.sound.samples = worker.works ? say_make(worker.text, worker.how, get_chip, &worker.sound.at) : 0;
	}
	Forbid();                       /* until we are gone */
	worker.busy = 0;
	Signal(worker.boss, worker.done);
}

static void pulse(ULONG us)
{
	timer->tr_node.io_Command = TR_ADDREQUEST;
	timer->tr_time.tv_secs = 0;
	timer->tr_time.tv_micro = us;
	SendIO((struct IORequest *)timer);
	timing = 1;
}

static void drop(sound_t *s)
{
	FreeVec(s->at);
	s->at = NULL;
	s->samples = 0;
}

static void collect(void)
{
	while (GetMsg(audio_port))
		playing--;
	if (!playing && heard.at)
		drop(&heard);
}

static void stop(void)
{
	if (!playing)
		return;
	audio->ioa_Request.io_Command = CMD_FLUSH;
	audio->ioa_Request.io_Flags = IOF_QUICK;
	BeginIO((struct IORequest *)audio);
	WaitIO((struct IORequest *)audio);
	while (playing) {
		WaitPort(audio_port);
		collect();
	}
}

/* On both sides alike. */
static void play(void)
{
	const ULONG clock = GfxBase->DisplayFlags & PAL ? 3546895 : 3579545;
	const ULONG both = (ULONG)audio->ioa_Request.io_Unit;
	long at, n;
	int side;

	stop();
	heard = made;
	made.at = NULL;
	made.samples = 0;
	audio->ioa_Request.io_Command = CMD_STOP;       /* so that both sides start together */
	audio->ioa_Request.io_Flags = IOF_QUICK;
	BeginIO((struct IORequest *)audio);
	WaitIO((struct IORequest *)audio);
	for (at = 0; at < heard.samples && playing < PARTS * 2; at += n) {
		n = heard.samples - at > LONGEST ? LONGEST : (heard.samples - at) & ~1L;
		if (n < 2)
			break;
		for (side = 0; side < 2; side++) {
			struct IOAudio *io = part[playing++];

			*io = *audio;
			io->ioa_Request.io_Message.mn_ReplyPort = audio_port;
			io->ioa_Request.io_Unit = (struct Unit *)(both & (side ? 6 : 9));       /* 0 and 3 are left, 1 and 2 right */
			io->ioa_Request.io_Command = CMD_WRITE;
			io->ioa_Request.io_Flags = ADIOF_PERVOL;
			io->ioa_Data = (UBYTE *)heard.at + at;
			io->ioa_Length = (ULONG)n;
			io->ioa_Period = (UWORD)(clock / (ULONG)heard.rate);
			io->ioa_Volume = 64;
			io->ioa_Cycles = 1;
			BeginIO((struct IORequest *)io);
		}
	}
	audio->ioa_Request.io_Command = CMD_START;
	audio->ioa_Request.io_Flags = IOF_QUICK;
	BeginIO((struct IORequest *)audio);
	WaitIO((struct IORequest *)audio);
}

static int audio_open(void)
{
	static UBYTE pairs[] = { 3, 5, 10, 12 };
	int i;

	audio_port = CreateMsgPort();
	audio = (struct IOAudio *)CreateIORequest(CreateMsgPort(), sizeof *audio);
	if (!audio_port || !audio)
		return 0;
	for (i = 0; i < PARTS * 2; i++)
		if (!(part[i] = AllocVec(sizeof *part[i], MEMF_PUBLIC | MEMF_CLEAR)))
			return 0;
	audio->ioa_Request.io_Message.mn_Node.ln_Pri = 60;
	audio->ioa_Data = pairs;
	audio->ioa_Length = sizeof pairs;
	if (OpenDevice((STRPTR)AUDIONAME, 0, (struct IORequest *)audio, 0)) {
		audio->ioa_Request.io_Device = NULL;
		return 0;
	}
	return 1;
}

static int start(void)
{
	const BYTE bit = AllocSignal(-1);

	if (!(port = CreateMsgPort()) || !(timer_port = CreateMsgPort())
	    || !(timer = (struct timerequest *)CreateIORequest(timer_port, sizeof *timer)))
		return 0;
	if (OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)timer, 0)) {
		timer->tr_node.io_Device = NULL;
		return 0;
	}
	if (bit < 0 || !audio_open())
		return 0;
	SetTaskPri(FindTask(NULL), 5);  /* we hardly do anything, but at once */
	worker.boss = FindTask(NULL);
	worker.done = 1UL << bit;
	worker.busy = 1;
	worker.task = CreateNewProcTags(NP_Entry, (ULONG)work, NP_StackSize, STACK, NP_Priority, -1, NP_Name, (ULONG)"AmiFS-voice worker",
	                                NP_Input, 0, NP_Output, 0, TAG_DONE);
	if (!worker.task)
		return 0;
	pulse(OFF);
	return 1;
}

static void finish(void)
{
	int i;

	if (audio && audio->ioa_Request.io_Device)
		stop();
	if (worker.task) {
		worker.quit = 1;
		SetTaskPri((struct Task *)worker.task, 0);
		while (worker.busy)
			Wait(worker.done);
		worker.busy = 1;
		Signal((struct Task *)worker.task, SIGBREAKF_CTRL_E);
		while (worker.busy)
			Wait(worker.done);
	}
	drop(&made);
	if (worker.sound.at)
		drop(&worker.sound);
	if (timer && timer->tr_node.io_Device) {
		if (timing) {
			AbortIO((struct IORequest *)timer);
			WaitIO((struct IORequest *)timer);
		}
		CloseDevice((struct IORequest *)timer);
	}
	if (audio) {
		struct MsgPort *own = audio->ioa_Request.io_Message.mn_ReplyPort;

		if (audio->ioa_Request.io_Device)
			CloseDevice((struct IORequest *)audio);
		DeleteIORequest((struct IORequest *)audio);
		DeleteMsgPort(own);
	}
	for (i = 0; i < PARTS * 2; i++)
		FreeVec(part[i]);
	DeleteMsgPort(audio_port);
	DeleteIORequest((struct IORequest *)timer);
	DeleteMsgPort(timer_port);
	DeleteMsgPort(port);
}

static void begin(const char *text, const speech_t *how)
{
	worker.text = text;
	worker.how = how;
	worker.busy = 1;
	Signal((struct Task *)worker.task, SIGBREAKF_CTRL_E);
	if (!timing) {
		on = 0;
		pulse(1000);
	}
}

/* The worker has finished, or the time of its share is over. */
static void share(void)
{
	if (timing && CheckIO((struct IORequest *)timer)) {
		WaitIO((struct IORequest *)timer);
		timing = 0;
		if (worker.busy) {
			on = !on;
			SetTaskPri((struct Task *)worker.task, on ? 1 : -1);
			pulse(on ? ON : OFF);
		}
	}
}

static int32_t take(void)
{
	drop(&made);
	made = worker.sound;
	worker.sound.at = NULL;
	return made.samples * 1000 / made.rate;
}

/* To AmiFS: where we listen, or that we cannot. */
static int greet(struct MsgPort *to, struct MsgPort *from)
{
	voice_msg *hello = AllocVec(sizeof *hello, MEMF_PUBLIC | MEMF_CLEAR);

	if (!hello)
		return 0;
	hello->m.mn_ReplyPort = from;
	hello->m.mn_Length = sizeof *hello;
	hello->what = VOICE_HELLO;
	PutMsg(to, &hello->m);
	return 1;
}

/* AmiFS tells us what to do, until it has finished. */
static void serve(struct MsgPort *to)
{
	voice_msg *job = NULL, *next = NULL, *m, *last = NULL;

	if (!greet(to, port))
		return;
	while (!last) {
		Wait(1UL << port->mp_SigBit | 1UL << timer_port->mp_SigBit | 1UL << audio_port->mp_SigBit | worker.done);
		share();
		collect();
		if (job && !worker.busy) {
			job->ms = worker.sound.samples ? take() : 0;
			ReplyMsg(&job->m);
			job = NULL;
		}
		while ((m = (voice_msg *)GetMsg(port))) {
			if (m->what == VOICE_MAKE) {
				if (next) {     /* they have changed their mind */
					next->ms = 0;
					ReplyMsg(&next->m);
				}
				next = m;
				continue;
			}
			if (m->what == VOICE_PLAY && made.at)
				play();
			else if (m->what == VOICE_STOP)
				stop();
			else if (m->what == VOICE_QUIT) {
				last = m;
				continue;
			}
			ReplyMsg(&m->m);
		}
		if (next && !job && !worker.busy) {
			job = next;
			next = NULL;
			begin(job->text, &job->how);
		}
	}
	if (next)
		ReplyMsg(&next->m);
	stop();
	SetTaskPri((struct Task *)worker.task, 0);
	while (worker.busy)
		Wait(worker.done);
	if (job)
		ReplyMsg(&job->m);
	Forbid();                       /* AmiFS may be gone once it has this */
	ReplyMsg(&last->m);
	Permit();
}

static void wait_worker(void)
{
	while (worker.busy) {
		Wait(1UL << timer_port->mp_SigBit | worker.done);
		share();
	}
}

/* For the tests: the same as build/voice-host writes. */
static int write_test(const char *lines, const char *to)
{
	FILE *in = fopen(lines, "r"), *out = fopen(to, "wb");
	char line[SPEECH_RADIO];
	int bad = !in || !out;

	while (!bad && fgets(line, sizeof line, in)) {
		static char words[SPEECH_TEXT];
		speech_t how;

		line[strcspn(line, "\n")] = 0;
		speech_words(line, words, sizeof words);
		speech_voice(line, 1, &how);
		wait_worker();
		begin(words, &how);
		wait_worker();
		bad = !worker.sound.samples || fwrite(worker.sound.at, 1, (size_t)worker.sound.samples, out) != (size_t)worker.sound.samples;
		drop(&worker.sound);
	}
	if (in)
		fclose(in);
	if (out)
		fclose(out);
	return bad;
}

int main(int argc, char **argv)
{
	struct MsgPort *const amifs = argc == 3 && !strcmp(argv[1], "PORT") ? (struct MsgPort *)strtoul(argv[2], NULL, 16) : NULL;
	int bad = 0;

	if (argc < 2) {
		printf("This speaks for AmiFS, which starts it by itself.\n");
		return 0;
	}
	if (!start()) {
		bad = 1;
		if (amifs)
			greet(amifs, NULL);
	}
	else if (argc == 4 && !strcmp(argv[1], "TEST"))
		bad = write_test(argv[2], argv[3]);
	else if (amifs)
		serve(amifs);
	else {
		static char words[SPEECH_TEXT];
		speech_t how;

		speech_words(argv[1], words, sizeof words);
		speech_voice(argv[1], timer->tr_time.tv_micro, &how);
		wait_worker();
		begin(words, &how);
		wait_worker();
		if (!worker.sound.samples)
			bad = 1;
		else {
			printf("%ld ms\n", (long)take());
			play();
			while (playing) {
				WaitPort(audio_port);
				collect();
			}
		}
	}
	finish();
	if (bad)
		printf("AmiFS-voice: it did not work\n");
	return bad ? 20 : 0;
}
