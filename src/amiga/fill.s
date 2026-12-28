; The inner loop of the polygon filler (see render/fill.h, and host/fill.c for the same in C).
;
; A span of 8 pixels or more is a long at each end, unaligned if need be, and aligned longs
; between, which may overlap the end ones. Everything stays in registers, and the loop with
; its unrolled moves fits the 68030's 256-byte instruction cache.

SCREEN_W	equ	320

	xdef	_fill_lines

	section	.text,code

	cnop	0,16
_fill_lines:
	movem.l	d2-d3/d5-d7/a2-a5,-(sp)
	suba.l	a3,a3			; pixels
	lea	longs_end(pc),a4
	lea	bytes_end(pc),a5
	bra.w	fill_line

	cnop	0,16
	rept	SCREEN_W/4
	move.l	d4,(a1)+
	endr
longs_end:
fill_next:
	add.l	d2,d0
	add.l	d3,d1
	lea	SCREEN_W(a0),a0
	subq.l	#1,d7
	beq.s	fill_done
fill_line:
	move.l	d0,d5
	move.l	d1,d6
	swap	d5
	swap	d6
	sub.w	d5,d6			; pixels on this line
	ble.s	fill_next
	lea	(a0,d5.w),a1
	adda.w	d6,a3
	cmp.w	#8,d6
	blt.s	fill_short
	lea	-4(a1,d6.w),a2
	move.l	d4,(a1)
	move.l	d4,(a2)
	move.l	a1,d5			; middle: from the first aligned long after the start
	addq.l	#4,d5
	and.w	#$fffc,d5
	move.l	a2,d6			; to the last end + 3, rounded down
	addq.l	#3,d6
	and.w	#$fffc,d6
	movea.l	d5,a1
	sub.l	d5,d6			; bytes, a multiple of 4: two bytes of code for each 4
	asr.l	#1,d6
	neg.l	d6
	jmp	(a4,d6.l)

fill_short:
	add.w	d6,d6
	neg.w	d6
	jmp	(a5,d6.w)
	rept	7
	move.b	d4,(a1)+
	endr
bytes_end:
	bra.s	fill_next

fill_done:
	move.l	a3,d0
	movem.l	(sp)+,d2-d3/d5-d7/a2-a5
	rts
