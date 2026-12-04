/**
 * @file test_oo2_kit_07.cpp
 * @brief The OO-2's kit oo2/0.7: its ROM BIOS 0.7's OS boot (BOOT.BIN and the boot record); BIOS 0.6's cases on it.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.7 is oo-2's machine file (as oo2/0.6's) and ROM BIOS 0.7, as oo-2's tools/make_kit.py wrote them (its
 * MANIFEST, held by tools/check_kit.py). BIOS 0.7 adds the OS boot that OODOS 2.x's decision D7 asked for (oo-2's
 * hw/bios.md, "The OS boot"): after the banner and the card table it finds BOOT.BIN in the SD card's FAT root (the
 * card's LIST), mounts it as unit 1, offers a key for the monitor while the splash plays, reads it into $010000 by
 * DMA, builds the boot record at $00F000, and calls it by JSL in native mode, A, X and Y 16 bits, A and Y the record's
 * 24-bit address. Each way it can't says why, and the monitor follows; the monitor's S does the same on demand.
 *
 * The cases make their card here (sd_images.h's fat_card) with a BOOT.BIN of a few dozen hand-assembled 65816 bytes
 * (PROBE, below): it pushes what the call handed it, prints those bytes on COM1 through BIOS_PUTHEX, then the
 * record, every byte of its length word's count, read through the pointer it was given, then leaves by BIOS_MONITOR.
 * The test reads the record back from that output and checks it against the machine: its version, the BIOS's,
 * the RAM, the boot device, BOOT.BIN's place and length, the Console card's switches, and the card table, each card's
 * module and ID byte as the bus answers them and each protocol card's class, firmware and memory as its registers
 * say.
 *
 * Then: a key in the window goes to the monitor and nothing is loaded; no card, a card with no FAT volume, no
 * BOOT.BIN, and one over 64 KB each say so and fall to the monitor; a BOOT.BIN of exactly 64 KB (the whole bank, one
 * DMA run of 65,536) boots with its last byte in place; S boots a card put in after the reset; and B, whose read
 * BIOS 0.7 shares with the boot, still dumps the card's LBA 0.
 *
 * test_oo2_kit_06's cases (test_oo2_kit_05's, the launcher, and NB + $03) run here on oo2/0.7, with its banner;
 * test_oo2_kit_07_carried runs test_oo2_kit_04's (the splash, its sound, the bell, BEEP and STOP). test_oo2_kit_08
 * runs them all on oo2/0.8, its EMU_OO2_BANNER and EMU_OO2_MINOR the later BIOS's.
 */

#ifndef EMU_OO2_BANNER
#define EMU_OO2_BANNER "OO-2 BIOS 0.7"
#endif
#ifndef EMU_OO2_MINOR
#define EMU_OO2_MINOR 7 // the BIOS's minor version, as BIOS_VERSION and the boot record give it
#endif
#include "test_oo2_kit_06.cpp"

#include "sd_images.h"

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
    m.rig.run_for(ms(100));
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
