; IRP and IRPC are Keil A51 directives ASEM-51 does not have; the image
; beside this file is written by hand from their definition, not by an
; assembler: REPT 2 -> 01 01, IRP over <2,3> -> 02 03, IRPC over 45 -> 04 05.
 ORG 0
 REPT 2
 DB 1
 ENDM
 IRP VALUE,<2,3>
 DB VALUE
 ENDM
 IRPC VALUE,45
 DB VALUE
 ENDM
 END
