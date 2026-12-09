; start-up module: vectors, stack, clears the DSEG area, calls _main
	.module crt0
	.globl	_main, s_DSEG, l_DSEG, s_SSEG
	.area	VECT (ABS,CODE)
	.org	0
	ljmp	start
	.area	CSEG (CODE)
start:	mov	sp,#s_SSEG-1
	mov	r0,#s_DSEG
	mov	r7,#l_DSEG
1$:	mov	@r0,#0
	inc	r0
	djnz	r7,1$
	lcall	_main
	sjmp	.
	.area	SSEG (DATA)
	.ds	1
