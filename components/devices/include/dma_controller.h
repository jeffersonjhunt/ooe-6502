#pragma once

/**
 * @file dma_controller.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The backplane's DMA controller (module ID 8): revision 3, the OO-1's, revision 4, the OO-2's, and revision 5,
 *        the dual-816 card's.
 * @version 0.10.0
 * @date 2026-12-27
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * hw/design.md ("The DMA controller, revision 3") is the spec, the DMA
 * campaign's option A; revision 2's SELECT window is gone (OODOS
 * 0.21, dma_controller 0.6.0), as revision 1's layout went in step B2. Each
 * channel n has its own block of registers at $C400 + $10 n (A4-A6 choose the
 * channel), and the shared registers sit in the blocks' spare bytes:
 *
 *   $n0-$n2 ADDR  $n4-$n5 COUNT  $n6 MODE  $n7 CTRL  $n8-$nA DEST  $nC CARD
 *   $0D STATUS  $0E ABORT  $0F REQ  $1D IEN  $1E ACTIVE  $7E CONTROL
 *   $7F ID ($83)
 *   ($n3, $nB and the other $nD-$nF read $FF and ignore writes)
 *
 * MODE: bits 1-0 single/demand/block, bits 3-2 card->memory/memory->card/
 * memory->memory, bit 4 DEC, 5 HOLD, 6 AUTO; bit 7 reads 0 (revision 2's
 * IRQ: IEN has it). CTRL: bit 0 ENABLE, bit 1 REQ. CARD: bits 3-0 MODULE, the
 * module ID the channel serves ($8, the controller's own, is none), bit 4
 * WIDE (16-bit transfers, below; since step B4). CONTROL: bit 0 master
 * enable, bits 4-6 BURST (2^BURST transfers, a byte or a word, before the CPU
 * gets a cycle; 7 = no limit); bits 1-3 and 7 read 0. It resets to $70: no
 * limit, DMA off. STATUS bit n: channel n reached terminal count (write 1 to
 * clear), its interrupt enabled or not. ABORT bit n stops channel n (it reads
 * $FF). REQ bit n: channel n's MODULE was requesting at the last poll (read
 * only). IEN bit n: channel n's terminal count interrupts; the controller pulls
 * /IRQ while STATUS AND IEN isn't 0. ACTIVE bit n: channel n's ENABLE (read
 * only).
 *
 * All eight channels are live (since step B3; B2 had four), each in its block,
 * with its bit in STATUS, ABORT, REQ, IEN and ACTIVE. /RESET clears every
 * channel and IEN, and puts each channel's CARD at today's wiring: $07 (mass
 * storage), $09 (video), $0A (sound), then $08 (none), WIDE 0.
 *
 * It is a BusMaster: before each CPU cycle the decoder offers it the bus.
 * A take, when there is something to do:
 *
 * 1. With the master enable off, nothing (Apple II mode relies on it).
 * 2. /DREQ, the shared open-drain line, is the OR of the cards wired to it
 *    (Decoder::dreq()); it is sampled only while some armed channel serves
 *    a card.
 * 3. With /DREQ low, an armed channel serving a card and no hold-off
 *    running, the controller polls: the takeover cycle (RDY, then BE), then
 *    one poll cycle in which each requesting card pulls its own data line;
 *    REQ latches the result by channel.
 * 4. It grants the highest-priority channel among the card channels whose
 *    MODULE requested at the poll and the channels software started (REQ
 *    set, or a block or memory-to-memory transfer under way). Without a
 *    poll only the software-started ones are served, after the takeover.
 * 5. A poll that grants nothing gives the bus back after its 2 cycles, and
 *    no poll runs for HOLD_OFF cycles from the take's first, unless /DREQ is
 *    seen high and then low again, or a CTRL is written; software-started
 *    channels are served meanwhile, without a poll.
 *
 * Then, by mode:
 *
 * - single: one transfer, then the CPU gets its cycle;
 * - demand: while the granted card holds its request, up to the BURST
 *   limit (the release rule: only the card named on PS0-PS3 counts in a
 *   grant, so a second card holding /DREQ doesn't keep it going);
 * - block: the whole count once a request or REQ starts it, a BURST at a
 *   time;
 * - memory to memory: a block started by REQ, two cycles a transfer (a
 *   read into the latch, then the write).
 *
 * Card transfers are fly-by: one cycle a transfer, the card named by the
 * channel's MODULE on PS0-PS3 answering. A card channel whose MODULE has no
 * card wired to /DREQ moves a floating bus ($FF) to memory, or reads memory
 * for nothing. Writing ADDR, COUNT or DEST sets both the start value (for
 * AUTO) and the current one; reads return the current one. At terminal
 * count the card sees TC with its last transfer, STATUS records it, its IEN
 * bit raises the interrupt (IRQH bit 0), REQ clears, and ENABLE clears unless
 * AUTO reloads the start values. Addresses wrap within 24 bits, A0-A23.
 *
 * Channel 7's internal request line (north bridge revision 4; hw/design.md,
 * "The north bridge, revision 4"): channel 7 never samples /DREQ and takes
 * no poll cycle. Armed on a card direction with CARD's MODULE $D, it starts
 * when the bridge's mirror request is up (MirrorSource, below), after the
 * takeover alone, below channels 0-6 in the fixed priority; its transfers
 * are fly-by with the bridge (Device::dack_read()), a byte each, WIDE
 * ignored. The source is found at the first take: the device whose
 * mapping carries module D and which is a MirrorSource. With CARD naming
 * another module, channel 7 serves no card's request (a block started by
 * REQ, and memory to memory, run as on any channel).
 *
 * 16-bit transfers (CARD's WIDE, step B4; hw/design.md "16-bit transfers"):
 * a transfer is a byte, or with WIDE a word cycle on D0-D15 (Decoder's
 * dma_*_word()) where the rules allow: WIDE set, neither DEC nor HOLD (they
 * move bytes), and memory to memory only when ADDR and DEST have the same
 * parity (the latch can't shift lanes), decided at each take as software
 * may rewrite them between takes; then a word at an even ADDR with two or
 * more bytes left, else a byte (an odd head, the odd last byte). COUNT stays
 * in bytes and drops by 2 a word, ADDR and DEST step by 2, TC comes with the
 * transfer that empties COUNT, and BURST counts transfers. A word costs what
 * a byte does: one cycle fly-by, two memory to memory. Whether a card's
 * register takes words is the card's (Device::dack_read_word()); WIDE on a
 * byte card's channel floats D8-D15 and loses its odd bytes.
 *
 * Revision 4, the OO-2's (`dma ... rev=4`; oo-2's hw/design.md, "DMA", its registers and "Transfers"): the same
 * controller at the OO-2's block ($F88000, module 8), ID $84, with each side's space:
 *
 *   $n3 ASPACE  ADDR's space: bit 0 RAM (a top-megabyte address is the RAM under it, by /TOPRAM), bit 1 FLASH
 *               (ADDR a 21-bit offset into the CPU card's flash, the page in bits 20-16; reads only); both set is
 *               reserved and acts as 0; bits 7-2 read 0
 *   $nB DSPACE  DEST's space, as ASPACE; FLASH there is reserved (DMA never writes the flash) and acts as 0
 *
 * Both are 0 at /RESET: the CPU card's view. A fly-by's memory side and a copy's source are ADDR's, in ASPACE; a
 * copy's destination DEST's, in DSPACE. Every memory cycle asks the north bridge where it goes
 * (NorthBridge::master_route(), Decoder's routed dma_*()), which gives the built-in wait states too: one on a
 * flash read (the CPU card's flash, at 55 ns), none on RAM, a card's register or a write; /WAIT adds to them. ADDR
 * counts within its space: 24 bits, or 21 in the flash, the bits above kept. The rest is revision 3's, unchanged:
 * the eight channels, the poll, fly-by, WIDE, BURST, AUTO, and channel 7's mirror, whose source on the OO-2 is its
 * bridge (oo2_bridge.h). Revision 3 has no spaces: $n3 and $nB read $FF, and its cycles reach memory at the
 * address, as they always have.
 *
 * The external grant (oo-2's "Taking the bus"; the Console card's revision 2, M5) is the decoder's
 * (decoder.h, ExternalMaster): at a cycle boundary it grants the external master before it offers the bus to this
 * controller, so a grant never falls inside a take, and the master's cycles are all made, RDY released, before the
 * controller polls again. The bus spy, the other external master, isn't modelled.
 *
 * Revision 5, the dual-816 card's (`dma ... rev=5`, 0.9.0; oo-2's hw/design.md, "Revision 5: alongside the CPUs", and
 * "The RAM on the dual-816 card"): revision 4's registers and values, ID $85, and transfers that run while the CPU
 * runs. The controller keeps a clock of its own and catches it up before each of the CPU's cycles (share_bus(),
 * dma_controller5.cpp), so the CPU never stops for it but to wait for what it holds:
 *
 * - **The CPU card's RAM** is reached in DMA's slots, by the credit rule: one access a CPU cycle on average, up to two
 *   banked while idle, so a RAM-to-RAM transfer is two cycles (a word with WIDE, as revision 4's) and uses no
 *   backplane, no takeover and no poll. DMA's writes to RAM wait while the CPU holds the lock (MLB); its reads don't.
 *   With two CPUs (0.9.1, issue 115), while either holds it, each CPU's lock kept apart; the other CPU's as the pair
 *   holds it (Decoder::lock_holder()), so a CPU that has stopped (parked, held in reset) never holds DMA's writes.
 *   (0.10.0, issue 125) With the pair's lock by bytes, the card's rule (Decoder::LockHolder::by_bytes()), a write to
 *   RAM waits only for a byte a CPU holds, either byte of a word (holds_byte()): a copy beside a locked instruction on
 *   other bytes doesn't wait. One CPU, with no pair, keeps the rule by MLB.
 *   A `ram` mapping is the CPU card's RAM; the aperture, the cards and anything unmapped are the backplane's.
 * - **The backplane:** a fly-by, and a copy's aperture side, are backplane cycles, as revision 4's: a take's takeover
 *   cycle and poll as now, then up to BURST's transfers a burst. Its cycles go through north bridge revision 6's
 *   queue (backplane_queue.h: take(), busy_until()), after what is queued when they ask; inside a take, the CPUs get
 *   the backplane between bursts, with no new takeover or poll. A CPU's backplane cycle (the route's BP_IO,
 *   BP_APERTURE or COPY: a card's register, the aperture, MONSEL's copy) during a burst lets the burst finish, and
 *   the queue makes it wait for it, so BURST bounds the wait. A read of the interrupt poll (POLL) makes no backplane
 *   cycle of its own but waits for what is queued in the same way, the burst included. A take that a register write
 *   arms asks the queue after that write. Channels are arbitrated only between takes, as on revision 4: a higher
 *   channel's request waits for the take under way. The CPU card's own blocks (this controller's, the bridge's)
 *   never reach the backplane.
 * - **The flash** (ASPACE's FLASH) has one user at a time: a take reading it holds it, and the CPU's flash reads wait
 *   for its burst as for the backplane's.
 * - **Channel 7's mirror** is the bridge's, inside the CPU card: no backplane, and its four bytes go as two word
 *   writes, by WIDE's rule (from an odd ADDR, a byte, a word and a byte), with no promise that they land together.
 *
 * The whole-instruction interleave (oo-2's Q2 (b)): the controller catches up at the CPU's cycles, so its work lands
 * between them in order. Revision 5 comes only with the bridge's revision 6 (`northbridge oo2 rev=6`), whose queue
 * it needs.
 *
 * The diagnostics' faults (0.8.0; oo-2's hw/design.md, "Fault injection for the diagnostics", stage 8): test-only
 * hooks in the testhooks variant alone (EMU_FAULT_HOOKS), set_faults() with a Faults record, all off by default:
 * a channel's register bit stuck, ASPACE's and DSPACE's RAM bit ignored (/TOPRAM never pulled), and a channel whose
 * transfer never reaches its count. They outlast a reset and go with the machine.
 */

