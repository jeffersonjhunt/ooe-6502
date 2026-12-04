; oo2proof.s: the OO-2 proof machine's test ROM (machines/oo2-proof), milestones M1's to M5's done-checks.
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
;      $F00000 as the CPU (the video card's aperture since M4, not that RAM), and copies them back (ASPACE's RAM
;      bit), WIDE both ways,
;  14. copies flash page 3's first 256 bytes into RAM by DMA (ASPACE's FLASH, ADDR $030000), and compares them with
;      what slot 1 shows of page 3,
;  15. sends a line from flash page 3 to COM1 by a fly-by straight from the flash (ASPACE's FLASH, the serial card's
;      transmit stream on demand),
;  16. reads the SD card's ID, then, with a card in the slot, IDENTIFY's word-port flag, sector 1 through DATAW by
;      16-bit reads, and sector 2 by DMA with WIDE word grants, printing the text each sector begins with
;      (test_oo2_proof builds the card; with none, it says so),
;  17. and prints a line for each;
;
; then M4's ("The order of work": the video card on the device protocol):
;
;  18. finds the video card by its ID ($93) and DP_MAGIC ("DP"), probing the modules, and waits for READY,
;  19. allocates a palette (a mappable RGB444 surface 256 x 1) and writes its first colours through the aperture
;      (MEM_HOST's address), a font (a plain handle) filled by MEM_WRITE and DMA channel 1 from flash page 3, a
;      text layer's cells (mappable) with the banner in its top row, and a 640 x 480 I8 surface,
;  20. fills a band of the surface (FILL), draws the banner in it with the font (DRAWTEXT), and copies a 16 x 16
;      image from flash page 3 into it by RECT_WRITE and DMA,
;  21. shows them: PAL, layer 0 the surface (bitmap 640), layer 1 the text over it, the display on,
;  22. reads three of the surface's pixels back through the aperture (the band, the image and the banner's ink),
;  23. takes the vertical blank's interrupt through entry 9,
;  24. and prints a line for each;
;
; then M5's ("The order of work": input and the panel), on the USB card's revision 2 and the Console card's
; revision 2, each line on COM1 and in the text layer's rows 2 and 3 too (putc's mirror):
;
;  25. finds the USB card by its ID ($B2), probing the modules, and reads DEVICES, PADS, pad 0's 16 bits (its low
;      byte latching the high) and ISR (the pads' plugging and change, which it clears),
;  26. finds the Console card by its ID ($E2) and reads its 24 switches (SWR),
;  26a. finds the sound card by its ID ($A3) and DP_MAGIC ("DP"), and prints its class and device (oo-2's order of
;      work, item 7: the sound card on the device protocol; on COM1 alone),
;  26b. loads the splash's sound as the OO-2's ROM does (oo-2's hw/design.md, "The splash's sound", the owner's
;      option A): READY waited for, BOOT_LOAD with a handle and the object's length, the object (tools/mkbootsound.py's,
;      at flash page 9 here as in the OO-2's layout) by DMA channel 2 straight from the flash (ASPACE's FLASH, WIDE;
;      two runs, as a channel's COUNT is 64 KB at most), its XFERDONE, then BOOTSOUND with the handle, and prints
;      the three statuses (the card plays it on its own clock, about 2.4 s of sound),
;  27. prints "ready", then idles, watching a byte of RAM (POKE): a byte the Console card deposits there while it
;      runs (test_oo2_proof's DEP by the external grant) is printed, and the byte cleared.
;
; Commands go into the card's ring one at a time, each one's REPLY waited for (dp_call); the ROM sends far less
; than the ring holds, but dp_send wraps as the protocol says all the same.
;
; The image is the flash's first eleven pages (oo2proof.cfg): page 0 this code, pages 1 and 2 a line each, page 3
; M3's line for the flash's DMA and its fly-by, and M4's font and image; pages 4-8 erased; pages 9-10 the boot
; sound's object (bootsound.bin, made by tools/mkbootsound.py when the ROM is built: the Makefile).
;
; The equates are a port of oo-2's backplane/bios/backplane.inc (main 22ef0ca; M3's from main ee9ad0d, M4's from
; main c4a231a, M5's from main 44efe0c), the OO-2's part, copied rather than included: ooe-6502 builds nothing from
; oo-2's files.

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
DMA_B1          = $10
DMA_B2          = $20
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
DMA_CH1         = $02
DMA_CH2         = $04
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
; M4 (main c4a231a): the device protocol and the video card
VIDEO_APERTURE  = $F00000
DP_MAGIC        = $080
DP_CLASS        = $083
DP_DEVICE       = $086
DP_CTRL         = $0A0
DP_STATUS       = $0A1
DP_CMDHEAD      = $0B0
DP_EVTHEAD      = $0B4
DP_EVTTAIL      = $0B6
DP_CMDRING      = $400
DP_CMD_SIZE     = $400
DP_EVTRING      = $800
DP_EVT_SIZE     = $800
DP_CTRL_DRQ     = $01
DP_ST_READY     = $01
DP_ER_STATUS    = 3
DP_ER_DATA      = 8
DP_WRAP         = $FF
DP_MEM_ALLOC    = $10
DP_MEM_WRITE    = $13
DP_MEM_HOST     = $17
DP_MA_CLEAR     = $01
DP_MA_MAPPABLE  = $02
DP_EV_REPLY     = $01
DP_EV_XFERDONE  = $10
VIDEO           = IO_BASE + $9000      ; $F89000
VIDEO_CTRL      = VIDEO + $00
VIDEO_IEN       = VIDEO + $04
VIDEO_ISR       = VIDEO + $05
VIDEO_PAL       = VIDEO + $0A
VIDEO_L0_CONFIG = VIDEO + $10
VIDEO_L0_MAP    = VIDEO + $11
VIDEO_L1_CONFIG = VIDEO + $20
VIDEO_L1_MAP    = VIDEO + $21
VIDEO_L1_TILE   = VIDEO + $23
VIDEO_ID        = VIDEO + $7F
VIDEO_ID_V3     = $93
VIDEO_TEXT80    = $00
VIDEO_BITMAP640 = $06
VIDEO_IRQ_VBLANK = $01
VIDEO_IRQ_ALL   = $07
VIDEO_FMT_I8    = 3
VIDEO_FMT_RGB444 = 4
VIDEO_SURF_ALLOC = $20
VIDEO_RECT_WRITE = $30
VIDEO_FILL      = $40
VIDEO_DRAWTEXT  = $44
VIDEO_TX_TRANSP = $01
; M5 (main 44efe0c): the USB card and the Console card
USB             = IO_BASE + $B000      ; $F8B000
USB_ISR         = USB + $31
USB_DEVICES     = USB + $32
USB_PAD0        = USB + $40
USB_PADS        = USB + $48
USB_ID_V2       = $B2
CONSOLE         = IO_BASE + $E000      ; $F8E000
CONSOLE_SWR     = CONSOLE + $00
CONSOLE_ID_V2   = $E2
SOUND_ID_V3     = $A3                  ; the sound card on the device protocol (oo-2's item 7)
SOUND           = IO_BASE + $A000      ; $F8A000: where the machine puts it (module $A)
SOUND_MODULE    = $0A
SOUND_BOOTSOUND = $62                  ; +0-1 the boot sound's handle (ooe-6502's, raised as an open point in oo-2)
SOUND_BOOT_LOAD = $63                  ; +0-1 a handle, +2-5 the object's length; a transfer opens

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
EVBUF           = $000400              ; M4: the last event read from the video card's ring, header and payload
VIDEO_MODULE    = 9                    ; M4: where the machine puts the video card (the probe checks)
FONT_FLASH      = FLASH_PAGE3 + $1000  ; M4: the font, 256 glyphs of 16 bytes, as DMA's FLASH space addresses it
IMAGE_FLASH     = FLASH_PAGE3 + $2000  ; M4: a 16 x 16 I8 image
FLASH_PAGE9     = $090000              ; 26b: the boot sound's object, as DMA's FLASH space addresses it
H_BOOT          = 1                    ; 26b: its handle, the ROM's choice
.define TITLE   "OO-2 proof ROM (ooe-6502, M5)"

; M4: handles, the ROM's choice
H_PAL           = 1                    ; the palette: RGB444, 256 x 1, mappable
H_FONT          = 2                    ; the font: 4,096 bytes, plain
H_TEXT          = 3                    ; the text layer's cells: 80 x 30 x 2, mappable
H_SURF          = 4                    ; a 640 x 480 I8 surface, mappable
BAND_Y          = 32                   ; FILL's band: rows 32-63 in colour 2
TEXT_X          = 8                    ; DRAWTEXT's banner, at (8, 40)
TEXT_Y          = 40
IMAGE_X         = 608                  ; RECT_WRITE's image, at (608, 40)
IMAGE_Y         = 40
TEXT_ROW        = 80 * 2               ; M5: a row of the text layer's cells, a character and its attribute each
POKE            = $002000              ; M5: the byte the idle loop watches for the Console card's DEP

; M4: a command record for the video card's ring: op, LEN (the arguments' bytes), tag, flags, then the arguments.
.macro CMD op, tag, len
                .byte   op, len, tag, 0
.endmacro

; M4: send the record at `rec` and wait for its REPLY: A its status ($FF: no reply).
.macro CALL rec
                lda     #<(rec)
                sta     cptr
                lda     #>(rec)
                sta     cptr + 1
                lda     #^(rec)
                sta     cptr + 2
                jsr     dp_call
.endmacro

; 26b: the same for the sound card (snd_call).
.macro SCALL rec
                lda     #<(rec)
                sta     cptr
                lda     #>(rec)
                sta     cptr + 1
                lda     #^(rec)
                sta     cptr + 2
                jsr     snd_call
.endmacro

; 26b: channel 2 feeds the sound card's open transfer `count` bytes (1-65,536) from the flash at `src` (a flash
; offset), WIDE, on the card's demand; the CPU waits for its terminal count.
.macro SDMA src, count
                lda     #<(src)
                sta     f:DMA_ADDR + DMA_B2
                lda     #>(src)
                sta     f:DMA_ADDR + DMA_B2 + 1
                lda     #^(src)
                sta     f:DMA_ADDR + DMA_B2 + 2
                lda     #DMA_SP_FLASH
                sta     f:DMA_ASPACE + DMA_B2
                lda     #<(count)
                sta     f:DMA_COUNT + DMA_B2
                lda     #>(count)
                sta     f:DMA_COUNT + DMA_B2 + 1
                lda     #SOUND_MODULE | DMA_WIDE
                sta     f:DMA_CARD + DMA_B2
                lda     #DMA_DEMAND_OUT
                sta     f:DMA_MODE + DMA_B2
                lda     #DMA_ENABLE
                sta     f:DMA_CTRL + DMA_B2
                lda     #DMA_CH2
                jsr     dma_wait
