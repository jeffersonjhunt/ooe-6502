/**
 * @file test_timebase.cpp
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The master tick and its clock domains (timebase.h): every row exact, no drift, the two directions inverse.
 * @version 0.1.0
 * @date 2026-12-01
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Phase B's B-2a, the phase-2 list and nothing else. The clocks locked to the OO-1's crystal are whole ticks a
 * cycle and their rates exact fractions of the crystal's; Apple II mode's 65 cycles are 18,240 ticks; a
 * crystal of its own lands on the right tick after 10^9 cycles and more, and its cycles at a whole number of
 * seconds are exactly its rate times them; and cycles_at(time_of(n)) == n, time_of(n) being the first tick
 * that holds n. Each is an equality that plainly fails when wrong.
 *
 * The domains here are the test's own: a machine names its clocks in its machine file (B-2b), and the header
 * knows none of them. The two rates written as numbers, 7,159,090 and 8,181,818 Hz, are what the 40- and
 * 35-tick domains show as a whole clock (tools/clock_literals.py lets this suite write them).
 */

#include "harness.h"

#include "timebase.h"

#include <cstdint>
#include <cstdio>
#include <optional>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu::timebase;

namespace
{
    constexpr Rational OSC{315'000'000u, 22u}; ///< the OO-1's crystal, 14.31818 MHz

    /// OSC x num / den.
    constexpr Rational osc_times(std::uint64_t num, std::uint64_t den) { return {OSC.num * num, OSC.den * den}; }

    /// One locked row: its ticks, and its rate as a fraction of the crystal's.
    struct Row
    {
        const char *name;
        std::uint64_t ticks;
        Rational hz;
    };

    const Row ROWS[] = {
        {"OSC", 20, osc_times(1, 1)},
        {"7.16 MHz", 40, osc_times(1, 2)},
        {"8.18 MHz", 35, osc_times(4, 7)},
        {"10.23 MHz", 28, osc_times(5, 7)},
        {"Disk II", 140, osc_times(1, 7)},
    };

