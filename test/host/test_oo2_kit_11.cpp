/**
 * @file test_oo2_kit_11.cpp
 * @brief The OO-2's kit oo2/0.11: the USB card at $B2 with firmware 1.1 (Caps Lock in LOCKS) under BIOS 0.11; BIOS
 *        0.9's cases.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.11 is oo-2's machine file with `usb ... rev=2 fw=1.1` (ID $B2) and ROM BIOS 0.11, as oo-2's tools/make_kit.py
 * wrote them (its MANIFEST, held by tools/check_kit.py). The card's firmware 1.1 (oo-2's hw/design.md, "The USB card's
 * firmware", the owner's of 2026-12-05) reports 1.1 and feature bit 0 at $7C-$7E, drives Caps Lock's light from the
 * card's own state, and reads and sets Caps Lock through LOCKS ($08); KBCFG is revision 2's. BIOS 0.11 (oo-2's
 * hw/bios.md, decisions 37-40) takes the card at $B2 or later and never touches LOCKS. These cases boot the kit with
 * no SD card to the monitor, as a user would:
 *   - from power-up, Caps Lock is on, its light lit and LOCKS 1, and KBCFG reads $80 (Pause's NMI, which the boot
 *     ORed in): the ROM left Caps Lock alone;
 *   - Caps Lock set off through LOCKS, then START: the boot leaves it off and its light dark (the card keeps Caps Lock
 *     through /RESET), and Pause still breaks into the monitor.
 *
 * test_oo2_kit_09's cases (and through it 08's to 05's) run here on oo2/0.11 with its banner and version;
 * test_oo2_kit_11_carried runs test_oo2_kit_04's. The diagnostics (U1's $B2 or later) are test_oo2_diag's.
 * test_oo2_kit_12 runs them all on oo2/0.12, its EMU_OO2_BANNER and EMU_OO2_MINOR the later BIOS's.
 */

#ifndef EMU_OO2_BANNER
#define EMU_OO2_BANNER "OO-2 BIOS 0.11"
#endif
#ifndef EMU_OO2_MINOR
#define EMU_OO2_MINOR 11
#endif
#include "test_oo2_kit_09.cpp"

namespace
{
    namespace locks
    {
        constexpr uint8_t PAUSE = 0x48;

        /// The card's Caps Lock, its light, LOCKS and KBCFG, as they are now.
        struct Keyboard
        {
            bool on;
            bool lit;
            uint8_t locks;
            uint8_t kbcfg;
        };
        Keyboard keyboard(Rig &rig)
        {
            const UsbCard *usb = rig.session().machine().find<UsbCard>();
            return {usb->caps_lock(), (usb->leds() & UsbCard::LED_CAPS) != 0, usb->peek(UsbCard::LOCKS),
                    usb->peek(UsbCard::KBCFG)};
        }
    } // namespace locks
} // namespace

// ---- BIOS 0.11: the USB card at $B2, firmware 1.1 ------------------------------------------------------------

TEST(the_boot_finds_usb_b2_firmware_1_1_and_leaves_caps_lock_on_and_lit)
{
    using namespace locks;
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    UsbCard *usb = m.rig.session().machine().find<UsbCard>();
    REQUIRE(usb != nullptr);
    CHECK_EQ(usb->peek(UsbCard::ID_REG), 0xB2);
    CHECK_EQ(usb->peek(UsbCard::FWMAJ), 1);
    CHECK_EQ(usb->peek(UsbCard::FWMIN), 1);
    CHECK_EQ(usb->peek(UsbCard::FWFEAT), UsbCard::FW_CAPS);
    REQUIRE(m.until(boot::MONITOR));
    const Keyboard k = keyboard(m.rig);
    CHECK(k.on);
    CHECK(k.lit);
    CHECK_EQ(k.locks, UsbCard::LK_CAPS);
    CHECK_EQ(k.kbcfg, 0x80); // Pause's NMI, which the boot ORed in: the card was driven ($B2 found)
}

TEST(caps_lock_set_off_through_locks_stays_off_and_dark_through_start_and_the_boot)
{
    using namespace locks;
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    REQUIRE(m.until(boot::MONITOR));
    UsbCard *usb = m.rig.session().machine().find<UsbCard>();
    usb->write(UsbCard::LOCKS, 0); // as a program would set it
    Keyboard k = keyboard(m.rig);
    CHECK(!k.on);
    CHECK(!k.lit);
    CHECK_EQ(k.locks, 0x00);
    m.rig.session().start(); // START: the hard reset
    REQUIRE(m.until(boot::MONITOR));
    k = keyboard(m.rig);
    CHECK(!k.on);
    CHECK(!k.lit);
    CHECK_EQ(k.locks, 0x00); // the ROM never writes LOCKS
    CHECK_EQ(k.kbcfg, 0x80); // Pause's NMI back on
    REQUIRE(m.rig.usb_key(PAUSE, true)); // and Pause still breaks into the monitor
    REQUIRE(m.rig.usb_key(PAUSE, false));
    CHECK(m.until("Break at"));
}
