#pragma once

/**
 * @file oo2_bridge.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-2's north bridge, revision 5 (ID $D5): the 16 MB map, the boot shadow, the ROM's pages, the
 *        vectored IRQs, the timebase, the real-time clock, the random source and Apple IIe mode; and revision 6
 *        (ID $D6), the dual-816 card's; and revision 7 (ID $D7), revision 6 with the multiplier and divider.
 * @version 0.15.0
 * @date 2026-12-31
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The spec is the oo-2 repository's hw/design.md (main 9c2c3e4): "Memory", "The north bridge", "Module decode",
 * "Boot", "Interrupts" and "Emulator"; its register map is backplane/bios/backplane.inc's OO-2 part. Milestone
 * M1 built the decode, the boot shadow, BOOTCTL, ROMPG0-ROMPG2, ROMCTL, MODE (native only), STATUS and the ID
 * byte, and the I/O and ROM wait states; M2 ("The order of work") adds the vectored IRQs with IVBASE, IRQWHO and
 * the poll (IRQL, IRQH), and the timebase, the RTC and the random source, carried from revision 4. 0.7.0 removes
 * EMUCTL (IOVIEW, SYSRO and ABORT, with its use of the E pin and ABORTB), as oo-2's spec did on 2026-12-04 (the
 * owner: the OO-2 runs no OO-1 software); its offset, $03, is free. 0.8.0 adds a test hook, raise_irq() (below).
 * A machine file names it as `northbridge oo2 [rev=5|6|7] [bootsel] [rng_chip=...]`, behind a `cpu w65c816s`.
 *
 * The decode (route_long(), every bank of a 65816's 24-bit address, VDA or VPA set; "Module decode"):
 *
 *   $000000-$00FFFF  bank 0: RAM; with the boot shadow on, a read comes from the flash's page 0 (ROM_FIXED's
 *                    bytes, one wait state, opcode fetches and vector pulls included) and a write goes to RAM
 *   $000000-$EFFFFF  RAM, no wait state
 *   $F00000-$F7FFFF  the video card's aperture (its `aperture` line, dp_video.h's DpAperture): one wait state on a
 *                    read, none on a write (hw/design.md, "The aperture"; batch 2's 13); with no card a read $FF
 *   $F80000-$F8FFFF  I/O (Space::Io, offsets $0000-$FFFF): module A12-A15's 4 KB block, one wait state
 *   $F90000-$FBFFFF  reserved: nothing answers, a read $FF, a write lost, no wait state
 *   $FC0000-$FEFFFF  the ROM's three slots, each the flash page ROMPG0-ROMPG2 names (Space::Rom)
 *   $FF0000-$FFFFFF  the ROM's fixed page: flash page 0
 *
 * A ROM read takes one wait state, a ROM write none, and reaches the flash only while ROMCTL's FLWE is set.
 *
 * Vectored IRQs ("Interrupts", "Vectored IRQs"). In native mode (the E pin low) the CPU's IRQ vector fetch,
 * $00FFEE-$00FFEF with VPB, is the bridge's: in its first cycle it runs the interrupt poll instead of a memory
 * read (vector_fetch_long(): one cycle reading all 16 IDs, each card with its interrupt pending pulling D(ID);
 * here, each mapping with a wired IRQ whose device asserts it, by its module ID), takes the interrupting ID of
 * highest priority, the lowest, and gives the CPU IVBASE + 4 x ID as the vector, the low byte in that cycle (one
 * wait state: the poll is an I/O cycle) and the high byte in the next (none). No card interrupting (one let go
 * between /IRQ and the fetch) gives entry 15, the spurious one. The bridge has no mask: each card's IEN masks
 * its own, and the CPU's I flag all. In emulation mode the fetch at $00FFFE is IRQ's and BRK's alike, so the
 * bridge leaves it to memory; code that wants the poll reads IRQWHO instead. The bridge never pulls ABORTB.
 *
 * Its registers, the 128 bytes at $F8D000 (module D, its block's first 128 bytes; the rest of the block reads
 * $FF), as backplane.inc names them:
 *
 *   $00 IVBASEL  the vector table's address in bank 0, low byte: bits 5-0 read 0 (64-byte aligned); reset $80
 *   $01 IVBASEH  its high byte; reset $FF: the table at $00FF80
 *   $02 IRQWHO   runs the poll: bits 3-0 the ID it would vector to; bit 7 NONE (bits 3-0 then $F)
 *   $03          free (EMUCTL until 0.7.0): reads $FF, drops writes
 *   $04 BOOTCTL  bit 0 SHADOW: 1 at every reset (0 with `bootsel`); a write of 0 turns it off from the next
 *                cycle, a write of 1 is ignored; bits 7-1 read 0
 *   $05 MODE     bit 0 APPLE: a 1 written enters Apple IIe mode (below); only a hard reset clears it. Bit 2
 *                SNES (reserved) and the rest read 0 and ignore a 1
 *   $06 STATUS   bit 0 BOOTSEL, bit 1 POWERON (the last reset was the power-on one), bits 7-4 the revision, 5
 *   $07 RTCCTL   \
 *   $10-$18      | the real-time clock, the random source and the timebase: revision 4's model (below)
 *   $19-$1D      |
 *   $28-$31      /
 *   $08 IRQL     the poll, IDs 0-7: bit n 0 while ID n interrupts
 *   $09 IRQH     IDs 8-F
 *   $0A-$0C ROMPG0-ROMPG2  bits 4-0 the page slot 0, 1 or 2 shows; reset 1, 2 and 3; bits 7-5 read 0
 *   $0D ROMCTL   bit 0 FLWE: CPU writes to the ROM's region reach the flash; reset 0; bits 7-1 read 0
 *   $40-$4F      reserved for a dual-CPU card: read $FF, writes ignored (as every free offset); revision 6's below
 *   $7F ID       $D5
 *
 * IRQWHO, IRQL and IRQH each make a poll cycle when read: every timed card is caught up first, so the poll sees
 * them as of that cycle. peek() polls without catching up.
 *
 * The timebase, the RTC and the random source are carried from revision 4 ("What revision 4 carries, and what
 * goes": RTCCTL, SEC-YEAR, RTCREG, RTCDATA, MSS; RNGST, RNGCNT, RNGDATA; TBCTL, MS0-MS3, TBSUB, MIRCTL, TBDIV),
 * at revision 4's offsets, so they are revision 4's model itself (backplane_bridge.h): a BackplaneBridge held
 * inside this one, its registers reached at those offsets only, its time this device's (advance_to(),
 * next_event(), and its catch-ups and reschedules passed through this one's scheduler). What differs is only the
 * clock it counts by: the machine's `osc` for the tick and the `cpu` domain's cycles for TBSUB, which at the
 * OO-2's 28 ticks are 10.23 MHz cycles, 0-10,227 since the tick. Its interrupt (MSF with MSIE) is ID $D's, this
 * bridge's own, in the poll. The rest of revision 4 (its windows, VEC, MAP, HOLE, the window shadow, WAIT0-WAIT3,
 * its MODE and Apple II map) is never reached: Apple IIe mode is this bridge's own, below, with the IIe's switches
 * (AppleIo) held here.
 *
 * The E pin and VDA/VPA come with every access (the 65816's status, Bus::read_cycle()); an internal cycle never
 * reaches route_long() at all.
 *
 * M3 (DMA revision 4, oo-2's hw/design.md "DMA" and "The RAM under the top megabyte: /TOPRAM"): the DMA
 * controller beside the bridge drives its own cycles, and master_route() says where one goes, with its side's
 * space byte (ASPACE or DSPACE):
 *
 *   SPACE_FLASH         the address a 21-bit offset into the flash (Space::Rom), any page: a read with one wait
 *                       state (as the CPU's); a write lost (DMA never writes the flash)
 *   SPACE_RAM           a top-megabyte address goes to the RAM under it by /TOPRAM (Space::TopRam); below
 *                       $F00000 it changes nothing
 *   0 (and both set,    the CPU card's view for a master: RAM below $F00000; the aperture as the CPU reaches it
 *   reserved, as 0)     (M4: a read one wait state, a write none); the I/O and the reserved range nothing (a
 *                       /MEM-low cycle no card answers); the ROM's slots and fixed page as the CPU reads them, one
 *                       wait state, and a write lost
 *
 * Channel 7's millisecond mirror (MIRCTL, carried from revision 4) reaches the controller through this bridge:
 * it is the MirrorSource on module D, passing the request and the fly-by's bytes through to the timebase it holds.
 *
 * Apple IIe mode (0.6.0; oo-2's hw/design.md, "Apple IIe Mode", "Apple IIe mode's memory", "Mode switching" and,
 * under the north bridge, "Apple II mode"). MODE's APPLE written 1 switches the map to the IIe's at once, fixes the
 * CPU's clock at the `apple` domain (clock_hz(): the decoder retimes the CPU there, about 1.0205 MHz, 65 cycles a
 * line, 17,030 a frame) and asks for a /RESET pulse (take_reset(), which the run loop makes after the
 * instruction): the CPU starts again in emulation mode from the IIe image's reset vector, every card hears the
 * /RESET (the protocol cards go idle, the DMA controller's master enable goes off and its block is out of sight),
 * and AMODE is apple() (the video card's Apple II modes follow it). APPLE survives that pulse and every later
 * one (Ctrl-Reset: reset_pulse(), which resets the IIe's switches, the bridge's registers and the timebase's
 * flags, leaves the boot shadow off and the millisecond counter running); only a hard reset (reset(): the reset
 * button, START, the power) clears it, back to native mode and the ROM. In the mode, route_long():
 *
 *   A0-A15 pass through, the CPU's bank byte ignored, A16-A23 from the IIe's switches (AppleIo::place(), the
 *   OO-1's map, unchanged): main memory bank $00, auxiliary $01, the language cards' RAM $02 and $03 with their
 *   second $D000 banks at $04 and $05, the ROM image ($0EC000-$0EFFFF, APPLE_ROM) read-only
 *   $C000-$CFFF the IIe's I/O page and slot ROMs: AppleIo (apple_io.h, the OO-1's soft switches, carried), mapped
 *   in Space::Io at APPLE_PAGE, past the 64 KB of blocks; it answers by the USB card for the keyboard, the
 *   speaker and the game port, the Disk II for slot 6 ($C0E0-$C0EF, its boot ROM at $C600), and its own
 *   switches, and counts $C019's vertical blank in the CPU's cycles (65 a line, the mode's own). page_lines()
 *   gives what each address's cycle carries: A0-A23 $00C0xx and the answering card's ID on PS0-PS3 (hw/design.md's
 *   table), or for an internal slot ROM read the RAM card's bank $0E
 *
 * No wait state in the mode: a 1 MHz cycle needs none, and the Disk II's cycle-counted loops count their I/O
 * accesses as one cycle each, as on a IIe. The bridge's registers, the I/O region, the top megabyte and the RAM
 * above bank $0E are out of the CPU's sight (no address reaches them); the boot shadow never acts there.
 *
 * The diagnostics' faults (0.5.0; oo-2's hw/design.md, "Fault injection for the diagnostics", stages 1, 2, 3 and
 * 7): test-only hooks, compiled into the testhooks variant alone (EMU_FAULT_HOOKS, cmake/variants.cmake), each one
 * a real bridge's: set_faults() with a Faults record, all off by default. They outlast a reset (a stuck bit stays
 * stuck) and go with the machine.
 *
 * A raised IRQ (0.8.0, the same variant; the test API's spurious_irq() and module_irq()): raise_irq() pulls /IRQ
 * once, as a card would, and says what the poll sees: no card (IV_SPURIOUS: a card that let go between /IRQ and
 * the fetch, so the vector is entry 15's), or ID n's line low (IRQL, IRQH and IRQWHO show it too, and the vector is
 * entry n's, though the card's own registers say nothing). It is held, whatever the I flag, until the CPU fetches an
 * IRQ vector, native mode's $00FFEE after its poll or emulation mode's $00FFFE (BRK's too: the bridge can't tell them
 * apart), or a reset; then it is gone. The bridge's own line in the poll, ID $D's, stays the timebase's.
 *
 * Revision 6 (0.9.0, 0.10.0; oo-2's hw/design.md at main 97adac7 with oo-2 PR 58, docs/55-poll-when-low: "Revision 6: the dual-816 card's registers", "Interrupts
 * on the dual-816 card", "Starting CPU 1", "The backplane on the dual-816 card", "The backplane's write queue" and
 * "MONSEL"), `northbridge oo2 rev=6`, with CPU 1 absent (ooe-6502 issue 111), and from 0.11.0 with CPU 1
 * (issue 113: CpuPair, cpu_pair.h). Everything above stays, with these changes:
 *
 *   $06 STATUS   bits 7-4 read 6;  $7F ID  $D6
 *   $40 CPUID    the reader's number: 0 (CPU 1's cycles would read 1)
 *   $41 CPUCTL   RUN1 (bit 0), PARK1 (bit 1), SEEN (bit 6, read: CPU 1 fetched its reset vector since RUN1 was set;
 *                with no CPU 1 it stays 0), PARKED (bit 7, read: RUN1 and PARK1 both set, CPU 1 stopped at the
 *                boundary the FPGA makes, socket or none). Clearing RUN1 frees the locks CPU 1 holds. Reset $00
 *   $42-$43 START1   CPU 1's start address in bank 0; reset $0000
 *   $44 IPI      write: bit n makes CPU n's IPI pending; read: bit 0 the reader's own. $45 IPIACK: any write clears
 *                the reader's (a read $FF). The IPI is ID 0, ahead of every card
 *   $46-$47 ROUTE    bit n sends ID n's interrupt to CPU 1; bits 0 and 13 kept but do nothing; reset $0000
 *   $48-$4B LOCK0-LOCK3  a read takes the lock: 0 the reader has it, 1 it was held (its holder's second read too);
 *                any write drops it. peek() says which, taking nothing. Free at reset
 *   $4C MEMMODEL 1, coherent;  $4D MONSEL  bits 1-0: 0 nothing, 1 CPU 0, 2 CPU 1, 3 nothing; reset 0
 *   $4E-$4F PRIVPG   bit 0 ON, bits 15-1 an even page P; CPU 1's cycles to P go to P + 1 (cpu1_address()), CPU 0's
 *                never, nothing at or above the top megabyte; reset $0000, off
 *
 * Each CPU has its own IVBASE (and the vector its fetch made), TBCTL's MSF, OVR and MSIE, and the latches behind SEC
 * and MS0 (the timebase's); set_reader() says whose, for the bridge and the timebase both, and its IPI and its tick
 * are always in its own poll. MONSEL survives the /RESET pulse that enters
 * Apple IIe mode (or Ctrl-Reset in it), as APPLE does: the mode can't reach $F8D04D to set it again, so only a hard
 * reset clears it. The bridge's and
 * the DMA controller's 4 KB blocks take no wait state and never reach the backplane.
 *
 * The backplane is a bus of its own behind the write queue (backplane_queue.h), which the bridge holds and the
 * decoder sends its cycles to by the route's flags (mark()): a card's I/O register (BP_IO: a write posted, either
 * followed, while the backplane's /IRQ is low or a poll is still due, by the poll, one cycle, and the /IRQ hold), the aperture
 * (BP_APERTURE: a write posted, an even byte joining its odd one), the live poll's reads (POLL: IRQL, IRQH,
 * IRQWHO and the native IRQ vector's fetch: no wait state, but they wait as an I/O read does for what is queued and
 * the poll that is due, so they read what revision 5's fresh poll would) and, with MONSEL 1, CPU 0's RAM and flash cycles (COPY: each copied after it, the CPU waiting for
 * the copy). The others never reach the backplane (HIDDEN), so the Console card isn't told of them. In Apple IIe mode
 * nothing is queued: CPU 0's cycles go as on revision 5, its RAM reads hidden but with MONSEL 1.
 *
 * Interrupts (cpu_irq(), which the decoder asks instead of OR-ing the wires): CPU 0's /IRQ is its IPI, its tick, DMA's
 * ID if ROUTE sends it to CPU 0, or a backplane card's ROUTE sends there while no hold is on (the poll after its last
 * I/O access not yet made). IRQL and IRQH show the whole poll, live, with bit 0 the reader's IPI and IRQH's bit 5 its
 * tick; IRQWHO and the vector only what is sent to the reader. The live poll's view of the backplane's cards (live())
 * is what the FPGA last polled: it is polled again in each backplane cycle left free and by the poll after an I/O
 * access, so while the backplane is busy it lags, as the board's does while a posted write is on its way to the card
 * it clears (the card's own model takes the write at once). The hold is what keeps that lag off /IRQ.
 *
 * CPU 1 (0.11.0, ooe-6502 issue 113; "Starting CPU 1" and "The backplane on the dual-816 card"): the decoder says which
 * CPU makes the cycles (set_reader(), by Decoder::select_cpu()), and CpuPair reads RUN1 and PARK1 (cpu1_control()).
 * CPU 1's reset vector fetch, $00FFFC-$00FFFD, is answered with START1 (no wait state, never on the backplane), and
 * its first byte sets SEEN. CPU 1's I/O and aperture reads take 4 cycles where CPU 0's take 2 (CPU1_READ_WAIT more
 * wait states), its writes as CPU 0's.
 *
 * A CPU's internal cycles (0.12.0, ooe-6502 issue 114): on revision 6, in native and Apple IIe mode alike, they
 * never reach the backplane either (internal_shown()), so with MONSEL 0 the front panel's lights show no cycle of a CPU running in
 * RAM, and with MONSEL 1 or 2 they show that CPU's accesses alone, as its copies.
 *
 * Revision 7 (0.15.0, ooe-6502 issue 165; oo-2's hw/design.md at main 88d8830, "Revision 7: the multiplier and
 * divider", and backplane.inc's NB_MD names), `northbridge oo2 rev=7`: revision 6 in everything (dual() is true for
 * both), with ID $D7, STATUS's bits 7-4 reading 7, and the unit at NB + $100-$17F, one copy for each CPU at the same
 * address (md_[reader_], as IVBASE's). The machine's switch (MachineOptions::muldiv, on by default) off builds
 * revision 6 itself from the same line, so the unit off is revision 6 exactly. The block (size() 0x180 on revision 7;
 * $080-$0FF read $FF as every free offset):
 *
 *   $100-$10F MDA    operand A, 128 bits, read/write; reset 0
 *   $110-$117 MDB    operand B, 64 bits, read/write; reset 0. The write of its high byte at the width, $110 + N/8 - 1,
 *                    starts the operation, after the byte lands; no other write starts one
 *   $118-$11F        free: $FF, writes dropped
 *   $120-$12F MDP    the product, 2N bits; MDQ the quotient ($120, N bits), MDREM the remainder ($128, N bits); the
 *                    bytes past the result read 0; read only; reset 0
 *   $130 MDCTL       WIDTH (bits 1-0: 16, 32, 64 bits; a 3 written keeps the width), DIV (bit 7); bits 6-2 read 0
 *   $131 MDST        DZ (bit 0), OVF (bit 1) of the last operation, each start clearing both; read only
 *   $132-$17F        reserved: $FF, writes dropped
 *
 * Unsigned and exact (start_md()): a multiply is A's low N bits times B's; a divide A's low 2N bits by B's low N,
 * quotient and remainder. Divide by 0: DZ, the quotient all ones in N bits, the remainder A's low N bits. A quotient
 * that would need more than N bits (B not 0, the dividend's high N bits B or more): OVF, the quotient all ones, the
 * remainder 0. No read has a side effect.
 *
 * The time (the spec's estimate, at the 71.59 MHz master's ticks, MD_TICKS_PER_CYCLE to a CPU cycle, from the end of
 * the cycle that writes B's high byte): a multiply MD_MUL_TICKS, a divide 1 + N ticks. The results are made at the
 * start; what the time does is RDY: each cycle of the CPU's own to the block while its operation runs, a read or a
 * write, is held (Route::RDY, which the decoder asks rdy_wait() about after any DMA cycle, as it asks the queue's
 * poll_wait()) until the operation's end, so it ends no earlier than ceil(ticks / 7) cycles after the start's. The
 * other CPU's copy never waits for it. Only the CPUs reach the block: DMA's cycles (master_route()) and an external
 * master's (external_route()) reach none of the bridge's registers, so read $FF and drop writes there, as before.
 */

