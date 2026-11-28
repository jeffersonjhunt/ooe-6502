#pragma once

/**
 * @file dma_controller.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The backplane's DMA controller (module ID 8), revisions 2 and 3.
 * @version 0.5.0
 * @date 2026-11-27
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * hw/design.md ("The DMA controller, revision 2") is the spec; revision 1's
 * layout is gone (step B2). The constructor takes the revision: 2 (the
 * default, what the machine builds) or 3 (hw/future/dma-rev3.md, below).
 * Revision 2's registers at $C400:
 *
 *   the window, on the channel CONTROL's SELECT names:
 *     $00-$02 ADDR  $04-$05 COUNT  $06 MODE  $07 CTRL  $08-$0A DEST  $0C CARD
 *     ($03, $0B, $0D-$0F read $FF)
 *   $10 STATUS  $11 ABORT  $12 REQ  $7E CONTROL  $7F ID ($82)
 *   (everything else reads $FF and ignores writes)
 *
 * MODE: bits 1-0 single/demand/block, bits 3-2 card->memory/memory->card/
 * memory->memory, bit 4 DEC, 5 HOLD, 6 AUTO, 7 IRQ. CTRL: bit 0 ENABLE,
 * bit 1 REQ. CARD: bits 3-0 MODULE, the module ID the channel serves ($8,
 * the controller's own, is none), bit 4 WIDE (16-bit transfers, below;
 * since step B4). CONTROL: bit 0 master enable, bits 1-3 SELECT, bits 4-6
 * BURST (2^BURST transfers, a byte or a word, before the CPU gets a cycle;
 * 7 = no limit), bit 7 reads 0. It resets to $70: no limit,
 * DMA off, SELECT 0. STATUS bit n: channel n reached terminal count (write
 * 1 to clear). ABORT bit n stops channel n (it reads $FF). REQ bit n:
 * channel n's MODULE was requesting at the last poll (read only).
 *
 * All eight channels are live (since step B3; B2 had four), each behind
 * its SELECT, with its bit in STATUS, ABORT and REQ. Each channel's CARD
 * resets to today's wiring: $07 (mass storage), $09 (video), $0A (sound),
 * then $08 (none).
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
 * count the card sees TC with its last transfer, STATUS records it, MODE.IRQ
 * raises the interrupt (IRQH bit 0), REQ clears, and ENABLE clears unless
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
 * Revision 3 (hw/future/dma-rev3.md, option A): no SELECT and no window. Each
 * channel n has its own block at $n0-$nC (A4-A6 choose the channel), at the
 * window's offsets, and the shared registers sit in the blocks' spare bytes:
 *
 *   $n0-$n2 ADDR  $n4-$n5 COUNT  $n6 MODE  $n7 CTRL  $n8-$nA DEST  $nC CARD
 *   $0D STATUS  $0E ABORT  $0F REQ  $1D IEN  $1E ACTIVE  $7E CONTROL
 *   $7F ID ($83)
 *   ($n3, $nB and the other $nD-$nF read $FF and ignore writes)
 *
 * MODE's bit 7 is gone (it reads 0): IEN bit n enables channel n's terminal
 * count interrupt, and the controller pulls /IRQ while STATUS AND IEN isn't
 * 0, so STATUS records a terminal count either way. ACTIVE bit n is channel
 * n's CTRL.ENABLE (read only). CONTROL keeps the master enable (bit 0) and
 * BURST (bits 4-6); bits 1-3 and 7 read 0. /RESET clears IEN besides what it
 * clears on revision 2. Transfers, modes, the poll, the grants, TC, BURST,
 * WIDE and channel 7's internal line are revision 2's.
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
 */

