#pragma once

/**
 * @file timeline.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The CPU's cycles on the master tick: where cycle n of the bus starts, and the other way round.
 * @version 0.3.0
 * @date 2026-12-26
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Phase B, B-3a. The bus counts CPU cycles (Decoder::now()); a device that keeps time takes it in master ticks
 * (timebase.h), so the two meet here. The CPU runs on one clock domain at a time, and changes it at an
 * instruction's end (Apple II mode in and out, a speed picked): the timeline is anchored, a tick and a cycle
 * that are the same moment, and every later cycle is the domain's time from there:
 *
 *   tick_of(n) = base_tick + domain.time_of(n - base_cycle)
 *   cycle_at(t) = base_cycle + domain.cycles_at(t - base_tick)
 *
 * so cycle_at(tick_of(n)) == n (timebase.h's inverse rule) and the CPU's cycles never drift from the tick. A
 * change re-anchors at the cycle it takes effect, so the cycles before it keep the times they had. With one CPU both
 * are asked only from the anchor on: the decoder catches every device up to the anchor before it moves it.
 *
 * Two CPUs (0.2.0, the dual-816 card's, ooe-6502 issue 113): CPU 0's count anchors a change, and CPU 1 may be up to
 * an instruction behind it then, so its next cycles come before the anchor. Those keep the segment before it: the
 * previous anchor and domain are kept, and a cycle (or tick) between the two anchors is timed by them, as it was
 * before the change. Further back than the previous anchor is never asked; it is given the previous anchor's tick
 * (or cycle), not a wrapped one.
 */

#include "timebase.h"

#include <cstdint>

namespace ooe::emu
{
    class Timeline
    {
    public:
        using Tick = timebase::Tick;
        using ClockDomain = timebase::ClockDomain;

        /// A machine with no clock lines runs its CPU at 35 ticks a cycle (8,181,818 Hz), as cpu_hz() says.
        static constexpr std::uint64_t DEFAULT_TICKS = 35;

        Timeline() : domain_(*ClockDomain::locked(DEFAULT_TICKS)), shortest_(domain_.shortest()) {}

        /// The master tick cycle `n` starts at (before the anchor: the previous segment's, above).
        Tick tick_of(std::uint64_t n) const
        {
            if (n < base_cycle_)
                return n < prev_cycle_ ? prev_tick_ : prev_tick_ + prev_.time_of(n - prev_cycle_);
            return base_tick_ + domain_.time_of(n - base_cycle_);
        }
        /// The cycles whole by tick `t` (before the anchor: the previous segment's).
        std::uint64_t cycle_at(Tick t) const
        {
            if (t < base_tick_)
                return t < prev_tick_ ? prev_cycle_ : prev_cycle_ + prev_.cycles_at(t - prev_tick_);
            return base_cycle_ + domain_.cycles_at(t - base_tick_);
        }

        /// The domain the CPU runs on now.
        const ClockDomain &domain() const { return domain_; }
        /// (0.3.0) Where that domain starts (the anchor's cycle), and its shortest cycle in ticks: from the anchor on,
        /// tick_of(n + 1) - tick_of(n) >= shortest() (CpuPair's order by counts, ooe-6502 issue 123).
        std::uint64_t anchor() const { return base_cycle_; }
        Tick shortest() const { return shortest_; }

        /// From cycle `at` on, the CPU runs on `d`; the cycles before keep their times.
        void retime(const ClockDomain &d, std::uint64_t at)
        {
            const Tick tick = tick_of(at);
            if (at != base_cycle_) // a second change at the same cycle keeps the segment before both
            {
                prev_ = domain_; // the segment before, for a second CPU's cycles behind `at`
                prev_tick_ = base_tick_;
                prev_cycle_ = base_cycle_;
            }
            base_tick_ = tick;
            base_cycle_ = at;
            domain_ = d;
            shortest_ = d.shortest();
        }

    private:
        ClockDomain domain_;
        Tick shortest_; ///< domain_.shortest()
        Tick base_tick_{0};
        std::uint64_t base_cycle_{0};
        ClockDomain prev_{domain_}; ///< the segment before the anchor: its domain, anchor tick and cycle
        Tick prev_tick_{0};
        std::uint64_t prev_cycle_{0};
    };
} // namespace ooe::emu
