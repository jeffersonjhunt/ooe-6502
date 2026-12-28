#pragma once

/**
 * @file backplane_queue.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The dual-816 card's backplane: its write queue, its order, the poll after an I/O access and the /IRQ hold.
 * @version 0.4.0
 * @date 2026-12-26
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The spec is oo-2's hw/design.md (main 97adac7 with oo-2 PR 58, docs/55-poll-when-low): "The backplane on the dual-816 card", "The backplane's write
 * queue", "MONSEL: the copies on the backplane" and "Interrupts on the dual-816 card". The north bridge's revision
 * 6 (oo2_bridge.h) holds one and gives it to the decoder (NorthBridge::backplane()), which sends it the CPU's
 * cycles that the bridge's route marks (Route::BP_IO, BP_APERTURE, COPY, POLL); every other cycle (the CPU card's
 * RAM and flash, the bridge's and the DMA controller's registers) never reaches the backplane and costs it nothing.
 *
 * The model is of time: the backplane follows CPU 0's clock, so its cycles are the decoder's bus cycles, and the
 * queue keeps when the backplane is next free (free_at()) and when each of its entries leaves it. What a card is
 * sent is applied at once, in the CPU's own cycle, so every card sees the CPU's accesses in the order they were
 * made, which is the order the queue keeps; only the time a posted write reaches its card runs ahead of the board's,
 * by at most the queue's drain: twelve backplane cycles while /IRQ is low (four I/O writes and the poll after
 * each), eight with it high, more only by a card's /WAIT. A CPU's accesses:
 *
 * - **An I/O write** is posted: an entry, its backplane cycle the card's as now (1 + the I/O wait state + the card's
 *   /WAIT), starting when the backplane is free, no sooner than the CPU's cycle. The CPU waits only while the queue
 *   is full (DEPTH entries not yet gone), for the oldest to go.
 * - **An I/O read** waits for what is queued before it, then takes its cycles as now; the CPU is held for both.
 * - **After either,** while the backplane's /IRQ is low during the access (a card asserting it, or a poll still due
 *   after an earlier access, whose clearing write may not have reached its card on the board), the poll is made
 *   on the backplane (POLL_CYCLES: one cycle, no wait state), ahead of anything asked later, and until it is made
 *   the backplane cards' interrupts are held off that CPU's /IRQ (held()). With /IRQ high no card can have been
 *   cleared, so no poll is due and no hold starts (the owner, 2026-12-26, from this model's first measurement).
 * - **An aperture write** is posted as an I/O write is, in one backplane cycle (+ the card's /WAIT). An even byte
 *   waits in its entry for its CPU's next cycle, and a write of the odd byte above it in that cycle joins it, one
 *   word cycle: a 16-bit store's two bytes. Neither starts nor extends the hold.
 * - **An aperture read** waits for what is queued, then takes its cycles; no poll follows.
 * - **A MONSEL copy** (the watched CPU's RAM or flash cycle) takes an entry and one backplane cycle straight after
 *   the cycle it copies, after what is queued, and the CPU's next cycle waits for it to end.
 * - **A read of the poll** (IRQL, IRQH, IRQWHO, the native IRQ vector) makes no backplane cycle; it waits, as an
 *   I/O read does, for what is queued before it and the poll that is due, so it reads what revision 5's fresh poll
 *   would. With nothing queued it costs nothing.
 *
 * What a bus master asks for goes after what is queued too: take() for DMA revision 5's backplane takes (E3,
 * ooe-6502 issue 112) and the external grant, which the decoder drains before it grants (the Console card's).
 *
 * Two CPUs are kept apart in the hold and in an entry's owner (CPU 1's cycles from ooe-6502 issue 113, CpuPair).
 */

#include <array>
#include <cstdint>

namespace ooe::emu
{
    class BackplaneQueue
    {
    public:
        static constexpr unsigned DEPTH = 4; ///< entries (hw/design.md: proposed, S1)
        static constexpr unsigned CPUS = 2;
        /// The poll after an I/O access, while /IRQ is low: one backplane cycle, no wait state.
        static constexpr unsigned POLL_CYCLES = 1;

