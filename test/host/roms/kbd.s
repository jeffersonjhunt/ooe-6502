; kbd.s: a PS/2 keyboard typed onto an HD44780 LCD, for the emulator's suites (test_eater, test_app_eater).
;
; Our own program, for machines/eater.machine: the keyboard's bytes (scan code set 2) on port A of the
; 6522, each announced on CA1; the LCD in 4-bit mode on port B (D4-D7 on PB0-3, RS PB4, R/W PB5, E PB6).
;
; The CA1 interrupt puts each byte into a 256-byte ring; the main loop decodes it. A make code prints its
; character (shifted while either Shift is held); F0 marks the next code a release, which matters only for
; the Shifts. Enter goes to the second line, Escape clears the display. The keymap is a US layout, written
; here from scan code set 2.

        .setcpu "6502"

LCD_RS = %00010000              ; PB4
LCD_RW = %00100000              ; PB5
LCD_E  = %01000000              ; PB6

KEYS     = $0200                ; the ring
SC_REL   = $F0                  ; the next code is a release
SC_LSH   = $12                  ; left Shift
SC_RSH   = $59                  ; right Shift
SC_ENTER = $5A
SC_ESC   = $76
CA1      = %00000010            ; IFR and IER's CA1 bit

        .zeropage
HEAD:   .res 1                  ; the interrupt writes here
TAIL:   .res 1                  ; the main loop reads here
SHIFT:  .res 1                  ; non-zero while a Shift is down
RELEASE: .res 1                 ; non-zero after F0

        .code
        .include "lcd.inc"

        .code
MAIN:   lda #0
        sta HEAD
        sta TAIL
        sta SHIFT
        sta RELEASE
        sta VIA_DDRA            ; port A: all inputs
        jsr LCDINIT
        lda #%00000001          ; CA1: the rising edge
        sta VIA_PCR
        lda #$80 | CA1          ; enable CA1's interrupt
        sta VIA_IER
        cli

@wait:  ldx TAIL
        cpx HEAD
        beq @wait
        lda KEYS,x
        inc TAIL
        jsr DECODE
        jmp @wait

; DECODE: one byte from the keyboard.
DECODE: cmp #SC_REL
        bne @notrel
        sta RELEASE
        rts
@notrel:
        ldx RELEASE
        beq @make
        ldx #0                  ; a release: only the Shifts' count
        stx RELEASE
        cmp #SC_LSH
        beq @up
        cmp #SC_RSH
        bne @none
@up:    stx SHIFT
@none:  rts
@make:  cmp #SC_LSH
        beq @down
        cmp #SC_RSH
        bne @key
@down:  sta SHIFT
        rts
@key:   cmp #SC_ENTER
        bne @notcr
        lda #$80 | $40          ; DDRAM address $40: the second line
        jmp LCDCMD
@notcr: cmp #SC_ESC
        bne @char
        lda #%00000001          ; clear
        jmp LCDCMD
@char:  cmp #KEYMAP_LEN
        bcs @none
        tax
        lda SHIFT
        bne @shifted
        lda PLAIN,x
        jmp @show
@shifted:
        lda SHIFTED,x
@show:  beq @none               ; a code with no character
        jmp LCDCHR

; IRQ: the keyboard's byte into the ring. Reading port A clears CA1's flag.
IRQ:    pha
        txa
        pha
        lda VIA_ORA
        ldx HEAD
        sta KEYS,x
        inc HEAD
        pla
        tax
        pla
        rti

        .rodata
KEYMAP_LEN = $60                ; no character has a code past $5F
PLAIN:
        .byte   $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $60, $00   ; $00-$0F
        .byte   $00, $00, $00, $00, $00, $71, $31, $00, $00, $00, $7A, $73, $61, $77, $32, $00   ; $10-$1F
        .byte   $00, $63, $78, $64, $65, $34, $33, $00, $00, $20, $76, $66, $74, $72, $35, $00   ; $20-$2F
        .byte   $00, $6E, $62, $68, $67, $79, $36, $00, $00, $00, $6D, $6A, $75, $37, $38, $00   ; $30-$3F
        .byte   $00, $2C, $6B, $69, $6F, $30, $39, $00, $00, $2E, $2F, $6C, $3B, $70, $2D, $00   ; $40-$4F
        .byte   $00, $00, $27, $00, $5B, $3D, $00, $00, $00, $00, $00, $5D, $00, $5C, $00, $00   ; $50-$5F
SHIFTED:
        .byte   $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $7E, $00   ; $00-$0F
        .byte   $00, $00, $00, $00, $00, $51, $21, $00, $00, $00, $5A, $53, $41, $57, $40, $00   ; $10-$1F
        .byte   $00, $43, $58, $44, $45, $24, $23, $00, $00, $20, $56, $46, $54, $52, $25, $00   ; $20-$2F
        .byte   $00, $4E, $42, $48, $47, $59, $5E, $00, $00, $00, $4D, $4A, $55, $26, $2A, $00   ; $30-$3F
        .byte   $00, $3C, $4B, $49, $4F, $29, $28, $00, $00, $3E, $3F, $4C, $3A, $50, $5F, $00   ; $40-$4F
        .byte   $00, $00, $22, $00, $7B, $2B, $00, $00, $00, $00, $00, $7D, $00, $7C, $00, $00   ; $50-$5F

        .segment "ENTRY"
RESET:  cld
        sei
        ldx #$FF
        txs
        jmp MAIN
NOINT:  rti

        .segment "VECTORS"
        .word NOINT, RESET, IRQ
