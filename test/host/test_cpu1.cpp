/**
 * @file test_cpu1.cpp
 * @brief The dual-816 card's CPU 1 and its switch (ooe-6502 issues 113 and 115, Dual-816 E4 and E6).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/design.md (main d370ed1), "Starting CPU 1", "Revision 6: the dual-816 card's registers" and "The dual-816
 * card in the emulator", is the spec; the design of the two cores is issue 110's (E1): option (b), whole
 * instructions, in E4; option (a), cycle by cycle, in E6 (issue 115).
 * The kit's machine file (oo2/0.15) made the new card's: `northbridge oo2 rev=6`, `dma ... rev=5` and CPU 1's line,
 * `cpu w65c816s name=cpu1`, fitted by the test API's set_cpu1(). The programs are 65816 code put in RAM, started
 * from it (`bootsel`), CPU 0 starting CPU 1 by START1 and RUN1 as the spec's start does.
 *
 * - cpu1_inc_lock: two CPUs add to one counter with INC, 15,000 times each, and the total is 30,000. Guards MLB's lock
 *   (a read-modify-write that another CPU's cycles split loses counts). Under E4's whole instructions it can't fail:
 *   it guards issue 115's interleave, a cycle at a time. CPU 0's loop is a NOP longer than CPU 1's, so the two drift
 *   and their INCs overlap (fails with the pair's lock rule removed).
 * - cpu1_dma_waits_lock: while CPU 1 holds the lock (INC's read to its write), DMA revision 5's write to the same RAM
 *   waits, so the write is never lost under INC's, with CPU 0 running its own INC, which locks and ends, beside it.
 *   Guards DMA's RAM writes ignoring CPU 1's lock (fails with the lock never seen: no copy's write stands). One lock
 *   flag shared by the two CPUs passes it under E4's whole instructions: no cycle of CPU 0's falls inside CPU 1's
 *   locked instruction, so the shared flag can only hold a DMA write a cycle longer, never release CPU 1's lock;
 *   cpu1_lock_held_across_cpu0 is that case.
 * - cpu1_torn_word (issue 115): CPU 1 reads a 16-bit word while CPU 0 writes it without the lock, and sees it
 *   half-written, as the card's CPUs would. Guards whole instructions hiding a real fault (fails with each instruction
 *   run whole: CPU 1 never sees one).
 * - cpu1_lock_held_across_cpu0 (issue 115): with the cores interleaved, CPU 0 letting its own lock go while CPU 1 is
 *   part-way through its locked INC doesn't let go of CPU 1's: DMA revision 5's write to the counter still waits.
 *   Guards one CPU's lock clearing the other's (fails with one lock flag shared by the two CPUs in DMA).
 * - cpu1_dma_after_stop (R122-1): CPU 1 stopped just after a locked INC, parked or held in reset by RUN1 cleared,
 *   holds no lock: a RAM-to-RAM DMA copy after it finishes. Guards DMA waiting for ever on a stopped CPU 1 (its lock
 *   taken from its last cycle's MLB).
 * - cpu0_reads_before_cpu1_write_lands (R122-3): inside instructions, CPU 0's read in its cycle right after CPU 1's
 *   write to the same place gets the old value, as section 4 orders them. Guards that order being lost.
 * - cpu1_ipi_wakes_wai: an IPI wakes CPU 1 from WAI, and so does one sent just before the WAI. Guards a lost wake-up.
 * - cpu1_switch_off: with the switch off, the machine boots to the monitor's prompt and SEEN stays 0 after RUN1 is
 *   set; with it on, the same file gives SEEN 1. Guards the single-CPU machine.
 * - cpu1_repeatable: two runs of the same two-CPU program give the same result, and so do one run as a single budget
 *   and one as many frames. The program's result depends on every instruction's order between the CPUs (a shared
 *   index read and written in separate instructions, and each CPU's timebase counter). Guards repeatable tests.
 *
 * CPU 1 in the debugger and the apps (ooe-6502 issue 114, Dual-816 E5):
 *
 * - debug_step_cpu1: stepping CPU 1 in the debugger (Debugger816's `cpu 1`, then `s`) moves only CPU 1's registers,
 *   asked when the pair's rule has CPU 1 next. Guards the wrong CPU being stepped: stepping CPU 0 there would run
 *   CPU 1's instruction and then CPU 0's, which moves CPU 0's. Asked again when the rule has CPU 0 next, the step
 *   still ends with CPU 1 one instruction on (a step that ran whatever is next once would leave it where it was);
 *   and once through Session::step_cpu with the front panel halted (the apps' Step CPU 1, CONT at a time), CPU 1
 *   is one instruction on and the panel still halted.
 * - trace_names_cpu: the --trace file (BusTrace) marks each cycle with its CPU, each opcode fetch's mark is the CPU
 *   whose program is there, and each CPU's cycle numbers never go backwards. Guards a trace that mixes the two
 *   (R118-6: CPU 1's cycles written as CPU 0's, the numbers going back). Under E4's whole instructions the two CPUs'
 *   lines interleave an instruction at a time, so it is each CPU's numbers that go forward.
 * - monsel_lights: MONSEL 2 shows CPU 1's accesses on the front panel's lights, and MONSEL 0 shows none of either
 *   CPU's RAM cycles. Guards the lights following the wrong CPU: CPU 1 runs at $3000 (A12 set), CPU 0 at $2000 (A12
 *   clear), so lights that followed CPU 0 would leave A12 dark.
 * - profiler_per_cpu: with CPU 1 fitted and running, the cycle profiler counts each CPU's cycles apart (CPU 1's
 *   instructions in CPU 1's profile only, CPU 0's in CPU 0's), and neither total wraps past its CPU's count. Guards
 *   the underflow of R118-6 (CycleProfiler's `c.cycle - last_cycle_` across the two counts).
 *
 * The resumable cores (ooe-6502 issue 123, E7's B), each against E6's replay, the exact mode (Session::set_pair_exact()):
 * the same program run in both, and every bus cycle of both CPUs (a digest of each cycle's count, address, data and
 * pins, in order), bank 0's RAM, and both CPUs' registers and counts are the same at the end. Each guards the resumable
 * core's way of pausing before a cycle and going on from it differing from the replay's order (fails with a cycle made
 * twice or skipped, a pause that loses a register, or a paused cycle made with the wrong pins; the first build of it
 * fetched an 8-bit immediate three times).
 *
 * - fast_pair_matches_exact_e1_loop: the bench's busy loop on both CPUs (E1's: loads, adds and stores of private data,
 *   an INC, a JSR), so each core pauses at every kind of cycle.
 * - fast_pair_matches_exact_shared_word: cpu1_torn_word's programs, a word written and read by the two without the lock.
 * - fast_pair_matches_exact_inc_lock: cpu1_inc_lock's drifting INC loops on one counter: the lock refusing cycles, and
 *   a core paused in a locked read-modify-write.
 * - fast_pair_matches_exact_dma: cpu1_dma_waits_lock's programs: DMA revision 5's RAM writes held for each CPU's lock.
 * - fast_pair_matches_exact_io: both CPUs reading the bridge's registers (CPUID, the timebase) and storing what they
 *   read: I/O cycles with the bridge's per-CPU state, paused and made.
 * - fast_pair_matches_exact_ipi_wai: CPU 0 sending IPIs, CPU 1 waking from WAI, acknowledging and waiting again: the
 *   pair going from two cores to one and back.
 * - fast_pair_matches_exact_park_run1: CPU 0 parking CPU 1, holding it in reset and starting it again, round after
 *   round, while CPU 1 runs: an instruction under way dropped or finished.
 * - fast_pair_matches_exact_frames: the busy loop run a video frame at a time, so the run loop's budget ends with a
 *   core part-way through an instruction.
 *
 * - cpu1_lock_by_address: the machine file's lock=address (CpuPair::set_lock_by_address(), an emulator's option for
 *   OODOS BENCH, ooe-6502 issue 123). (a) cpu1_inc_lock's drifting INCs on one counter still total 30,000 with it on:
 *   fails if the lock by address lets the other CPU's locked read of a held byte through (an update lost). (b) CPU 0
 *   INCs its own word while CPU 1 INCs another: with it on, CPU 0 does as many as beside a CPU 1 in WAI, and with it
 *   off, fewer: fails if the option is not read from the line, or refuses cycles to other bytes. Two runs compared,
 *   no count pinned.
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "bus_trace.h"
#include "cpu_pair.h"
#include "cycle_profiler.h"
#include "debugger816.h"
#include "dma_controller.h"
#include "machine.h"
#include "oo2_bridge.h"
#include "ooe/test_api.h"

#include <cstdio>
#include <fstream>
#include <functional>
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
    /// `by_address`: CPU 1's line ends lock=address (CpuPair::set_lock_by_address()).
    std::string machine(bool bootsel, bool by_address = false)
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
        replace("cpu          w65c816s\n", std::string("cpu          w65c816s\ncpu          w65c816s  name=cpu1") +
                                                 (by_address ? "  lock=address" : "") + "\n");
        const std::string path = scratch.file(std::string(bootsel ? "dual-bootsel" : "dual") +
                                              (by_address ? "-by-address" : "") + ".machine");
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

        /// `exact`: the pair's exact mode, E6's replay (Session::set_pair_exact(), ooe-6502 issue 123). `by_address`: the
        /// lock by address (the machine file's lock=address).
        Dual(const std::vector<uint8_t> &cpu0, const std::vector<uint8_t> &cpu1,
             const std::vector<std::pair<uint32_t, std::vector<uint8_t>>> &data = {},
             CycleObserver *observer = nullptr, bool exact = false, bool by_address = false)
        {
            rig.set_cpu1(true);
            rig.set_observer(observer); // before load(): the reset is seen too
            ok = rig.load(machine(true, by_address));
            if (!ok)
            {
                std::printf("  %s\n", rig.error().c_str());
                return;
            }
            rig.session().set_pair_exact(exact);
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
    // INC $4000, 16 bits: one locked read-modify-write. CPU 0's loop has a NOP more than CPU 1's (issue 115), so the two
    // drift against each other and their INCs meet: in step, cycle for cycle, they never would, lock or none.
    constexpr uint16_t CPU0_LOOP = 0x2800;
    const std::vector<uint8_t> loop =
        count_loop({0xEE, static_cast<uint8_t>(COUNTER), static_cast<uint8_t>(COUNTER >> 8)});
    const std::vector<uint8_t> loop0 =
        count_loop({0xEA, 0xEE, static_cast<uint8_t>(COUNTER), static_cast<uint8_t>(COUNTER >> 8)}); // nop; inc
    Dual m(start_cpu1(CPU0_LOOP), loop, {{COUNTER, {0, 0, 0, 0}}, {CPU0_LOOP, loop0}}); // CPU 0's, once CPU 1 is going
    REQUIRE(m.ok);
    REQUIRE(m.rig.run_until([&](const Rig &) { return m.word(DONE) == 2; }, ms(200), cpu_cycles(1000)));
    CHECK(m.rig.cpu1_started());
    CHECK_EQ(m.word(COUNTER), 30000);
}

TEST(cpu1_dma_waits_lock)
{
    // CPU 1 adds to a counter with INC, without end. CPU 0 sets the counter to 0, has DMA copy $8000 over it (RAM to
    // RAM), runs its own INC on another word a while (longer each round, so the copy lands at a new place in CPU 1's
    // loop), and keeps the counter's high byte once the copy is done: $80 if the copy's write stood, 0 if INC's
    // write took it back. 24 rounds.
    using D = DmaController;
    constexpr uint32_t DMA = 0xF88000, SOURCE = 0x005000, OWN = 0x004100, KEPT = 0x004200;
    constexpr unsigned ROUNDS = 24;
    const auto lo = [](uint32_t a) { return static_cast<uint8_t>(a); };
    const auto mid = [](uint32_t a) { return static_cast<uint8_t>(a >> 8); };
    std::vector<uint8_t> cpu1 = {0x18, 0xFB, 0xC2, 0x30}; // clc; xce; rep #$30
    cpu1 += {0xEE, lo(COUNTER), mid(COUNTER), 0x80, 0xFB}; // inc COUNTER (16 bits, locked); bra back
    std::vector<uint8_t> cpu0 = start_cpu1(0);
    const auto main0 = static_cast<uint16_t>(CPU0_START + cpu0.size());
    cpu0[cpu0.size() - 2] = lo(main0); // its jmp: to what follows
    cpu0[cpu0.size() - 1] = mid(main0);
    cpu0 += {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20}; // clc; xce; rep #$10; sep #$20: A 8 bits, X and Y 16
    cpu0 += store(DMA + D::CONTROL, 0x71);        // on, no burst limit
    cpu0 += store(DMA + D::CARD, D::CARD_NONE);
    cpu0 += {0xA0, 0x00, 0x00}; // ldy #0: the round
    const size_t round = cpu0.size();
    cpu0 += store(COUNTER, 0x00);
    cpu0 += store(COUNTER + 1, 0x00);
    for (unsigned i = 0; i < 3; ++i)
    {
        cpu0 += store(DMA + D::ADDR + i, static_cast<uint8_t>(SOURCE >> 8 * i));
        cpu0 += store(DMA + D::DEST + i, static_cast<uint8_t>(COUNTER >> 8 * i));
    }
    cpu0 += store(DMA + D::COUNT, 0x02);
    cpu0 += store(DMA + D::COUNT + 1, 0x00);
    cpu0 += store(DMA + D::MODE, D::MEM_TO_MEM);
    cpu0 += {0xBB}; // tyx: this round's wait
    cpu0 += store(DMA + D::CTRL, D::ENABLE | D::REQ);
    cpu0 += {0xEE, lo(OWN), mid(OWN), 0xCA, 0x10, 0xFA}; // inc OWN (locked); dex; bpl
    cpu0 += {0xAF, lo(DMA + D::STATUS), mid(DMA + D::STATUS), static_cast<uint8_t>(DMA >> 16), 0x29, 0x01, 0xF0, 0xF8};
    cpu0 += store(DMA + D::STATUS, 0x01); // the terminal count seen: cleared
    cpu0 += {0xAD, lo(COUNTER + 1), mid(COUNTER + 1), 0x99, lo(KEPT), mid(KEPT)}; // lda COUNTER+1; sta KEPT,y
    cpu0 += {0xC8, 0xC0, lo(ROUNDS), mid(ROUNDS)};                               // iny; cpy #ROUNDS
    const auto back = static_cast<int>(round) - static_cast<int>(cpu0.size() + 5);
    cpu0 += {0xF0, 0x03, 0x82, static_cast<uint8_t>(back), static_cast<uint8_t>(back >> 8)}; // beq +3; brl round
    cpu0 += {0xDB};                                                                         // stp
    Dual m(cpu0, cpu1, {{COUNTER, {0x00, 0x00}}, {SOURCE, {0x00, 0x80}}});
    REQUIRE(m.ok);
    REQUIRE(m.rig.run_until([](const Rig &r) { return r.stopped(); }, ms(100), cpu_cycles(1000)));
    CHECK(m.rig.cpu1_started());
    unsigned stood = 0;
    for (unsigned i = 0; i < ROUNDS; ++i)
        stood += m.rig.peek_physical(KEPT + i) == 0x80;
    CHECK_EQ(stood, ROUNDS);
    CHECK(m.word(OWN) != 0); // CPU 0's own INC ran
}

TEST(cpu1_torn_word)
{
    // CPU 0 writes a 16-bit word, $0000 then $FFFF and round again, without the lock: PEA, whose two writes are the
    // high byte then the low (a push's order), with S put at the word each time. CPU 1 reads it with LDA, the low byte
    // then the high, until it sees one half-written ($00FF or $FF00), which it keeps, then flags and stops. The two
    // CPUs' cycles alternate on the card, so CPU 1's read can fall between the push's two writes. (A STA's writes
    // are low byte first, as LDA's reads are: in step, cycle for cycle, they can't tear one another.)
    constexpr uint32_t WORD = 0x004000, TORN = 0x004100, SEEN = 0x004102;
    const auto lo = [](uint32_t a) { return static_cast<uint8_t>(a); };
    const auto mid = [](uint32_t a) { return static_cast<uint8_t>(a >> 8); };
    std::vector<uint8_t> cpu0 = start_cpu1(0);
    const auto main0 = static_cast<uint16_t>(CPU0_START + cpu0.size());
    cpu0[cpu0.size() - 2] = lo(main0); // its jmp: to what follows
    cpu0[cpu0.size() - 1] = mid(main0);
    cpu0 += {0x18, 0xFB, 0xC2, 0x30};            // clc; xce; rep #$30
    cpu0 += {0xA9, lo(WORD + 1), mid(WORD + 1)}; // lda #WORD+1
    cpu0 += {0x1B, 0xF4, 0x00, 0x00};            // tcs; pea $0000
    cpu0 += {0x1B, 0xF4, 0xFF, 0xFF};            // tcs; pea $FFFF
    cpu0 += {0x80, static_cast<uint8_t>(-10)};   // bra to the first tcs
    std::vector<uint8_t> cpu1 = {0x18, 0xFB, 0xC2, 0x30}; // clc; xce; rep #$30
    cpu1 += {0xAD, lo(WORD), mid(WORD)};                  // lda WORD
    cpu1 += {0xC9, 0xFF, 0x00, 0xF0, 0x07};               // cmp #$00FF; beq kept
    cpu1 += {0xC9, 0x00, 0xFF, 0xF0, 0x02};               // cmp #$FF00; beq kept
    cpu1 += {0x80, static_cast<uint8_t>(-15)};            // bra to the lda
    cpu1 += {0x8D, lo(TORN), mid(TORN)};                  // kept: sta TORN
    cpu1 += {0xA9, 0x01, 0x00, 0x8D, lo(SEEN), mid(SEEN)}; // lda #1; sta SEEN
    cpu1 += {0xDB};                                       // stp
    Dual m(cpu0, cpu1, {{WORD, {0, 0}}, {TORN, {0, 0, 0, 0}}});
    REQUIRE(m.ok);
    CHECK(m.rig.run_until([&](const Rig &) { return m.word(SEEN) == 1; }, ms(20), cpu_cycles(100)));
    CHECK(m.rig.cpu1_started());
    const uint16_t torn = m.word(TORN);
    std::printf("  CPU 1 read $%04X\n", torn);
    CHECK(torn == 0x00FF || torn == 0xFF00);
}

TEST(cpu1_lock_held_across_cpu0)
{
    // CPU 0 runs locked INCs on its own word, one after another, without end: its lock taken and let go every few
    // cycles. CPU 1 sets the counter to 0, has DMA copy over it (RAM to RAM) words of $8000 that end on the counter,
    // more of them each round (so the last lands at a new place in its loop), and adds to the counter with INC (16
    // bits, locked) until the copy is done, then keeps the counter's high byte: $80 if the copy's write stood, 0 if
    // INC's write took it back. 24 rounds. With the cores interleaved, CPU 0's cycles fall inside CPU 1's INC, CPU 0's
    // lock let go just before; that must not let DMA's write in.
    using D = DmaController;
    constexpr uint32_t DMA = 0xF88000, SOURCE = 0x005000, OWN = 0x004100, KEPT = 0x004200, FINISHED = 0x004300,
                       TWICE = 0x004400;
    constexpr unsigned ROUNDS = 24;
    const auto lo = [](uint32_t a) { return static_cast<uint8_t>(a); };
    const auto mid = [](uint32_t a) { return static_cast<uint8_t>(a >> 8); };
    const auto hi = [](uint32_t a) { return static_cast<uint8_t>(a >> 16); };
    std::vector<uint8_t> cpu0 = start_cpu1(0);
    const auto main0 = static_cast<uint16_t>(CPU0_START + cpu0.size());
    cpu0[cpu0.size() - 2] = lo(main0); // its jmp: to what follows
    cpu0[cpu0.size() - 1] = mid(main0);
    cpu0 += {0x18, 0xFB, 0xC2, 0x30};              // clc; xce; rep #$30
    cpu0 += {0xEE, lo(OWN), mid(OWN), 0x80, 0xFB}; // inc OWN (16 bits, locked); bra back
    std::vector<uint8_t> cpu1 = {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20}; // clc; xce; rep #$10; sep #$20
    cpu1 += store(DMA + D::CONTROL, 0x71);                           // on, no burst limit
    cpu1 += store(DMA + D::CARD, D::CARD_NONE);
    cpu1 += {0xA0, 0x00, 0x00}; // ldy #0: the round
    const size_t round = cpu1.size();
    cpu1 += store(COUNTER, 0x00);
    cpu1 += store(COUNTER + 1, 0x00);
    for (unsigned i = 0; i < 3; ++i)
        cpu1 += store(DMA + D::ADDR + i, static_cast<uint8_t>(SOURCE >> 8 * i));
    cpu1 += {0xC2, 0x20, 0x98, 0x0A, 0x8D, lo(TWICE), mid(TWICE)}; // rep #$20; tya; asl a; sta TWICE: 2 x the round
    cpu1 += {0xA9, lo(COUNTER), mid(COUNTER), 0x38, 0xED, lo(TWICE), mid(TWICE)}; // lda #COUNTER; sec; sbc TWICE
    cpu1 += {0x8F, lo(DMA + D::DEST), mid(DMA + D::DEST), hi(DMA + D::DEST)};    // sta DEST: the counter, less that
    cpu1 += {0xAD, lo(TWICE), mid(TWICE), 0x1A, 0x1A};                            // lda TWICE; inc a; inc a
    cpu1 += {0x8F, lo(DMA + D::COUNT), mid(DMA + D::COUNT), hi(DMA + D::COUNT)}; // sta COUNT: to the counter's end
    cpu1 += {0xE2, 0x20};                                                         // sep #$20
    cpu1 += store(DMA + D::DEST + 2, static_cast<uint8_t>(COUNTER >> 16));
    cpu1 += store(DMA + D::MODE, D::MEM_TO_MEM);
    cpu1 += store(DMA + D::CTRL, D::ENABLE | D::REQ);
    cpu1 += {0xC2, 0x20};                      // rep #$20: A 16 bits
    cpu1 += {0xEE, lo(COUNTER), mid(COUNTER)}; // inc COUNTER (locked)
    cpu1 += {0xAF, lo(DMA + D::STATUS), mid(DMA + D::STATUS), hi(DMA + D::STATUS)};
    cpu1 += {0x29, 0x01, 0x00, 0xF0, 0xF4}; // and #1; beq to the inc
    cpu1 += {0xE2, 0x20};                   // sep #$20
    cpu1 += store(DMA + D::STATUS, 0x01);   // the terminal count seen: cleared
    cpu1 += {0xAD, lo(COUNTER + 1), mid(COUNTER + 1), 0x99, lo(KEPT), mid(KEPT)}; // lda COUNTER+1; sta KEPT,y
    cpu1 += {0xC8, 0xC0, lo(ROUNDS), mid(ROUNDS)};                               // iny; cpy #ROUNDS
    const auto back = static_cast<int>(round) - static_cast<int>(cpu1.size() + 5);
    cpu1 += {0xF0, 0x03, 0x82, static_cast<uint8_t>(back), static_cast<uint8_t>(back >> 8)}; // beq +3; brl round
    cpu1 += store(FINISHED, 0x01);
    cpu1 += {0xDB}; // stp
    std::vector<uint8_t> words;
    for (unsigned i = 0; i <= ROUNDS; ++i)
        words += {0x00, 0x80};
    Dual m(cpu0, cpu1, {{COUNTER, {0x00, 0x00}}, {SOURCE, words}, {FINISHED, {0x00}}});
    REQUIRE(m.ok);
    REQUIRE(m.rig.run_until([](const Rig &r) { return r.peek_physical(FINISHED) == 1; }, ms(100), cpu_cycles(1000)));
    unsigned stood = 0;
    for (unsigned i = 0; i < ROUNDS; ++i)
        stood += m.rig.peek_physical(KEPT + i) == 0x80;
    CHECK_EQ(stood, ROUNDS);
    CHECK(m.word(OWN) != 0); // CPU 0's INC ran
}

TEST(cpu1_dma_after_stop)
{
    // CPU 1 runs locked INCs, 32 in a row, without end, so it stops just after one's locked write. CPU 0 lets it run a
    // while, then stops it (PARK1, waiting for PARKED; or RUN1 cleared), then has DMA copy two bytes RAM to RAM and
    // waits for the terminal count. Guards DMA's RAM writes held for ever on a CPU that has stopped (R122-1: the lock
    // seen from its last cycle's MLB, which no later cycle of its clears).
    using D = DmaController;
    constexpr uint32_t DMA = 0xF88000, COUNT = 0x004000, SOURCE = 0x005000, DEST = 0x005100, FINISHED = 0x004300;
    const auto lo = [](uint32_t a) { return static_cast<uint8_t>(a); };
    const auto mid = [](uint32_t a) { return static_cast<uint8_t>(a >> 8); };
    const auto hi = [](uint32_t a) { return static_cast<uint8_t>(a >> 16); };
    std::vector<uint8_t> cpu1 = {0x18, 0xFB, 0xC2, 0x30}; // clc; xce; rep #$30
    for (unsigned i = 0; i < 32; ++i)
        cpu1 += {0xEE, lo(COUNT), mid(COUNT)};          // inc COUNT (16 bits, locked)
    cpu1 += {0x80, static_cast<uint8_t>(-(32 * 3 + 2))}; // bra to the first
    for (const bool park : {true, false})
    {
        std::printf("  CPU 1 %s\n", park ? "parked" : "held in reset (RUN1 cleared)");
        std::vector<uint8_t> cpu0 = start_cpu1(0);
        const auto main0 = static_cast<uint16_t>(CPU0_START + cpu0.size());
        cpu0[cpu0.size() - 2] = lo(main0); // its jmp: to what follows
        cpu0[cpu0.size() - 1] = mid(main0);
        cpu0 += {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20};    // clc; xce; rep #$10; sep #$20: A 8 bits, X and Y 16
        cpu0 += {0xA2, 0xD0, 0x07, 0xCA, 0xD0, 0xFD};    // ldx #2000; dex; bne: CPU 1 in its INCs
        cpu0 += store(NB + B::CPUCTL, park ? B::CPU_RUN1 | B::CPU_PARK1 : 0);
        if (park) // lda CPUCTL; and #PARKED; beq back
            cpu0 += {0xAF, lo(NB + B::CPUCTL), mid(NB + B::CPUCTL), hi(NB + B::CPUCTL), 0x29, B::CPU_PARKED, 0xF0, 0xF8};
        cpu0 += store(DMA + D::CONTROL, 0x71); // on, no burst limit
        cpu0 += store(DMA + D::CARD, D::CARD_NONE);
        for (unsigned i = 0; i < 3; ++i)
        {
            cpu0 += store(DMA + D::ADDR + i, static_cast<uint8_t>(SOURCE >> 8 * i));
            cpu0 += store(DMA + D::DEST + i, static_cast<uint8_t>(DEST >> 8 * i));
        }
        cpu0 += store(DMA + D::COUNT, 0x02);
        cpu0 += store(DMA + D::COUNT + 1, 0x00);
        cpu0 += store(DMA + D::MODE, D::MEM_TO_MEM);
        cpu0 += store(DMA + D::CTRL, D::ENABLE | D::REQ);
        cpu0 += {0xAF, lo(DMA + D::STATUS), mid(DMA + D::STATUS), hi(DMA + D::STATUS), 0x29, 0x01, 0xF0, 0xF8};
        cpu0 += store(FINISHED, 0x01);
        cpu0 += {0xDB}; // stp
        Dual m(cpu0, cpu1, {{COUNT, {0, 0}}, {SOURCE, {0x5A, 0xA5}}, {DEST, {0, 0}}, {FINISHED, {0}}});
        REQUIRE(m.ok);
        CHECK(m.rig.run_until([](const Rig &r) { return r.peek_physical(FINISHED) == 1; }, ms(20)));
        CHECK_EQ(m.word(DEST), 0xA55A);
        CHECK(m.word(COUNT) != 0); // CPU 1's INCs ran
    }
}

TEST(cpu0_reads_before_cpu1_write_lands)
{
    // CPU 1 stores a new value to a flag over and over (inc a; sta; bra: 9 cycles); CPU 0 reads it over and over
    // (lda; bra: 7), so the two drift and CPU 0's read falls in every place against CPU 1's write. Where CPU 0's read
    // is its cycle right after CPU 1's write (the next in the bus's order), it gets what was there before: section 4,
    // CPU 0's read first, then CPU 1's write lands. Guards that order inside instructions being lost (the write
    // landing at once).
    constexpr uint32_t FLAG = 0x004000;
    struct Seen
    {
        bool cpu1, write, flag; // CPU 1's, a write, the flag's
        uint8_t data;
    };
    struct Watch final : CycleObserver
    {
        std::vector<Seen> seen; // every CPU cycle, in the bus's order
        void on_cycle(const BusCycle &c) override
        {
            if (!c.dma)
                seen.push_back({(c.status & BusCycle::STATUS_CPU1) != 0, c.write,
                                c.addr == static_cast<uint16_t>(FLAG) && c.bank == 0, c.data});
        }
    } watch;
    const auto lo = [](uint32_t a) { return static_cast<uint8_t>(a); };
    const auto mid = [](uint32_t a) { return static_cast<uint8_t>(a >> 8); };
    std::vector<uint8_t> cpu0 = start_cpu1(0);
    const auto main0 = static_cast<uint16_t>(CPU0_START + cpu0.size());
    cpu0[cpu0.size() - 2] = lo(main0); // its jmp: to what follows
    cpu0[cpu0.size() - 1] = mid(main0);
    cpu0 += {0xAD, lo(FLAG), mid(FLAG), 0x80, 0xFB}; // lda FLAG; bra back
    const std::vector<uint8_t> cpu1 = {0x1A, 0x8D, lo(FLAG), mid(FLAG), 0x80, 0xFA}; // inc a; sta FLAG; bra back
    Dual m(cpu0, cpu1, {{FLAG, {0}}}, &watch);
    REQUIRE(m.ok);
    m.rig.run_for(ms(2));
    m.rig.set_observer(nullptr);
    CHECK(m.rig.cpu1_started());
    unsigned next_reads = 0, old_seen = 0;
    uint8_t value = 0; // the flag's, as written
    for (size_t i = 0; i + 1 < watch.seen.size(); ++i)
    {
        const Seen &a = watch.seen[i];
        if (!a.flag || !a.write)
            continue;
        const uint8_t before = value;
        value = a.data;
        const Seen &b = watch.seen[i + 1];
        if (a.cpu1 && b.flag && !b.cpu1 && !b.write)
        {
            ++next_reads;
            old_seen += b.data == before;
        }
    }
    std::printf("  CPU 0 read the flag in its cycle right after CPU 1's write %u times\n", next_reads);
    REQUIRE(next_reads > 0);
    CHECK_EQ(old_seen, next_reads);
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

// ---- CPU 1 in the debugger and the apps (ooe-6502 issue 114) ---------------------------------------------------------

namespace
{
    constexpr uint16_t CPU0_LOOP = CPU0_START + 0x40; ///< CPU 0's loop, after its start (A12 clear)
    /// iny; bra back: CPU 0's loop. inx; bra back: CPU 1's. Each instruction moves a register (PC at least).
    const std::vector<uint8_t> LOOP0 = {0xC8, 0x80, 0xFD}, LOOP1 = {0xE8, 0x80, 0xFD};
    /// CPU 1's PC one instruction of LOOP1 after `r`'s: inx at $3000, then bra at $3001 back to it.
    uint16_t loop1_after(const Registers816 &r)
    {
        return static_cast<uint16_t>(r.pc) == CPU1_START ? CPU1_START + 1 : CPU1_START;
    }

    /// CPU 0's program: `before`, CPU 1 started, then its loop at CPU0_LOOP.
    std::vector<uint8_t> cpu0_program(const std::vector<uint8_t> &before = {})
    {
        std::vector<uint8_t> v = before;
        v += start_cpu1(CPU0_LOOP);
        v.resize(CPU0_LOOP - CPU0_START, 0xEA); // nop up to the loop
        v += LOOP0;
        return v;
    }

    bool same(const Registers816 &a, const Registers816 &b)
    {
        return a.pc == b.pc && a.a == b.a && a.x == b.x && a.y == b.y && a.s == b.s && a.d == b.d && a.dbr == b.dbr &&
               a.pbr == b.pbr && a.p == b.p && a.e == b.e;
    }
} // namespace

TEST(debug_step_cpu1)
{
    // The emulator's own wiring (apps/emu): the machine, CPU 0, the pair and the debugger on them.
    MachineOptions options;
    options.cpu1 = true;
    std::string error;
    std::unique_ptr<Machine> dual = Machine::load(machine(true), options, error);
    if (!dual)
        std::printf("  %s\n", error.c_str());
    REQUIRE(dual);
    REQUIRE(dual->cpu1());
    Decoder &bus = dual->bus();
    Cpu65816 cpu(bus);
    CpuPair pair(cpu, bus);
    Symbols symbols;
    Debugger816 debugger(cpu, bus, symbols);
    debugger.set_pair(&pair);
    const std::vector<uint8_t> cpu0 = cpu0_program();
    for (size_t i = 0; i < cpu0.size(); ++i)
        bus.write_physical(CPU0_START + static_cast<uint32_t>(i), cpu0[i]);
    for (size_t i = 0; i < LOOP1.size(); ++i)
        bus.write_physical(CPU1_START + static_cast<uint32_t>(i), LOOP1[i]);
    bus.write_physical(0x00FFFC, static_cast<uint8_t>(CPU0_START));
    bus.write_physical(0x00FFFD, static_cast<uint8_t>(CPU0_START >> 8));
    bus.reset();
    cpu.reset();
    pair.reset();

    // Both in their loops, then to where the rule has CPU 1 next.
    for (unsigned i = 0; i < 2000 && !(pair.started() && pair.core(1).regs().x >= 4 && pair.next() == 1); ++i)
    {
        pair.step();
        pair.home();
    }
    REQUIRE(pair.started());
    REQUIRE(pair.next() == 1);
    CHECK(debugger.command("cpu 1").find("CPU 1: ") == 0);
    CHECK_EQ(debugger.prompt(), std::string("debug cpu1> "));
    const Registers816 cpu0_before = pair.core(0).regs(), cpu1_before = pair.core(1).regs();
    debugger.command("s");
    CHECK(same(pair.core(0).regs(), cpu0_before)); // CPU 0 not stepped
    CHECK(!same(pair.core(1).regs(), cpu1_before)); // CPU 1 made its instruction
    CHECK(pair.core(1).regs().pc != cpu1_before.pc);

    // CPU 0 next: CPU 0 runs first, as the rule gives it, and the step ends once CPU 1 has made one.
    for (unsigned i = 0; i < 16 && pair.next() != 0; ++i)
    {
        pair.step();
        pair.home();
    }
    REQUIRE(pair.next() == 0);
    const Registers816 cpu1_then = pair.core(1).regs();
    debugger.command("s");
    CHECK_EQ(pair.core(1).regs().pc, loop1_after(cpu1_then));

    // The apps' path: Session::step_cpu(1), the panel halted.
    Dual m(cpu0_program(), LOOP1);
    REQUIRE(m.ok);
    REQUIRE(m.rig.run_until([](const Rig &r) { return r.cpu1_started(); }, ms(50)));
    m.rig.run_for(ms(1));
    Session &session = m.rig.session();
    session.set_panel(true, false);
    m.rig.run(100);
    REQUIRE(session.halted());
    for (unsigned k = 0; k < 4; ++k) // either order of the rule's
    {
        const Registers816 before = session.regs816(1);
        session.step_cpu(1);
        CHECK_EQ(session.regs816(1).pc, loop1_after(before));
        CHECK(session.halted());
    }
}

TEST(trace_names_cpu)
{
    const std::string path = scratch.file("dual.trace");
    std::FILE *out = std::fopen(path.c_str(), "w");
    REQUIRE(out);
    {
        Dual m(cpu0_program(), LOOP1);
        REQUIRE(m.ok);
        BusTrace trace(out, m.rig.session().machine().bus(), "cpu w65c816s");
        trace.set_cpu1(true);
        m.rig.set_observer(&trace);
        REQUIRE(m.rig.run_until([](const Rig &r) { return r.cpu1_started(); }, ms(50)));
        m.rig.run_for(ms(1)); // both in their loops a while
        m.rig.set_observer(nullptr);
    }
    std::fclose(out);

    std::ifstream in(path);
    uint64_t last[2] = {0, 0};
    unsigned lines[2] = {0, 0}, bad = 0, backwards = 0, misplaced = 0;
    for (std::string line; std::getline(in, line);)
    {
        if (line.empty() || line[0] == '#')
            continue;
        std::istringstream f(line);
        std::string cycle, addr, data, rw, sig, module, cpu, more;
        f >> cycle >> addr >> data >> rw >> sig >> module >> cpu;
        if (cpu != "0" && cpu != "1")
        {
            if (++bad <= 3)
                std::printf("  no CPU field: '%s'\n", line.c_str());
            continue;
        }
        const unsigned n = cpu == "1" ? 1u : 0u;
        const uint64_t c = std::stoull(cycle);
        if (lines[n] && c < last[n] && ++backwards <= 3)
            std::printf("  CPU %u's cycles go back: %llu after %llu\n", n, static_cast<unsigned long long>(c),
                        static_cast<unsigned long long>(last[n]));
        last[n] = c;
        ++lines[n];
        // An opcode fetch is its own CPU's: CPU 1's program at $3000, CPU 0's below it.
        const unsigned long a = std::stoul(addr, nullptr, 16);
        if (sig[0] == 'S' && (n == 1) != (a >= CPU1_START && a < CPU1_START + LOOP1.size()) && ++misplaced <= 3)
            std::printf("  CPU %u's fetch at %s\n", n, addr.c_str());
    }
    CHECK_EQ(bad, 0u);
    CHECK_EQ(backwards, 0u);
    CHECK_EQ(misplaced, 0u);
    CHECK(lines[0] > 0);
    CHECK(lines[1] > 0);
}

TEST(monsel_lights)
{
    for (const uint8_t monsel : {B::MONSEL_CPU1, B::MONSEL_NONE})
    {
        std::printf("  MONSEL %u\n", monsel);
        Dual m(cpu0_program(store(NB + B::MONSEL, monsel)), LOOP1);
        REQUIRE(m.ok);
        m.rig.session().set_lights(true);
        REQUIRE(m.rig.run_until([](const Rig &r) { return r.cpu1_started(); }, ms(50)));
        m.rig.run(100);
        (void)m.rig.session().lights(); // from here: both CPUs in their loops
        m.rig.run_for(ms(1));
        const ConsoleCard::Lights l = m.rig.session().lights();
        std::printf("  A12 %.3f, A13 %.3f over %llu cycles\n", static_cast<double>(l.addr[12]),
                    static_cast<double>(l.addr[13]), static_cast<unsigned long long>(l.cycles));
        if (monsel == B::MONSEL_CPU1)
        {
            CHECK(l.cycles > 0);
            CHECK(l.addr[12] > 0.5f); // CPU 1's fetches at $3000-$3002: A12 set in every one
        }
        else
        {
            CHECK_EQ(l.addr[12], 0.0f); // no RAM cycle of either CPU's on the backplane
            CHECK_EQ(l.addr[13], 0.0f);
        }
    }
}

TEST(profiler_per_cpu)
{
    CycleProfiler profiler; // before the Rig: it outlives the machine it watches
    Dual m(cpu0_program(), LOOP1, {}, &profiler);
    REQUIRE(m.ok);
    REQUIRE(m.rig.run_until([](const Rig &r) { return r.cpu1_started(); }, ms(50)));
    m.rig.run_for(ms(1));
    profiler.catch_up();
    const CycleProfiler *cpu1 = profiler.cpu1();
    REQUIRE(cpu1 != nullptr);
    std::printf("  CPU 0: %llu of %llu cycles; CPU 1: %llu of %llu\n", static_cast<unsigned long long>(profiler.total()),
                static_cast<unsigned long long>(m.rig.cycles(0)), static_cast<unsigned long long>(cpu1->total()),
                static_cast<unsigned long long>(m.rig.cycles(1)));
    CHECK(profiler.total() > 0);
    CHECK(profiler.total() <= m.rig.cycles(0)); // a wrapped count is near 2^64
    CHECK(cpu1->total() > 0);
    CHECK(cpu1->total() <= m.rig.cycles(1));
    // Each CPU's instructions in its own profile only.
    CHECK(cpu1->instruction(CPU1_START).executions > 0);
    CHECK_EQ(profiler.instruction(CPU1_START).executions, 0u);
    CHECK(profiler.instruction(CPU0_LOOP).executions > 0);
    CHECK_EQ(cpu1->instruction(CPU0_LOOP).executions, 0u);
}

// ---- the resumable cores against E6's replay (ooe-6502 issue 123) ----------------------------------------------------

namespace
{
    /// Every bus cycle, in order, as one FNV-1a digest, and how many.
    struct Digest final : CycleObserver
    {
        uint64_t h{0xcbf29ce484222325ULL};
        uint64_t n{0};
        void mix(uint64_t v)
        {
            for (int i = 0; i < 8; ++i)
            {
                h ^= (v >> (8 * i)) & 0xFF;
                h *= 0x100000001b3ULL;
            }
        }
        void on_cycle(const BusCycle &c) override
        {
            mix(c.cycle);
            mix(static_cast<uint64_t>(c.bank) << 16 | c.addr);
            mix(static_cast<uint64_t>(c.data) | static_cast<uint64_t>(c.status) << 8 |
                static_cast<uint64_t>(c.write) << 16 | static_cast<uint64_t>(c.sync) << 17 |
                static_cast<uint64_t>(c.vector_pull) << 18);
            ++n;
        }
    };

    /// What a run ends with: the cycles' digest, bank 0's RAM, and each CPU's registers and count.
    struct Outcome
    {
        uint64_t trace{0}, cycles_seen{0}, ram{0};
        Registers816 r0{}, r1{};
        uint64_t c0{0}, c1{0};
        bool cpu1_ran{false};
    };

    using Data = std::vector<std::pair<uint32_t, std::vector<uint8_t>>>;

    Outcome outcome_of(bool exact, const std::vector<uint8_t> &cpu0, const std::vector<uint8_t> &cpu1, const Data &data,
                       const std::function<void(Rig &)> &run)
    {
        Digest d;
        Dual m(cpu0, cpu1, data, &d, exact);
        Outcome o;
        if (!m.ok)
            return o;
        run(m.rig);
        o.trace = d.h;
        o.cycles_seen = d.n;
        Digest ram;
        for (uint32_t a = 0; a < 0x10000; ++a)
            ram.mix(m.rig.peek_physical(a));
        o.ram = ram.h;
        o.r0 = m.rig.regs816(0);
        o.r1 = m.rig.regs816(1);
        o.c0 = m.rig.cycles(0);
        o.c1 = m.rig.cycles(1);
        o.cpu1_ran = m.rig.cpu1_started() || o.c1 != 0;
        return o;
    }

    /// The program run by the resumable cores and by E6's replay: everything the same.
    void check_matches_exact(const std::vector<uint8_t> &cpu0, const std::vector<uint8_t> &cpu1, const Data &data,
                             const std::function<void(Rig &)> &run)
    {
        const Outcome fast = outcome_of(false, cpu0, cpu1, data, run);
        const Outcome exact = outcome_of(true, cpu0, cpu1, data, run);
        std::printf("  %llu cycles seen\n", static_cast<unsigned long long>(exact.cycles_seen));
        CHECK(exact.cpu1_ran); // the comparison is of two CPUs' cycles
        CHECK_EQ(fast.cycles_seen, exact.cycles_seen);
        CHECK(fast.trace == exact.trace);
        CHECK(fast.ram == exact.ram);
        CHECK(same(fast.r0, exact.r0));
        CHECK(same(fast.r1, exact.r1));
        CHECK_EQ(fast.c0, exact.c0);
        CHECK_EQ(fast.c1, exact.c1);
    }

    /// The bench's busy loop (E1's): native, S at $01FF, D 0; round the data at `data` a word at a time, adding 1 to
    /// each, an INC beside it and a JSR to a small routine, 32 words a round, without end.
    std::vector<uint8_t> busy_loop(uint16_t at, uint16_t data)
    {
        const auto lo = [](unsigned v) { return static_cast<uint8_t>(v); };
        const auto hi = [](unsigned v) { return static_cast<uint8_t>(v >> 8); };
        std::vector<uint8_t> v = {0x18, 0xFB, 0xC2, 0x30, 0xA2, 0xFF, 0x01, 0x9A, 0xA9, 0x00, 0x00, 0x5B};
        const unsigned top = at + static_cast<unsigned>(v.size());
        v += {0xA0, 0x00, 0x00}; // ldy #0
        const unsigned inner = at + static_cast<unsigned>(v.size());
        v += {0xB9, lo(data), hi(data), 0x69, 0x01, 0x00, 0x99, lo(data), hi(data)}; // lda data,y; adc #1; sta data,y
        v += {0xEE, lo(data + 0x100u), hi(data + 0x100u)};                         // inc data+$100
        const unsigned sub = at + static_cast<unsigned>(v.size()) + 12;
        v += {0x20, lo(sub), hi(sub), 0xC8, 0xC8, 0xC0, 0x40, 0x00}; // jsr sub; iny; iny; cpy #$40
        v.push_back(0xD0);
        v.push_back(lo(inner - (at + static_cast<unsigned>(v.size()) + 1))); // bne inner
        v.push_back(0x80);
        v.push_back(lo(top - (at + static_cast<unsigned>(v.size()) + 1))); // bra top
        v += {0xA5, 0x10, 0x60};                                           // sub: lda $10; rts
        return v;
    }
    constexpr uint16_t BUSY0 = 0x4000;
} // namespace

TEST(fast_pair_matches_exact_e1_loop)
{
    check_matches_exact(start_cpu1(BUSY0), busy_loop(CPU1_START, 0x7000), {{BUSY0, busy_loop(BUSY0, 0x6000)}},
                        [](Rig &r) { r.run_for(ms(3)); });
}

TEST(fast_pair_matches_exact_shared_word)
{
    // cpu1_torn_word's: CPU 0 PEAs $0000 and $FFFF over a word, CPU 1 reads it until it sees one half-written.
    constexpr uint32_t WORD = 0x004000, TORN = 0x004100, SEEN = 0x004102;
    const auto lo = [](uint32_t a) { return static_cast<uint8_t>(a); };
    const auto mid = [](uint32_t a) { return static_cast<uint8_t>(a >> 8); };
    std::vector<uint8_t> cpu0 = start_cpu1(0);
    const auto main0 = static_cast<uint16_t>(CPU0_START + cpu0.size());
    cpu0[cpu0.size() - 2] = lo(main0);
    cpu0[cpu0.size() - 1] = mid(main0);
    cpu0 += {0x18, 0xFB, 0xC2, 0x30, 0xA9, lo(WORD + 1), mid(WORD + 1)};
    cpu0 += {0x1B, 0xF4, 0x00, 0x00, 0x1B, 0xF4, 0xFF, 0xFF, 0x80, static_cast<uint8_t>(-10)};
    std::vector<uint8_t> cpu1 = {0x18, 0xFB, 0xC2, 0x30, 0xAD, lo(WORD), mid(WORD)};
    cpu1 += {0xC9, 0xFF, 0x00, 0xF0, 0x07, 0xC9, 0x00, 0xFF, 0xF0, 0x02, 0x80, static_cast<uint8_t>(-15)};
    cpu1 += {0x8D, lo(TORN), mid(TORN), 0xA9, 0x01, 0x00, 0x8D, lo(SEEN), mid(SEEN), 0xDB};
    check_matches_exact(cpu0, cpu1, {{WORD, {0, 0}}, {TORN, {0, 0, 0, 0}}}, [](Rig &r) { r.run_for(ms(3)); });
}

TEST(fast_pair_matches_exact_inc_lock)
{
    // cpu1_inc_lock's: INC on one counter, CPU 0's loop a NOP longer, 15,000 times each.
    constexpr uint16_t CPU0_LOOP = 0x2800;
    const std::vector<uint8_t> loop =
        count_loop({0xEE, static_cast<uint8_t>(COUNTER), static_cast<uint8_t>(COUNTER >> 8)});
    const std::vector<uint8_t> loop0 =
        count_loop({0xEA, 0xEE, static_cast<uint8_t>(COUNTER), static_cast<uint8_t>(COUNTER >> 8)});
    check_matches_exact(start_cpu1(CPU0_LOOP), loop, {{COUNTER, {0, 0, 0, 0}}, {CPU0_LOOP, loop0}},
                        [](Rig &r) { r.run_for(ms(25)); });
}

TEST(fast_pair_matches_exact_dma)
{
    // cpu1_dma_waits_lock's, its 24 rounds: CPU 1's INCs on a counter that DMA copies over, CPU 0's INCs on its own word.
    using D = DmaController;
    constexpr uint32_t DMA = 0xF88000, SOURCE = 0x005000, OWN = 0x004100, KEPT = 0x004200;
    constexpr unsigned ROUNDS = 24;
    const auto lo = [](uint32_t a) { return static_cast<uint8_t>(a); };
    const auto mid = [](uint32_t a) { return static_cast<uint8_t>(a >> 8); };
    std::vector<uint8_t> cpu1 = {0x18, 0xFB, 0xC2, 0x30, 0xEE, lo(COUNTER), mid(COUNTER), 0x80, 0xFB};
    std::vector<uint8_t> cpu0 = start_cpu1(0);
    const auto main0 = static_cast<uint16_t>(CPU0_START + cpu0.size());
    cpu0[cpu0.size() - 2] = lo(main0);
    cpu0[cpu0.size() - 1] = mid(main0);
    cpu0 += {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20};
    cpu0 += store(DMA + D::CONTROL, 0x71);
    cpu0 += store(DMA + D::CARD, D::CARD_NONE);
    cpu0 += {0xA0, 0x00, 0x00};
    const size_t round = cpu0.size();
    cpu0 += store(COUNTER, 0x00);
    cpu0 += store(COUNTER + 1, 0x00);
    for (unsigned i = 0; i < 3; ++i)
    {
        cpu0 += store(DMA + D::ADDR + i, static_cast<uint8_t>(SOURCE >> 8 * i));
        cpu0 += store(DMA + D::DEST + i, static_cast<uint8_t>(COUNTER >> 8 * i));
    }
    cpu0 += store(DMA + D::COUNT, 0x02);
    cpu0 += store(DMA + D::COUNT + 1, 0x00);
    cpu0 += store(DMA + D::MODE, D::MEM_TO_MEM);
    cpu0 += {0xBB};
    cpu0 += store(DMA + D::CTRL, D::ENABLE | D::REQ);
    cpu0 += {0xEE, lo(OWN), mid(OWN), 0xCA, 0x10, 0xFA};
    cpu0 += {0xAF, lo(DMA + D::STATUS), mid(DMA + D::STATUS), static_cast<uint8_t>(DMA >> 16), 0x29, 0x01, 0xF0, 0xF8};
    cpu0 += store(DMA + D::STATUS, 0x01);
    cpu0 += {0xAD, lo(COUNTER + 1), mid(COUNTER + 1), 0x99, lo(KEPT), mid(KEPT), 0xC8, 0xC0, lo(ROUNDS), mid(ROUNDS)};
    const auto back = static_cast<int>(round) - static_cast<int>(cpu0.size() + 5);
    cpu0 += {0xF0, 0x03, 0x82, static_cast<uint8_t>(back), static_cast<uint8_t>(back >> 8), 0xDB};
    check_matches_exact(cpu0, cpu1, {{COUNTER, {0x00, 0x00}}, {SOURCE, {0x00, 0x80}}},
                        [](Rig &r) { r.run_until([](const Rig &q) { return q.stopped(); }, ms(30), cpu_cycles(1000)); });
}

TEST(fast_pair_matches_exact_io)
{
    // Each CPU, 300 times: CPUID, MS0 (the timebase's latch) and TBSUB read from the bridge and stored to its own
    // buffer; then STP.
    const auto prog = [](uint16_t out) {
        const auto lo = [](uint32_t a) { return static_cast<uint8_t>(a); };
        const auto mid = [](uint32_t a) { return static_cast<uint8_t>(a >> 8); };
        const auto hi = [](uint32_t a) { return static_cast<uint8_t>(a >> 16); };
        std::vector<uint8_t> v = {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20, 0xA2, 0x00, 0x00, 0xA0, 0x2C, 0x01}; // ldy #300
        const size_t loop = v.size();
        v += {0xAF, lo(NB + B::CPUID), mid(NB + B::CPUID), hi(NB + B::CPUID), 0x9D, lo(out), mid(out)}; // sta out,x
        v += {0xAF, lo(NB + B::MS0), mid(NB + B::MS0), hi(NB + B::MS0)};
        v += {0xAF, lo(NB + B::TBSUBL), mid(NB + B::TBSUBL), hi(NB + B::TBSUBL), 0x9D, lo(out + 1u), mid(out + 1u)};
        v += {0xE8, 0xE8, 0x88};                                                    // inx; inx; dey
        v += {0xD0, static_cast<uint8_t>(-static_cast<int>(v.size() + 2 - loop)), 0xDB}; // bne loop; stp
        return v;
    };
    const std::vector<uint8_t> io0 = prog(0x5000);
    std::vector<uint8_t> cpu0 = start_cpu1(static_cast<uint16_t>(CPU0_START + 0x100));
    cpu0.resize(0x100, 0xEA);
    cpu0 += io0;
    check_matches_exact(cpu0, prog(0x6000), {}, [](Rig &r) { r.run_for(ms(4)); });
}

TEST(fast_pair_matches_exact_ipi_wai)
{
    // CPU 1: I set; WAI, IPIACK, a count, round again. CPU 0: 40 times, a wait and an IPI to CPU 1; then STP.
    constexpr uint32_t WAKES = 0x004000;
    std::vector<uint8_t> cpu1 = {0x18, 0xFB, 0x78, 0xCB};
    cpu1 += store(NB + B::IPIACK, 0x00);
    cpu1 += {0xEE, static_cast<uint8_t>(WAKES), static_cast<uint8_t>(WAKES >> 8)};
    cpu1 += {0x80, static_cast<uint8_t>(-(static_cast<int>(cpu1.size()) - 3 + 2))}; // bra to the WAI
    std::vector<uint8_t> cpu0 = start_cpu1(0);
    const auto main0 = static_cast<uint16_t>(CPU0_START + cpu0.size());
    cpu0[cpu0.size() - 2] = static_cast<uint8_t>(main0);
    cpu0[cpu0.size() - 1] = static_cast<uint8_t>(main0 >> 8);
    cpu0 += {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20, 0xA0, 0x28, 0x00}; // native, X and Y 16 bits; ldy #40
    const size_t round = cpu0.size();
    cpu0 += {0xA2, 0x90, 0x01, 0xCA, 0xD0, 0xFD}; // ldx #400; dex; bne
    cpu0 += store(NB + B::IPI, 0x02);
    cpu0 += {0x88, 0xD0, static_cast<uint8_t>(-static_cast<int>(cpu0.size() + 3 - round)), 0xDB}; // dey; bne; stp
    check_matches_exact(cpu0, cpu1, {{WAKES, {0}}}, [](Rig &r) { r.run_for(ms(4)); });
}

TEST(fast_pair_matches_exact_park_run1)
{
    // CPU 1: INCs on a counter without end. CPU 0, 12 rounds: a wait, PARK1; a wait, RUN1 alone (going on); a wait,
    // RUN1 cleared (held in reset); a wait, RUN1 set (started again at START1). Then STP.
    std::vector<uint8_t> cpu1 = {0x18, 0xFB, 0xC2, 0x30};
    for (unsigned i = 0; i < 4; ++i)
        cpu1 += {0xEE, static_cast<uint8_t>(COUNTER), static_cast<uint8_t>(COUNTER >> 8), 0xEA};
    cpu1 += {0x80, static_cast<uint8_t>(-(4 * 4 + 2))};
    std::vector<uint8_t> cpu0 = start_cpu1(0);
    const auto main0 = static_cast<uint16_t>(CPU0_START + cpu0.size());
    cpu0[cpu0.size() - 2] = static_cast<uint8_t>(main0);
    cpu0[cpu0.size() - 1] = static_cast<uint8_t>(main0 >> 8);
    cpu0 += {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20, 0xA0, 0x0C, 0x00}; // ldy #12
    const size_t round = cpu0.size();
    const std::vector<uint8_t> wait = {0xA2, 0xC8, 0x00, 0xCA, 0xD0, 0xFD}; // ldx #200; dex; bne
    for (const uint8_t ctl : {static_cast<uint8_t>(B::CPU_RUN1 | B::CPU_PARK1), B::CPU_RUN1, uint8_t{0}, B::CPU_RUN1})
    {
        cpu0 += wait;
        cpu0 += store(NB + B::CPUCTL, ctl);
    }
    const auto back = static_cast<int>(round) - static_cast<int>(cpu0.size() + 6);
    cpu0 += {0x88, 0xF0, 0x03, 0x82, static_cast<uint8_t>(back), static_cast<uint8_t>(back >> 8), 0xDB};
    check_matches_exact(cpu0, cpu1, {{COUNTER, {0, 0}}}, [](Rig &r) { r.run_for(ms(4)); });
}

TEST(fast_pair_matches_exact_frames)
{
    check_matches_exact(start_cpu1(BUSY0), busy_loop(CPU1_START, 0x7000), {{BUSY0, busy_loop(BUSY0, 0x6000)}},
                        [](Rig &r) {
                            for (int i = 0; i < 4; ++i)
                                r.run_for(frames(1));
                        });
}

// ---- the lock by address (ooe-6502 issue 123) --------------------------------------------------------------------

TEST(cpu1_lock_by_address)
{
    // (a) cpu1_inc_lock's programs, with lock=address.
    {
        constexpr uint16_t CPU0_LOOP = 0x2800;
        const std::vector<uint8_t> loop =
            count_loop({0xEE, static_cast<uint8_t>(COUNTER), static_cast<uint8_t>(COUNTER >> 8)});
        const std::vector<uint8_t> loop0 =
            count_loop({0xEA, 0xEE, static_cast<uint8_t>(COUNTER), static_cast<uint8_t>(COUNTER >> 8)});
        Dual m(start_cpu1(CPU0_LOOP), loop, {{COUNTER, {0, 0, 0, 0}}, {CPU0_LOOP, loop0}}, nullptr, false, true);
        REQUIRE(m.ok);
        REQUIRE(m.rig.run_until([&](const Rig &) { return m.word(DONE) == 2; }, ms(200), cpu_cycles(1000)));
        CHECK_EQ(m.word(COUNTER), 30000);
    }
    // (b) CPU 0: INC its own word, without end. CPU 1: WAI (I set, so it stays), or INC another word without end, its
    // loop a NOP longer, so the two INCs drift against each other and meet (as cpu1_inc_lock's).
    constexpr uint16_t CPU0_LOOP = 0x2800, MINE = 0x4100, THEIRS = 0x4200;
    const std::vector<uint8_t> loop0 = {0x18, 0xFB, 0xC2, 0x30, 0xEE, static_cast<uint8_t>(MINE),
                                        static_cast<uint8_t>(MINE >> 8), 0x80, 0xFB};
    const std::vector<uint8_t> wai = {0x78, 0xCB, 0x80, 0xFD};
    const std::vector<uint8_t> busy = {0x18, 0xFB, 0xC2, 0x30, 0xEE, static_cast<uint8_t>(THEIRS),
                                       static_cast<uint8_t>(THEIRS >> 8), 0xEA, 0x80, 0xFA}; // inc; nop; bra
    const auto mine_after = [&](const std::vector<uint8_t> &cpu1, bool by_address, uint16_t &theirs) {
        Dual m(start_cpu1(CPU0_LOOP), cpu1, {{MINE, {0, 0}}, {THEIRS, {0, 0}}, {CPU0_LOOP, loop0}}, nullptr, false,
               by_address);
        if (!m.ok)
            return -1;
        m.rig.run_for(ms(3));
        theirs = m.word(THEIRS);
        return static_cast<int>(m.word(MINE));
    };
    uint16_t theirs_wai = 0, theirs_on = 0, theirs_off = 0;
    const int beside_wai = mine_after(wai, true, theirs_wai);
    const int on = mine_after(busy, true, theirs_on);
    const int off = mine_after(busy, false, theirs_off);
    std::printf("  CPU 0's INCs: beside WAI %d, lock by address %d, the card's lock %d\n", beside_wai, on, off);
    REQUIRE(beside_wai > 0);
    CHECK_EQ(theirs_wai, 0);
    CHECK(theirs_on > 0); // CPU 1 ran its INCs
    CHECK(theirs_off > 0);
    CHECK_EQ(on, beside_wai);
    CHECK(off < beside_wai);
}
