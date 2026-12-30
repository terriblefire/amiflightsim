; Polygons from the faces of an object (see render/poly.h, and host/sort.c for the same in C).

SKIRT_BACK	equ	2000*256	; as in render/poly.h

MESH		equ	0		; in a shown
VERT		equ	12
FACES		equ	8		; in a mesh
FACE		equ	28
INDEX		equ	32
FIRST		equ	0		; in a face, of 16 bytes
COUNT		equ	4
COLOR		equ	6		; its first byte has the bit of FACE_SKIRT
Z		equ	0		; in a vertex, of 8 bytes
S		equ	4		; on the screen, or the planes it is outside of
P_NEXT		equ	0		; in a polygon
P_FACE		equ	4
P_IN		equ	8
P_COUNT		equ	12
P_COLOR		equ	14
P_AT		equ	16

	xdef	_sort_faces
	xref	_face_corners
	xref	_r_bucket

	section	.text,code

; a0 the object  a1 room for the polygons
	cnop	0,16
_sort_faces:
	movem.l	d2-d7/a2-a6,-(sp)
	movea.l	a1,a4			; the polygon
	movea.l	VERT(a0),a1
	move.l	a0,-(sp)		; 4(sp): the object
	movea.l	MESH(a0),a2
	movea.l	INDEX(a2),a3
	movea.l	FACE(a2),a5
	move.l	a5,-(sp)		; (sp): its first face
	move.l	FACES(a2),d0
	lsl.l	#4,d0
	adda.l	d0,a5			; the face, from the last on
	lea	_r_bucket,a6
	bra.w	.next

	cnop	0,16
.face:	lea	-16(a5),a5
	moveq	#0,d6
	move.l	FIRST(a5),d0
	move.w	COUNT(a5),d6
	lea	(a3,d0.l*2),a0
	move.l	d6,d7
	beq.w	.next
	lea	P_AT(a4),a2
	moveq	#-1,d2			; what all of the corners have, and what some have
	moveq	#0,d3
	moveq	#0,d4			; the greatest depth
	moveq	#0,d0
.corner:
	move.w	(a0)+,d0
	subq.l	#1,d7
	move.l	S(a1,d0.l*8),d5
	move.l	Z(a1,d0.l*8),d1
	and.l	d5,d2
	move.l	d5,(a2)+
	or.l	d5,d3
	cmp.l	d4,d1
	ble.s	.nearer
	move.l	d1,d4
.nearer:
	tst.l	d7
	bne.s	.corner

	tst.l	d2
	bpl.s	.some_in
	and.l	#$1f0000,d2
	bne.s	.next			; all of it is outside one plane
.some_in:
	tst.l	d3
	bmi.w	.clip
.clipped:
	move.l	d6,d7
	lea	P_AT(a4),a2
	subq.l	#1,d7
	beq.s	.front			; a light

	move.w	(a2,d7.l*4),d2		; the side: twice the area, below 0 from the front
	move.w	2(a2,d7.l*4),d3
	moveq	#0,d1
.side:	move.w	(a2)+,d0
	move.w	(a2)+,d5
	muls.w	d5,d2
	muls.w	d0,d3
	sub.l	d3,d2
	move.w	d5,d3
	add.l	d2,d1
	move.w	d0,d2
	subq.l	#1,d7
	bpl.s	.side
	tst.l	d1
	bpl.s	.next

.front:	btst	#0,COLOR(a5)
	beq.s	.no_skirt
	add.l	#SKIRT_BACK,d4
.no_skirt:
	bfffo	d4{0:0},d0		; the bucket: 64 for each doubling of the depth
	moveq	#25,d1
	sub.l	d0,d1
	lsr.l	d1,d4			; 64 to 127
	addq.l	#5,d1			; the doublings, less 1 for the 64
	lsl.l	#6,d1
	add.l	d1,d4
	lea	(a6,d4.l*4),a2
	move.l	(a2),P_NEXT(a4)
	move.l	a5,P_FACE(a4)
	move.l	a4,(a2)
	move.l	4(sp),P_IN(a4)
	move.w	d6,P_COUNT(a4)
	move.w	COLOR(a5),P_COLOR(a4)
	addq.l	#1,d6			; on by its size, to the next 8 bytes
	and.w	#$fffe,d6
	lea	P_AT(a4,d6.l*4),a4
.next:	cmpa.l	(sp),a5
	bne.w	.face

	addq.l	#8,sp
	move.l	a4,d0
	movem.l	(sp)+,d2-d7/a2-a6
	rts

.clip:	move.l	a5,-(sp)
	move.l	8(sp),-(sp)
	pea	P_AT(a4)
	jsr	_face_corners
	lea	12(sp),sp
	movea.l	4(sp),a1
	movea.l	VERT(a1),a1
	move.l	d0,d6
	bne.w	.clipped
	bra.s	.next
