/**
 * @file test_oo2_kit_05.cpp
 * @brief The OO-2's kit oo2/0.5: its ROM BIOS 0.5's launcher entering Apple IIe mode (stage A2).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.5 is oo-2's machine file, now with its Disk II (`disk2`), and ROM BIOS 0.5, as oo-2's tools/make_kit.py
 * wrote them (its MANIFEST, held by tools/check_kit.py). It adds oo-2's hw/design.md, "Apple IIe Mode", "Entering
 * it": the ROM's launcher (oo-2's hw/bios.md, "Apple IIe mode") checks the image in flash page 4, copies it into
 * bank $0E by DMA, sends the character set from page 5 to the video card by APPLE_CHARS, clears banks $00-$05, stops
 * the DMA controller and writes MODE's APPLE. test_oo2_apple's stand-in launcher did the same before the ROM had one.
 *
 * Each case boots the kit on the test API's Rig. With the owner's IIe ROMs (fixtures/apple2e, as test_iie and
 * test_oo2_apple name them), written into flash pages 4 and 5 by the Session's IIe options as the flash update would:
 * the monitor's I enters the mode (the image in bank $0E, set 0 on the video card, native RAM in banks $00-$05
 * cleared) and the IIe comes up at Applesoft's prompt, its banner drawn from the character set; a key on the USB
 * keyboard reaches it; the speaker clicks; with the Disk II's PROMs and test_iie's DOS 3.3 disk (fixtures/disks), DOS
 * boots from slot 6; Ctrl-Reset keeps the mode and START comes back to the BIOS; switch 20 at a reset enters the mode
 * at once. Without them those cases say so and do nothing. With no image
 * (the kit's pages 4-5 erased, no fixtures needed): I and the jump table's BIOS_APPLE say so and stay in the monitor.
 * Apple's ROMs and disks are never in the repo, and nothing of them is printed.
 *
 * The flash through a power cycle (no fixtures): the Session keeps the CPU card's whole 2 MB flash (oo-2's hw/design.md,
 * "The device models"), whatever a flash update wrote in it, pages 4 and 5 as the IIe options last wrote them without
 * reading their files again; a changed option rewrites image 0 and set 0, the same bytes keep them; a new machine
 * starts from the kit's files.
 *
 * BIOS 0.4's own behaviour on this kit (the splash, its sound, the bell, BEEP and STOP) is test_oo2_kit_05_carried's:
 * test_oo2_kit_04's cases on oo2/0.5. test_oo2_kit_06 runs these cases on oo2/0.6, its EMU_OO2_BANNER the later banner.
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "console_card.h"
#include "dp_video.h"
#include "flash.h"
#include "oo2_bridge.h"
#include "ooe/test_api.h"
#include "session.h"
#include "usb_card.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string KIT = EMU_OO2_KIT;
#ifndef EMU_OO2_BANNER
#define EMU_OO2_BANNER "OO-2 BIOS 0.5"
#endif
    const std::string BANNER = "\r\n" EMU_OO2_BANNER "\r\n"; // the BIOS's banner, on a line of its own
    const std::string READY = "? for its commands\r\n*"; // the monitor's first prompt
    const std::string ASK = "Enter it? (Y/N) ";
    const std::string ROMS = EMU_FIXTURE_DIR "/apple2e/";
    const std::string IIE = ROMS + "iie-enhanced-c000-ffff.bin";
    const std::string CHARS = ROMS + "iie-video-enhanced-342-0265-a.bin";
    const std::string P5 = ROMS + "disk2-16-p5-boot-341-0027-a.bin";
    const std::string P6 = ROMS + "disk2-16-p6-sequencer-341-0028-a.bin";
    const std::string TRAIL_DSK = EMU_FIXTURE_DIR "/disks/The Oregon Trail.dsk"; // test_iie's DOS 3.3 disk
    constexpr uint32_t SWITCH20 = 1u << 20;                                     // hw/bios.md: Apple IIe mode at a reset
    constexpr uint32_t BIOS_APPLE = 0xFF002C;
    constexpr uint32_t RESULT = 0x003000; // where the test program leaves its P
    constexpr uint8_t L_CTRL = 0xE0, DEL = 0x4C, KEY_G = 0x0A; // HID usages

    std::vector<uint8_t> bytes_of(const std::string &path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    bool have(const std::string &path) { return std::ifstream(path).good(); }
    /// The owner's IIe ROMs are among the fixtures (the IIe's cases do nothing without them).
    bool have_roms() { return have(IIE) && have(CHARS); }

    /// The kit booted, with the owner's IIe image 0 and set 0 in flash pages 4 and 5 (`iie`), and the Disk II's PROMs
    /// with `disk` in drive 1 (`disk` not empty).
    struct Kit
    {
        Rig rig;
        bool ok{false};
        std::string out; ///< what the BIOS printed, as taken

        explicit Kit(bool iie, const std::string &disk = "", uint32_t switches = 0)
        {
            ok = rig.load_kit(KIT);
            std::string error;
            if (ok && iie)
                ok = rig.session().set_cartridge({IIE}, CHARS, disk.empty() ? "" : P5, disk.empty() ? "" : P6, error);
            if (ok && !disk.empty())
                ok = rig.session().insert_disk(0, bytes_of(disk), disk, error);
            if (ok && switches)
                rig.session().machine().find<ConsoleCard>()->set_switches(switches);
            if (!ok)
                std::printf("  %s%s\n", rig.error().c_str(), error.c_str());
        }

        bool apple() const { return rig.session().apple_mode(); }

        /// The monitor's prompt, then `line` typed. @return what it printed up to `until`, "" if it didn't come
        std::string command(const std::string &line, const std::string &until)
        {
            if (!rig.wait_for(READY, ms(3000)) && out.find(READY) == std::string::npos)
                return "";
            out += rig.take_output();
            rig.type(line);
            const bool got = rig.wait_for(until, ms(3000));
            const std::string said = rig.take_output();
            out += said;
            return got ? said : "";
        }

        /// I typed and Y answered: the mode entered, then `seconds` of the IIe's own. @return whether it was
        bool enter(const std::string &line = "I\r", unsigned seconds = 1)
        {
            if (command(line, ASK).empty())
                return false;
            rig.type("Y");
            for (int i = 0; i < 200 && !apple(); ++i)
                rig.run(50'000);
            out += rig.take_output();
            if (!apple())
                return false;
            rig.run_for(ms(1000 * seconds));
            return true;
        }

        /// Text page 1, row r, as characters (the IIe's screen codes: inverse capitals made capitals).
        std::string row(unsigned r) const
        {
            std::string t;
            const uint32_t base = 0x0400 + (r & 7) * 0x80 + (r >> 3) * 0x28;
            for (unsigned c = 0; c < 40; ++c)
            {
                uint8_t b = rig.peek_physical(base + c) & 0x7F;
                if (b < 0x20)
                    b = static_cast<uint8_t>(b | 0x40);
                t += static_cast<char>(b);
            }
            return t.substr(0, t.find_last_not_of(' ') + 1);
        }
        bool screen_has(const std::string &text) const
        {
            for (unsigned r = 0; r < 24; ++r)
                if (row(r).find(text) != std::string::npos)
                    return true;
            return false;
        }
        /// The video card's pixel for Apple dot (x, y) (2x2 each, from 40, 48).
        uint32_t dot(unsigned x, unsigned y) { return rig.session().dp_video()->frame()[(48 + y * 2) * 640 + 40 + x * 2]; }
        /// A key chord on the USB keyboard: the modifier held, the key pressed and let go, the modifier let go.
        void chord(uint8_t mod, uint8_t key)
        {
            rig.usb_key(mod, true);
            rig.usb_key(key, true);
            rig.usb_key(key, false);
            rig.usb_key(mod, false);
            rig.run_for(ms(100));
        }
        void dump() const
        {
            for (unsigned r = 0; r < 24; ++r)
                std::printf("  %2u |%s|\n", r, row(r).c_str());
        }
    };
} // namespace

// ---- with the owner's IIe ROMs ----------------------------------------------------------------------------------

TEST(the_monitors_i_enters_the_mode_and_the_iie_boots_to_applesoft)
{
    if (!have_roms())
        return;
    Kit k(true);
    REQUIRE(k.ok);
    // Native RAM the IIe's map never reaches (bank $04 below its $D000 bank, bank $05 the same): the fill clears it.
    k.rig.poke_physical(0x045000, 0xA5);
    k.rig.poke_physical(0x05C000, 0x5A);
    REQUIRE(k.enter());
    CHECK(k.out.find("Apple IIe mode, image 0") != std::string::npos);
    CHECK(k.rig.regs816().e); // the IIe's 65C02: the 65816 in emulation mode
    CHECK_EQ(k.rig.peek_physical(0x045000), 0x00);
    CHECK_EQ(k.rig.peek_physical(0x05C000), 0x00);
    const std::vector<uint8_t> image = bytes_of(IIE);
    size_t differ = 0; // the image, copied from flash page 4 into bank $0E by DMA
    for (size_t i = 0; i < image.size(); ++i)
        differ += k.rig.peek_physical(Oo2Bridge::APPLE_ROM + static_cast<uint32_t>(i)) != image[i];
    CHECK_EQ(differ, size_t{0});
    const std::vector<uint8_t> rom = bytes_of(CHARS); // APPLE_CHARS brought set 0, from page 5
    const std::vector<uint8_t> &set = k.rig.session().dp_video()->apple_chars();
    REQUIRE(rom.size() >= 0x800 && set.size() == 0x2000);
    CHECK(std::equal(rom.begin(), rom.begin() + 0x800, set.begin()));
    CHECK(k.screen_has("Apple //e"));
    CHECK_EQ(k.row(2).substr(0, 1), std::string("]")); // no boot PROM in slot 6: Applesoft's prompt
    if (!k.screen_has("Apple //e"))
        k.dump();
}

TEST(a_key_on_the_usb_keyboard_reaches_applesoft)
{
    if (!have_roms())
        return;
    Kit k(true);
    REQUIRE(k.ok);
    REQUIRE(k.enter());
    REQUIRE(k.rig.type_usb("print 2+2\r")); // the keys unshifted: the IIe's caps lock makes them capitals
    k.rig.run_for(ms(500));
    CHECK(k.screen_has("]PRINT 2+2"));
    CHECK_EQ(k.row(3), std::string("4"));
    if (k.row(3) != "4" || !k.screen_has("]PRINT 2+2"))
        k.dump();
}

TEST(the_banner_is_drawn_on_the_video_card_from_the_character_set)
{
    if (!have_roms())
        return;
    Kit k(true);
    REQUIRE(k.ok);
    REQUIRE(k.enter());
    const std::vector<uint8_t> rom = bytes_of(CHARS);
    REQUIRE(rom.size() >= 0x800);
    const uint32_t white = raster::rgba(0xFFF), black = raster::rgba(0x000);
    size_t wrong = 0, lit = 0;
    const std::string banner = "Apple //e";
    for (size_t i = 0; i < banner.size(); ++i) // row 0, from column 15
    {
        const unsigned code = 0x80u | static_cast<unsigned char>(banner[i]);
        for (unsigned r = 0; r < 8; ++r)
            for (unsigned b = 0; b < 7; ++b)
            {
                const bool on = !((rom[code * 8 + r] >> b) & 1);
                lit += on;
                wrong += k.dot(static_cast<unsigned>((15 + i) * 7 + b), r) != (on ? white : black);
            }
    }
    CHECK(lit > 50);
    CHECK_EQ(wrong, size_t{0});
}

TEST(the_speaker_clicks_for_the_bell)
{
    if (!have_roms())
        return;
    Kit k(true);
    REQUIRE(k.ok);
    REQUIRE(k.enter());
    UsbCard *usb = k.rig.session().usb();
    REQUIRE(usb != nullptr);
    const uint64_t booted = usb->speaker_toggles();
    CHECK(booted > 0); // the IIe's beep at its reset
    k.rig.session().set_audio_rate(48'000);
    k.chord(L_CTRL, KEY_G); // Ctrl-G at the prompt
    CHECK(usb->speaker_toggles() > booted);
    std::vector<float> block(2 * 24'000);
    const size_t n = k.rig.session().take_audio(block.data(), 24'000);
    float peak = 0;
    for (size_t i = 0; i < 2 * n; ++i)
        peak = std::max(peak, block[i] < 0 ? -block[i] : block[i]);
    CHECK(peak > 0.1f); // heard
}

TEST(dos_3_3_boots_from_the_disk_ii_in_slot_6)
{
    if (!have_roms() || !have(TRAIL_DSK) || !have(P5) || !have(P6))
        return; // no disk or PROMs among the fixtures
    Kit k(true, TRAIL_DSK);
    REQUIRE(k.ok);
    REQUIRE(k.enter());
    for (int seconds = 0; seconds < 20 && !k.screen_has("LOADING INTEGER BASIC"); ++seconds)
        k.rig.run_for(ms(1000));
    CHECK(k.screen_has("DOS VERSION 3.3"));
    CHECK(k.rig.session().disk2()->status().spinning);
    if (!k.screen_has("DOS VERSION 3.3"))
        k.dump();
}

TEST(ctrl_reset_keeps_the_mode_and_start_comes_back_to_the_bios)
{
    if (!have_roms())
        return;
    Kit k(true);
    REQUIRE(k.ok);
    REQUIRE(k.enter());
    REQUIRE(k.rig.type_usb("10 print 1\r"));
    k.chord(L_CTRL, DEL); // Ctrl-Reset: the USB card's /RESET pulse, APPLE kept, the program too
    CHECK(k.apple());
    k.rig.run_for(ms(500));
    REQUIRE(k.rig.type_usb("list\r"));
    k.rig.run_for(ms(500));
    CHECK(k.screen_has("10  PRINT 1"));
    if (!k.screen_has("10  PRINT 1"))
        k.dump();
    k.rig.take_output();
    k.rig.session().start(); // START on the console card: the hard reset
    k.rig.run(100);
    CHECK(!k.apple());
    REQUIRE(k.rig.wait_for(READY, ms(3000)));
    CHECK(k.rig.take_output().find(BANNER) != std::string::npos);
    k.rig.type("1000: 5A\r"); // the monitor working, in native mode
    CHECK(k.rig.wait_for("\r\n*", ms(2000)));
    CHECK_EQ(k.rig.peek_physical(0x001000), 0x5A);
    CHECK(!k.rig.regs816().e);
}

TEST(switch_20_at_a_reset_enters_the_mode_at_once)
{
    if (!have_roms())
        return;
    Kit k(true, "", SWITCH20);
    REQUIRE(k.ok);
    for (int i = 0; i < 200 && !k.apple(); ++i)
        k.rig.run(50'000);
    REQUIRE(k.apple());
    const std::string said = k.rig.take_output();
    CHECK(said.find("switch 20") != std::string::npos);
    CHECK(said.find("OO-2 BIOS") == std::string::npos); // before the banner: nothing native started
    k.rig.run_for(ms(1000));
    CHECK(k.screen_has("Apple //e"));
}

// ---- with no image: the kit's pages 4-5 as built, erased ----------------------------------------------------------

TEST(with_no_image_i_says_so_and_the_monitor_stays)
{
    Kit k(false);
    REQUIRE(k.ok);
    const std::string said = k.command("I\r", "\r\n*");
    CHECK(said.find("no IIe ROM in flash images 0-3") != std::string::npos);
    CHECK(said.find("Enter it?") == std::string::npos); // refused before it asks
    CHECK(!k.apple());
    CHECK(k.command("I 2\r", "\r\n*").find("no IIe ROM in flash image 02") != std::string::npos);
    k.rig.type("1000: 5A\r");
    CHECK(k.rig.wait_for("\r\n*", ms(2000)));
    CHECK_EQ(k.rig.peek_physical(0x001000), 0x5A);
}

TEST(with_no_image_bios_apple_returns_carry_set)
{
    Kit k(false);
    REQUIRE(k.ok);
    // LDA #$FF; JSL BIOS_APPLE; PHP; PLA; STA RESULT; RTL, called by the monitor's C.
    const std::vector<uint8_t> code = {0xA9, 0xFF, 0x22, uint8_t(BIOS_APPLE), uint8_t(BIOS_APPLE >> 8),
                                       uint8_t(BIOS_APPLE >> 16), 0x08, 0x68, 0x8F, uint8_t(RESULT),
                                       uint8_t(RESULT >> 8), uint8_t(RESULT >> 16), 0x6B};
    std::string dep = "2000:";
    char b[8];
    for (uint8_t c : code)
    {
        std::snprintf(b, sizeof b, " 0%02X", c);
        dep += b;
    }
    REQUIRE(!k.command(dep + "\r", "\r\n*").empty());
    k.rig.poke_physical(RESULT, 0x00);
    const std::string said = k.command("2000 C\r", "\r\n*");
    CHECK(said.find("no IIe ROM in flash images 0-3") != std::string::npos);
    CHECK_EQ(k.rig.peek_physical(RESULT) & 1, 1); // carry set
    CHECK(!k.apple());
}

// ---- the flash through a power cycle: the Session keeps all 2 MB (no fixtures) --------------------------------------

namespace
{
    constexpr uint32_t IMAGE0 = 0x40000, SET0 = 0x50000, IMAGE2 = 0x48000, PAGE20 = 0x140000;

    /// @return the path of `name` in the suite's scratch directory (scratch.h)
    std::string tmp(const std::string &name)
    {
        static const ScratchDir dir("test_oo2_kit_05");
        return dir.file(name);
    }

    /// The kit booted to the monitor, its system flash (the CPU card's, Machine::system_flash()) reached as a
    /// program's flash update reaches it: through the flash model's command decoder.
    struct Flashed
    {
        Kit k{false};
        Flash *flash() { return dynamic_cast<Flash *>(k.rig.session().machine().system_flash().rom); }
        uint8_t at(uint32_t offset) { return flash()->Rom::peek(offset); } // the array
        /// One byte programmed (the unlock pair, $A0, the byte), as the BIOS's W does. @return whether it took
        bool program(uint32_t offset, uint8_t data)
        {
            Flash *f = flash();
            const uint32_t odd = offset & 1; // the chip's own command addresses: even bytes or odd
            f->write(Flash::COMMAND_1 * 2u + odd, 0xAA);
            f->write(Flash::COMMAND_2 * 2u + odd, 0x55);
            f->write(Flash::COMMAND_1 * 2u + odd, 0xA0);
            f->write(offset, data);
            k.rig.run_for(ms(1)); // 14 us, well within it
            return !f->busy(odd) && at(offset) == data;
        }
        /// A power cycle, booted to the monitor again. @return whether it came up
        bool power_cycle()
        {
            std::string error;
            k.rig.take_output(); // the last boot's prompt is not this one's
            if (!k.rig.session().power_cycle(error))
                std::printf("  %s\n", error.c_str());
            return error.empty() && k.rig.wait_for(READY, ms(3000));
        }
        /// Session::set_cartridge() (a power cycle too), booted to the monitor again. @return whether it came up
        bool cartridge(const std::vector<std::string> &rom, const std::string &chars)
        {
            std::string error;
            k.rig.take_output();
            if (!k.rig.session().set_cartridge(rom, chars, error))
                std::printf("  %s\n", error.c_str());
            return error.empty() && k.rig.wait_for(READY, ms(3000));
        }
    };

    void write_file(const std::string &path, const std::string &bytes)
    {
        std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
    }
} // namespace

TEST(a_power_cycle_keeps_the_whole_flash_and_pages_4_and_5_as_the_iie_options_wrote_them)
{
    Flashed f;
    REQUIRE(f.k.ok);
    REQUIRE(f.flash() != nullptr);
    REQUIRE(f.flash()->size() == 0x200000);
    std::string image(0x4000, '\xFF');
    image[0x3BB3] = 0x06;
    write_file(tmp("iie.rom"), image);
    write_file(tmp("iie.chr"), std::string(0x2000, '\x11'));
    REQUIRE(f.cartridge({tmp("iie.rom")}, tmp("iie.chr")));
    CHECK_EQ(f.at(IMAGE0 + 0x3BB3), 0x06); // the options' image 0 in page 4, set 0 in page 5
    CHECK_EQ(f.at(SET0 + 0x1FFF), 0x11);
    const uint8_t bios = f.at(0x0000);     // page 0: the BIOS, the kit's file's

    // A flash update's bytes: in image 0 (over the options' own), image 2, and page 20 (erased in the kit).
    REQUIRE(f.at(IMAGE0 + 0x0100) == 0xFF);
    REQUIRE(f.at(IMAGE2 + 0x0101) == 0xFF);
    REQUIRE(f.at(PAGE20 + 0x0100) == 0xFF);
    REQUIRE(f.program(IMAGE0 + 0x0100, 0x5A));
    REQUIRE(f.program(IMAGE2 + 0x0101, 0xA5));
    REQUIRE(f.program(PAGE20 + 0x0100, 0x3C));

    // The options' files gone: a power cycle reads neither again, and the flash holds everything it held.
    std::remove(tmp("iie.rom").c_str());
    std::remove(tmp("iie.chr").c_str());
    REQUIRE(f.power_cycle());
    CHECK_EQ(f.at(IMAGE0 + 0x0100), 0x5A);
    CHECK_EQ(f.at(IMAGE0 + 0x3BB3), 0x06);
    CHECK_EQ(f.at(SET0 + 0x1FFF), 0x11);
    CHECK_EQ(f.at(IMAGE2 + 0x0101), 0xA5);
    CHECK_EQ(f.at(PAGE20 + 0x0100), 0x3C);
    CHECK_EQ(f.at(0x0000), bios);
    REQUIRE(f.power_cycle());                  // and so through the next
    CHECK_EQ(f.at(IMAGE0 + 0x0100), 0x5A);
    CHECK_EQ(f.at(PAGE20 + 0x0100), 0x3C);
    CHECK(!f.k.command("I\r", ASK).empty());    // the BIOS's launcher finds image 0 in the kept page 4

    // A new machine (ooe_open(), the WebUI's open()): the kit's files again.
    Kit fresh(false);
    REQUIRE(fresh.ok);
    Flash *const again = dynamic_cast<Flash *>(fresh.rig.session().machine().system_flash().rom);
    REQUIRE(again != nullptr);
    CHECK_EQ(again->Rom::peek(PAGE20 + 0x0100), 0xFF);
    CHECK_EQ(again->Rom::peek(IMAGE0 + 0x3BB3), 0xFF);
}

TEST(a_changed_iie_option_rewrites_image_0_and_set_0_and_the_same_bytes_keep_them)
{
    Flashed f;
    REQUIRE(f.k.ok);
    REQUIRE(f.flash() != nullptr);
    std::string image(0x4000, '\xFF');
    image[0x3BB3] = 0x06;
    write_file(tmp("row.rom"), image);
    write_file(tmp("row2.rom"), image); // the same bytes, another file
    write_file(tmp("row.chr"), std::string(0x2000, '\x11'));
    write_file(tmp("row2.chr"), std::string(0x2000, '\x22'));
    REQUIRE(f.cartridge({tmp("row.rom")}, tmp("row.chr")));
    REQUIRE(f.program(IMAGE0 + 0x0100, 0x5A)); // a flash update's, over the options' image 0 and set 0
    REQUIRE(f.program(SET0 + 0x0101, 0x01));
    REQUIRE(f.program(PAGE20 + 0x0100, 0x3C));

    // The same bytes again: pages 4 and 5 keep the update's.
    REQUIRE(f.cartridge({tmp("row2.rom")}, tmp("row.chr")));
    CHECK_EQ(f.at(IMAGE0 + 0x0100), 0x5A);
    CHECK_EQ(f.at(SET0 + 0x0101), 0x01);
    REQUIRE(f.power_cycle());
    CHECK_EQ(f.at(IMAGE0 + 0x0100), 0x5A);
    CHECK_EQ(f.at(SET0 + 0x0101), 0x01);

    // New characters: image 0 and set 0 from the options' files again; the rest of the flash kept.
    REQUIRE(f.cartridge({tmp("row2.rom")}, tmp("row2.chr")));
    CHECK_EQ(f.at(IMAGE0 + 0x0100), 0xFF);
    CHECK_EQ(f.at(IMAGE0 + 0x3BB3), 0x06);
    CHECK_EQ(f.at(SET0 + 0x0101), 0x22);
    CHECK_EQ(f.at(PAGE20 + 0x0100), 0x3C);
    REQUIRE(f.power_cycle());
    CHECK_EQ(f.at(SET0 + 0x0101), 0x22);
    CHECK_EQ(f.at(PAGE20 + 0x0100), 0x3C);

    // Taken out: image 0 and set 0 erased, and so they stay.
    REQUIRE(f.cartridge({}, ""));
    CHECK_EQ(f.at(IMAGE0 + 0x3BB3), 0xFF);
    CHECK_EQ(f.at(SET0 + 0x0101), 0xFF);
    CHECK_EQ(f.at(PAGE20 + 0x0100), 0x3C);
    REQUIRE(f.power_cycle());
    CHECK_EQ(f.at(IMAGE0 + 0x3BB3), 0xFF);
    CHECK_EQ(f.at(PAGE20 + 0x0100), 0x3C);
    for (const char *name : {"row.rom", "row2.rom", "row.chr", "row2.chr"})
        std::remove(tmp(name).c_str());
}

int main()
{
    if (!have_roms())
        std::printf("  (no Apple IIe ROMs among the fixtures: the IIe's cases do nothing)\n");
    return run_all();
}
