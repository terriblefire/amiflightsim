; The polygon filler (see render/fill.h, and host/fill.c for the same in C).
;
; All the edges' sums stay in registers. A division is the short one of 32 bits by 16 where
; the result is sure to fit: little more than half the time of the long one.
;
; A span of 4 pixels or more is a long at each end, unaligned if need be, and aligned longs
; between, which may overlap the end ones.

SCREEN_W	equ	320

BACK		equ	0		; as in render/fill.h
EMPTY		equ	1
DONE		equ	2

STAT_FACES	equ	8		; in render_stats
STAT_PIXELS	equ	16

; on the stack
START		equ	0		; the corners
END		equ	4
LAST		equ	8		; first line below the polygon
LEFT_END	equ	12		; first line below the edge
RIGHT_END	equ	16
VARS		equ	20

	xdef	_fill_poly
	xdef	_fill_front
	xref	_r_stats

	section	.text,code

; \1 = \1 * 65536 / \2 without its fraction, for words, \2 over 0; changes the high word of \2
SLOPE	macro
	tst.w	\1
	bmi.s	.minus\@
	cmp.w	\2,\1
	bge.s	.wide\@
	swap	\1
	clr.w	\1
	divu.w	\2,\1
	and.l	#$ffff,\1
	bra.s	.done\@
.wide\@	swap	\1
	clr.w	\1
	ext.l	\2
	divu.l	\2,\1
	bra.s	.done\@
.minus\@
	neg.w	\1
	cmp.w	\2,\1
	bge.s	.wideminus\@
	swap	\1
	clr.w	\1
	divu.w	\2,\1
	and.l	#$ffff,\1
	neg.l	\1
	bra.s	.done\@
.wideminus\@
	swap	\1
	clr.w	\1
	ext.l	\2
	divu.l	\2,\1
	neg.l	\1
.done\@
	endm

; With a1 at the start of the edge and \3 at its end, d6 = y there, and line d5 the first to
; draw: \1 = where the edge crosses the centre of that line, 16.16 pixels, so that its high
; word is the pixel, and \2 = its slope
EDGE	macro
	move.w	(a1)+,\1
	move.w	(a1),d7
	move.w	(\3),\2
	sub.w	d7,d6
	sub.w	\1,\2
	SLOPE	\2,d6
	move.l	d5,d6
	ext.l	d7
	lsl.l	#4,d6
	ext.l	\1
	addq.l	#8,d6
	lsl.l	#8,\1
	sub.l	d7,d6
	lsl.l	#4,\1
	muls.l	\2,d6
	add.l	#$7fff,\1
	asr.l	#4,d6
	add.l	d6,\1
	endm

; a0 frame  a1 corners  d0 how many  d1 colour
	cnop	0,16
_fill_poly:
	movem.l	d2-d5,-(sp)
	move.w	-4(a1,d0.l*4),d2	; the corner before: x and y
	move.w	-2(a1,d0.l*4),d3
	move.l	d0,-(sp)
	move.l	a1,-(sp)
	move.l	d1,-(sp)
	moveq	#0,d1			; twice the area
.side:	move.w	(a1)+,d4
	move.w	(a1)+,d5
	muls.w	d5,d2
	muls.w	d4,d3
	sub.l	d3,d2
	move.w	d5,d3
	add.l	d2,d1
	move.w	d4,d2
	subq.l	#1,d0
	bne.s	.side
	move.l	d1,d2
	move.l	(sp)+,d1
	movea.l	(sp)+,a1
	move.l	(sp)+,d0
	tst.l	d2
	movem.l	(sp)+,d2-d5		; leaves the flags
	bmi.s	_fill_front
	moveq	#BACK,d0
	rts

	cnop	0,16
_fill_front:
	movem.l	d2-d7/a2-a6,-(sp)
	lea	(a1,d0.l*4),a2
	move.l	d1,a6
	move.w	2(a1),d2		; least y, and greatest
	move.w	d2,d3
	movea.l	a1,a4			; the corner with the least
	lea	2(a1),a3
	subq.l	#1,d0
.corner:
	addq.l	#4,a3
	move.w	(a3),d1
	cmp.w	d2,d1
	blt.s	.higher
	cmp.w	d3,d1
	bgt.s	.lower
