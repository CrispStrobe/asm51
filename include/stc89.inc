; STC89C5x/STC89LE5x additional special function registers for asm51.
; Verified against: STC MCU "STC89Cxx series / STC89LExx series MCU Data
; Sheet" (English, stcmicro.com STC89C51RC-en.pdf, PDF dated 2016-09-27),
; section 5.1 "Special Function Registers" (address map and bit table).
; The standard 8051/8052 registers (incl. T2CON/RCAP2x/TL2/TH2) are built
; into asm51. Usable from both the ASM51 and sdas dialects.
; (The map in 5.1 misprints WDT_CONTR as "WDT_CONR"; the bit table and the
; example code use WDT_CONTR.)
; SPDX-License-Identifier: MIT
AUXR      DATA 08EH   ; auxiliary register
AUXR1     DATA 0A2H   ; data pointer select
SADDR     DATA 0A9H   ; serial slave address
IPH       DATA 0B7H   ; interrupt priority high
SADEN     DATA 0B9H   ; serial slave address mask
XICON     DATA 0C0H   ; external interrupt 2/3 control
T2MOD     DATA 0C9H   ; timer 2 mode
WDT_CONTR DATA 0E1H   ; watchdog control
ISP_DATA  DATA 0E2H   ; ISP/IAP data
ISP_ADDRH DATA 0E3H
ISP_ADDRL DATA 0E4H
ISP_CMD   DATA 0E5H
ISP_TRIG  DATA 0E6H
ISP_CONTR DATA 0E7H
P4        DATA 0E8H   ; port 4 (bit-addressable: P4.0 .. P4.3)
; XICON bits
IT2       BIT  0C0H
IE2       BIT  0C1H
EX2       BIT  0C2H
PX2       BIT  0C3H
IT3       BIT  0C4H
IE3       BIT  0C5H
EX3       BIT  0C6H
PX3       BIT  0C7H
