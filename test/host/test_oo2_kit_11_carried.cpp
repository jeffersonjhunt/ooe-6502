/**
 * @file test_oo2_kit_11_carried.cpp
 * @brief BIOS 0.4's behaviour on the kit oo2/0.11: test_oo2_kit_04's cases, on the later kit.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * BIOS 0.11 takes the USB card at $B2 or later, with firmware 1.1's Caps Lock left to the card (test_oo2_kit_11), and
 * nothing these cases see changes. These are test_oo2_kit_04's cases (the splash's sound, Break, no sound card, the
 * bell, BEEP and STOP) on oo2/0.11 (EMU_OO2_KIT, CMake), with its banner.
 */

#define EMU_OO2_BANNER "OO-2 BIOS 0.11"
#include "test_oo2_kit_04.cpp"
