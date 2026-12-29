/* Chunky to planar. The planes of a bitmap lie anywhere in memory, so each bitmap has a copy
 * of the converter (c2p_code.s) with the distances between them written into it. */
#ifndef AMIGA_C2P_H
#define AMIGA_C2P_H

#include <exec/types.h>
#include <graphics/gfx.h>

typedef void c2p_t(const UBYTE *chunky __asm("a0"), PLANEPTR first __asm("a1"), ULONG pixels __asm("d0"));

c2p_t *c2p_open(const struct BitMap *bitmap);   /* 8 planes without gaps between lines; NULL = no memory */
void c2p_close(c2p_t *convert);                 /* or NULL */

/* Try it on a frame, aligned to 4, against sums done the plain way. Returns what went wrong, or NULL. */
const char *c2p_check(const UBYTE *frame);

#endif