#include <array>
#include <cstdint>
#include <vector>

#include "emu_build_config.h" // EMU_FAULT_HOOKS, by the variant (cmake/variants.cmake)
#include "decoder.h"
#include "device.h"

namespace ooe::emu
{
    /// The other end of channel 7's internal request line: the north bridge's millisecond mirror (revision 4).
    class MirrorSource
    {
    public:
        virtual ~MirrorSource() = default;
        /// The request: up from a tick (with MIRE set) until the transfer with TC takes it.
        virtual bool mirror_request() const = 0;
    };

    class DmaController : public Device, public BusMaster
    {
    public:
        static constexpr unsigned CHANNELS = 8; ///< a block each, all live (step B3)
        static constexpr uint8_t MODULE = 0x8;
        static constexpr uint8_t ID = MODULE << 4 | 3; ///< +$7F: type (module ID) and revision 3, the OO-1's
        static constexpr uint8_t ID_V4 = MODULE << 4 | 4; ///< revision 4's, the OO-2's
        static constexpr uint8_t ID_V5 = MODULE << 4 | 5; ///< revision 5's, the dual-816 card's
        static constexpr unsigned HOLD_OFF = 64; ///< cycles with no poll after a poll that granted nothing

        enum Reg : uint8_t
        {
            // a channel's block, at BLOCK_SIZE * n
            ADDR = 0x0,
            ASPACE = 0x3, ///< revision 4
            COUNT = 0x4,
            MODE = 0x6,
            CTRL = 0x7,
            DEST = 0x8,
            DSPACE = 0xB, ///< revision 4
            CARD = 0xC,
            // shared, in the blocks' spare bytes
            STATUS = 0x0D,
            ABORT = 0x0E,
            REQ_REG = 0x0F,
            IEN = 0x1D,
            ACTIVE = 0x1E,
            CONTROL = 0x7E,
            ID_REG = 0x7F,
        };
        static constexpr uint8_t BLOCK_SIZE = 0x10; ///< channel n's block at BLOCK_SIZE * n
        static constexpr uint8_t SINGLE = 0x0, DEMAND = 0x1, BLOCK = 0x2;
        static constexpr uint8_t TO_MEMORY = 0x0 << 2, TO_CARD = 0x1 << 2, MEM_TO_MEM = 0x2 << 2;
        static constexpr uint8_t DEC = 0x10, HOLD = 0x20, AUTO = 0x40;
        static constexpr uint8_t MODE_BITS = 0x7F; ///< bit 7 reads 0
        static constexpr uint8_t ENABLE = 0x01, REQ = 0x02;
        static constexpr uint8_t MASTER_ENABLE = 0x01;
        static constexpr uint8_t CONTROL_RESET = 0x70;
        static constexpr uint8_t CARD_MODULE = 0x0F, WIDE = 0x10, CARD_BITS = 0x1F;
        static constexpr uint8_t CARD_NONE = MODULE; ///< CARD's MODULE for "serves no card"
        /// CARD after /RESET, by channel: mass storage, video, sound, then none.
        static constexpr std::array<uint8_t, CHANNELS> CARD_RESET{0x07, 0x09, 0x0A, 0x08, 0x08, 0x08, 0x08, 0x08};
        static constexpr uint8_t SPACE_RAM = NorthBridge::SPACE_RAM, SPACE_FLASH = NorthBridge::SPACE_FLASH;
        static constexpr uint8_t SPACE_BITS = SPACE_RAM | SPACE_FLASH; ///< ASPACE's and DSPACE's: bits 7-2 read 0
        static constexpr uint32_t FLASH_MASK = 0x1FFFFF; ///< ADDR in the flash: 21 bits
        static constexpr unsigned MIRROR_CHANNEL = 7;  ///< the channel on the bridge's internal line
        static constexpr uint8_t MIRROR_MODULE = 0xD;  ///< CARD's MODULE for it: the north bridge

