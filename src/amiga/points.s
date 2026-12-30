; The vertex loop (see render/points.h, and host/points.c for the same in C).

NEAR_Z		equ	256		; as in render.h
SCREEN_W	equ	320
VIEW_H		equ	192

	xdef	_transform_points

	section	.text,code

; a0 vertices  a1 matrix  a2 out  a3 offset  a4 out, x and y  d0 shift  d1 count
	cnop	0,16
_transform_points:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	a4,-(sp)
	movem.l	(a3),a4-a6
	movea.l	(sp)+,a3
	subq.w	#1,d1			; at most 65536, as indices are words
	move.w	d1,d7
	swap	d7
	move.w	d0,d7			; count - 1 above, shift below (asr looks at 6 bits)
.vertex:
	movem.w	(a0)+,d0-d2

	move.w	d0,d3			; x = row 0 . v
	muls.w	(a1),d3
	move.w	d1,d4
	muls.w	2(a1),d4
	add.l	d4,d3
	move.w	d2,d4
	muls.w	4(a1),d4
	add.l	d4,d3
	asr.l	d7,d3
	add.l	a4,d3

	move.w	d0,d5			; y = row 1 . v
	muls.w	6(a1),d5
	move.w	d1,d4
	muls.w	8(a1),d4
	add.l	d4,d5
	move.w	d2,d4
	muls.w	10(a1),d4
	add.l	d4,d5
	asr.l	d7,d5
	add.l	a5,d5

	muls.w	12(a1),d0		; z = row 2 . v
	muls.w	14(a1),d1
	add.l	d1,d0
	muls.w	16(a1),d2
	add.l	d2,d0
	asr.l	d7,d0
	add.l	a6,d0

	move.l	d3,(a3)+
	move.l	d5,(a3)+
	move.l	d0,(a2)+

	move.w	#$8000,d6			; the planes it is outside of
	cmp.l	#NEAR_Z,d0
	bge.s	.not_near
	addq.w	#1,d6
.not_near:
	move.l	d0,d1			; z * 5 / 8 against x
	lsl.l	#2,d1
	add.l	d0,d1
	asr.l	#3,d1
	move.l	d1,d2
	add.l	d3,d2
	bpl.s	.not_left
	addq.w	#2,d6
.not_left:
	sub.l	d3,d1
	bpl.s	.not_right
	addq.w	#4,d6
.not_right:
	move.l	d0,d1			; z * 3 / 8 against y
	add.l	d1,d1
	add.l	d0,d1
	asr.l	#3,d1
	move.l	d1,d2
	add.l	d5,d2
	bpl.s	.not_below
	addq.w	#8,d6
.not_below:
	sub.l	d5,d1
	bpl.s	.not_above
	add.w	#16,d6
.not_above:
	tst.b	d6
	bne.s	.out

	cmp.l	#$8000,d0		; in view: on to the screen, as project() does
	blt.s	.fits
	bfffo	d0{0:0},d1		; too far for a short division: fewer bits
	moveq	#17,d2
	sub.l	d1,d2
	asr.l	d2,d0
	asr.l	d2,d3
	asr.l	d2,d5
.fits:	lsl.l	#8,d3
	lsl.l	#8,d5
	lsl.l	#4,d3			; 16 * the focal length
	lsl.l	#4,d5
	divs.w	d0,d3
	divs.w	d0,d5
	add.w	#SCREEN_W/2*16,d3
	bmi.s	.x_low
	cmp.w	#SCREEN_W*16,d3
	bgt.s	.x_high
.x:	neg.w	d5
	add.w	#VIEW_H/2*16,d5
	bmi.s	.y_low
	cmp.w	#VIEW_H*16,d5
	bgt.s	.y_high
.y:	move.w	d3,(a2)+
	move.w	d5,(a2)+
	sub.l	#$10000,d7
	bcc.w	.vertex
	bra.s	.done

.out:	swap	d6
	clr.w	d6
	move.l	d6,(a2)+		; s.x, and s.y = 0
	sub.l	#$10000,d7
	bcc.w	.vertex
.done:	movem.l	(sp)+,d2-d7/a2-a6
	rts

.x_low:	moveq	#0,d3
	bra.s	.x
.x_high:
	move.w	#SCREEN_W*16,d3
	bra.s	.x
.y_low:	moveq	#0,d5
	bra.s	.y
.y_high:
	move.w	#VIEW_H*16,d5
	bra.s	.y
