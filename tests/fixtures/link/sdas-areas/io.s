	.module io
	.globl	_count
	.area	DSEG (DATA)
_last:	.ds	1
	.area	CSEG (CODE)
_putc::	mov	_last,a
	inc	_count
	ret
	.area	CONST (CODE)
_hello::	.ascii	"hello"
	.db	0
	.dw	_putc, _last