    /// The crystals of their own: the video card's dot clock, the UART's, the ES5503's, the RTC's, Eater's.
    const Rational FOREIGN[] = {
        {25'175'000u, 1u}, {1'843'200u, 1u}, {7'159'090u, 1u}, {32'768u, 1u}, {1'000'000u, 1u},
    };

    ClockDomain apple() { return *ClockDomain::patterned(280, 65, 320); }

    /// Every domain the suite knows: the rows, Apple II mode, the foreign crystals, and a row's rate given as a
    /// rational (which must come out locked in all but name).
    std::vector<ClockDomain> every_domain()
    {
        std::vector<ClockDomain> all;
        for (const Row &r : ROWS)
            all.push_back(*ClockDomain::locked(r.ticks));
        all.push_back(apple());
        for (const Rational &hz : FOREIGN)
            all.push_back(*ClockDomain::rational(hz));
        all.push_back(*ClockDomain::rational(osc_times(4, 7)));
        return all;
    }

    /// n holds at t = time_of(n), and t is the first tick that holds it.
    bool inverse_at(const ClockDomain &d, Cycles n)
    {
        const Tick t = d.time_of(n);
        if (d.cycles_at(t) != n)
            return false;
        return n == 0 || d.cycles_at(t - 1) == n - 1;
    }
} // namespace

TEST(the_master_is_twenty_crystal_clocks)
{
    CHECK(MASTER_HZ == osc_times(20, 1));
    CHECK_EQ(MASTER_HZ.floor(), 286'363'636u);
    const Rational r = MASTER_HZ.reduced();
    CHECK_EQ(r.num, 3'150'000'000u);
    CHECK_EQ(r.den, 11u);
}

TEST(every_locked_row_is_exact)
{
    for (const Row &r : ROWS)
    {
        const std::optional<ClockDomain> d = ClockDomain::locked(r.ticks);
        REQUIRE(d);
        CHECK(d->hz() == r.hz);
        CHECK(d->ticks_per_cycle() == (Rational{r.ticks, 1}));
        for (Cycles n : {Cycles{1}, Cycles{2}, Cycles{1'000'000}, Cycles{1'000'000'007}})
            CHECK_EQ(d->time_of(n), n * r.ticks);
        // Given as a rate, the same clock comes out the same whole ticks a cycle.
        const std::optional<ClockDomain> as_rate = ClockDomain::rational(r.hz);
        REQUIRE(as_rate);
        CHECK(as_rate->ticks_per_cycle() == (Rational{r.ticks, 1}));
        if (!(d->hz() == r.hz))
            std::printf("  the row %s\n", r.name);
    }
    // The two the page shows as a whole clock.
    CHECK_EQ(ClockDomain::locked(40)->hz().floor(), 7'159'090u);
    CHECK_EQ(ClockDomain::locked(35)->hz().floor(), 8'181'818u);
}

TEST(apple_ii_mode_is_64_cycles_of_280_and_one_of_320)
{
    const ClockDomain d = apple();
    CHECK_EQ(d.time_of(1), 280u);
    CHECK_EQ(d.time_of(64), 64u * 280u); // the 65th starts here
    CHECK_EQ(d.time_of(65), 18'240u);    // and is 320 long: 912 crystal clocks a line
    CHECK_EQ(d.time_of(66), 18'240u + 280u);
    CHECK_EQ(d.time_of(65 * 1000), 18'240u * 1000u);
    CHECK_EQ(d.cycles_at(18'239), 64u);
    CHECK_EQ(d.cycles_at(18'240), 65u);
    CHECK(d.hz() == osc_times(65, 912));
    CHECK_EQ(d.hz().floor(), 1'020'484u);
}

TEST(a_foreign_crystal_doesn_t_drift)
{
    // 22 seconds are 6,300,000,000 ticks exactly; 50 of them, 1,100 s, over 10^9 cycles of each but the RTC's.
    constexpr std::uint64_t SECONDS = 1'100;
    constexpr Tick AT = 50u * 6'300'000'000u;
    for (const Rational &hz : FOREIGN)
    {
        const std::optional<ClockDomain> d = ClockDomain::rational(hz);
        REQUIRE(d);
        CHECK(d->hz() == hz);
        const Cycles cycles = hz.num * SECONDS;
        CHECK_EQ(d->cycles_at(AT), cycles);
        CHECK_EQ(d->time_of(cycles), AT);
        CHECK_EQ(d->cycles_at(AT - 1), cycles - 1);

        // Cycle 10^9 starts between ticks: time_of is the first tick at or after the exact moment.
        const Cycles n = 1'000'000'000;
        const Tick t = d->time_of(n);
        const Wide exact_num = Wide(n) * MASTER_HZ.num * hz.den; // the moment, x (MASTER_HZ.den x hz.num)
        const Wide scale = Wide(MASTER_HZ.den) * hz.num;
        CHECK(Wide(t) * scale >= exact_num);
        CHECK(Wide(t - 1) * scale < exact_num);
    }
}

TEST(cycles_at_time_of_n_is_n)
{
    for (const ClockDomain &d : every_domain())
    {
        int bad = 0;
        for (Cycles n = 0; n < 200'000; ++n)
            bad += !inverse_at(d, n);
        // And far out: each power of two to 2^50, and its neighbours, and a few odd counts.
        for (int b = 1; b <= 50; ++b)
            for (const Cycles n : {(Cycles{1} << b) - 1, Cycles{1} << b, (Cycles{1} << b) + 1})
                bad += !inverse_at(d, n);
        for (Cycles n = 1'000'000'000; n < 1'000'000'000 + 65 * 4; ++n)
            bad += !inverse_at(d, n);
        CHECK_EQ(bad, 0);
    }
}

TEST(a_domain_that_can_t_be_kept_is_refused)
{
    CHECK(!ClockDomain::locked(0));
    CHECK(!ClockDomain::patterned(280, 0, 320));
    CHECK(!ClockDomain::rational(Rational{0, 1}));
    CHECK(!ClockDomain::rational(Rational{1, 0}));
    CHECK(ClockDomain::rational(MASTER_HZ));                      // the master itself: one tick a cycle
    CHECK(!ClockDomain::rational(Rational{6'300'000'001u, 22u})); // faster than the master
}

int main()
{
    return run_all();
}
