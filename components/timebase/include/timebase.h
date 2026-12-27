#pragma once

/**
 * @file timebase.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The emulator's master tick, and the clock domains that count in it.
 * @version 0.2.0
 * @date 2026-12-01
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Phase B's timebase (B-2a). The emulator keeps one time, the master tick: 6,300,000,000 / 22 Hz, twenty
 * times the OO-1's 14.31818 MHz crystal. Every clock locked to that crystal is a whole number of ticks a
 * cycle (the crystal 20, 7.16 MHz 40, 8.18 MHz 35, 10.23 MHz 28, the Disk II's sequencer 140), and Apple II
 * mode's CPU a fixed pattern of them (64 cycles of 280 and a 65th of 320: 18,240 ticks a line). A clock on a
 * crystal of its own (a video dot clock, a UART's, a sound chip's, the RTC's 32.768 kHz) is a rational rate,
 * and its cycles land between ticks.
 *
 * The emulator owns the master tick and this machinery; a machine names its clocks in its machine file
 * (B-2b), and nothing here knows any one machine's. Nothing uses this yet: B-2b gives the machine file its
 * clock lines, B-3 the devices their time.
 *
 * Both directions are computed from the count, never by adding up rounded periods, so no domain drifts:
 * cycle n of a 1 MHz domain is as exact after 10^9 cycles as after one. The two are each other's inverse,
 * in the sense a scheduler needs:
 *
 *   cycles_at(t) >= n  exactly when  t >= time_of(n)
 *
 * time_of(n) is the first tick by which n cycles are whole (the tick cycle n starts at, rounded up when it
 * starts between ticks), cycles_at(t) the cycles whole by tick t. So cycles_at(time_of(n)) == n for every
 * domain no faster than the master, which every domain is (the factories refuse one that isn't).
 *
 * The products need 128 bits (a cycle count times a rate's numerator); unsigned __int128 is GCC's and
 * Clang's, Emscripten's (wasm32) and Apple Clang's, the compilers that build this.
 */

#include <cstdint>
#include <optional>

namespace ooe::emu::timebase
{
    /// Master ticks since power-on. 2^64 ticks is over 2,000 years.
    using Tick = std::uint64_t;
    /// A domain's cycles since power-on.
    using Cycles = std::uint64_t;

    __extension__ typedef unsigned __int128 Wide; ///< the products' width (__extension__: -Wpedantic)

    /// A rate in Hz, num / den, both nonzero. Kept as given; reduced() for comparing.
    struct Rational
    {
        std::uint64_t num = 0;
        std::uint64_t den = 1;

        /// The same rate in lowest terms.
        constexpr Rational reduced() const;

        /// Equal rates, whatever their terms (6/4 == 3/2).
        friend constexpr bool operator==(const Rational &a, const Rational &b)
        {
            return Wide(a.num) * b.den == Wide(b.num) * a.den;
        }
        friend constexpr bool operator!=(const Rational &a, const Rational &b) { return !(a == b); }

        /// The whole Hz, rounded down (what a page shows as a clock).
        constexpr std::uint64_t floor() const { return den ? num / den : 0; }
    };