#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "emu_build_config.h" // EMU_FAULT_HOOKS, by the variant (cmake/variants.cmake)
#include "backplane_bridge.h"
#include "decoder.h"
#include "device.h"
#include "ds3231.h"

namespace ooe::emu
{
    class Oo2Bridge : public Device, public NorthBridge, public MirrorSource, private Scheduler
    {
    public:
        // The map (backplane.inc's OO-2 part, oo-2 main 9c2c3e4).
        static constexpr uint32_t BANK = 0x10000;
        static constexpr uint32_t TOPMB = 0xF00000;
        static constexpr uint32_t VIDEO_APERTURE = 0xF00000;
        static constexpr uint32_t IO_BASE = 0xF80000;
        static constexpr uint32_t IO_SIZE = 0x10000;
        static constexpr uint32_t IO_BLOCK = 0x1000; ///< a module ID's block
        static constexpr uint32_t TOPMB_FREE = 0xF90000;
        static constexpr uint32_t ROM_BASE = 0xFC0000;
        static constexpr uint32_t ROM_FIXED = 0xFF0000;
        static constexpr uint32_t FLASH_SIZE = 0x200000;
        static constexpr uint32_t FLASH_PAGE_SIZE = 0x10000;
        static constexpr unsigned FLASH_PAGES = FLASH_SIZE / FLASH_PAGE_SIZE;
        static constexpr unsigned SLOTS = 3;
        static constexpr uint32_t BANK0_SYS = 0x00F800; ///< bank 0's system area, $00F800-$00FFFF
        static constexpr uint16_t IRQ_VECTOR = 0xFFEE; ///< native mode's IRQ vector: the fetch the bridge answers
        static constexpr uint16_t EMU_IRQ_VECTOR = 0xFFFE; ///< emulation mode's, IRQ's and BRK's: memory's

