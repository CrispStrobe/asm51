; STC15 series (STC15F2K60S2 / STC15W4K32S4 families) additional special
; function registers for asm51. Verified against the "Special Function
; Registers Address Map" (section 3.3.1) and "Special Function Registers
; Bits Description" (section 3.3.2) of:
;   - STC MCU "STC15 series MCU Data Sheet" (English, stcmicro.com
;     STC15F2K60S2-en.pdf, update date 2015/10/10), and
;   - STC MCU "STC15W4K32S4 series MCU Data Sheet" (English, stcmicro.com
;     STC15W4K32S4-en.pdf, PDF dated 2019-08-05).
; Not every part has every register (e.g. UART3/4, timers 3/4, the PWM and
; comparator registers are STC15W4K-only); check the datasheet of your
; exact part. The standard 8051 registers are built into asm51. The STC15
; has no 8052 timer 2 at 0C8H (P5 is there; timer 2 is T2H/T2L, controlled
; by AUXR), so do not use the built-in T2CON/RCAP2x/TL2/TH2 names.
; Second names given by the datasheet map for the same address are kept
; as aliases (AUXR1 = P_SW1, AUXR2 = INT_CLKO, PCON2 = CLK_DIV).
; SPDX-License-Identifier: MIT
S4CON     DATA 084H   ; UART4 control
S4BUF     DATA 085H   ; UART4 buffer
AUXR      DATA 08EH   ; auxiliary register (timer 0/1/2 clocking, UART1 baud source)
INT_CLKO  DATA 08FH   ; external interrupt enable / clock output
AUXR2     DATA 08FH   ; alias of INT_CLKO
P1M1      DATA 091H   ; port 1 mode
P1M0      DATA 092H
P0M1      DATA 093H
P0M0      DATA 094H
P2M1      DATA 095H
P2M0      DATA 096H
CLK_DIV   DATA 097H   ; clock divider / output pin select
PCON2     DATA 097H   ; alias of CLK_DIV
S2CON     DATA 09AH   ; UART2 control
S2BUF     DATA 09BH   ; UART2 buffer
P1ASF     DATA 09DH   ; P1 analog function select
BUS_SPEED DATA 0A1H
P_SW1     DATA 0A2H   ; peripheral pin switch 1
AUXR1     DATA 0A2H   ; alias of P_SW1
SADDR     DATA 0A9H   ; UART slave address
WKTCL     DATA 0AAH   ; power-down wake-up timer low (read: WKTCL_CNT)
WKTCH     DATA 0ABH   ; power-down wake-up timer high (read: WKTCH_CNT)
S3CON     DATA 0ACH   ; UART3 control
S3BUF     DATA 0ADH   ; UART3 buffer
IE2       DATA 0AFH   ; interrupt enable 2
P3M1      DATA 0B1H
P3M0      DATA 0B2H
P4M1      DATA 0B3H
P4M0      DATA 0B4H
IP2       DATA 0B5H
IP2H      DATA 0B6H
IPH       DATA 0B7H
SADEN     DATA 0B9H   ; UART slave address mask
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
P6M1      DATA 0CBH
P6M0      DATA 0CCH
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
CCON      DATA 0D8H   ; PCA control (bit-addressable)
CMOD      DATA 0D9H   ; PCA mode
CCAPM0    DATA 0DAH
CCAPM1    DATA 0DBH
CCAPM2    DATA 0DCH
P7M1      DATA 0E1H
P7M0      DATA 0E2H
CMPCR1    DATA 0E6H   ; comparator control 1 (STC15W4K)
CMPCR2    DATA 0E7H   ; comparator control 2 (STC15W4K)
P6        DATA 0E8H   ; port 6 (bit-addressable)
CL        DATA 0E9H   ; PCA counter low
CCAP0L    DATA 0EAH
CCAP1L    DATA 0EBH
CCAP2L    DATA 0ECH
PWMCFG    DATA 0F1H   ; enhanced PWM configuration (STC15W4K)
PCA_PWM0  DATA 0F2H
PCA_PWM1  DATA 0F3H
PCA_PWM2  DATA 0F4H
PWMCR     DATA 0F5H   ; enhanced PWM control (STC15W4K)
PWMIF     DATA 0F6H   ; enhanced PWM interrupt flags (STC15W4K)
PWMFDCR   DATA 0F7H   ; PWM fault detection control (STC15W4K)
P7        DATA 0F8H   ; port 7 (bit-addressable)
CH        DATA 0F9H   ; PCA counter high
CCAP0H    DATA 0FAH
CCAP1H    DATA 0FBH
CCAP2H    DATA 0FCH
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
CCF2      BIT  0DAH
CR        BIT  0DEH
CF        BIT  0DFH