.endmacro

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

; M5: putc's mirror at the start of the text layer's row `row` (tptr + row x TEXT_ROW).
.macro TROW row
                rep     #$20
                .a16
                lda     tptr
                clc
                adc     #(row) * TEXT_ROW
                sta     tcur
                sep     #$20
                .a8
                lda     tptr + 2
                adc     #0
                sta     tcur + 2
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
cptr:   .res    3                      ; M4: the command record dp_send sends
dptr:   .res    3                      ; M4: a long pointer into the card's rings or the aperture
chead:  .res    2                      ; M4: DP_CMDHEAD as the ROM last wrote it
etail:  .res    2                      ; M4: DP_EVTTAIL as the ROM last wrote it
rec:    .res    2                      ; M4: a record's length, rounded up to 4
vbad:   .res    1                      ; M4: commands refused
module: .res    1                      ; M4: where the probe found the video card
sptr:   .res    3                      ; M4: the surface's aperture address, MEM_HOST's
tptr:   .res    3                      ; M5: the text layer's cells' aperture address (bank 0: no video card)
tcur:   .res    3                      ; M5: where putc's mirror puts its next character
mirror: .res    1                      ; M5: bit 7, putc mirrors printable characters into the text layer
shead:  .res    2                      ; 26b: the sound card's DP_CMDHEAD as the ROM last wrote it
stail:  .res    2                      ; 26b: its DP_EVTTAIL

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
        stz     mirror                 ; M5: COM1 only, until M5's lines
        stz     tptr + 2               ; M5: no text layer yet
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
        jsr     m4
        jsr     m5
        jsr     m6
        lda     #0
        sta     f:POKE
        PUTS    s_ready
        ; 27. Idle, watching POKE for a byte the Console card deposits while the CPU runs.
