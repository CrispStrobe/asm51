	.module main
	.globl	_putc, _hello
	.area	DSEG (DATA)
_count::	.ds	1
	.area	XSEG (XDATA)
_xbuf::	.ds	16
	.area	CSEG (CODE)
_main::	mov	dptr,#_hello
1$:	clr	a
	movc	a,@a+dptr
	jz	2$
	lcall	_putc
	inc	dptr
	sjmp	1$
2$:	mov	dptr,#_xbuf
	mov	a,#<_putc
	movx	@dptr,a
	mov	a,#>_putc
	inc	_count
	ret