        // Its block: module D, at IO_BASE + $D000.
        static constexpr uint8_t MODULE = 0xD;
        static constexpr uint32_t REGISTERS = MODULE * IO_BLOCK; ///< in Space::Io
        static constexpr uint32_t IVBASEL = 0x00, IVBASEH = 0x01, IRQWHO = 0x02, BOOTCTL = 0x04,
                                  MODE = 0x05, STATUS = 0x06, RTCCTL = 0x07, IRQL = 0x08, IRQH = 0x09,
                                  ROMPG0 = 0x0A, ROMCTL = 0x0D, SEC = 0x10, RTCREG = 0x17, RTCDATA = 0x18,
                                  RNGST = 0x19, RNGCNT = 0x1A, RNGDATA = 0x1B, MSSL = 0x1C, MSSH = 0x1D,
                                  TBCTL = 0x28, MS0 = 0x29, TBSUBL = 0x2D, TBSUBH = 0x2E, MIRCTL = 0x2F,
                                  TBDIVL = 0x30, TBDIVH = 0x31, ID = 0x7F;
        static constexpr uint8_t ID_V5 = 0xD5;
        static constexpr uint8_t ID_V6 = 0xD6; ///< revision 6: the dual-816 card's
        static constexpr uint8_t ID_V7 = 0xD7; ///< revision 7: revision 6 with the multiplier and divider

