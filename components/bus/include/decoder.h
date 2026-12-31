#pragma once

/**
 * @file decoder.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief Address decoding: CPU address -> north bridge -> device.
 * @version 0.33.0
 * @date 2026-12-31
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The W65C02S drives only A0-A15; the north bridge decides what an access
 * reaches (hw/design.md). So it is a pluggable NorthBridge: CPU address in,
 * a Route out. The default sends everything to memory with A16-A23 low,
 * which is exactly a machine with no banking; the backplane's bridge
 * (backplane_bridge.h) adds the windows, ROM space and the I/O hole.
 *
 * A route names one of two address spaces, because the backplane's north
 * bridge reaches more than memory (hw/design.md, "The new bus"):
 *
 * - Memory: the 24-bit physical address space, A0-A23, which memory answers
 *   by address with /MEM low: on the backplane RAM at 000000-0FFFFF, the
 *   video card's aperture at E00000-E0FFFF and the flash, ROM A at
 *   F00000-F7FFFF and ROM B, the cartridge, at F80000-FFFFFF.
 * - Io: the 2 KB I/O hole, CPU $C000-$C7FF, decoded ahead of the windows;
 *   module n's 128-byte block is at n x $80. /MEM is high on these cycles,
 *   so no memory answers them, whatever the address lines hold.
 *
 * Space::Flash is a name for the flash's megabyte of memory space:
 * bus_address(Space::Flash, o) is memory F00000 + o, so a window's ROM
 * block b is physical F00000 + b x $4000.
 *
 * Mappings and routes use bus addresses: the space in bit 24 above a
 * 24-bit offset (bus_address()). A route also says whether the access may
 * write (a window's RO bit), so a write through a read-only window is
 * dropped while poke() still loads it.
 *
 * A W65C816S drives A16-A23 itself (Bus::read_long(), read_cycle()), and
 * every bank, bank 0 included, asks NorthBridge::route_long() with the
 * CPU's pins (VDA, VPA and E, BusCycle::STATUS_*). By default bank 0 is
 * the 6502's 64 KB, routed by route() as above (VPB and the vector fetch
 * are bank 0's), and another bank memory at the 24-bit address, A0-A23
 * straight through; the backplane's bridge, an OO-1's, keeps that default:
 * no 65816 sits behind it. The OO-2's bridge (oo2_bridge.h) routes all 16
 * MB itself: the boot shadow in bank 0, the top megabyte's I/O and ROM.
 *
 * The OO-2 (hw/design.md in oo-2, "Emulator") adds what its bridge needs,
 * all on the 65816's path (access_long()), so a 6502's cycles are decoded
 * as before:
 *
 * - The I/O space's geometry comes from the bridge (NorthBridge::io_space()):
 *   the OO-1's 2 KB hole of 128-byte blocks at $C000, or the OO-2's 64 KB
 *   of 4 KB blocks at $F80000. The machine file's `space=io` lines are
 *   checked against it, and A0-A23 and PS0-PS3 follow it.
 * - Space::Rom, the CPU card's flash behind the bridge's pages: a space of
 *   its own, 21-bit offsets, which only the bridge's routes reach.
 * - Built-in wait states (Route::wait): the bridge's own, given with the
 *   route (one on an I/O cycle and on a ROM read), added to the card's
 *   /WAIT. Only a cycle with VDA or VPA is an access, so an internal cycle
 *   (an idle()) never takes one. A bus master's routed cycles (below) take
 *   the bridge's too: one on a flash read by DMA.
 * - A bus master's spaces (M3: DMA revision 4's ASPACE and DSPACE): a routed
 *   cycle asks NorthBridge::master_route() where its address goes with its
 *   side's space byte. SPACE_RAM pulls /TOPRAM for a top-megabyte address,
 *   which only a `topram` mapping answers (Space::TopRam, below); SPACE_FLASH
 *   makes the address a 21-bit offset into Space::Rom, read with one wait
 *   state and never written. With neither, the CPU's view as the CPU card
 *   drives it for a master: RAM, the aperture, nothing at the I/O and the
 *   reserved range (/MEM low: no card answers), the ROM's slots and fixed
 *   page. The default bridge (an OO-1's) ignores the spaces: memory at the
 *   address, redirected, as dma_read() and the others reach it.
 * - /TOPRAM: a `topram` mapping (Mapping::topram, the RAM card's part under
 *   the top megabyte) answers in Space::Memory only below TOP_MEGABYTE; its
 *   top-megabyte part is mapped again in Space::TopRam, which no CPU route and
 *   no unrouted master cycle reaches: only a routed cycle with /TOPRAM, and
 *   peek_physical() and write_physical() given the flag.
 * - NOWHERE: a route to it answers nothing (a read $FF, a write lost), for
 *   the top megabyte's reserved range and, until the video card's model,
 *   the aperture.
 * - A cycle the bridge answers itself (Route::driven): the OO-2's native
 *   IRQ vector, IVBASE + 4 x ID, made from the interrupt poll it runs in
 *   the vector fetch's first cycle (NorthBridge::vector_fetch_long(), told
 *   the CPU's pins). No device is read; PS0-PS3 carry the bridge's own ID.
 * - ABORTB (Route::abort): a write the bridge drops and answers with the
 *   CPU's ABORTB (the OO-2's system-area guard, EMUCTL's SYSRO and ABORT).
 *   The decoder keeps it for the CPU's next Bus::take_abort().
 * - physical_long() and module_at_long(): what A0-A23 and PS0-PS3 carry for
 *   a 65816's address now, as access_long() puts them on the backplane (the
 *   OO-2's 4 KB I/O blocks, its ROM and idle cycles), for the debugger.
 * - The OO-2's revision 6 (0.25.0, the dual-816 card's): its backplane is behind a write queue the bridge holds
 *   (NorthBridge::backplane(), backplane_queue.h); a 65816 cycle whose route has Route::QUEUED flags takes its wait
 *   states from the queue (posted writes, reads after what is queued, the poll's wait, MONSEL's copies), and
 *   irq() asks the bridge for CPU 0's /IRQ (NorthBridge::cpu_irq()). last_shown() says whether the CPU's last
 *   cycle reached the backplane, for the Console card.
 * - Two CPUs (0.26.0, the dual-816 card's CPU 1, ooe-6502 issue 113): CpuPair (cpu_pair.h) runs them a whole
 *   instruction at a time on one decoder. select_cpu() says which makes the cycles from there: its time and its last
 *   pins come back, the other's are kept, and the bridge is told (NorthBridge::set_reader()), so its copies of the
 *   registers, the private page and the queue's per-CPU state are that CPU's. irq(cpu) is that CPU's /IRQ. A machine
 *   with one CPU never calls them: cpu() stays 0, and every path is CPU 0's as before.
 * - A CPU's internal cycle (0.27.0, ooe-6502 issue 114): idle() marks it HIDDEN when the bridge has a backplane() and
 *   says it isn't shown (NorthBridge::internal_shown(): revision 6), so last_shown() is false for it.
 * - The pair interleaved cycle by cycle (0.28.0, issue 115): it selects the CPU before each cycle;
 *   memory_write_long() is its lock rule's question; set_lock_holder() its answer to who holds the lock, asked by
 *   the external grant (which waits while either CPU holds it) and the DMA controller.
 * - The lock by bytes (0.31.0, issue 125): LockHolder::by_bytes() and holds_byte(), so DMA's RAM writes wait only for a
 *   byte a CPU holds (oo-2's hw/design.md, "The lock": narrowed DMA).
 * - Apple IIe mode's $C000 page (the OO-2's, 0.23.0): its bridge maps it in
 *   Space::Io past the 64 KB of blocks, and gives the lines each address's
 *   cycle carries (NorthBridge::page_lines(): $00C0xx and the card that
 *   answers it, the USB card's, the Disk II's or the bridge's own).
 *
 * Mappings in one space may overlap; the later one wins, which is how a
 * 4-byte PIA sits inside a 32 KB ROM image on the Apple-1 without splitting
 * the ROM. Reads of unmapped space return $FF (a floating bus is not
 * modelled); writes there are dropped. A mapping larger than its device
 * mirrors it: the device sees the offset modulo its size(), as a chip
 * decodes only its own low address lines.
 *
 * Lookup is a reverse linear scan: a machine has a handful of mappings, so
 * anything cleverer waits for a measurement that says it is needed.
 *
 * Time is bus cycles. Every CPU cycle is exactly one read() or write(), or
 * an idle() while the CPU waits, so the decoder counts them itself and needs
 * no wiring to the CPU. poke() and peek() are not CPU cycles and do not
 * count; a debugger store through write() does, as a Store from the console
 * takes a bus cycle on the board.
 *
 * The scheduler (phase B, B-3). The devices keep the master tick
 * (timebase.h), and the decoder's Timeline puts the CPU's cycles on it: the
 * CPU runs on one clock domain at a time, the machine's own (set_cpu_domains())
 * or a speed picked (set_cpu_rate()), or the one the north bridge's mode fixes
 * (Apple II mode's, NorthBridge::clock_hz() not 0), and the timeline is
 * re-anchored where that changes, at an instruction's end with every device
 * caught up. The CPU sees only whole cycles: a device is brought up to the
 * tick a cycle starts at (Device::advance_to()), never called in the middle
 * of one, and a wait state is a whole cycle.
 *
 * Lazy catch-up on access stays: a timed device (Device::timed()) is caught
 * up to the start of an access's cycle just before the access. The event
 * queue decides the rest: irq(), which the run loop calls after every
 * instruction, catches up each timed device that keeps no events, and a
 * scheduled device (Device::scheduled()) only when
 * its next event (Device::next_event()) is due, a min-heap of (tick, device)
 * holding them. A scheduled device is asked for its next event again after
 * each catch-up and each access to it, and when it says the event moved
 * (Scheduler::reschedule()). sync() catches every timed device up, for a
 * host that reads a device's state between runs.
 *
 * Wait states (/WAIT, hw/design.md "Wait states and the read budget"): a
 * card that needs them pulls the backplane's /WAIT line, and a mapping's
 * `wait` is how many cycles it holds it on every access. On a CPU cycle the
 * north bridge turns /WAIT into RDY, so the access lasts 1 + N cycles; the
 * device is accessed once, at the end, when the CPU takes the data, so a
 * timed device has been brought through the held cycles by then. The DMA
 * controller obeys /WAIT in its grants alike: a memory cycle lasts 1 + the
 * memory's N, and a fly-by, where memory and the card named on PS0-PS3 both
 * answer the one cycle on the one open-drain line, 1 + the longer of the
 * two. The takeover and the poll (below) are the controller's own cycles
 * and take no /WAIT. /WAIT is the only source of wait states: the north
 * bridge's WAIT0-3 are storage that slows nothing (backplane_bridge.h).
 * A word cycle (below) is one cycle too, so one stretch: 1 + the longer
 * of the memory's and the card's /WAIT, once a word.
 *
 * Bus masters (DMA): before every CPU cycle, and every idle one, the
 * decoder offers the bus to its BusMaster, as the board's DMA controller
 * pulls RDY low before any cycle and then takes the bus with BE. The cycles
 * it uses (dma_*()) are real bus cycles, devices and timers included, and
 * the CPU's pending access is held for them like a wait state. They reach
 * memory space only, by physical address, never through the windows. A
 * master that runs alongside the CPU (DMA revision 5, the dual-816 card's:
 * BusMaster::alongside()) is offered a 65816's cycle after it is routed
 * (share_bus()), keeps a clock of its own (own_clock()) and reaches the CPU
 * card's RAM in slots that take none of the CPU's time (slot_read()); the
 * CPU waits only for what it holds: the backplane through the bridge's
 * queue (backplane_queue.h), the flash by the cycles share_bus() returns.
 *
 * Byte and word cycles (hw/design.md, "16-bit transfers", step B4): a byte
 * cycle carries D0-D7 whatever A0 is, memory steering an odd address's
 * byte onto the low lane, which a byte device reached by offset already
 * does. A word cycle (dma_*_word(), the controller's WIDE) is at an even
 * address and carries the even byte on D0-D7 and the odd on D8-D15. The
 * mapping that decodes the even address answers both lanes, as one chip
 * select does on the board, even where a later mapping overlays the odd
 * address; an odd byte past that mapping's end floats ($FF) and its write
 * is dropped. Unmapped, a word reads $FFFF (the backplane's pull-ups) and a
 * write is dropped. Memory (the RAM card, ROM A and ROM B, the video
 * aperture) answers words; a card says in its own hooks
 * (Device::dack_read_word()) whether its data register does. The line
 * that tells byte cycles from word cycles is modelled as the call, and as
 * Access::word and BusCycle::word.
 *
 * DMA requests (hw/design.md, "The DMA controller, revision 2"): a card
 * whose mapping has `drq` (Dreq::Wired) pulls /DREQ, one shared open-drain
 * line, and dreq() is its OR, the timed cards caught up first. In a poll
 * cycle (dma_poll(), /DMA and /IACK low) each requesting card pulls the data
 * line of its module ID: dreq_from(). A grant names the card by its module
 * on PS0-PS3, and dreq_card() is the wired mapping that answers it, its
 * device and its /WAIT. The table from module to mapping is kept as
 * mappings are added, so a take with nothing to do costs no scan.
 *
 * The CPU card may send a memory cycle somewhere other than the address its
 * master asked for: the backplane's bridge sends bank 8 to the video
 * aperture (NorthBridge::redirect()) while MAP's AP8 is set, which it reads
 * on every cycle. The CPU's windows and the DMA controller's cycles go through it, as both
 * are on the CPU card. peek_physical() and write_physical() are that same
 * reach with no cycle counted (the CPU card's view, for tests and tools);
 * peek_bus() and write_bus() are the backplane as a card driving it sees
 * it, with no redirection: the Console card's EXAM and DEP, while the CPU
 * is halted.
 *
 * PS0-PS3 on a memory cycle (Access::module): memory is chosen by address,
 * so the module lines carry the master's own ID, which the bridge gives
 * (NorthBridge::memory_select()): on the backplane D for the CPU, 8 for the
 * DMA controller's memory to memory cycles, and on a fly-by the module the
 * channel's CARD names (the card the grant is for). A
 * bus with no /MEM (no north bridge, as the Apple-1's) shows the mapping's
 * module= instead. Behind a north bridge a memory mapping's module is not
 * used.
 *
 * The CPU reports its own cycles to its observer; the bus master's go to
 * the decoder's (set_dma_observer()), each read or write as it happens (a
 * word cycle once, at its even address, with BusCycle::word set),
 * with last_access() and wait_states() describing it then, so the Console
 * card sees every bus cycle. The cycle taking the bus carries nothing and
 * is not reported: RDY is low but BE is not yet, so the CPU's held address
 * is still on the bus, and granted() lets the card light it as the CPU's.
 * The poll cycle is treated the same: its address lines carry nothing
 * defined, it is not reported to the observer or the bus trace (whose DMA
 * gap it joins), and granted() counts it, so it is lit as the CPU's too.
 *
 * The external grant (the OO-2's, M5: oo-2's hw/design.md, "Taking the bus: the CPU card's grant"). The Console
 * card revision 2 (an ExternalMaster, set_external()) asks for the bus by RDY; the CPU card's arbiter answers at a
 * cycle boundary of a 65816's (access_long(), idle()), before the DMA controller is offered the bus there, so
 * never inside one of its takes, and never while the CPU holds MLB (the cycle about to run has it: a
 * read-modify-write's, which the core gives with its pins). grant_external() makes the cycles: the grant (/MEM
 * high, /DMA and /IACK low, PS0-PS3 $E), the master's take (BE low, PS0-PS3 $E, /MEM and /OE high), its accesses
 * (external_cycle(), each routed by NorthBridge::external_route()), and its idle cycle; then it lets BE and RDY go.
 * They are the CPU's held cycles, as a DMA take's are (wait_states()). The take is made whole at one boundary, so
 * the DMA controller can start none from the grant until RDY is released: it is next offered the bus after it.
 * While the CPU is halted, time stands still (batch 6's point 10): the Console card asks for an untimed grant,
 * whose cycles take no time and go to the trace only. Each of them goes to the grant observer
 * (set_grant_observer(), the Session's trace), with BusCycle::master saying which, last_access() describing it;
 * the DMA observer (the Console card's CPLD) isn't told of them. The 6502's path never grants: an OO-1's CPU card
 * has no arbiter, and its Console card takes no grant.
 */

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "backplane_queue.h"
#include "bus.h"
#include "bus_cycle.h"
#include "device.h"

