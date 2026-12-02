#pragma once

/**
 * @file device.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief A chip on the bus: addressed by offset within its mapping.
 * @version 0.9.0
 * @date 2026-12-01
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * A device sees what a chip sees: its own low address lines, not the
 * system address. The decoder (decoder.h) does the chip select and passes
 * `offset = physical address - mapping base`, so the same Pia6821 works at
 * $D010 on an Apple-1 and wherever the backplane's I/O module puts it.
 *
 * Time (phase B, B-3a): the emulator keeps the master tick (timebase.h), and
 * the bus's Timeline (timeline.h) says where each CPU cycle is on it. A
 * device that answers timed() is brought up to a tick by advance_to(): the
 * decoder catches it up just before each access to it, to the start of the
 * access's cycle, so a 6522 counter read mid-instruction is exact, and at
 * the IRQ check after each instruction, so a timer interrupt is seen after
 * the very instruction it fired in. Untimed devices (RAM, ROM) are never
 * caught up, which keeps that free for them.
 *
 * A device moves to the tick one at a time (B-3). Until it does, the
 * adapter here keeps it as it was: the default advance_to() turns the ticks
 * into the CPU's cycles on the timeline and calls the old tick(cycles), and
 * the device is caught up at every IRQ check, as before. A device that keeps
 * the tick itself answers scheduled(): it overrides advance_to() and says in
 * next_event() when its state next changes without an access (a timer's
 * expiry, a sector in, a millisecond tick), so the IRQ check catches it up
 * only when that is due (the event queue, decoder.h); anything that moves
 * that event outside an access to it (a card put in) calls reschedule().
 *
 * DMA: a card whose mapping is wired (Mapping::drq) raises drq() on the
 * shared /DREQ, and the DMA controller polls the cards and grants the
 * channel whose CARD names the card's module, which it puts on PS0-PS3.
 * The grant cycles are fly-by: the card drives or takes the data while the
 * controller addresses memory, so dack_read() and dack_write() have no
 * offset. `tc` marks the transfer's last byte or word (the TC line).
 *
 * Word grants (step B4, CARD's WIDE): a grant may move a word on D0-D15,
 * the even byte on D0-D7. A card whose data register takes words says so
 * by overriding dack_read_word() and dack_write_word(); the defaults are a
 * card with D0-D7 only, as the bus sees it: its register moves once a
 * grant, D8-D15 float high to memory and the odd byte from memory is lost.
 * That is why WIDE must not be set on such a card's channel.
 */

#include <cstddef>
#include <cstdint>

#include "timebase.h"
#include "timeline.h"

namespace ooe::emu
{
    class Device;

    /// What a scheduled device tells when its next event moves outside an access to it (the decoder).
    class Scheduler
    {
    public:
        virtual void reschedule(const Device &device) = 0;
        /// Bring `device` up to now, before a host's call changes it between instructions (a card put in).
        virtual void bring_up(const Device &device) = 0;

    protected:
        ~Scheduler() = default;
    };

    class Device
    {
    public:
        virtual ~Device() = default;

        /// Bytes of address space the device decodes (its mapping's natural size).
        virtual size_t size() const = 0;

        /// CPU read. May have side effects (a 6821 clears its flags).
        virtual uint8_t read(uint32_t offset) = 0;
        /// read() without the side effects, for the debugger.
        virtual uint8_t peek(uint32_t offset) const = 0;
        /// CPU write. A ROM ignores it.
        virtual void write(uint32_t offset, uint8_t data) = 0;
        /// Loader-side write, past any read-only rule.
        virtual void poke(uint32_t offset, uint8_t data) { write(offset, data); }

        /// The backplane's /RESET (power-up, START, a pulse). Most cards keep
        /// running through it, their own controllers unaffected; one that
        /// stops for it says so here.
        virtual void bus_reset() {}

        /// Interrupt output, active high. Only reaches the CPU if the mapping wires it.
        virtual bool irq() const { return false; }