        // Revision 6's registers (hw/design.md, "Revision 6: the dual-816 card's registers"), as backplane.inc names
        // them; on revision 5 they read $FF, as every free offset.
        static constexpr uint32_t CPUID = 0x40, CPUCTL = 0x41, START1L = 0x42, START1H = 0x43, IPI = 0x44,
                                  IPIACK = 0x45, ROUTEL = 0x46, ROUTEH = 0x47, LOCK0 = 0x48, MEMMODEL = 0x4C,
                                  MONSEL = 0x4D, PRIVPGL = 0x4E, PRIVPGH = 0x4F;
        static constexpr unsigned LOCKS = 4;
        static constexpr uint8_t CPU_RUN1 = 0x01, CPU_PARK1 = 0x02, CPU_SEEN = 0x40, CPU_PARKED = 0x80;
        static constexpr uint8_t LOCK_TAKEN = 0x00, LOCK_HELD = 0x01;
        static constexpr uint8_t MEMMODEL_COHERENT = 0x01;
        static constexpr uint8_t MONSEL_NONE = 0, MONSEL_CPU0 = 1, MONSEL_CPU1 = 2, MONSEL_BITS = 0x03;
        static constexpr uint16_t PRIVPG_ON = 0x0001;
        static constexpr uint8_t IPI_MODULE = 0x0; ///< the IPI's ID in the poll, the highest priority

