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
#include <memory>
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
    Ds3231 c(Ds3231::Time{2026, 11, 28, 12, 0, 0, 6});
    CHECK_EQ(c.until_event(), uint64_t{PIN_HZ});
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
    CHECK_EQ(u.period(), PIN_UART_19200);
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
    auto m = Machine::build("cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF name=ram\n", "clock.machine",
                            opt, error);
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
        auto m = Machine::build("cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF name=ram\n", "clock.machine",
                                opt, error);
        if (m)
            m->bus().reset();
        return m;
    }
} // namespace

TEST(each_tick_is_8181_or_8182_cycles_and_tbsub_counts_them)
{
    // The switch (phase 2, step 6): the bridge's tick still counts OSC (157,500 clocks in 11 ms), so at 8.18 MHz a
    // millisecond is 8,181 or 8,182 native cycles (90,000 in 11), and TBSUB, OSC clocks since the tick x DEN / NUM
    // (native_since_tick()), reaches a period's cycles: 8,182 at most, OSC's 14,319 x 4 / 7 in the cycle holding the
    // next tick (7,159 at 7.16 MHz, 14,319 / 2). Over 1,100 ticks, from outside. Seen failing with the bridge's OSC
    // ratio left at 2 / 1 (7,159 and 7,160 a tick), and with TBSUB left at OSC / 2 (7,159 at most).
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
    CHECK_EQ(top, 14'319 * clock::NATIVE_OSC_DEN / clock::NATIVE_OSC_NUM);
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
    REQUIRE(bus.clock_hz() == clock::APPLE_HZ);
    bus.sync();
    const uint64_t o0 = bridge->osc();
    for (unsigned i = 0; i < 65 * 1000; ++i)
        bus.idle();
    bus.sync();
    CHECK_EQ(bridge->osc() - o0, uint64_t{912 * 1000});
}

TEST(the_video_card_s_frame_is_in_the_clock_s_cycles)
{
    // 60 frames' cycles make 60 frames: the first ends at line 480, the 61st past the end.
    VideoCard v;
    v.tick(60 * PIN_VIDEO_FRAME);
    CHECK_EQ(v.frames(), 60u);
    v.tick(1000 * PIN_VIDEO_FRAME);
    CHECK_EQ(v.frames(), 1060u);
}

int main()
{
    return run_all();
}
