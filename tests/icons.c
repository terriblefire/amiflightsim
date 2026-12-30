/* Does with a drawer what Workbench would.
 *   icons CHECK FILE...        has icon.library read their icons, and says what is in them
 *   icons RUN DRAWER PROGRAM   starts the program as from its icon, and waits for it to end
 *   icons WORKBENCH            starts Workbench itself, as LoadWB does
 */
#include <dos/dostags.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <stdio.h>
#include <string.h>
#include <workbench/startup.h>
#include <workbench/workbench.h>

struct Library *IconBase;

static int check(char *name)
{
	struct DiskObject *d = GetDiskObject((STRPTR)name);

	if (!d) {
		printf("%s: BAD icon\n", name);
		return 20;
	}
	printf("%s: type %d, stack %ld, opens %s\n", name, d->do_Type, (long)d->do_StackSize,
	       d->do_DefaultTool ? (char *)d->do_DefaultTool : "-");
	FreeDiskObject(d);
	return 0;
}

static int start(char *drawer, char *program)
{
	static struct WBStartup msg;
	static struct WBArg arg;
	struct MsgPort *port = CreateMsgPort();
	BPTR lock = Lock((STRPTR)drawer, ACCESS_READ), before, code;
	struct Process *p = NULL;

	if (!port || !lock)
		return 20;
	before = CurrentDir(lock);
	code = LoadSeg((STRPTR)program);
	CurrentDir(before);                     /* the program has to go there by itself */
	if (code)
		p = CreateNewProcTags(NP_Seglist, code, NP_FreeSeglist, FALSE, NP_Name, (ULONG)program,
		                      NP_StackSize, 262144, NP_Input, 0, NP_Output, 0,
		                      NP_CloseInput, FALSE, NP_CloseOutput, FALSE, TAG_DONE);
	if (p) {
		arg.wa_Lock = lock;
		arg.wa_Name = (STRPTR)program;
		msg.sm_Message.mn_ReplyPort = port;
		msg.sm_Message.mn_Length = sizeof msg;
		msg.sm_Process = &p->pr_MsgPort;
		msg.sm_Segment = code;
		msg.sm_NumArgs = 1;
		msg.sm_ArgList = &arg;
		PutMsg(&p->pr_MsgPort, &msg.sm_Message);
		WaitPort(port);
		printf("%s: started from its icon, and ended\n", program);
		Delay(25);
		UnLoadSeg(code);
	}
	UnLock(lock);
	DeleteMsgPort(port);
	return p ? 0 : 20;
}

int main(int argc, char **argv)
{
	int i, bad = 0;

	if (argc > 2 && !strcmp(argv[1], "CHECK")) {
		IconBase = OpenLibrary((STRPTR)"icon.library", 37);
		if (!IconBase)
			return 20;
		for (i = 2; i < argc; i++)
			bad |= check(argv[i]);
		CloseLibrary(IconBase);
		return bad;
	}
	if (argc == 4 && !strcmp(argv[1], "RUN"))
		return start(argv[2], argv[3]);
	if (argc == 2) {
		struct Library *wb = OpenLibrary((STRPTR)"workbench.library", 37);
		register struct Library *a6 __asm("a6") = wb;
		register ULONG d0 __asm("d0") = 0;
		register ULONG d1 __asm("d1") = 0;

		if (!wb)
			return 20;
		__asm volatile("jsr a6@(-42:W)" : "+r"(d0), "+r"(d1) : "r"(a6) : "a0", "a1", "cc", "memory");
		return 0;
	}
	return 20;
}
