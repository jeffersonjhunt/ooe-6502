; mon.s: the test monitor, a few line commands over a terminal, for the emulator's suites.
;
; Our own program, written for the emulator's tests (test_rom_boot, test_app_tty, test_app_debug,
; test_eater, test_app_eater): it boots, prints a banner and a prompt, and reads lines, echoing each
; key. Assembled twice: for the Apple-1's 6821 (keyboard on port A, display on port B), and with
; -D ACIA for the 6551 on Ben Eater's board. Plain NMOS 6502 code, so it runs on either CPU.
;
;   M aaaa              show the byte at aaaa:  aaaa=xx
;   W aaaa xx xx ...    write bytes from aaaa on
;   G aaaa              call aaaa (JSR); an RTS comes back to the prompt
;
; Hex is upper or lower case; spaces between fields. Anything else answers '?'. The line is read into
; LINE ($0200), at most 126 keys; Backspace (or DEL) takes one back.

        .setcpu "6502"

CR      = $0D
BS      = $08
DEL     = $7F
LINE    = $0200                 ; the input line
MAXLEN  = 126

        .zeropage
ADDR:   .res 2                  ; the address a command works on
VALUE:  .res 2                  ; the last hex field read
DIGITS: .res 1                  ; how many hex digits it had

; --- the terminal --------------------------------------------------------------------------------------------

.ifdef ACIA
ACIA_DATA    = $5000
ACIA_STATUS  = $5001
ACIA_COMMAND = $5002
ACIA_CONTROL = $5003
RDRF         = $08              ; status: a byte has arrived

        .code
; IOINIT: a programmed reset, then 8 data bits, 1 stop bit, 19200 baud from the crystal; DTR on, the
; receive interrupt off, the transmitter on.
IOINIT: sta ACIA_STATUS
        lda #%00011111
        sta ACIA_CONTROL
        lda #%00001011
        sta ACIA_COMMAND
        rts

; GETCH: wait for a key; A = it, bit 7 clear.
GETCH:  lda ACIA_STATUS
        and #RDRF
        beq GETCH
        lda ACIA_DATA
        and #$7F
        rts

; PUTCH: send A. The W65C51N's transmitter-empty bit can't be trusted, so wait out a character time
; (about 520 us at 19200 baud and 1 MHz) after each byte instead. A and Y are kept.
PUTCH:  sta ACIA_DATA
        pha
        tya
        pha
        ldy #104                ; 104 x 5 cycles
@wait:  dey
        bne @wait
        pla
        tay
        pla
        rts
.else
KBD     = $D010                 ; the key, bit 7 set by the keyboard's wiring
KBDCR   = $D011                 ; bit 7: a key has been strobed in (cleared by reading KBD)
DSP     = $D012                 ; the display: bits 0-6 out, bit 7 in (busy)
DSPCR   = $D013

        .code
; IOINIT: after reset both control registers select the direction registers. Port B's bits 0-6 are
; outputs and bit 7 the display's busy input; port A stays all inputs. Then both control registers
; select the data registers, with the strobe on CA1/CB1's rising edge. Bit 7 of a control register is
; read-only: it is written set here on purpose, and must not raise a key.
IOINIT: lda #$7F
        sta DSP
        lda #%10000110
        sta KBDCR
        sta DSPCR
        rts

; GETCH: wait for a key; A = it, bit 7 clear.
GETCH:  lda KBDCR
        bpl GETCH
        lda KBD
        and #$7F
        rts

; PUTCH: show A once the display isn't busy. A is kept.
PUTCH:  bit DSP
        bmi PUTCH
        sta DSP
        rts
.endif

; --- the monitor ---------------------------------------------------------------------------------------------

START:  ldx #0
@ban:   lda BANNER,x
        beq PROMPT
        jsr PUTCH
        inx
        bne @ban

ERROR:  lda #'?'
        jsr PUTCH
        jsr NEWLN
