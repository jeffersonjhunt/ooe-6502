/**
 * @file test_oo2_irq.cpp
 * @brief The test API's raised IRQs (0.11.0): spurious_irq() and module_irq() on the OO-2, seen by a program.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * OODOS S2's proposal P12 (the owner, 2026-12-04): a test raises one IRQ on the OO-2 with no card answering the
 * north bridge's poll, or as a given module's, instead of mapping a device of its own. A few hand-written 65816
 * bytes in RAM on the kit's machine with `bootsel` (as test_oo2_faults runs its own): native mode, then a loop that
 * waits for a flag the test sets before CLI. The vector table at IVBASE's reset value, $00FF80, jumps entry 15 (the
 * spurious one) to a handler counting at $003000 and module 7's (the SD card's) to one counting at $003001; each
 * returns. Each case checks the counts after the call: one IRQ taken once, at its entry, then gone; held while
 * the I flag is set; refused while one is held, and on a machine with no OO-2 north bridge.
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "oo2_bridge.h"
#include "ooe/test_api.h"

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
    ScratchDir scratch("test_oo2_irq");

    constexpr uint32_t NB = 0xF8D000;
    constexpr uint8_t SD_MODULE = 0x7;
    constexpr uint32_t SPURIOUS = 0x003000; // the spurious handler's count
    constexpr uint32_t SD_COUNT = 0x003001; // module 7's handler's
    constexpr uint32_t GO = 0x003002;       // the flag: CLI once it isn't 0

    /// The kit's machine with `bootsel` (bank 0 RAM from reset), written to the scratch directory, its flash image
    /// the kit's by its full path. @return the file's path
    std::string bootsel_machine()
    {
        std::ifstream in(KIT + "/oo-2.machine");
        std::stringstream ss;
        ss << in.rdbuf();
        std::string text = ss.str();
        const auto replace = [&text](const std::string &a, const std::string &b) {
            const size_t at = text.find(a);
            if (at != std::string::npos)
                text.replace(at, a.size(), b);
            return at != std::string::npos;
        };
        if (!replace("name=flash  bios.rom", "name=flash  " + KIT + "/bios.rom") ||
            !replace("northbridge  oo2  rng_chip=locked", "northbridge  oo2  bootsel  rng_chip=locked"))
            std::printf("  the kit's machine file isn't as this suite expects\n");
        const std::string path = scratch.file("oo2-bootsel.machine");
        std::ofstream(path) << text;
        return path;
    }

    // The program, at $002000 (the reset vector's), and its handlers.
    const std::vector<uint8_t> MAIN = {
        0x18, 0xFB,       // $2000  clc; xce          native (M and X 8 bits, I set, DBR 0)
        0xAD, 0x02, 0x30, // $2002  lda $3002         GO
        0xF0, 0xFB,       // $2005  beq $2002
        0x58,             // $2007  cli
        0x80, 0xFE,       // $2008  bra $2008
    };
    constexpr uint16_t ON_SPURIOUS = 0x2100, ON_SD = 0x2110;
    constexpr uint32_t GO_LOOP = 0x002002, LOOP = 0x002008; // MAIN's two loops: GO's (I set), and past CLI
    const std::vector<uint8_t> COUNT_SPURIOUS = {0xEE, 0x00, 0x30, 0x40}; // inc $3000; rti
    const std::vector<uint8_t> COUNT_SD = {0xEE, 0x01, 0x30, 0x40};       // inc $3001; rti

    /// A JML to bank 0's `to`: a vector table entry.
    std::vector<uint8_t> jml(uint16_t to)
    {
        return {0x5C, static_cast<uint8_t>(to), static_cast<uint8_t>(to >> 8), 0x00};
    }

    /// The bootsel machine with the program in RAM, reset and running toward its loop.
    struct Program
    {
        Rig rig;
        bool ok{false};

        Program()
        {
            ok = rig.load(bootsel_machine());
            if (!ok)
            {
                std::printf("  %s\n", rig.error().c_str());
                return;
            }
            rig.write_physical(0x002000, MAIN);
            rig.write_physical(ON_SPURIOUS, COUNT_SPURIOUS);
            rig.write_physical(ON_SD, COUNT_SD);
            const uint32_t table = Oo2Bridge::IVBASE_RESET;
            rig.write_physical(table + Oo2Bridge::IV_SPURIOUS * Oo2Bridge::IV_ENTRY, jml(ON_SPURIOUS));
            rig.write_physical(table + SD_MODULE * Oo2Bridge::IV_ENTRY, jml(ON_SD));
            rig.write_physical(0x00FFFC, {0x00, 0x20});
            rig.write_physical(SPURIOUS, {0, 0, 0});
            rig.session().start();
            ok = rig.break_at_long(GO_LOOP, ms(10)); // in its GO loop, I set
        }
        uint8_t spurious() const { return rig.peek_physical(SPURIOUS); }
        uint8_t sd() const { return rig.peek_physical(SD_COUNT); }
        /// The flag set: the program clears I.
        void go() { rig.poke_physical(GO, 1); }
        /// Run until the CPU is back at `pc` with `when` holding (the IRQ taken and the handler returned, say).
        bool at(uint32_t pc, const std::function<bool()> &when = [] { return true; })
        {
            return rig.break_at_long(pc, ms(10), [&](const Rig &) { return when(); });
        }
        /// The loop at `pc` round `n` more times: each pass a point where an IRQ that is held would be taken. A wait
        /// for nothing (no second IRQ, none while I is set), bounded by the program's passes, not by a time.
        bool passes(uint32_t pc, int n = 3)
        {
            for (int i = 0; i < n; ++i)
            {
                rig.session().run(1);
                if (!rig.break_at_long(pc, ms(1)))
                    return false;
            }
            return true;
        }
        uint8_t irqwho() const { return rig.peek_cpu(NB + Oo2Bridge::IRQWHO); }
    };
} // namespace

TEST(a_spurious_irq_is_taken_once_at_entry_15)
{
    Program p;
    REQUIRE(p.ok);
    p.go();
    REQUIRE(p.at(LOOP)); // in the loop, I clear
    CHECK_EQ(p.spurious(), 0);
    CHECK(!p.rig.irq_held());

    REQUIRE(p.rig.spurious_irq());
    CHECK(p.rig.irq_held());
    CHECK_EQ(p.irqwho(), Oo2Bridge::IRQWHO_NONE | Oo2Bridge::IV_SPURIOUS); // no card in the poll
    REQUIRE(p.at(LOOP, [&] { return p.spurious() != 0; })); // taken, and back in the loop
    CHECK_EQ(p.spurious(), 1);
    CHECK_EQ(p.sd(), 0);
    CHECK(!p.rig.irq_held());
    REQUIRE(p.passes(LOOP));
    CHECK_EQ(p.spurious(), 1); // one-shot: gone once taken
    CHECK(!p.rig.stopped());
    CHECK_EQ(p.rig.regs816().pbr, 0); // back in the loop
    CHECK(p.rig.regs816().pc >= 0x2008 && p.rig.regs816().pc <= 0x2009);

    // And again: a second call once the first is gone.
    REQUIRE(p.rig.spurious_irq());
    REQUIRE(p.at(LOOP, [&] { return p.spurious() != 1; }));
    CHECK_EQ(p.spurious(), 2);
}

TEST(a_raised_irq_is_held_while_i_is_set_and_taken_at_cli)
{
    Program p;
    REQUIRE(p.ok);
    REQUIRE(p.rig.spurious_irq());
    REQUIRE(p.passes(GO_LOOP)); // the program waits for GO, I set
    CHECK_EQ(p.spurious(), 0);
    CHECK(p.rig.irq_held());
    CHECK(!p.rig.spurious_irq()); // one at a time
    CHECK(p.rig.error().find("still held") != std::string::npos);
    CHECK(!p.rig.module_irq(SD_MODULE));

    p.go();
    REQUIRE(p.at(LOOP, [&] { return p.spurious() != 0; })); // taken at CLI
    CHECK_EQ(p.spurious(), 1);
    CHECK(!p.rig.irq_held());
}

TEST(a_modules_irq_is_vectored_to_its_entry_once)
{
    Program p;
    REQUIRE(p.ok);
    REQUIRE(p.rig.module_irq(SD_MODULE));
    CHECK(p.rig.irq_held());
    CHECK_EQ(p.irqwho(), SD_MODULE); // the poll sees it
    CHECK_EQ(p.rig.peek_cpu(NB + Oo2Bridge::IRQL), static_cast<uint8_t>(~(1u << SD_MODULE)));
    p.go();
    REQUIRE(p.at(LOOP, [&] { return p.sd() != 0 || p.spurious() != 0; }));
    CHECK_EQ(p.sd(), 1);
    CHECK_EQ(p.spurious(), 0);
    CHECK(!p.rig.irq_held());
    CHECK_EQ(p.irqwho(), Oo2Bridge::IRQWHO_NONE | Oo2Bridge::IV_SPURIOUS);
    REQUIRE(p.passes(LOOP));
    CHECK_EQ(p.sd(), 1); // the card itself never asked

    // The refusals: ID $F's entry is the spurious one, and a module needs a card with its IRQ wired.
    CHECK(!p.rig.module_irq(0xF));
    CHECK(!p.rig.module_irq(0x0)); // no card in module 0
    CHECK(p.rig.error().find("no card in module $0") != std::string::npos);
    CHECK(!p.rig.irq_held());
}

TEST(a_reset_drops_a_raised_irq)
{
    Program p;
    REQUIRE(p.ok);
    REQUIRE(p.rig.spurious_irq());
    REQUIRE(p.passes(GO_LOOP));
    CHECK(p.rig.irq_held());
    p.rig.session().start(); // START, taken by the next run: a reset through the bridge
    p.go();                  // the program runs again from reset, and clears I at once
    REQUIRE(p.at(LOOP));     // past CLI: a held IRQ would be taken in the loop's next passes
    REQUIRE(p.passes(LOOP));
    CHECK(!p.rig.irq_held());
    CHECK_EQ(p.spurious(), 0);
}

TEST(the_calls_are_refused_without_an_oo2_north_bridge)
{
    Rig none;
    CHECK(!none.spurious_irq());
    CHECK(none.error() == "no machine loaded");
    CHECK(!none.module_irq(SD_MODULE));
    CHECK(!none.irq_held());

    Rig rig; // a 65816 machine, not an OO-2
    REQUIRE(rig.load(EMU_W65C816_PROOF));
    CHECK(!rig.spurious_irq());
    CHECK(rig.error() == "spurious_irq: no OO-2 north bridge");
    CHECK(!rig.module_irq(SD_MODULE));
    CHECK(rig.error() == "module_irq: no OO-2 north bridge");
    CHECK(!rig.irq_held());
}

int main()
{
    std::printf("the test API %s\n", ooe::test_api::version_string().c_str());
    return run_all();
}
