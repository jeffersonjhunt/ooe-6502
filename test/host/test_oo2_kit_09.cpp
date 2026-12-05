/**
 * @file test_oo2_kit_09.cpp
 * @brief The OO-2's kit oo2/0.9: BIOS 0.9's IRQ handlers keep Y at 16 bits; BIOS 0.8's cases on it.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.9 is oo-2's machine file (as oo2/0.8's) and ROM BIOS 0.9, as oo-2's tools/make_kit.py wrote them (its
 * MANIFEST, held by tools/check_kit.py). BIOS 0.9 fixes the ROM's vectored IRQ handlers, COM1's (module 6) and the
 * USB card's (module B) (oo-2's hw/bios.md, decision 32): up to BIOS 0.8 their entry saved A and X at 16 bits and D,
 * then went to 8-bit registers, which clears Y's high byte, and never saved Y. An MVN interrupted between bytes resumes
 * from A, X and Y, Y its destination, so a key or a COM1 byte in the middle of a copy sent the rest of it to the wrong
 * page. Only code running under the ROM's handlers (the monitor and what it runs) met it; OODOS 2.x installs its own.
 *
 * Each case boots the kit with no SD card to the monitor, puts a few hand-assembled 65816 bytes of its own in bank $01
 * by the test API, and runs them by the monitor's R, as a user would:
 *   - COPY: CLI, 16-bit registers, then one MVN of 32 KB from $02:1000 to $03:8000, then a flag. The copy is
 *     interrupted part way by a byte arriving on COM1, or by a key on the USB keyboard: the real devices, which the
 *     ROM's handlers serve. The case sees the CPU in a handler (bank 0) while the copy is unfinished, then checks the
 *     whole of bank $03: the copy's 32 KB the source's, every other byte the zero it was. Both fail on oo2/0.8 (the
 *     copy's rest lands at $03:00xx).
 *   - HOLD: CLI, 16-bit registers with A $9ABC, X $5678 and Y $1234, then a loop. An IRQ raised as module 6's, then
 *     as module B's (the test API's module_irq(), 0.11.0) enters each handler, and back in the loop A, X, Y, D, the
 *     data bank and the widths are as they were. Fails on oo2/0.8 (Y $0034).
 *
 * test_oo2_kit_08's cases (and through it 07's, 06's and 05's) run here on oo2/0.9 with its banner and version;
 * test_oo2_kit_09_carried runs test_oo2_kit_04's. test_oo2_kit_10 and test_oo2_kit_11 run them all on oo2/0.10 and
 * oo2/0.11, their EMU_OO2_BANNER and EMU_OO2_MINOR the later BIOS's.
 */

#ifndef EMU_OO2_BANNER
#define EMU_OO2_BANNER "OO-2 BIOS 0.9"
#endif
#ifndef EMU_OO2_MINOR
#define EMU_OO2_MINOR 9
#endif
#include "test_oo2_kit_08.cpp"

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
            p.m.rig.run(2000); // a few hundred bytes copied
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
