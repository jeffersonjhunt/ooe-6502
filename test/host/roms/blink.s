; blink.s: one lit bit walking up port B of the 6522, for the emulator's suites (test_eater).
;
; Our own program: port B all outputs, then $01, $02, ... $80, $01 again, as fast as the CPU goes. The
; suite listens to the port and checks the sequence.

        .setcpu "6502"

VIA_ORB  = $6000
VIA_DDRB = $6002

        .code
MAIN:   lda #$FF
        sta VIA_DDRB
@from1: lda #$01
@walk:  sta VIA_ORB
        asl a
        bne @walk
        beq @from1

        .segment "ENTRY"
RESET:  cld
        ldx #$FF
        txs
        jmp MAIN
NOINT:  rti

        .segment "VECTORS"
        .word NOINT, RESET, NOINT