namespace ooe::emu
{
    constexpr uint32_t PHYSICAL_SPACE = 1u << 24; ///< A0-A23: the size of each space
    /// A0-A19: what the registers still 20 bits wide hold (the Console card's PADDR, SWR and BPADDR).
    constexpr uint32_t ADDRESS_20 = (1u << 20) - 1;
    constexpr uint32_t FLASH_BASE = 0xF00000; ///< ROM A; ROM B, the cartridge, at F80000
    constexpr uint8_t NO_MODULE = 0xFF;
    constexpr unsigned MODULE_IDS = 16; ///< PS0-PS3

    /// A card's DMA request: wired to the backplane's /DREQ or not. A type of its own, so a bare
    /// 0 or 1 can't initialise it.
    enum class Dreq : uint8_t
    {
        None,  ///< not wired
        Wired, ///< the card pulls /DREQ, and answers the poll and a grant by its module ID
    };

    enum class Space : uint8_t
    {
        Memory = 0, ///< the 16 MB physical address space
        Io = 1,     ///< the I/O hole, CPU $C000-$C7FF
        Flash = 2,  ///< not a space of its own: memory F00000-FFFFFF, ROM A then ROM B
        Rom = 3,    ///< the OO-2's: the CPU card's flash, 21-bit offsets, reached only through the bridge's pages
        /// The OO-2's: the top megabyte of a `topram` mapping as a bus master's cycle with /TOPRAM low reaches it.
        /// Not a machine file's space: map() puts a `topram` mapping's top part here itself.
        TopRam = 4,
    };
    constexpr uint32_t SPACE_COUNT = 2; ///< the spaces an OO-1's bus address can be in: Memory and Io
    /// A bus address no mapping can have (space 2 is Flash's name, never a bus address's): a route there answers
    /// nothing, a read $FF and a write lost.
    constexpr uint32_t NOWHERE = 2u << 24;
    constexpr uint32_t ROM_SPACE = 0x200000;    ///< Space::Rom's size: the OO-2's 2 MB flash, 32 pages of 64 KB
    constexpr uint32_t TOP_MEGABYTE = 0xF00000; ///< the OO-2's top megabyte: ROM, I/O and the aperture
    /// The bus addresses a mapping may have: Memory, Io and Rom.
    constexpr bool mappable(uint32_t bus_addr)
    {
        const uint32_t space = bus_addr >> 24;
        return space == 0 || space == 1 || space == 3;
    }
    constexpr uint32_t IO_HOLE = 0xC000; ///< CPU address of the I/O hole
    constexpr uint32_t IO_SIZE = 0x800;
    /// Apple II mode's $C000-$CFFF, in Io space past the native hole (backplane_bridge.h);
    /// the address lines still show $0C000-$0CFFF.
    constexpr uint32_t APPLE_IO = 0x1000;

