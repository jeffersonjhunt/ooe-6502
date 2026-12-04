/**
 * @file test_oo2_kit_06_carried.cpp
 * @brief BIOS 0.4's behaviour on the kit oo2/0.6: test_oo2_kit_04's cases, on the later kit.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * BIOS 0.6 removes EMUCTL (test_oo2_kit_06) and changes nothing else that these cases see; these are
 * test_oo2_kit_04's cases (the splash's sound, Break, no sound card, the bell, BEEP and STOP) on oo2/0.6
 * (EMU_OO2_KIT, CMake), with its banner.
 */

#define EMU_OO2_BANNER "OO-2 BIOS 0.6"
#include "test_oo2_kit_04.cpp"