        /// True if the device keeps time (advance_to() does something).
        virtual bool timed() const { return false; }
        /// The adapter's side (B-3): `cycles` CPU cycles have passed since the
        /// last tick. Only a device not yet on the master tick has it.
        virtual void tick(uint64_t cycles) { (void)cycles; }

        /// Time has reached master tick `t`: everything due at or before it has happened. Only called on
        /// timed devices, and `t` never goes back. The default is the adapter: the timeline's cycles whole
        /// by `t` since the last call, given to tick().
        virtual void advance_to(timebase::Tick t)
        {
            if (!timeline_)
                return;
            const uint64_t c = timeline_->cycle_at(t);
            if (c > adapted_)
            {
                tick(c - adapted_);
                adapted_ = c;
            }
        }
        /// True if the device keeps the master tick itself and says when its next event is: the IRQ check
        /// then catches it up only when next_event() is due. False (the adapter): at every IRQ check.
        virtual bool scheduled() const { return false; }
        /// next_event()'s answer for a device waiting on nothing.
        static constexpr timebase::Tick NO_EVENT = UINT64_MAX;
        /// A scheduled device: the tick of its next change of state that no access makes (an interrupt
        /// raised, a request pulled, a sector in), or NO_EVENT. Asked after each catch-up and access.
        virtual timebase::Tick next_event() const { return NO_EVENT; }

        /// The adapter as the decoder drives it: the timeline's cycle `cycle` is where advance_to()'s tick
        /// falls (cycle_at(tick_of(cycle)) == cycle), so the cycles go to tick() without the round trip.
        void adapt_to(uint64_t cycle)
        {
            if (cycle > adapted_)
            {
                tick(cycle - adapted_);
                adapted_ = cycle;
            }
        }

        /// The bus's timeline and scheduler, and its cycle now: from Decoder::map(), once.
        void attach_time(const Timeline *timeline, Scheduler *scheduler, uint64_t cycle)
        {
            timeline_ = timeline;
            scheduler_ = scheduler;
            adapted_ = cycle;
        }

        /// The card wants a DMA transfer: with its mapping wired (Mapping::drq) it pulls the
        /// backplane's /DREQ, pulls its module's data line in the DMA controller's poll, and in a
        /// grant naming it holds /DREQ while it wants another transfer after this one.
        virtual bool drq() const { return false; }
        /// A grant naming the card on PS0-PS3 (/DMA low), card to memory: the byte the card puts on
        /// the bus.
        virtual uint8_t dack_read(bool tc)
        {
            (void)tc;
            return 0xFF;
        }
        /// A grant naming the card, memory to card: the byte on the bus.
        virtual void dack_write(uint8_t data, bool tc)
        {
            (void)data;
            (void)tc;
        }
        /// A word grant, card to memory: D0-D7 the even byte, D8-D15 the odd. Default: a card with
        /// D0-D7 only, its byte once and D8-D15 pulled up.
        virtual uint16_t dack_read_word(bool tc) { return static_cast<uint16_t>(0xFF00u | dack_read(tc)); }
        /// A word grant, memory to card. Default: a card with D0-D7 only takes the even byte, once.
        virtual void dack_write_word(uint16_t data, bool tc) { dack_write(static_cast<uint8_t>(data), tc); }

    protected:
        /// The bus's timeline, or nullptr off a bus.
        const Timeline *timeline() const { return timeline_; }
        /// Before a host's call changes the device between instructions: catch it up to now (on a bus).
        void catch_up_self() const
        {
            if (scheduler_)
                scheduler_->bring_up(*this);
        }
        /// next_event() moved outside an access (a card put in, a host's call): the scheduler asks again.
        void reschedule() const
        {
            if (scheduler_)
                scheduler_->reschedule(*this);
        }

    private:
        const Timeline *timeline_{nullptr};
        Scheduler *scheduler_{nullptr};
        uint64_t adapted_{0}; ///< the adapter's cycles given to tick() so far
    };
} // namespace ooe::emu
