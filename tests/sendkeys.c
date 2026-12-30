/* Plays key presses and mouse movement into the Amiga's input.device, as if from the
 * hardware, so that they reach AmiFS by way of Intuition like anyone else's.
 *   sendkeys STEP...   steps: wait:TICKS  down:HEX  up:HEX  mouse:DX,DY  (50 ticks a second)
 *                      click:N  the left mouse button, N times
 *                      shot:FILE    the screen in front: size, palette and bitplanes
 *   sendkeys FOLLOW    does the steps in the file "steps" whenever there is one, writes
 *                      "done", and goes on until a step says quit: (see tools/drive.py)
 */
#include <devices/input.h>
#include <devices/inputevent.h>
#include <exec/io.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <intuition/intuitionbase.h>
#include <graphics/view.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct IOStdReq *io;

static void send(UBYTE class, UWORD code, WORD x, WORD y)
{
	static UWORD held;      /* shift, alt and so on: in the order of their bits */
	struct InputEvent ev;

	if (class == IECLASS_RAWKEY && (code & 0x78) == 0x60)
		held = code & IECODE_UP_PREFIX ? held & ~(1 << (code & 7)) : held | 1 << (code & 7);
	memset(&ev, 0, sizeof ev);
	ev.ie_Class = class;
	ev.ie_Code = code;
	ev.ie_Qualifier = class == IECLASS_RAWMOUSE ? IEQUALIFIER_RELATIVEMOUSE : held;
	ev.ie_X = x;
	ev.ie_Y = y;
	io->io_Command = IND_WRITEEVENT;
	io->io_Data = &ev;
	io->io_Length = sizeof ev;
	DoIO((struct IORequest *)io);
}

static void shot(const char *name)
{
	struct Screen *s = IntuitionBase->FirstScreen;
	struct BitMap *b = s->ViewPort.RasInfo->BitMap;         /* the one on show */
	ULONG head[4], color[3];
	FILE *out = fopen(name, "wb");
	int i, y;

	if (!out)
		return;
	head[0] = s->Width;
	head[1] = s->Height;
	head[2] = b->BytesPerRow;
	head[3] = b->Depth;
	fwrite(head, 4, 4, out);
	for (i = 0; i < 256; i++) {
		GetRGB32(s->ViewPort.ColorMap, i, 1, color);
		fwrite(color, 4, 3, out);
	}
	for (i = 0; i < b->Depth; i++)
		for (y = 0; y < s->Height; y++)
			fwrite(b->Planes[i] + y * b->BytesPerRow, 1, (s->Width + 7) / 8, out);
	fclose(out);
}

/* 0 = no more */
static int step(char *what)
{
	char *arg = strchr(what, ':');
	int x, y;

	if (!arg || what[0] == 'q')
		return 0;
	arg++;
	if (what[0] == 'w')
		Delay(atoi(arg));
	else if (what[0] == 'd')
		send(IECLASS_RAWKEY, (UWORD)strtol(arg, NULL, 16), 0, 0);
	else if (what[0] == 'u')
		send(IECLASS_RAWKEY, (UWORD)(strtol(arg, NULL, 16) | IECODE_UP_PREFIX), 0, 0);
	else if (what[0] == 'c')
		for (x = atoi(arg); x; x--) {
			send(IECLASS_RAWMOUSE, IECODE_LBUTTON, 0, 0);
			Delay(3);
			send(IECLASS_RAWMOUSE, IECODE_LBUTTON | IECODE_UP_PREFIX, 0, 0);
			Delay(3);
		}
	else if (what[0] == 's')
		shot(arg);
	else if (sscanf(arg, "%d,%d", &x, &y) == 2)
		send(IECLASS_RAWMOUSE, IECODE_NOBUTTON, (WORD)x, (WORD)y);
	return 1;
}

static void follow(void)
{
	static char text[8000];
	int going = 1;

	while (going) {
		FILE *f = fopen("steps", "r");
		size_t n;
		char *s;

		if (!f) {
			Delay(2);
			continue;
		}
		n = fread(text, 1, sizeof text - 1, f);
		text[n] = 0;
		fclose(f);
		remove("steps");
		for (s = strtok(text, " \n"); s && going; s = strtok(NULL, " \n"))
			going = step(s);
		f = fopen("done", "w");
		if (f)
			fclose(f);
	}
}

int main(int argc, char **argv)
{
	struct MsgPort *port = CreateMsgPort();
	int i;

	io = port ? (struct IOStdReq *)CreateIORequest(port, sizeof *io) : NULL;
	if (!io || OpenDevice((STRPTR)"input.device", 0, (struct IORequest *)io, 0))
		return 20;
	if (argc == 2 && !strcmp(argv[1], "FOLLOW"))
		follow();
	else
		for (i = 1; i < argc && step(argv[i]); i++)
			;
	CloseDevice((struct IORequest *)io);
	DeleteIORequest((struct IORequest *)io);
	DeleteMsgPort(port);
	return 0;
}
