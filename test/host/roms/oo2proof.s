; oo2proof.s: the OO-2 proof machine's test ROM (machines/oo2-proof), milestones M1's, M2's and M3's done-checks.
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
;   7. and prints its banner and each result on COM1 (19,200 8-N-1, backplane.inc's SERSET);
;
; then M2's ("The order of work": interrupts and time):
;
;   8. puts the IRQ vector table at $00F840 (IVBASE; copied with the system area), enables COM1's
;      transmitter-empty interrupt, reads IRQWHO (the poll: ID 6) and takes the vectored IRQ through entry 6,
;   9. turns the timebase's tick interrupt on and takes it through entry $D,
;  10. counts 5 ms on the timebase (MS0, its latch of TBSUB in 0-10,227), and reads the clock's BUSY, SEC and the
;      random source's RNGST and RNGCNT,
;  11. sets EMUCTL's SYSRO and ABORT and, in emulation mode, stores into the system area: the bridge drops the
;      store and pulls ABORTB, the ABORT handler turns the guard off and returns, and the store runs again,
;  12. and prints a line for each;
;
; then M3's ("The order of work": DMA and storage), on the DMA controller's revision 4 and the SD card's revision 2:
;
;  13. copies 256 bytes from bank 1 into the RAM under the top megabyte ($F00000, DSPACE's RAM bit: /TOPRAM), reads
;      $F00000 as the CPU (the aperture: nothing yet), and copies them back (ASPACE's RAM bit), WIDE both ways,
;  14. copies flash page 3's first 256 bytes into RAM by DMA (ASPACE's FLASH, ADDR $030000), and compares them with
;      what slot 1 shows of page 3,
;  15. sends a line from flash page 3 to COM1 by a fly-by straight from the flash (ASPACE's FLASH, the serial card's
;      transmit stream on demand),
;  16. reads the SD card's ID, then, with a card in the slot, IDENTIFY's word-port flag, sector 1 through DATAW by
;      16-bit reads, and sector 2 by DMA with WIDE word grants, printing the text each sector begins with
;      (test_oo2_proof builds the card; with none, it says so),
;  17. and prints a line for each, then "ready".
;
; The image is the flash's first four pages (oo2proof.cfg): page 0 this code, pages 1 and 2 a line each, page 3
; M3's line for the flash's DMA and its fly-by.
;
; The equates are a port of oo-2's backplane/bios/backplane.inc (main 22ef0ca; M3's from main ee9ad0d), the OO-2's
; part, copied rather than included: ooe-6502 builds nothing from oo-2's files.

        .p816
        .smart  off

; --- from oo-2's backplane.inc (main 22ef0ca) --------------------------------------------------------------
IO_BASE         = $F80000
ROM_SLOT0       = $FC0000
ROM_SLOT1       = $FD0000
ROM_FIXED       = $FF0000
NB              = IO_BASE + $D000      ; $F8D000
NB_IVBASEL      = NB + $00
NB_IVBASEH      = NB + $01
NB_IRQWHO       = NB + $02
NB_EMUCTL       = NB + $03
NB_BOOTCTL      = NB + $04
NB_RTCCTL       = NB + $07
NB_ROMPG0       = NB + $0A
NB_ROMPG1       = NB + $0B
NB_SEC          = NB + $10
NB_RNGST        = NB + $19
NB_RNGCNT       = NB + $1A
NB_TBCTL        = NB + $28
NB_MS0          = NB + $29
NB_TBSUBL       = NB + $2D
NB_ID           = NB + $7F
NB_ID_V5        = $D5
NB_BOOT_SHADOW  = $01
NB_EMU_SYSRO    = $40
NB_EMU_ABORT    = $20
NB_RTC_BUSY     = $01
NB_TB_MSF       = $80
NB_TB_OVR       = $40
NB_TB_MSIE      = $20
BANK0_SYS       = $F800
SER             = IO_BASE + $6000      ; $F86000
COM1            = SER + $00
UART_THR        = 0
UART_DLL        = 0
UART_IER        = 1
UART_DLM        = 1
UART_IIR        = 2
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
UART_IER_THRE   = $02
UART_DIV19200   = 6
SER_DMASEL1     = SER + $20
DMA             = IO_BASE + $8000      ; $F88000
DMA_ADDR        = DMA + $00
DMA_ASPACE      = DMA + $03
DMA_COUNT       = DMA + $04
DMA_MODE        = DMA + $06
DMA_CTRL        = DMA + $07
DMA_DEST        = DMA + $08
DMA_DSPACE      = DMA + $0B
DMA_CARD        = DMA + $0C
DMA_STATUS      = DMA + $0D
DMA_CONTROL     = DMA + $7E
DMA_ID          = DMA + $7F
DMA_B0          = $00
DMA_B3          = $30
DMA_B4          = $40
DMA_SP_RAM      = $01
DMA_SP_FLASH    = $02
DMA_DEMAND_IN   = $01
DMA_DEMAND_OUT  = $05
DMA_M2M         = $0A
DMA_ENABLE      = $01
DMA_GO          = $03
DMA_ON          = $71
DMA_CH0         = $01
DMA_CH3         = $08
DMA_CH4         = $10
DMA_NONE        = $08
DMA_WIDE        = $10
DMA_MOD_SD      = $07
SD              = IO_BASE + $7000      ; $F87000
SD_CTRL         = SD + $00
SD_STATUS       = SD + $01
SD_CMD          = SD + $03
SD_UNIT         = SD + $04
SD_LBA          = SD + $06
SD_COUNT        = SD + $0A
SD_DATAW        = SD + $14
SD_ID           = SD + $7F
SD_BUSY         = $80
SD_READY        = $40
SD_PRESENT      = $20
SD_DATA_READY   = $08
SD_ERR          = $01
SD_CTRL_DMA     = $01
SD_READ         = $20
SD_IDENTIFY     = $EC
SD_IDENT_WORD   = $04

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

; Ours, not backplane.inc's: the TL16C552A's FCR bit 3, DMA mode 1 (TXRDY while the transmit FIFO has room), and the
; serial card's DMASEL source for COM1's transmitter (hw/design.md, "The serial card"), which M3's fly-by uses.
UART_FCR_DMA    = $08
SER_SRC_COM1_TX = 2
SER_MODULE      = $06

BANK0_VECTORS   = $00FFE0              ; native and emulation mode's vectors, 32 bytes
BANK0_ENTRY     = $00F800              ; the system area's entry code (SYSTEM below)
MARK            = $001000              ; a byte of bank 0 written under the shadow
MARK_VALUE      = $5A
IVBASE          = BANK0_SYS + $40      ; M2: the IRQ vector table, in the copied system area ($00F840)
GUARDED         = $00F900              ; M2: the store the system area's guard refuses once
GUARD_VALUE     = $A5
TB_COUNT        = 5                    ; M2: the milliseconds the timebase counts
TBSUB_TOP       = 10227                ; TBSUB's top, in native cycles since the tick
BUF_A           = $010000              ; M3: a 256-byte pattern in bank 1
BUF_B           = $010200              ; M3: 512 bytes in bank 1, each copy's or sector's destination
TOPRAM_BUF      = $F00000              ; M3: the RAM under the aperture, DMA's only
FLASH_PAGE3     = $030000              ; M3: flash page 3, as DMA's FLASH space addresses it
COPY_SIZE       = 256

; M3: channel 3 copies `count` bytes from `src` in `sspace` to `dst` in `dspace`, WIDE, memory to memory, and the
; CPU waits for its terminal count.
.macro COPY src, sspace, dst, dspace, count
                lda     #<(src)
                sta     f:DMA_ADDR + DMA_B3
                lda     #>(src)
                sta     f:DMA_ADDR + DMA_B3 + 1
                lda     #^(src)
                sta     f:DMA_ADDR + DMA_B3 + 2
                lda     #sspace
                sta     f:DMA_ASPACE + DMA_B3
                lda     #<(dst)
                sta     f:DMA_DEST + DMA_B3
                lda     #>(dst)
                sta     f:DMA_DEST + DMA_B3 + 1
                lda     #^(dst)
                sta     f:DMA_DEST + DMA_B3 + 2
                lda     #dspace
                sta     f:DMA_DSPACE + DMA_B3
                lda     #<(count)
                sta     f:DMA_COUNT + DMA_B3
                lda     #>(count)
                sta     f:DMA_COUNT + DMA_B3 + 1
                jsr     copy
.endmacro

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
irq_id: .res    1                      ; M2: the entry the last vectored IRQ took ($FF: none yet)
who:    .res    1                      ; M2: IRQWHO as read before it
t0:     .res    1                      ; M2: MS0 at the count's start
bad:    .res    1                      ; M2: a TBSUB out of range
aborts: .res    1                      ; M2: ABORTs taken
abort_pc: .res  2                      ; M2: the address the ABORT pushed
tmp:    .res    1                      ; M3: dma_wait's channels
cpu_saw: .res   1                      ; M3: the CPU's read of TOPRAM_BUF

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

        ; 8. The IRQ vector table at IVBASE, and COM1's transmitter-empty interrupt through it. The bridge
        ;    answers native mode's IRQ fetch with IVBASE + 4 x ID: entry 6 holds a JML to irq_serial.
        lda     #<IVBASE
        sta     f:NB_IVBASEL
        lda     #>IVBASE
        sta     f:NB_IVBASEH
        lda     #$FF
        sta     irq_id
@thre:  lda     f:COM1 + UART_LSR      ; the last line sent: the transmit FIFO empty
        and     #UART_LSR_THRE
        beq     @thre
        lda     #UART_IER_THRE         ; THR is empty: the card interrupts at once
        sta     f:COM1 + UART_IER
        lda     f:NB_IRQWHO            ; the poll as entry code would read it
        sta     who
        cli
        jsr     wait_irq
        sei
        PUTS    s_ivbase
        lda     f:NB_IVBASEH
        jsr     puthex
        lda     f:NB_IVBASEL
        jsr     puthex
        PUTS    s_who
        lda     who
        jsr     puthex
        PUTS    s_serial
        lda     irq_id
        jsr     puthex
        PUTS    s_eol

        ; 9. The timebase's tick, ID $D, through entry $D.
        lda     #$FF
        sta     irq_id
        lda     #NB_TB_MSF | NB_TB_OVR | NB_TB_MSIE ; the flags cleared, the interrupt on
        sta     f:NB_TBCTL
        cli
        jsr     wait_irq
        sei
        PUTS    s_tick
        lda     irq_id
        jsr     puthex
        PUTS    s_eol

        ; 10. 5 ms on the timebase, and TBSUB in range at each read; the clock and the random source.
        stz     bad
        lda     f:NB_MS0               ; latches MS1-MS3 and TBSUB
        sta     t0
@count: jsr     tbsub_check
        lda     f:NB_MS0
        sec
        sbc     t0
        cmp     #TB_COUNT
        bcc     @count
        jsr     tbsub_check
        PUTS    s_timebase
        lda     bad
        beq     :+
        PUTS    s_tbbad
:       PUTS    s_eol
@busy:  lda     f:NB_RTCCTL
        and     #NB_RTC_BUSY
        bne     @busy
        PUTS    s_rtc
        lda     f:NB_SEC               ; BCD: each digit 0-9, the tens 0-5
        cmp     #$60
        bcs     @secbad
        and     #$0F
        cmp     #10
        bcs     @secbad
        PUTS    s_bcd
        bra     @rng
@secbad: PUTS   s_notbcd
@rng:   PUTS    s_rng
        lda     f:NB_RNGST
        jsr     puthex
        PUTS    s_rngcnt
        lda     f:NB_RNGCNT
        jsr     puthex
        PUTS    s_eol

        ; 11. The system area's guard: SYSRO and ABORT, a store from emulation mode, ABORT, and the store again.
        stz     aborts
        lda     #0
        sta     f:GUARDED
        lda     #NB_EMU_SYSRO | NB_EMU_ABORT
        sta     f:NB_EMUCTL
        jsl     .loword(guard_test)    ; its copy in bank 0: emulation mode's interrupts return to bank 0
        PUTS    s_guard
        lda     abort_pc + 1
        jsr     puthex
        lda     abort_pc
        jsr     puthex
        lda     aborts
        cmp     #1
        bne     @gbad
        lda     abort_pc               ; the store's own address pushed
        cmp     #<guarded
        bne     @gbad
        lda     abort_pc + 1
        cmp     #>guarded
        bne     @gbad
        lda     f:GUARDED
        cmp     #GUARD_VALUE
        bne     @gbad
        PUTS    s_again
        bra     @done
@gbad:  PUTS    s_gbad
@done:  jsr     m3
        PUTS    s_ready
@idle:  bra     @idle

; M3: DMA revision 4 (the RAM under the top megabyte, the flash) and the SD card's word port.
m3:     lda     #DMA_ON                ; the master enable, no burst limit
        sta     f:DMA_CONTROL
        ; 13. 256 bytes into the RAM under $F00000 and back.
        ldx     #0
@fill:  txa
        eor     #$5A
        sta     f:BUF_A,x
        lda     #0
        sta     f:BUF_B,x
        inx
        bne     @fill
        COPY    BUF_A, 0, TOPRAM_BUF, DMA_SP_RAM, COPY_SIZE
        lda     f:TOPRAM_BUF           ; the CPU's read: the aperture's, not the RAM's
        sta     cpu_saw
        COPY    TOPRAM_BUF, DMA_SP_RAM, BUF_B, 0, COPY_SIZE
        PUTS    s_dma
        lda     f:DMA_ID
        jsr     puthex
        ldx     #0
@back:  lda     f:BUF_A,x
        cmp     f:BUF_B,x
        bne     @lost
        inx
        bne     @back
        PUTS    s_topram
        lda     cpu_saw
        cmp     #$FF
        bne     @seen
        PUTS    s_cpuff
        bra     @flash
@seen:  PUTS    s_cpusees
        bra     @flash
@lost:  PUTS    s_toplost

        ; 14. Flash page 3 by DMA, against what slot 1 shows of it.
@flash: COPY    FLASH_PAGE3, DMA_SP_FLASH, BUF_B, 0, COPY_SIZE
        lda     #3
        sta     f:NB_ROMPG1
        PUTS    s_flash
        PUTS    BUF_B                  ; the page's own line
        ldx     #0
@fcmp:  lda     f:BUF_B,x
        cmp     f:ROM_SLOT1,x
        bne     @fbad
        inx
        bne     @fcmp
        PUTS    s_slot1
        bra     @fly
@fbad:  PUTS    s_fbad

        ; 15. A line of page 3 to COM1 by a fly-by from the flash: COM1's transmit stream, on demand.
@fly:   lda     f:COM1 + UART_LSR      ; the lines before it sent first
        and     #UART_LSR_THRE
        beq     @fly
        lda     #UART_FCR_ON | UART_FCR_DMA
        sta     f:COM1 + UART_FCR
        lda     #SER_SRC_COM1_TX
        sta     f:SER_DMASEL1
        lda     #<FLY
        sta     f:DMA_ADDR + DMA_B4
        lda     #>FLY
        sta     f:DMA_ADDR + DMA_B4 + 1
        lda     #^FLY
        sta     f:DMA_ADDR + DMA_B4 + 2
        lda     #DMA_SP_FLASH
        sta     f:DMA_ASPACE + DMA_B4
        lda     #FLY_SIZE
        sta     f:DMA_COUNT + DMA_B4
        lda     #0
        sta     f:DMA_COUNT + DMA_B4 + 1
        lda     #SER_MODULE
        sta     f:DMA_CARD + DMA_B4
        lda     #DMA_DEMAND_OUT
        sta     f:DMA_MODE + DMA_B4
        lda     #DMA_ENABLE
        sta     f:DMA_CTRL + DMA_B4
        lda     #DMA_CH4
        jsr     dma_wait
        lda     #0
        sta     f:SER_DMASEL1
        lda     #UART_FCR_ON
        sta     f:COM1 + UART_FCR

        ; 16. The SD card: its ID; IDENTIFY's flag, sector 1 through DATAW, sector 2 by DMA with word grants.
        PUTS    s_sd
        lda     f:SD_ID
        jsr     puthex
        lda     f:SD_STATUS
        and     #SD_PRESENT
        bne     @ready
        PUTS    s_nocard
        rts
@ready: lda     f:SD_STATUS            ; started up: about 50 ms from power-on or the card put in
        and     #SD_READY
        beq     @ready
        lda     #SD_IDENTIFY
        sta     f:SD_CMD
        jsr     sd_words
        lda     f:BUF_B + 5            ; IDENTIFY's flags
        and     #SD_IDENT_WORD
        beq     @noword
        PUTS    s_word
        bra     @dataw
@noword: PUTS   s_noword
@dataw: lda     #1
        jsr     sd_sector
        jsr     sd_words
        PUTS    s_dataw
        PUTS    BUF_B
        PUTS    s_eol
        ldx     #0                     ; DMA's sector into a cleared buffer
        txa
@clear: sta     f:BUF_B,x
        sta     f:BUF_B + $100,x
        inx
        bne     @clear
        lda     #<BUF_B
        sta     f:DMA_ADDR + DMA_B0
        lda     #>BUF_B
        sta     f:DMA_ADDR + DMA_B0 + 1
        lda     #^BUF_B
        sta     f:DMA_ADDR + DMA_B0 + 2
        lda     #0
        sta     f:DMA_ASPACE + DMA_B0
        sta     f:DMA_COUNT + DMA_B0
        lda     #>512
        sta     f:DMA_COUNT + DMA_B0 + 1
        lda     #DMA_MOD_SD | DMA_WIDE
        sta     f:DMA_CARD + DMA_B0
        lda     #DMA_DEMAND_IN
        sta     f:DMA_MODE + DMA_B0
        lda     #DMA_ENABLE
        sta     f:DMA_CTRL + DMA_B0
        lda     #2
        jsr     sd_sector
        lda     #SD_CTRL_DMA           ; the card's /DREQ follows DATA
        sta     f:SD_CTRL
        lda     #DMA_CH0
        jsr     dma_wait
        lda     #0
        sta     f:SD_CTRL
        jsr     sd_idle
        PUTS    s_sddma
        PUTS    BUF_B
        PUTS    s_eol
        rts

; M3: channel 3's copy, its registers but CARD, MODE and CTRL written (COPY), then its terminal count waited for.
copy:   lda     #DMA_NONE | DMA_WIDE
        sta     f:DMA_CARD + DMA_B3
        lda     #DMA_M2M
        sta     f:DMA_MODE + DMA_B3
        lda     #DMA_GO
        sta     f:DMA_CTRL + DMA_B3
        lda     #DMA_CH3
; Wait for the terminal count of the channels in A, then clear it.
dma_wait:
        sta     tmp
@wait:  lda     f:DMA_STATUS
        and     tmp
        beq     @wait
        lda     tmp
        sta     f:DMA_STATUS
        rts

; M3: READ (or the command written after) one sector, unit 0, LBA A.
sd_sector:
        sta     f:SD_LBA
        lda     #0
        sta     f:SD_UNIT
        sta     f:SD_LBA + 1
        sta     f:SD_LBA + 2
        sta     f:SD_LBA + 3
        sta     f:SD_COUNT + 1
        lda     #1
        sta     f:SD_COUNT
        lda     #SD_READ
        sta     f:SD_CMD
        rts

; M3: the sector at DATA into BUF_B through DATAW, a 16-bit read a word; then the command done.
sd_words:
        lda     f:SD_STATUS
        and     #SD_DATA_READY | SD_ERR
        beq     sd_words
        rep     #$30
        .a16
        .i16
        ldx     #0
@word:  lda     f:SD_DATAW             ; $14 then $15: the even byte in the low half
        sta     f:BUF_B,x
        inx
        inx
        cpx     #512
        bne     @word
        sep     #$30
        .a8
        .i8
sd_idle:
        lda     f:SD_STATUS
        and     #SD_BUSY
        bne     sd_idle
        rts

; Wait for a vectored IRQ's handler to set irq_id, at most 65,536 tries.
wait_irq:
        ldx     #0
        ldy     #0
@wait:  lda     irq_id
        cmp     #$FF
        bne     @done
        dex
        bne     @wait
        dey
        bne     @wait
@done:  rts

; TBSUB, latched by the MS0 read before, in 0-10,227: else bad set.
tbsub_check:
        rep     #$20
        .a16
        lda     f:NB_TBSUBL
        cmp     #TBSUB_TOP + 1
        sep     #$20
        .a8
        bcc     :+
        inc     bad
:       rts

; The vectored IRQs' handlers, entered by a JML from IVBASE's table in native mode with 8-bit A and X (the
; ROM's), each recording its entry. COM1's: reading IIR clears the transmitter-empty interrupt, then IER off.
irq_serial:
        pha
        lda     f:COM1 + UART_IIR
        lda     #0
        sta     f:COM1 + UART_IER
        lda     #6
        sta     irq_id
        pla
        rti
; The tick's: MSF and OVR cleared, MSIE off.
irq_tick:
        pha
        lda     #NB_TB_MSF | NB_TB_OVR
        sta     f:NB_TBCTL
        lda     #$0D
        sta     irq_id
        pla
        rti
; Every other entry, the spurious one among them: nothing to clear.
irq_other:
        pha
        lda     #$0F
        sta     irq_id
        pla
        rti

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
banner:    .byte   $0D, $0A, "OO-2 proof ROM (ooe-6502, M3)", $0D, $0A, 0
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
s_ivbase:  .byte   "IVBASE ", 0
s_who:     .byte   "; IRQWHO ", 0
s_serial:  .byte   "; the serial IRQ took entry ", 0
s_tick:    .byte   "the tick's IRQ took entry ", 0
s_timebase: .byte  "timebase: 5 ms counted", 0
s_tbbad:   .byte   ", TBSUB OUT OF RANGE", 0
s_rtc:     .byte   "rtc: BUSY clear, ", 0
s_bcd:     .byte   "SEC in BCD", 0
s_notbcd:  .byte   "SEC NOT BCD", 0
s_rng:     .byte   "; rng: RNGST ", 0
s_rngcnt:  .byte   ", RNGCNT ", 0
s_guard:   .byte   "guard: ABORT from ", 0
s_again:   .byte   ", the store run again", $0D, $0A, 0
s_gbad:    .byte   ", guard BAD", $0D, $0A, 0
s_dma:     .byte   "dma ", 0
s_topram:  .byte   ": 256 bytes to the RAM under F00000 and back", 0
s_toplost: .byte   ": the RAM under F00000 LOST THEM", $0D, $0A, 0
s_cpuff:   .byte   "; the CPU reads FF there", $0D, $0A, 0
s_cpusees: .byte   "; the CPU SEES THEM", $0D, $0A, 0
s_flash:   .byte   "flash: ", 0
s_slot1:   .byte   ", as slot 1 shows it", $0D, $0A, 0
s_fbad:    .byte   ", NOT as slot 1 shows it", $0D, $0A, 0
s_sd:      .byte   "sd ", 0
s_nocard:  .byte   ": no card", $0D, $0A, 0
s_word:    .byte   ": IDENTIFY's word port", 0
s_noword:  .byte   ": IDENTIFY says NO WORD PORT", 0
s_dataw:   .byte   "; DATAW: ", 0
s_sddma:   .byte   "sd by DMA, WIDE: ", 0

; The system area's code, copied to BANK0_ENTRY ($00F800): the entry code, where every interrupt but those below
; returns at once; M2's guard test and its ABORT handler, which run in bank 0 because emulation mode's interrupts
; return to bank 0; and the IRQ vector table at IVBASE ($00F840).
        .segment "SYSTEM"
entry:  rti
; Called by JSL from native mode with EMUCTL's SYSRO and ABORT set: the store, in emulation mode, is refused and
; aborted; abort_e turns the guard off, and RTI runs the store again.
guard_test:
        sec
        xce                            ; emulation mode (PBR 0: this is bank 0's copy)
        lda     #GUARD_VALUE
guarded:
        sta     a:.loword(GUARDED)     ; refused once: ABORT
        clc
        xce                            ; native again
        rtl
; Emulation mode's ABORT: P, PCL and PCH on the stack above A.
abort_e:
        pha
        lda     #0
        sta     f:NB_EMUCTL            ; the guard off, so the store lands when it runs again
        tsx
        lda     $0103,x
        sta     abort_pc
        lda     $0104,x
        sta     abort_pc + 1
        inc     aborts
        pla
        rti
        .res    $40 - (* - entry), $FF ; the vector table at $F840, 64-byte aligned
ivtable:
        .repeat 16, n
        .if n = 6
        jml     irq_serial
        .elseif n = $D
        jml     irq_tick
        .else
        jml     irq_other
        .endif
        .endrepeat
SYSTEM_SIZE = * - entry

; Native mode's COP, BRK, ABORT, NMI and IRQ, then emulation mode's COP, ABORT, NMI, RESET and IRQ: bank 0
; addresses, read through the shadow at reset and from RAM once it is off.
        .segment "VECTORS"
        .word   $FFFF, $FFFF, .loword(BANK0_ENTRY), .loword(BANK0_ENTRY)
        .word   .loword(BANK0_ENTRY), .loword(BANK0_ENTRY), $FFFF, .loword(BANK0_ENTRY)
        .word   $FFFF, $FFFF, .loword(BANK0_ENTRY), $FFFF
        .word   .loword(abort_e), .loword(BANK0_ENTRY), .loword(reset), .loword(BANK0_ENTRY)

; The pages slot 0 shows: a line each.
        .segment "PAGE1"
        .byte   "page 1", 0
        .segment "PAGE2"
        .byte   "page 2", 0

; M3: page 3, read by DMA's FLASH space: its line, then the line its fly-by sends to COM1.
        .segment "PAGE3"
        .byte   "page 3 by DMA", 0
flyline: .byte  "page 3 to COM1 by a fly-by", $0D, $0A
FLY_SIZE = * - flyline
FLY      = FLASH_PAGE3 | .loword(flyline)  ; its flash offset: page 3, at its offset in the page