@idle:  lda     f:POKE
        beq     @idle
        PUTS    s_poked
        lda     f:POKE
        jsr     puthex
        PUTS    s_eol
        lda     #0
        sta     f:POKE
        bra     @idle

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
        cmp     #$5A                   ; the pattern's first byte: the RAM showing through, which it mustn't
        beq     @seen
        PUTS    s_cpuap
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

; M4: the video card on the device protocol.
m4:     stz     vbad
        ; 18. The probe: modules 0-$E but DMA's and the bridge's, for ID $93 and "DP".
        ldx     #0
@probe: cpx     #8
        beq     @next
        cpx     #$0D
        beq     @next
        txa
        asl     a
        asl     a
        asl     a
        asl     a
        sta     dptr + 1               ; $F8n07F: module n's ID
        lda     #$7F
        sta     dptr
        lda     #^IO_BASE
        sta     dptr + 2
        lda     [dptr]
        cmp     #VIDEO_ID_V3
        bne     @next
        lda     #<DP_MAGIC
        sta     dptr
        lda     [dptr]
        cmp     #'D'
        bne     @next
        ldy     #1
        lda     [dptr],y
        cmp     #'P'
        beq     @found
@next:  inx
        cpx     #$0F
        bne     @probe
        PUTS    s_novideo
        rts
@found: stx     module
        PUTS    s_video
        lda     f:VIDEO_ID
        jsr     puthex
        PUTS    s_module
        lda     module
        jsr     puthex
        PUTS    s_class
        lda     f:VIDEO + DP_CLASS
        jsr     puthex
        PUTS    s_device
        lda     f:VIDEO + DP_DEVICE + 1
        jsr     puthex
        lda     f:VIDEO + DP_DEVICE
        jsr     puthex
        lda     module
        cmp     #VIDEO_MODULE          ; the rest uses its block by name: the machine's place for it
        beq     :+
        PUTS    s_notnine
        rts
:       PUTS    s_eol
@ready: lda     f:VIDEO + DP_STATUS
        and     #DP_ST_READY
        beq     @ready
        stz     chead
        stz     chead + 1
        stz     etail
        stz     etail + 1

        ; 19. The palette, through the aperture.
        CALL    c_pal
        CALL    c_palhost
        jsr     host_ptr
        ldy     #0
@pal:   tyx
        lda     f:palette,x
        sta     [dptr],y
        iny
        cpy     #PALETTE_SIZE
        bne     @pal
        ; The font, by MEM_WRITE and DMA channel 1 from flash page 3.
        CALL    c_font
        CALL    c_fontw
        lda     #<FONT_FLASH
        ldx     #>FONT_FLASH
        ldy     #>4096
        jsr     dma_card
        ; The text layer's cells: spaces, then the banner in the top row, white on nothing.
        CALL    c_text
        CALL    c_texthost
        jsr     host_ptr
        ldx     #2                     ; M5: kept for its rows