    /// A bus address: `offset` (A0-A23) within `space`; in Space::Flash, the offset into the flash (A0-A19).
    constexpr uint32_t bus_address(Space space, uint32_t offset)
    {
        if (space == Space::Flash)
            return FLASH_BASE | (offset & ADDRESS_20);
        return static_cast<uint32_t>(space) << 24 | (offset & (PHYSICAL_SPACE - 1));
    }
    constexpr Space space_of(uint32_t bus_addr) { return static_cast<Space>(bus_addr >> 24); }
    constexpr uint32_t offset_of(uint32_t bus_addr) { return bus_addr & (PHYSICAL_SPACE - 1); }

    /// Where one CPU access goes.
    struct Route
    {
        uint32_t where{0};    ///< bus address
        bool writable{true};  ///< false: a write is dropped (a read-only window)
        /// The bridge's built-in wait states on this cycle (the OO-2's I/O and ROM reads), before any card's
        /// /WAIT. Only a 65816's cycles (route_long()) take them.
        uint8_t wait{0};
        /// ABORT: the write is dropped and the bridge pulls the CPU's ABORTB in its cycle (the OO-2's
        /// system-area guard). DRIVEN: the bridge answers the read itself, with `data`, and no device is read
        /// (the OO-2's IRQ vector). Only a 65816's cycles (route_long()) take them. One byte of flags, so that a
        /// Route stays the eight bytes every CPU cycle of every machine returns.
        uint8_t flags{0};
        uint8_t data{0};
        static constexpr uint8_t ABORT = 0x01, DRIVEN = 0x02;
        /// The OO-2's north bridge revision 6 (the dual-816 card, oo2_bridge.h), whose backplane is a bus of its own
        /// behind a write queue (backplane_queue.h). BP_IO: a card's I/O register, through the queue, a write posted
        /// and either followed by the poll. BP_APERTURE: the video card's aperture, through the queue, a write
        /// posted. HIDDEN: the cycle never reaches the backplane (the CPU card's RAM, flash and own registers), so
        /// the Console card never sees it. COPY: MONSEL's exact copy of it goes on the backplane after it, and the
        /// CPU waits for it. POLL: a read of the live poll, which waits for one that is due.
        static constexpr uint8_t BP_IO = 0x04, BP_APERTURE = 0x08, HIDDEN = 0x10, COPY = 0x20, POLL = 0x40;
        /// (0.33.0) RDY: the bridge may hold the cycle until something of its own is done (NorthBridge::rdy_wait(),
        /// asked as the cycle starts): revision 7's multiplier and divider, a cycle to a CPU's copy while its
        /// operation runs.
        static constexpr uint8_t RDY = 0x80;
        /// The flags that send a cycle to the queue.
        static constexpr uint8_t QUEUED = BP_IO | BP_APERTURE | COPY | POLL;
        bool abort() const { return flags & ABORT; }
        bool driven() const { return flags & DRIVEN; }
    };
    // Eight bytes, as before M2's fields: every CPU cycle of every machine returns one.
    static_assert(sizeof(Route) == 8, "Route stays two words' worth");

    /// The I/O space as the north bridge decodes it: where its offset 0 is on A0-A23, its size, and each
    /// module ID's block (module = offset / block).
    struct IoSpace
    {
        uint32_t base{0};
        uint32_t size{0};
        uint32_t block{0};
    };

