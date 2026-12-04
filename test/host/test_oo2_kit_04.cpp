/**
 * @file test_oo2_kit_04.cpp
 * @brief The OO-2's kit oo2/0.4: its ROM BIOS 0.4 with the sound card fitted (the splash's sound, the bell, BEEP, STOP).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.4 is oo-2's machine file, now with its sound card (`dpsound`), and ROM BIOS 0.4, as oo-2's tools/make_kit.py
 * wrote them (its MANIFEST, held by tools/check_kit.py). Beside 0.2's splash it adds oo-2's hw/design.md, "The
 * splash's sound", and the ROM's side of "The beep, the bell and the built-in sounds". Each case boots the kit on the
 * test API's Rig:
 *
 * - the splash's sound: the boot sound's object loaded from flash pages 9-10 under a handle (BOOT_LOAD), started at
 *   the vertical blank the splash's frame 0 begins at (BOOTSOUND), heard in its first half second and quiet from
 *   about 2.7 s, the banner and the monitor working behind it, and its handle freed when the splash ends;
 * - Break (the USB keyboard's Pause) stops it;
 * - with the sound card taken out of the machine file: the splash silent, and the boot carrying on;
 * - BEL through the jump table's BIOS_PUTC rings the card's bell; with no card it does nothing;
 * - the jump table's BEEP ($FF0024) and STOP ($FF0028): a beep heard, then stopped; carry set with no card.
 *
 * The diagnostics' stage 10 is test_oo2_diag's (on oo2/0.6 since BIOS 0.6, which retired the 0.4 and 0.5 kits' diagnostic
 * suites). test_oo2_kit_05_carried and test_oo2_kit_06_carried run these cases on oo2/0.5 and oo2/0.6, each with its
 * EMU_OO2_BANNER the later banner.
 */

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
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string KIT = EMU_OO2_KIT;
#ifndef EMU_OO2_BANNER
#define EMU_OO2_BANNER "OO-2 BIOS 0.4"
#endif
    const std::string BANNER = "\r\n" EMU_OO2_BANNER "\r\n"; // the BIOS's banner, on a line of its own
    const std::string READY = "? for its commands\r\n*"; // the monitor's first prompt
    ScratchDir scratch("test_oo2_kit_04");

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
    rig.run_for(ms(50));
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
    rig.run_for(ms(20));
    drop_audio(rig);
    CHECK(loudest_for(rig, 300) < 0.01f); // in the bikes' loudest stretch, had it gone on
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
    loudest_for(rig, 3000); // the splash's sound over
    CHECK(loudest_for(rig, 200) < 0.01f);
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
    loudest_for(rig, 3000);
    CHECK(loudest_for(rig, 200) < 0.01f);
    // BEEP, A = 200: 2 s at 800 Hz; carry clear.
    rig.poke_physical(RESULT, 0xFF);
    REQUIRE(!call(rig, 0x2000, jsl_then_p(200, BIOS_BEEP)).empty());
    CHECK_EQ(rig.peek_physical(RESULT) & 1, 0);
    CHECK(loudest_for(rig, 200) > 0.05f);
    // STOP: quiet at once, long before the beep's 2 s; carry clear.
    rig.poke_physical(RESULT, 0xFF);
    REQUIRE(!call(rig, 0x2000, jsl_then_p(0, BIOS_STOP)).empty());
    CHECK_EQ(rig.peek_physical(RESULT) & 1, 0);
    rig.run_for(ms(20));
    drop_audio(rig);
    CHECK(loudest_for(rig, 300) < 0.01f);
}

int main()
{
    return run_all();
}
