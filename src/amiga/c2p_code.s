; Chunky to planar for AGA: 32 pixels, a byte each, become a long in each of 8 bitplanes.
;
; The 32 bytes are a square of bits to be turned over, which takes five exchanges, in any
; order: of nibbles, words, bytes, pairs of bits and bits, each between longs whose numbers
; differ in one bit. The nibbles go first, as they alone join even longs to odd ones: after
; that four longs at a time do, and they fit in the registers. Results wait in a2-a5 to be
; written one by one between the sums, since each write to chip memory takes long.

	xdef	_c2p_code
	xdef	_c2p_code_end
	xdef	_c2p_patches

	section	.text,code

; the bits of \4 change places: those in \1 with those \3 higher in \2
EXCHANGE macro
	move.l	\2,d7
	lsr.l	#\3,d7
	eor.l	\1,d7
	and.l	\4,d7
	eor.l	d7,\1
	ifeq	\3-1
	add.l	d7,d7
	else
	lsl.l	#\3,d7
	endc
	eor.l	d7,\2
	endm

; the low word of \1 and the high one of \2
WORDS	macro
	move.w	\1,d7
	swap	\2
	move.w	\2,\1
	move.w	d7,\2
	swap	\2
	endm

; the next two longs: the even one stays in \1, the odd one is left in d4
FETCH	macro
	move.l	(a0)+,\1
	move.l	(a0)+,d4
	EXCHANGE \1,d4,4,#$0f0f0f0f
	endm

; to another plane than the first; the distance is filled in by c2p_open
WRITE	macro
	move.l	\1,($01234567.l,a1)
	endm

; a0 pixels  a1 the first bitplane  d0 how many pixels, 32 or a multiple
	cnop	0,16
_c2p_code:
	movem.l	d2-d7/a2-a6,-(sp)
	lea	(a0,d0.l),a6
	move.l	#$33333333,d5
	move.l	#$55555555,d6
	FETCH	d0
	movea.l	d4,a2
	FETCH	d1
	movea.l	d4,a3
	FETCH	d2
	movea.l	d4,a4
	FETCH	d3
	movea.l	d4,a5
	bra.w	turn

	cnop	0,16
next32:	FETCH	d0			; while the last planes of the 32 before go out
plane3:	WRITE	a2
	movea.l	d4,a2
	FETCH	d1
plane2:	WRITE	a3
	movea.l	d4,a3
	FETCH	d2
plane1:	WRITE	a4
	movea.l	d4,a4
	FETCH	d3
	move.l	a5,(a1)+
	movea.l	d4,a5

turn:	WORDS	d0,d2			; the even longs: planes 7, 6, 5 and 4
	WORDS	d1,d3
	EXCHANGE d0,d1,8,#$00ff00ff
	EXCHANGE d2,d3,8,#$00ff00ff
	EXCHANGE d0,d2,2,d5
	EXCHANGE d1,d3,2,d5
	EXCHANGE d0,d1,1,d6
	EXCHANGE d2,d3,1,d6
	exg	d0,a2
	exg	d1,a3
	exg	d2,a4
	exg	d3,a5
plane7:	WRITE	a2			; and the odd ones: 3, 2, 1 and 0
	WORDS	d0,d2
	WORDS	d1,d3
	EXCHANGE d0,d1,8,#$00ff00ff
plane6:	WRITE	a3
	EXCHANGE d2,d3,8,#$00ff00ff
	EXCHANGE d0,d2,2,d5
plane5:	WRITE	a4
	EXCHANGE d1,d3,2,d5
	EXCHANGE d0,d1,1,d6
plane4:	WRITE	a5
	EXCHANGE d2,d3,1,d6
	movea.l	d0,a2
	movea.l	d1,a3
	movea.l	d2,a4
	movea.l	d3,a5
	cmpa.l	a6,a0
	bne.w	next32

last3:	WRITE	a2
last2:	WRITE	a3
last1:	WRITE	a4
	move.l	a5,(a1)
	movem.l	(sp)+,d2-d7/a2-a6
	rts
_c2p_code_end:

; where each distance is in the code, and to which plane; 0 ends it
PATCH	macro
	dc.w	\1+4-_c2p_code,\2
	endm

	cnop	0,4
_c2p_patches:
	PATCH	plane7,7
	PATCH	plane6,6
	PATCH	plane5,5
	PATCH	plane4,4
	PATCH	plane3,3
	PATCH	plane2,2
	PATCH	plane1,1
	PATCH	last3,3
	PATCH	last2,2
	PATCH	last1,1
	dc.w	0,0