PROMPT: lda #'#'
        jsr PUTCH
        jsr READLINE
        ldx #0
        jsr SKIPSP
        cmp #CR
        beq PROMPT              ; an empty line
        inx
        cmp #'M'
        beq CMD_M
        cmp #'W'
        beq CMD_W
        cmp #'G'
        beq CMD_G
        bne ERROR

; M aaaa
CMD_M:  jsr GETADDR
        bcs ERROR
        lda ADDR+1
        jsr PRHEX
        lda ADDR
        jsr PRHEX
        lda #'='
        jsr PUTCH
        ldy #0
        lda (ADDR),y
        jsr PRHEX
        jsr NEWLN
        jmp PROMPT

; W aaaa xx xx ...
CMD_W:  jsr GETADDR
        bcs ERROR
@byte:  jsr GETHEX
        bcs @end
        lda VALUE
        ldy #0
        sta (ADDR),y
        inc ADDR
        bne @byte
        inc ADDR+1
        bne @byte
@end:   jsr SKIPSP
        cmp #CR
        bne ERROR               ; something that isn't hex
        jmp PROMPT

; G aaaa
CMD_G:  jsr GETADDR
        bcs ERROR
        jsr @call
        jmp PROMPT
@call:  jmp (ADDR)

; GETADDR: a hex field into ADDR, the line's end after it. Carry set if there is none.
GETADDR:
        jsr GETHEX
        bcs @no
        lda VALUE
        sta ADDR
        lda VALUE+1
        sta ADDR+1
        clc
@no:    rts

; GETHEX: from LINE,X, past spaces: hex digits into VALUE (the last four count). Carry set if there
; were none. X is left on the first character after them.
GETHEX: lda #0
        sta VALUE
        sta VALUE+1
        sta DIGITS
        jsr SKIPSP
@digit: lda LINE,x
        eor #'0'                ; '0'-'9' -> 0-9
        cmp #10
        bcc @add
        lda LINE,x
        cmp #'A'
        bcc @done
        cmp #'F'+1
        bcs @done
        sbc #'A'-10-1           ; carry clear here: 'A'-'F' -> 10-15
@add:   ldy #4
@shift: asl VALUE
        rol VALUE+1
        dey
        bne @shift
        ora VALUE
        sta VALUE
        inc DIGITS
        inx
        bne @digit
@done:  lda DIGITS
        beq @none
        clc
        rts
@none:  sec
        rts

; SKIPSP: X past spaces in LINE; A = the character there.
SKIPSP: lda LINE,x
        cmp #' '
        bne @end
        inx
        bne SKIPSP
@end:   rts

; READLINE: keys into LINE, echoed, until CR (stored too). Lower case is raised.
READLINE:
        ldy #0
@key:   jsr GETCH
        cmp #CR
        beq @cr
        cmp #BS
        beq @back
        cmp #DEL
        beq @back
        cpy #MAXLEN
        bcs @key                ; full: only CR or Backspace now
        cmp #'a'
        bcc @keep
        cmp #'z'+1
        bcs @keep
        and #$DF
@keep:  sta LINE,y
        iny
        jsr PUTCH
        jmp @key
@back:  cpy #0
        beq @key
        dey
        lda #BS
        jsr PUTCH
        jmp @key
@cr:    sta LINE,y
        ; fall into NEWLN

; NEWLN: end the line on the terminal.
NEWLN:  lda #CR
        jmp PUTCH

; PRHEX: A as two hex digits.
PRHEX:  pha
        lsr a
        lsr a
        lsr a
        lsr a
        jsr @nib
        pla
        and #$0F
@nib:   cmp #10
        bcc @dig
        adc #'A'-10-'0'-1       ; carry set
@dig:   adc #'0'
        jmp PUTCH

        .rodata
.ifdef ACIA
BANNER: .byte "OOE TEST ROM (6551)", CR, 0
.else
BANNER: .byte "OOE TEST ROM (6821)", CR, 0
.endif

; --- reset and the vectors -----------------------------------------------------------------------------------

        .segment "ENTRY"
RESET:  cld
        ldx #$FF
        txs
        jsr IOINIT
        jmp START

NOINT:  rti

        .segment "VECTORS"
        .word NOINT, RESET, NOINT
