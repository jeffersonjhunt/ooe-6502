/**
 * @file test_nb_rev6.cpp
 * @brief The OO-2's north bridge revision 6, the dual-816 card's, with CPU 1 absent (ooe-6502 issue 111).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/design.md (main 97adac7), "Revision 6: the dual-816 card's registers" and "Starting CPU 1", is the
 * spec. The kit's machine file with `rev=6` on its `northbridge` line, its registers read and written by hand with
 * a 65816's cycles; the kit's own file, revision 5, for what it keeps.
 *
 * - nb_rev6_registers: revision 6's registers read and reset as the spec says, and revision 5 reads $FF at $40.
 *   Guards the interface OODOS will be built on.
 * - nb_rev6_no_cpu1: setting RUN1 with no CPU 1 leaves SEEN at 0. Guards the single-CPU fallback's signal.
 */

#include "harness.h"
#include "scratch.h"

#include "oo2_bridge.h"
#include "ooe/test_api.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string KIT = EMU_OO2_KIT;
    ScratchDir scratch("test_nb_rev6");

    constexpr uint32_t NB = 0xF8D000;
    using B = Oo2Bridge;

    /// The kit's machine file, its flash image by its full path, with `rev=6` on the bridge's line when `rev6`.
    /// @return the file's path
    std::string machine(bool rev6)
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
            (rev6 && !replace("northbridge  oo2  rng_chip=locked", "northbridge  oo2  rev=6  rng_chip=locked")))
            std::printf("  the kit's machine file isn't as this suite expects\n");
        const std::string path = scratch.file(rev6 ? "oo-2-rev6.machine" : "oo-2-rev5.machine");
        std::ofstream(path) << text;
        return path;
    }

    /// The machine, loaded and reset, its bridge driven by hand with native mode's cycles.
    struct Oo2
    {
        Rig rig;
        bool ok{false};

        explicit Oo2(bool rev6)
        {
            ok = rig.load(machine(rev6));
            if (!ok)
                std::printf("  %s\n", rig.error().c_str());
        }
        Decoder &bus() { return rig.session().machine().bus(); }
        uint8_t rd(uint32_t offset) { return bus().read_cycle(NB + offset, BusCycle::STATUS_VDA); }
        void wr(uint32_t offset, uint8_t data) { bus().write_cycle(NB + offset, data, BusCycle::STATUS_VDA); }
        /// `n` idle cycles, the timed cards caught up as a CPU's run loop does.
        void idle(uint64_t n)
        {
            for (uint64_t i = 0; i < n; ++i)
            {
                bus().idle();
                if (!(i % 32))
                    bus().irq();
            }
        }
    };

    /// Revision 6's registers at their reset values, as CPU 0 reads them. LOCK0-LOCK3 read free, and so are taken.
    void check_reset_values(Oo2 &m)
    {
        CHECK_EQ(m.rd(B::CPUID), 0);
        CHECK_EQ(m.rd(B::CPUCTL), 0);
        CHECK_EQ(m.rd(B::START1L), 0);
        CHECK_EQ(m.rd(B::START1H), 0);
        CHECK_EQ(m.rd(B::IPI), 0);
        CHECK_EQ(m.rd(B::ROUTEL), 0);
        CHECK_EQ(m.rd(B::ROUTEH), 0);
        for (unsigned n = 0; n < B::LOCKS; ++n)
            CHECK_EQ(m.rd(B::LOCK0 + n), B::LOCK_TAKEN);
        CHECK_EQ(m.rd(B::MEMMODEL), B::MEMMODEL_COHERENT);
        CHECK_EQ(m.rd(B::MONSEL), B::MONSEL_NONE);
        CHECK_EQ(m.rd(B::PRIVPGL), 0);
        CHECK_EQ(m.rd(B::PRIVPGH), 0);
        CHECK_EQ(m.rd(B::IVBASEL), 0x80);
        CHECK_EQ(m.rd(B::IVBASEH), 0xFF);
    }
} // namespace

