; oo2proof.s: the OO-2 proof machine's test ROM (machines/oo2-proof), milestone M1's done-check.
;
; Our own program, for the emulator's suites (test_oo2_proof), until the OO-2's own ROM exists (oo-2's
; hw/design.md, "The kit": ooe-6502 keeps a proof copy of oo-2.machine with a small test ROM of its own). It does
; what M1's "done" says (hw/design.md, "The order of work"), in the order "Boot" gives it:
;
;   1. comes out of reset in emulation mode through the boot shadow (bank 0's reads from flash page 0),
;   2. goes native and jumps long into ROM_FIXED, so it runs from its own addresses,
;   3. copies the vectors ($00FFE0-$00FFFF) and the system area's entry code ($00F800) into bank 0's RAM,
;      reading them by their ROM addresses and writing them by bank 0's,
;   4. turns the shadow off (BOOTCTL written 0), and from then on uses the stack in bank 0's RAM,
;   5. checks what it can see of that (the bridge's ID, BOOTCTL written 1 still 0, the vectors in RAM, a write
;      made under the shadow kept in RAM),
;   6. shows a slot's page: slot 0 at reset (page 1), then ROMPG0 set to 2,
;   7. and prints its banner and each result on COM1 (19,200 8-N-1, backplane.inc's SERSET), then "ready".
;
; The image is the flash's first three pages (oo2proof.cfg): page 0 this code, pages 1 and 2 a line each.
;
; The equates are a port of oo-2's backplane/bios/backplane.inc (main 22ef0ca), the OO-2's part, copied rather
; than included: ooe-6502 builds nothing from oo-2's files.

        .p816
        .smart  off

; --- from oo-2's backplane.inc (main 22ef0ca) --------------------------------------------------------------
IO_BASE         = $F80000
ROM_SLOT0       = $FC0000
ROM_FIXED       = $FF0000
NB              = IO_BASE + $D000      ; $F8D000
NB_BOOTCTL      = NB + $04
NB_ROMPG0       = NB + $0A
NB_ID           = NB + $7F
NB_ID_V5        = $D5
NB_BOOT_SHADOW  = $01
SER             = IO_BASE + $6000      ; $F86000
COM1            = SER + $00
UART_THR        = 0
UART_DLL        = 0
UART_IER        = 1
UART_DLM        = 1
UART_FCR        = 2
UART_LCR        = 3
UART_MCR        = 4
UART_LSR        = 5
UART_FCR_ON     = $01
UART_LCR_8N1    = $03
UART_LCR_DLAB   = $80
UART_MCR_DTR    = $01
UART_MCR_RTS    = $02
UART_MCR_OUT2   = $08
UART_LSR_THRE   = $20
UART_DIV19200   = 6

; COM1 as the ROM leaves it (backplane.inc's SERSET): 19,200 8-N-1, the FIFOs on, DTR, RTS and OUT2, no
; interrupts. Long stores, an 8-bit A: no RAM and no stack needed.
.macro SERSET
                lda     #UART_LCR_DLAB
                sta     f:COM1 + UART_LCR
                lda     #UART_DIV19200
                sta     f:COM1 + UART_DLL
                lda     #0
                sta     f:COM1 + UART_DLM
                sta     f:COM1 + UART_IER
                lda     #UART_LCR_8N1
                sta     f:COM1 + UART_LCR
                lda     #UART_FCR_ON
                sta     f:COM1 + UART_FCR
                lda     #UART_MCR_DTR | UART_MCR_RTS | UART_MCR_OUT2
                sta     f:COM1 + UART_MCR
.endmacro
; --- end of the port ---------------------------------------------------------------------------------------

BANK0_VECTORS   = $00FFE0              ; native and emulation mode's vectors, 32 bytes
BANK0_ENTRY     = $00F800              ; the system area's entry code (SYSTEM below)
MARK            = $001000              ; a byte of bank 0 written under the shadow
MARK_VALUE      = $5A

; Print the 0-ended string at the 24-bit address `addr`.
.macro PUTS addr
                lda     #<(addr)
                sta     ptr
                lda     #>(addr)
                sta     ptr + 1
                lda     #^(addr)
                sta     ptr + 2
                jsr     puts
.endmacro

        .zeropage
ptr:    .res    3                      ; puts's string, a long pointer
seen:   .res    1                      ; MARK as read under the shadow

        .code
        .a8
        .i8
; 1. The reset vector, read through the shadow, brings the CPU here in bank 0: page 0's bytes at this offset.
reset:  clc
        xce                            ; 2. native (M and X still 1: 8-bit)
        jml     native                 ;    and long, into ROM_FIXED

native: cld
        ; 3. The copy: the ROM's bytes by their ROM addresses, into bank 0's RAM by bank 0's.
        ldx     #31
@vec:   lda     f:ROM_FIXED + .loword(BANK0_VECTORS),x
        sta     f:BANK0_VECTORS,x
        dex
        bpl     @vec
        ldx     #SYSTEM_SIZE - 1
@sys:   lda     f:ROM_FIXED + .loword(BANK0_ENTRY),x
        sta     f:BANK0_ENTRY,x
        dex
        bpl     @sys
        lda     #MARK_VALUE            ; a write under the shadow goes to RAM...
        sta     f:MARK
        lda     f:MARK                 ; ...while a read still comes from the ROM
        tay
        ; 4. The shadow off: bank 0 is RAM from the next cycle, and the stack with it.
        lda     #0
        sta     f:NB_BOOTCTL
        sty     seen                   ; (direct page: bank 0's RAM now)
        rep     #$10
        .i16
        ldx     #$01FF
        txs
        sep     #$10
        .i8

        SERSET
        PUTS    banner

        ; 5. What the bridge shows.
        PUTS    s_bridge
        lda     f:NB_ID
        jsr     puthex
        lda     f:NB_ID
        cmp     #NB_ID_V5
        beq     :+
        PUTS    s_bad
:       lda     #NB_BOOT_SHADOW        ; a 1 is ignored: only a reset turns the shadow on
        sta     f:NB_BOOTCTL
        lda     f:NB_BOOTCTL
        bne     @stuck
        PUTS    s_off
        bra     @vectors
@stuck: PUTS    s_stuck
@vectors:
        ldx     #31
@cmp:   lda     f:BANK0_VECTORS,x
        cmp     f:ROM_FIXED + .loword(BANK0_VECTORS),x
        bne     @vbad
        dex
        bpl     @cmp
        lda     f:BANK0_ENTRY          ; the entry code too
        cmp     f:ROM_FIXED + .loword(BANK0_ENTRY)
        bne     @vbad
        PUTS    s_vectors
        bra     @mark
@vbad:  PUTS    s_vbad
@mark:  lda     f:MARK
        cmp     #MARK_VALUE
        bne     @mbad
        lda     seen                   ; and the shadow had shown the ROM's byte there
        cmp     f:ROM_FIXED + .loword(MARK)
        bne     @mbad
        PUTS    s_mark
        bra     @slots
@mbad:  PUTS    s_mbad

        ; 6. A slot's page: slot 0 shows page 1 from reset, then page 2.
@slots: PUTS    s_slot
        PUTS    ROM_SLOT0
        PUTS    s_eol
        lda     #2
        sta     f:NB_ROMPG0
        PUTS    s_slot
        PUTS    ROM_SLOT0
        PUTS    s_eol

        PUTS    s_ready
@idle:  bra     @idle

; Print the 0-ended string at [ptr] (at most 255 bytes).
puts:   ldy     #0
@next:  lda     [ptr],y
        beq     @done
        jsr     putc
        iny
        bne     @next
@done:  rts

; A as two hex digits.
puthex: pha
        lsr     a
        lsr     a
        lsr     a
        lsr     a
        jsr     @digit
        pla
        and     #$0F
@digit: cmp     #10
        bcc     :+
        adc     #'A' - 10 - 1          ; carry set: A-F
        bra     putc
:       adc     #'0'
; A on COM1, once its transmitter is empty.
putc:   pha
@wait:  lda     f:COM1 + UART_LSR
        and     #UART_LSR_THRE
        beq     @wait
        pla
        sta     f:COM1 + UART_THR
        rts

        .rodata
banner:    .byte   $0D, $0A, "OO-2 proof ROM (ooe-6502, M1)", $0D, $0A, 0
s_bridge:  .byte   "bridge ", 0
s_bad:     .byte   " (not D5)", 0
s_off:     .byte   ": shadow off", 0
s_stuck:   .byte   ": shadow STUCK", 0
s_vectors: .byte   ", vectors in RAM", 0
s_vbad:    .byte   ", vectors BAD", 0
s_mark:    .byte   ", bank 0 written under the shadow", $0D, $0A, 0
s_mbad:    .byte   ", bank 0 write LOST", $0D, $0A, 0
s_slot:    .byte   "slot 0: ", 0
s_eol:     .byte   $0D, $0A, 0
s_ready:   .byte   "ready", $0D, $0A, 0

; The system area's entry code, copied to BANK0_ENTRY: every interrupt returns at once (the ROM keeps I set).
        .segment "SYSTEM"
entry:  rti
SYSTEM_SIZE = * - entry

; Native mode's COP, BRK, ABORT, NMI and IRQ, then emulation mode's COP, ABORT, NMI, RESET and IRQ: bank 0
; addresses, read through the shadow at reset and from RAM once it is off.
        .segment "VECTORS"
        .word   $FFFF, $FFFF, .loword(BANK0_ENTRY), .loword(BANK0_ENTRY)
        .word   .loword(BANK0_ENTRY), .loword(BANK0_ENTRY), $FFFF, .loword(BANK0_ENTRY)
        .word   $FFFF, $FFFF, .loword(BANK0_ENTRY), $FFFF
        .word   .loword(BANK0_ENTRY), .loword(BANK0_ENTRY), .loword(reset), .loword(BANK0_ENTRY)

; The pages slot 0 shows: a line each.
        .segment "PAGE1"
        .byte   "page 1", 0
        .segment "PAGE2"
        .byte   "page 2", 0
