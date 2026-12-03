; The rest of the sdas8051 subset scripts/sdas2ack.py accepts
; (I51-PLAN M5.1): global and local labels, .equ, .globl, data
; directives, bit notation, number forms and .org padding.

	.area CODE (ABS)
	.org 0x0000
	.globl entry
COUNT	= 5
LIMIT	== 0x40
	.equ PSW, 0xd0
ACC	= 0xe0
entry::
	ljmp main		; main is in another .org area: AJMP cannot reach it in ACK
	.org 0x0010
table:
	.db 1, 0x22, 0h33, 0b101, 017, 0o17, 0d9, 'A
	.byte 'h, 'i, 0
	.dw 0x1234, table
	.word main
	.ascii "ok"
	.asciz "z"
	.ds 3
main:
	mov r0, #COUNT
1$:	djnz r0, 1$
	mov a, #LIMIT
	setb PSW.3
	clr 0x21
	setb ACC.7
	mov dptr, #table
	acall sub		; same area: AJMP/ACALL work
	ajmp 2$
2$:	sjmp 2$
sub:
1$:	nop
	sjmp 3$
3$:	ret
	.org 0x0100
	ljmp entry
