/**
 * @file test_oo2_kit_17.cpp
 * @brief The OO-2's kit oo2/0.17: BIOS 0.17 on north bridge revision 7, the multiplier and divider (oo-2 issue 74).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.17 is oo-2's machine file with `northbridge oo2 rev=7` (ID $D7: revision 6 with the unsigned multiplier and
 * divider at $F8D100, a copy for each CPU; oo-2's hw/design.md, "Revision 7: the multiplier and divider"), the rest
 * oo2/0.16's, and ROM BIOS 0.17, as oo-2's tools/make_kit.py wrote them. BIOS 0.17 takes $D7 in its card table and
 * the diagnostics' NB1, and adds NB10, the unit's own test (oo-2's hw/bios.md, decision 47; hw/diag.md, NB10). The
 * kits before it (oo2/0.1 to oo2/0.16) are frozen and their suites unchanged.
 *
 * - boots_with_the_unit: the kit boots to the monitor's prompt with the banner "OO-2 BIOS 0.17", and its bridge is
 *   revision 7, with the unit. Guards the kit not booting, or its machine file not having the unit.
 * - diag_rev7: the diagnostics' quick run passes with CPU 1 off and with it on (the OO-AP isn't fitted: stage 11
 *   SKIP), NB1 taking $D7 and NB10 passing: off, on CPU 0's cases alone, saying CPU 1's copy wasn't tried; on, with
 *   each CPU's copy tried and CPU 1 held in reset after it. Guards the ROM refusing revision 7, or the unit as the
 *   kit has it failing the BIOS's own test.
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "oo2_bridge.h"
#include "ooe/test_api.h"

#include "oo2_diag.h" // the Diag rig, from EMU_OO2_KIT

#include <cstdio>
#include <string>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

using namespace oo2diag;

namespace
{
    const std::string NB1 = "NB1 ID $D5, $D6 OR $D7, STATUS'S REVISION 5-7";
    const std::string NB10 = "NB10 MULTIPLY AND DIVIDE, 16-64 BITS; EACH CPU'S COPY";
    const std::string NOT_TRIED = "CPU 1 NOT FITTED: ITS COPY NOT TRIED";

    /// A quick run on the kit, CPU 1 `cpu1`: every stage but the OO-AP's passes, NB1 and NB10 among them.
    void diag_passes(bool cpu1)
    {
        Diag d("", false, cpu1);
        REQUIRE(d.ok);
        REQUIRE(d.run_by_switch());
        for (int n = 1; n <= 13; ++n)
            if (n != 11)
                CHECK_EQ(d.stage(n), std::string("PASS"));
        CHECK_EQ(d.stage(11), std::string("SKIP")); // no OO-AP
        CHECK(d.ends(NB1, "PASS"));
        CHECK(d.ends(NB10, "PASS"));
        CHECK_EQ(d.out.find(NOT_TRIED) != std::string::npos, !cpu1);
        if (cpu1) // NB10 leaves CPU 1 held in reset again: RUN1 clear, out of the run
        {
            CHECK(!d.rig.cpu1_started());
            CHECK_EQ(d.rig.session().machine().find<Oo2Bridge>()->cpuctl() & Oo2Bridge::CPU_RUN1, 0);
        }
        CHECK(d.line("RESULT: ").find("ALL PASSED") != std::string::npos);
        if (d.line("RESULT: ").find("ALL PASSED") == std::string::npos || !d.ends(NB10, "PASS"))
            std::printf("  CPU 1 %s:\n%s\n", cpu1 ? "on" : "off", d.out.c_str());
    }
} // namespace

TEST(boots_with_the_unit)
{
    Rig rig;
    REQUIRE(rig.load_kit(KIT));
    REQUIRE(rig.wait_for(READY, ms(3000)));
    CHECK(rig.take_output().find("OO-2 BIOS 0.17") != std::string::npos);
    const Oo2Bridge *nb = rig.session().machine().find<Oo2Bridge>();
    REQUIRE(nb != nullptr);
    CHECK_EQ(nb->revision(), Oo2Bridge::REVISION_7);
    CHECK(nb->muldiv());
}

TEST(diag_rev7)
{
    diag_passes(false);
    diag_passes(true);
}

int main() { return ooe::test::run_all(); }
