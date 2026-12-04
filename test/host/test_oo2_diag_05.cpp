/**
 * @file test_oo2_diag_05.cpp
 * @brief The OO-2's ROM diagnostics on the kit oo2/0.5: test_oo2_diag_04's cases, on the later kit.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * BIOS 0.5 keeps pages 6-7, the diagnostics, as BIOS 0.4 built them (their table of sums is the build's, over the new
 * pages 0-3); its machine file fits the Disk II, which stage 12 reads by its ID. These are test_oo2_diag_04's cases (a
 * whole quick run, stage 10's faults, no sound card) on oo2/0.5 (EMU_OO2_KIT, CMake).
 */

#include "test_oo2_diag_04.cpp"
