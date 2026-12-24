/**
 * @file test_ooap_monitor.cpp
 * @brief The OO-AP switch on the latest kit, and the card driven from the ROM's monitor (ooap's plan, section 10).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The OO-AP is an optional card (the owner's answer 9, 2026-12-06): the kit's machine file has its `ooap` line
 * (oo2/0.15, oo-2's APO2), and the emulator fits it only when its switch is on, off by default (ooap's plan, APE6).
 * Off, module 5 is empty, as on every kit before. On, what the owner sees first: break into the ROM's monitor and
 * drive the card at $F85000 by hand, typing only addresses and bytes on COM1. FMT 6 is MBF32, GW-BASIC's single;
 * REGSEL's high nibble the destination, its low the source; CMD 01 FLD, 02 FST, 08 FADD, 0A FMUL, 0B FDIV; ERRCODE's
 * DZ ($04) a divide by 0. The numbers are worked by hand: 2.5 is 00 00 20 82, 1.5 00 00 40 81, 3.75 00 00 70 82 and
 * 4.0 00 00 00 83.
 */

#include "harness.h"
#include "test_support.h"

#include "ooap.h"
#include "ooe/test_api.h"

#include <cstdio>
#include <string>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string KIT = EMU_OO2_KIT;
    const std::string READY = "? for its commands\r\n*"; // the monitor's first prompt
    const std::string PROMPT = "\r\n*";

    /// The latest kit with the switch as given, booted (no SD card) to the monitor.
    struct Monitor
    {
        Rig rig;
        bool ok{false};

        explicit Monitor(bool ooap)
        {
            rig.set_ooap(ooap);
            ok = rig.load_kit(KIT) && rig.wait_for(READY, ms(10000));
            if (!ok)
                std::printf("  %s%s\n", rig.error().c_str(), rig.take_output().c_str());
            rig.take_output();
        }

        /// A line typed on COM1. @return what the monitor printed up to its next prompt, "" if none came
        std::string typed(const std::string &line)
        {
            rig.type(line + "\r");
            const bool got = rig.wait_for(PROMPT, ms(2000));
            const std::string out = rig.take_output();
            if (!got)
                std::printf("  no prompt after \"%s\": %s\n", line.c_str(), out.c_str());
            return got ? out : "";
        }

        /// The bytes `first`.`last` as the monitor dumps them: "F85008: 00 00 70 82", or "" with no answer.
        std::string dump(const std::string &first, const std::string &last)
        {
            const std::string out = typed(first + "." + last);
            const size_t at = out.find(first + ":");
            if (at == std::string::npos)
                return "";
            const size_t bytes = 3 * (std::stoul(last, nullptr, 16) - std::stoul(first, nullptr, 16) + 1);
            return out.substr(at, first.size() + 1 + bytes);
        }

        /// R1 = `a`, then `cmd` with `b` from OPBUF, then R1 stored to OPBUF, as section 10 types it.
        std::string r1(const std::string &a, const std::string &cmd, const std::string &b)
        {
            for (const std::string &line : {std::string("F85006: 06"), "F85008: " + a, std::string("F85005: 10"),
                                            std::string("F85004: 01"), "F85008: " + b, "F85004: " + cmd,
                                            std::string("F85005: 01"), std::string("F85004: 02")})
                if (typed(line).empty())
                    return "";
            return dump("F85008", "F8500B");
        }
    };
} // namespace

TEST(with_the_switch_off_the_kit_has_no_card_at_module_5)
{
    Monitor m(false);
    REQUIRE(m.ok);
    CHECK(m.rig.dp_card(5) == nullptr);
    CHECK(m.rig.session().machine().find<Ooap>() == nullptr);
    CHECK_EQ(m.dump("F8507F", "F8507F"), std::string("F8507F: FF")); // the ID byte's place: no card answers
}

TEST(with_the_switch_on_the_card_answers_at_module_5)
{
    Monitor m(true);
    REQUIRE(m.ok);
    REQUIRE(m.rig.dp_card(5) != nullptr);
    CHECK(m.rig.session().machine().find<Ooap>() != nullptr);
    CHECK_EQ(m.dump("F8507F", "F8507F"), std::string("F8507F: 51")); // ID $51
}

TEST(scalar_multiply_from_the_monitor_2_5_times_1_5_is_3_75)
{
    Monitor m(true);
    REQUIRE(m.ok);
    CHECK_EQ(m.r1("00 00 20 82", "0A", "00 00 40 81"), std::string("F85008: 00 00 70 82"));
    CHECK_EQ(m.dump("F85007", "F85007"), std::string("F85007: 00")); // ERRCODE: nothing wrong
}

TEST(scalar_add_from_the_monitor_2_5_plus_1_5_is_4)
{
    Monitor m(true);
    REQUIRE(m.ok);
    CHECK_EQ(m.r1("00 00 20 82", "08", "00 00 40 81"), std::string("F85008: 00 00 00 83"));
}

TEST(scalar_divide_from_the_monitor_3_75_by_1_5_is_2_5)
{
    Monitor m(true);
    REQUIRE(m.ok);
    CHECK_EQ(m.r1("00 00 70 82", "0B", "00 00 40 81"), std::string("F85008: 00 00 20 82"));
}

TEST(a_divide_by_0_sets_errcodes_dz)
{
    Monitor m(true);
    REQUIRE(m.ok);
    for (const char *line : {"F85006: 06", "F85008: 00 00 70 82", "F85005: 10", "F85004: 01",
                             "F85008: 00 00 00 00", "F85004: 0B"}) // R1 = 3.75 / 0 (MBF32's 0: its exponent 0)
        REQUIRE(!m.typed(line).empty());
    const std::string errcode = m.dump("F85007", "F85007");
    REQUIRE(errcode.size() == 10);
    CHECK(std::stoul(errcode.substr(8), nullptr, 16) & 0x04);
}

int main() { return run_all(); }