TEST(nb_rev6_registers)
{
    Oo2 m(true);
    CHECK(m.ok);
    if (!m.ok)
        return;
    CHECK_EQ(m.rd(B::ID), B::ID_V6);
    CHECK_EQ(m.rd(B::STATUS) >> 4, 6);
    check_reset_values(m);

    // Written, then read back.
    m.wr(B::START1L, 0x34);
    m.wr(B::START1H, 0x12);
    CHECK_EQ(m.rd(B::START1L), 0x34);
    CHECK_EQ(m.rd(B::START1H), 0x12);
    m.wr(B::ROUTEL, 0xF0);
    m.wr(B::ROUTEH, 0xA5);
    CHECK_EQ(m.rd(B::ROUTEL), 0xF0);
    CHECK_EQ(m.rd(B::ROUTEH), 0xA5);
    m.wr(B::MONSEL, B::MONSEL_CPU1);
    CHECK_EQ(m.rd(B::MONSEL), B::MONSEL_CPU1);
    m.wr(B::PRIVPGL, 0x35); // page $1234 with ON
    m.wr(B::PRIVPGH, 0x12);
    CHECK_EQ(m.rd(B::PRIVPGL), 0x35);
    CHECK_EQ(m.rd(B::PRIVPGH), 0x12);
    m.wr(B::CPUCTL, B::CPU_PARK1); // CPU 1 still held in reset: not parked
    CHECK_EQ(m.rd(B::CPUCTL), B::CPU_PARK1);
    m.wr(B::IVBASEL, 0x40);
    m.wr(B::IVBASEH, 0x12);
    CHECK_EQ(m.rd(B::IVBASEL), 0x40);
    CHECK_EQ(m.rd(B::IVBASEH), 0x12);
    m.wr(B::MEMMODEL, 0x00); // read only
    CHECK_EQ(m.rd(B::MEMMODEL), B::MEMMODEL_COHERENT);
    m.wr(B::CPUID, 0x01);
    CHECK_EQ(m.rd(B::CPUID), 0);

    // The locks: LOCK1 taken by check_reset_values()'s read; a holder's second read says held, and any write
    // drops it.
    CHECK_EQ(m.rd(B::LOCK0 + 1), B::LOCK_HELD);
    CHECK_EQ(m.rd(B::LOCK0 + 1), B::LOCK_HELD);
    m.wr(B::LOCK0 + 1, 0x00);
    CHECK_EQ(m.rd(B::LOCK0 + 1), B::LOCK_TAKEN);

    // The IPI to CPU 0: pending, in the poll as ID 0 and on CPU 0's /IRQ, until CPU 0 writes IPIACK.
    CHECK(!m.bus().irq());
    m.wr(B::IPI, 0x01);
    CHECK_EQ(m.rd(B::IPI), 0x01);
    CHECK_EQ(m.rd(B::IRQL) & 0x01, 0);
    CHECK_EQ(m.rd(B::IRQWHO), B::IPI_MODULE);
    CHECK(m.bus().irq());
    m.wr(B::IPIACK, 0x00);
    CHECK_EQ(m.rd(B::IPI), 0);
    CHECK_EQ(m.rd(B::IRQL) & 0x01, 0x01);
    CHECK(!m.bus().irq());
    m.wr(B::IPI, 0x01);

    // A reset puts every one back, the locks freed and the IPI dropped.
    m.bus().reset();
    check_reset_values(m);

    // Revision 5, the frozen kits': $40-$4F free, reading $FF.
    Oo2 v5(false);
    CHECK(v5.ok);
    if (!v5.ok)
        return;
    CHECK_EQ(v5.rd(B::ID), B::ID_V5);
    for (uint32_t offset = B::CPUID; offset <= B::PRIVPGH; ++offset)
        CHECK_EQ(v5.rd(offset), 0xFF);
}

TEST(nb_rev6_no_cpu1)
{
    Oo2 m(true);
    CHECK(m.ok);
    if (!m.ok)
        return;
    m.wr(B::START1L, 0x00);
    m.wr(B::START1H, 0x20);
    m.wr(B::CPUCTL, B::CPU_RUN1);
    CHECK_EQ(m.rd(B::CPUCTL) & B::CPU_RUN1, B::CPU_RUN1);
    m.idle(2 * m.rig.cpu_hz() / 1000); // twice the millisecond OODOS waits
    CHECK_EQ(m.rd(B::CPUCTL) & B::CPU_SEEN, 0);
    m.wr(B::CPUCTL, 0x00); // carry on with one CPU
    CHECK_EQ(m.rd(B::CPUCTL), 0);
}

int main()
{
    return run_all();
}