    class NorthBridge
    {
    public:
        virtual ~NorthBridge() = default;
        /// Route a CPU access. `vector_pull` is the VPB pin; `write` is RWB low (a
        /// bridge may send reads and writes to different places, as Apple II
        /// mode's RAMRD and RAMWRT do). Default: memory, A16-A23 low.
        virtual Route route(uint16_t cpu_addr, bool vector_pull, bool write) const
        {
            (void)vector_pull;
            (void)write;
            return Route{cpu_addr, true};
        }
        /// A hard reset (power-on, the reset button): everything back to its reset value.
        virtual void reset() {}
        /// A /RESET pulse that is not a hard reset (Apple II mode's own, Ctrl-Reset):
        /// by default the same as reset().
        virtual void reset_pulse() { reset(); }
        /// The bridge wants a /RESET pulse (entering Apple II mode): the run loop
        /// asks after each instruction, and resets the CPU. Taken once.
        virtual bool take_reset() { return false; }
        /// The CPU clock the bridge's mode fixes (the clock card follows it, as
        /// Apple II mode's ÷14 does), in Hz; 0: the caller's choice.
        virtual uint32_t clock_hz() const { return 0; }
        /// Who drives a memory cycle, for memory_select().
        enum class Master : uint8_t
        {
            Cpu,      ///< through a window
            Dma,      ///< the DMA controller's memory to memory cycle
            External, ///< an external master's (the OO-2's Console card's, after its grant)
        };
        /// The CPU's vector fetch (VPB low): `addr` the vector byte about to be read, `last_write` the data of
        /// the CPU's last write (the P an interrupt or BRK pushed, just before). Called after a bus master's take
        /// and before the read is routed; a bus master's cycles never set `last_write`. Default: nothing (the
        /// backplane's shadow, revision 4).
        virtual void vector_fetch(uint16_t addr, uint8_t last_write)
        {
            (void)addr;
            (void)last_write;
        }
        /// PS0-PS3 on a memory cycle `master` drives, or NO_MODULE for a bus with no /MEM,
        /// where the mapping's own module shows (the default).
        virtual uint8_t memory_select(Master master) const
        {
            (void)master;
            return NO_MODULE;
        }
        /// Where the CPU card sends a memory cycle for `physical` (A0-A23): the CPU's windows and
        /// the DMA controller's cycles alike, asked on every cycle, so a bridge may follow its own
        /// registers live (the backplane's AP8). Default: where it was asked.
        virtual uint32_t redirect(uint32_t physical) const { return physical; }
        /// Route a 65816's access to A0-A23 (`cpu_addr`'s bits 16-23 the bank), with its pins (`status`:
        /// BusCycle::STATUS_VDA, STATUS_VPA, STATUS_E). Default: bank 0 as route(), any other bank memory at
        /// the 24-bit address.
        virtual Route route_long(uint32_t cpu_addr, uint8_t status, bool vector_pull, bool write) const
        {
            (void)status;
            if ((cpu_addr & 0xFF0000) == 0)
                return route(static_cast<uint16_t>(cpu_addr), vector_pull, write);
            return Route{bus_address(Space::Memory, cpu_addr), true};
        }
        /// A 65816's vector fetch in bank 0 (VPB low), `addr` the byte about to be read, with the CPU's pins
        /// (`status`, BusCycle::STATUS_*: E says which mode's vectors). Called as vector_fetch() is, before the
        /// read is routed. Default: vector_fetch(), the pins not looked at.
        virtual void vector_fetch_long(uint32_t addr, uint8_t status, uint8_t last_write)
        {
            (void)status;
            vector_fetch(static_cast<uint16_t>(addr), last_write);
        }
        /// The I/O space's geometry. Default: the OO-1's hole, 2 KB of 128-byte blocks at CPU $C000.
        virtual IoSpace io_space() const { return IoSpace{0xC000, 0x800, 0x80}; }
        /// What A0-A23 and PS0-PS3 carry for a 65816's cycle the bridge routed to Space::Io at `offset` past the
        /// I/O space's size (io_space()): the OO-2's Apple IIe mode's $C000 page, which its bridge maps there and
        /// sends to the card that answers each address (oo2_bridge.h). `write`: RWB low. Default: the offset, and
        /// no card (an OO-1's bridge routes nothing there for a 65816).
        virtual std::pair<uint32_t, uint8_t> page_lines(uint32_t offset, bool write) const
        {
            (void)write;
            return {offset, NO_MODULE};
        }
        /// Whether the bridge reaches a `space=rom` flash (Space::Rom). Default: no.
        virtual bool rom_space() const { return false; }
        /// A bus master's side's space (DMA revision 4's ASPACE and DSPACE, their bits): the top megabyte's RAM by
        /// /TOPRAM, or an offset into the CPU card's flash.
        static constexpr uint8_t SPACE_RAM = 0x01, SPACE_FLASH = 0x02;
        /// Where a bus master's memory cycle at `physical` (A0-A23; a 21-bit flash offset with SPACE_FLASH) goes,
        /// with `space`, its side's space byte (SPACE_RAM, SPACE_FLASH, or 0: the CPU card's view), and its
        /// built-in wait states. `write`: RWB low. Default: memory at the address, redirected, no wait; the
        /// spaces ignored (an OO-1's bridge has neither).
        virtual Route master_route(uint32_t physical, uint8_t space, bool write) const
        {
            (void)space;
            (void)write;
            return Route{bus_address(Space::Memory, redirect(physical)), true};
        }
        /// Where an external master's cycle at `physical` (A0-A23) goes, as the backplane carries it: `topram`
        /// pulls /TOPRAM. Default (an OO-1's): memory at the address, no redirection, as peek_bus() reaches it.
        virtual Route external_route(uint32_t physical, bool topram, bool write) const
        {
            (void)topram;
            (void)write;
            return Route{bus_address(Space::Memory, physical), true};
        }
        /// The backplane's write queue the CPU's cycles go through (the OO-2's revision 6), or nullptr: the CPU's
        /// own bus is the backplane (every other bridge). Asked once, by Decoder::set_bridge(). Not owned.
        virtual BackplaneQueue *backplane() { return nullptr; }
        /// With a backplane(): CPU `cpu`'s /IRQ at bus cycle `cycle`, which the bridge makes from its routing, its
        /// own sources and the hold, the devices already caught up; Decoder::irq() asks it instead of OR-ing the
        /// wires. Default: none.
        virtual bool cpu_irq(unsigned cpu, uint64_t cycle) const
        {
            (void)cpu;
            (void)cycle;
            return false;
        }
        /// Both CPUs' /IRQ at `cycle` in one look (CpuPair, R118-1: the devices' lines read once, not once a CPU).
        virtual void cpu_irqs(uint64_t cycle, bool &cpu0, bool &cpu1) const
        {
            cpu0 = cpu_irq(0, cycle);
            cpu1 = cpu_irq(1, cycle);
        }
        /// (0.32.0) With a backplane(): the first bus cycle after `cycle` at which cpu_irq()'s answer for CPU `cpu`
        /// could change by time alone, the devices and the bridge's registers as they are (the hold's end, the
        /// backplane free again, a poll's end), or UINT64_MAX. Decoder::irq() keeps its answer until then, or until
        /// something changes (Decoder::irq_changed()). Default: the next cycle, nothing kept.
        virtual uint64_t irq_steady_until(unsigned cpu, uint64_t cycle) const
        {
            (void)cpu;
            return cycle + 1;
        }
        /// With a backplane(): the backplane's /IRQ is low, a card on it asserting (not the CPU card's own sources),
        /// so the poll is due after an I/O access. Default: high.
        virtual bool backplane_irq() const { return false; }
        /// Two CPUs (the dual-816 card's): the CPU making the cycles from now, 0 or 1 (Decoder::select_cpu()), for
        /// the bridge's copies of its registers for each CPU and the private page. Default: one CPU, nothing kept.
        virtual void set_reader(unsigned cpu) { (void)cpu; }
        /// CPUCTL's hold on CPU 1 (the dual-816 card's): CPU1_RUN, RUN1 (out of reset), and CPU1_PARK, PARK1 (stopped
        /// at its next boundary). Default: 0, CPU 1 held in reset.
        static constexpr uint8_t CPU1_RUN = 0x01, CPU1_PARK = 0x02;
        virtual uint8_t cpu1_control() const { return 0; }
        /// A CPU's internal cycle (VDA and VPA low: no access) shows on the backplane, as the bus spy and the Console
        /// card see it (Decoder::last_shown()). Default: yes, the CPU's own bus is the backplane. The OO-2's revision 6
        /// says no (ooe-6502 issue 114): its CPUs' cycles stay on the CPU card, but for MONSEL's copies of accesses.
        virtual bool internal_shown() const { return true; }
        /// (0.33.0, ooe-6502 issue 165) A cycle whose route has Route::RDY, CPU `cpu`'s, starting at bus cycle `n`
        /// (after any cycles DMA held it for): the cycles the bridge holds it by RDY, as the OO-2's revision 7 holds
        /// a cycle to the multiplier and divider's block until its operation ends. Default: none.
        virtual unsigned rdy_wait(uint64_t n, unsigned cpu) const
        {
            (void)n;
            (void)cpu;
            return 0;
        }
        /// (0.29.0, ooe-6502 issue 123's C2) route_long() is, for now, a function of a memory or flash page's address
        /// (A8-A23), RWB and the CPU making the cycle alone, while route_generation() stands, away from a vector pull:
        /// the decoder keeps each page's route (Decoder's page cache). Default: no, nothing kept.
        virtual bool route_cacheable() const { return false; }
        /// Bumped (route_changed()) whenever anything route_long() reads for a memory or flash page may have changed.
        uint64_t route_generation() const { return route_generation_; }

    protected:
        void route_changed() { ++route_generation_; }

    private:
        uint64_t route_generation_{0};
    };

    struct Mapping
    {
        uint32_t first{0};          ///< bus address, inclusive
        uint32_t last{0};           ///< bus address, inclusive, in the same space
        Device *device{nullptr};    ///< not owned
        uint8_t module{NO_MODULE};  ///< backplane module ID 0x0-0xF, or NO_MODULE
        bool irq_wired{false};      ///< device's IRQ output reaches the CPU
        uint8_t wait{0};            ///< cycles the card holds /WAIT for on every access, the CPU's and DMA's
        Dreq drq{Dreq::None};       ///< the device's DMA request reaches /DREQ (by `module`)
        /// The RAM card's part under the OO-2's top megabyte (`topram`): it answers a bus master's cycle with
        /// /TOPRAM low (map() puts its top part in Space::TopRam); the CPU never reaches it there.
        bool topram{false};
    };

    class Decoder;

    /// Something that can take the bus from the CPU (RDY low, then BE low).
    class BusMaster
    {
    public:
        virtual ~BusMaster() = default;
        /// The CPU is about to make a bus cycle: use the bus first if wanted,
        /// through the decoder's dma_*() cycles.
        /// @return the cycles used, which the CPU waits out
        virtual unsigned take_bus(Decoder &bus) = 0;
        /// /RESET.
        virtual void reset() {}
        /// A master that runs alongside the CPU (DMA revision 5, the dual-816 card's): the decoder routes a 65816's
        /// cycle first and offers it by share_bus() in place of take_bus(). Asked once, by set_master().
        virtual bool alongside() const { return false; }
        /// An alongside master's turn before the 65816's cycle `cycle` to mapping `m` (nullptr: none), at now():
        /// it catches up its own work and says how long the CPU waits for what it holds (the backplane, the
        /// flash), which the decoder adds to the time; the CPU card's RAM never waits. @return those cycles
        virtual unsigned share_bus(Decoder &bus, const Route &cycle, const Mapping *m)
        {
            (void)cycle;
            (void)m;
            return take_bus(bus);
        }
        /// An alongside master's work up to bus cycle `until`, between the CPUs' cycles (CpuPair's, after each
        /// instruction), for the CPU now making cycles (Decoder::cpu()). Default: nothing to do.
        virtual void catch_up(Decoder &bus, uint64_t until)
        {
            (void)bus;
            (void)until;
        }
    };

