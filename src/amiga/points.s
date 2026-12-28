; The vertex loop (see render/points.h, and host/points.c for the same in C).

NEAR_Z	equ	256			; as in render.h

	xdef	_transform_points

	section	.text,code

; a0 vertices  a1 matrix  a2 out  a3 offset  d0 shift  d1 count
	cnop	0,16
_transform_points:
	movem.l	d2-d7/a2/a4-a6,-(sp)
	movem.l	(a3),a4-a6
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

	move.l	d3,(a2)+
	move.l	d5,(a2)+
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
	move.l	d0,d1			; z * 17 / 64 against y
	lsl.l	#4,d1
	add.l	d0,d1
	asr.l	#6,d1
	move.l	d1,d2
	add.l	d5,d2
	bpl.s	.not_below
	addq.w	#8,d6
.not_below:
	sub.l	d5,d1
	bpl.s	.not_above
	add.w	#16,d6
.not_above:
	swap	d6
	clr.w	d6
	move.l	d6,(a2)+		; s.x, and s.y = 0
	sub.l	#$10000,d7
	bcc.w	.vertex

	movem.l	(sp)+,d2-d7/a2/a4-a6
	rts