        static constexpr unsigned CREDIT_MAX = 2; ///< revision 5: RAM accesses banked while idle

        /// `revision` 3 (the OO-1's), 4 (the OO-2's, with ASPACE and DSPACE) or 5 (the dual-816 card's: alongside).
        explicit DmaController(unsigned revision = 3) : rev4_(revision >= 4), rev5_(revision >= 5) { reset(); }
        /// 3, 4 or 5.
        unsigned revision() const { return rev5_ ? 5u : rev4_ ? 4u : 3u; }

        /// Kept for the machine's wiring: the controller reaches the bus, and the cards on /DREQ
        /// (Decoder::dreq()), through the decoder take_bus() is given.
        void attach(Decoder *decoder) { (void)decoder; }

        // Device: the registers at $C400
        size_t size() const override { return 0x80; }
        uint8_t read(uint32_t offset) override { return peek(offset); }
        uint8_t peek(uint32_t offset) const override;
        void write(uint32_t offset, uint8_t data) override;
        bool irq() const override;

        // BusMaster
        unsigned take_bus(Decoder &bus) override;
        /// Revision 5 runs alongside the CPU.
        bool alongside() const override { return rev5_; }
        /// Revision 5: catch up to now(), a burst on the backplane to its end if `cycle` needs it (the queue makes the
        /// CPU wait for it), then the cycles the CPU waits for the flash (the backplane's: none, the queue's).
        unsigned share_bus(Decoder &bus, const Route &cycle, const Mapping *m) override
        {
            return turn5(bus, &cycle, m);
        }
        /// Revision 5: catch up to bus cycle `until` between the CPUs' cycles (CpuPair's, after each instruction), as a
        /// turn does before a cycle, by the lock of the CPU making the cycles (Decoder::cpu()). Revisions 3 and 4:
        /// nothing.
        void catch_up(Decoder &bus, uint64_t until) override;
        /// /RESET (Decoder::reset() and pulse_reset(), Apple II mode's too): every channel, CARD at
        /// its reset value, STATUS, REQ, CONTROL $70 and the hold-off.
        void reset() override;

