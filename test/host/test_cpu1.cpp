/**
 * @file test_cpu1.cpp
 * @brief The dual-816 card's CPU 1 and its switch (ooe-6502 issue 113, Dual-816 E4).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/design.md (main d370ed1), "Starting CPU 1", "Revision 6: the dual-816 card's registers" and "The dual-816
 * card in the emulator", is the spec; the design of the two cores is issue 110's (E1, option (b): whole instructions).
 * The kit's machine file (oo2/0.15) made the new card's: `northbridge oo2 rev=6`, `dma ... rev=5` and CPU 1's line,
 * `cpu w65c816s name=cpu1`, fitted by the test API's set_cpu1(). The programs are 65816 code put in RAM, started
 * from it (`bootsel`), CPU 0 starting CPU 1 by START1 and RUN1 as the spec's start does.
 *
 * - cpu1_inc_lock: two CPUs add to one counter with INC, 15,000 times each, and the total is 30,000. Guards MLB's lock
 *   (a read-modify-write that another CPU's cycles split loses counts).
 * - cpu1_ipi_wakes_wai: an IPI wakes CPU 1 from WAI, and so does one sent just before the WAI. Guards a lost wake-up.
 * - cpu1_switch_off: with the switch off, the machine boots to the monitor's prompt and SEEN stays 0 after RUN1 is
 *   set; with it on, the same file gives SEEN 1. Guards the single-CPU machine.
 * - cpu1_repeatable: two runs of the same two-CPU program give the same result, and so do one run as a single budget
 *   and one as many frames. The program's result depends on every instruction's order between the CPUs (a shared
 *   index read and written in separate instructions, and each CPU's timebase counter). Guards repeatable tests.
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
#include <utility>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string KIT = EMU_OO2_KIT;
    ScratchDir scratch("test_cpu1");
    const std::string READY = "? for its commands\r\n*"; // the monitor's first prompt

    using B = Oo2Bridge;
    constexpr uint32_t NB = 0xF8D000;
    constexpr uint16_t CPU0_START = 0x2000, CPU1_START = 0x3000;

    /// The kit's machine file as the dual-816 card's: revision 6, DMA revision 5, CPU 1's line; `bootsel` to start
    /// from RAM. @return its path
    std::string machine(bool bootsel)
    {
        std::ifstream in(KIT + "/oo-2.machine");
        std::stringstream ss;
        ss << in.rdbuf();
        std::string text = ss.str();
        const auto replace = [&text](const std::string &a, const std::string &b) {
            const size_t at = text.find(a);
            if (at == std::string::npos)
            {
                std::printf("  the kit's machine file has no '%s'\n", a.c_str());
                return;
            }
            text.replace(at, a.size(), b);
        };
        replace("name=flash  bios.rom", "name=flash  " + KIT + "/bios.rom");
        replace("northbridge  oo2  rng_chip=locked",
                std::string("northbridge  oo2  rev=6  ") + (bootsel ? "bootsel  " : "") + "rng_chip=locked");
        replace("name=dma  irq  rev=4", "name=dma  irq  rev=5");
        replace("cpu          w65c816s\n", "cpu          w65c816s\ncpu          w65c816s  name=cpu1\n");
        const std::string path = scratch.file(bootsel ? "dual-bootsel.machine" : "dual.machine");
        std::ofstream(path) << text;
        return path;
    }

    std::vector<uint8_t> &operator+=(std::vector<uint8_t> &v, const std::vector<uint8_t> &more)
    {
        v.insert(v.end(), more.begin(), more.end());
        return v;
    }
    /// LDA #n; STA $hhmmll (8-bit A).
    std::vector<uint8_t> store(uint32_t a, uint8_t n)
    {
        return {0xA9, n, 0x8F, static_cast<uint8_t>(a), static_cast<uint8_t>(a >> 8), static_cast<uint8_t>(a >> 16)};
    }
    /// CPU 0's start, in emulation mode: START1, RUN1, then a jump to `to`.
    std::vector<uint8_t> start_cpu1(uint16_t to)
    {
        std::vector<uint8_t> v = store(NB + B::START1L, static_cast<uint8_t>(CPU1_START));
        v += store(NB + B::START1H, static_cast<uint8_t>(CPU1_START >> 8));
        v += store(NB + B::CPUCTL, B::CPU_RUN1);
        v += {0x4C, static_cast<uint8_t>(to), static_cast<uint8_t>(to >> 8)}; // jmp
        return v;
    }

    /// The dual-816 machine with CPU 1 fitted, from RAM: CPU 0's code at CPU0_START, CPU 1's at CPU1_START, started.
    struct Dual
    {
        Rig rig;
        bool ok{false};

        Dual(const std::vector<uint8_t> &cpu0, const std::vector<uint8_t> &cpu1,
             const std::vector<std::pair<uint32_t, std::vector<uint8_t>>> &data = {})
        {
            rig.set_cpu1(true);
            ok = rig.load(machine(true));
            if (!ok)
            {
                std::printf("  %s\n", rig.error().c_str());
                return;
            }
            ok = rig.cpu1_fitted();
            rig.write_physical(CPU0_START, cpu0);
            rig.write_physical(CPU1_START, cpu1);
            for (const auto &[at, bytes] : data)
                rig.write_physical(at, bytes);
            rig.write_physical(0x00FFFC, {static_cast<uint8_t>(CPU0_START), static_cast<uint8_t>(CPU0_START >> 8)});
            rig.session().start(); // the hard reset, from the vector just written
        }
        uint16_t word(uint32_t at) const
        {
            return static_cast<uint16_t>(rig.peek_physical(at) | rig.peek_physical(at + 1) << 8);
        }
    };

    constexpr uint32_t COUNTER = 0x004000, DONE = 0x004002;

    /// Both CPUs' loop: native, 16-bit, `body` 15,000 times, then DONE counted and STP.
    std::vector<uint8_t> count_loop(const std::vector<uint8_t> &body)
    {
        std::vector<uint8_t> v = {0x18, 0xFB, 0xC2, 0x30, 0xA2, 0x98, 0x3A}; // clc; xce; rep #$30; ldx #15000
        v += body;
        const auto back = static_cast<uint8_t>(-static_cast<int>(body.size() + 3)); // to the body
        v += {0xCA, 0xD0, back};                                                    // dex; bne
        v += {0xEE, static_cast<uint8_t>(DONE), static_cast<uint8_t>(DONE >> 8)};   // inc DONE
        v += {0xDB};                                                                // stp
        return v;
    }
} // namespace

TEST(cpu1_inc_lock)
{
    // INC $4000, 16 bits: one locked read-modify-write.
    const std::vector<uint8_t> loop =
        count_loop({0xEE, static_cast<uint8_t>(COUNTER), static_cast<uint8_t>(COUNTER >> 8)});
    Dual m(start_cpu1(CPU1_START), loop, {{COUNTER, {0, 0, 0, 0}}}); // CPU 0 runs the loop too, once CPU 1 is going
    REQUIRE(m.ok);
    REQUIRE(m.rig.run_until([&](const Rig &) { return m.word(DONE) == 2; }, ms(200), cpu_cycles(1000)));
    CHECK(m.rig.cpu1_started());
    CHECK_EQ(m.word(COUNTER), 30000);
}

TEST(cpu1_ipi_wakes_wai)
{
    constexpr uint32_t WAKES = 0x004000;
    constexpr uint16_t WAI_AT = CPU1_START + 4;
    // CPU 1: native (8-bit A, as XCE leaves it), I set, so an interrupt only wakes it; clc; xce; sei; nop; then the
    // WAI at WAI_AT, IPIACK, a count, and round again.
    std::vector<uint8_t> cpu1 = {0x18, 0xFB, 0x78, 0xEA, 0xCB};
    cpu1 += store(NB + B::IPIACK, 0x00);
    cpu1 += {0xEE, static_cast<uint8_t>(WAKES), static_cast<uint8_t>(WAKES >> 8)}; // inc WAKES
    const auto back = static_cast<uint8_t>(WAI_AT - (CPU1_START + cpu1.size() + 2));
    cpu1 += {0x80, back}; // bra to the WAI
    std::vector<uint8_t> cpu0 = start_cpu1(0);
    const auto spin = static_cast<uint16_t>(CPU0_START + cpu0.size());
    cpu0[cpu0.size() - 2] = static_cast<uint8_t>(spin); // its jmp: to the next byte
    cpu0[cpu0.size() - 1] = static_cast<uint8_t>(spin >> 8);
    cpu0 += {0x80, 0xFE}; // bra *: CPU 0 runs on, I set
    Dual m(cpu0, cpu1, {{WAKES, {0}}});
    REQUIRE(m.ok);
    const auto ipi_to_cpu1 = [&] {
        Decoder &bus = m.rig.session().machine().bus(); // CPU 0's cycle, between instructions
        bus.write_cycle(NB + B::IPI, 0x02, BusCycle::STATUS_VDA);
    };

    // CPU 1 starts, and waits; nothing wakes it.
    REQUIRE(m.rig.run_until([](const Rig &r) { return r.cpu1_started() && r.waiting(1); }, ms(10), cpu_cycles(1)));
    m.rig.run_for(ms(1));
    CHECK(m.rig.waiting(1));
    CHECK_EQ(m.rig.peek_physical(WAKES), 0);

    // An IPI while it waits wakes it: it counts once and waits again.
    ipi_to_cpu1();
    CHECK(m.rig.run_until([&](const Rig &r) { return r.peek_physical(WAKES) == 1 && r.waiting(1); }, ms(1),
                          cpu_cycles(1)));

    // One sent just before the WAI: CPU 1 about to fetch it, its last IPI acknowledged. The WAI ends at once.
    ipi_to_cpu1();
    REQUIRE(m.rig.break_at_long(1, WAI_AT, ms(1), [&](const Rig &r) { return r.peek_physical(WAKES) == 2; }));
    CHECK(!m.rig.session().machine().find<Oo2Bridge>()->ipi_pending(1));
    ipi_to_cpu1();
    CHECK(m.rig.run_until([&](const Rig &r) { return r.peek_physical(WAKES) == 3 && r.waiting(1); }, ms(1),
                          cpu_cycles(1)));
    m.rig.run_for(ms(1));
    CHECK_EQ(m.rig.peek_physical(WAKES), 3); // and no more without another
}

TEST(cpu1_switch_off)
{
    for (const bool on : {false, true})
    {
        std::printf("  CPU 1 %s\n", on ? "on" : "off");
        Rig rig;
        rig.set_cpu1(on);
        REQUIRE(rig.load(machine(false)));
        CHECK_EQ(rig.cpu1_fitted(), on);
        REQUIRE(rig.wait_for(READY, ms(3000))); // the kit's BIOS to its monitor
        // CPU 1's start, by hand at the prompt: a STP for it to run, START1, RUN1.
        constexpr uint32_t PARK = 0x00BF00;
        rig.write_physical(PARK, {0xDB});
        Decoder &bus = rig.session().machine().bus();
        bus.write_cycle(NB + B::START1L, static_cast<uint8_t>(PARK), BusCycle::STATUS_VDA);
        bus.write_cycle(NB + B::START1H, static_cast<uint8_t>(PARK >> 8), BusCycle::STATUS_VDA);
        bus.write_cycle(NB + B::CPUCTL, B::CPU_RUN1, BusCycle::STATUS_VDA);
        rig.run_for(ms(2));
        const Oo2Bridge &nb = *rig.session().machine().find<Oo2Bridge>();
        CHECK_EQ((nb.cpuctl() & B::CPU_SEEN) != 0, on);
        CHECK_EQ(rig.cpu1_started(), on);
        rig.type("?\r"); // the monitor still answers
        CHECK(rig.wait_for("\r\n*", ms(2000)));
    }
}

namespace
{
    constexpr uint32_t IDX = 0x004000, LOG = 0x005000;
    constexpr unsigned ROUNDS = 200;
    constexpr unsigned DELAY = 5000; ///< about 25,000 cycles a round: the run spans some 30 video frames

    /// Both CPUs: native, X and Y 16 bits, A 8; ROUNDS times, CPUID and the low byte of its own TBSUB (MS0 read
    /// first, its latch) at the shared index, which is read and written in separate instructions, and a wait; then STP.
    std::vector<uint8_t> logger()
    {
        const auto lo = [](uint32_t a) { return static_cast<uint8_t>(a); };
        const auto mid = [](uint32_t a) { return static_cast<uint8_t>(a >> 8); };
        const auto hi = [](uint32_t a) { return static_cast<uint8_t>(a >> 16); };
        std::vector<uint8_t> v = {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20, 0xA0, lo(ROUNDS), mid(ROUNDS)}; // ldy #ROUNDS
        const size_t loop = v.size();
        v += {0xAF, lo(NB + B::CPUID), mid(NB + B::CPUID), hi(NB + B::CPUID)}; // lda CPUID
        v += {0xAE, lo(IDX), mid(IDX)};                                       // ldx IDX
        v += {0x9D, lo(LOG), mid(LOG), 0xE8};                                 // sta LOG,x; inx
        v += {0xAF, lo(NB + B::MS0), mid(NB + B::MS0), hi(NB + B::MS0)};       // lda MS0: the latch
        v += {0xAF, lo(NB + B::TBSUBL), mid(NB + B::TBSUBL), hi(NB + B::TBSUBL)};
        v += {0x9D, lo(LOG), mid(LOG), 0xE8};                                 // sta LOG,x; inx
        v += {0x8E, lo(IDX), mid(IDX)};                                       // stx IDX
        // A wait between rounds, so the run spans many frames: rep #$20; lda #DELAY; dec a; bne; sep #$20.
        v += {0xC2, 0x20, 0xA9, lo(DELAY), mid(DELAY), 0x3A, 0xD0, 0xFD, 0xE2, 0x20, 0x88}; // ...; dey
        v += {0xD0, static_cast<uint8_t>(-static_cast<int>(v.size() + 2 - loop))}; // bne loop
        v += {0xDB};                                                               // stp
        return v;
    }

    /// What a run of the logger ends with: the log, the index, and each CPU's count and registers.
    struct Result
    {
        std::vector<uint8_t> log;
        uint64_t c0{0}, c1{0};
        Registers816 r0{}, r1{};
        bool operator==(const Result &o) const
        {
            const auto same = [](const Registers816 &a, const Registers816 &b) {
                return a.pc == b.pc && a.a == b.a && a.x == b.x && a.y == b.y && a.s == b.s && a.p == b.p;
            };
            return log == o.log && c0 == o.c0 && c1 == o.c1 && same(r0, o.r0) && same(r1, o.r1);
        }
    };

    /// The logger on both CPUs, run to both STPs: in one budget, or a video frame at a time (`frames`).
    Result run_logger(bool frames_at_a_time)
    {
        Dual m(start_cpu1(CPU1_START), logger(), {{IDX, {0, 0}}});
        Result r;
        if (!m.ok)
            return r;
        const auto done = [&] { return m.rig.stopped() && m.rig.session().stopped(1); };
        if (frames_at_a_time)
            for (int i = 0; i < 600 && !done(); ++i)
                m.rig.run_for(frames(1));
        else
            m.rig.run_for(seconds(10)); // ends at the STPs
        if (!done())
            std::printf("  the logger didn't finish\n");
        for (uint32_t i = 0; i < 4 * ROUNDS + 2; ++i)
            r.log.push_back(m.rig.peek_physical(LOG + i));
        r.log.push_back(m.rig.peek_physical(IDX));
        r.log.push_back(m.rig.peek_physical(IDX + 1));
        r.c0 = m.rig.cycles(0);
        r.c1 = m.rig.cycles(1);
        r.r0 = m.rig.regs816(0);
        r.r1 = m.rig.regs816(1);
        return r;
    }
} // namespace

TEST(cpu1_repeatable)
{
    const Result a = run_logger(false), b = run_logger(false), c = run_logger(true);
    CHECK(!a.log.empty() && a.c1 != 0);
    // Both CPUs wrote: CPUID 0 and 1 are each in the log.
    bool zero = false, one = false;
    for (size_t i = 0; i + 1 < a.log.size(); i += 2)
    {
        zero = zero || a.log[i] == 0;
        one = one || a.log[i] == 1;
    }
    CHECK(zero && one);
    CHECK(a == b);
    CHECK(a == c);
}

int main() { return ooe::test::run_all(); }
