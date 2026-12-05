/**
 * @file test_oo2_kit_10_carried.cpp
 * @brief BIOS 0.4's behaviour on the kit oo2/0.10: test_oo2_kit_04's cases, on the later kit.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * BIOS 0.10 drives the USB card's revision 3 and writes its KBCFG read-modify-write (test_oo2_kit_10), and nothing
 * these cases see changes. These are test_oo2_kit_04's cases (the splash's sound, Break, no sound card, the bell,
 * BEEP and STOP) on oo2/0.10 (EMU_OO2_KIT, CMake), with its banner.
 */

#define EMU_OO2_BANNER "OO-2 BIOS 0.10"
#include "test_oo2_kit_04.cpp"
