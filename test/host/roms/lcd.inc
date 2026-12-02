; lcd.inc: an HD44780 character LCD on a 6522, for the test ROMs (hello.s, kbd.s).
;
; Our own routines, written from the controller's datasheet behaviour: a write is latched on E's falling
; edge, a read is driven while E is high with R/W high, and the busy flag is bit 7 of a read with RS low.
; Two wirings, chosen when assembling:
;
;   -D LCD8          D0-D7 on port B; RS, R/W and E on port A (masks LCD_RS, LCD_RW, LCD_E)
;   (otherwise)      4-bit: D4-D7 on PB0-3; RS, R/W and E on port B too (masks LCD_RS, LCD_RW, LCD_E)
;
; The includer defines LCD_RS, LCD_RW and LCD_E. Every routine keeps A, X and Y.
;
;   LCDINIT   set the controller up: 2 lines, display on, cursor moving right, cleared
;   LCDCMD    A is an instruction      LCDCHR    A is a character

VIA_ORB  = $6000
VIA_ORA  = $6001
VIA_DDRB = $6002
VIA_DDRA = $6003
VIA_PCR  = $600C
VIA_IFR  = $600D
VIA_IER  = $600E

LCD_BUSY = $80

.ifdef LCD8
LCD_CTL  = LCD_RS | LCD_RW | LCD_E

LCDINIT:
        pha
        lda #$FF
        sta VIA_DDRB
        lda #LCD_CTL
        sta VIA_DDRA
        lda #%00111000          ; function set: 8 bits, 2 lines, 5x8
        jsr LCDCMD
        lda #%00001100          ; display on, no cursor
        jsr LCDCMD
        lda #%00000110          ; entry: move right, no shift
        jsr LCDCMD
        lda #%00000001          ; clear
        jsr LCDCMD
        pla
        rts

; LCDWAIT: read the busy flag until it is clear. Port B is the LCD's to drive meanwhile.
LCDWAIT:
        pha
        lda #0
        sta VIA_DDRB
@poll:  lda #LCD_RW
        sta VIA_ORA
        lda #LCD_RW | LCD_E
        sta VIA_ORA
        lda VIA_ORB
        pha
        lda #LCD_RW
        sta VIA_ORA
        pla
        and #LCD_BUSY
        bne @poll
        lda #$FF
        sta VIA_DDRB
        pla
        rts

LCDCMD: jsr LCDWAIT
        sta VIA_ORB
        pha
        lda #0
        sta VIA_ORA
        lda #LCD_E
        sta VIA_ORA
        lda #0
        sta VIA_ORA
        pla
        rts

LCDCHR: jsr LCDWAIT
        sta VIA_ORB
        pha
        lda #LCD_RS
        sta VIA_ORA
        lda #LCD_RS | LCD_E
        sta VIA_ORA
        lda #LCD_RS
        sta VIA_ORA
        pla
        rts

.else
LCD_CTL  = LCD_RS | LCD_RW | LCD_E
LCD_NIB  = $0F

        .zeropage
LCDTMP: .res 1                  ; the byte being sent
LCDFLG: .res 1                  ; 0 or LCD_RS: what it is

        .code
LCDINIT:
        pha
        lda #LCD_CTL | LCD_NIB
        sta VIA_DDRB
        ; From power-up the controller takes 8-bit transfers; a function set with only D4-D7 wired makes
        ; it a 4-bit one. Three "8-bit" sets first, so it is in a known state whatever it was in.
        lda #%0011
        jsr LCDNIB
        jsr LCDNIB
        jsr LCDNIB
        lda #%0010              ; function set: 4 bits
        jsr LCDNIB
        lda #%00101000          ; function set: 4 bits, 2 lines, 5x8
        jsr LCDCMD
        lda #%00001100          ; display on, no cursor
        jsr LCDCMD
        lda #%00000110          ; entry: move right, no shift
        jsr LCDCMD
        lda #%00000001          ; clear
        jsr LCDCMD
        pla
        rts

; LCDNIB: A's low four bits on D4-D7 as an instruction, one E pulse, then about 5 ms at 1 MHz: the busy
; flag can't be read until the controller is in 4-bit mode, so the setup waits out the longest instruction.
LCDNIB: pha
        txa
        pha
        tya
        pha
        tsx
        lda $0103,x             ; A as it came
        and #LCD_NIB
        sta VIA_ORB
        ora #LCD_E
        sta VIA_ORB
        and #LCD_NIB
        sta VIA_ORB
        ldy #4
@outer: ldx #0
@inner: dex
        bne @inner
        dey
        bne @outer
        pla
        tay
        pla
        tax
        pla
        rts

; LCDWAIT: read the busy flag (D7, on PB3 in the first nibble) until it is clear. Two E pulses a read,
; high nibble first; port B's data lines are the LCD's to drive meanwhile.
LCDWAIT:
        pha
        lda #LCD_CTL
        sta VIA_DDRB
@poll:  lda #LCD_RW
        sta VIA_ORB
        lda #LCD_RW | LCD_E
        sta VIA_ORB
        lda VIA_ORB             ; D7-D4
        pha
        lda #LCD_RW
        sta VIA_ORB
        lda #LCD_RW | LCD_E     ; D3-D0, not needed
        sta VIA_ORB
        lda #LCD_RW
        sta VIA_ORB
        pla
        and #LCD_BUSY >> 4
        bne @poll
        lda #LCD_CTL | LCD_NIB
        sta VIA_DDRB
        pla
        rts

LCDCMD: pha
        lda #0
        beq LCDSEND
LCDCHR: pha
        lda #LCD_RS
; LCDSEND: the byte on the stack, as LCDFLG says, high nibble first. Pulls it back before returning.
LCDSEND:
        sta LCDFLG
        pla
        jsr LCDWAIT
        sta LCDTMP
        pha
        lsr a
        lsr a
        lsr a
        lsr a
        jsr @half
        lda LCDTMP
        and #LCD_NIB
        jsr @half
        pla
        rts
@half:  ora LCDFLG
        sta VIA_ORB
        ora #LCD_E
        sta VIA_ORB
        eor #LCD_E
        sta VIA_ORB
        rts
.endif
