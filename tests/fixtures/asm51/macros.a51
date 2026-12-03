DELAY MACRO N
      LOCAL L1
      MOV R7,#N
L1:   DJNZ R7,L1
      ENDM
SETP  MACRO PORT,BITN
      SETB PORT&.&BITN
      ENDM
      ORG 0
START: DELAY 10
      DELAY 20
      SETP P1,3
      REPT 3
      NOP
      ENDM
LP?1: NOP
      JMP LP?1
      JMP $
      CALL LP?1
      SJMP START
      END
