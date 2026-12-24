/**
 * @file test_oo2_kit_15_carried.cpp
 * @brief The OO-2's kit oo2/0.15: what ROM BIOS 0.1, 0.2 and 0.4 added, on BIOS 0.15.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The earliest BIOSes' behaviour, each case still true of BIOS 0.15, run on the latest kit (EMU_OO2_KIT, CMake;
 * test_oo2_kit_15 has what BIOS 0.5 to 0.12 added). The earlier kits are frozen and held to their MANIFESTs by
 * tools/check_kit.py alone (the owner, 2026-12-18). Each case boots the kit on the test API's Rig:
 *
 * - BIOS 0.4, the sound card (oo-2's hw/design.md, "The splash's sound", and the ROM's side of "The beep, the bell
 *   and the built-in sounds"): the boot sound's object loaded from flash pages 9-10 under a handle (BOOT_LOAD),
 *   started at the vertical blank the splash's frame 0 begins at (BOOTSOUND), heard in its first half second and quiet
 *   from about 2.7 s, the banner and the monitor working behind it, and its handle freed when the splash ends; Break
 *   (the USB keyboard's Pause) stops it; with the sound card taken out of the machine file, the splash silent and the
 *   boot carrying on; BEL through the jump table's BIOS_PUTC rings the card's bell, and with no card does nothing; the
 *   jump table's BEEP ($FF0024) and STOP ($FF0028): a beep heard, then stopped; carry set with no card.
 * - BIOS 0.2, the splash and the flash update (oo-2's hw/bios.md): the splash's image from flash page 8 in a handle
 *   the ROM names in SPLASHSRC, over by itself and its handle freed; the monitor's W writing a RAM range into a free
 *   page, read back through a slot; W of the BIOS's pages asked twice, nothing written at a no, page 0 alone refused,
 *   and a yes twice writing a new BIOS and starting it.
 * - BIOS 0.1, the kickoff's "done" (oo-2's hw/design.md, "The order of work", item 6): the banner on COM1 and on the
 *   screen with the card table naming the machine file's cards; a monitor command typed on the USB keyboard answered
 *   on the screen; B with no card saying so; and load_kit() refusing a folder with two .machine files and no MANIFEST
 *   naming one. (B on a card is test_oo2_kit_15's, BIOS 0.7's.)
 *
 * The diagnostics' stage 10 (the sound card) is test_oo2_diag's.
 */

