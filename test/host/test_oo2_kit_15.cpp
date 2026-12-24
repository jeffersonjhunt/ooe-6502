/**
 * @file test_oo2_kit_15.cpp
 * @brief The OO-2's kit oo2/0.15, the latest: what each ROM BIOS from 0.5 to 0.15 added, on BIOS 0.15.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.15 is oo-2's machine file (oo2/0.13's: the sound card, the Disk II, the OO-AP's line, fitted only with the
 * emulator's OO-AP switch on, off here as by default; with the USB card at $B2 with firmware 1.2, and the video card
 * with firmware 1.1) and ROM BIOS 0.15, as
 * oo-2's tools/make_kit.py wrote them (its MANIFEST, held by tools/check_kit.py). The earlier kits are frozen and held
 * to their MANIFESTs by tools/check_kit.py alone; their cases, each still true of BIOS 0.15,
 * run here on the latest one (the owner, 2026-12-18: the superseded kits' runs repeated these). In the order the BIOS
 * gained them:
 *
 * - BIOS 0.5, Apple IIe mode's launcher (oo-2's hw/design.md, "Apple IIe Mode", "Entering it"; hw/bios.md, "Apple IIe
 *   mode"): it checks the image in flash page 4, copies it into bank $0E by DMA, sends the character set from page 5
 *   to the video card by APPLE_CHARS, clears banks $00-$05, stops the DMA controller and writes MODE's APPLE. With
 *   the owner's IIe ROMs among the fixtures, written into flash pages 4 and 5 by the Session's IIe options as the
 *   flash update would: the monitor's I enters the mode and the IIe comes up at Applesoft's prompt, its banner drawn
 *   from the character set; a key on the USB keyboard reaches it; the speaker clicks; with the Disk II's PROMs and
 *   test_iie's DOS 3.3 disk, DOS boots from slot 6; Ctrl-Reset keeps the mode and START comes back to the BIOS;
 *   switch 20 at a reset enters the mode at once. Without them those cases say SKIP and do nothing. With no image
 *   (the kit's pages 4-5 erased): I and the jump table's BIOS_APPLE say so and stay in the monitor. Apple's ROMs and
 *   disks are never in the repo, and nothing of them is printed. And the flash through a power cycle: the Session
 *   keeps the CPU card's whole 2 MB flash, pages 4 and 5 as the IIe options last wrote them without reading their
 *   files again; a changed option rewrites image 0 and set 0, the same bytes keep them; a new machine starts from the
 *   kit's files.
 * - BIOS 0.6 (oo-2's spec of 2026-12-04: the OO-2 runs no OO-1 software): the north bridge's EMUCTL gone, so NB + $03
 *   reads $FF to the CPU and a write there is dropped.
 * - BIOS 0.7, the OS boot (oo-2's hw/bios.md, "The OS boot"): BOOT.BIN found in the SD card's FAT root, mounted as
 *   unit 1, a key offered for the monitor while the splash plays, read into $010000 by DMA, the boot record built at
 *   $00F000 and called by JSL in native mode. A BOOT.BIN of a few dozen hand-assembled 65816 bytes (PROBE) prints what
 *   it was handed and the record, which the test checks against the machine. Then: a key in the window; no card, no
 *   FAT volume, no BOOT.BIN and one over 64 KB; a BOOT.BIN of exactly 64 KB; S for a card put in after the reset; and
 *   B, whose read BIOS 0.7 shares with the boot.
 * - BIOS 0.8, leaving to the ROM (oo-2's hw/bios.md, "Leaving to the ROM"): a BOOT.BIN (TAKE) wrecks the system area,
 *   IVBASE and the interrupt sources as an OS taking the machine might, then leaves by BIOS_MONITOR or BIOS_APPLE
 *   (with no image, and with a stand-in image of the test's own, never Apple's bytes).
 * - BIOS 0.9, the IRQ handlers keep Y at 16 bits (oo-2's hw/bios.md, decision 32): an MVN interrupted by a COM1 byte
 *   or a USB key under the ROM copies whole, and A, X and Y come back from each handler.
 * - BIOS 0.11, the USB card at $B2 (decisions 37-40), with firmware 1.2 since BIOS 0.14 (decision 44): no Caps Lock
 *   in the card, LOCKS $FF, and KBCFG's Pause NMI set by the boot. (Firmware 1.1's LOCKS is test_usb's.)
 * - BIOS 0.12, the monitor's dump stops at FFFFFF (decisions 41-42, the owner's report of 2026-12-07): FFFFF0.FFFFFF
 *   prints one row and the prompt; FFFFFF.FFFFFF one row of one byte, and '.' after it goes on from 000000; 1000.101F,
 *   the control, two rows.
 * - BIOS 0.13 is 0.12's code, for the kit whose machine file has the OO-AP's line (oo-2's hw/bios.md, decision 43):
 *   with the switch on, the card at the ROM's monitor is test_ooap_monitor's.
 * - BIOS 0.14 is 0.13's code, for the kit whose USB card has firmware 1.2 (oo-2's hw/bios.md, decision 44).
 * - BIOS 0.15 is 0.14's code, for the kit whose video card has firmware 1.1 (decision 45): the card reports 1.1 and
 *   WIDE256 and BANK, bitmap 256's WIDE and BANK surfaces (oo-2 issue 36; the drawing and placing are test_dpvideo's).
 *
 * test_oo2_kit_15_carried runs BIOS 0.1's, 0.2's and 0.4's cases on this kit. The diagnostics are test_oo2_diag's.
 */

#ifndef EMU_OO2_BANNER
#define EMU_OO2_BANNER "OO-2 BIOS 0.15"
#endif
#ifndef EMU_OO2_MINOR
#define EMU_OO2_MINOR 15 // the BIOS's minor version, as BIOS_VERSION and the boot record give it
#endif

#include "harness.h"
#include "scratch.h"
#include "test_support.h"
#include "fixture_find.h"

#include "console_card.h"
#include "dp_video.h"
#include "flash.h"
#include "oo2_bridge.h"
#include "sd_images.h"
#include "ooe/test_api.h"
#include "session.h"
#include "usb_card.h"

