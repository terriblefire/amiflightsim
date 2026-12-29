/* AGA display: a double-buffered PAL screen of 8 bitplanes, not interlaced. (From the FFE port.) */
#include <string.h>

#include <exec/memory.h>
#include <graphics/gfxbase.h>
#include <graphics/modeid.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

#include "amiga/amiga.h"
#include "amiga/c2p8.h"
#include "core/palette.h"
#include "render/render.h"

struct Window *video_window;

static struct Screen *screen;
static struct ScreenBuffer *buffer[2];
static void *c2p[2];
static int back;

/* The panel hardly changes: what each buffer has of it, to convert only pieces that differ. */
#define PIECE 32                        /* pixels; the converter takes no less */
#define PANEL (SCREEN_W * (SCREEN_H - VIEW_H))
static ULONG panel[2][PANEL / 4];
static int panel_known[2];

static UWORD *no_pointer;       /* a blank sprite; the chips read it, so chip RAM */

static void load_palette(void)
{
	static ULONG table[1 + 256 * 3 + 1];
	int i, c;

	table[0] = 256UL << 16;
	for (i = 0; i < 256; i++)
		for (c = 0; c < 3; c++)
			table[1 + i * 3 + c] = palette_rgb[i][c] * 0x01010101UL;
	LoadRGB32(&screen->ViewPort, table);
}

const char *video_open(void)
{
	ULONG mode;
	int i;

	panel_known[0] = panel_known[1] = 0;
	SetChipRev(SETCHIPREV_BEST);            /* in case SetPatch has not run */
	if (!(GfxBase->ChipRevBits0 & GFXF_AA_ALICE))
		return "this version needs the AGA chipset";
	mode = PAL_MONITOR_ID | LORES_KEY;
	if (ModeNotAvailable(mode))
		return "this version needs a PAL screen: on an NTSC Amiga, put PAL in DEVS:Monitors";
	screen = OpenScreenTags(NULL, SA_DisplayID, mode, SA_Depth, 8,
	                        SA_Width, SCREEN_W, SA_Height, SCREEN_H,
	                        SA_Type, CUSTOMSCREEN, SA_Quiet, TRUE, SA_ShowTitle, FALSE,
	                        SA_Draggable, FALSE, SA_Exclusive, TRUE, SA_AutoScroll, FALSE,
	                        TAG_DONE);
	if (!screen)
		return "cannot open the screen";
	load_palette();
	buffer[0] = AllocScreenBuffer(screen, NULL, SB_SCREEN_BITMAP);
	buffer[1] = AllocScreenBuffer(screen, NULL, 0);
	for (i = 0; i < 2; i++) {
		if (buffer[i])
			c2p[i] = c2p8_reloc(buffer[i]->sb_BitMap);
		if (!c2p[i])
			return "not enough memory for the screen buffers";
	}
	back = 1;
	no_pointer = AllocVec(6 * sizeof *no_pointer, MEMF_CHIP | MEMF_CLEAR);
	if (!no_pointer)
		return "not enough chip memory";
	video_window = OpenWindowTags(NULL, WA_CustomScreen, (ULONG)screen,
	                              WA_Left, 0, WA_Top, 0, WA_Width, SCREEN_W, WA_Height, SCREEN_H,
	                              WA_Backdrop, TRUE, WA_Borderless, TRUE, WA_Activate, TRUE,
	                              WA_SimpleRefresh, TRUE, WA_NoCareRefresh, TRUE,
	                              WA_RMBTrap, TRUE, WA_IDCMP, IDCMP_RAWKEY,
	                              TAG_DONE);
	if (!video_window)
		return "cannot open the window";
	SetPointer(video_window, no_pointer, 1, 16, 0, 0);
	return NULL;
}

void video_close(void)
{
	int i;

	if (video_window) {
		ClearPointer(video_window);
		CloseWindow(video_window);
		video_window = NULL;
	}
	FreeVec(no_pointer);
	no_pointer = NULL;
	if (!screen)
		return;
	if (buffer[0])
		while (!ChangeScreenBuffer(screen, buffer[0]))
			WaitTOF();
	WaitTOF();
	WaitTOF();
	for (i = 0; i < 2; i++) {
		if (c2p[i])
			c2p8_deinit(c2p[i]);
		if (buffer[i])
			FreeScreenBuffer(screen, buffer[i]);
		c2p[i] = NULL;
		buffer[i] = NULL;
	}
	CloseScreen(screen);
	screen = NULL;
}

/* Pixels of the frame, from `at` on, to the buffer not on show. Both go by 32s. */
static void convert(const UBYTE *frame, ULONG at, ULONG pixels)
{
	struct BitMap part;             /* the converter finds the other planes from the first */

	part.Planes[0] = buffer[back]->sb_BitMap->Planes[0] + at / 8;
	c2p8(c2p[back], &part, frame + at, pixels);
}

static void convert_panel(const UBYTE *frame)
{
	const ULONG *now = (const ULONG *)(frame + VIEW_H * SCREEN_W);
	ULONG *had = panel[back];
	ULONG at, from = 0, n = 0;      /* pieces that differ, waiting to be converted together */

	for (at = 0; at < PANEL; at += PIECE, now += PIECE / 4, had += PIECE / 4) {
		if (now[0] == had[0] && now[1] == had[1] && now[2] == had[2] && now[3] == had[3]
		    && now[4] == had[4] && now[5] == had[5] && now[6] == had[6] && now[7] == had[7])
			continue;
		memcpy(had, now, PIECE);
		if (n && from + n != at) {
			convert(frame, VIEW_H * SCREEN_W + from, n);
			n = 0;
		}
		if (!n)
			from = at;
		n += PIECE;
	}
	if (n)
		convert(frame, VIEW_H * SCREEN_W + from, n);
}

/* frame: aligned to 4 */
void video_show(const UBYTE *frame)
{
	WaitBlit();
	if (panel_known[back]) {
		convert(frame, 0, VIEW_H * SCREEN_W);
		convert_panel(frame);
	} else {
		convert(frame, 0, SCREEN_W * SCREEN_H);
		memcpy(panel[back], frame + VIEW_H * SCREEN_W, PANEL);
		panel_known[back] = 1;
	}
	if (ChangeScreenBuffer(screen, buffer[back]))
		back ^= 1;
}