        // Revision 7's multiplier and divider (hw/design.md, "Revision 7: the multiplier and divider"), as
        // backplane.inc names them; on revisions 5 and 6 the block reads $FF.
        static constexpr uint32_t MD_BLOCK = 0x100, MD_END = 0x180; ///< the unit's block, $100-$17F
        static constexpr uint32_t MDA = 0x100, MDB = 0x110, MDP = 0x120, MDQ = 0x120, MDREM = 0x128, MDCTL = 0x130,
                                  MDST = 0x131;
        static constexpr unsigned MDA_BYTES = 16, MDB_BYTES = 8, MDP_BYTES = 16;
        static constexpr uint8_t MD_WIDTH = 0x03, MD_W16 = 0x00, MD_W32 = 0x01, MD_W64 = 0x02, MD_MUL = 0x00,
                                 MD_DIV = 0x80, MD_DZ = 0x01, MD_OVF = 0x02;
        /// The spec's figures, *estimated, not built*: the master's ticks to a CPU cycle, and a multiply's ticks (a
        /// divide's are 1 + N: one to check for divide by zero and overflow, then a quotient bit a tick).
        static constexpr unsigned MD_TICKS_PER_CYCLE = 7, MD_MUL_TICKS = 4;
        static constexpr unsigned CPUS = 2;
        static constexpr uint8_t BOOT_SHADOW = 0x01, STATUS_BOOTSEL = 0x01, STATUS_POWERON = 0x02, ROM_FLWE = 0x01;
        static constexpr uint8_t MODE_APPLE = 0x01; ///< MODE's APPLE; bit 2, SNES, is reserved
        /// Apple IIe mode's $C000 page in Space::Io: past the 64 KB of 4 KB blocks (AppleIo, $C000-$CFFF).
        static constexpr uint32_t APPLE_PAGE = IO_SIZE;
        static constexpr uint32_t APPLE_ROM = 0x0EC000; ///< the IIe ROM image, $C000-$FFFF of bank $0E
        /// The `apple` domain: 64 cycles of 280 master ticks and a 65th of 320, a line of 65 cycles in 18,240.
        static constexpr uint64_t APPLE_LINE_TICKS = 18'240;
        static constexpr uint8_t USB_MODULE = 0xB, DISK2_MODULE = 0xC, NO_CARD = 0xF; ///< PS0-PS3 in the mode
        static constexpr uint8_t IRQWHO_NONE = 0x80;
        static constexpr uint8_t IV_ENTRY = 4;     ///< bytes a vector table entry: a JML
        static constexpr uint8_t IV_SPURIOUS = 15; ///< the entry no card has
        static constexpr uint16_t IVBASE_RESET = 0xFF80;
        static constexpr uint8_t IVBASE_ALIGN = 0xC0; ///< IVBASEL's bits that are kept: a 64-byte table
        static constexpr uint8_t REVISION = 5; ///< the frozen kits' (`northbridge oo2`)
        static constexpr uint8_t REVISION_6 = 6; ///< the dual-816 card's (`northbridge oo2 rev=6`)
        static constexpr uint8_t REVISION_7 = 7; ///< revision 6 with the multiplier and divider (`rev=7`)
        static constexpr uint8_t DMA_MODULE = 0x8;      ///< the DMA controller's block: the CPU card's too
        static constexpr uint8_t EXTERNAL_MODULE = 0xE; ///< PS0-PS3 in the external grant and an external master's cycles

        // The built-in wait states (hw/design.md, "Wait states and the read budget").
        static constexpr uint8_t IO_WAIT = 1;
        static constexpr uint8_t ROM_READ_WAIT = 1;
        static constexpr uint8_t FLASH_DMA_WAIT = 1; ///< a flash read by DMA, as the CPU's
        static constexpr uint8_t APERTURE_READ_WAIT = 1; ///< an aperture read, the CPU's or DMA's; a write none
        /// Revision 6: CPU 1's I/O or aperture read takes this many cycles more than CPU 0's (4 against 2).
        static constexpr uint8_t CPU1_READ_WAIT = 2;
        static constexpr uint16_t RESET_VECTOR = 0xFFFC; ///< CPU 1's is START1 (revision 6)
        static constexpr uint32_t FLASH_MASK = FLASH_SIZE - 1; ///< a flash offset: 21 bits

        /// `bootsel`: /BOOTSEL held at every reset (the bus spy loaded RAM): the shadow starts off.
        /// `rtc`: the DS3231 on the CPU card; nullptr, a new one at 2000-01-01 00:00:00 (as revision 4's).
        /// `revision`: REVISION (5), REVISION_6 or REVISION_7.
        explicit Oo2Bridge(bool bootsel = false, std::shared_ptr<Ds3231> rtc = nullptr, uint8_t revision = REVISION)
            : bootsel_(bootsel),
              revision_(revision == REVISION_6 || revision == REVISION_7 ? revision : REVISION), shadow_(!bootsel),
              clock_(false, std::move(rtc))
        {
        }

        /// The decoder whose cards the interrupt poll reads, and whose timeline the timebase keeps. Not owned;
        /// after the bridge is mapped on it (Machine::build's bind).
        void attach(Decoder *decoder)
        {
            decoder_ = decoder;
            clock_.attach_time(&decoder->timeline(), this);
            apple_io_.attach(decoder); // $C019's cycles, the ROM image's bytes
        }

        // Device: its 128 bytes of registers (revision 7: with the unit's block, $100-$17F), and the timebase's time.
        size_t size() const override { return muldiv() ? MD_END : 0x80; }
        uint8_t read(uint32_t offset) override;
        uint8_t peek(uint32_t offset) const override;
        void write(uint32_t offset, uint8_t data) override;
        /// ID $D: the timebase's tick (MSF with MSIE); and, in the testhooks variant, a raised IRQ (raise_irq()).
        bool irq() const override
        {
#ifdef EMU_FAULT_HOOKS
            if (raised_ != NOT_RAISED)
                return true;
#endif
            return clock_.irq();
        }
        bool timed() const override { return true; }
        bool scheduled() const override { return true; }
        void advance_to(timebase::Tick t) override { clock_.advance_to(t); }
        timebase::Tick next_event() const override { return clock_.next_event(); }

