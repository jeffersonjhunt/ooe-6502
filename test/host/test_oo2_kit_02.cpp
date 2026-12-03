/**
 * @file test_oo2_kit_02.cpp
 * @brief The OO-2's kit oo2/0.2: its ROM BIOS's boot splash and flash update (oo-2's roadmap C6, stage R2a).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.2 is oo-2's machine file and ROM BIOS 0.2, as oo-2's tools/make_kit.py wrote them (its MANIFEST, held by
 * tools/check_kit.py). Beside 0.1's boot (test_oo2_kit, against oo2/0.1) it adds oo-2's hw/bios.md's splash and flash
 * update. Each case boots the kit on the test API's Rig:
 *
 * - the boot splash: its image from flash page 8 in a handle the ROM names in SPLASHSRC, SPLASH on after the boot,
 *   the banner and the monitor working behind it; then over by itself after its 300 frames, and its handle freed;
 * - the monitor's W: a RAM range written into a free page, then read back through a slot;
 * - W of the BIOS's pages: asked twice, and nothing written at a no; and page 0 alone refused.
 */

#include "harness.h"
#include "test_support.h"

#include "ooe/test_api.h"

#include <algorithm>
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

    /// Pages 0-3 of the kit's own image, its banner's "0.2" made "0.9": what a BIOS update would bring. `title`: the
    /// banner's offset in page 0. Empty if the kit's image can't be read or has no banner.
    std::vector<uint8_t> new_bios(uint32_t &title)
    {
        std::ifstream f(KIT + "/bios.rom", std::ios::binary);
        std::vector<uint8_t> rom{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
        const std::string banner = "OO-2 BIOS 0.2";
        if (rom.size() != 0x200000)
            return {};
        rom.resize(0x40000);
        const auto at = std::search(rom.begin(), rom.begin() + 0x10000, banner.begin(), banner.end());
        if (at == rom.begin() + 0x10000)
            return {};
        title = static_cast<uint32_t>(at - rom.begin());
        *(at + 12) = '9';
        return rom;
    }
} // namespace

TEST(the_splash_plays_behind_the_boot_and_ends_by_itself)
{
    Rig rig;
    REQUIRE(boot(rig));
    CHECK(has(rig.take_output(), "\r\nOO-2 BIOS 0.2\r\n"));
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
    rig.run_for(ms(50));
    CHECK(video->handle(h) == nullptr);
    // The layers again: the console's text, and the monitor still answering.
    rig.type("1000\r");
    CHECK(has(answer(rig), "001000: 5A"));
    rig.run_for(ms(20));
    CHECK(has(rig.screen_text(), "OO-2 BIOS 0.2"));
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
    rig.type("W 20000 2000 90000\r");
    REQUIRE(rig.wait_for("(Y/N) ", ms(2000)));
    CHECK(has(rig.take_output(), "erase and write 090000-091FFF from RAM 020000"));
    rig.type("Y");
    CHECK(has(answer(rig), "flash: written and verified"));
    // The writer put slot 2 and the flash's writes back as it found them.
    CHECK_EQ(rig.peek_cpu(ROMPG2), 3);
    CHECK_EQ(rig.peek_cpu(ROMCTL), 0);
    // Page 9 through slot 2, which the monitor points at it.
    rig.type("F8D00C: 09\r");
    answer(rig);
    REQUIRE(rig.peek_cpu(ROMPG2) == 9);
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
    CHECK_EQ(rig.peek_cpu(0xFF0000 + title + 12), '2');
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
    CHECK(has(rig.take_output(), "\r\nOO-2 BIOS 0.9\r\n"));
    CHECK_EQ(rig.peek_cpu(0xFF0000 + title + 12), '9');
    CHECK_EQ(rig.peek_cpu(ROMCTL), 0);
}

int main()
{
    return run_all();
}
