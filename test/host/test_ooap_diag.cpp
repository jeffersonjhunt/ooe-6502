/**
 * @file test_ooap_diag.cpp
 * @brief The OO-2's ROM diagnostics' stage 11 on a machine with the OO-AP in it: the protocol's checks, P1-P6.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The latest kit (oo2/0.14), whose machine file has the `ooap` line, with the OO-AP switch on (off by default, the
 * owner's answer 9): the card fitted at module 5.
 */

#include "oo2_diag.h"

#include "ooap.h"

using namespace oo2diag;

TEST(stage_11_passes_on_the_card)
{
    Diag d("", true);
    REQUIRE(d.ok);
    REQUIRE(d.rig.session().machine().find<Ooap>() != nullptr);
    REQUIRE(d.run_by_switch());
    CHECK_EQ(d.stage(11), std::string("PASS"));
    CHECK(d.line("RESULT: ").find("ALL PASSED") != std::string::npos);
    if (d.stage(11) != "PASS")
        std::printf("%s\n", d.out.c_str());
}

int main() { return run_all(); }