        /// Channel `n`'s register `reg` (its block's offsets: ADDR $0-$2, COUNT $4-$5, MODE $6,
        /// CTRL $7, DEST $8-$A, CARD $C; revision 4's ASPACE $3 and DSPACE $B), read with no effect on the
        /// controller: for tests and tools. $FF for `n` of CHANNELS or more (no such channel) or a reserved
        /// register, as the block reads.
        uint8_t peek_channel(unsigned n, uint8_t reg) const;

        /// A test's fault: the channel's block decoded with A6 stuck low, so channels 4-7's blocks
        /// answer as 0-3's (the shared registers, CONTROL and the ID decoded apart, as a CPLD's would be).
        void set_fault_a6_stuck(bool on) { a6_stuck_ = on; }

#ifdef EMU_FAULT_HOOKS
        /// Test-only: the controller's faults (the diagnostics' stage 8). Each field's default is none.
        struct Faults
        {
            /// A channel's register bit stuck: register `reg` ($0-$C of channel `channel`'s block) holds (what was
            /// written AND reg_and) OR reg_or, as written and at /RESET, so it reads back so and the channel uses it
            /// (a counting register is stuck as written, not as it counts).
            unsigned channel{0};
            uint8_t reg{0};
            uint8_t reg_and{0xFF}, reg_or{0};
            /// ASPACE's and DSPACE's RAM bit ignored: /TOPRAM is never pulled (revision 4).
            bool topram_ignored{false};
            /// Channels (a bit each) whose transfer never reaches its count: with `stall_left` bytes or fewer left
            /// the channel stops moving, ENABLE still set, and no TC comes.
            uint8_t stall{0};
            uint32_t stall_left{1};
        };
        void set_faults(const Faults &f)
        {
            faults_ = f;
            maybe_armed_ = true;
            stick();
        }
        const Faults &faults() const { return faults_; }
#endif