#ifndef EMU_OO2_BANNER
#define EMU_OO2_BANNER "OO-2 BIOS 0.15"
#endif

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "dp_sound.h"
#include "dp_video.h"
#include "flash.h"
#include "machine.h"
#include "ooe/test_api.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string KIT = EMU_OO2_KIT;
    const std::string BANNER = "\r\n" EMU_OO2_BANNER "\r\n"; // the BIOS's banner, on a line of its own
    const std::string READY = "? for its commands\r\n*"; // the monitor's first prompt
    ScratchDir scratch("test_oo2_kit_15_carried");

    constexpr uint16_t H_BOOTSND = 1;          // the BIOS's handle for the boot sound (bios.inc)
    constexpr uint32_t SPLASH = 0xF89009;      // the video card's SPLASH: bit 0 while the splash plays
    constexpr uint32_t RESULT = 0x003000;      // where the test programs leave their P
    constexpr uint8_t HID_PAUSE = 0x48;        // the USB keyboard's Pause/Break

    /// The kit's machine file with the sound card's line made a comment: the card not fitted. @return its path
    std::string no_sound_machine()
    {
        std::ifstream in(KIT + "/oo-2.machine");
        std::stringstream ss;
        ss << in.rdbuf();
        std::string text = ss.str();
        bool ok = true;
        const auto replace = [&](const std::string &a, const std::string &b) {
            const size_t at = text.find(a);
            ok = ok && at != std::string::npos;
            if (at != std::string::npos)
                text.replace(at, a.size(), b);
        };
        replace("name=flash  bios.rom", "name=flash  " + KIT + "/bios.rom");
        replace("\ndpsound ", "\n# dpsound ");
        if (!ok)
            std::printf("  the kit's machine file isn't as this suite expects\n");
        const std::string path = scratch.file("oo2-nosound.machine");
        std::ofstream(path) << text;
        return path;
    }

    DpSound *sound(Rig &rig) { return rig.session().machine().find<DpSound>(); }

    /// Run `ms` of the machine's time in steps, the session's audio taken as it comes. @return its loudest sample
    float loudest_for(Rig &rig, unsigned ms)
    {
        std::vector<float> out(2 * 48'000);
        float m = 0;
        for (unsigned t = 0; t < ms; t += 50)
        {
            rig.run_for(ooe::test::ms(std::min(50u, ms - t)));
            const size_t n = rig.session().take_audio(out.data(), 48'000);
            for (size_t i = 0; i < 2 * n; ++i)
                m = std::max(m, std::abs(out[i]));
        }
        return m;
    }

    /// The audio made so far, dropped.
    void drop_audio(Rig &rig)
    {
        std::vector<float> out(2 * 48'000);
        while (rig.session().take_audio(out.data(), 48'000) == 48'000)
        {
        }
    }

    /// Run until the sound card has nothing sounding (SoundFw::sounding()), its time brought up to now each frame
    /// to read it, at most `limit`. @return whether it is quiet
    bool quiet(Rig &rig, DpSound *snd, const Duration &limit = ms(5000))
    {
        return rig.run_until(
            [&](const Rig &) {
                drop_audio(rig); // taken as it comes, as a frontend takes it
                rig.session().machine().bus().sync();
                return !snd->firmware().sounding();
            },
            limit);
    }

    /// Bytes deposited at `addr` by the monitor, then called there (C): the program's RTL comes back to it.
    /// @return what the monitor printed, "" if its prompt didn't come back
    std::string call(Rig &rig, uint32_t addr, const std::vector<uint8_t> &code)
    {
        char line[16];
        std::snprintf(line, sizeof line, "%X:", addr);
        std::string dep = line;
        for (uint8_t b : code)
        {
            std::snprintf(line, sizeof line, " 0%02X", b); // a leading 0: "C8" alone would be the C command
            dep += line;
        }
        rig.take_output();
        rig.type(dep + "\r");
        if (!rig.wait_for("\r\n*", ms(3000)))
            return "";
        rig.take_output();
        std::snprintf(line, sizeof line, "%X C\r", addr);
        rig.type(line);
        return rig.wait_for("\r\n*", ms(3000)) ? rig.take_output() : "";
    }

    // The programs: a JSL to a jump table entry, then P stored at RESULT (bit 0 the carry), then RTL.
    constexpr uint8_t PHP = 0x08, PLA = 0x68, RTL = 0x6B, LDA_IMM = 0xA9, JSL = 0x22, STA_LONG = 0x8F;
    std::vector<uint8_t> jsl_then_p(uint8_t a, uint32_t entry)
    {
        return {LDA_IMM, a, JSL, uint8_t(entry), uint8_t(entry >> 8), uint8_t(entry >> 16),
                PHP, PLA, STA_LONG, uint8_t(RESULT), uint8_t(RESULT >> 8), uint8_t(RESULT >> 16), RTL};
    }
    constexpr uint32_t BIOS_PUTC = 0xFF0008, BIOS_BEEP = 0xFF0024, BIOS_STOP = 0xFF0028;
} // namespace

TEST(the_splash_plays_its_sound_from_the_blank_its_first_frame_begins_at)
{
    Rig rig;
    REQUIRE(rig.load_kit(KIT));
    rig.session().set_audio_rate(48'000);
    DpSound *snd = sound(rig);
    DpVideo *video = rig.session().machine().find<DpVideo>();
    REQUIRE(snd != nullptr && video != nullptr);
    // Until BOOTSOUND: the object loaded under the BIOS's handle, as the flash holds it; then the first moment it
    // plays is in the splash's frame 0.
    bool playing = false;
    for (int i = 0; i < 2000 && !playing; ++i)
    {
        rig.run_for(ms(1));
        playing = snd->firmware().boot_sound_playing();
    }
    REQUIRE(playing);
    CHECK_EQ(video->splash_frame(), 0);
    CHECK_EQ(snd->firmware().dp_kind(H_BOOTSND), SoundFw::K_BOOT);
    const auto *flash = rig.session().machine().find_as<Flash>("flash");
    REQUIRE(flash != nullptr);
    std::vector<uint8_t> head;
    for (uint32_t i = 0; i < 16; ++i)
        head.push_back(flash->Rom::peek(0x090000 + i));
    CHECK(head[0] == 'O' && head[1] == 'O' && head[2] == 'B' && head[3] == 'S');
    CHECK(snd->handle_read(H_BOOTSND, 0, 16) == head);
    drop_audio(rig);
    // Heard at once, quiet from about 2.7 s (the thunk's tail by 2.6).
    CHECK(loudest_for(rig, 500) > 0.05f);
    loudest_for(rig, 2200);
    CHECK(loudest_for(rig, 2000) < 0.01f);
    // The boot carried on behind it: the banner, and the monitor answering.
    REQUIRE(rig.wait_for(READY, ms(100)));
    const std::string out = rig.take_output();
    CHECK(out.find(BANNER) != std::string::npos);
    CHECK(out.find("sound:") == std::string::npos);
    rig.take_output();
    rig.type("1000: 5A\r");
    CHECK(rig.wait_for("\r\n*", ms(2000)));
    CHECK_EQ(rig.peek_physical(0x001000), 0x5A);
    // The splash over (5 s), the monitor frees the boot sound's handle with the image's.
    bool over = false;
    for (int i = 0; i < 30 && !over; ++i)
    {
        rig.run_for(ms(100));
        over = (rig.peek_cpu(SPLASH) & 1) == 0;
    }
    REQUIRE(over);
    CHECK(rig.run_until([&](const Rig &) { return snd->firmware().dp_kind(H_BOOTSND) == SoundFw::K_NONE; }, ms(500),
                        ms(1)));
    CHECK_EQ(snd->firmware().dp_kind(H_BOOTSND), SoundFw::K_NONE);
    CHECK(!snd->firmware().boot_sound_playing());
}

TEST(break_stops_the_splashs_sound)
{
    Rig rig;
    REQUIRE(rig.load_kit(KIT));
    rig.session().set_audio_rate(48'000);
    REQUIRE(rig.wait_for(READY, ms(3000)));
    DpSound *snd = sound(rig);
    REQUIRE(snd != nullptr);
    REQUIRE(snd->firmware().boot_sound_playing());
    rig.take_output();
    REQUIRE(rig.usb_key(HID_PAUSE, true));
    REQUIRE(rig.usb_key(HID_PAUSE, false));
    REQUIRE(rig.wait_for("Break at", ms(1000)));
    CHECK(!snd->firmware().boot_sound_playing());
    REQUIRE(quiet(rig, snd, ms(500))); // the stop taken by the card
    drop_audio(rig);
    CHECK(loudest_for(rig, 300) < 0.01f); // in the bikes' loudest stretch, had it gone on: where, not a wait
    REQUIRE(rig.wait_for("\r\n*", ms(2000)));
    rig.take_output();
    rig.type("1000: A5\r"); // the monitor again, and the sound card still answering the BIOS
    CHECK(rig.wait_for("\r\n*", ms(2000)));
    rig.poke_physical(RESULT, 0xFF);
    CHECK(!call(rig, 0x2000, jsl_then_p(5, BIOS_BEEP)).empty());
    CHECK_EQ(rig.peek_physical(RESULT) & 1, 0);
}

TEST(with_no_sound_card_the_splash_is_silent_and_the_boot_goes_on)
{
    Rig rig;
    REQUIRE(rig.load(no_sound_machine()));
    REQUIRE(sound(rig) == nullptr);
    REQUIRE(rig.wait_for(READY, ms(3000)));
    const std::string out = rig.take_output();
    CHECK(out.find(BANNER) != std::string::npos);
    CHECK(out.find("sound:") == std::string::npos); // no card is no fault
    CHECK_EQ(rig.peek_cpu(SPLASH) & 1, 1);           // the picture plays
    // BEL does nothing but the terminal's own; BEEP and STOP return carry set.
    const std::string bel = call(rig, 0x2000, jsl_then_p(0x07, BIOS_PUTC));
    CHECK(!bel.empty());
    CHECK(call(rig, 0x2000, jsl_then_p(10, BIOS_BEEP)).size() > 0);
    CHECK_EQ(rig.peek_physical(RESULT) & 1, 1);
    rig.poke_physical(RESULT, 0);
    CHECK(call(rig, 0x2000, jsl_then_p(0, BIOS_STOP)).size() > 0);
    CHECK_EQ(rig.peek_physical(RESULT) & 1, 1);
}

TEST(bel_rings_the_sound_cards_bell)
{
    Rig rig;
    REQUIRE(rig.load_kit(KIT));
    rig.session().set_audio_rate(48'000);
    REQUIRE(rig.wait_for(READY, ms(3000)));
    REQUIRE(rig.dp_card(0xA) != nullptr);
    REQUIRE(quiet(rig, sound(rig))); // the splash's sound over, nothing else playing
    drop_audio(rig);
    CHECK(loudest_for(rig, 200) < 0.01f); // and heard so: 200 ms of its output (the span heard is the subject)
    const std::string out = call(rig, 0x2000, jsl_then_p(0x07, BIOS_PUTC));
    REQUIRE(!out.empty());
    CHECK(out.find('\x07') != std::string::npos); // the terminal's bell too
    CHECK(loudest_for(rig, 100) > 0.05f);
}

TEST(beep_is_heard_and_stop_ends_it)
{
    Rig rig;
    REQUIRE(rig.load_kit(KIT));
    rig.session().set_audio_rate(48'000);
    REQUIRE(rig.wait_for(READY, ms(3000)));
    REQUIRE(quiet(rig, sound(rig))); // the splash's sound over, nothing else playing
    drop_audio(rig);
    CHECK(loudest_for(rig, 200) < 0.01f); // and heard so: 200 ms of its output (the span heard is the subject)
    // BEEP, A = 200: 2 s at 800 Hz; carry clear.
    rig.poke_physical(RESULT, 0xFF);
    REQUIRE(!call(rig, 0x2000, jsl_then_p(200, BIOS_BEEP)).empty());
    CHECK_EQ(rig.peek_physical(RESULT) & 1, 0);
    CHECK(loudest_for(rig, 200) > 0.05f);
    // STOP: quiet at once, long before the beep's 2 s; carry clear.
    rig.poke_physical(RESULT, 0xFF);
    REQUIRE(!call(rig, 0x2000, jsl_then_p(0, BIOS_STOP)).empty());
    CHECK_EQ(rig.peek_physical(RESULT) & 1, 0);
    REQUIRE(quiet(rig, sound(rig), ms(500))); // the STOP taken by the card
    drop_audio(rig);
    CHECK(loudest_for(rig, 300) < 0.01f); // the beep's next 300 ms, had it gone on: where, not a wait
}

// ==== BIOS 0.2: the splash and the flash update ======================================================================

namespace bios02
{
namespace
{
    const std::string KIT = EMU_OO2_KIT;
    const std::string READY = "? for its commands\r\n*"; // the monitor's first prompt

    constexpr uint8_t VIDEO_MODULE = 9;
    constexpr uint32_t SPLASH = 0xF89009;     // the video card's SPLASH: bit 0 while the splash plays
    constexpr uint32_t SPLASHSRC = 0xF89042;  //   and SPLASHSRC, its handle (2 bytes)
    constexpr uint32_t ROMPG2 = 0xF8D00C;     // the north bridge's page register for slot 2 ($FE0000)
    constexpr uint32_t ROMCTL = 0xF8D00D;     //   and ROMCTL (bit 0 FLWE)
    constexpr uint32_t SLOT2 = 0xFE0000;

    bool boot(Rig &rig) { return rig.load_kit(KIT) && rig.wait_for(READY, ms(3000)); }

    /// Run on until the next prompt the monitor prints, and take what came. @return the output, "" if none came
    std::string answer(Rig &rig) { return rig.wait_for("\r\n*", ms(5000)) ? rig.take_output() : ""; }

    bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

    uint16_t splash_handle(const Rig &rig)
    {
        return static_cast<uint16_t>(rig.peek_cpu(SPLASHSRC) | rig.peek_cpu(SPLASHSRC + 1) << 8);
    }

    const std::string OLD = EMU_OO2_BANNER;                   // the kit's banner,
    const std::string NEW = OLD.substr(0, OLD.size() - 1) + '9'; //   its last digit made 9: an update's
    const size_t DIGIT = OLD.size() - 1;                       // that digit's place in the banner

    /// Pages 0-3 of the kit's own image, its banner made NEW: what a BIOS update would bring. `title`: the banner's
    /// offset in page 0. Empty if the kit's image can't be read or has no banner.
    std::vector<uint8_t> new_bios(uint32_t &title)
    {
        std::ifstream f(KIT + "/bios.rom", std::ios::binary);
        std::vector<uint8_t> rom{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
        if (rom.size() != 0x200000)
            return {};
        rom.resize(0x40000);
        const auto at = std::search(rom.begin(), rom.begin() + 0x10000, OLD.begin(), OLD.end());
        if (at == rom.begin() + 0x10000)
            return {};
        title = static_cast<uint32_t>(at - rom.begin());
        *(at + static_cast<long>(DIGIT)) = '9';
        return rom;
    }
} // namespace

TEST(the_splash_plays_behind_the_boot_and_ends_by_itself)
{
    Rig rig;
    REQUIRE(boot(rig));
    CHECK(has(rig.take_output(), "\r\n" + OLD + "\r\n"));
    // Started: SPLASH on, SPLASHSRC naming a handle that holds flash page 8's image (version 3).
    CHECK_EQ(rig.peek_cpu(SPLASH) & 1, 1);
    const uint16_t h = splash_handle(rig);
    const DpCard *video = rig.dp_card(VIDEO_MODULE);
    REQUIRE(video != nullptr);
    REQUIRE(video->handle(h) != nullptr);
    const std::vector<uint8_t> head = rig.dp_read(VIDEO_MODULE, h, 0, 5);
    CHECK(head == std::vector<uint8_t>({'O', 'O', 'E', 'S', 3}));
    // The monitor answers behind it.
    rig.type("1000: 5A\r");
    CHECK(has(answer(rig), "1000: 5A"));
    CHECK_EQ(rig.peek_physical(0x001000), 0x5A);
    CHECK_EQ(rig.peek_cpu(SPLASH) & 1, 1);
    // Over by itself after its 300 frames (5 s): SPLASH reads 0, and the monitor, waiting for a key, frees the handle.
    bool over = false;
    for (int i = 0; i < 60 && !over; ++i)
    {
        rig.run_for(ms(100));
        over = (rig.peek_cpu(SPLASH) & 1) == 0;
    }
    REQUIRE(over);
    CHECK(rig.run_until([&](const Rig &) { return video->handle(h) == nullptr; }, ms(500), ms(1)));
    CHECK(video->handle(h) == nullptr);
    // The layers again: the console's text, and the monitor still answering.
    rig.type("1000\r");
    CHECK(has(answer(rig), "001000: 5A"));
    CHECK(rig.wait_for_screen(OLD, ms(100)));
}

TEST(w_writes_ram_into_a_free_page_and_it_reads_back_through_a_slot)
{
    Rig rig;
    REQUIRE(boot(rig));
    std::vector<uint8_t> data(0x2000);
    for (size_t i = 0; i < data.size(); ++i)
        data[i] = static_cast<uint8_t>(i * 7 + (i >> 8)); // every value, $FF among them
    rig.write_physical(0x020000, data);
    rig.take_output();
    const uint8_t slot2 = rig.peek_cpu(ROMPG2);
    rig.type("W 20000 2000 140000\r"); // page $14, erased in the kit
    REQUIRE(rig.wait_for("(Y/N) ", ms(2000)));
    CHECK(has(rig.take_output(), "erase and write 140000-141FFF from RAM 020000"));
    rig.type("Y");
    CHECK(has(answer(rig), "flash: written and verified"));
    // The writer put slot 2 and the flash's writes back as it found them.
    CHECK_EQ(rig.peek_cpu(ROMPG2), slot2);
    CHECK_EQ(rig.peek_cpu(ROMCTL), 0);
    // Page $14 through slot 2, which the monitor points at it.
    rig.type("F8D00C: 14\r");
    answer(rig);
    REQUIRE(rig.peek_cpu(ROMPG2) == 0x14);
    bool same = true;
    for (size_t i = 0; i < data.size() && same; ++i)
        same = rig.peek_cpu(SLOT2 + static_cast<uint32_t>(i)) == data[i];
    CHECK(same);
    CHECK_EQ(rig.peek_cpu(SLOT2 + 0x2000), 0xFF); // the next sector not touched
}

TEST(w_of_the_bios_asks_twice_and_a_no_writes_nothing)
{
    Rig rig;
    REQUIRE(boot(rig));
    uint32_t title = 0;
    const std::vector<uint8_t> bios = new_bios(title);
    REQUIRE(!bios.empty());
    rig.write_physical(0x100000, bios);
    rig.take_output();
    // Page 0 alone: refused before anything is asked.
    rig.type("W 100000 10000 0\r");
    CHECK(has(answer(rig), "flash: pages 0-3 are the BIOS"));
    // Pages 0-3: asked, and a yes asks again; a no then writes nothing.
    rig.type("W 100000 40000 0\r");
    REQUIRE(rig.wait_for("(Y/N) ", ms(2000)));
    rig.take_output();
    rig.type("Y");
    REQUIRE(rig.wait_for("Sure? (Y/N) ", ms(2000)));
    rig.type("N");
    CHECK(has(answer(rig), "flash: not written"));
    CHECK_EQ(rig.peek_cpu(0xFF0000 + title + static_cast<uint32_t>(DIGIT)), OLD.back());
    CHECK_EQ(rig.peek_cpu(ROMCTL), 0);
}

TEST(w_of_the_bios_asked_twice_writes_it_and_starts_it)
{
    // Yes twice: pages 0-3 rewritten from RAM, verified, and the new BIOS started from its reset path, its banner the
    // new one.
    Rig rig;
    REQUIRE(boot(rig));
    uint32_t title = 0;
    const std::vector<uint8_t> bios = new_bios(title);
    REQUIRE(!bios.empty());
    rig.write_physical(0x100000, bios);
    rig.take_output();
    rig.type("W 100000 40000 0\r");
    REQUIRE(rig.wait_for("(Y/N) ", ms(2000)));
    rig.type("Y");
    REQUIRE(rig.wait_for("Sure? (Y/N) ", ms(2000)));
    rig.type("Y");
    REQUIRE(rig.wait_for(READY, ms(10000)));
    CHECK(has(rig.take_output(), "\r\n" + NEW + "\r\n"));
    CHECK_EQ(rig.peek_cpu(0xFF0000 + title + static_cast<uint32_t>(DIGIT)), '9');
    CHECK_EQ(rig.peek_cpu(ROMCTL), 0);
}
} // namespace bios02

// ==== BIOS 0.1: the banner, the card table, the monitor on the USB keyboard ==========================================

namespace bios01
{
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

    bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }
} // namespace

TEST(the_bios_boots_to_its_banner_and_names_the_cards)
{
    Rig rig;
    REQUIRE(boot(rig));
    const std::string out = rig.take_output();
    CHECK(has(out, "\r\n" EMU_OO2_BANNER "\r\n"));
    // Every card of the machine file, by its module, its ID byte and its name (the CPU card's DMA controller and
    // north bridge answer their blocks too); the video card, a protocol card, with its class.
    for (const char *row : {"06  61  serial", "07  72  SD card", "08  84  DMA controller",
                            "09  93  video (protocol class 01", "0B  B2  USB", "0D  D5  north bridge", "0E  E2  console"})
        CHECK(has(out, row));
    CHECK(!has(out, "unknown"));
    // The screen: the banner on its top row, the table under it.
    CHECK(rig.wait_for_screen("0E  E2  console", ms(100))); // the table's last row on the screen
    const std::string screen = rig.screen_text();
    CHECK_EQ(screen.substr(0, screen.find('\n')), std::string(EMU_OO2_BANNER));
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
    CHECK(rig.wait_for_screen("\n001000: A5 5A", ms(100)));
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
} // namespace bios01

int main()
{
    return run_all();
}
