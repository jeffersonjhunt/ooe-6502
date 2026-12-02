#pragma once

/**
 * @file timeline.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The CPU's cycles on the master tick: where cycle n of the bus starts, and the other way round.
 * @version 0.1.0
 * @date 2026-12-01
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
 * change re-anchors at the cycle it takes effect, so the cycles before it keep the times they had. Both are
 * asked only from the anchor on: the decoder catches every device up to the anchor before it moves it.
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

        Timeline() : domain_(*ClockDomain::locked(DEFAULT_TICKS)) {}

        /// The master tick cycle `n` starts at (n at or after the anchor).
        Tick tick_of(std::uint64_t n) const { return base_tick_ + domain_.time_of(n - base_cycle_); }
        /// The cycles whole by tick `t` (t at or after the anchor).
        std::uint64_t cycle_at(Tick t) const { return base_cycle_ + domain_.cycles_at(t - base_tick_); }

        /// The domain the CPU runs on now.
        const ClockDomain &domain() const { return domain_; }

        /// From cycle `at` on, the CPU runs on `d`; the cycles before keep their times.
        void retime(const ClockDomain &d, std::uint64_t at)
        {
            base_tick_ = tick_of(at);
            base_cycle_ = at;
            domain_ = d;
        }

    private:
        ClockDomain domain_;
        Tick base_tick_{0};
        std::uint64_t base_cycle_{0};
    };
} // namespace ooe::emu