        /// An I/O read by CPU `cpu` at bus cycle `n` (its start), the card's cycle `cost` backplane cycles long;
        /// `irq_low`: the backplane's /IRQ low during it, so the poll follows. @return the cycles the CPU is held
        /// past its own one
        unsigned io_read(uint64_t n, unsigned cost, unsigned cpu, bool irq_low)
        {
            const uint64_t start = after_queue(n);
            free_ = start + cost;
            poll_after(cpu, irq_low);
            return static_cast<unsigned>(start - n) + cost - 1;
        }
        /// An I/O write, posted, `irq_low` as io_read()'s. @return the cycles the CPU waits for room
        unsigned io_write(uint64_t n, unsigned cost, unsigned cpu, bool irq_low)
        {
            const unsigned stall = room(n);
            push(after_queue(n + stall), cost, cpu, NO_JOIN);
            poll_after(cpu, irq_low);
            return stall;
        }
        /// An aperture read. @return the cycles the CPU is held past its own one
        unsigned aperture_read(uint64_t n, unsigned cost)
        {
            const uint64_t start = after_queue(n);
            free_ = start + cost;
            return static_cast<unsigned>(start - n) + cost - 1;
        }
        /// An aperture write of the byte at A0-A23 `physical`, posted; the odd byte joins the even one its CPU
        /// wrote in the cycle before. @return the cycles the CPU waits for room
        unsigned aperture_write(uint64_t n, uint32_t physical, unsigned cost, unsigned cpu)
        {
            if ((physical & 1) && joinable_[cpu % CPUS] == physical - 1 && next_[cpu % CPUS] == n)
            {
                joinable_[cpu % CPUS] = NO_JOIN; // one word cycle, in the even byte's entry
                return 0;
            }
            const unsigned stall = room(n);
            const bool even = !(physical & 1);
            // An even byte waits in its entry for its CPU's next cycle, to see whether the odd one joins it.
            push(after_queue(n + stall + (even ? 1 : 0)), cost, cpu, even ? physical : NO_JOIN);
            next_[cpu % CPUS] = n + stall + 1;
            return stall;
        }
        /// A MONSEL copy of CPU `cpu`'s cycle at `n`, `length` cycles long (its own and its built-in wait states).
        /// @return the cycles the CPU's next cycle waits for the copy, which the decoder adds to this one's
        unsigned copy(uint64_t n, unsigned length, unsigned cpu)
        {
            const uint64_t end_of_cycle = n + length;
            const unsigned stall = room(end_of_cycle);
            const uint64_t start = after_queue(end_of_cycle + stall);
            push(start, 1, cpu, NO_JOIN);
            return static_cast<unsigned>(start + 1 - end_of_cycle);
        }
        /// A read of the poll by CPU `cpu` at `n`: the cycles it waits for what is queued (a write that raises or
        /// clears an interrupt reaching its card) and for the poll that is due.
        unsigned poll_wait(uint64_t n, unsigned cpu) const
        {
            const uint64_t queued = free_ > hold_[cpu % CPUS] ? free_ : hold_[cpu % CPUS];
            return queued > n ? static_cast<unsigned>(queued - n) : 0u;
        }
        /// The backplane cards' interrupts held off CPU `cpu`'s /IRQ at bus cycle `n`: a poll is due after its last
        /// I/O access.
        bool held(unsigned cpu, uint64_t n) const { return n < hold_[cpu % CPUS]; }
        /// The bus cycle CPU `cpu`'s hold ends (held() false from it on).
        uint64_t hold_end(unsigned cpu) const { return hold_[cpu % CPUS]; }

        /// A bus master's take asked at `n`, `cycles` long: it goes after what is queued. @return its first cycle
        uint64_t take(uint64_t n, uint64_t cycles)
        {
            const uint64_t start = after_queue(n);
            free_ = start + cycles;
            return start;
        }
        /// The backplane write cycles queued since the last reset: each entry once, a joined word one.
        uint64_t write_cycles() const { return made_; }
        /// The end of the last poll made after an I/O access (either CPU's), or 0.
        uint64_t last_poll() const { return last_poll_; }
        /// The bus cycle from which the backplane has nothing left to do: every entry gone, and the poll made.
        uint64_t free_at() const { return free_; }
        /// The backplane was busy until `end` with something of the decoder's own (the external grant's cycles).
        void busy_until(uint64_t end)
        {
            if (end > free_)
                free_ = end;
        }
        /// /RESET: nothing queued, no hold.
        void reset() { *this = BackplaneQueue{}; }

    private:
        static constexpr uint32_t NO_JOIN = 0xFFFFFFFF;

        uint64_t after_queue(uint64_t n) const { return n > free_ ? n : free_; }
        /// The cycles a CPU at `n` waits for an entry: none while the queue has room, else until the oldest goes.
        unsigned room(uint64_t n)
        {
            while (count_ && ends_[head_] <= n) // gone
            {
                head_ = (head_ + 1) % DEPTH;
                --count_;
            }
            if (count_ < DEPTH)
                return 0;
            const uint64_t oldest = ends_[head_];
            head_ = (head_ + 1) % DEPTH;
            --count_;
            return static_cast<unsigned>(oldest - n);
        }
        void push(uint64_t start, unsigned cost, unsigned cpu, uint32_t joinable)
        {
            free_ = start + cost;
            ++made_;
            ends_[(head_ + count_) % DEPTH] = free_;
            ++count_;
            joinable_[cpu % CPUS] = joinable;
        }
        void poll_after(unsigned cpu, bool irq_low)
        {
            joinable_[cpu % CPUS] = NO_JOIN;
            if (!irq_low)
                return; // no card interrupting: nothing to poll, nothing to hold
            free_ += POLL_CYCLES;
            hold_[cpu % CPUS] = last_poll_ = free_;
        }

        uint64_t free_{0};                  ///< free_at()
        uint64_t last_poll_{0};             ///< last_poll()
        uint64_t made_{0};                  ///< write_cycles()
        std::array<uint64_t, DEPTH> ends_{}; ///< each entry's last cycle + 1, oldest at head_
        unsigned head_{0}, count_{0};
        std::array<uint64_t, CPUS> hold_{}; ///< each CPU's hold: the end of the poll after its last I/O access
        std::array<uint32_t, CPUS> joinable_{NO_JOIN, NO_JOIN}; ///< an even aperture byte waiting for its odd one
        std::array<uint64_t, CPUS> next_{}; ///< the cycle that CPU's next cycle starts at, for joining
    };
} // namespace ooe::emu
