#pragma once

/**
 * @file oo1_clock.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-1's clocks: the one place the emulator says how fast native mode's CPU runs.
 * @version 0.2.0
 * @date 2026-11-28
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Every clock on the backplane comes from OSC, the 14.31818 MHz master (315 MHz / 22, the NTSC
 * colour burst's four times; B30). Native mode's PHI2 is OSC divided by NATIVE_OSC_NUM / NATIVE_OSC_DEN:
 * two OSC clocks a cycle at 7.16 MHz, seven in four at 8.18 MHz (hw/clock-8mhz.md, the roadmap's phase 2,
 * step 6). That ratio is the one constant: NATIVE_HZ, the bridge's OSC count, TBSUB, the Disk II's
 * sequencer and every card that turns CPU cycles into real time follow it. Apple II mode's clock is
 * OSC's 65 cycles in 912 clocks (÷14, every 65th ÷16), whatever native mode's is.
 *
 * The rates are whole hertz, rounded down, as the cards count them: 8,181,818 Hz is 0.02 ppm under the
 * true 8,181,818.2. Until the switch (phase 2, step 6) the ratio was 2 / 1: 7,159,090 Hz. The ROM and
 * OODOS have their own copy, `HZ` in backplane/bios/backplane.inc, held to this one by the tests
 * (test_clock, and test_oodos_clock through function 80's FT_INFO).
 */

#include <cstdint>

namespace ooe::emu::clock
{
    /// OSC, the master clock, as a fraction: 315,000,000 / 22 Hz.
    inline constexpr uint64_t OSC_NUM = 315'000'000, OSC_DEN = 22;
    /// OSC clocks in a native cycle, as NUM / DEN: THE constant. 2 / 1 is 7.16 MHz; 7 / 4 is 8.18 MHz.
    inline constexpr uint64_t NATIVE_OSC_NUM = 7, NATIVE_OSC_DEN = 4;
    /// Native mode's CPU clock, in whole Hz: OSC x DEN / NUM, rounded down.
    inline constexpr uint32_t NATIVE_HZ =
        static_cast<uint32_t>(OSC_NUM * NATIVE_OSC_DEN / (OSC_DEN * NATIVE_OSC_NUM));
    /// Apple II mode's: 65 cycles in 912 OSC clocks, rounded down.
    inline constexpr uint32_t APPLE_HZ = static_cast<uint32_t>(OSC_NUM * 65 / (OSC_DEN * 912));

    static_assert(NATIVE_OSC_NUM > 0 && NATIVE_OSC_DEN > 0 && NATIVE_OSC_NUM >= NATIVE_OSC_DEN,
                  "a native cycle is at least one OSC clock");
    static_assert(NATIVE_HZ == 7'159'090 || NATIVE_HZ == 8'181'818, "the clocks the ROM and OODOS know (HZ)");
    static_assert(APPLE_HZ == 1'020'484, "Apple II mode's clock doesn't move with native mode's");
} // namespace ooe::emu::clock