    /// Something that takes the bus through the CPU card's arbiter (the OO-2's external grant): it asks by RDY.
    class ExternalMaster
    {
    public:
        virtual ~ExternalMaster() = default;
        /// RDY held low: it wants the bus.
        virtual bool bus_request() const = 0;
        /// Granted: its cycles through Decoder::external_cycle(); when it returns, it lets BE go, then RDY.
        virtual void use_bus(Decoder &bus) = 0;
    };

    /// What the backplane carried on the most recent CPU access, for the bus trace.
    struct Access
    {
        uint32_t physical{0};       ///< A0-A23
        uint8_t module{NO_MODULE};  ///< PS0-PS3, or NO_MODULE
        bool word{false};           ///< a bus master's word cycle (D0-D15, `physical` even)
        bool topram{false};         ///< /TOPRAM low: a bus master's cycle to the RAM under the top megabyte
    };

    class Decoder : public Bus, public Scheduler
    {
    public:
        using Tick = timebase::Tick;
        using ClockDomain = timebase::ClockDomain;

        static constexpr uint8_t UNMAPPED_READ = 0xFF;
        static constexpr uint16_t UNMAPPED_WORD = 0xFFFF; ///< a word cycle no mapping answers: pull-ups

        /// `bridge` is not owned and must outlive the decoder; nullptr = default.
        explicit Decoder(NorthBridge *bridge = nullptr);
        Decoder(const Decoder &) = delete; // the devices hold its timeline
        Decoder &operator=(const Decoder &) = delete;

        /// Replace the north bridge (nullptr = default). Not owned.
        void set_bridge(NorthBridge *bridge);
        /// The bus master offered every cycle (nullptr = none). Not owned.
        void set_master(BusMaster *master)
        {
            master_ = master;
            alongside_ = master && master->alongside();
        }
        /// What watches the bus master's cycles (BusCycle::dma), nullptr = nothing. Not owned.
        void set_dma_observer(CycleObserver *observer) { dma_observer_ = observer; }
        /// The master the CPU card's arbiter grants the bus to (the OO-2's Console card), nullptr = none. Not owned.
        void set_external(ExternalMaster *master) { external_ = master; }
        /// What watches an external grant's cycles (BusCycle::master): the Session's trace. Not owned.
        void set_grant_observer(CycleObserver *observer) { grant_observer_ = observer; }

        /// Add a mapping; later mappings win where ranges overlap.
        /// @return false if the range is empty, crosses or lies outside a space, or has no device
        bool map(const Mapping &m);

        uint8_t read(uint16_t addr) override;
        void write(uint16_t addr, uint8_t data) override;
        void poke(uint16_t addr, uint8_t data) override;
        uint8_t peek(uint16_t addr) const override;
        /// A 65816's accesses, every bank by NorthBridge::route_long(), with the pins of the last read_cycle()
        /// or write_cycle() (at first VDA and E). peek_long() is the CPU's view with no cycle: the boot shadow's
        /// too.
        uint8_t read_long(uint32_t addr) override;
        void write_long(uint32_t addr, uint8_t data) override;
        uint8_t peek_long(uint32_t addr) const override;
        uint8_t read_cycle(uint32_t addr, uint8_t status) override
        {
            status_ = status;
            return read_long(addr);
        }
        void write_cycle(uint32_t addr, uint8_t data, uint8_t status) override
        {
            status_ = status;
            write_long(addr, data);
        }
        /// The I/O space's geometry, the bridge's (NorthBridge::io_space()).
        const IoSpace &io_space() const { return io_; }
        /// The bridge reaches a `space=rom` flash (NorthBridge::rom_space()).
        bool rom_space() const { return bridge_->rom_space(); }
        void idle() override;
        void vector_pull(bool active) override { vector_pull_ = active; }
        unsigned wait_states() const override { return last_wait_; }
        /// The CPU's last cycle reached the backplane, where a card (the Console card) sees it: always, but on the
        /// OO-2's revision 6, whose RAM, flash and own registers' cycles show only as MONSEL's copies (Route::HIDDEN).
        bool last_shown() const { return !(last_flags_ & Route::HIDDEN); }
        /// The same for a 65816's opcode fetch at `addr` about to be made, with the CPU's last pins.
        bool fetch_shown(uint32_t addr) const
        {
            const auto pins = static_cast<uint8_t>(status_ | BusCycle::STATUS_VDA | BusCycle::STATUS_VPA);
            return !queue_ || !(bridge_->route_long(addr, pins, false, false).flags & Route::HIDDEN);
        }
        /// The backplane's write queue (NorthBridge::backplane()), or nullptr: a bus master's backplane take asks it
        /// where to start (BackplaneQueue::take(), DMA revision 5's).
        BackplaneQueue *backplane() { return queue_; }
        const BackplaneQueue *backplane() const { return queue_; }
        /// ABORTB: the bridge dropped the CPU's last write and pulled it (Route::abort). Taken once.
        bool take_abort() override
        {
            const bool a = abort_;
            abort_ = false;
            return a;
        }
        /// Of the latest CPU access's wait_states(), the cycles a bus master took first.
        unsigned stolen() const { return last_stolen_; }
        /// Of stolen(), the cycles spent taking the bus (dma_idle()), which no observer saw.
        unsigned granted() const { return last_granted_; }
        /// Every cycle a bus master has taken from the CPU since the decoder was made: the sum of stolen() over the
        /// CPU's accesses and its idle cycles (a WAI's, a STP's), those no observer is told of included. A profiler
        /// takes the difference between two of its cycles (MachineObserver, cycle_profiler.h).
        uint64_t stolen_cycles() const { return stolen_cycles_; }

        /// /RESET: the north bridge and the bus master listen, and every
        /// device hears it (Device::bus_reset()).
        void reset();
        /// A /RESET pulse that is not a hard reset (NorthBridge::reset_pulse()).
        void pulse_reset();
        /// Something wants /RESET pulsed (the bridge entering Apple II mode).
        bool take_reset() { return bridge_->take_reset(); }
        /// The clock the bridge's mode fixes, or 0 (NorthBridge::clock_hz()).
        uint32_t clock_hz() const { return bridge_->clock_hz(); }

        /// The external grant: the grant cycle, the master's take, its cycles (ExternalMaster::use_bus()) and its
        /// idle cycle. `timed` false: the CPU is halted and time stands still, so they take no time (the trace still
        /// gets them). @return the cycles used (0 untimed)
        unsigned grant_external(bool timed);
        /// The external master's access, inside its grant: a byte at A0-A23 (NorthBridge::external_route(), /TOPRAM
        /// as `topram`), read (the device's read, side effects and all) or written. @return the byte on the bus
        uint8_t external_cycle(uint32_t physical, bool topram, bool write, uint8_t data);
        /// From an external grant until its master lets RDY go.
        bool external_held() const { return external_held_; }
        /// External grants made so far.
        uint64_t external_grants() const { return external_grants_; }

        /// A bus master's cycle with nothing transferred (taking the bus).
        unsigned dma_idle();
        /// The DMA controller's poll cycle (/DMA and /IACK low, PS 8): one cycle, counted in
        /// granted() as the takeover is, and not reported to the observer. The cards wired to
        /// /DREQ are caught up, so dreq_from() reads them as of the poll. @return cycles used
        unsigned dma_poll();
        /// /DREQ is low: a card wired to it (Mapping::drq) is requesting. The timed ones are caught
        /// up to now first.
        bool dreq();
        /// In a poll: module `module`'s card pulls its data line (it is wired to /DREQ and
        /// requesting). As of the last catch-up: call it after dma_poll().
        bool dreq_from(uint8_t module) const;
        /// The mapping wired to /DREQ that answers module `module` on PS0-PS3, or nullptr.
        const Mapping *dreq_card(uint8_t module) const;
        /// A bus master's memory read at a physical address. @return cycles used
        unsigned dma_read(uint32_t physical, uint8_t &data);
        /// A bus master's memory write at a physical address. @return cycles used
        unsigned dma_write(uint32_t physical, uint8_t data);
        /// One fly-by cycle between `card` and memory at `physical`:
        /// `to_memory` card -> memory, else memory -> card. Both hold /WAIT as their mappings
        /// say, so the cycle is stretched by the longer of the two. @return cycles used
        unsigned dma_fly_by(uint32_t physical, Device &card, bool to_memory, bool tc);
        /// The same for the DMA controller's grant: `card` is the mapping wired to /DREQ
        /// (dreq_card()), whose `wait` is the card's side of /WAIT, and `module` the channel's
        /// MODULE, which PS0-PS3 carry. @return cycles used
        unsigned dma_fly_by(uint32_t physical, const Mapping &card, uint8_t module, bool to_memory, bool tc);
        /// A bus master's word cycle (WIDE), reading memory at an even physical address: the even byte in
        /// bits 0-7 (D0-D7), the odd in 8-15. One cycle, stretched by the memory's /WAIT once. @return cycles used
        unsigned dma_read_word(uint32_t physical, uint16_t &data);
        /// A bus master's word cycle writing memory at an even physical address. @return cycles used
        unsigned dma_write_word(uint32_t physical, uint16_t data);
        /// One fly-by word cycle between `card` and memory at an even `physical` (Device::dack_read_word(),
        /// dack_write_word()), one /WAIT stretch for both sides. @return cycles used
        unsigned dma_fly_by_word(uint32_t physical, Device &card, bool to_memory, bool tc);
        /// The same for the DMA controller's grant, as dma_fly_by()'s Mapping overload. @return cycles used
        unsigned dma_fly_by_word(uint32_t physical, const Mapping &card, uint8_t module, bool to_memory, bool tc);
        /// Memory at a physical address (A0-A23) with no bus cycle counted, as
        /// the CPU card reaches it (NorthBridge::redirect()): bank 8 is the
        /// aperture while the backplane's bridge sends it there (AP8).
        uint8_t peek_physical(uint32_t physical) const;
        /// Memory at a physical address as the backplane carries it, with no
        /// redirection and no cycle counted: the Console card's EXAM, while the
        /// CPU is halted and emulated time stands still. Bank 8 is the RAM's.
        uint8_t peek_bus(uint32_t physical) const;
        /// A store the same way (DEP). A device write, as the card's cycle is: ROM ignores it.
        void write_bus(uint32_t physical, uint8_t data);
        /// I/O space at `offset` ($000-$FFF the cards, as the native map puts them at $C000)
        /// with no bus cycle, whatever the map is now: a card's registers in Apple II mode too.
        uint8_t peek_io(uint16_t offset) const;
        /// A store at a physical address with no bus cycle counted, as the CPU
        /// card reaches it (peek_physical()). A device write: ROM ignores it.
        void write_physical(uint32_t physical, uint8_t data);
        /// The same with /TOPRAM as given: `topram` true reaches the RAM under the top megabyte (a `topram`
        /// mapping's, Space::TopRam) where the address is in it; false is peek_physical(physical).
        uint8_t peek_physical(uint32_t physical, bool topram) const;
        void write_physical(uint32_t physical, uint8_t data, bool topram);

