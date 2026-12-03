; STC12C5Axx (STC12C5A60S2 family) additional special function registers
; for asm51. Verified against: STC MCU "STC12C5A60S2 series MCU /
; STC12LE5A60S2 series MCU Data Sheet" (English, update date 2011-7-15),
; section 3.3.1 "Special Function Registers Address Map" and section 3.3.2
; "Special Function Registers Bits Description". The standard 8051
; registers are built into asm51. This family has no 8052 timer 2: P5 is
; at 0C8H, so do not use the built-in T2CON/RCAP2x/TL2/TH2 names.
; SPDX-License-Identifier: MIT
AUXR      DATA 08EH   ; auxiliary register
WAKE_CLKO DATA 08FH   ; power-down wake-up / clock output
P1M1      DATA 091H   ; port 1 mode
P1M0      DATA 092H
P0M1      DATA 093H
P0M0      DATA 094H
P2M1      DATA 095H
P2M0      DATA 096H
CLK_DIV   DATA 097H   ; clock divider
S2CON     DATA 09AH   ; UART2 control
S2BUF     DATA 09BH   ; UART2 buffer (S2SBUF in the bit table)
BRT       DATA 09CH   ; dedicated baud-rate timer
P1ASF     DATA 09DH   ; P1 analog function select
BUS_SPEED DATA 0A1H
AUXR1     DATA 0A2H
SADDR     DATA 0A9H   ; UART slave address
IE2       DATA 0AFH   ; interrupt enable 2
P3M1      DATA 0B1H
P3M0      DATA 0B2H
P4M1      DATA 0B3H
P4M0      DATA 0B4H
IP2       DATA 0B5H
IP2H      DATA 0B6H
IPH       DATA 0B7H
SADEN     DATA 0B9H   ; UART slave address mask
P4SW      DATA 0BBH   ; port 4 switch
ADC_CONTR DATA 0BCH   ; ADC control
ADC_RES   DATA 0BDH
ADC_RESL  DATA 0BEH
P4        DATA 0C0H   ; port 4 (bit-addressable)
WDT_CONTR DATA 0C1H
IAP_DATA  DATA 0C2H
IAP_ADDRH DATA 0C3H
IAP_ADDRL DATA 0C4H
IAP_CMD   DATA 0C5H
IAP_TRIG  DATA 0C6H
IAP_CONTR DATA 0C7H
P5        DATA 0C8H   ; port 5 (bit-addressable)
P5M1      DATA 0C9H
P5M0      DATA 0CAH
SPSTAT    DATA 0CDH   ; SPI status
SPCTL     DATA 0CEH   ; SPI control
SPDAT     DATA 0CFH   ; SPI data
CCON      DATA 0D8H   ; PCA control (bit-addressable)
CMOD      DATA 0D9H   ; PCA mode
CCAPM0    DATA 0DAH
CCAPM1    DATA 0DBH
CL        DATA 0E9H   ; PCA counter low
CCAP0L    DATA 0EAH
CCAP1L    DATA 0EBH
PCA_PWM0  DATA 0F2H
PCA_PWM1  DATA 0F3H
CH        DATA 0F9H   ; PCA counter high
CCAP0H    DATA 0FAH
CCAP1H    DATA 0FBH
; IE bits replacing 8052 ET2 (0ADH) and the reserved 0AEH
EADC      BIT  0ADH
ELVD      BIT  0AEH
; IP bits
PADC      BIT  0BDH
PLVD      BIT  0BEH
PPCA      BIT  0BFH
; CCON bits
CCF0      BIT  0D8H
CCF1      BIT  0D9H
CR        BIT  0DEH
CF        BIT  0DFH
