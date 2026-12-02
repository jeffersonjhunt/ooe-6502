/**
 * @file test_clock.cpp
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The one clock (oo1_clock.h): its figures pinned, and each card that keeps real time seen to follow it.
 * @version 0.1.0
 * @date 2026-11-28
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The roadmap's phase 2, step 6. Before it each card had its own 7'159'090; now each reads clock::NATIVE_HZ.
 * These pin the clock's figures as numbers (this suite is where tools/clock_literals.py lets them be written),
 * and look at each card from outside, at its default clock (set_cpu_hz() never called): the DS3231's second,
 * the flash's byte program, the serial card's character, the Disk II's sequencer, the north bridge's tick and
 * TBSUB, and the video card's frame. A card that kept a clock of its own, or the bridge's OSC ratio left behind,
 * fails here. The switch to 8.18 MHz (U3) changed the native figures here and nothing else in this suite.
 *
 * Phase B, B-2b: the clock is the machine file's now (its `clock` lines, in the master tick). The kit's lines are
 * pinned to the same figures, and held equal to oo1_clock.h's, which the devices keep until B-3; the bridge's
 * cases run on the kit's lines and read their ratios from them, to the cycle.
 */

#include "harness.h"
#include "test_support.h"
#include "test_time.h"

#include "backplane_bridge.h"
#include "decoder.h"
#include "disk2_card.h"
#include "ds3231.h"
#include "flash.h"
#include "machine.h"
#include "oo1_clock.h"
#include "tl16c552a.h"
#include "video_card.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    // The pins: native mode at 8.18 MHz, 14.31818 MHz x 4 / 7 (7.16 MHz, / 2, until the switch: 7,159,090 Hz, 2 / 1,
    // 78,750 cycles in 11 ms, 101, 3,729, 2 steps in 7 cycles, 119,437).
    constexpr uint32_t PIN_HZ = 8'181'818;
    constexpr uint64_t PIN_NUM = 7, PIN_DEN = 4; ///< OSC clocks a native cycle
    constexpr uint64_t PIN_11MS = 90'000;        ///< native cycles in 11 ms: 157,500 OSC clocks
    constexpr uint64_t PIN_FLASH_PROGRAM = 115;  ///< 14 us, rounded up
    constexpr uint32_t PIN_UART_19200 = 4'261;   ///< 19,200 baud 8-N-1: 160 x 6 crystal clocks (4,261.4)
    constexpr uint64_t PIN_DISK_STEPS = 1, PIN_DISK_CYCLES = 4; ///< the sequencer's steps in native cycles
    constexpr uint64_t PIN_VIDEO_FRAME = 136'499; ///< 800 x 525 pixel clocks at 25.175 MHz, to the nearest

    /// The OO-1 1.0 kit's machine file (oo1/1.0/backplane.machine, as the build copies it).
    std::string kit_text()
    {
        std::ifstream in(EMU_MACHINE_DIR "/backplane.machine");
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }

    /// The kit's `clock` lines alone, for a machine of the tests' own on the kit's clocks.
    std::string kit_clock_lines()
    {
        std::istringstream lines(kit_text());
        std::string line, out;
        while (std::getline(lines, line))
            if (line.compare(0, 6, "clock ") == 0)
                out += line + "\n";
        return out;
    }

    /// The ticks a cycle of a locked domain (the master's ticks; num of ticks_per_cycle(), its den 1).
    uint64_t ticks(const timebase::ClockDomain &d) { return d.ticks_per_cycle().num; }
} // namespace

TEST(the_clock_s_figures)
{
    CHECK_EQ(clock::NATIVE_HZ, PIN_HZ);
    CHECK_EQ(clock::NATIVE_OSC_NUM, PIN_NUM);
    CHECK_EQ(clock::NATIVE_OSC_DEN, PIN_DEN);
    CHECK_EQ(clock::APPLE_HZ, 1'020'484u); // Apple II mode's, the same at either native clock
    CHECK_EQ(clock::OSC_NUM, 315'000'000u);
    CHECK_EQ(clock::OSC_DEN, 22u);
}

