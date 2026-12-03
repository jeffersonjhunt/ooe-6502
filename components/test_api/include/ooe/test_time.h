#pragma once

/**
 * @file ooe/test_time.h
 * @brief How long, not how many cycles: the suites' durations, turned into CPU cycles at the machine's rate.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * A suite that waits on a device (a splash, a sector, a key repeat, a frame) says how long it waits, `ms(500)`,
 * and the cycles come from the rate the machine under test runs at: `cycles(ms(500), machine)` or
 * `run_for(session, ms(500))`, which read its `cpu_hz()` (Machine::cpu_hz(), Session::cpu_hz(), or a rig's own
 * that passes one of those on). So when the clock moves, one accessor moves and the suites don't. A count that is
 * CPU work and not time ("enough instructions", a VIA timer's reload) stays a plain number, or `cpu_cycles(n)`
 * where a Duration is wanted.
 *
 * The rounding is each figure's as the suites had it: `us()`, `ms()` and `seconds()` floor the whole duration
 * (the `_ceil` forms round it up: a busy time that mustn't end early); `frames(n)` is n whole sixtieths, each
 * floored (the 60 Hz frame a BIOS or OODOS counts), and `video_frames(n)` n whole frames of the video card's
 * 800 x 525 dot clocks at 25.175 MHz, each to the nearest cycle.
 *
 * Header-only, with no emulator headers: the rate is anything with `cpu_hz()`, or a number given to `at()`.
 */

#include <cstdint>

namespace ooe::test
{
    /// A length of time: `count` units of `num` / `den` seconds (den 0: `count` CPU cycles, whatever the rate).
    struct Duration
    {
        enum class Round : uint8_t
        {
            down,    ///< the floor
            up,      ///< the ceiling
            nearest, ///< halves up
        };

        uint64_t count{0};
        uint64_t num{0};
        uint64_t den{0};
        bool whole_units{false}; ///< each unit rounded to whole cycles, then multiplied (frames)
        Round round{Round::down};

        /// The duration in CPU cycles at `hz`.
        constexpr uint64_t at(uint64_t hz) const
        {
            if (den == 0)
                return count;
            return whole_units ? count * scale(hz * num) : scale(hz * num * count);
        }

    private:
        constexpr uint64_t scale(uint64_t x) const
        {
            switch (round)
            {
            case Round::up:
                return (x + den - 1) / den;
            case Round::nearest:
                return (x + den / 2) / den;
            case Round::down:
                break;
            }
            return x / den;
        }
    };

    constexpr Duration us(uint64_t n) { return {n, 1, 1'000'000}; }
    constexpr Duration us_ceil(uint64_t n) { return {n, 1, 1'000'000, false, Duration::Round::up}; }
    constexpr Duration ms(uint64_t n) { return {n, 1, 1'000}; }
    constexpr Duration ms_ceil(uint64_t n) { return {n, 1, 1'000, false, Duration::Round::up}; }
    constexpr Duration seconds(uint64_t n) { return {n, 1, 1}; }
    /// n sixtieths of a second, each a whole (floored) number of cycles.
    constexpr Duration frames(uint64_t n) { return {n, 1, 60, true}; }
    /// n of the video card's frames (800 x 525 dot clocks at 25.175 MHz), each to the nearest cycle.
    constexpr Duration video_frames(uint64_t n) { return {n, 800 * 525, 25'175'000, true, Duration::Round::nearest}; }
    /// n CPU cycles, at any rate.
    constexpr Duration cpu_cycles(uint64_t n) { return {n, 0, 0}; }

    /// The duration in cycles of `clocked`'s CPU (anything with `cpu_hz()`: a Machine, a Session, a rig).
    template <typename Clocked>
    uint64_t cycles(const Duration &d, const Clocked &clocked)
    {
        return d.at(clocked.cpu_hz());
    }

    /// The duration in seconds, at `clocked`'s rate, of `n` of its CPU's cycles (a measurement's report).
    template <typename Clocked>
    double seconds_of(uint64_t n, const Clocked &clocked)
    {
        return static_cast<double>(n) / static_cast<double>(clocked.cpu_hz());
    }

    /// The same in milliseconds.
    template <typename Clocked>
    double ms_of(uint64_t n, const Clocked &clocked)
    {
        return static_cast<double>(n) * 1000.0 / static_cast<double>(clocked.cpu_hz());
    }

    /// Runs `target` (anything with `cpu_hz()` and `run(cycles)`) for `d` at its rate. @return what its run() does
    template <typename Target>
    auto run_for(Target &target, const Duration &d)
    {
        return target.run(cycles(d, target));
    }
} // namespace ooe::test
