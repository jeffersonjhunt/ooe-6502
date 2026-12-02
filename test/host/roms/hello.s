; hello.s: two lines of text on an HD44780 LCD, for the emulator's suites (test_eater).
;
; Our own program. Assembled for three wirings (lcd.inc): -D LCD8 for machines/eater-lcd8.machine (D0-D7
; on port B, RS/RW/E on PA5-7), and 4-bit with RS/RW/E on PB5-7 (a wiring test_eater describes inline).
; Every instruction and character waits for the busy flag, read back through port B, so the reads of the
; LCD through the 6522 are exercised as well as the writes.

        .setcpu "6502"

.ifdef LCD8
LCD_RS = %00100000              ; PA5
LCD_RW = %01000000              ; PA6
LCD_E  = %10000000              ; PA7
.else
LCD_RS = %00100000              ; PB5
LCD_RW = %01000000              ; PB6
LCD_E  = %10000000              ; PB7
.endif

        .code
        .include "lcd.inc"

        .code
MAIN:   jsr LCDINIT
        ldx #0
@one:   lda LINE1,x
        beq @two
        jsr LCDCHR
        inx
        bne @one
@two:   lda #$80 | $40          ; DDRAM address $40: the second line
        jsr LCDCMD
        ldx #0
@more:  lda LINE2,x
        beq @done
        jsr LCDCHR
        inx
        bne @more
@done:  jmp @done

        .rodata
LINE1:  .byte "OOE TEST ROM", 0
.ifdef LCD8
LINE2:  .byte "8-bit, busy read", 0
.else
LINE2:  .byte "4-bit, busy read", 0
.endif

        .segment "ENTRY"
RESET:  cld
        ldx #$FF
        txs
        jmp MAIN
NOINT:  rti

        .segment "VECTORS"
        .word NOINT, RESET, NOINT