        // DMA revision 5's (the dual-816 card's, decoder_long.cpp): the controller keeps a clock of its own beside the
        // CPU's and catches up after the CPU's cycles. Its backplane cycles are the dma_*() calls above, counted from
        // own_clock()'s cycle, which may be behind now(), until own_clock_end() gives now() back. Its accesses to the
        // CPU card's RAM and flash are its slots: no backplane cycle, no time of the CPU's, and no observer.
        /// The dma_*() cycles from here start at `cycle`, until own_clock_end().
        void own_clock(uint64_t cycle)
        {
            own_saved_ = now_;
            now_ = cycle;
        }
        /// now() back to the CPU's. @return the cycle the own clock reached
        uint64_t own_clock_end()
        {
            const uint64_t reached = now_;
            now_ = own_saved_;
            return reached;
        }
        /// The 65816's pins with its latest access (BusCycle::STATUS_*): MLB marks a locked cycle.
        uint8_t cpu_status() const { return status_; }
        /// The mapping a route reaches, or nullptr (nothing, or the bridge's own answer).
        const Mapping *mapping_of(const Route &r) const { return r.driven() ? nullptr : find(r.where); }
        /// A DMA slot's byte at a route, with no cycle: a read gives $FF where nothing answers.
        uint8_t slot_read(const Route &r);
        /// A DMA slot's store at a route, with no cycle; a route that isn't writable drops it.
        void slot_write(const Route &r, uint8_t data);
        /// A DMA slot's word at an even route, with no cycle, as dma_read_word() reads it.
        uint16_t slot_read_word(const Route &r);
        /// A DMA slot's word store at an even route, with no cycle.
        void slot_write_word(const Route &r, uint16_t data);

        // A bus master's routed cycles (DMA revision 4, the OO-2's: decoder_long.cpp). Each takes the Route
        // master_route() gave: its bus address, whether it may write (a dropped write still takes its cycle) and
        // its built-in wait states, which the memory's /WAIT and the card's add to.
        /// NorthBridge::master_route(): where a bus master's cycle at `physical` goes with its side's `space`.
        Route master_route(uint32_t physical, uint8_t space, bool write) const
        {
            return bridge_->master_route(physical & (PHYSICAL_SPACE - 1), space, write);
        }
        /// dma_read() at a route. @return cycles used
        unsigned dma_read(const Route &r, uint8_t &data);
        /// dma_write() at a route. @return cycles used
        unsigned dma_write(const Route &r, uint8_t data);
        /// dma_read_word() at a route (its address even). @return cycles used
        unsigned dma_read_word(const Route &r, uint16_t &data);
        /// dma_write_word() at a route (its address even). @return cycles used
        unsigned dma_write_word(const Route &r, uint16_t data);
        /// dma_fly_by()'s grant at a route: `card` the mapping wired to /DREQ, `module` on PS0-PS3. @return cycles
        unsigned dma_fly_by(const Route &r, const Mapping &card, uint8_t module, bool to_memory, bool tc);
        /// dma_fly_by() with a card by its device (channel 7's bridge) at a route. @return cycles used
        unsigned dma_fly_by(const Route &r, Device &card, bool to_memory, bool tc);
        /// dma_fly_by_word()'s grant at a route (its address even). @return cycles used
        unsigned dma_fly_by_word(const Route &r, const Mapping &card, uint8_t module, bool to_memory, bool tc);

        /// Where a CPU address goes now (with VPB as given).
        Route route(uint16_t addr, bool vector_pull = false, bool write = false) const
        {
            return bridge_->route(addr, vector_pull, write);
        }
        /// Where the CPU card sends a memory cycle for `physical` (NorthBridge::redirect()): with a
        /// backplane bridge sending it there (AP8), bank 8 goes to the aperture at $E00000.
        uint32_t redirect(uint32_t physical) const { return bridge_->redirect(physical & (PHYSICAL_SPACE - 1)); }
        /// What A0-A23 carry for a CPU address: the physical address in
        /// memory (the flash at F00000); in the I/O hole, the CPU address itself.
        uint32_t physical(uint16_t addr, bool vector_pull = false) const;

        /// The mapping a CPU address decodes to, or nullptr.
        const Mapping *decode(uint16_t addr, bool vector_pull = false) const;
        /// What PS0-PS3 carry for a CPU address (for the console and bus traces): a card's
        /// module ID in the I/O hole; on a memory cycle the bridge's memory_select(), or the
        /// mapping's module on a bus with no /MEM.
        uint8_t module_at(uint16_t addr, bool vector_pull = false) const;
        /// What A0-A23 carry for a 65816's address now (NorthBridge::route_long(), with the CPU's last pins), as
        /// a CPU read's cycle puts them on the backplane: memory's physical address, an I/O cycle's (the OO-2's
        /// $F8xxxx, the OO-1's hole as physical() gives it), or the CPU's own address on a ROM or idle cycle.
        uint32_t physical_long(uint32_t addr) const { return lines_long(addr).physical; }
        /// What PS0-PS3 carry for a 65816's read of `addr` now: a card's module ID on an I/O cycle, the bridge's
        /// memory_select() on a memory cycle, $F (the pull-ups: no card) on a ROM or idle cycle.
        uint8_t module_at_long(uint32_t addr) const { return lines_long(addr).module; }
        /// The backplane's lines on the latest read() or write().
        const Access &last_access() const { return last_; }

        /// Catch up the timed devices without events, and the scheduled ones whose event is due, then: is any
        /// device with a wired IRQ asserting it? Takes a change of the bridge's clock first. On the OO-2's revision 6,
        /// the CPU now making cycles's /IRQ (irq(cpu())).
        bool irq() { return irq(cpu_); }
        /// The same catch-up, then CPU `cpu`'s /IRQ (NorthBridge::cpu_irq() with a backplane queue; without one the
        /// wires, which are CPU 0's alone).
        bool irq(unsigned cpu);
        /// The same catch-up once, then both CPUs' /IRQ (CpuPair with a core in WAI, R118-1); without a backplane
        /// queue CPU 0's wires and CPU 1's none.
        void irq_both(bool &cpu0, bool &cpu1);
        /// (0.32.0, issue 126) Something may have changed a CPU's /IRQ: a device caught up or accessed, an event, the
        /// bridge's or DMA's work, a reset, or the host (the Session calls it at each run and after each service()).
        /// irq() keeps each CPU's answer until then, or until NorthBridge::irq_steady_until(); only on a machine
        /// whose bus master, if any, runs alongside (DMA revision 5, which calls this while it has work). A device
        /// caught up at every check (no events) changes them only when its own interrupt output changes.
        void irq_changed() const
        {
            irq_kept_[0] = false;
            irq_kept_[1] = false;
        }
        /// (0.32.0) The host is about to call the devices (the Session's service(), the end of a run): the scheduled
        /// devices it feeds (Device::fed_by_host()) brought up to the last IRQ check, as that check did for them.
        void bring_host_fed();
        /// (0.32.0) The host has called the devices: every scheduled device's event asked again, and the lines.
        void host_changed();
        /// (0.32.0) The run loop calls bring_host_fed() before the host's turn and host_changed() after it (the
        /// Session's, the desktop app's): irq() may keep its answers (irq_changed()). Off by default: a caller that
        /// changes a device directly and asks irq() at once sees the change, as before. Off, the cards the host feeds
        /// (Device::fed_by_host()) are caught up at every check, as before (issue 126's review, R129-2).
        void set_keep_irq(bool on)
        {
            keep_irq_ = on;
            irq_changed();
        }

