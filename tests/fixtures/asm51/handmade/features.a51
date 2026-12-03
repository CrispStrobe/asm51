; ASM51 dialect features; the image beside this file is written by hand
; from the instruction-set encodings and operator definitions.
$INCLUDE (stc89.inc)
$NOLIST
$LIST
COUNT   EQU 3
VAL     SET 1
VAL     SET VAL + 1
FLAG    BIT P1.4
BUF     DATA 30H
TABLE   CODE 100H
        DSEG AT 40H
VAR:    DS 2
VAR2:   DS 1
        CSEG AT 0
        USING 1
START:  MOV A,#HIGH 1234H          ; 74 12
        MOV A,#LOW (1234H)         ; 74 34
        DB 5 MOD 3, 1 SHL 4, 80H SHR 3, NOT 0FFFEH  ; 02 10 10 01
        DB 3 EQ 3, 3 NE 3, 2 LT 3, 3 LE 2, 4 GT 1, 1 GE 2 ; FF 00 FF 00 FF 00
        DB 0F0H AND 3CH, 0F0H OR 0FH, 0FFH XOR 0AAH ; 30 FF 55
        DB 'AB', "C", 1010B, 17O, 17Q, 99D, 0b11, 0x1F ; 41 42 43 0A 0F 0F 63 03 1F
        DW 'AB', TABLE, $                ; 41 42 01 00 00 1A
        SETB FLAG                  ; D2 94
        MOV BUF,VAR2               ; 85 42 30
        PUSH AR2                   ; C0 0A (bank 1)
        MOV P4,#0                  ; 75 E8 00  (STC89 P4)
IF COUNT GT 2
        DB VAL                     ; 02
ELSE
        DB 0EEH
ENDIF
IF COUNT LT 2
        DB 0EEH
ELSEIF COUNT EQ 3
        DB 33H
ELSE
        DB 0EEH
ENDIF
        JMP START                  ; 80 D2 (backward: SJMP)
        CALL FWD                   ; 12 00 31 (forward: LCALL)
FWD:    RET                        ; 22
        END
        DB 0EEH
