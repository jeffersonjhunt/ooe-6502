/**
 * @file test_oo2_kit_08.cpp
 * @brief The OO-2's kit oo2/0.8: BIOS 0.8's BIOS_MONITOR and BIOS_APPLE after a booted system took bank 0; BIOS
 *        0.7's cases on it.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.8 is oo-2's machine file (as oo2/0.7's) and ROM BIOS 0.8, as oo-2's tools/make_kit.py wrote them (its
 * MANIFEST, held by tools/check_kit.py). BIOS 0.8 makes the two frozen entries a booted system leaves by safe once it
 * has taken bank 0 (oo-2's hw/bios.md, "Leaving to the ROM"): BIOS_MONITOR copies the system area's image again
 * ($00F800-$00FFFF: the BIOS's direct page, its handlers, its stack, the IRQ table), sets IVBASE back, turns off every
 * interrupt source the BIOS doesn't serve, arms COM1's and the USB keyboard's, and makes the screen again before the
 * monitor; BIOS_APPLE looks for its image with no RAM of the BIOS's first, so a refusal (said on COM1) leaves the
 * caller's bank 0 alone, and with an image there does the same as BIOS_MONITOR before the launcher.
 *
 * Each case boots a FAT card made here whose BOOT.BIN (TAKE, a few dozen hand-assembled 65816 bytes) does what an OS
 * taking the machine does, as badly as it can: interrupts off, its own stack under the boot record, every byte of the
 * system area overwritten with garbage (the vectors and the IRQ table among them), IVBASE pointed into that garbage,
 * the bridge's millisecond tick interrupting (a level the BIOS's table would never clear), COM1's and the USB card's
 * interrupts off, the video card's display off and its scroll moved, and D its own. Then, with SEP #$30 as the
 * entries ask:
 *   1. BIOS_MONITOR: the monitor comes up, answers a deposit typed on COM1 and one typed on the USB keyboard (whose
 *      answer shows on the screen), with the system area's code, vectors and IVBASE the BIOS's again;
 *   2. BIOS_APPLE with no image (the kit's pages 4-5 erased): carry set, said on COM1, the garbage and IVBASE as the
 *      caller left them; then BIOS_MONITOR as in 1;
 *   3. BIOS_APPLE with an image there: a stand-in of the test's own, never Apple's bytes (an image of $FF but for the
 *      IIe's identification byte, which the launcher checks, and a few 6502 bytes at its reset vector that write a
 *      mark into the IIe's memory): the mode entered and the stand-in run.
 *
 * test_oo2_kit_07's cases (and through it 06's and 05's) run here on oo2/0.8 with its banner and version;
 * test_oo2_kit_08_carried runs test_oo2_kit_04's. test_oo2_kit_09 runs them all on oo2/0.9, its EMU_OO2_BANNER and
 * EMU_OO2_MINOR the later BIOS's.
 */

#ifndef EMU_OO2_BANNER
#define EMU_OO2_BANNER "OO-2 BIOS 0.8"
#endif
#ifndef EMU_OO2_MINOR
#define EMU_OO2_MINOR 8
#endif
#include "test_oo2_kit_07.cpp"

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
            m.rig.run_for(ms(20)); // a vertical blank since the last write
            const bool screen = m.rig.screen_text().find("\n001000: 5A A5") != std::string::npos;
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
    rig.run_for(ms(100));
    CHECK(rig.regs816().e);                       // the IIe's 65C02: emulation mode
    CHECK_EQ(rig.peek_physical(0x000300), 0xA5); // the stand-in ran (bank 0 was cleared before the /RESET)
}
