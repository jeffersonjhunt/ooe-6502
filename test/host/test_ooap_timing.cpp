/**
 * @file test_ooap_timing.cpp
 * @brief The OO-AP's model in time (ooap.h): BUSY in the card's own microcycles, and the machine file's `ooap` line:
 *        its `hz=`, and the OO-AP switch that fits it (off by default: the owner's answer 9, ooap's plan APE6).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The microcycles are ooap's docs/spec.md's table (section 7), what the model is asked to keep until the microcode
 * measures them.
 */

#include "ooap_vectors.h"
#include "scratch.h"

#include "ooe/test_api.h"

using namespace ooapvec;

namespace
{
    constexpr uint8_t FADD = 0x08, FMUL = 0x0A, FDIV = 0x0B;

    /// `cmd` written at a card's clock edge: the tick its BUSY clears is the edge `cycles` on, and not before.
    void busy_for(Ooap &c, const timebase::ClockDomain &clock, uint8_t cmd, unsigned cycles)
    {
        const timebase::Cycles from = clock.cycles_at(c.now()) + 1;
        c.advance_to(clock.time_of(from));
        c.write(Ooap::CMD, cmd);
        CHECK(c.peek(Ooap::STATUS) & Ooap::ST_BUSY);
        const timebase::Tick end = clock.time_of(from + cycles);
        CHECK(c.next_event() == end);
        c.advance_to(end - 1);
        CHECK(c.peek(Ooap::STATUS) & Ooap::ST_BUSY);
        c.advance_to(end);
        CHECK_EQ(c.peek(Ooap::STATUS) & (Ooap::ST_BUSY | Ooap::ST_DONE | Ooap::ST_IRQ), Ooap::ST_DONE | Ooap::ST_IRQ);
        c.write(Ooap::CONTROL, Ooap::CT_RUN | Ooap::CT_IACK);
    }
} // namespace

TEST(a_command_is_busy_for_its_microcycles_at_either_clock)
{
    for (const uint64_t hz : {uint64_t{25'000'000}, uint64_t{6'000'000}})
    {
        const auto clock = *timebase::ClockDomain::rational({hz, 1});
        Ooap c(clock);
        REQUIRE(up(c));
        busy_for(c, clock, FLD, 12);
        busy_for(c, clock, FADD, 8); // the spec's section 7: FADD and FMUL 8, the one-cycle multiplier
        busy_for(c, clock, FMUL, 8);
        busy_for(c, clock, FDIV, 45);
        busy_for(c, clock, FSQRT, 80);
    }
}

TEST(a_result_shows_when_busy_clears)
{
    Card c;
    c.write(Ooap::FMT, ooap::INT8);
    c.write(Ooap::OPBUF, 5);
    c.command(FLD); // R0
    c.write(Ooap::OPBUF, 0);
    c.write(Ooap::CMD, FST);
    c.write(Ooap::CMD, FDIV); // BUSY: ignored
    CHECK_EQ(c.peek(Ooap::OPBUF), 0);
    c.advance_to(c.next_event());
    CHECK_EQ(c.peek(Ooap::OPBUF), 5);
    CHECK_EQ(c.peek(Ooap::ERRCODE), 0);
}

TEST(run_clear_halts_a_command_and_step_moves_it)
{
    Card c;
    c.write(Ooap::CONTROL, 0);
    CHECK(c.peek(Ooap::STATUS) & Ooap::ST_HALTED);
    c.write(Ooap::CMD, FADD);
    CHECK(c.next_event() == Device::NO_EVENT); // halted: nothing scheduled that could finish it
    CHECK(c.peek(Ooap::STATUS) & Ooap::ST_BUSY);
    for (unsigned i = 0; i < 7; ++i) // FADD's 8 microcycles, all but the last
        c.write(Ooap::CONTROL, Ooap::CT_STEP);
    CHECK(c.peek(Ooap::STATUS) & Ooap::ST_BUSY);
    c.write(Ooap::CONTROL, Ooap::CT_STEP);
    CHECK_EQ(c.peek(Ooap::STATUS) & (Ooap::ST_BUSY | Ooap::ST_DONE), Ooap::ST_DONE);

    c.write(Ooap::CMD, FADD);
    c.write(Ooap::CONTROL, Ooap::CT_RUN);
    c.advance_to(c.next_event());
    CHECK_EQ(c.peek(Ooap::STATUS) & (Ooap::ST_BUSY | Ooap::ST_DONE), Ooap::ST_DONE);
}

