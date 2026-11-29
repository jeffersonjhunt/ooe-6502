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
 * fails here. The switch to 8.18 MHz changes the native figures here and nothing else in this suite.
 */

#include "harness.h"
#include "test_support.h"

#include "backplane_bridge.h"
#include "decoder.h"
#include "disk2_card.h"
#include "ds3231.h"
#include "flash.h"
#include "machine.h"
#include "oo1_clock.h"
#include "tl16c552a.h"
#include "video_card.h"

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    // The pins: native mode at 7.16 MHz, 14.31818 MHz / 2.
    constexpr uint32_t PIN_HZ = 7'159'090;
    constexpr uint64_t PIN_NUM = 2, PIN_DEN = 1; ///< OSC clocks a native cycle
    constexpr uint64_t PIN_11MS = 78'750;        ///< native cycles in 11 ms: 157,500 OSC clocks
    constexpr uint64_t PIN_FLASH_PROGRAM = 101;  ///< 14 us, rounded up
    constexpr uint32_t PIN_UART_19200 = 3'729;   ///< 19,200 baud 8-N-1: 160 x 6 crystal clocks
    constexpr uint64_t PIN_DISK_STEPS = 2, PIN_DISK_CYCLES = 7; ///< the sequencer's steps in native cycles
    constexpr uint64_t PIN_VIDEO_FRAME = 119'437; ///< 800 x 525 pixel clocks at 25.175 MHz, to the nearest
} // namespace

TEST(the_clock_s_figures)
{
    CHECK_EQ(clock::NATIVE_HZ, PIN_HZ);
    CHECK_EQ(clock::NATIVE_OSC_NUM, PIN_NUM);
    CHECK_EQ(clock::NATIVE_OSC_DEN, PIN_DEN);
    CHECK_EQ(clock::APPLE_HZ, 1'020'484u); // Apple II mode's, the same at either native clock
    CHECK_EQ(clock::OSC_NUM, 315'000'000u);
    CHECK_EQ(clock::OSC_DEN, 22u);
    CHECK_EQ(VIDEO_FRAME, PIN_VIDEO_FRAME);
    CHECK_EQ(SIXTIETH, uint64_t{PIN_HZ / 60});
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
    for (uint64_t i = 0; i < 1000 * PIN_DISK_CYCLES; ++i)
        bus.idle();
    CHECK_EQ(card.status().steps - s0, 1000 * PIN_DISK_STEPS);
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

TEST(the_video_card_s_frame_is_in_the_clock_s_cycles)
{
    // 60 frames' cycles make 60 frames: the first ends at line 480 (109,200 cycles in), the 61st past the end.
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