        // NorthBridge.
        Route route(uint16_t cpu_addr, bool vector_pull, bool write) const override
        {
            return route_long(cpu_addr, 0, vector_pull, write);
        }
        Route route_long(uint32_t cpu_addr, uint8_t status, bool vector_pull, bool write) const override;
        void vector_fetch_long(uint32_t addr, uint8_t status, uint8_t last_write) override;
        /// A hard reset: APPLE cleared, everything at its reset value.
        void reset() override;
        /// A /RESET pulse: in Apple IIe mode (entering it, Ctrl-Reset) APPLE kept, the IIe's switches reset, the
        /// shadow left off, the timebase's counter running; in native mode a hard reset's, as before.
        void reset_pulse() override;
        /// MODE's APPLE was just set: the pulse it makes. Taken once.
        bool take_reset() override
        {
            const bool r = reset_wanted_;
            reset_wanted_ = false;
            return r;
        }
        /// The CPU's clock in Apple IIe mode, whole Hz (the `apple` domain's: 1,020,484); 0 in native mode.
        uint32_t clock_hz() const override
        {
            return apple() ? static_cast<uint32_t>(timebase::MASTER_HZ.num * 65 /
                                                   (timebase::MASTER_HZ.den * APPLE_LINE_TICKS))
                           : 0;
        }
        /// Apple IIe mode's $C000 page's lines: `offset` from $C000.
        std::pair<uint32_t, uint8_t> page_lines(uint32_t offset, bool write) const override;
        /// (issue 123's C2) Every route but Apple IIe mode's, whose map follows the IIe's switches, is a page's.
        bool route_cacheable() const override { return !apple(); }
        uint8_t memory_select(Master master) const override
        {
            return master == Master::Cpu ? MODULE : master == Master::Dma ? DMA_MODULE : EXTERNAL_MODULE;
        }
        Route master_route(uint32_t physical, uint8_t space, bool write) const override;
        /// M5: an external master's cycle (the Console card's EXAM and DEP, after its grant), as the backplane
        /// carries it: below the top megabyte the RAM; with /TOPRAM the RAM under it; the aperture, a read one wait
        /// state; an I/O cycle at $F8xxxx to the card A12-A15 name, with the I/O wait state, except the CPU card's
        /// own blocks (the bridge's and the DMA controller's), which answer no backplane cycle; the reserved range
        /// and the flash answer nothing either (a read $FF).
        Route external_route(uint32_t physical, bool topram, bool write) const override;

        // MirrorSource and the mirror's fly-by: the timebase's, held inside (channel 7, CARD $0D).
        bool mirror_request() const override { return clock_.mirror_request(); }
        uint8_t dack_read(bool tc) override { return clock_.dack_read(tc); }
        IoSpace io_space() const override { return IoSpace{IO_BASE, IO_SIZE, IO_BLOCK}; }
        bool rom_space() const override { return true; }
        /// Revision 6: the backplane's write queue (backplane_queue.h); revision 5's backplane is the CPU's bus.
        BackplaneQueue *backplane() override { return dual() ? &queue_ : nullptr; }
        /// Revision 6: CPU `cpu`'s /IRQ ("Interrupts on the dual-816 card"): its own IPI, its own tick, DMA's ID
        /// if ROUTE sends it there, or a backplane card's ROUTE sends it there while no hold is on.
        bool cpu_irq(unsigned cpu, uint64_t cycle) const override;
        uint64_t irq_steady_until(unsigned cpu, uint64_t cycle) const override;
        /// Both CPUs' cpu_irq() at `cycle`, the cards' lines and the live poll read once for the two (R118-1).
        void cpu_irqs(uint64_t cycle, bool &cpu0, bool &cpu1) const override;
        /// Revision 6: a card on the backplane pulls /IRQ (whichever CPU ROUTE sends it to), so a poll is due after
        /// an I/O access (the poll only while /IRQ is low: the owner, 2026-12-26).
        bool backplane_irq() const override;

        /// Revision 6: the CPU making the accesses from now, 0 or 1, for the bridge's registers and the timebase's
        /// copies together (Decoder::select_cpu(); with one CPU always 0).
        void set_reader(unsigned cpu) override
        {
            reader_ = cpu % CPUS;
            clock_.set_reader(reader_);
        }
        unsigned reader() const { return reader_; }
        /// Revision 6, in native and Apple IIe mode alike: a CPU's internal cycle never leaves the CPU card (ooe-6502
        /// issue 114; R120-4).
        bool internal_shown() const override { return !dual(); }
        /// Revision 7: the cycles CPU `cpu`'s cycle to its own copy of the unit's block, starting at bus cycle `n`,
        /// waits by RDY for the operation running there to end (Route::RDY's).
        unsigned rdy_wait(uint64_t n, unsigned cpu) const override
        {
            const uint64_t done = md_[cpu % CPUS].done;
            return done > n + 1 ? static_cast<unsigned>(done - n - 1) : 0u;
        }
        /// Revision 6: RUN1 and PARK1 (NorthBridge::CPU1_RUN, CPU1_PARK, the same bits as CPUCTL's), for CpuPair.
        uint8_t cpu1_control() const override { return static_cast<uint8_t>(cpuctl_ & (CPU_RUN1 | CPU_PARK1)); }

