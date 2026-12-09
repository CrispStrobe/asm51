; crt0.s + main.s + io.s as one absolute source, laid out where ld51
; places them with --code-loc 0x30 --data-loc 0x30
	.area	CODE (ABS)
s_SSEG	= 0x30
_count	= 0x31
_last	= 0x32
s_DSEG	= 0x31
l_DSEG	= 2
_xbuf	= 0
	.org	0
	ljmp	start
	.org	0x30
start:	mov	sp,#s_SSEG-1
	mov	r0,#s_DSEG
	mov	r7,#l_DSEG
1$:	mov	@r0,#0
	inc	r0
	djnz	r7,1$
	lcall	_main
	sjmp	.
_main:	mov	dptr,#_hello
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
_putc:	mov	_last,a
	inc	_count
	ret
_hello:	.ascii	"hello"
	.db	0
	.dw	_putc, _last
