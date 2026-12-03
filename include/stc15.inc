; STC15 series (STC15F2K60S2 / STC15W4K family) additional special function
; registers for asm51. Written from the register summary in the public STC15
; series datasheet; the standard 8051 registers are built into asm51.
; Not every part has every register; check the datasheet of your exact
; part. The STC15 has no 8052 timer 2 at 0C8H (P5 is there; timer 2 is
; T2H/T2L, controlled by AUXR).
; SPDX-License-Identifier: MIT
S4CON     DATA 084H   ; UART4 control
S4BUF     DATA 085H   ; UART4 buffer
AUXR      DATA 08EH   ; auxiliary register (timer 0/1/2 clocking, UART1 baud source)
INT_CLKO  DATA 08FH   ; external interrupt enable / clock output
P1M1      DATA 091H   ; port 1 mode
P1M0      DATA 092H
P0M1      DATA 093H
P0M0      DATA 094H
P2M1      DATA 095H
P2M0      DATA 096H
CLK_DIV   DATA 097H   ; clock divider / output pin select
S2CON     DATA 09AH   ; UART2 control
S2BUF     DATA 09BH   ; UART2 buffer
P1ASF     DATA 09DH   ; P1 analog function select
P_SW1     DATA 0A2H   ; peripheral pin switch 1 (AUXR1)
IE2       DATA 0AFH   ; interrupt enable 2
S3CON     DATA 0ACH   ; UART3 control
S3BUF     DATA 0ADH   ; UART3 buffer
P3M1      DATA 0B1H
P3M0      DATA 0B2H
P4M1      DATA 0B3H
P4M0      DATA 0B4H
IP2       DATA 0B5H
P_SW2     DATA 0BAH   ; peripheral pin switch 2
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
T4T3M     DATA 0D1H   ; timer 3/4 mode
T4H       DATA 0D2H
T4L       DATA 0D3H
T3H       DATA 0D4H
T3L       DATA 0D5H
T2H       DATA 0D6H
T2L       DATA 0D7H
CCON      DATA 0D8H   ; PCA control
CMOD      DATA 0D9H   ; PCA mode
CCAPM0    DATA 0DAH
CCAPM1    DATA 0DBH
CCAPM2    DATA 0DCH
P6        DATA 0E8H   ; port 6 (bit-addressable)
CL        DATA 0E9H   ; PCA counter low
CCAP0L    DATA 0EAH
CCAP1L    DATA 0EBH
CCAP2L    DATA 0ECH
PCA_PWM0  DATA 0F2H
PCA_PWM1  DATA 0F3H
PCA_PWM2  DATA 0F4H
P7        DATA 0F8H   ; port 7 (bit-addressable)
CH        DATA 0F9H   ; PCA counter high
CCAP0H    DATA 0FAH
CCAP1H    DATA 0FBH
CCAP2H    DATA 0FCH
; CCON bits
CCF0      BIT  0D8H
CCF1      BIT  0D9H
CCF2      BIT  0DAH
CR        BIT  0DEH
CF        BIT  0DFH
