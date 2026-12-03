/**
 * @file test_oo2_kit.cpp
 * @brief The OO-2's first kit (oo2/0.1): its own ROM BIOS booting to the kickoff's "done".
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.1 is oo-2's machine file and ROM BIOS, as oo-2's tools/make_kit.py wrote them (its MANIFEST, held by
 * tools/check_kit.py). Its "done" is oo-2's hw/design.md, "The order of work", item 6: the kit's ROM boots in the
 * Session with its banner on the screen and COM1, the cards found by their ID bytes and DP_MAGIC, the keyboard at
 * its monitor, and the boot sector read from the SD card. Each case boots the kit on the test API's Rig:
 *
 * - the banner on COM1 and on the screen, and the card table naming every card of the machine file;
 * - a monitor command typed on the USB keyboard (not COM1), answered on the screen;
 * - the B command showing the boot sector of a card built here, the far call switching the drivers' slot for it;
 * - B with no card in the slot, saying so;
 * - load_kit() refusing a folder with two .machine files and no MANIFEST naming one.
 */

#include "harness.h"
#include "test_support.h"

#include "ooe/test_api.h"

#include <filesystem>
#include <string>
#include <vector>

#include <unistd.h>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string KIT = EMU_OO2_KIT;
    const std::string READY = "? for its commands\r\n*"; // the monitor's first prompt

    /// The kit loaded with its labels, and run to the monitor's prompt. @return whether it got there
    bool boot(Rig &rig)
    {
        return rig.load_kit(KIT) && rig.wait_for(READY, ms(3000));
    }

    /// Run on until the next prompt the monitor prints, and take what came. @return the output, "" if none came
    std::string answer(Rig &rig)
    {
        return rig.wait_for("\r\n*", ms(5000)) ? rig.take_output() : "";
    }

    /// A card of 16 sectors whose boot sector (LBA 0) begins with text and ends with the PC's signature, $55 $AA.
    const std::string BOOT_TEXT = "OO-2 BOOT";
    std::vector<uint8_t> boot_card()
    {
        std::vector<uint8_t> card(16 * 512, 0);
        std::copy(BOOT_TEXT.begin(), BOOT_TEXT.end(), card.begin());
        card[510] = 0x55;
        card[511] = 0xAA;
        card[512] = 0xEE; // sector 1 isn't the boot sector
        return card;
    }

    constexpr uint32_t ROMPG1 = 0xF8D00B; // the north bridge's page register for slot 1 ($FD0000)

    bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }
} // namespace

TEST(the_bios_boots_to_its_banner_and_names_the_cards)
{
    Rig rig;
    REQUIRE(boot(rig));
    const std::string out = rig.take_output();
    CHECK(has(out, "\r\nOO-2 BIOS 0.1\r\n"));
    // Every card of the machine file, by its module, its ID byte and its name (the CPU card's DMA controller and
    // north bridge answer their blocks too); the video card, a protocol card, with its class.
    for (const char *row : {"06  61  serial", "07  72  SD card", "08  84  DMA controller",
                            "09  93  video (protocol class 01", "0B  B2  USB", "0D  D5  north bridge", "0E  E2  console"})
        CHECK(has(out, row));
    CHECK(!has(out, "unknown"));
    // The screen: the banner on its top row, the table under it.
    rig.run_for(ms(20)); // a vertical blank since the last write
    const std::string screen = rig.screen_text();
    CHECK_EQ(screen.substr(0, screen.find('\n')), std::string("OO-2 BIOS 0.1"));
    CHECK(has(screen, "0E  E2  console"));
}

TEST(the_monitor_answers_the_usb_keyboard_on_the_screen)
{
    // Typed on the USB card's keyboard: a deposit, then the two bytes examined as a dump. Nothing goes to COM1's
    // receiver; the echo and the answer show on the screen (and COM1).
    Rig rig;
    REQUIRE(boot(rig));
    rig.take_output();
    REQUIRE(rig.type_usb("1000: a5 5a\r"));
    CHECK(has(answer(rig), "1000: A5 5A"));
    CHECK_EQ(rig.peek_physical(0x001000), 0xA5);
    CHECK_EQ(rig.peek_physical(0x001001), 0x5A);
    REQUIRE(rig.type_usb("1000.1001\r"));
    CHECK(has(answer(rig), "001000: A5 5A"));
    rig.run_for(ms(20));
    CHECK(has(rig.screen_text(), "\n001000: A5 5A"));
}

TEST(b_shows_the_sd_cards_boot_sector)
{
    Rig rig;
    REQUIRE(rig.load_kit(KIT));
    REQUIRE(rig.insert_sd(boot_card(), "boot"));
    REQUIRE(rig.wait_for(READY, ms(3000)));
    rig.take_output();
    rig.type("B\r");
    // The SD driver is page 3, linked in slot 1, where page 2 shows: the far call switches the slot for it...
    CHECK_EQ(rig.peek_cpu(ROMPG1), 2);
    REQUIRE(rig.break_at_long("sd_boot", ms(2000)));
    CHECK_EQ(rig.peek_cpu(ROMPG1), 3);
    // ...and the sector: its first row, text and all, and its last, with the signature.
    const std::string out = answer(rig);
    CHECK(has(out, ": 4F 4F 2D 32 20 42 4F 4F 54 00 00 00 00 00 00 00  OO-2 BOOT......."));
    CHECK(has(out, ": 00 00 00 00 00 00 00 00 00 00 00 00 00 00 55 AA  ..............U."));
    CHECK(!has(out, "EE"));
    CHECK_EQ(rig.peek_cpu(ROMPG1), 2); // the slot's page given back
}

TEST(b_without_a_card_says_so)
{
    Rig rig;
    REQUIRE(boot(rig));
    rig.take_output();
    rig.type("B\r");
    CHECK(has(answer(rig), "SD: no card\r\n"));
}

TEST(load_kit_refuses_two_machine_files_and_no_manifest_naming_one)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("oo2kit-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    fs::copy_file(KIT + "/oo-2.machine", dir / "a.machine");
    fs::copy_file(KIT + "/oo-2.machine", dir / "b.machine");
    Rig rig;
    CHECK(!rig.load_kit(dir.string()));
    CHECK(!rig.loaded());
    CHECK(has(rig.error(), "2 .machine files and no MANIFEST naming one"));
    fs::remove_all(dir);
}

int main()
{
    return run_all();
}