        // Two CPUs (CpuPair, cpu_pair.h). One CPU never calls these: cpu() is 0 throughout.
        /// The CPU making the cycles from here, `cpu` (0 or 1), whose time is `now` (its own count): its last pins
        /// back, the other's time and pins kept, and the bridge told (NorthBridge::set_reader()).
        void select_cpu(unsigned cpu, uint64_t now);
        /// The CPU making the cycles: 0, or 1 after select_cpu(1).
        unsigned cpu() const { return cpu_; }
        /// (0.28.0) A write by the CPU now making cycles (select_cpu()) to `addr` with pins `status` would reach memory:
        /// a mapping in the memory space (or the top megabyte's), not the bridge's own answer, the aperture or a card's
        /// register. CpuPair's lock rule (oo-2's hw/design.md, the reference model): the other CPU's lock holds it.
        bool memory_write_long(uint32_t addr, uint8_t status) const;
        /// (0.30.0) Where a memory cycle of the CPU now making cycles goes, for the lock by address (CpuPair's
        /// set_lock_by_address(), ooe-6502 issue 123): its bus address (the Route's `where`) when it reaches memory, as
        /// memory_write_long() asks it, else NOT_MEMORY. Both CPUs' cycles to the same RAM byte give the same value.
        static constexpr uint32_t NOT_MEMORY = ~uint32_t{0};
        uint32_t memory_where_long(uint32_t addr, uint8_t status, bool write) const;
        /// (0.28.0) Who holds the card's lock (MLB) between the two CPUs: CpuPair, which keeps it (its lock rule).
        class LockHolder
        {
        public:
            virtual ~LockHolder() = default;
            /// CPU `cpu` holds the lock now: part-way through its locked instruction (a CPU that has stopped holds none).
            virtual bool holds_lock(unsigned cpu) const = 0;
            /// (0.31.0) The lock is by bytes (oo-2's hw/design.md, "The lock", ooe-6502 issue 125): a DMA write to RAM
            /// waits only for a byte a CPU holds (holds_byte()), not for either CPU's whole locked instruction.
            virtual bool by_bytes() const { return false; }
            /// (0.31.0) With by_bytes(): either CPU holds the RAM byte at bus address `where` (a Route's, memory or the
            /// top megabyte's: the byte's real address).
            virtual bool holds_byte(uint32_t where) const
            {
                (void)where;
                return false;
            }
        };
        /// (0.28.0) The pair's answer to who holds the lock (not owned; nullptr: one CPU, as before).
        void set_lock_holder(const LockHolder *holder) { lock_holder_ = holder; }
        const LockHolder *lock_holder() const { return lock_holder_; }
        /// (0.28.0) The CPU not now making cycles holds the lock: the pair's answer; false with one CPU.
        bool other_locked() const { return lock_holder_ && lock_holder_->holds_lock(1 - cpu_); }
        /// The bridge's hold on CPU 1 (NorthBridge::cpu1_control()).
        uint8_t cpu1_control() const { return bridge_->cpu1_control(); }
        /// The alongside master's work up to now() (BusMaster::catch_up()), between instructions.
        void catch_up_master()
        {
            if (master_ && alongside_)
                master_->catch_up(*this, now_);
        }
        /// Catch every timed device up to now().
        void sync();
        /// Bus cycles so far: accesses plus idle cycles.
        uint64_t now() const { return now_; }
        /// The master tick now(): where the next cycle starts.
        Tick now_tick() const { return timeline_.tick_of(now_); }
        /// The CPU's cycles on the master tick.
        const Timeline &timeline() const { return timeline_; }

        /// The machine's CPU domains: its own (`clock cpu`), and the one the bridge's mode fixes while
        /// clock_hz() isn't 0 (`clock apple`; without one, that rate as a crystal of its own).
        void set_cpu_domains(const ClockDomain &own, const std::optional<ClockDomain> &mode);
        /// A speed picked (the CLI's --clock, the page's): `hz` cycles a second, a whole number of ticks
        /// where it is one; 0, or the machine's own rate, is the own domain. Re-anchors at now().
        void set_cpu_rate(uint32_t hz);
        /// The speed picked (set_cpu_rate()), whole Hz, or 0: the machine's own.
        uint32_t cpu_rate() const { return rate_ ? rate_hz_ : 0; }
        /// Scheduler: `device`'s next event moved.
        void reschedule(const Device &device) override;
        /// Scheduler: `device` up to now(), for a host's call between instructions.
        void bring_up(const Device &device) override;

        const std::vector<Mapping> &mappings() const { return mappings_; }

    private:
        static NorthBridge default_bridge_;

        struct Slot
        {
            Device *device;
            uint64_t synced;  ///< the cycle the device has been caught up to the start of
            bool timed;
            bool scheduled;   ///< on the tick, with events (Device::scheduled())
            Tick event;       ///< its event in the queue, or Device::NO_EVENT
        };
        /// The event queue's entries: a tick, and a slot.
        using Event = std::pair<Tick, size_t>;

        void reset_cards();
        /// map()'s mapping added, checked.
        void add(const Mapping &m);
        const Mapping *find(uint32_t where) const;
        /// The offset a bus address is at in mapping `m`'s device, mirrored into its size().
        uint32_t device_offset(const Mapping &m, uint32_t where) const;
        /// (issue 130) The same for a peek, which changes nothing, so leaves the kept /IRQ answers (irq_changed()).
        uint32_t peek_offset(const Mapping &m, uint32_t where) const;
        /// Bring a timed mapping's device up to the cycle before this access. @return its slot
        size_t catch_up(const Mapping &m);
        /// After an access to mapping `m` (or nothing): a scheduled device's event again.
        void accessed(const Mapping *m)
        {
            if (m && slots_[slot_of_[static_cast<size_t>(m - mappings_.data())]].scheduled)
                schedule(slot_of_[static_cast<size_t>(m - mappings_.data())]);
        }
        /// Slot `i` up to the start of cycle `cycle`.
        void bring(Slot &s, uint64_t cycle)
        {
            if (s.timed && s.synced < cycle)
            {
                s.device->advance_to(timeline_.tick_of(cycle));
                s.synced = cycle;
                irq_changed();
            }
        }
        /// The same, with tick_of(cycle) known (the IRQ check's, once for every device).
        void bring(Slot &s, uint64_t cycle, Tick t)
        {
            if (s.timed && s.synced < cycle)
            {
                s.device->advance_to(t);
                s.synced = cycle;
                irq_changed();
            }
        }
        /// Ask slot `i`'s device for its next event and queue it if it moved.
        void schedule(size_t i);
        /// The domain the CPU runs on now: the mode's, else the rate's.
        void retime_cpu();
        /// The bridge's clock changed (its mode): retime.
        void check_clock()
        {
            if (const uint32_t hz = bridge_->clock_hz(); hz != mode_hz_)
            {
                mode_hz_ = hz;
                retime_cpu();
            }
        }
        /// Route a CPU access, count its cycles (wait states and any bus
        /// master's cycles too) and record it in last_.
        const Mapping *access(uint16_t addr, Route &r, bool write);
        /// access() for a 65816's cycle: routed by NorthBridge::route_long(), the bridge's built-in wait states
        /// added; bank 0's vector fetch told to the bridge as access() tells it.
        const Mapping *access_long(uint32_t addr, Route &r, bool write);
        /// The backplane's lines for a 65816's cycle to `addr` routed to `r` (mapping `m`; `write` RWB low):
        /// access_long()'s record.
        Access lines_long(uint32_t addr, const Route &r, const Mapping *m, bool write = false) const;
        /// The same for a read of `addr` routed now, with the CPU's last pins.
        Access lines_long(uint32_t addr) const;
        /// Count one bus master cycle to memory at `where` (a bus address, redirected), stretched by
        /// the memory's /WAIT or `card_wait`, whichever is longer; @return the mapping (or nullptr)
        /// and its cycles in `cycles`.
        const Mapping *dma_cycle(uint32_t where, unsigned &cycles, unsigned card_wait = 0);
        /// The same at a route: its built-in wait states first, then the longer /WAIT (decoder_long.cpp).
        const Mapping *dma_cycle(const Route &r, unsigned &cycles, unsigned card_wait = 0);
        /// One routed fly-by, a byte or (`word`) a word, of `card` with its side of /WAIT `card_wait` and
        /// `module` on PS0-PS3: routed_fly_by() and the word one share it (decoder_long.cpp).
        unsigned routed_fly_by(const Route &r, Device &card, unsigned card_wait, uint8_t module, bool to_memory,
                               bool tc, bool word);
        /// The bus address a CPU card cycle for `physical` reaches (NorthBridge::redirect()).
        uint32_t memory(uint32_t physical) const
        {
            return bus_address(Space::Memory, bridge_->redirect(physical & (PHYSICAL_SPACE - 1)));
        }
        /// PS0-PS3 on a memory cycle by `master` to mapping `m` (or nothing).
        uint8_t select(NorthBridge::Master master, const Mapping *m) const;
        /// Bring the slot of `device` up to the cycle before now.
        void catch_up_device(const Device &device);
        /// One of an external grant's cycles (BusCycle::master `kind`) to the grant observer, at A0-A23 `physical`
        /// with PS0-PS3 `module`; `cycles` of time when timed.
        void external_seen(uint8_t kind, uint32_t physical, uint8_t module, unsigned cycles, uint8_t data, bool write,
                           bool topram = false);
        /// Tell the DMA observer about a bus master's cycle of `cycles` at bus address `where`, to mapping `m`
        /// (or nothing), with `is_fly_by` true on a fly-by, whose grant puts `module` on PS0-PS3; PS0-PS3 are
        /// worked out only if it watches.
        void dma_seen(uint32_t where, const Mapping *m, bool is_fly_by, uint8_t module, unsigned cycles,
                      uint8_t data, bool write, bool word = false, uint8_t data_high = 0);
        /// Both lanes of a word cycle at bus address `where` (even), mapping `m` answering: the odd byte
        /// past its end floats.
        uint16_t read_word(const Mapping &m, uint32_t where);
        void write_word(const Mapping &m, uint32_t where, uint16_t data);
        /// A word fly-by, as fly_by().
        unsigned word_fly_by(uint32_t physical, Device &card, unsigned card_wait, uint8_t module, bool to_memory,
                             bool tc);
        /// A fly-by of `card` with its side of /WAIT `card_wait` and `module` on PS0-PS3.
        unsigned fly_by(uint32_t physical, Device &card, unsigned card_wait, uint8_t module, bool to_memory,
                        bool tc);
        /// Catch the devices wired to /DREQ up to the cycle before now.
        void catch_up_dreq();
        /// `card`'s mapping in the I/O hole, or nullptr.
        const Mapping *io_mapping_of(const Device &card) const;