@tkeep: lda     dptr,x
        sta     tptr,x
        dex
        bpl     @tkeep
        rep     #$10
        .i16
        ldy     #0
@blank: lda     #' '
        sta     [dptr],y
        iny
        lda     #0
        sta     [dptr],y
        iny
        cpy     #80 * 30 * 2
        bne     @blank
        sep     #$10
        .i8
        ldx     #0
        ldy     #0
@cell:  lda     f:title,x
        beq     @surf
        sta     [dptr],y
        iny
        lda     #$01
        sta     [dptr],y
        iny
        inx
        bra     @cell
        ; The surface, and where the host sees it.
@surf:  CALL    c_surf
        CALL    c_surfhost
        PUTS    s_surf
        lda     f:EVBUF + DP_ER_DATA + 2
        jsr     puthex
        lda     f:EVBUF + DP_ER_DATA + 1
        jsr     puthex
        lda     f:EVBUF + DP_ER_DATA
        jsr     puthex
        PUTS    s_eol
        jsr     host_ptr               ; kept for 22.
        ldx     #2
@keep:  lda     dptr,x
        sta     sptr,x
        dex
        bpl     @keep

        ; 20. FILL, DRAWTEXT, and RECT_WRITE by DMA.
        CALL    c_fill
        CALL    c_draw
        CALL    c_rect
        lda     #<IMAGE_FLASH
        ldx     #>IMAGE_FLASH
        ldy     #>256
        jsr     dma_card

        ; 21. Shown: the palette, the surface under the text.
        lda     #H_PAL
        sta     f:VIDEO_PAL
        lda     #0
        sta     f:VIDEO_PAL + 1
        lda     #VIDEO_BITMAP640
        sta     f:VIDEO_L0_CONFIG
        lda     #H_SURF
        sta     f:VIDEO_L0_MAP
        lda     #0
        sta     f:VIDEO_L0_MAP + 1
        lda     #VIDEO_TEXT80
        sta     f:VIDEO_L1_CONFIG
        lda     #H_TEXT
        sta     f:VIDEO_L1_MAP
        lda     #0
        sta     f:VIDEO_L1_MAP + 1
        lda     #H_FONT
        sta     f:VIDEO_L1_TILE
        lda     #0
        sta     f:VIDEO_L1_TILE + 1
        lda     #$07                   ; the display, layer 0 and layer 1
        sta     f:VIDEO_CTRL

        ; 22. Three pixels read back through the aperture: the band, the image's corner and the banner's ink.
        PUTS    s_drawn
        rep     #$10
        .i16
        ldy     #BAND_Y * 640
        lda     [sptr],y
        jsr     puthex
        lda     #' '
        jsr     putc
        ldy     #IMAGE_Y * 640 + IMAGE_X
        lda     [sptr],y
        jsr     puthex
        lda     #' '
        jsr     putc
        ldy     #(TEXT_Y + 1) * 640 + TEXT_X + 2  ; 'O''s top row, its third column
        lda     [sptr],y
        sep     #$10
        .i8
        jsr     puthex
        lda     vbad
        beq     :+
        PUTS    s_refused
:       PUTS    s_eol

        ; 23. The vertical blank's interrupt, through entry 9.
        lda     #$FF
        sta     irq_id
        lda     #VIDEO_IRQ_ALL         ; what is pending from before cleared
        sta     f:VIDEO_ISR
        lda     #VIDEO_IRQ_VBLANK
        sta     f:VIDEO_IEN
        cli
        jsr     wait_irq
        sei
        PUTS    s_vblank
        lda     irq_id
        jsr     puthex
        PUTS    s_eol
        rts

; M5: the USB card and the Console card, found by their ID bytes; their lines on COM1 and in the text layer.
m5:     lda     tptr + 2               ; the text layer's rows too, if M4 made one
        beq     :+
        lda     #$80
        sta     mirror
        ; 25. The USB card: what is plugged in, pad 0's 16 bits, and the interrupts the pads raised.
:       TROW    2
        lda     #USB_ID_V2
        jsr     find_id
        cpx     #$FF
        bne     @usb
        PUTS    s_nousb
        brl     @con
@usb:   stx     module
        PUTS    s_usb
        lda     [dptr]
        jsr     puthex
        PUTS    s_module
        lda     module
        jsr     puthex
        PUTS    s_devices
        lda     f:USB_DEVICES
        jsr     puthex
        PUTS    s_pads
        lda     f:USB_PADS
        jsr     puthex
        PUTS    s_pad0
        lda     f:USB_PAD0             ; the low byte latches the high
        tax
        lda     f:USB_PAD0 + 1
        jsr     puthex
        txa
        jsr     puthex
        PUTS    s_usbisr
        lda     f:USB_ISR
        jsr     puthex
        lda     f:USB_ISR
        sta     f:USB_ISR              ; 1s written back: cleared
        PUTS    s_eol
        ; 26. The Console card: its 24 switches.
@con:   TROW    3
        lda     #CONSOLE_ID_V2
        jsr     find_id
        cpx     #$FF
        bne     @card
        PUTS    s_nocon
        bra     @done
