/* Plays key presses and mouse movement into the Amiga's input.device, as if from the
 * hardware, so that they reach AmiFS by way of Intuition like anyone else's.
 *   sendkeys STEP...   steps: wait:TICKS  down:HEX  up:HEX  mouse:DX,DY  (50 ticks a second)
 */
#include <devices/input.h>
#include <devices/inputevent.h>
#include <exec/io.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct IOStdReq *io;

static void send(UBYTE class, UWORD code, WORD x, WORD y)
{
	struct InputEvent ev;

	memset(&ev, 0, sizeof ev);
	ev.ie_Class = class;
	ev.ie_Code = code;
	ev.ie_Qualifier = class == IECLASS_RAWMOUSE ? IEQUALIFIER_RELATIVEMOUSE : 0;
	ev.ie_X = x;
	ev.ie_Y = y;
	io->io_Command = IND_WRITEEVENT;
	io->io_Data = &ev;
	io->io_Length = sizeof ev;
	DoIO((struct IORequest *)io);
}

int main(int argc, char **argv)
{
	struct MsgPort *port = CreateMsgPort();
	int i, x, y;

	io = port ? (struct IOStdReq *)CreateIORequest(port, sizeof *io) : NULL;
	if (!io || OpenDevice((STRPTR)"input.device", 0, (struct IORequest *)io, 0))
		return 20;
	for (i = 1; i < argc; i++) {
		char *arg = strchr(argv[i], ':');

		if (!arg)
			break;
		arg++;
		if (argv[i][0] == 'w')
			Delay(atoi(arg));
		else if (argv[i][0] == 'd')
			send(IECLASS_RAWKEY, (UWORD)strtol(arg, NULL, 16), 0, 0);
		else if (argv[i][0] == 'u')
			send(IECLASS_RAWKEY, (UWORD)(strtol(arg, NULL, 16) | IECODE_UP_PREFIX), 0, 0);
		else if (sscanf(arg, "%d,%d", &x, &y) == 2)
			send(IECLASS_RAWMOUSE, IECODE_NOBUTTON, (WORD)x, (WORD)y);
	}
	CloseDevice((struct IORequest *)io);
	DeleteIORequest((struct IORequest *)io);
	DeleteMsgPort(port);
	return 0;
}