    private:
        struct Channel
        {
            uint32_t addr{0}, base_addr{0};
            uint32_t dest{0}, base_dest{0};
            uint32_t count{0}, base_count{0}; ///< bytes left; 0 in the register = 65,536
            uint8_t mode{0};
            uint8_t ctrl{0};
            uint8_t card{CARD_NONE};          ///< CARD: MODULE and WIDE
            uint8_t aspace{0}, dspace{0};     ///< revision 4's ASPACE and DSPACE, as written (bits 1-0)
            bool running{false};              ///< a block or memory-to-memory transfer under way
        };

        /// Register `reg` ($0-$F) of channel `c`'s block.
        uint8_t window(const Channel &c, unsigned reg) const;
        /// Revision 4's transfer on channel `n`: every memory cycle routed by its side's space. @return cycles
        unsigned transfer4(Decoder &bus, unsigned n);
        /// The space ADDR's cycles go to: RAM or FLASH, the reserved both as 0.
        static uint8_t source_space(uint8_t aspace) { return aspace == SPACE_BITS ? 0 : aspace; }
        /// DEST's: RAM, FLASH and both reserved, as 0.
        static uint8_t dest_space(uint8_t dspace) { return dspace == SPACE_RAM ? SPACE_RAM : 0; }
        /// `addr` after a transfer of `width` in `space`: step(), within 21 bits in the flash.
        static uint32_t step_in(uint32_t addr, uint8_t mode, unsigned width, uint8_t space);
        /// Write register `reg` ($0-$F) of channel `c`'s block.
        void write_channel(Channel &c, unsigned reg, uint8_t data);
        /// The channel whose block holds `offset` (A4-A6).
        unsigned channel_of(uint32_t offset) const { return (offset >> 4) & (a6_stuck_ ? 3u : 7u); }
        /// ABORT's write: the channels whose bits are set stop.
        void abort(uint8_t channels);
        uint8_t active() const; ///< ACTIVE: each channel's ENABLE
        /// Move bytes or words on channel `n`; @return cycles used.
        unsigned transfer(Decoder &bus, unsigned n);
        /// `addr` after a transfer of `width` bytes (1 or 2): held by HOLD, down 1 by DEC (always bytes).
        static uint32_t step(uint32_t addr, uint8_t mode, unsigned width);
        static uint8_t byte_of(uint32_t v, unsigned i) { return static_cast<uint8_t>(v >> (8 * i)); }
        static void set_byte(uint32_t &v, unsigned i, uint8_t b);

