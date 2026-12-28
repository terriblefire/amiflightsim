/* Time from the E-clock of timer.device. (From the FFE port.) */
#include <devices/timer.h>
#include <exec/io.h>
#include <proto/exec.h>
#include <proto/timer.h>

#include "amiga/amiga.h"

struct Device *TimerBase;
static struct timerequest request;
static ULONG hz;

int timer_open(void)
{
	struct EClockVal ev;

	if (OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)&request, 0))
		return 0;
	TimerBase = request.tr_node.io_Device;
	hz = ReadEClock(&ev);
	return 1;
}

void timer_close(void)
{
	if (TimerBase)
		CloseDevice((struct IORequest *)&request);
	TimerBase = NULL;
}

ULONG timer_ticks(void)
{
	struct EClockVal ev;

	ReadEClock(&ev);
	return ev.ev_lo;
}

/* Counts on from the last call in 32 bits: 64-bit sums would need instructions that
 * the 68060 traps. */
ULONG timer_ms(void)
{
	static ULONG last, rem, ms;
	static int started;
	ULONG now = timer_ticks(), delta;

	if (!started) {
		started = 1;
		last = now;
	}
	delta = now - last;
	last = now;
	while (delta) {
		ULONG part = delta > 0x100000 ? 0x100000 : delta;       /* part * 1000 fits */
		ULONG n = part * 1000 + rem;

		ms += n / hz;
		rem = n % hz;
		delta -= part;
	}
	return ms;
}

ULONG timer_ticks_to_us(ULONG ticks)
{
	return ticks / 1000 * (1000000000UL / hz) + ticks % 1000 * 1000000UL / hz;
}