.seen:	subq.l	#1,d0
	bne.s	.corner

	addq.w	#7,d2			; to lines: those whose centre is at or after it
	addq.w	#7,d3
	asr.w	#4,d2
	asr.w	#4,d3
	cmp.w	d2,d3
	beq.w	.empty

	addq.l	#1,_r_stats+STAT_FACES
	ext.l	d2
	ext.l	d3
	lea	-VARS(sp),sp
	move.l	a1,START(sp)
	move.l	a2,END(sp)
	move.l	d3,LAST(sp)
	move.l	d2,LEFT_END(sp)
	move.l	d2,RIGHT_END(sp)
	move.l	a6,d1			; the colour four times
	movea.l	d2,a6			; the line
	move.b	d1,d4
	lsl.w	#8,d4
	move.b	d1,d4
	move.w	d4,d1
	swap	d4
	move.w	d1,d4
	move.l	d2,d0			; times 320
	lsl.l	#2,d0
	add.l	d2,d0
	lsl.l	#6,d0
	adda.l	d0,a0
	movea.l	a4,a5
	suba.l	a3,a3			; pixels
	bra.w	stretch

.higher:
	move.w	d1,d2
	lea	-2(a3),a4
	bra.s	.seen
.lower:
	move.w	d1,d3
	bra.s	.seen
.empty:
	moveq	#EMPTY,d0
	movem.l	(sp)+,d2-d7/a2-a6
	rts

stretch:				; from corner to corner, on either side
	move.l	a6,d5
	cmp.l	LEFT_END(sp),d5
	blt.w	.left_goes_on
	movea.l	END(sp),a2
.next_left:
	movea.l	a4,a1
	addq.l	#4,a4
	cmpa.l	a2,a4
	bne.s	.left_corner
	movea.l	START(sp),a4
.left_corner:
	move.w	2(a4),d6
	move.w	d6,d7
	addq.w	#7,d7
	asr.w	#4,d7
	cmp.w	d5,d7
	ble.s	.next_left
	ext.l	d7
	move.l	d7,LEFT_END(sp)
	EDGE	d0,d2,a4
.left_goes_on:
	cmp.l	RIGHT_END(sp),d5
	blt.w	.right_goes_on
	movea.l	START(sp),a2
.next_right:
	movea.l	a5,a1
	cmpa.l	a2,a5
	bne.s	.right_corner
	movea.l	END(sp),a5
.right_corner:
	subq.l	#4,a5
	move.w	2(a5),d6
	move.w	d6,d7
	addq.w	#7,d7
	asr.w	#4,d7
	cmp.w	d5,d7
	ble.s	.next_right
	ext.l	d7
	move.l	d7,RIGHT_END(sp)
	EDGE	d1,d3,a5
.right_goes_on:
	move.l	LEFT_END(sp),d7
	cmp.l	RIGHT_END(sp),d7
	ble.s	.nearest
	move.l	RIGHT_END(sp),d7
.nearest:
	movea.l	d7,a6
	sub.l	d5,d7			; lines, 1 or more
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
	move.l	a2,d6			; to the last end + 3, rounded down
	addq.l	#4,d5
	addq.l	#3,d6
	and.w	#$fffc,d5
	and.w	#$fffc,d6
	movea.l	d5,a1
	sub.l	d5,d6			; bytes, a multiple of 4: two bytes of code for each 4
	asr.l	#1,d6
	neg.l	d6
	jmp	longs_end(pc,d6.l)

fill_short:
	cmp.w	#4,d6
	blt.s	fill_bytes
	move.l	d4,(a1)
	move.l	d4,-4(a1,d6.w)
	bra.s	fill_next
fill_bytes:				; 1, 2 or 3
	move.b	d4,(a1)
	move.b	d4,-1(a1,d6.w)
	lsr.w	#1,d6
	move.b	d4,(a1,d6.w)
	bra.s	fill_next

fill_done:
	cmpa.l	LAST(sp),a6
	bne.w	stretch
	move.l	a3,d0
	add.l	d0,_r_stats+STAT_PIXELS
	lea	VARS(sp),sp
	moveq	#DONE,d0
	movem.l	(sp)+,d2-d7/a2-a6
	rts