        /// The arming: the enabled channels software started (or the mirror's request), and those that wait on a
        /// card's request.
        void armed(uint8_t &started, uint8_t &waiting) const;
        /// /DREQ low with no hold-off running (the hold-off ended, by time or by /DREQ high and low again).
        bool poll_due(Decoder &bus);
        /// After a poll cycle: REQ latched by channel, and returned.
        uint8_t polled(const Decoder &bus);
        /// A poll that granted nothing, at bus cycle `first`: no poll for HOLD_OFF cycles.
        void hold_off(uint64_t first);

        // Revision 5 (dma_controller5.cpp).
        /// Where a cycle goes, for what it holds and waits for.
        enum class Side : uint8_t
        {
            Ram,       ///< the CPU card's RAM: DMA's slots
            Flash,     ///< the CPU card's flash, on the FPGA's local bus
            Local,     ///< the CPU card's own blocks (this controller's, the bridge's): no backplane
            Backplane, ///< a card, the aperture, the interrupt poll, nothing
        };
        /// The take under way: one channel, from its takeover (if it needs one) to its end.
        struct Take
        {
            bool on{false};
            uint8_t n{0};
            bool backplane{false}; ///< it holds the backplane (its takeover, poll and cycles are there)
            bool flash{false};     ///< it reads the flash
            uint32_t left{0};      ///< transfers left in this burst
            bool between{false};   ///< a burst done, the next not begun: the CPUs' turn
        };
        /// The CPU's (`cycle` nullptr: an idle cycle) turn: catch up, then its wait. @return cycles
        unsigned turn5(Decoder &bus, const Route *cycle, const Mapping *m);
        /// The catch-up of a turn, to `until`, `locked` the lock over the window. @return false: off, nothing under way
        bool advance5(Decoder &bus, uint64_t until, bool locked);
        void reset5();
        /// The controller's clock up to bus cycle `until`: takes and transfers; `locked`, the CPU held the lock.
        void run5(Decoder &bus, uint64_t until, bool locked);
        /// A take's start at clock_: arbitration, and the takeover and poll if it needs them. @return a take
        bool start5(Decoder &bus);
        /// One transfer of the take. @return false when blocked (a RAM write under the lock): nothing done
        bool step5(Decoder &bus, bool locked);
        /// The take's burst to its end (the CPU waits for it).
        void finish_burst5(Decoder &bus, bool locked);
        /// Channel `n`'s next transfer's sides, for what it holds: backplane, flash.
        void holds5(Decoder &bus, unsigned n, bool &backplane, bool &flash);
        /// Where a route goes, mapping `m` its answer.
        Side side_of(const Decoder &bus, const Route &r, const Mapping *m);
        /// Mapping `m` is a `ram` line's.
        bool is_ram(const Decoder &bus, const Mapping &m);
        /// A backplane cycle asked at bus cycle `at`: its start, after what the bridge's queue holds.
        static uint64_t bp_take(Decoder &bus, uint64_t at);
        /// The backplane busy to bus cycle `end` with the controller's cycles.
        static void bp_hold(Decoder &bus, uint64_t end);
        /// Idle, or blocked, up to `until`: the credit banks, to CREDIT_MAX.
        void idle_to(uint64_t until);
        /// `k` RAM accesses and `busy` cycles elsewhere from clock_: the cycles they take by the credit, which
        /// they spend. @return cycles
        uint64_t spend(unsigned k, uint64_t busy);
        /// The transfer limit of a burst on channel `c`: 1 for a single fly-by, else BURST's.
        uint32_t burst_limit(const Channel &c) const;
        /// Terminal count on channel `n`: STATUS, REQ, AUTO or ENABLE off.
        void terminal(unsigned n);