    /// The master tick's rate: 20 x OSC, OSC being 315,000,000 / 22 Hz (14.31818 MHz).
    inline constexpr Rational MASTER_HZ{6'300'000'000u, 22u};

    namespace detail
    {
        constexpr Wide gcd(Wide a, Wide b)
        {
            while (b != 0)
            {
                const Wide r = a % b;
                a = b;
                b = r;
            }
            return a;
        }

        constexpr Wide ceil_div(Wide a, Wide b) { return a / b + (a % b != 0 ? 1 : 0); }

        /// (ooe-6502 issue 123's C3) a x b, and a x b + c for c < 2^63, fit in 64 bits: their lengths in bits add
        /// to 63 or less. The 64-bit sums below are then exact: the 128-bit ones' answer without their cost (a call
        /// of its own in the web build).
        constexpr bool narrow(std::uint64_t a, std::uint64_t b)
        {
            const unsigned bits = (a ? 64u - static_cast<unsigned>(__builtin_clzll(a)) : 0u) +
                                  (b ? 64u - static_cast<unsigned>(__builtin_clzll(b)) : 0u);
            return bits <= 63;
        }

        constexpr std::uint64_t saturate(Wide v)
        {
            return v > Wide(UINT64_MAX) ? UINT64_MAX : static_cast<std::uint64_t>(v);
        }
    } // namespace detail

    constexpr Rational Rational::reduced() const
    {
        const Wide g = detail::gcd(num, den);
        if (g == 0)
            return *this;
        return {static_cast<std::uint64_t>(num / g), static_cast<std::uint64_t>(den / g)};
    }

    /**
     * One clock, counted in master ticks.
     *
     * - locked: every cycle `ticks` long (a divisor of the master: the OO-1's crystal, its CPU, the Disk II).
     * - patterned: cycles `ticks` long, but every `period`th one `long_ticks` (Apple II mode: 280, and 320 on
     *   the 65th). Cycle 0 starts the pattern; the long cycle is the last of each group.
     * - rational: a crystal of its own, at `hz` (no faster than the master); a cycle is MASTER_HZ / hz ticks,
     *   a fraction, and the domain keeps it exactly.
     *
     * The factories return nullopt for a domain that can't be kept: a zero, a cycle shorter than a tick, a
     * rate whose ratio to the master won't fit 64 bits a side in lowest terms.
     */
    class ClockDomain
    {
    public:
        enum class Kind : std::uint8_t
        {
            Locked,
            Patterned,
            Rational,
        };

        /// Every cycle `ticks` master ticks.
        static constexpr std::optional<ClockDomain> locked(std::uint64_t ticks)
        {
            if (ticks == 0)
                return std::nullopt;
            return ClockDomain(Kind::Locked, ticks, 1, 1, ticks);
        }

        /// Cycles of `ticks`, every `period`th (the last of each group of `period`) of `long_ticks`.
        static constexpr std::optional<ClockDomain> patterned(std::uint64_t ticks, std::uint64_t period,
                                                              std::uint64_t long_ticks)
        {
            if (ticks == 0 || period == 0 || long_ticks == 0 ||
                Wide(period - 1) * ticks + long_ticks > Wide(UINT64_MAX))
                return std::nullopt; // a zero, or a group too long to count in 64 bits
            return ClockDomain(Kind::Patterned, ticks, 1, period, long_ticks);
        }

        /// A crystal of its own at `hz`. A cycle is MASTER_HZ / hz ticks, kept as a fraction in lowest terms.
        static constexpr std::optional<ClockDomain> rational(Rational hz)
        {
            if (hz.num == 0 || hz.den == 0)
                return std::nullopt;
            // Ticks a cycle: (master.num x hz.den) / (master.den x hz.num).
            Wide a = Wide(MASTER_HZ.num) * hz.den;
            Wide b = Wide(MASTER_HZ.den) * hz.num;
            const Wide g = detail::gcd(a, b);
            a /= g;
            b /= g;
            if (a < b || a > Wide(UINT64_MAX) || b > Wide(UINT64_MAX))
                return std::nullopt; // faster than the master, or too fine a fraction to keep
            return ClockDomain(Kind::Rational, static_cast<std::uint64_t>(a), static_cast<std::uint64_t>(b), 1,
                               static_cast<std::uint64_t>(a));
        }

        constexpr Kind kind() const { return kind_; }
        /// (0.2.0) The fewest master ticks any one cycle takes: a rational domain's cycles are num/den rounded down
        /// or up, so time_of(n + 1) - time_of(n) is at least this for every n (ooe-6502 issue 123: CpuPair's order).
        constexpr Tick shortest() const
        {
            switch (kind_)
            {
            case Kind::Locked:
                return num_;
            case Kind::Patterned:
                return num_ < long_ ? num_ : long_;
            case Kind::Rational:
                return num_ / den_;
            }
            return 0;
        }

        /// The master tick by which n cycles are whole: where cycle n starts (rounded up to a tick when it
        /// starts between two).
        constexpr Tick time_of(Cycles n) const
        {
            switch (kind_)
            {
            case Kind::Locked:
                if (detail::narrow(n, num_))
                    return n * num_;
                return detail::saturate(Wide(n) * num_);
            case Kind::Patterned:
                return detail::saturate(Wide(n / period_) * group() + Wide(n % period_) * num_);
            case Kind::Rational:
                if (detail::narrow(n, num_))
                {
                    const std::uint64_t p = n * num_; // < 2^63: the quotient plus one fits
                    return p / den_ + (p % den_ != 0 ? 1 : 0);
                }
                return detail::saturate(detail::ceil_div(Wide(n) * num_, den_));
            }
            return 0;
        }

        /// The cycles whole by master tick t.
        constexpr Cycles cycles_at(Tick t) const
        {
            switch (kind_)
            {
            case Kind::Locked:
                return t / num_;
            case Kind::Patterned: {
                const Tick groups = t / group();
                const Wide in = t % group() / num_;                  // whole short cycles into this one
                const Wide k = in < period_ - 1 ? in : period_ - 1; // the long one ends the group
                return detail::saturate(Wide(groups) * period_ + k);
            }
            case Kind::Rational:
                if (detail::narrow(t, den_))
                    return t * den_ / num_;
                return detail::saturate(Wide(t) * den_ / num_);
            }
            return 0;
        }

        /// The domain's rate in Hz, exact (a patterned domain's over a whole group), in lowest terms.
        constexpr Rational hz() const
        {
            // MASTER_HZ x cycles / ticks, over one group (locked: 1 cycle; rational: den_ cycles in num_ ticks).
            const Wide cycles = kind_ == Kind::Rational ? Wide(den_) : Wide(period_);
            const Wide n = Wide(MASTER_HZ.num) * cycles;
            const Wide d = Wide(MASTER_HZ.den) * group();
            const Wide g = detail::gcd(n, d);
            return {detail::saturate(n / g), detail::saturate(d / g)};
        }

        /// The ticks a cycle: a locked or patterned domain's short cycle; a rational one's, num / den.
        constexpr Rational ticks_per_cycle() const
        {
            return kind_ == Kind::Rational ? Rational{num_, den_} : Rational{num_, 1};
        }

    private:
        /// One group's ticks: a patterned domain's pattern (the factory holds it to 64 bits); a locked domain's
        /// cycle; a rational one's num_ (den_ cycles).
        constexpr Tick group() const { return (period_ - 1) * num_ + long_; }

        constexpr ClockDomain(Kind kind, std::uint64_t num, std::uint64_t den, std::uint64_t period,
                              std::uint64_t long_ticks)
            : kind_(kind), num_(num), den_(den), period_(period), long_(long_ticks)
        {
        }

        Kind kind_;
        std::uint64_t num_;    ///< ticks a cycle (locked, patterned's short cycle), or its numerator (rational)
        std::uint64_t den_;    ///< 1, or a rational domain's denominator
        std::uint64_t period_; ///< cycles a group (patterned); 1 otherwise
        std::uint64_t long_;   ///< the group's last cycle, in ticks (patterned); num_ otherwise
    };
} // namespace ooe::emu::timebase