        /// The bridge's revision: 5, 6 (the dual-816 card's), or 7 (6 with the multiplier and divider).
        uint8_t revision() const { return revision_; }
        /// The dual-816 card's bridge: revision 6, or 7, which keeps all of 6.
        bool dual() const { return revision_ >= REVISION_6; }
        /// Revision 7: the multiplier and divider are there.
        bool muldiv() const { return revision_ == REVISION_7; }
        /// Revision 6's CPUCTL as CPU 0 reads it, START1, ROUTE, MONSEL and PRIVPG.
        uint8_t cpuctl() const;
        uint16_t start1() const { return start1_; }
        uint16_t route_mask() const { return route_; }
        uint8_t monsel() const { return monsel_; }
        uint16_t private_page() const { return privpg_; }
        /// Revision 6: CPU `cpu`'s IPI is pending.
        bool ipi_pending(unsigned cpu) const { return ipi_[cpu % CPUS]; }
        /// Revision 6: CPU 1 fetched its reset vector since RUN1 was set (SEEN). Only CPU 1's fetch makes it so
        /// (vector_fetch_long()); with no CPU 1, SEEN stays 0.
        void cpu1_seen()
        {
            if (cpuctl_ & CPU_RUN1)
                seen_ = true;
        }
        /// Revision 6: A0-A23 of CPU 1's cycle to `a`, after the private page (PRIVPG): page P's cycles go to
        /// page P + 1 while PRIVPG's ON is set and P is below the top megabyte. CPU 0's are never switched.
        uint32_t cpu1_address(uint32_t a) const
        {
            const uint32_t page = static_cast<uint32_t>(privpg_ & ~PRIVPG_ON) << 8;
            if ((privpg_ & PRIVPG_ON) && page < TOPMB && (a & 0xFFFE00u) == page)
                return a | 0x100u;
            return a;
        }

        /// The boot shadow is on (BOOTCTL's SHADOW).
        bool shadow() const { return shadow_; }
        /// Apple IIe mode: MODE's APPLE, which AMODE follows.
        bool apple() const { return (mode_ & MODE_APPLE) != 0; }
        /// The IIe's $C000 page and soft switches, which the machine maps at APPLE_PAGE and wires to the USB card
        /// and the Disk II.
        AppleIo &apple_io() { return apple_io_; }
        const AppleSwitches &apple_switches() const { return apple_io_.switches(); }
        /// The flash page slot `n` (0-2) shows.
        uint8_t page(unsigned n) const { return rompg_[n % SLOTS]; }
        /// ROMCTL's FLWE.
        bool flash_writable() const { return (romctl_ & ROM_FLWE) != 0; }
        /// IVBASE: where the vector table is in bank 0 (CPU `cpu`'s own, on revision 6).
        uint16_t ivbase(unsigned cpu = 0) const { return ivbase_[cpu % CPUS]; }
        /// The interrupt poll as IRQL (bits 0-7) and IRQH (8-15) read it: bit n 0 while ID n interrupts. Taken
        /// from the cards as they were last caught up.
        uint16_t poll() const;
        /// The ID the poll vectors to now: the lowest interrupting, or IV_SPURIOUS for none. On revision 6 only
        /// the interrupts sent to the reading CPU (its IPI, its tick and the IDs ROUTE sends it).
        uint8_t poll_id() const;
        /// The timebase, the RTC and the random source: revision 4's model, held here (its registers at
        /// their offsets; set_clocks(), set_rng_chip(), rtc(), describe_clock() and the test hooks are its).
        BackplaneBridge &clock() { return clock_; }
        const BackplaneBridge &clock() const { return clock_; }

#ifdef EMU_FAULT_HOOKS
        /// The timebase's faults, carried from the OO-1's (its BridgeFault, test/host's fault_devices.h).
        enum class TimebaseFault : uint8_t
        {
            None,
            MsfNeverSet,      ///< TBCTL reads MSF clear, whatever the timebase does
            MsfNotClearedBy1, ///< a 1 written to TBCTL's MSF leaves it set
            MssNotRestarted,  ///< MSS the free-running count modulo 1,000, latched by SEC, never the DS3231's second
        };
        /// Test-only: a bridge with faults (the diagnostics' stages 1, 2, 3 and 7). Each field's default is none.
        struct Faults
        {
            /// Stage 1: ROMPG0-ROMPG2's bits stuck, by slot: the page a slot shows, and reads back, is
            /// (written AND rompg_and) OR rompg_or, in bits 4-0.
            std::array<uint8_t, SLOTS> rompg_and{0xFF, 0xFF, 0xFF}, rompg_or{0, 0, 0};
            /// Stage 2: BOOTCTL's SHADOW stuck at 1: a 0 written is ignored, so bank 0's reads stay the flash's.
            bool shadow_stuck{false};
            /// Stage 3: the bank-byte latch's bits stuck: a CPU cycle's A16-A23 are (bank AND bank_and) OR
            /// bank_or. The CPU's cycles only (route_long(), and so peek_long()); a bus master drives its own.
            uint8_t bank_and{0xFF}, bank_or{0};
            /// Stage 7: the poll's lines stuck low, a bit an ID: IRQL, IRQH, IRQWHO and the vector see those IDs
            /// interrupting whatever their cards do (/IRQ itself is the cards').
            uint16_t poll_low{0};
            /// Stage 7: IRQWHO reads (its value AND irqwho_and) OR irqwho_or; the vector stays the poll's.
            uint8_t irqwho_and{0xFF}, irqwho_or{0};
            /// Stage 7: RTCCTL's BUSY stuck at 1.
            bool rtc_busy{false};
            /// Stage 7: the timebase's.
            TimebaseFault timebase{TimebaseFault::None};
        };
        void set_faults(const Faults &f)
        {
            faults_ = f;
            route_changed(); // the bank latch's and the flash pages' stuck bits
        }
        const Faults &faults() const { return faults_; }

        /// Test-only (0.8.0): /IRQ pulled once, the poll seeing ID `id` (0-$E) interrupting, or no card for
        /// IV_SPURIOUS (or any ID above it); held until the CPU's next IRQ vector fetch, or a reset. One at a time: a
        /// second replaces the first.
        void raise_irq(uint8_t id) { raised_ = id < IV_SPURIOUS ? id : IV_SPURIOUS; }
        /// A raised IRQ still held: not yet fetched.
        bool irq_raised() const { return raised_ != NOT_RAISED; }
#endif

    private:
        /// The carried model's registers: RTCCTL, SEC-YEAR, RTCREG, RTCDATA, the random source's, MSS, TBCTL,
        /// MS0-MS3, TBSUB, MIRCTL, TBDIV.
        static bool clock_register(uint32_t offset)
        {
            return offset == RTCCTL || (offset >= SEC && offset <= MSSH) || (offset >= TBCTL && offset <= TBDIVH);
        }
        /// Scheduler, for the carried model: its catch-ups and reschedules are this device's.
        void reschedule(const Device &) override { Device::reschedule(); }
        void bring_up(const Device &) override { catch_up_self(); }