#include <algorithm>
#include <cctype>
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
    const std::string BANNER = "\r\n" EMU_OO2_BANNER "\r\n"; // the BIOS's banner, on a line of its own
    const std::string READY = "? for its commands\r\n*"; // the monitor's first prompt
    const std::string ASK = "Enter it? (Y/N) ";
    const std::string ROMS = EMU_FIXTURE_DIR "/apple2e";
    const std::string IIE = fixture::find(ROMS, fixture::IIE_ROM);
    const std::string CHARS = fixture::find(ROMS, fixture::IIE_CHARS);
    const std::string P5 = fixture::find(ROMS, fixture::DISK2_P5);
    const std::string P6 = fixture::find(ROMS, fixture::DISK2_P6);
    const std::string DOS_DSK = fixture::find(EMU_FIXTURE_DIR "/disks", fixture::DOS_DISK); // test_iie's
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
    /// A IIe case without them: it says SKIP (tools/check.sh counts the parts skipped) and does nothing.
    bool skip(bool missing, const char *what)
    {
        if (missing)
            std::printf("  SKIP: no %s among the fixtures\n", what);
        return missing;
    }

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
            disk_ = !disk.empty();
        }
        bool disk_{false}; ///< a disk in drive 1: the IIe boots it, not to Applesoft's prompt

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

        /// Run until `pred` holds, at most `limit` (a failure's bound, not the wait). @return whether it holds
        bool run_until(const std::function<bool()> &pred, const Duration &limit = ms(3000))
        {
            return rig.run_until([&](const Rig &) { return pred(); }, limit);
        }

        /// I typed and Y answered: the mode entered, then the IIe up: its banner, and with no disk to boot,
        /// Applesoft's prompt. @return whether it was
        bool enter(const std::string &line = "I\r")
        {
            if (command(line, ASK).empty())
                return false;
            rig.type("Y");
            for (int i = 0; i < 200 && !apple(); ++i)
                rig.run(50'000);
            out += rig.take_output();
            if (!apple())
                return false;
            return run_until([&] { return screen_has("Apple //e") && (disk_ || prompts() > 0); });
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
        /// Applesoft's prompts on the screen: rows that are "]" alone.
        unsigned prompts() const
        {
            unsigned n = 0;
            for (unsigned r = 0; r < 24; ++r)
                n += row(r) == "]";
            return n;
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
        /// A key chord on the USB keyboard: the modifier held, the key pressed and let go, the modifier let go, run
        /// until the card has reported each change. @return whether it has
        bool chord(uint8_t mod, uint8_t key)
        {
            rig.usb_key(mod, true);
            rig.usb_key(key, true);
            rig.usb_key(key, false);
            rig.usb_key(mod, false);
            return run_until([&] { return rig.session().usb()->queued() == 0; }, ms(500));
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
    if (skip(!have_roms(), "Apple IIe ROMs"))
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
    if (skip(!have_roms(), "Apple IIe ROMs"))
        return;
    Kit k(true);
    REQUIRE(k.ok);
    REQUIRE(k.enter());
    REQUIRE(k.rig.type_usb("PRINT 2+2\r")); // typed text is exact, whatever Caps Lock is (issue 66)
    CHECK(k.run_until([&] { return k.screen_has("]PRINT 2+2") && !k.row(3).empty(); })); // the line and its answer
    CHECK(k.screen_has("]PRINT 2+2"));
    CHECK_EQ(k.row(3), std::string("4"));
    if (k.row(3) != "4" || !k.screen_has("]PRINT 2+2"))
        k.dump();
}

TEST(the_banner_is_drawn_on_the_video_card_from_the_character_set)
{
    if (skip(!have_roms(), "Apple IIe ROMs"))
        return;
    Kit k(true);
    REQUIRE(k.ok);
    REQUIRE(k.enter());
    REQUIRE(k.rig.wait_frame(ms(100))); // a frame shown with the banner drawn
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
    if (skip(!have_roms(), "Apple IIe ROMs"))
        return;
    Kit k(true);
    REQUIRE(k.ok);
    REQUIRE(k.enter());
    UsbCard *usb = k.rig.session().usb();
    REQUIRE(usb != nullptr);
    const uint64_t booted = usb->speaker_toggles();
    CHECK(booted > 0); // the IIe's beep at its reset
    k.rig.session().set_audio_rate(48'000);
    REQUIRE(k.chord(L_CTRL, KEY_G)); // Ctrl-G at the prompt
    CHECK(k.run_until([&] { return usb->speaker_toggles() > booted; }, ms(500))); // the bell begun
    k.rig.run_for(ms(100)); // the bell's first tenth of a second, heard: audio over a span (time is the subject)
    std::vector<float> block(2 * 24'000);
    const size_t n = k.rig.session().take_audio(block.data(), 24'000);
    float peak = 0;
    for (size_t i = 0; i < 2 * n; ++i)
        peak = std::max(peak, block[i] < 0 ? -block[i] : block[i]);
    CHECK(peak > 0.1f); // heard
}

TEST(dos_3_3_boots_from_the_disk_ii_in_slot_6)
{
    if (skip(!have_roms() || !have(DOS_DSK) || !have(P5) || !have(P6), "IIe ROMs, Disk II PROMs or DOS disk"))
        return;
    Kit k(true, DOS_DSK);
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
    if (skip(!have_roms(), "Apple IIe ROMs"))
        return;
    Kit k(true);
    REQUIRE(k.ok);
    REQUIRE(k.enter());
    REQUIRE(k.rig.type_usb("10 print 1\r"));
    REQUIRE(k.run_until([&] { return k.prompts() == 1 && k.screen_has("]10 print 1"); })); // the line taken
    REQUIRE(k.chord(L_CTRL, DEL)); // Ctrl-Reset: the USB card's /RESET pulse, APPLE kept, the program too
    CHECK(k.apple());
    REQUIRE(k.run_until([&] { return k.prompts() == 2; })); // Applesoft's prompt again, after the reset
    REQUIRE(k.rig.type_usb("list\r"));
    CHECK(k.run_until([&] { return k.screen_has("10  PRINT 1"); }));
    CHECK(k.screen_has("10  PRINT 1"));
    if (!k.screen_has("10  PRINT 1"))
        k.dump();
    k.rig.take_output();
    k.rig.session().start(); // START on the console card: the hard reset, taken by the next run
    CHECK(k.rig.run_until([&](const Rig &) { return !k.apple(); }, ms(10), cpu_cycles(1)));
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
    if (skip(!have_roms(), "Apple IIe ROMs"))
        return;
    Kit k(true, "", SWITCH20);
    REQUIRE(k.ok);
    for (int i = 0; i < 200 && !k.apple(); ++i)
        k.rig.run(50'000);
    REQUIRE(k.apple());
    const std::string said = k.rig.take_output();
    CHECK(said.find("switch 20") != std::string::npos);
    CHECK(said.find("OO-2 BIOS") == std::string::npos); // before the banner: nothing native started
    CHECK(k.run_until([&] { return k.screen_has("Apple //e"); }));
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
            k.rig.run_until([&](const Rig &) { return !f->busy(odd); }, ms(10), us(1)); // its 14 us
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

// ==== BIOS 0.6: EMUCTL gone ==========================================================================================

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

// ==== BIOS 0.7: the OS boot ==========================================================================================

namespace
{
    namespace boot
    {
        constexpr uint32_t LOAD = 0x010000;   // where BOOT.BIN goes
        constexpr uint32_t RECORD = 0x00F000; // the boot record
        constexpr uint32_t SWITCHES = 0x012345; // the Console card's, none of them 19 or 20 (diagnostics, the IIe)
        const std::string OFFER = " bytes: a key for the monitor\r\n";
        const std::string MONITOR = "monitor: ? for its commands\r\n*";

        /// BOOT.BIN: what the call left (A, X, Y, D, the data bank, P) after '<', then the record after '>', its
        /// length word's count of bytes through the pointer in A and Y, then CR LF and BIOS_MONITOR.
        const std::vector<uint8_t> PROBE = {
            0x08,                   // php
            0x8B,                   // phb
            0x0B,                   // phd
            0x5A,                   // phy
            0xDA,                   // phx
            0x48,                   // pha
            0x85, 0x00,             // sta $00        (16 bits: the record's low word)
            0x98,                   // tya
            0xE2, 0x20,             // sep #$20
            0x85, 0x02,             // sta $02        (its bank)
            0xE2, 0x30,             // sep #$30       (the ROM's entries take 8 bits)
            0xA9, '<',              // lda #'<'
            0x22, 0x08, 0x00, 0xFF, // jsl BIOS_PUTC
            0xA0, 0x0A,             // ldy #10        (A, X, Y, D: two bytes each, low first; the bank; P)
            0x68,                   // pla
            0x22, 0x14, 0x00, 0xFF, // jsl BIOS_PUTHEX
            0x88,                   // dey
            0xD0, 0xF8,             // bne pla
            0xA9, '>',              // lda #'>'
            0x22, 0x08, 0x00, 0xFF, // jsl BIOS_PUTC
            0xC2, 0x20,             // rep #$20
            0xA7, 0x00,             // lda [$00]      (the length word)
            0x85, 0x03,             // sta $03
            0xE2, 0x20,             // sep #$20
            0xA7, 0x00,             // lda [$00]
            0x22, 0x14, 0x00, 0xFF, // jsl BIOS_PUTHEX
            0xC2, 0x20,             // rep #$20
            0xE6, 0x00,             // inc $00
            0xC6, 0x03,             // dec $03
            0xE2, 0x20,             // sep #$20
            0xD0, 0xF0,             // bne lda [$00]
            0xA9, 0x0D,             // lda #CR
            0x22, 0x08, 0x00, 0xFF, // jsl BIOS_PUTC
            0xA9, 0x0A,             // lda #LF
            0x22, 0x08, 0x00, 0xFF, // jsl BIOS_PUTC
            0x5C, 0x04, 0x00, 0xFF, // jml BIOS_MONITOR
        };

        std::vector<uint8_t> card(const std::vector<fat_card::File> &files) { return fat_card::make_card(files); }
        std::vector<uint8_t> card_with(const std::vector<uint8_t> &boot_bin)
        {
            return card({{"/README.TXT", {'h', 'i'}}, {"/BOOT.BIN", boot_bin}});
        }

        /// The kit booted with `sd` in the slot (none if empty) and the Console card's switches set.
        struct BootKit
        {
            Rig rig;
            bool ok{false};
            std::string out;

            explicit BootKit(const std::vector<uint8_t> &sd)
            {
                ok = rig.load_kit(KIT);
                if (ok && !sd.empty())
                    ok = rig.insert_sd(sd);
                if (ok)
                    rig.session().machine().find<ConsoleCard>()->set_switches(SWITCHES);
                if (!ok)
                    std::printf("  %s\n", rig.error().c_str());
            }
            /// Run until the output holds `text` (10 s of the machine's at most). @return whether it did
            bool until(const std::string &text)
            {
                const bool got = rig.wait_for(text, ms(10000));
                out += rig.take_output();
                if (!got)
                    std::printf("  no \"%s\" in:\n%s\n", text.c_str(), out.c_str());
                return got;
            }
            bool said(const std::string &text) const { return out.find(text) != std::string::npos; }
        };

        /// What PROBE printed: the call's registers and the record, as bytes. Empty if it isn't there.
        struct Probe
        {
            std::vector<uint8_t> regs, record;
        };
        std::vector<uint8_t> hex_bytes(const std::string &s)
        {
            std::vector<uint8_t> b;
            for (size_t i = 0; i + 1 < s.size(); i += 2)
                b.push_back(static_cast<uint8_t>(std::stoul(s.substr(i, 2), nullptr, 16)));
            return b;
        }
        Probe probe_of(const std::string &out)
        {
            Probe p;
            const size_t lt = out.find('<'), gt = out.find('>', lt), eol = out.find("\r\n", gt);
            if (lt == std::string::npos || gt == std::string::npos || eol == std::string::npos)
                return p;
            p.regs = hex_bytes(out.substr(lt + 1, gt - lt - 1));
            p.record = hex_bytes(out.substr(gt + 1, eol - gt - 1));
            return p;
        }
        unsigned word(const std::vector<uint8_t> &b, size_t at) { return b[at] | b[at + 1] << 8; }
        uint32_t dword(const std::vector<uint8_t> &b, size_t at) { return word(b, at) | uint32_t{word(b, at + 2)} << 16; }
    } // namespace boot
} // namespace

// ---- the boot ---------------------------------------------------------------------------------------------------

TEST(boot_bin_is_called_with_the_record_and_the_record_is_the_machines)
{
    using namespace boot;
    BootKit m(card_with(PROBE));
    REQUIRE(m.ok);
    REQUIRE(m.until(MONITOR) && m.said(">"));
    char offer[64];
    std::snprintf(offer, sizeof offer, "boot: BOOT.BIN, $%06zX%s", PROBE.size(), OFFER.c_str());
    CHECK(m.said(offer));
    CHECK(m.said("boot: BOOT.BIN at 010000, called\r\n"));
    CHECK(m.rig.read_physical(LOAD, PROBE.size()) == PROBE);

    const Probe p = probe_of(m.out.substr(m.out.find("called")));
    REQUIRE(p.regs.size() == 10);
    CHECK_EQ(word(p.regs, 0), RECORD & 0xFFFF); // A: the record's low word
    CHECK_EQ(word(p.regs, 2), 0u);              // X: 0
    CHECK_EQ(word(p.regs, 4), RECORD >> 16);    // Y: its bank
    CHECK_EQ(word(p.regs, 6), 0u);              // D
    CHECK_EQ(uint32_t{p.regs[8]}, LOAD >> 16);  // the data bank: BOOT.BIN's
    CHECK_EQ(p.regs[9] & 0x3C, 0);              // P: M and X clear (16 bits, so native), decimal clear, IRQs on

    const std::vector<uint8_t> &r = p.record;
    REQUIRE(r.size() >= 0x20);
    CHECK_EQ(size_t{word(r, 0x00)}, r.size()); // its length, as long as what came
    CHECK_EQ(word(r, 0x02), 1u);       // version 1
    CHECK_EQ(r[0x04], 0);              // BIOS 0.7 (or the including suite's)
    CHECK_EQ(r[0x05], EMU_OO2_MINOR);
    CHECK_EQ(r[0x06], 0x07);           // the screen up, the Console card, the sound card up
    CHECK_EQ(r[0x07], 0);
    CHECK_EQ(dword(r, 0x08), 0xF00000u); // the CPU's RAM: 15 MB of the 16
    CHECK_EQ(r[0x0C], 7);              // the SD card,
    CHECK_EQ(r[0x0D], 0);              //   the whole card,
    CHECK_EQ(r[0x0E], 1);              //   BOOT.BIN its unit 1
    CHECK_EQ(r[0x0F], 0);
    CHECK_EQ(dword(r, 0x10), LOAD);
    CHECK_EQ(size_t{dword(r, 0x14)}, PROBE.size());
    CHECK_EQ(dword(r, 0x18), SWITCHES);
    CHECK_EQ(word(r, 0x1C), 0x20u);
    CHECK_EQ(r[0x1F], 0x28);
    CHECK(m.rig.sd()->unit(1).mounted);

    // The card table: every module whose ID byte isn't $FF, in order, as the bus answers.
    std::vector<unsigned> modules;
    for (unsigned mod = 0; mod < 15; ++mod)
        if (m.rig.peek_cpu(0xF80000 + mod * 0x1000 + 0x7F) != 0xFF)
            modules.push_back(mod);
    CHECK_EQ(size_t{r[0x1E]}, modules.size());
    REQUIRE(r[0x1E] == modules.size());
    REQUIRE(r.size() == 0x20 + modules.size() * 0x28);
    bool video = false, sound = false;
    for (size_t i = 0; i < modules.size(); ++i)
    {
        const size_t e = 0x20 + i * 0x28;
        const uint32_t blk = 0xF80000 + modules[i] * 0x1000;
        CHECK_EQ(unsigned{r[e]}, modules[i]);
        CHECK_EQ(r[e + 1], m.rig.peek_cpu(blk + 0x7F));
        const bool dp = m.rig.peek_cpu(blk + 0x80) == 'D' && m.rig.peek_cpu(blk + 0x81) == 'P';
        CHECK_EQ(r[e + 2], dp ? 1 : 0);
        if (dp)
        {
            CHECK_EQ(r[e + 3], m.rig.peek_cpu(blk + 0x83)); // its class
            CHECK_EQ(r[e + 4], m.rig.peek_cpu(blk + 0x8A)); // its firmware
            CHECK_EQ(r[e + 5], m.rig.peek_cpu(blk + 0x8B));
            CHECK_EQ(word(r, e + 6), unsigned(m.rig.peek_cpu(blk + 0x90) | m.rig.peek_cpu(blk + 0x91) << 8)); // its memory
            video |= r[e + 3] == 1;
            sound |= r[e + 3] == 2;
        }
        const std::string name(reinterpret_cast<const char *>(&r[e + 8]), 32);
        CHECK(name.find('\0') != std::string::npos && name[0] != '\0');
        if (r[e + 1] == 0x72)
            CHECK_EQ(name.substr(0, name.find('\0')), std::string("SD card"));
    }
    CHECK(video && sound);
}

TEST(a_key_in_the_window_goes_to_the_monitor_and_nothing_is_loaded)
{
    using namespace boot;
    BootKit m(card_with(PROBE));
    REQUIRE(m.ok);
    REQUIRE(m.until(OFFER));
    m.rig.type(" ");
    REQUIRE(m.until(MONITOR));
    CHECK(m.said("boot: a key: the monitor\r\n"));
    CHECK(!m.said("called"));
    CHECK_EQ(m.rig.peek_physical(LOAD), 0x00);
}

TEST(no_card_no_fat_no_boot_bin_and_too_big_each_say_so_and_fall_to_the_monitor)
{
    using namespace boot;
    struct Case
    {
        const char *what;
        std::vector<uint8_t> sd;
        std::string said;
    };
    const std::vector<Case> cases = {
        {"no card", {}, "boot: SD: no card\r\n"},
        {"no FAT", std::vector<uint8_t>(512 * 2048, 0), "boot: no FAT volume on the card\r\n"},
        {"no BOOT.BIN", card({{"/OTHER.BIN", PROBE}}), "boot: no BOOT.BIN on the card\r\n"},
        {"too big", card_with(std::vector<uint8_t>(0x10001, 0xEA)), "boot: BOOT.BIN is over 64 KB\r\n"},
    };
    for (const Case &c : cases)
    {
        BootKit m(c.sd);
        REQUIRE(m.ok);
        const bool fell = m.until(MONITOR);
        if (!fell || !m.said(c.said) || m.said("called"))
            std::printf("  %s\n", c.what);
        CHECK(fell && m.said(c.said) && !m.said("called"));
    }
}

TEST(a_boot_bin_of_the_whole_bank_boots)
{
    using namespace boot;
    std::vector<uint8_t> bin(0x10000, 0xEA);
    std::copy(PROBE.begin(), PROBE.end(), bin.begin());
    bin.back() = 0x5A; // the bank's last byte, the 65,536th of one DMA run
    BootKit m(card_with(bin));
    REQUIRE(m.ok);
    REQUIRE(m.until(MONITOR));
    CHECK(m.said("boot: BOOT.BIN, $010000" + OFFER));
    CHECK(m.said("called"));
    CHECK_EQ(m.rig.peek_physical(0x01FFFF), 0x5A);
    const Probe p = probe_of(m.out.substr(m.out.find("called")));
    REQUIRE(p.record.size() >= 0x20);
    CHECK_EQ(dword(p.record, 0x14), 0x10000u);
}

TEST(the_monitors_s_boots_a_card_put_in_after_the_reset)
{
    using namespace boot;
    BootKit m({});
    REQUIRE(m.ok);
    REQUIRE(m.until(MONITOR));
    CHECK(m.said("boot: SD: no card\r\n"));
    REQUIRE(m.rig.insert_sd(card_with(PROBE)));
    REQUIRE(m.rig.run_until( // the card started up: READY, not BUSY (the timed cards brought up to now to read it)
        [&m](const Rig &) {
            m.rig.session().machine().bus().sync();
            return (m.rig.sd()->peek(SdCard::STATUS) & (SdCard::READY | SdCard::BUSY)) == SdCard::READY;
        },
        ms(500), ms(1)));
    m.rig.type("S\r");
    REQUIRE(m.until(MONITOR));
    CHECK(m.said("called"));
    const Probe p = probe_of(m.out.substr(m.out.find("called")));
    REQUIRE(p.record.size() >= 0x20);
    CHECK_EQ(word(p.record, 0x02), 1u);
    CHECK_EQ(size_t{dword(p.record, 0x14)}, PROBE.size());
}

TEST(the_monitors_b_still_reads_the_boot_sector)
{
    // B shares the OS boot's DMA read since BIOS 0.7: LBA 0 of the whole card, dumped from SECBUF.
    using namespace boot;
    BootKit m(card({{"/OTHER.BIN", PROBE}}));
    REQUIRE(m.ok);
    REQUIRE(m.until(MONITOR));
    m.rig.type("B\r");
    REQUIRE(m.until("U.\r\n*")); // the dump's last row, and the prompt
    CHECK(m.said(", word port\r\nthe boot sector (LBA 0), at 00FC00:\r\n00FC00: EB 3C 90 4F 4F 54 45 53"));
    CHECK(m.said("00FDF0:") && m.said(" 55 AA  "));
}

// ==== BIOS 0.8: BIOS_MONITOR and BIOS_APPLE after a booted system took bank 0 ========================================

namespace
{
    namespace takeover
    {
        constexpr uint32_t TAKE_RESULT = 0x013000; // where TAKE leaves what BIOS_APPLE gave back (bank $01, BOOT.BIN's)
        constexpr uint32_t SYS_CODE = 0x00F900, VECTORS = 0x00FFE0, IV_TABLE = 0x00FF80;
        constexpr uint32_t IMAGE = 0xFF0000; // the system area's image, page 0's top 2 KB at the same offsets
        constexpr uint32_t NB_IVBASE = 0xF8D000;

        /// The garbage TAKE leaves at bank 0 offset `at` ($F800 up): its index XOR $A55A, a word at each even index.
        uint8_t garbage(uint32_t at)
        {
            const unsigned x = (at - 0xF800) & ~1u, w = x ^ 0xA55A;
            return static_cast<uint8_t>(at & 1 ? w >> 8 : w);
        }

        /// BOOT.BIN's take-over, entered as the ROM calls it (native, A, X and Y 16 bits); `then` follows it.
        std::vector<uint8_t> take(const std::vector<uint8_t> &then)
        {
            std::vector<uint8_t> code = {
                0x78,                   // sei
                0xC2, 0x30,             // rep #$30
                0xA9, 0xFF, 0xEF,       // lda #$EFFF
                0x1B,                   // tcs            (its own stack, under the boot record)
                0xA2, 0xFE, 0x07,       // ldx #$07FE
                0x8A,                   // txa            (each word of $00F800-$00FFFF: its index XOR $A55A)
                0x49, 0x5A, 0xA5,       // eor #$A55A
                0x9F, 0x00, 0xF8, 0x00, // sta $00F800,x
                0xCA,                   // dex
                0xCA,                   // dex
                0x10, 0xF4,             // bpl txa
                0xF4, 0x00, 0xF9,       // pea $F900
                0x2B,                   // pld            (D its own, in the system area, as OODOS's)
                0xE2, 0x30,             // sep #$30
                0xA9, 0x12,             // lda #$12
                0x8F, 0x01, 0xD0, 0xF8, // sta NB_IVBASEH
                0xA9, 0x40,             // lda #$40
                0x8F, 0x00, 0xD0, 0xF8, // sta NB_IVBASEL  (IVBASE $1240: into nothing of the BIOS's)
                0xA9, 0x20,             // lda #$20
                0x8F, 0x28, 0xD0, 0xF8, // sta NB_TBCTL    (MSIE: the tick interrupts, a level until acknowledged)
                0xA9, 0x00,             // lda #0
                0x8F, 0x01, 0x60, 0xF8, // sta COM1 + IER  (the system polls)
                0x8F, 0x30, 0xB0, 0xF8, // sta USB_IEN
                0x8F, 0x00, 0x90, 0xF8, // sta VIDEO_CTRL  (the display off)
                0xA9, 0x37,             // lda #$37
                0x8F, 0x07, 0x90, 0xF8, // sta VIDEO_L0_VSCROLL
                0x8F, 0x08, 0x90, 0xF8, // sta VIDEO_L0_VSCROLL + 1
            };
            code.insert(code.end(), then.begin(), then.end());
            return code;
        }
        const std::vector<uint8_t> TO_MONITOR = {0x5C, 0x04, 0x00, 0xFF}; // jml BIOS_MONITOR
        /// lda #$FF; jsl BIOS_APPLE; php; pla; sta TAKE_RESULT; lda $00FFEA (the garbage NMI vector's low byte); sta
        /// TAKE_RESULT + 1; lda NB_IVBASEL; sta TAKE_RESULT + 2; lda NB_IVBASEH; sta TAKE_RESULT + 3; then BIOS_MONITOR.
        const std::vector<uint8_t> TO_APPLE = {
            0xA9, 0xFF,             // lda #$FF        (the first image there is)
            0x22, 0x2C, 0x00, 0xFF, // jsl BIOS_APPLE
            0x08,                   // php
            0x68,                   // pla
            0x8F, 0x00, 0x30, 0x01, // sta TAKE_RESULT      (P: its carry)
            0xAF, 0xEA, 0xFF, 0x00, // lda $00FFEA
            0x8F, 0x01, 0x30, 0x01, // sta TAKE_RESULT + 1
            0xAF, 0x00, 0xD0, 0xF8, // lda NB_IVBASEL
            0x8F, 0x02, 0x30, 0x01, // sta TAKE_RESULT + 2
            0xAF, 0x01, 0xD0, 0xF8, // lda NB_IVBASEH
            0x8F, 0x03, 0x30, 0x01, // sta TAKE_RESULT + 3
            0x5C, 0x04, 0x00, 0xFF, // jml BIOS_MONITOR
        };

        /// The system area's code, IRQ table and vectors are the image's, and IVBASE its table. @return whether
        bool the_bioss(Rig &rig)
        {
            bool same = rig.peek_cpu(NB_IVBASE) == 0x80 && rig.peek_cpu(NB_IVBASE + 1) == 0xFF;
            for (uint32_t at = SYS_CODE; at < 0x00FB00; ++at)
                same = same && rig.peek_physical(at) == rig.peek_cpu(IMAGE | at);
            for (uint32_t at = IV_TABLE; at < 0x00FFC0; ++at)
                same = same && rig.peek_physical(at) == rig.peek_cpu(IMAGE | at);
            for (uint32_t at = VECTORS; at <= 0x00FFFF; ++at)
                same = same && rig.peek_physical(at) == rig.peek_cpu(IMAGE | at);
            return same;
        }

        /// The monitor, come up from BIOS_MONITOR: a deposit typed on COM1, then one on the USB keyboard, its answer
        /// on the screen too. @return whether each was answered and made
        bool the_monitor_answers(boot::BootKit &m)
        {
            // A line answered: its echo, then the prompt after whatever the command printed (2 s at most).
            const auto answered = [&m](const std::string &echo) {
                for (int i = 0; i < 100; ++i)
                {
                    m.rig.run_for(ms(20));
                    m.out += m.rig.take_output();
                    const size_t at = m.out.find(echo);
                    if (at != std::string::npos && m.out.find("\r\n*", at + echo.size()) != std::string::npos)
                        return true;
                }
                return false;
            };
            m.rig.type("1000: 5A\r");
            const bool com1 = answered("*1000: 5A\r\n") && m.rig.peek_physical(0x001000) == 0x5A;
            const bool usb = m.rig.type_usb("1001: a5\r") && answered("*1001: A5\r\n") &&
                             m.rig.peek_physical(0x001001) == 0xA5;
            const bool dump = m.rig.type_usb("1000.1001\r") && answered("001000: 5A A5");
            const bool screen = m.rig.wait_for_screen("\n001000: 5A A5", ms(100)); // the dump's line on the screen
            if (!(com1 && usb && dump && screen))
                std::printf("  COM1 %d, USB %d, dump %d, screen %d; the screen:\n%s\n", com1, usb, dump, screen,
                            m.rig.screen_text().c_str());
            return com1 && usb && dump && screen;
        }
    } // namespace takeover
} // namespace

// ---- BIOS 0.8: leaving to the ROM after the take-over -----------------------------------------------------------

TEST(bios_monitor_after_bank_0_is_taken_comes_up_and_answers_com1_and_the_usb_keyboard)
{
    using namespace boot;
    using namespace takeover;
    BootKit m(card_with(take(TO_MONITOR)));
    REQUIRE(m.ok);
    REQUIRE(m.until("called\r\n"));
    REQUIRE(m.until(MONITOR));
    CHECK(the_bioss(m.rig));
    CHECK(the_monitor_answers(m));
    CHECK_EQ(m.rig.peek_cpu(0xF8D028) & 0x20, 0); // the tick's interrupt off again
}

TEST(bios_apple_with_no_image_refuses_on_com1_and_leaves_bank_0_as_the_caller_had_it)
{
    using namespace boot;
    using namespace takeover;
    BootKit m(card_with(take(TO_APPLE)));
    REQUIRE(m.ok);
    REQUIRE(m.until("called\r\n"));
    REQUIRE(m.until(MONITOR)); // BIOS_APPLE came back, then BIOS_MONITOR
    const std::string after = m.out.substr(m.out.find("called\r\n"));
    CHECK(after.find("Apple IIe: no IIe ROM in flash images 0-3 (page 4)\r\n") != std::string::npos);
    CHECK_EQ(m.rig.peek_physical(TAKE_RESULT) & 1, 1);           // carry set
    CHECK_EQ(m.rig.peek_physical(TAKE_RESULT + 1), garbage(0xFFEA)); // the caller's bank 0 untouched,
    CHECK_EQ(m.rig.peek_physical(TAKE_RESULT + 2), 0x40);            //   and its IVBASE
    CHECK_EQ(m.rig.peek_physical(TAKE_RESULT + 3), 0x12);
    CHECK(!m.rig.session().apple_mode());
    CHECK(the_bioss(m.rig)); // then BIOS_MONITOR: the BIOS's again
    CHECK(the_monitor_answers(m));
}

TEST(bios_apple_with_an_image_after_bank_0_is_taken_enters_the_mode)
{
    using namespace boot;
    using namespace takeover;
    // The stand-in: 16 KB of $FF, the IIe's identification byte where the launcher looks ($FBB3), and at $F800 the
    // test's own 6502 bytes, its reset vector: LDA #$A5; STA $0300; JMP $F805.
    std::vector<uint8_t> image(0x4000, 0xFF);
    image[0x3BB3] = 0x06;
    const std::vector<uint8_t> mark = {0xA9, 0xA5, 0x8D, 0x00, 0x03, 0x4C, 0x05, 0xF8};
    std::copy(mark.begin(), mark.end(), image.begin() + 0x3800);
    image[0x3FFC] = 0x00;
    image[0x3FFD] = 0xF8;
    static const ScratchDir dir("test_oo2_kit_08");
    const std::string path = dir.file("standin.bin");
    {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char *>(image.data()), static_cast<std::streamsize>(image.size()));
    }
    Rig rig;
    REQUIRE(rig.load_kit(KIT));
    std::string error;
    REQUIRE(rig.session().set_cartridge({path}, "", error));
    REQUIRE(rig.insert_sd(card_with(take(TO_APPLE))));
    REQUIRE(rig.wait_for("called\r\n", ms(10000)));
    for (int i = 0; i < 200 && !rig.session().apple_mode(); ++i)
        rig.run(50'000);
    const std::string out = rig.take_output();
    REQUIRE(rig.session().apple_mode());
    CHECK(out.find("Apple IIe mode, image 0:") != std::string::npos);
    CHECK(rig.run_until([](const Rig &r) { return r.peek_physical(0x000300) == 0xA5; }, ms(100), us(100))); // its STA
    CHECK(rig.regs816().e);                       // the IIe's 65C02: emulation mode
    CHECK_EQ(rig.peek_physical(0x000300), 0xA5); // the stand-in ran (bank 0 was cleared before the /RESET)
}

// ==== BIOS 0.9: the IRQ handlers keep Y at 16 bits ===================================================================

namespace
{
    namespace yheld
    {
        constexpr uint8_t SER_MODULE = 0x6, USB_MODULE = 0xB; // the modules whose IRQs the ROM serves
        constexpr uint32_t PROGRAM = 0x012000;                // bank $01: nothing of the ROM's under the monitor
        constexpr uint32_t COPY_MVN = 0x01200C, COPY_DONE = 0x013000;
        constexpr uint32_t SRC = 0x021000, DST = 0x038000, DST_BANK = 0x030000;
        constexpr uint32_t LENGTH = 0x8000;
        constexpr uint32_t HOLD = 0x012100, HOLD_LOOP = 0x01210C;

        const std::vector<uint8_t> COPY = {
            0x58,                   // $2000  cli               (as the monitor runs it, said again)
            0xC2, 0x30,             // $2001  rep #$30
            0xA9, 0xFF, 0x7F,       // $2003  lda #$7FFF        32 KB
            0xA2, 0x00, 0x10,       // $2006  ldx #$1000        from $02:1000
            0xA0, 0x00, 0x80,       // $2009  ldy #$8000        to $03:8000
            0x54, 0x03, 0x02,       // $200C  mvn $02,$03       (the object code: the destination's bank first)
            0xE2, 0x30,             // $200F  sep #$30
            0xA9, 0x01,             // $2011  lda #1
            0x8F, 0x00, 0x30, 0x01, // $2013  sta $013000       done
            0x80, 0xFE,             // $2017  bra $2017
        };
        const std::vector<uint8_t> HOLD_REGS = {
            0x58,             // $2100  cli
            0xC2, 0x30,       // $2101  rep #$30
            0xA9, 0xBC, 0x9A, // $2103  lda #$9ABC
            0xA2, 0x78, 0x56, // $2106  ldx #$5678
            0xA0, 0x34, 0x12, // $2109  ldy #$1234
            0x80, 0xFE,       // $210C  bra $210C
        };

        /// The source's bytes: not a repeat of any page's, so a byte copied to the wrong place can't match by chance.
        uint8_t pattern(uint32_t i) { return static_cast<uint8_t>((i * 7 + (i >> 8) * 13 + 1) & 0xFF); }

        /// The kit booted with no SD card to the monitor, the programs and the source in RAM, bank $03 zero.
        struct Monitor
        {
            boot::BootKit m{{}};
            bool ok{false};

            Monitor()
            {
                ok = m.ok && m.until(boot::MONITOR);
                if (!ok)
                    return;
                m.rig.write_physical(PROGRAM, COPY);
                m.rig.write_physical(HOLD, HOLD_REGS);
                m.rig.write_physical(COPY_DONE, {0});
                std::vector<uint8_t> src(LENGTH);
                for (uint32_t i = 0; i < LENGTH; ++i)
                    src[i] = pattern(i);
                m.rig.write_physical(SRC, src);
                m.rig.write_physical(DST_BANK, std::vector<uint8_t>(0x10000, 0));
            }
            /// Typed on COM1: the monitor runs `at` by JML. @return whether the CPU reached `stop` (2 s at most)
            bool run(const std::string &at, uint32_t stop)
            {
                m.rig.type(at + " R\r");
                return m.rig.break_at_long(stop, ms(2000));
            }
            const Registers816 &regs() const { return m.rig.regs816(); }
        };

        /// From the MVN's first byte: `interrupt` (a real device's byte or key), then the copy run to its end, a
        /// few cycles at a time. @return whether the CPU was seen in a handler in bank 0 while the copy was unfinished
        bool copy_interrupted(Monitor &p, const std::function<bool(Rig &)> &interrupt)
        {
            // The MVN under way: a few hundred bytes copied, not all.
            if (!p.m.rig.run_until([](const Rig &r) { return r.peek_physical(DST + 0x100) != 0; }, ms(10),
                                   cpu_cycles(16)) ||
                p.m.rig.peek_physical(COPY_DONE) != 0)
                return false;
            if (!interrupt(p.m.rig))
                return false;
            bool in_handler = false;
            for (int i = 0; i < 100000 && p.m.rig.peek_physical(COPY_DONE) == 0; ++i)
            {
                p.m.rig.run(16);
                if (p.regs().pbr == 0 && p.m.rig.peek_physical(COPY_DONE) == 0)
                    in_handler = true;
            }
            return in_handler;
        }

        /// The whole of bank $03: the copy's 32 KB the source's, every other byte still 0. @return whether
        bool the_copy_is_whole(const Rig &rig)
        {
            const std::vector<uint8_t> bank = rig.read_physical(DST_BANK, 0x10000);
            size_t wrong = 0, stray = 0;
            for (uint32_t at = 0; at < 0x10000; ++at)
            {
                const uint32_t addr = DST_BANK + at;
                if (addr >= DST && addr < DST + LENGTH)
                    wrong += bank[at] != pattern(addr - DST);
                else
                    stray += bank[at] != 0;
            }
            if (wrong || stray)
                std::printf("  bank $03: %zu of the copy's bytes wrong, %zu bytes written outside it\n", wrong, stray);
            return wrong == 0 && stray == 0;
        }

        /// An IRQ raised as `module`'s while HOLD loops: taken, its handler run, back in the loop. @return whether
        bool held_through(Monitor &p, uint8_t module)
        {
            if (!p.m.rig.module_irq(module))
            {
                std::printf("  module_irq: %s\n", p.m.rig.error().c_str());
                return false;
            }
            bool in_handler = false;
            for (int i = 0; i < 20000; ++i)
            {
                p.m.rig.run(1);
                in_handler = in_handler || p.regs().pbr == 0;
                if (in_handler && !p.m.rig.irq_held() && p.regs().pbr == 0x01 && p.regs().pc == (HOLD_LOOP & 0xFFFF))
                    return true;
            }
            std::printf("  module %X: handler entered %d, back in the loop 0\n", module, in_handler);
            return false;
        }
    } // namespace yheld
} // namespace

// ---- BIOS 0.9: the IRQ handlers keep Y ----------------------------------------------------------------------

TEST(an_mvn_interrupted_by_a_com1_byte_under_the_rom_copies_whole_and_nowhere_else)
{
    using namespace yheld;
    Monitor p;
    REQUIRE(p.ok);
    REQUIRE(p.run("12000", COPY_MVN));
    CHECK(copy_interrupted(p, [](Rig &rig) {
        rig.type("Z");
        return true;
    }));
    REQUIRE(p.m.rig.peek_physical(COPY_DONE) == 1); // the copy ended
    CHECK(the_copy_is_whole(p.m.rig));
}

TEST(an_mvn_interrupted_by_a_usb_key_under_the_rom_copies_whole_and_nowhere_else)
{
    using namespace yheld;
    Monitor p;
    REQUIRE(p.ok);
    REQUIRE(p.run("12000", COPY_MVN));
    CHECK(copy_interrupted(p, [](Rig &rig) { return rig.type_usb("z"); }));
    REQUIRE(p.m.rig.peek_physical(COPY_DONE) == 1); // the copy ended
    CHECK(the_copy_is_whole(p.m.rig));
}

TEST(the_roms_com1_and_usb_handlers_give_back_a_x_and_y_at_16_bits)
{
    using namespace yheld;
    Monitor p;
    REQUIRE(p.ok);
    REQUIRE(p.run("12100", HOLD_LOOP));
    for (const uint8_t module : {SER_MODULE, USB_MODULE})
    {
        REQUIRE(held_through(p, module));
        const Registers816 &r = p.regs();
        CHECK_EQ(r.a, 0x9ABCu);
        CHECK_EQ(r.x, 0x5678u);
        CHECK_EQ(r.y, 0x1234u); // BIOS 0.8: $0034
        CHECK_EQ(r.p & 0x30, 0);  // 16-bit A and index registers still
        CHECK_EQ(r.d, 0u);        // the program's direct page, as the monitor's R gave it
        CHECK_EQ(r.dbr, 0x01);    // and its data bank
    }
}

// ==== BIOS 0.11 and 0.14: the USB card at $B2; firmware 1.2, no Caps Lock in the card ===============================

TEST(the_boot_finds_usb_b2_firmware_1_2_with_no_caps_lock)
{
    // oo-2's hw/bios.md, decisions 37-40 and 44: the ROM takes the card at $B2 and ORs Pause's NMI into KBCFG; firmware
    // 1.2 (kit oo2/0.14) keeps no Caps Lock: LOCKS reads $FF, Caps Lock is off and its light dark (the ROM never writes
    // LEDS).
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    UsbCard *usb = m.rig.session().machine().find<UsbCard>();
    REQUIRE(usb != nullptr);
    CHECK_EQ(usb->peek(UsbCard::ID_REG), 0xB2);
    CHECK_EQ(usb->peek(UsbCard::FWMAJ), 1);
    CHECK_EQ(usb->peek(UsbCard::FWMIN), 2);
    CHECK_EQ(usb->peek(UsbCard::FWFEAT), 0x00);
    REQUIRE(m.until(boot::MONITOR));
    CHECK(!usb->caps_lock());
    CHECK_EQ(usb->leds() & UsbCard::LED_CAPS, 0);
    CHECK_EQ(usb->peek(UsbCard::LOCKS), 0xFF);
    CHECK_EQ(usb->peek(UsbCard::KBCFG), 0x80); // Pause's NMI, which the boot ORed in: the card was driven ($B2 found)
}

// ==== BIOS 0.12: the monitor's dump stops at FFFFFF ==================================================================

namespace
{
    namespace dumps
    {
        const std::string PROMPT = "\r\n*";

        /// The dump's rows in `out`: the lines that start with six hex digits and a colon.
        std::vector<std::string> rows(const std::string &out)
        {
            std::vector<std::string> r;
            size_t at = 0;
            while (at < out.size())
            {
                size_t end = out.find("\r\n", at);
                if (end == std::string::npos)
                    end = out.size();
                const std::string line = out.substr(at, end - at);
                bool row = line.size() > 7 && line[6] == ':';
                for (size_t i = 0; row && i < 6; i++)
                    row = std::isxdigit(static_cast<unsigned char>(line[i])) != 0;
                if (row)
                    r.push_back(line);
                at = end + 2;
            }
            return r;
        }

        /// The row the monitor prints for `n` bytes (1-16) from `addr`, as the CPU reads them: the address, each
        /// byte, a short row's padding, two spaces and the text ('.' for a control character or $7F up).
        std::string row_of(Rig &rig, uint32_t addr, unsigned n)
        {
            char buf[8];
            std::snprintf(buf, sizeof buf, "%06X:", static_cast<unsigned>(addr));
            std::string hex = buf, text;
            for (unsigned i = 0; i < n; i++)
            {
                const uint8_t b = rig.peek_cpu((addr + i) & 0xFFFFFF);
                std::snprintf(buf, sizeof buf, " %02X", b);
                hex += buf;
                text += (b < 0x20 || b >= 0x7F) ? '.' : static_cast<char>(b);
            }
            return hex + std::string(3 * (16 - n), ' ') + "  " + text;
        }

        /// A line typed on COM1, and what the monitor answered up to its next prompt (2 s of the machine's at
        /// most: a dump that runs on doesn't get there). Not printed on a failure: a runaway dump is long.
        struct Answer
        {
            bool prompt;
            std::string out;
        };
        Answer typed(Rig &rig, const std::string &line)
        {
            rig.take_output();
            rig.type(line + "\r");
            const bool got = rig.wait_for(PROMPT, ms(2000)); // the echo's line ends in CR LF, then the rows, then '*'
            Answer a{got, rig.take_output()};
            if (!got)
                std::printf("  no prompt after \"%s\": %zu bytes, %zu rows\n", line.c_str(), a.out.size(),
                            rows(a.out).size());
            return a;
        }
    } // namespace dumps
} // namespace

// ---- BIOS 0.12: the dump stops at FFFFFF --------------------------------------------------------------------

TEST(a_dump_to_ffffff_prints_its_row_and_stops_ffffff0_ffffff)
{
    using namespace dumps;
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    REQUIRE(m.until(boot::MONITOR));
    const Answer a = typed(m.rig, "FFFFF0.FFFFFF");
    CHECK(a.prompt);
    const std::vector<std::string> r = rows(a.out);
    CHECK_EQ(r.size(), size_t{1});
    if (!r.empty())
        CHECK_EQ(r[0], row_of(m.rig, 0xFFFFF0, 16));
    CHECK(a.out.find("000000:") == std::string::npos);
}

TEST(a_dump_of_the_last_byte_alone_ffffff_ffffff_and_dot_goes_on_from_000000)
{
    using namespace dumps;
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    REQUIRE(m.until(boot::MONITOR));
    const Answer a = typed(m.rig, "FFFFFF.FFFFFF");
    CHECK(a.prompt);
    std::vector<std::string> r = rows(a.out);
    CHECK_EQ(r.size(), size_t{1});
    if (!r.empty())
        CHECK_EQ(r[0], row_of(m.rig, 0xFFFFFF, 1)); // its text under a full row's
    CHECK(a.out.find("000000:") == std::string::npos);
    // '.' on from the last address: the dump's address wrapped to 000000 (oo-2's hw/bios.md, decision 41).
    const Answer b = typed(m.rig, ".000F");
    CHECK(b.prompt);
    r = rows(b.out);
    CHECK_EQ(r.size(), size_t{1});
    if (!r.empty())
        CHECK_EQ(r[0], row_of(m.rig, 0x000000, 16));
}

TEST(a_dump_in_the_middle_of_memory_prints_its_rows_1000_101f)
{
    using namespace dumps;
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    REQUIRE(m.until(boot::MONITOR));
    const Answer a = typed(m.rig, "1000.101F");
    CHECK(a.prompt);
    const std::vector<std::string> r = rows(a.out);
    CHECK_EQ(r.size(), size_t{2});
    if (r.size() == 2)
    {
        CHECK_EQ(r[0], row_of(m.rig, 0x001000, 16));
        CHECK_EQ(r[1], row_of(m.rig, 0x001010, 16));
    }
}

// ==== BIOS 0.15: the video card's firmware 1.1, bitmap 256's WIDE ===================================================

TEST(the_kits_video_card_reports_firmware_1_1_wide256_and_bank)
{
    // oo-2's hw/bios.md, decision 45, and hw/design.md, "The card's firmware versions": the kit's dpvideo line is
    // fw=1.1, so the CPU reads DP_FWVER 1.1 and DP_FEATURES's byte 2 with WIDE256 and BANK at the card's block, $F89000.
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    REQUIRE(m.until(boot::MONITOR));
    constexpr uint32_t VIDEO = 0xF89000;
    CHECK_EQ(m.rig.peek_cpu(VIDEO + 0x7F), DpVideo::ID);
    CHECK_EQ(m.rig.peek_cpu(VIDEO + dp::FWVER), 1);
    CHECK_EQ(m.rig.peek_cpu(VIDEO + dp::FWVER + 1), 1);
    const uint8_t both = DpVideo::F_WIDE256 | DpVideo::F_BANK;
    CHECK_EQ(m.rig.peek_cpu(VIDEO + dp::FEATURES + 2) & both, both);
}

int main()
{
    return run_all();
}
