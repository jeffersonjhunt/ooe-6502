/**
 * @file test_oo2_kit_12_carried.cpp
 * @brief BIOS 0.4's behaviour on the kit oo2/0.12: test_oo2_kit_04's cases, on the later kit.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * BIOS 0.12 changes only the monitor's dump (test_oo2_kit_12), and nothing these cases see changes. These are
 * test_oo2_kit_04's cases (the splash's sound, Break, no sound card, the bell, BEEP and STOP) on oo2/0.12
 * (EMU_OO2_KIT, CMake), with its banner.
 */

#define EMU_OO2_BANNER "OO-2 BIOS 0.12"
#include "test_oo2_kit_04.cpp"