@card:  stx     module
        PUTS    s_console
        lda     [dptr]
        jsr     puthex
        PUTS    s_module
        lda     module
        jsr     puthex
        PUTS    s_swr
        lda     f:CONSOLE_SWR + 2
        jsr     puthex
        lda     f:CONSOLE_SWR + 1
        jsr     puthex
        lda     f:CONSOLE_SWR
        jsr     puthex
        PUTS    s_eol
@done:  stz     mirror
        rts

; 26a. The sound card on the device protocol: found by its ID and DP_MAGIC, its class and device printed.
m6:     lda     #SOUND_ID_V3
        jsr     find_id
        cpx     #$FF
        bne     @card
        PUTS    s_nosound
        rts
@card:  stx     module
        lda     #<DP_MAGIC             ; dptr's page is the module's: its protocol registers
        sta     dptr
        lda     [dptr]
        cmp     #'D'
        bne     @nodp
        ldy     #1
        lda     [dptr],y
        cmp     #'P'
        bne     @nodp
        PUTS    s_sound
        lda     #SOUND_ID_V3
        jsr     puthex
        PUTS    s_module
        lda     module
        jsr     puthex
        PUTS    s_class
        stz     dptr
        ldy     #<DP_CLASS
        lda     [dptr],y
        jsr     puthex
        PUTS    s_device
        ldy     #<(DP_DEVICE + 1)
        lda     [dptr],y
        jsr     puthex
        ldy     #<DP_DEVICE
        lda     [dptr],y
        jsr     puthex
        PUTS    s_eol
        lda     module
        cmp     #SOUND_MODULE          ; 26b uses its block by name: the machine's place for it
        bne     :+
        jmp     boot_sound
:       rts
@nodp:  PUTS    s_sound
        lda     #SOUND_ID_V3
        jsr     puthex
        PUTS    s_nodp
        rts

;  26b. The splash's sound: the boot sound's object loaded from flash page 9 by DMA, then BOOTSOUND with its handle.
boot_sound:
@ready: lda     f:SOUND + DP_STATUS
        and     #DP_ST_READY
        beq     @ready
        stz     shead
        stz     shead + 1
        stz     stail
        stz     stail + 1
        PUTS    s_bload
        SCALL   c_bload
        jsr     puthex
        PUTS    s_bdma
        lda     #DP_CTRL_DRQ           ; the card's /DREQ while the transfer wants bytes
        sta     f:SOUND + DP_CTRL
        SDMA    FLASH_PAGE9, $10000    ; the first 64 KB (COUNT 0)
        SDMA    FLASH_PAGE9 + $10000, BOOT_SIZE - $10000
        lda     #0
        sta     f:SOUND + DP_CTRL
        jsr     snd_event
        cmp     #DP_EV_XFERDONE
        beq     :+
        lda     #$FF
        bra     @st
:       lda     f:EVBUF + DP_ER_STATUS
@st:    jsr     puthex
        PUTS    s_bplay
        SCALL   c_bplay
        jsr     puthex
        PUTS    s_eol
        rts

; 26b: send the record at [cptr] to the sound card and wait for its REPLY: A its status, $FF if none came. The ROM
; sends two short records into a 1 KB ring from its start, so no wrap marker is ever needed here.
snd_call:
        ldy     #1
        lda     [cptr],y               ; LEN
        clc
        adc     #4 + 3
        and     #$FC
        sta     rec
        rep     #$20
        .a16
        lda     shead
        clc
        adc     #.loword(SOUND + DP_CMDRING)
        sta     dptr
        sep     #$20
        .a8
        lda     #^SOUND
        sta     dptr + 2
        ldy     #1
        lda     [cptr],y
        clc
        adc     #4                     ; the header and the arguments
        tax
        ldy     #0
@copy:  lda     [cptr],y
        sta     [dptr],y
        iny
        dex
        bne     @copy
        lda     shead
        clc
        adc     rec
        sta     shead
        lda     shead + 1
        adc     #0
        sta     shead + 1
        lda     shead
        sta     f:SOUND + DP_CMDHEAD
        lda     shead + 1
        sta     f:SOUND + DP_CMDHEAD + 1 ; the doorbell
        jsr     snd_event
        cmp     #DP_EV_REPLY
        bne     @none
        lda     f:EVBUF + DP_ER_STATUS
        rts
@none:  lda     #$FF
        rts

; 26b: the sound card's next event into EVBUF, DP_EVTTAIL moved past it: A its kind, 0 if none came in 65,536 tries.
; Three events into a 2 KB ring from its start: no wrap marker here either.
snd_event:
        ldx     #0
        ldy     #0
@poll:  lda     f:SOUND + DP_EVTHEAD   ; latches the high byte
        cmp     stail
        bne     @got
        lda     f:SOUND + DP_EVTHEAD + 1
        cmp     stail + 1
        bne     @got
        dex
        bne     @poll
        dey
        bne     @poll
        lda     #0
        rts
@got:   rep     #$20
        .a16
        lda     stail
        clc
        adc     #.loword(SOUND + DP_EVTRING)
        sta     dptr
        sep     #$20
        .a8
        lda     #^SOUND
        sta     dptr + 2
        ldy     #1
        lda     [dptr],y               ; LEN
        clc
        adc     #8
        sta     rec
        ldy     #0