        /// A 65816 cycle's wait states through the backplane's queue (Route::QUEUED; decoder_long.cpp).
        unsigned queued_waits(const Route &r, unsigned card_wait, bool write);

        NorthBridge *bridge_;
        IoSpace io_;              ///< bridge_->io_space(), kept
        BackplaneQueue *queue_{nullptr}; ///< bridge_->backplane(), kept
        uint8_t last_flags_{0};   ///< the Route::flags of the CPU's last cycle (0 for an idle one)
        uint8_t status_{0x05};    ///< the 65816's pins with its last access (BusCycle::STATUS_*): VDA and E at first
        BusMaster *master_{nullptr};
        bool alongside_{false};   ///< master_->alongside(): DMA revision 5's share_bus() in a 65816's cycles
        uint64_t own_saved_{0};   ///< now() while an alongside master's own clock runs (own_clock())
        CycleObserver *dma_observer_{nullptr};
        ExternalMaster *external_{nullptr};
        CycleObserver *grant_observer_{nullptr};
        bool external_held_{false};
        bool external_timed_{true}; ///< the grant under way takes time
        uint64_t external_grants_{0};
        unsigned last_stolen_{0};
        uint64_t stolen_cycles_{0}; ///< stolen_cycles()
        unsigned last_granted_{0};
        unsigned granting_{0}; ///< dma_idle() cycles of the take_bus() under way
        bool vector_pull_{false};
        bool abort_{false}; ///< ABORTB pulled by the bridge in the CPU's last cycle, not yet taken
        uint8_t last_cpu_write_{0}; ///< the data of the CPU's last write (NorthBridge::vector_fetch())
        unsigned last_wait_{0};
        Access last_;
        std::vector<Mapping> mappings_;
        std::vector<size_t> slot_of_;     ///< per mapping: its device's slot
        std::vector<uint32_t> mirror_;    ///< per mapping: the device's size() if the mapping is larger, else 0
        std::vector<Slot> slots_;         ///< distinct devices, in mapping order
        std::vector<size_t> timed_;       ///< slots of timed devices
        std::vector<size_t> every_;       ///< slots of timed devices without events: caught up at every irq()
        std::vector<size_t> host_fed_;    ///< slots of scheduled devices the host feeds (bring_host_fed())
        uint64_t checked_{0};             ///< the latest now() an IRQ check was made at
        std::vector<Event> events_;       ///< the event queue: a min-heap on the tick (std::greater)
        std::vector<size_t> due_;         ///< irq()'s scratch: the slots whose event came
        Timeline timeline_;
        ClockDomain own_{*ClockDomain::locked(Timeline::DEFAULT_TICKS)}; ///< the CPU's own domain
        std::optional<ClockDomain> mode_;  ///< the domain the bridge's mode fixes, if the machine names it
        std::optional<ClockDomain> rate_;  ///< a speed picked (set_cpu_rate()), or none: own_
        uint32_t rate_hz_{0};              ///< its rate as given
        uint32_t mode_hz_{0};              ///< the bridge's clock_hz() as last seen
        std::vector<Device *> irq_wired_; ///< distinct devices with an IRQ wire
        std::vector<size_t> dreq_wired_;  ///< per distinct device wired to /DREQ: its first such mapping
        std::array<int, MODULE_IDS> dreq_module_; ///< per module ID: the wired mapping answering it, or -1
        void catch_up_irq(); ///< irq()'s catch-up: the clock, the timed devices, the due events
        /// (0.32.0) Each CPU's /IRQ as irq() last made it, kept while irq_kept_ and before irq_until_ (irq_changed()).
        mutable std::array<bool, 2> irq_kept_{};
        std::array<bool, 2> irq_line_{};
        std::array<uint64_t, 2> irq_until_{};
        /// irq()'s answer may be kept on this machine: no device caught up at every check, no master but one alongside.
        bool irq_keepable() const { return keep_irq_ && (!master_ || alongside_); }
        bool keep_irq_{false}; ///< set_keep_irq()
        /// Keep CPU `cpu`'s line `line`, made at now().
        bool keep_irq(unsigned cpu, bool line);
        uint64_t now_{0};
        unsigned cpu_{0};                     ///< select_cpu()'s: the CPU making the cycles
        std::array<uint8_t, 2> cpu_status_{0x05, 0x05}; ///< each CPU's pins, kept while the other makes the cycles
        const LockHolder *lock_holder_{nullptr};       ///< set_lock_holder()'s: the pair, with two CPUs
        /// (0.29.0, issue 123's C2) A memory or flash page's route as the bridge gave it (route_cacheable()), its
        /// mapping and its lines, by CPU, RWB and A8-A15; `page` A8-A23, `generation` the bridge's then.
        struct PageRoute
        {
            uint32_t page{~0u};
            uint64_t generation{0};
            const Mapping *mapping{nullptr};
            Route route{};       ///< its byte 0's
            uint32_t lines{0};   ///< A0-A23 for byte 0, with `memory`; else the CPU's address
            uint8_t module{0};   ///< PS0-PS3
            bool memory{false};  ///< Space::Memory (A0-A23 from the route), not the flash
            uint8_t *bytes{nullptr}; ///< byte 0 of the page in plain RAM (Device::direct()), else nullptr
        };
        const PageRoute *last_page_{nullptr}; ///< access_long()'s cycle's page, if from the cache
        static constexpr size_t PAGE_ROUTES = 256;
        std::array<PageRoute, 2 * 2 * PAGE_ROUTES> page_routes_{};
        /// The route of `addr`'s cycle, `write`, from the page cache when it holds it (route_cacheable(), no vector
        /// pull), else from the bridge, the cache filled when the page is wholly one mapping's memory or flash.
        /// @return the cached entry it came from, or nullptr
        const PageRoute *route_page(uint32_t addr, bool write, Route &r, const Mapping *&m);
        /// `m` alone answers every byte of the page at bus address `base` (no later mapping over any of it).
        bool page_whole(const Mapping *m, uint32_t base) const;
    };
} // namespace ooe::emu
