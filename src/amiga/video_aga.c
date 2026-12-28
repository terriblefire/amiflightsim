/* AGA display: a double-buffered 320x200 screen of 8 bitplanes. (From the FFE port.) */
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

	SetChipRev(SETCHIPREV_BEST);            /* in case SetPatch has not run */
	if (!(GfxBase->ChipRevBits0 & GFXF_AA_ALICE))
		return "this version needs the AGA chipset";
	mode = BestModeID(BIDTAG_NominalWidth, SCREEN_W, BIDTAG_NominalHeight, SCREEN_H,
	                  BIDTAG_DesiredWidth, SCREEN_W, BIDTAG_DesiredHeight, SCREEN_H,
	                  BIDTAG_Depth, 8, TAG_DONE);
	if (mode == (ULONG)INVALID_ID)
		return "no 320x200 screen mode with 256 colours";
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

void video_show(const UBYTE *frame)
{
	WaitBlit();
	c2p8(c2p[back], buffer[back]->sb_BitMap, frame, SCREEN_W * SCREEN_H);
	if (ChangeScreenBuffer(screen, buffer[back]))
		back ^= 1;
}