        /// Revision 5's route, which revision 6 marks (mark()).
        Route route_v5(uint32_t cpu_addr, uint8_t status, bool vector_pull, bool write) const;
        /// Revision 6: the CPU module `id`'s interrupt goes to (ROUTE; the IPI and the tick are each CPU's own).
        unsigned target(uint8_t id) const
        {
            return id != IPI_MODULE && id != MODULE && (route_ >> id & 1u) ? 1u : 0u;
        }
        /// Revision 6: the flags of a native-mode route `r` (Route::BP_IO and the rest), its wait states as the
        /// dual-816 card has them.
        Route mark(Route r, bool write) const;
        /// Revision 6's own registers back to their reset values (a hard reset, and Apple IIe mode's pulse).
        void reset_rev6();
        /// Revision 6's registers, `$40`-`$4F`, as a peek sees them (a LOCKn read's 0 or 1, the lock not taken).
        uint8_t peek_rev6(uint32_t offset) const;
        void write_rev6(uint32_t offset, uint8_t data);

        /// Revision 7: one CPU's copy of the multiplier and divider.
        struct MulDiv
        {
            std::array<uint8_t, MDA_BYTES> a{};
            std::array<uint8_t, MDB_BYTES> b{};
            std::array<uint8_t, MDP_BYTES> result{}; ///< MDP, or MDQ and MDREM
            uint8_t ctl{0};                           ///< MDCTL: DIV, WIDTH
            uint8_t st{0};                            ///< MDST: OVF, DZ
            uint64_t done{0};                         ///< the bus cycle its operation ends: RDY held before
        };
        std::array<MulDiv, CPUS> md_{};
        /// The reader's copy's byte at `offset` ($100-$17F).
        uint8_t peek_md(uint32_t offset) const;
        void write_md(uint32_t offset, uint8_t data);
        /// The operation B's high byte starts, on the reader's copy, MDCTL and A as they are.
        void start_md();

        bool bootsel_;
        uint8_t revision_;
        bool fresh_{true};     ///< no reset yet: the first is the power-on one
        bool poweron_{true};   ///< STATUS's POWERON: the last reset was the power-on one
        bool shadow_;
        std::array<uint8_t, SLOTS> rompg_{1, 2, 3};
        uint8_t romctl_{0};
        std::array<uint16_t, CPUS> ivbase_{IVBASE_RESET, IVBASE_RESET}; ///< one for each CPU on revision 6
        uint8_t mode_{0};            ///< MODE: APPLE
        bool reset_wanted_{false};   ///< APPLE just set: the pulse not yet made
        AppleIo apple_io_;           ///< Apple IIe mode's $C000 page and switches
        /// The IRQ vector the last poll gave, each CPU's.
        static constexpr uint16_t NO_VECTOR = IVBASE_RESET + IV_SPURIOUS * IV_ENTRY; ///< before any poll: entry 15's
        std::array<uint16_t, CPUS> vector_{NO_VECTOR, NO_VECTOR};
        // Revision 6's (reset_rev6()).
        unsigned reader_{0};         ///< the CPU making the access (set_reader())
        uint8_t cpuctl_{0};          ///< RUN1, PARK1
        bool seen_{false};           ///< SEEN
        uint16_t start1_{0};
        std::array<bool, CPUS> ipi_{};
        uint16_t route_{0};
        static constexpr uint8_t FREE = 0xFF;
        std::array<uint8_t, LOCKS> lock_{FREE, FREE, FREE, FREE}; ///< each of LOCK0-LOCK3's holder, or FREE
        uint8_t monsel_{MONSEL_NONE};
        uint16_t privpg_{0};
        BackplaneQueue queue_;
        /// The live poll's view of the backplane's cards (bit n: ID n interrupting), as the FPGA last polled them:
        /// in each backplane cycle left free, and in the poll after an I/O access, so it lags while the backplane is
        /// busy, as the board's does while a posted write hasn't reached its card. A cache of what live() works
        /// out, so mutable.
        mutable uint16_t live_{0};
        mutable uint64_t live_at_{0}; ///< the bus cycle it was polled in
        /// The backplane's cards interrupting now, and the CPU card's own lines: ID 8 (DMA) and ID D (the reader's
        /// tick), bit n for ID n.
        void lines_now(uint16_t &cards, uint16_t &own) const;
        /// DMA's line (the CPU card's own ID 8), as lines_now() gives it, without the cards'.
        bool dma_line() const;
        /// The decoder's mappings with a wired IRQ, by module, listed once (wire()) so that each IRQ check walks only
        /// them (ooe-6502 issue 123, C1). Mappings are only ever added: the list is made again when there are more.
        struct Wired
        {
            const Device *device;
            uint8_t module;
        };
        void wire() const
        {
            if (decoder_->mappings().size() != wired_from_)
                rewire();
        }
        void rewire() const;
        mutable std::vector<Wired> wired_;
        mutable std::vector<const Device *> dma_wired_; ///< those on DMA's ID (not the bridge's own)
        mutable size_t wired_from_{~size_t{0}};       ///< the count of mappings they were listed from
        /// Revision 6: the live poll's view of the cards at bus cycle `cycle` (live_).
        uint16_t live(uint64_t cycle) const;
        Decoder *decoder_{nullptr};
        BackplaneBridge clock_; ///< revision 4's timebase, RTC and random source
#ifdef EMU_FAULT_HOOKS
        /// The page slot `slot` (0-2) shows, its stuck bits applied.
        uint8_t slot_page(uint32_t slot) const
        {
            return static_cast<uint8_t>(((rompg_[slot] & faults_.rompg_and[slot]) | faults_.rompg_or[slot]) &
                                        (FLASH_PAGES - 1));
        }
        /// A clock register's byte as the faults leave it (`v` the model's).
        uint8_t clock_fault(uint32_t offset, uint8_t v) const;
        Faults faults_;
        uint16_t mss_{0}; ///< MssNotRestarted's MSS, latched by SEC
        static constexpr uint8_t NOT_RAISED = 0xFF;
        uint8_t raised_{NOT_RAISED}; ///< raise_irq()'s ID (IV_SPURIOUS: no card's), until the vector fetch
#else
        uint8_t slot_page(uint32_t slot) const { return rompg_[slot]; }
#endif
    };
} // namespace ooe::emu