        bool rev4_;            ///< revision 4: ASPACE, DSPACE, the routed cycles, ID $84
        bool rev5_;            ///< revision 5: alongside the CPU, ID $85
        bool a6_stuck_{false}; ///< set_fault_a6_stuck()
        std::array<Channel, CHANNELS> ch_{};
        uint8_t tc_{0};      ///< STATUS: terminal count, by channel
        uint8_t ien_{0};     ///< IEN: terminal count interrupts, by channel
        uint8_t req_{0};     ///< REQ: the last poll, by channel
        uint8_t control_{CONTROL_RESET};
        bool holdoff_{false};          ///< a poll granted nothing: no poll until it ends
        uint64_t holdoff_end_{0};      ///< the bus cycle it ends at
        bool dreq_went_high_{false};   ///< /DREQ seen high since it began
        /// Channel 7's source, found at the first take (find_mirror()): the bridge, or none.
        void find_mirror(const Decoder &bus);
        bool mirror_looked_{false};
        MirrorSource *mirror_{nullptr};
        Device *mirror_device_{nullptr};
        // Revision 5's state.
        Take take_{};
        uint64_t clock_{0};      ///< the controller's own clock: bus cycles done
        bool clock_set_{false};  ///< clock_ is set (from the first turn after /RESET)
        unsigned credit_{CREDIT_MAX};
        uint64_t flash_free_{0}; ///< the flash is free from this bus cycle
        bool wrote_{false};      ///< a register write since the last turn: a take starts no sooner than the next
        /// Each CPU's latest cycle was locked (MLB), by Decoder::cpu(). Kept apart so that one CPU's unlocked cycle
        /// never clears the other's lock: with the cores interleaved cycle by cycle (ooe-6502 issue 115) CPU 0's
        /// cycles fall inside CPU 1's locked instruction, and either CPU's lock holds DMA's RAM writes.
        std::array<bool, 2> locked_{};
        /// (issue 123's C3) A channel may be armed: false once start5() found none armed and none enabled, until the
        /// next register write (the only way a channel is enabled) or set_faults(), so an idle controller lets time
        /// pass at once.
        bool maybe_armed_{true};
        /// The CPU not now making cycles holds the lock: its latest cycle was locked and, with two CPUs, the pair says
        /// it still holds it (Decoder::lock_holder()), so a CPU that stopped after its locked write never holds DMA.
        bool other_locked(const Decoder &bus);
        /// (0.10.0) A write to RAM at `to` (a word with `word`) waits for the lock: by bytes when the pair's lock is, else
        /// `locked`, the CPUs' MLB as above.
        static bool write_held(const Decoder &bus, bool locked, const Route &to, bool word);
        std::vector<uint8_t> ram_maps_; ///< by mapping: 1 a `ram` line's, 0 not, as of is_ram()'s last look
#ifdef EMU_FAULT_HOOKS
        /// The stuck register's bits put in its channel (set_faults(), each write to it, /RESET).
        void stick();
        /// Channel `n` stalls short of its count now.
        bool stalled(unsigned n) const
        {
            const uint32_t left = ch_[n].count;
            return (faults_.stall >> n & 1) && left && left <= faults_.stall_left;
        }
        Faults faults_;
#endif
    };
} // namespace ooe::emu
