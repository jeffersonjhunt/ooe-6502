#pragma once

/**
 * @file test_support.h
 * @brief A flat 64 KB bus for CPU tests.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Deliberately not apple1::Memory: that clears the PIA's key-ready flag on
 * any read of $D010 and ignores stores to ROM, and a CPU conformance suite
 * that walks all 64 KB must not be steered by the Apple-1's memory map.
 *
 * Tests reach a starting state with Cpu6502::set_regs(). Until Phase 2 the
 * core had no way to set registers, and Phase 0 went through reset() and
 * the reset vector instead; the results are identical (EMULATOR_PLAN.md §4).
 *
 * And the suites' time: test_time.h's durations (ms(), frames(),
 * video_frames() and the rest), turned into cycles at the machine's rate
 * (Machine::cpu_hz()), and oo1_clock.h for the native clock itself. A
 * device or chip tested on its own, with no bus, keeps the master tick
 * (timebase.h) as on one: BareClock runs it by a CPU clock's cycles.
 */

#include <array>
#include <cstdint>

#include "bus.h"
#include "cpu6502.h"
#include "oo1_clock.h"
#include "test_time.h"
#include "timebase.h"
#include "timeline.h"

namespace ooe::test
{
    /// Skip code registered with CTest (SKIP_RETURN_CODE) for absent fixtures.
    constexpr int SKIP = 77;

    /// A bare bus's CPU clock (no machine file: Timeline::DEFAULT_TICKS master ticks a cycle), whole Hz.
    inline constexpr uint32_t BARE_HZ = static_cast<uint32_t>(
        ooe::emu::timebase::ClockDomain::locked(ooe::emu::Timeline::DEFAULT_TICKS)->hz().floor());

    /// A duration in master ticks, rounded up to a tick (a bare device's wait, exact to the tick). Not for
    /// cpu_cycles(), which has no length in time.
    inline ooe::emu::timebase::Tick ticks(const Duration &d)
    {
        using W = ooe::emu::timebase::Wide;
        const W n = W(d.count) * d.num * ooe::emu::timebase::MASTER_HZ.num;
        const W q = W(d.den ? d.den : 1) * ooe::emu::timebase::MASTER_HZ.den;
        return static_cast<ooe::emu::timebase::Tick>((n + q - 1) / q);
    }

    /// n cycles of a `hz` clock in master ticks, rounded up (a crystal of its own, counted from its tick 0).
    inline ooe::emu::timebase::Tick ticks_of(uint64_t n, uint32_t hz)
    {
        return ooe::emu::timebase::ClockDomain::rational({hz, 1})->time_of(n);
    }

    /// A device or chip on its own, with no bus: the cycles of a CPU clock on the master tick, as a bus would
    /// count them. `hz` 0 is a bare bus's (Timeline::DEFAULT_TICKS a cycle); another rate is a domain of its own.
    class BareClock
    {
    public:
        explicit BareClock(uint32_t hz = 0)
            : cpu_(hz ? *ooe::emu::timebase::ClockDomain::rational({hz, 1})
                      : *ooe::emu::timebase::ClockDomain::locked(ooe::emu::Timeline::DEFAULT_TICKS))
        {
        }
        /// `n` cycles on: `device` brought up to the tick they end at (its advance_to()).
        template <typename D>
        void run(D &device, uint64_t n)
        {
            cycles_ += n;
            device.advance_to(now());
        }
        /// The tick the cycles so far end at.
        ooe::emu::timebase::Tick now() const { return cpu_.time_of(cycles_); }
        uint64_t cycles() const { return cycles_; }

    private:
        ooe::emu::timebase::ClockDomain cpu_;
        uint64_t cycles_{0};
    };

    class FlatBus : public ooe::emu::Bus
    {
    public:
        uint8_t read(uint16_t addr) override { return mem_[addr]; }
        void write(uint16_t addr, uint8_t data) override { mem_[addr] = data; }
        uint8_t peek(uint16_t addr) const override { return mem_[addr]; }

        uint8_t &at(uint16_t addr) { return mem_[addr]; }

    private:
        std::array<uint8_t, 65536> mem_{};
    };
} // namespace ooe::test