@copy:  tyx
        lda     [dptr],y
        sta     f:EVBUF,x
        iny
        cpy     rec
        bne     @copy
        lda     rec
        clc
        adc     #3
        and     #$FC
        clc
        adc     stail
        sta     stail
        lda     stail + 1
        adc     #0
        sta     stail + 1
        lda     stail
        sta     f:SOUND + DP_EVTTAIL
        lda     stail + 1
        sta     f:SOUND + DP_EVTTAIL + 1 ; the room given back
        lda     f:EVBUF                ; the kind
        rts

; M5: the module whose ID byte (+$7F) is A, probing modules 0-$E but DMA's and the bridge's: X the module ($FF:
; none), dptr at its ID byte.
find_id:
        sta     tmp
        ldx     #0
@probe: cpx     #8
        beq     @next
        cpx     #$0D
        beq     @next
        txa
        asl     a
        asl     a
        asl     a
        asl     a
        sta     dptr + 1               ; $F8n07F: module n's ID
        lda     #$7F
        sta     dptr
        lda     #^IO_BASE
        sta     dptr + 2
        lda     [dptr]
        cmp     tmp
        beq     @done
@next:  inx
        cpx     #$0F
        bne     @probe
        ldx     #$FF
@done:  rts

; M4: dptr from the last REPLY's aperture address (MEM_HOST's +0-2).
host_ptr:
        lda     f:EVBUF + DP_ER_DATA
        sta     dptr
        lda     f:EVBUF + DP_ER_DATA + 1
        sta     dptr + 1
        lda     f:EVBUF + DP_ER_DATA + 2
        sta     dptr + 2
        rts

; M4: the open transfer fed by DMA channel 1 from flash page 3 at offset X:A, Y x 256 bytes, WIDE: the card's /DREQ
; with DP_CTRL's DRQ, the terminal count waited for, then the transfer's XFERDONE.
dma_card:
        sta     f:DMA_ADDR + DMA_B1
        txa
        sta     f:DMA_ADDR + DMA_B1 + 1
        lda     #^FLASH_PAGE3
        sta     f:DMA_ADDR + DMA_B1 + 2
        lda     #DMA_SP_FLASH
        sta     f:DMA_ASPACE + DMA_B1
        lda     #0
        sta     f:DMA_COUNT + DMA_B1
        tya
        sta     f:DMA_COUNT + DMA_B1 + 1
        lda     #VIDEO_MODULE | DMA_WIDE
        sta     f:DMA_CARD + DMA_B1
        lda     #DMA_DEMAND_OUT
        sta     f:DMA_MODE + DMA_B1
        lda     #DMA_ENABLE
        sta     f:DMA_CTRL + DMA_B1
        lda     #DP_CTRL_DRQ
        sta     f:VIDEO + DP_CTRL
        lda     #DMA_CH1
        jsr     dma_wait
        lda     #0
        sta     f:VIDEO + DP_CTRL
        jsr     dp_event
        cmp     #DP_EV_XFERDONE
        bne     @bad
        lda     f:EVBUF + DP_ER_STATUS
        beq     @ok
@bad:   inc     vbad
@ok:    rts

; M4: send the record at [cptr], then wait for its REPLY: A its status, $FF if none came; vbad counted.
dp_call:
        jsr     dp_send
        jsr     dp_event
        cmp     #DP_EV_REPLY
        bne     @none
        lda     f:EVBUF + DP_ER_STATUS
        beq     @ok
        inc     vbad
@ok:    rts
@none:  inc     vbad
        lda     #$FF
        rts

; M4: the record at [cptr] into the command ring at DP_CMDHEAD, a wrap marker first if it doesn't fit before the
; ring's end, then the doorbell (CMDHEAD's high byte).
dp_send:
        ldy     #1
        lda     [cptr],y               ; LEN
        clc
        adc     #4 + 3
        sta     rec
        lda     #0
        adc     #0
        sta     rec + 1
        lda     rec
        and     #$FC
        sta     rec
        rep     #$20
        .a16
        lda     chead
        clc
        adc     rec
        cmp     #DP_CMD_SIZE + 1
        bcc     @fits
        jsr     cmd_ptr                ; no room before the end: the marker, and on at 0
        sep     #$20
        .a8
        lda     #DP_WRAP
        sta     [dptr]
        rep     #$20
        .a16
        stz     chead
@fits:  jsr     cmd_ptr
        sep     #$20
        .a8
        ldy     #1
        lda     [cptr],y
        clc
        adc     #4                     ; the header and the arguments
        tax
        ldy     #0
@copy:  lda     [cptr],y
        sta     [dptr],y
        iny
        dex
        bne     @copy
        rep     #$20
        .a16
        lda     chead
        clc
        adc     rec
        and     #DP_CMD_SIZE - 1
        sta     chead
        sep     #$20
        .a8
        lda     chead
        sta     f:VIDEO + DP_CMDHEAD
        lda     chead + 1
        sta     f:VIDEO + DP_CMDHEAD + 1 ; the doorbell
        rts

; M4 (16-bit A): dptr at the command ring's DP_CMDHEAD.
        .a16
cmd_ptr:
        lda     chead
        clc
        adc     #.loword(VIDEO + DP_CMDRING)
        sta     dptr
        sep     #$20
        .a8
        lda     #^VIDEO
        sta     dptr + 2
        rep     #$20
        .a16
        rts
        .a8

