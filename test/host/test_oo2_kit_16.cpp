/**
 * @file test_oo2_kit_16.cpp
 * @brief The OO-2's kit oo2/0.16: BIOS 0.16 on the dual-816 CPU card (oo-2 issue 56, Dual-816 R1).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.16 is oo-2's machine file for the dual-816 card (`northbridge oo2 rev=6`, `dma ... rev=5` and CPU 1's line,
 * `cpu w65c816s name=cpu1`, fitted only with the CPU 1 switch on: oo-2's hw/design.md, "The dual-816 card in the
 * emulator") and ROM BIOS 0.16, as oo-2's tools/make_kit.py wrote them. BIOS 0.16 takes the card's north bridge ($D6,
 * revision 6) and DMA controller ($85, revision 5) in its card table and its diagnostics, adds NB9, CPU 1's own test
 * (started by START1 and RUN1, seen counting, an IPI, LOCK0 shared with CPU 0), and stops CPU 1 on its way to the
 * monitor and at a cold start (oo-2's hw/bios.md, decision 46; hw/diag.md, NB9). The kits before it (oo2/0.1 to
 * oo2/0.15) are frozen and their suites unchanged.
 *
 * - diag_new_card: the diagnostics' quick run passes on the new kit with CPU 1 off and with it on (the OO-AP isn't
 *   fitted: stage 11 SKIP), NB1 taking $D6 and D1 $85, and NB9 SKIP off, PASS on, CPU 1 held in reset after it.
 *   Guards the ROM refusing the new card.
 * - diag_cpu1_not_fitted: with CPU 1 off, NB9 says "CPU 1 NOT FITTED" and the run goes on to its end, all passed, and
 *   a key after it starts the BIOS afresh, to the monitor's prompt. Guards a hang on an empty socket.
 * - monitor_stops_cpu1: CPU 1 started by a program from the monitor's R and seen counting; the program then goes to
 *   the monitor, by BIOS_MONITOR, by BRK and by BIOS_COLD (a cold start, whose boot ends at the monitor), and CPU 1
 *   is held (out of the run: cpu1_started() false) and its count stays where it was. Guards CPU 1 running on under
 *   the monitor.
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "oo2_bridge.h"
#include "ooe/test_api.h"

#include "oo2_diag.h" // the Diag rig, from EMU_OO2_KIT

#include <cstdio>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

using namespace oo2diag;

namespace
{
    const std::string NB9 = "NB9 CPU 1: STARTED, COUNTING, AN IPI, LOCK0 SHARED";

    /// A quick run on the new kit, CPU 1 `cpu1`: every stage but the OO-AP's passes, NB1 and D1 among them.
    void diag_passes(bool cpu1)
    {
        Diag d("", false, cpu1);
        REQUIRE(d.ok);
        REQUIRE(d.run_by_switch());
        for (int n = 1; n <= 13; ++n)
            if (n != 11)
                CHECK_EQ(d.stage(n), std::string("PASS"));
        CHECK_EQ(d.stage(11), std::string("SKIP")); // no OO-AP
        CHECK(d.ends("NB1 ID $D5 OR $D6, STATUS'S REVISION 5 OR 6", "PASS"));
        CHECK(d.ends("D1 ID $84 OR $85; EVERY CHANNEL'S REGISTERS; BURST", "PASS"));
        CHECK(d.ends(NB9, cpu1 ? "PASS" : "SKIP"));
        if (cpu1) // NB9 leaves CPU 1 held in reset again: RUN1 clear, out of the run
        {
            CHECK(!d.rig.cpu1_started());
            CHECK_EQ(d.rig.session().machine().find<Oo2Bridge>()->cpuctl() & Oo2Bridge::CPU_RUN1, 0);
        }
        CHECK(d.line("RESULT: ").find("ALL PASSED") != std::string::npos);
        if (d.line("RESULT: ").find("ALL PASSED") == std::string::npos || !d.ends(NB9, cpu1 ? "PASS" : "SKIP"))
            std::printf("  CPU 1 %s:\n%s\n", cpu1 ? "on" : "off", d.out.c_str());
    }

    std::vector<uint8_t> &operator+=(std::vector<uint8_t> &v, const std::vector<uint8_t> &more)
    {
        v.insert(v.end(), more.begin(), more.end());
        return v;
    }
    constexpr uint32_t NB = 0xF8D000;
    constexpr uint16_t CPU0_AT = 0x2000, CPU1_AT = 0x3000, COUNT = 0x3100;
    /// LDA #n; STA $hhmmll (8-bit A).
    std::vector<uint8_t> store(uint32_t a, uint8_t n)
    {
        return {0xA9, n, 0x8F, static_cast<uint8_t>(a), static_cast<uint8_t>(a >> 8), static_cast<uint8_t>(a >> 16)};
    }
} // namespace

TEST(diag_new_card)
{
    diag_passes(false);
    diag_passes(true);
}

TEST(diag_cpu1_not_fitted)
{
    Diag d; // CPU 1 off, as the emulator's switch is by default
    REQUIRE(d.ok);
    REQUIRE(d.run_by_switch());
    CHECK(d.ends(NB9, "SKIP"));
    CHECK(d.out.find("CPU 1 NOT FITTED") != std::string::npos);
    CHECK(d.line("RESULT: ").find("ALL PASSED") != std::string::npos);
    CHECK(!d.rig.cpu1_fitted());
    // The run's end, then a key: the BIOS afresh, to the monitor (test_oo2_diag's T: the ROM first drops a key that
    // came before, so the key is typed once the wait's own dg_key is called).
    REQUIRE(d.rig.break_at_long("dg_key", ms(1000)));
    d.rig.session().run(1);
    REQUIRE(d.rig.break_at_long("dg_key", ms(100)));
    d.rig.take_output();
    d.rig.type(" ");
    const bool back = d.rig.wait_for(READY, ms(5000));
    CHECK(back);
    if (!back)
        std::printf("  after the key:\n%s\n", d.rig.take_output().c_str());
}

TEST(monitor_stops_cpu1)
{
    // CPU 1's program (emulation mode, from START1): a 16-bit count at COUNT, for ever.
    const std::vector<uint8_t> cpu1 = {
        0xEE, static_cast<uint8_t>(COUNT), static_cast<uint8_t>(COUNT >> 8),         // inc COUNT
        0xD0, 0xFB,                                                                // bne (to the inc)
        0xEE, static_cast<uint8_t>(COUNT + 1), static_cast<uint8_t>((COUNT + 1) >> 8), // inc COUNT + 1
        0x80, 0xF6};                                                               // bra (to the first inc)
    // Each way to the monitor: BIOS_MONITOR ($FF0004) by JML, BRK, and BIOS_COLD ($FF0000) by JML, a cold start
    // (its boot finds no BOOT.BIN and ends at the monitor).
    const std::vector<std::pair<std::string, std::vector<uint8_t>>> ways = {
        {"BIOS_MONITOR", {0x5C, 0x04, 0x00, 0xFF}},
        {"BRK", {0x00, 0x00}},
        {"BIOS_COLD", {0x5C, 0x00, 0x00, 0xFF}}};
    for (const auto &way : ways)
    {
        std::printf("  by %s\n", way.first.c_str());
        Rig rig;
        rig.set_cpu1(true);
        REQUIRE(rig.load_kit(KIT));
        REQUIRE(rig.cpu1_fitted());
        REQUIRE(rig.wait_for(READY, ms(3000)));
        // CPU 0's program, run by the monitor's R (native, A/X/Y 8 bits, the data bank 0): START1, RUN1, then wait
        // until CPU 1's count has moved past its first 256, then the way to the monitor.
        std::vector<uint8_t> cpu0 = store(NB + Oo2Bridge::START1L, static_cast<uint8_t>(CPU1_AT));
        cpu0 += store(NB + Oo2Bridge::START1H, static_cast<uint8_t>(CPU1_AT >> 8));
        cpu0 += store(NB + Oo2Bridge::CPUCTL, Oo2Bridge::CPU_RUN1);
        cpu0 += {0xAD, static_cast<uint8_t>(COUNT + 1), static_cast<uint8_t>((COUNT + 1) >> 8), // lda COUNT + 1
                 0xF0, 0xFB};                                                                  // beq (to the lda)
        cpu0 += way.second;
        rig.write_physical(CPU1_AT, cpu1);
        rig.write_physical(COUNT, {0, 0});
        rig.write_physical(CPU0_AT, cpu0);
        rig.take_output();
        rig.type("2000 R\r");
        REQUIRE(rig.wait_for(way.first == "BIOS_COLD" ? READY : "\r\n*", ms(5000))); // the monitor's prompt again
        const auto count = [&rig] { return rig.peek_physical(COUNT) | rig.peek_physical(COUNT + 1) << 8; };
        const int at = count();
        CHECK(at >= 0x100); // CPU 1 ran, and counted
        CHECK(!rig.cpu1_started());
        rig.run_for(ms(20));
        CHECK_EQ(count(), at); // and it counts no more
        CHECK(!rig.cpu1_started());
        CHECK_EQ(rig.session().machine().find<Oo2Bridge>()->cpuctl() & Oo2Bridge::CPU_RUN1, 0); // RUN1 cleared
    }
}

int main() { return ooe::test::run_all(); }