TEST(the_kit_s_clock_lines_are_the_clock)
{
    // The kit's machine file, loaded as the suites and the page load it: its clock lines give the same figures as
    // oo1_clock.h, which the devices keep until B-3. A line changed in the file (35 ticks to 40: 7.16 MHz) or a
    // loader that read it wrong fails here.
    MachineOptions opt;
    opt.rom_override = EMU_BIOS_ROM;
    std::string error;
    auto m = Machine::load(EMU_MACHINE_DIR "/backplane.machine", opt, error);
    if (!m)
        std::printf("  %s\n", error.c_str());
    REQUIRE(m != nullptr);
    const timebase::ClockDomain *osc = m->clock("osc"), *cpu = m->clock("cpu"), *apple = m->clock("apple"),
                                *disk2 = m->clock("disk2");
    REQUIRE(osc && cpu && apple && disk2);
    CHECK_EQ(m->own_cpu_hz(), PIN_HZ);
    CHECK_EQ(m->cpu_hz(), PIN_HZ); // nothing set: the machine's own
    CHECK(cpu->hz().floor() == clock::NATIVE_HZ);
    CHECK(apple->hz().floor() == 1'020'484u);
    CHECK(apple->hz().floor() == clock::APPLE_HZ);
    CHECK(osc->hz() == (timebase::Rational{clock::OSC_NUM, clock::OSC_DEN}));
    // Native mode's 7 OSC clocks in 4 cycles; the Disk II's sequencer OSC / 7; Apple II mode's 912 OSC in 65.
    CHECK(cpu->kind() == timebase::ClockDomain::Kind::Locked && osc->kind() == timebase::ClockDomain::Kind::Locked);
    CHECK_EQ(ticks(*cpu) * clock::NATIVE_OSC_DEN, ticks(*osc) * clock::NATIVE_OSC_NUM);
    CHECK_EQ(ticks(*disk2), 7 * ticks(*osc));
    CHECK_EQ(apple->time_of(65), 912 * ticks(*osc));
    // A backplane machine with no clock lines (the suites' own inline ones) gets the same domains (deprecated).
    auto bare = Machine::build("cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF name=ram\n",
                               "bare.machine", {}, error);
    REQUIRE(bare != nullptr);
    for (const char *name : {"osc", "cpu", "apple", "disk2"})
    {
        const timebase::ClockDomain *a = m->clock(name), *b = bare->clock(name);
        REQUIRE(b != nullptr);
        CHECK(a->hz() == b->hz());
        CHECK(a->ticks_per_cycle() == b->ticks_per_cycle());
        CHECK_EQ(a->time_of(65 * 1000 + 7), b->time_of(65 * 1000 + 7));
    }
}