#include <array>
#include <cstdint>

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
        static constexpr unsigned CHANNELS = 8; ///< the channels SELECT can name, all live (step B3)
        static constexpr uint8_t MODULE = 0x8;
        static constexpr uint8_t ID_V2 = MODULE << 4 | 2; ///< +$7F: type (module ID) and revision
        static constexpr uint8_t ID_V3 = MODULE << 4 | 3;
        static constexpr unsigned HOLD_OFF = 64; ///< cycles with no poll after a poll that granted nothing

        enum Reg : uint8_t
        {
            // the window, on channel SELECT
            ADDR = 0x0,
            COUNT = 0x4,
            MODE = 0x6,
            CTRL = 0x7,
            DEST = 0x8,
            CARD = 0xC,
            // shared: revision 3's, in the channels' blocks' spare bytes (channel n's block at $n0, n = 0-7)
            STATUS = 0x0D,
            ABORT = 0x0E,
            REQ_REG = 0x0F,
            IEN = 0x1D,
            ACTIVE = 0x1E,
            CONTROL = 0x7E,
            ID_REG = 0x7F,
            // revision 2's, beside its window
            V2_STATUS = 0x10,
            V2_ABORT = 0x11,
            V2_REQ = 0x12,
        };
        static constexpr uint8_t BLOCK_SIZE = 0x10; ///< revision 3: channel n's block at BLOCK_SIZE * n
        static constexpr uint8_t SINGLE = 0x0, DEMAND = 0x1, BLOCK = 0x2;
        static constexpr uint8_t TO_MEMORY = 0x0 << 2, TO_CARD = 0x1 << 2, MEM_TO_MEM = 0x2 << 2;
        static constexpr uint8_t DEC = 0x10, HOLD = 0x20, AUTO = 0x40, IRQ = 0x80;
        static constexpr uint8_t ENABLE = 0x01, REQ = 0x02;
        static constexpr uint8_t MASTER_ENABLE = 0x01;
        static constexpr uint8_t SELECT_SHIFT = 1, SELECT_MASK = 0x0E;
        static constexpr uint8_t CONTROL_RESET = 0x70;
        static constexpr uint8_t CARD_MODULE = 0x0F, WIDE = 0x10, CARD_BITS = 0x1F;
        static constexpr uint8_t CARD_NONE = MODULE; ///< CARD's MODULE for "serves no card"
        /// CARD after /RESET, by channel: mass storage, video, sound, then none.
        static constexpr std::array<uint8_t, CHANNELS> CARD_RESET{0x07, 0x09, 0x0A, 0x08, 0x08, 0x08, 0x08, 0x08};
        static constexpr unsigned MIRROR_CHANNEL = 7;  ///< the channel on the bridge's internal line
        static constexpr uint8_t MIRROR_MODULE = 0xD;  ///< CARD's MODULE for it: the north bridge

        /// `revision` 2 or 3 (anything else is taken as 2).
        explicit DmaController(unsigned revision = 2) : rev3_(revision == 3) { reset(); }
        unsigned revision() const { return rev3_ ? 3 : 2; }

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
        /// /RESET (Decoder::reset() and pulse_reset(), Apple II mode's too): every channel, CARD at
        /// its reset value, STATUS, REQ, CONTROL $70 and the hold-off.
        void reset() override;

        /// Channel `n`'s register `reg` (the window's offsets, revision 3's block's: ADDR $0-$2,
        /// COUNT $4-$5, MODE $6, CTRL $7, DEST $8-$A, CARD $C), read with no effect on the
        /// controller, whatever SELECT is: for tests and tools, which must never reach a channel by changing what the running
        /// software has set up. $FF for `n` of CHANNELS or more (no such channel) or a reserved
        /// register, as the window reads.
        uint8_t peek_channel(unsigned n, uint8_t reg) const;

        /// A test's fault (revision 3): the channel's block decoded with A6 stuck low, so channels 4-7's blocks
        /// answer as 0-3's (the shared registers, CONTROL and the ID decoded apart, as a CPLD's would be).
        void set_fault_a6_stuck(bool on) { a6_stuck_ = on; }

    private:
        struct Channel
        {
            uint32_t addr{0}, base_addr{0};
            uint32_t dest{0}, base_dest{0};
            uint32_t count{0}, base_count{0}; ///< bytes left; 0 in the register = 65,536
            uint8_t mode{0};
            uint8_t ctrl{0};
            uint8_t card{CARD_NONE};          ///< CARD: MODULE and WIDE
            bool running{false};              ///< a block or memory-to-memory transfer under way
        };

        unsigned selected() const { return static_cast<unsigned>((control_ & SELECT_MASK) >> SELECT_SHIFT); }
        /// Register `reg` ($0-$F) of channel `c`'s window.
        static uint8_t window(const Channel &c, unsigned reg);
        /// Write register `reg` ($0-$F) of channel `c`'s window (revision 3: its block).
        void write_channel(Channel &c, unsigned reg, uint8_t data);
        uint8_t peek_v3(uint32_t offset) const;
        void write_v3(uint32_t offset, uint8_t data);
        /// ABORT's write: the channels whose bits are set stop.
        void abort(uint8_t channels);
        uint8_t active() const; ///< revision 3's ACTIVE: each channel's ENABLE
        /// Move bytes or words on channel `n`; @return cycles used.
        unsigned transfer(Decoder &bus, unsigned n);
        /// `addr` after a transfer of `width` bytes (1 or 2): held by HOLD, down 1 by DEC (always bytes).
        static uint32_t step(uint32_t addr, uint8_t mode, unsigned width);
        static uint8_t byte_of(uint32_t v, unsigned i) { return static_cast<uint8_t>(v >> (8 * i)); }
        static void set_byte(uint32_t &v, unsigned i, uint8_t b);

        bool rev3_{false};   ///< revision 3's map and IEN (else revision 2's SELECT window and MODE.IRQ)
        bool a6_stuck_{false}; ///< set_fault_a6_stuck()
        std::array<Channel, CHANNELS> ch_{};
        uint8_t tc_{0};      ///< STATUS: terminal count, by channel
        uint8_t ien_{0};     ///< revision 3's IEN: terminal count interrupts, by channel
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
    };
} // namespace ooe::emu