TEST(the_machine_files_line)
{
    ScratchDir scratch("ooap_timing");
    const auto load = [&scratch](const std::string &options, ooe::test_api::Rig &rig, bool ooap = true) {
        const std::string path = scratch.file("ooap.machine");
        std::ofstream(path) << "cpu w65c816s\nnorthbridge oo2\nclock master hz=6300000000/22\nclock osc ticks=20\n"
                               "clock cpu ticks=28\nclock apple ticks=280 long=320/65\nclock disk2 ticks=140\nram 000000-00FFFF name=ram0\n"
                               "flash 000000-1FFFFF space=rom name=flash -\nserial 6000-607F space=io name=serial irq drq\n"
                               "ooap 5000-5FFF space=io name=ooap irq drq " + options + "\n";
        rig.set_ooap(ooap);
        return rig.load(path);
    };
    for (const auto &[options, hz] : {std::pair<const char *, uint64_t>{"", 25'000'000}, {"engine=hle hz=6000000", 6'000'000}})
    {
        ooe::test_api::Rig rig;
        const bool ok = load(options, rig);
        if (!ok)
            std::printf("  %s\n", rig.error().c_str());
        REQUIRE(ok);
        DpCard *card = rig.dp_card(5);
        REQUIRE(card != nullptr);
        Ooap *ap = dynamic_cast<Ooap *>(card);
        REQUIRE(ap != nullptr);
        REQUIRE(up(*ap));
        busy_for(*ap, *timebase::ClockDomain::rational({hz, 1}), FADD, 8);
    }
    for (const char *bad : {"engine=rtl", "hz=0", "hz=fast", "hz=999999999"})
        for (const bool ooap : {true, false}) // a wrong line is refused with the switch off too
        {
            ooe::test_api::Rig rig;
            CHECK(!load(bad, rig, ooap));
            CHECK(rig.error().find("ooap: ") != std::string::npos);
        }
}

TEST(with_the_switch_off_the_line_leaves_module_5_empty)
{
    ScratchDir scratch("ooap_switch");
    const std::string path = scratch.file("ooap.machine");
    std::ofstream(path) << "cpu w65c816s\nnorthbridge oo2\nclock master hz=6300000000/22\nclock osc ticks=20\n"
                           "clock cpu ticks=28\nclock apple ticks=280 long=320/65\nclock disk2 ticks=140\n"
                           "ram 000000-00FFFF name=ram0\nflash 000000-1FFFFF space=rom name=flash -\n"
                           "serial 6000-607F space=io name=serial irq drq\n"
                           "ooap 5000-5FFF space=io name=ooap irq drq engine=hle hz=25000000\n";
    ooe::test_api::Rig rig; // the switch as it comes: off
    CHECK(!rig.ooap());
    if (!rig.load(path))
        std::printf("  %s\n", rig.error().c_str());
    REQUIRE(rig.loaded());
    CHECK(rig.dp_card(5) == nullptr);
    CHECK(rig.session().machine().find<Ooap>() == nullptr);
    CHECK(rig.session().machine().find("ooap") == nullptr);
    CHECK_EQ(rig.peek_cpu(0xF8507F), 0xFF); // the ID byte's place: nothing answers
    REQUIRE(rig.power_cycle());
    CHECK(rig.dp_card(5) == nullptr);

    rig.set_ooap(true); // the next load fits it; a power cycle keeps the switch it was loaded with
    REQUIRE(rig.load(path));
    REQUIRE(rig.dp_card(5) != nullptr);
    CHECK_EQ(rig.peek_cpu(0xF8507F), 0x51);
    rig.set_ooap(false);
    REQUIRE(rig.power_cycle());
    CHECK(rig.dp_card(5) != nullptr);
}

int main() { return ooe::test::run_all(); }
