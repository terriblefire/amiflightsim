#include <stdlib.h>
#include <string.h>

#include <exec/memory.h>
#include <proto/exec.h>

#include "amiga/c2p.h"
#include "render/render.h"

extern const UBYTE c2p_code[], c2p_code_end[];
extern const UWORD c2p_patches[][2];

c2p_t *c2p_open(const struct BitMap *bitmap)
{
	const ULONG size = (ULONG)(c2p_code_end - c2p_code);
	UBYTE *code = AllocVec(size, MEMF_ANY);
	int i;

	if (!code)
		return NULL;
	memcpy(code, c2p_code, size);
	for (i = 0; c2p_patches[i][1]; i++)
		*(LONG *)(code + c2p_patches[i][0]) = bitmap->Planes[c2p_patches[i][1]] - bitmap->Planes[0];
	CacheClearU();
	return (c2p_t *)code;
}

void c2p_close(c2p_t *convert)
{
	FreeVec((APTR)convert);
}

#define PLANE (SCREEN_W * SCREEN_H / 8)

const char *c2p_check(const UBYTE *frame)
{
	/* pieces of the frame, first pixel and how many: all of it, and short ones on their own */
	static const ULONG piece[][2] = { { 0, SCREEN_W * SCREEN_H }, { 32, 32 }, { 640, 64 }, { 4096, 96 }, { SCREEN_W * SCREEN_H - 32, 32 } };
	UBYTE *planes = malloc(9 * PLANE + 64), *noise = malloc(SCREEN_W * SCREEN_H);
	const char *bad = NULL;
	struct BitMap b;
	c2p_t *convert = NULL;
	ULONG i, k, p, x, seed = 1;

	/* in an odd order and with odd gaps, as nothing says that they follow each other */
	for (p = 0; p < 8; p++)
		b.Planes[p] = planes + (p * 5 + 3) % 8 * (PLANE + 8);
	if (planes && noise)
		convert = c2p_open(&b);
	if (!convert)
		bad = "not enough memory to try the converter";
	for (i = 0; !bad && i < SCREEN_W * SCREEN_H; i++) {
		seed = seed * 69069 + 1;
		noise[i] = (UBYTE)(seed >> 24);
	}
	for (k = 0; !bad && k < 2 * sizeof piece / sizeof piece[0]; k++) {
		const UBYTE *from = k & 1 ? noise : frame;
		const ULONG at = piece[k / 2][0], n = piece[k / 2][1];

		memset(planes, 0xa5, 9 * PLANE + 64);
		convert(from + at, b.Planes[0] + at / 8, n);
		for (p = 0; p < 8; p++)
			for (i = 0; i < PLANE; i++) {
				UBYTE want = 0xa5;      /* untouched */

				if (i >= at / 8 && i < (at + n) / 8)
					for (x = 0; x < 8; x++)
						want = (UBYTE)(want << 1 | (from[i * 8 + x] >> p & 1));
				if (b.Planes[p][i] != want)
					bad = "the converter to bitplanes is wrong";
			}
	}
	c2p_close(convert);
	free(planes);
	free(noise);
	return bad;
}
