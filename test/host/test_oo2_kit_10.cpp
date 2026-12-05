/**
 * @file test_oo2_kit_10.cpp
 * @brief The OO-2's kit oo2/0.10: the USB card's revision 3 (its own Caps Lock) under BIOS 0.10; BIOS 0.9's cases.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.10 is oo-2's machine file with `usb ... rev=3` (ID $B3) and ROM BIOS 0.10, as oo-2's tools/make_kit.py wrote
 * them (its MANIFEST, held by tools/check_kit.py). Revision 3 (oo-2's hw/design.md, "Caps Lock, revision 3", the
 * owner's of 2026-12-05) drives Caps Lock's light from the card's own state and makes KBCFG's bit 6 read and set it;
 * so a write of KBCFG sets Caps Lock, and BIOS 0.10 (oo-2's hw/bios.md, decisions 34-36) drives $B3 and writes KBCFG
 * read-modify-write. These cases boot the kit with no SD card to the monitor, as a user would:
 *   - from power-up, Caps Lock is on, its light lit, and KBCFG reads $C0: Caps Lock and Pause's NMI, which the boot
 *     ORed in (a boot that wrote KBCFG whole, as BIOS 0.9's did, would turn Caps Lock off: $80);
 *   - Caps Lock turned off on the keyboard, then START: the boot leaves it off and its light dark (the card keeps Caps
 *     Lock through /RESET), and Pause still breaks into the monitor.
 *
 * test_oo2_kit_09's cases (and through it 08's to 05's) run here on oo2/0.10 with its banner and version;
 * test_oo2_kit_10_carried runs test_oo2_kit_04's. The diagnostics (U1's $B3) are test_oo2_diag's.
 */

#ifndef EMU_OO2_BANNER
#define EMU_OO2_BANNER "OO-2 BIOS 0.10"
#endif
#ifndef EMU_OO2_MINOR
#define EMU_OO2_MINOR 10
#endif
#include "test_oo2_kit_09.cpp"

namespace
{
    namespace caps
    {
        constexpr uint8_t CAPS_LOCK = 0x39, PAUSE = 0x48;

        /// The card's Caps Lock, its light and KBCFG, as they are now.
        struct Keyboard
        {
            bool on;
            bool lit;
            uint8_t kbcfg;
        };
        Keyboard keyboard(Rig &rig)
        {
            const UsbCard *usb = rig.session().machine().find<UsbCard>();
            return {usb->caps_lock(), (usb->leds() & UsbCard::LED_CAPS) != 0, usb->peek(UsbCard::KBCFG)};
        }
    } // namespace caps
} // namespace

// ---- BIOS 0.10: the USB card's revision 3 -------------------------------------------------------------------

TEST(the_boot_finds_usb_revision_3_and_keeps_caps_lock_on_and_lit)
{
    using namespace caps;
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    REQUIRE(m.rig.session().machine().find<UsbCard>() != nullptr);
    CHECK_EQ(m.rig.session().machine().find<UsbCard>()->peek(UsbCard::ID_REG), 0xB3);
    REQUIRE(m.until(boot::MONITOR));
    const Keyboard k = keyboard(m.rig);
    CHECK(k.on);
    CHECK(k.lit);
    CHECK_EQ(k.kbcfg, 0xC0); // Caps Lock, and Pause's NMI the boot ORed in (BIOS 0.9's whole write: $80)
}

TEST(caps_lock_turned_off_stays_off_and_dark_through_start_and_the_boot)
{
    using namespace caps;
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    REQUIRE(m.until(boot::MONITOR));
    REQUIRE(m.rig.usb_key(CAPS_LOCK, true));
    REQUIRE(m.rig.usb_key(CAPS_LOCK, false));
    m.rig.run_for(ms(50)); // the keyboard's pace: a report each 8 ms
    Keyboard k = keyboard(m.rig);
    CHECK(!k.on);
    CHECK(!k.lit);
    CHECK_EQ(k.kbcfg, 0x80);
    m.rig.session().start(); // START: the hard reset
    REQUIRE(m.until(boot::MONITOR));
    k = keyboard(m.rig);
    CHECK(!k.on);
    CHECK(!k.lit);
    CHECK_EQ(k.kbcfg, 0x80); // Pause's NMI back on, Caps Lock left off
    REQUIRE(m.rig.usb_key(PAUSE, true)); // and Pause still breaks into the monitor
    REQUIRE(m.rig.usb_key(PAUSE, false));
    CHECK(m.until("Break at"));
}