; M4: the next event from the ring into EVBUF (header and payload), DP_EVTTAIL moved past it: A its kind, 0 if none
; came in 65,536 tries.
dp_event:
        ldx     #0
        ldy     #0
@poll:  lda     f:VIDEO + DP_EVTHEAD   ; latches the high byte
        cmp     etail
        bne     @got
        lda     f:VIDEO + DP_EVTHEAD + 1
        cmp     etail + 1
        bne     @got
        dex
        bne     @poll
        dey
        bne     @poll
        lda     #0
        rts
@got:   rep     #$20
        .a16
        lda     etail
        clc
        adc     #.loword(VIDEO + DP_EVTRING)
        sta     dptr
        sep     #$20
        .a8
        lda     #^VIDEO
        sta     dptr + 2
        lda     [dptr]
        cmp     #DP_WRAP
        bne     @rec
        stz     etail                  ; the marker: the next at 0
        stz     etail + 1
        bra     @poll
@rec:   ldy     #1
        lda     [dptr],y               ; LEN
        clc
        adc     #8
        sta     rec
        lda     #0
        adc     #0
        sta     rec + 1
        ldy     #0
@copy:  tyx
        lda     [dptr],y
        sta     f:EVBUF,x
        iny
        cpy     rec
        bne     @copy
        rep     #$20
        .a16
        lda     rec
        clc
        adc     #3
        and     #$FFFC
        clc
        adc     etail
        and     #DP_EVT_SIZE - 1
        sta     etail
        sep     #$20
        .a8
        lda     etail
        sta     f:VIDEO + DP_EVTTAIL
        lda     etail + 1
        sta     f:VIDEO + DP_EVTTAIL + 1 ; the room given back
        lda     f:EVBUF                ; the kind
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
; M4: the video card's: its own ISR cleared (the 1s written back), IEN off.
irq_video:
        pha
        lda     f:VIDEO_ISR
        sta     f:VIDEO_ISR
        lda     #0
        sta     f:VIDEO_IEN
        lda     #VIDEO_MODULE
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
; A on COM1, once its transmitter is empty; with mirror's bit 7 (M5), a printable one in the text layer at tcur too,
; white on nothing. X and Y are kept.
putc:   pha
@wait:  lda     f:COM1 + UART_LSR
        and     #UART_LSR_THRE
        beq     @wait
        pla
        sta     f:COM1 + UART_THR
        bit     mirror
        bpl     @done
        cmp     #' '
        bcc     @done                  ; CR and LF: COM1's only
        pha
        sta     [tcur]
        jsr     tnext
        lda     #$01
        sta     [tcur]
        jsr     tnext
        pla
@done:  rts
; M5: tcur to the next byte.
tnext:  inc     tcur
        bne     :+
        inc     tcur + 1
:       rts

        .rodata
banner:    .byte   $0D, $0A, TITLE, $0D, $0A, 0
title:     .byte   TITLE, 0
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
s_cpuap:   .byte   "; the CPU reads the aperture there", $0D, $0A, 0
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
s_video:   .byte   "video ", 0
s_module:  .byte   " in module ", 0
s_class:   .byte   ": DP class ", 0
s_device:  .byte   ", device ", 0
s_notnine: .byte   ", NOT IN MODULE 9", $0D, $0A, 0
s_novideo: .byte   "video: NO CARD", $0D, $0A, 0
s_surf:    .byte   "video: palette, font by DMA, text and a 640x480 I8 surface at ", 0
s_drawn:   .byte   "video: FILL, DRAWTEXT, RECT_WRITE by DMA; the aperture reads ", 0
s_refused: .byte   ", COMMANDS REFUSED", 0
s_vblank:  .byte   "the video card's vertical blank IRQ took entry ", 0
s_usb:     .byte   "usb ", 0
s_nousb:   .byte   "usb: NO CARD", $0D, $0A, 0
s_devices: .byte   ": DEVICES ", 0
s_pads:    .byte   ", PADS ", 0
s_pad0:    .byte   ", pad 0 ", 0
s_usbisr:  .byte   ", ISR ", 0
s_console: .byte   "console ", 0
s_nocon:   .byte   "console: NO CARD", $0D, $0A, 0
s_swr:     .byte   ": SWR ", 0
s_poked:   .byte   "deposited ", 0
s_sound:   .byte   "sound ", 0
s_nosound: .byte   "sound: NO CARD", $0D, $0A, 0
s_nodp:    .byte   ": NO DP_MAGIC", $0D, $0A, 0
s_bload:   .byte   "sound: BOOT_LOAD ", 0
s_bdma:    .byte   ", flash page 9 by DMA ", 0
s_bplay:   .byte   ", BOOTSOUND ", 0

; M4: the palette's first entries, RGB444 words: black, white, blue, red, green, a brighter blue, yellow.
palette:   .word   $0000, $0FFF, $000A, $0F00, $00F0, $000F, $0FF0
PALETTE_SIZE = * - palette

; M4: the video card's commands, each with its own tag.
c_pal:     CMD     VIDEO_SURF_ALLOC, 1, 8
           .word   H_PAL, 256, 1
           .byte   VIDEO_FMT_RGB444, DP_MA_MAPPABLE | DP_MA_CLEAR
