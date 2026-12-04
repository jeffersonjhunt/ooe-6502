/**
 * @file test_oo2_kit_06.cpp
 * @brief The OO-2's kit oo2/0.6: its ROM BIOS 0.6, with the north bridge's EMUCTL gone; BIOS 0.5's cases on it.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.6 is oo-2's machine file (as oo2/0.5's: the sound card and the Disk II fitted) and ROM BIOS 0.6, as oo-2's
 * tools/make_kit.py wrote them (its MANIFEST, held by tools/check_kit.py). BIOS 0.6 follows oo-2's spec of
 * 2026-12-04 (the owner: the OO-2 runs no OO-1 software): its boot no longer writes EMUCTL, whose offset, NB + $03,
 * is free, and its diagnostics retire NB4 (test_oo2_diag runs them on this kit).
 *
 * These are test_oo2_kit_05's cases (Apple IIe mode's launcher, which stays: the monitor's I, switch 20, BIOS_APPLE,
 * the IIe and DOS 3.3 with the owner's fixtures, the flash kept through a power cycle) on oo2/0.6, with its banner;
 * test_oo2_kit_06_carried runs test_oo2_kit_04's (the splash, its sound, the bell, BEEP and STOP). And one case of
 * its own: NB + $03 reads $FF to the CPU, and a write there is dropped, as the monitor sees it. test_oo2_kit_07 runs
 * them all on oo2/0.7, its EMU_OO2_BANNER the later banner.
 */

#ifndef EMU_OO2_BANNER
#define EMU_OO2_BANNER "OO-2 BIOS 0.6"
#endif
#include "test_oo2_kit_05.cpp"

TEST(nb_03_emuctls_old_offset_is_free_to_the_cpu)
{
    Kit k(false);
    REQUIRE(k.ok);
    const auto said = [&k](const std::string &line, const std::string &want) {
        const std::string out = k.command(line, "\r\n*");
        if (out.find(want) == std::string::npos)
            std::printf("  %s: wanted %s, got:\n%s\n", line.c_str(), want.c_str(), out.c_str());
        return out.find(want) != std::string::npos;
    };
    CHECK(said("F8D003\r", "F8D003: FF"));
    k.command("F8D003: E0\r", "\r\n*"); // a deposit: dropped, a free offset
    CHECK(said("F8D003\r", "F8D003: FF"));
    CHECK_EQ(k.rig.peek_cpu(0xF8D003), 0xFF);
}
