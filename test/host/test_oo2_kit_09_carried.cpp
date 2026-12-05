/**
 * @file test_oo2_kit_09_carried.cpp
 * @brief BIOS 0.4's behaviour on the kit oo2/0.9: test_oo2_kit_04's cases, on the later kit.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * BIOS 0.9 changes the IRQ handlers' entry and exit (test_oo2_kit_09) and nothing these cases see. These are
 * test_oo2_kit_04's cases (the splash's sound, Break, no sound card, the bell, BEEP and STOP) on oo2/0.9 (EMU_OO2_KIT,
 * CMake), with its banner.
 */

#define EMU_OO2_BANNER "OO-2 BIOS 0.9"
#include "test_oo2_kit_04.cpp"