c_palhost: CMD     DP_MEM_HOST, 2, 2
           .word   H_PAL
; 26b: the sound card's.
c_bload:   CMD     SOUND_BOOT_LOAD, $21, 6
           .word   H_BOOT
           .dword  BOOT_SIZE
c_bplay:   CMD     SOUND_BOOTSOUND, $22, 2
           .word   H_BOOT

c_font:    CMD     DP_MEM_ALLOC, 3, 8
           .word   H_FONT
           .dword  4096
           .byte   0, 0
c_fontw:   CMD     DP_MEM_WRITE, 4, 10
           .word   H_FONT
           .dword  0, 4096
c_text:    CMD     DP_MEM_ALLOC, 5, 8
           .word   H_TEXT
           .dword  80 * 30 * 2
           .byte   DP_MA_MAPPABLE | DP_MA_CLEAR, 0
c_texthost: CMD    DP_MEM_HOST, 6, 2
           .word   H_TEXT
c_surf:    CMD     VIDEO_SURF_ALLOC, 7, 8
           .word   H_SURF, 640, 480
           .byte   VIDEO_FMT_I8, DP_MA_MAPPABLE | DP_MA_CLEAR
c_surfhost: CMD    DP_MEM_HOST, 8, 2
           .word   H_SURF
c_fill:    CMD     VIDEO_FILL, 9, 12
           .word   H_SURF, 0, BAND_Y, 640, 32, 2
c_draw:    CMD     VIDEO_DRAWTEXT, 10, 15 + .strlen(TITLE)
           .word   H_SURF, TEXT_X, TEXT_Y, H_FONT
           .byte   0, VIDEO_TX_TRANSP     ; 16 rows; no background
           .word   1, 0
           .byte   .strlen(TITLE), TITLE
c_rect:    CMD     VIDEO_RECT_WRITE, 11, 10
           .word   H_SURF, IMAGE_X, IMAGE_Y, 16, 16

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
        .elseif n = VIDEO_MODULE
        jml     irq_video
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

; M4: the font, at page 3's $1000 as DMA reads it: the text layer's layout, 256 glyphs of 16 rows, a byte a row with
; the leftmost pixel in bit 7. Only the banner's characters are drawn, each our own 5 x 7 design, doubled to 14
; rows inside a blank top and bottom row; every other glyph is blank. GLYPH takes the 7 rows as 5-bit values.
        .segment "FONT"
font:
.macro GLYPH code, r0, r1, r2, r3, r4, r5, r6
        .res    (code) * 16 - (* - font), 0
        .byte   0
        .byte   (r0) << 2, (r0) << 2, (r1) << 2, (r1) << 2, (r2) << 2, (r2) << 2, (r3) << 2, (r3) << 2
        .byte   (r4) << 2, (r4) << 2, (r5) << 2, (r5) << 2, (r6) << 2, (r6) << 2
        .byte   0
.endmacro
        GLYPH   '(', %00010, %00100, %01000, %01000, %01000, %00100, %00010
        GLYPH   ')', %01000, %00100, %00010, %00010, %00010, %00100, %01000
        GLYPH   ',', %00000, %00000, %00000, %00000, %00110, %00100, %01000
        GLYPH   '-', %00000, %00000, %00000, %11111, %00000, %00000, %00000
        GLYPH   '0', %01110, %10011, %10101, %10101, %10101, %11001, %01110
        GLYPH   '2', %01110, %10001, %00001, %00110, %01000, %10000, %11111
        GLYPH   '4', %00010, %00110, %01010, %10010, %11111, %00010, %00010
        GLYPH   '5', %11111, %10000, %11110, %00001, %00001, %10001, %01110
        GLYPH   '6', %00110, %01000, %10000, %11110, %10001, %10001, %01110
        GLYPH   'M', %10001, %11011, %10101, %10101, %10001, %10001, %10001
        GLYPH   'O', %01110, %10001, %10001, %10001, %10001, %10001, %01110
        GLYPH   'R', %11110, %10001, %10001, %11110, %10100, %10010, %10001
        GLYPH   'e', %00000, %00000, %01110, %10001, %11111, %10000, %01110
        GLYPH   'f', %00110, %01001, %01000, %11100, %01000, %01000, %01000
        GLYPH   'o', %00000, %00000, %01110, %10001, %10001, %10001, %01110
        GLYPH   'p', %00000, %11110, %10001, %10001, %11110, %10000, %10000
        GLYPH   'r', %00000, %00000, %10110, %11001, %10000, %10000, %10000
        .res    4096 - (* - font), 0

; M4: a 16 x 16 I8 image at page 3's $2000, read by DMA: 4 x 4 checks of colours 3-6.
        .segment "IMAGE"
        .repeat 16, yy
        .repeat 16, xx
        .byte   3 + (((xx / 4) .bitxor (yy / 4)) & 3)
        .endrepeat
        .endrepeat

; 26b: pages 9-10, the boot sound's object (tools/mkbootsound.py's, built beside this file by the Makefile), as
; DMA's FLASH space reads it from $090000; linked where slot 2 would show page 9.
        .segment "BOOTSND"
boot_obj:
        .incbin "bootsound.bin"
BOOT_SIZE = * - boot_obj