TEST(the_test_time_helpers_convert_at_the_rate_they_are_given)
{
    // test_time.h: the suites' durations in cycles at 8.18 MHz, each rounded as the suites had it.
    CHECK_EQ(ms(1).at(PIN_HZ), uint64_t{8'181});
    CHECK_EQ(frames(1).at(PIN_HZ), uint64_t{136'363});
    CHECK_EQ(frames(300).at(PIN_HZ), uint64_t{300 * 136'363}); // whole sixtieths, each floored
    CHECK_EQ(video_frames(1).at(PIN_HZ), PIN_VIDEO_FRAME);
    CHECK_EQ(video_frames(60).at(PIN_HZ), 60 * PIN_VIDEO_FRAME);
    CHECK_EQ(us_ceil(14).at(PIN_HZ), PIN_FLASH_PROGRAM);
    CHECK_EQ(us(14).at(PIN_HZ), PIN_FLASH_PROGRAM - 1);
    CHECK_EQ(ms(5'100).at(PIN_HZ), uint64_t{PIN_HZ} * 51 / 10);
    CHECK_EQ(seconds(1).at(1'020'484), uint64_t{1'020'484});
    CHECK_EQ(cpu_cycles(17'030).at(PIN_HZ), uint64_t{17'030});
    // And at the loaded machine's rate: native until set_cpu_hz() says otherwise.
    std::string error;
    auto m = Machine::build("cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF name=ram\n", "time.machine",
                            {}, error);
    REQUIRE(m != nullptr);
    CHECK_EQ(cycles(ms(1), *m), uint64_t{8'181});
    m->set_cpu_hz(1'020'484);
    CHECK_EQ(cycles(seconds(1), *m), uint64_t{1'020'484});
    m->set_cpu_hz(0); // flat out: the cards keep native time
    CHECK_EQ(cycles(frames(1), *m), uint64_t{136'363});
}

TEST(the_ds3231_s_second_is_the_clock)
{
    // Phase B: the chip keeps the master tick, its second exact (the owner, 2026-12-02): 6,300,000,000 / 22 ticks,
    // the first second's edge in the tick that holds it (286,363,637), not 8,181,818 whole CPU cycles.
    Ds3231 c(Ds3231::Time{2026, 11, 28, 12, 0, 0, 6});
    CHECK_EQ(c.until_event(), (timebase::MASTER_HZ.num + timebase::MASTER_HZ.den - 1) / timebase::MASTER_HZ.den);
}

TEST(the_flash_s_byte_program_is_14_us_of_the_clock)
{
    Flash f(0x40000);
    CHECK_EQ(f.busy_cycles(Flash::Op::Program), PIN_FLASH_PROGRAM);
}

TEST(the_serial_card_s_character_is_in_the_clock_s_cycles)
{
    UartChannel u;
    u.write(UartChannel::LCR, UartChannel::LCR_DLAB);
    u.write(UartChannel::DLL, 6);
    u.write(UartChannel::DLM, 0);
    u.write(UartChannel::LCR, 0x03); // 8-N-1
    // The crystal's clocks on the master tick (149,148 ticks, to the nearest), in native cycles to the nearest.
    CHECK_EQ((u.period() + Timeline::DEFAULT_TICKS / 2) / Timeline::DEFAULT_TICKS, PIN_UART_19200);
}

TEST(the_disk_ii_s_sequencer_counts_osc_over_7_in_the_clock_s_cycles)
{
    Decoder bus;
    Disk2Card card;
    card.attach(&bus);
    card.set_clock(Disk2Card::Clock::Native);
    const uint64_t s0 = card.status().steps;
    for (uint64_t i = 0; i < 7 * PIN_DISK_CYCLES; ++i)
        bus.idle();
    CHECK_EQ(card.status().steps - s0, 7 * PIN_DISK_STEPS);
    // and no drift over a million cycles: 250,000 steps at 8.18 MHz, a disk byte (64 steps) 256 cycles
    for (uint64_t i = 7 * PIN_DISK_CYCLES; i < 1'000'000; ++i)
        bus.idle();
    CHECK_EQ(card.status().steps - s0, 1'000'000 / PIN_DISK_CYCLES * PIN_DISK_STEPS);
}

TEST(the_bridge_s_tick_and_tbsub_are_in_the_clock_s_cycles)
{
    // Tick 11 lands in cycle 11 ms (157,500 OSC clocks) of the clock exactly, and is seen from the cycle after.
    MachineOptions opt;
    opt.rtc = std::make_shared<Ds3231>(Ds3231::Time{2026, 11, 28, 12, 0, 0, 6});
    std::string error;
    auto m = Machine::build(kit_clock_lines() + "cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF name=ram\n",
                            "clock.machine", opt, error);
    REQUIRE(m != nullptr);
    BackplaneBridge *bridge = m->backplane_bridge();
    REQUIRE(bridge != nullptr);
    Decoder &bus = m->bus();
    bus.reset();
    const auto to = [&bus](uint64_t c) {
        while (bus.now() < c)
            bus.idle();
        bus.sync();
    };
    to(PIN_11MS);
    CHECK_EQ(bridge->ms(), 10u);
    to(PIN_11MS + 1);
    CHECK_EQ(bridge->ms(), 11u);
    // TBSUB: native cycles since the tick, OSC x DEN / NUM. 1,000 cycles after tick 11's cycle, 999 or 1,000 of them.
    to(PIN_11MS + 1000);
    const uint64_t sub = bridge->native_since_tick();
    std::printf("  TBSUB 1,000 cycles after tick 11's cycle: %llu\n", static_cast<unsigned long long>(sub));
    CHECK(sub >= 999 && sub <= 1000);
}

namespace
{
    /// The machine the bridge cases run: the bridge on 1 MB of RAM, powered on and released.
    std::unique_ptr<Machine> bridge_machine()
    {
        MachineOptions opt;
        opt.rtc = std::make_shared<Ds3231>(Ds3231::Time{2026, 11, 28, 12, 0, 0, 6});
        std::string error;
        auto m = Machine::build(kit_clock_lines() + "cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF name=ram\n",
                                "clock.machine", opt, error);
        if (m)
            m->bus().reset();
        return m;
    }
} // namespace

TEST(each_tick_is_8181_or_8182_cycles_and_tbsub_counts_them)
{
    // The switch (phase 2, step 6): the bridge's tick still counts OSC (157,500 clocks in 11 ms), so at 8.18 MHz a
    // millisecond is 8,181 or 8,182 native cycles (90,000 in 11), and TBSUB, native cycles since the cycle that saw
    // the tick (native_since_tick()), reaches a period's cycles less one: 8,181 at most, the design's range (the
    // owner's approved fix, phase B; the emulator read 8,182 before, OSC's 14,319 x 4 / 7 in the cycle holding the
    // next tick). Over 1,100 ticks, from outside. Seen failing with the bridge's OSC ratio left at 2 / 1 (7,159 and
    // 7,160 a tick), and with TBSUB left at OSC / 2 (7,159 at most).
    auto m = bridge_machine();
    REQUIRE(m != nullptr);
    BackplaneBridge *bridge = m->backplane_bridge();
    Decoder &bus = m->bus();
    const uint64_t lo = PIN_HZ / 1000, hi = lo + 1;
    uint64_t last = 0, wrong = 0, top = 0;
    uint32_t ms = bridge->ms();
    while (ms < 1100)
    {
        top = std::max(top, bridge->native_since_tick());
        bus.idle();
        bus.sync();
        if (bridge->ms() != ms)
        {
            ms = bridge->ms();
            const uint64_t now = bus.now();
            if (last && now - last != lo && now - last != hi && wrong++ < 3)
                std::printf("  tick %u: %llu cycles after the last\n", ms, static_cast<unsigned long long>(now - last));
            last = now;
        }
    }
    std::printf("  TBSUB's highest: %llu\n", static_cast<unsigned long long>(top));
    CHECK_EQ(wrong, 0u);
    CHECK_EQ(top, 8'181u); // the design's 0-8,181 (was 8,182: the owner's approved fix)
    CHECK(top >= lo && top <= hi);
    CHECK_EQ(bus.now() - 1, PIN_11MS * 100); // tick 1,100 seen from the cycle after 1.1 s
}

TEST(apple_ii_mode_s_cycle_is_912_osc_clocks_in_65_at_either_native_clock)
{
    // Apple II mode keeps its clock across the switch: 65 cycles in 912 OSC clocks (14, every 65th 16), 17,030 cycles
    // a frame, whatever native mode's ratio. Seen failing with the native ratio used in Apple II mode.
    auto m = bridge_machine();
    REQUIRE(m != nullptr);
    BackplaneBridge *bridge = m->backplane_bridge();
    Decoder &bus = m->bus();
    bus.write(0xC680 + BackplaneBridge::MODE, BackplaneBridge::MODE_APPLE);
    const timebase::ClockDomain *apple = m->clock("apple");
    REQUIRE(apple != nullptr);
    REQUIRE(bus.clock_hz() == apple->hz().floor());
    CHECK_EQ(m->cpu_hz(), bus.clock_hz()); // the tests' durations convert at Apple II mode's clock
    bus.sync();
    const uint64_t o0 = bridge->osc();
    for (unsigned i = 0; i < 65 * 1000; ++i)
        bus.idle();
    bus.sync();
    CHECK_EQ(bridge->osc() - o0, apple->time_of(65 * 1000) / ticks(*m->clock("osc"))); // 912 x 1,000
}

TEST(the_video_card_s_frame_is_in_the_clock_s_cycles)
{
    // 60 frames' cycles of the clock (35 master ticks each) make 60 frames: the first ends at line 480, the 61st
    // past the end. The dot clock is a crystal of its own on the master tick.
    VideoCard v;
    v.advance_to(60 * PIN_VIDEO_FRAME * Timeline::DEFAULT_TICKS);
    CHECK_EQ(v.frames(), 60u);
    v.advance_to(1060 * PIN_VIDEO_FRAME * Timeline::DEFAULT_TICKS);
    CHECK_EQ(v.frames(), 1060u);
}

int main()
{
    return run_all();
}
