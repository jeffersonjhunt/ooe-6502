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
 * - fast_pair_matches_exact_io: both CPUs reading the bridge's registers (CPUID, the timebase) and the serial card's ID
 *   on the backplane, writing a byte to the video aperture and reading it back, and storing what they read: I/O cycles
 *   with the bridge's per-CPU state, and revision 6's write queue (a posted aperture write, a card read waiting for
 *   it) under each CPU, paused and made.
 * - fast_pair_matches_exact_irq (review R124-4): interrupts and the instructions with odd cycles. (a) An emulation-mode
 *   CPU 1, I clear, taking CPU 0's IPIs through a $FFFE handler while running COP, decimal ADC, INC and ASL on memory
 *   (emulation mode's extra write), XBA and MVN; CPU 0 native, with decimal 16-bit ADC and SBC, TSB, TRB, ROR, INC
 *   and BRK. (b) Both native: decimal 16-bit ADC and SBC, TSB, TRB, ROR and INC on one shared word, MVN, PEI, PER,
 *   PEA, SEP and REP, and COP. Fails with an interrupt taken at a different cycle, or one of these made otherwise, in
 *   the resumable cores than in the replay.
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
 *
 * The lock by bytes (ooe-6502 issue 125; oo-2's hw/design.md, "The lock"), the default. Each run in both pair modes,
 * the CPUs' loops a NOP apart so their cycles meet at every point; the bus's order of cycles read by an observer
 * (Windows: each CPU's locked windows, its first locked read to its last locked cycle, and its plain writes):
 *
 * - cpu1_lock_by_address (c) (R124-2): CPU 1's plain store to the byte CPU 0's locked INC holds never lands inside
 *   the INC's window. Fails with the other CPU's RAM write to a held byte let through.
 * - lock_start_refused_on_held_second_byte: CPU 1's 8-bit INC of X - 1 (its start names X - 1 and X) beside CPU 0's of
 *   X: the windows never overlap, and starts were refused. Fails with a start checked on its own address alone.
 * - lock_pair_at_page_edge_and_wrap (R128-4): CPU 1's word at the last byte before its private page holds its second
 *   byte switched: CPU 0's write to the unswitched byte goes ahead, to the switched one never inside. Fails with the
 *   second byte unswitched. And a word at $00FFFF holds $000000 too: fails without the wrap's byte.
 * - locked_io_register_is_held: TSB and TRB by both CPUs on one register of the CPU card's (DMA channel 0's ADDR): the
 *   windows never overlap. Fails with a locked cycle to an I/O address holding nothing.
 * - dma_write_waits_only_for_held_bytes: a DMA copy ends at the same cycle beside CPU 1's INC on other bytes as beside
 *   WAI, and later beside an INC on its bytes. Fails with DMA's writes held for the whole locked instruction (the first
 *   rule), or not held for the bytes.
 * - dma_write_survives_lone_cpu_lock (R128-1): CPU 1 in WAI, CPU 0 alone TSBs the byte a DMA copy writes last, over
 *   16 phases: the copy's byte survives every one. Fails with DMA asking the pair for held bytes while one core runs
 *   straight to the decoder (none held): DMA's write lost under the TSB's.
 *
 * - cpu1_stz_release_against_cpu0_tsb (ooe-6502 issue 125, oo-2 pull request 61's R61-1): CPU 1 releases a lock with
 *   STZ while CPU 0 takes it with TSB (OODOS's KUNLOCK and KLOCK, and ilk_drop and ilk_take), swept over every relative
 *   cycle offset across the two instructions, in three shapes (STZ and TSB a word; STZ a word, TSB its high byte; both
 *   a byte), in both pair modes, with lock=address off and on. Each run ends with the TSB first (it saw the lock held,
 *   then the STZ freed it) or the STZ first (the TSB took it). Fails with the release lost: CPU 1's write checked in
 *   its cycle but landing in the next, CPU 0's first locked read of the byte in that next cycle reading the old value
 *   and its write putting it back, so the lock is held by nobody.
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
#include <set>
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
    /// CPU 1's line's lock (CpuPair::set_lock_by_address()): nothing (the default, by bytes), lock=card (the first
    /// rule) or lock=address (by bytes, named).
    enum class Lock
    {
        Default,
        Card,
        Address,
    };
    Lock lock_of(bool by_address) { return by_address ? Lock::Address : Lock::Card; }

    std::string machine(bool bootsel, Lock lock = Lock::Default)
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
                                                 (lock == Lock::Card      ? "  lock=card"
                                                  : lock == Lock::Address ? "  lock=address"
                                                                          : "") +
                                                 "\n");
        const std::string path = scratch.file(std::string(bootsel ? "dual-bootsel" : "dual") +
                                              (lock == Lock::Card      ? "-card"
                                               : lock == Lock::Address ? "-by-address"
                                                                       : "") +
                                              ".machine");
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

        /// `exact`: the pair's exact mode, E6's replay (Session::set_pair_exact(), ooe-6502 issue 123). `lock`: CPU 1's
        /// line's lock (machine()).
        Dual(const std::vector<uint8_t> &cpu0, const std::vector<uint8_t> &cpu1,
             const std::vector<std::pair<uint32_t, std::vector<uint8_t>>> &data = {},
             CycleObserver *observer = nullptr, bool exact = false, Lock lock = Lock::Default)
        {
            rig.set_cpu1(true);
            rig.set_observer(observer); // before load(): the reset is seen too
            ok = rig.load(machine(true, lock));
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
                       const std::function<void(Rig &)> &run, const std::function<void(Rig &)> &look = {})
    {
        Digest d;
        Dual m(cpu0, cpu1, data, &d, exact);
        Outcome o;
        if (!m.ok)
            return o;
        run(m.rig);
        if (look)
            look(m.rig);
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
    /// `look`: after the exact run, the test's checks that its program did what it was written to (its handlers ran).
    void check_matches_exact(const std::vector<uint8_t> &cpu0, const std::vector<uint8_t> &cpu1, const Data &data,
                             const std::function<void(Rig &)> &run, const std::function<void(Rig &)> &look = {})
    {
        const Outcome fast = outcome_of(false, cpu0, cpu1, data, run);
        const Outcome exact = outcome_of(true, cpu0, cpu1, data, run, look);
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
    // Each CPU, 300 times: CPUID, MS0 (the timebase's latch) and TBSUB read from the bridge, the serial card's ID read
    // from the backplane, X's low byte written to the video aperture and read back, each stored to its own buffer;
    // then STP.
    constexpr uint32_t SERIAL_ID = 0xF8607F, APERTURE = 0xF00000;
    const auto prog = [](uint16_t out, uint32_t aperture) {
        const auto lo = [](uint32_t a) { return static_cast<uint8_t>(a); };
        const auto mid = [](uint32_t a) { return static_cast<uint8_t>(a >> 8); };
        const auto hi = [](uint32_t a) { return static_cast<uint8_t>(a >> 16); };
        std::vector<uint8_t> v = {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20, 0xA2, 0x00, 0x00, 0xA0, 0x2C, 0x01}; // ldy #300
        const size_t loop = v.size();
        v += {0xAF, lo(NB + B::CPUID), mid(NB + B::CPUID), hi(NB + B::CPUID), 0x9D, lo(out), mid(out)}; // sta out,x
        v += {0xAF, lo(NB + B::MS0), mid(NB + B::MS0), hi(NB + B::MS0)};
        v += {0xAF, lo(NB + B::TBSUBL), mid(NB + B::TBSUBL), hi(NB + B::TBSUBL), 0x9D, lo(out + 1u), mid(out + 1u)};
        v += {0xAF, lo(SERIAL_ID), mid(SERIAL_ID), hi(SERIAL_ID), 0x9D, lo(out + 2u), mid(out + 2u)};
        v += {0x8A, 0x9F, lo(aperture), mid(aperture), hi(aperture)};           // txa; sta aperture,x
        v += {0xBF, lo(aperture), mid(aperture), hi(aperture), 0x9D, lo(out + 3u), mid(out + 3u)}; // lda aperture,x
        v += {0xE8, 0xE8, 0xE8, 0xE8, 0x88};                                        // inx x4; dey
        v += {0xD0, static_cast<uint8_t>(-static_cast<int>(v.size() + 2 - loop)), 0xDB}; // bne loop; stp
        return v;
    };
    const std::vector<uint8_t> io0 = prog(0x5000, APERTURE);
    std::vector<uint8_t> cpu0 = start_cpu1(static_cast<uint16_t>(CPU0_START + 0x100));
    cpu0.resize(0x100, 0xEA);
    cpu0 += io0;
    const auto ran = [](Rig &r) {
        for (const uint32_t out : {0x5000u, 0x6000u})
        {
            CHECK(r.peek_physical(out + 2) == 0x61);         // the serial card's ID, from the backplane,
            CHECK(r.peek_physical(out + 4 * 299 + 3) == static_cast<uint8_t>(4 * 299)); // the aperture's byte read back, the last round's
        }
    };
    check_matches_exact(cpu0, prog(0x6000, APERTURE + 0x1000), {}, [](Rig &r) { r.run_for(ms(8)); }, ran);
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

namespace
{
    uint8_t lo8(unsigned v) { return static_cast<uint8_t>(v); }
    uint8_t hi8(unsigned v) { return static_cast<uint8_t>(v >> 8); }
    /// A backward branch (`op`) to `to`, from the end of `v`.
    void branch_back(std::vector<uint8_t> &v, uint8_t op, size_t to)
    {
        const int d = static_cast<int>(to) - static_cast<int>(v.size() + 2);
        CHECK(d >= -128);
        v += {op, static_cast<uint8_t>(d)};
    }
    /// CPU 0's start: CPU 1 started, then on at once (start_cpu1()'s jump to the next byte).
    std::vector<uint8_t> start_then_on()
    {
        std::vector<uint8_t> v = start_cpu1(0);
        const auto on = static_cast<uint16_t>(CPU0_START + v.size());
        v[v.size() - 2] = lo8(on);
        v[v.size() - 1] = hi8(on);
        return v;
    }
} // namespace

TEST(fast_pair_matches_exact_irq)
{
    // (a) CPU 1 in emulation mode, I clear, round a loop without end: SED, ADC, CLD; INC and ASL on memory; COP; XBA;
    // MVN of 8 bytes. Its IRQ ($FFFE: the IPI) acknowledged and counted; its COP ($FFF4) counted. CPU 0 native, 48
    // rounds: a wait, an IPI to CPU 1, decimal 16-bit ADC and SBC, TSB, TRB, ROR and INC, and BRK ($FFE6, counted).
    {
        constexpr uint16_t IRQ1 = 0x3800, COP1 = 0x3900, BRK0 = 0x2E00;
        std::vector<uint8_t> cpu1 = {0x58}; // cli
        const size_t loop1 = cpu1.size();
        cpu1 += {0xF8, 0x18, 0xAD, 0x60, 0x40, 0x69, 0x17, 0x8D, 0x60, 0x40, 0xD8}; // sed; clc; lda; adc #$17; sta; cld
        cpu1 += {0xEE, 0x62, 0x40, 0x0E, 0x63, 0x40, 0x02, 0x00};                     // inc; asl; cop #0
        cpu1 += {0xA9, 0x00, 0xEB, 0xA9, 0x07, 0xA2, 0x40, 0xA0, 0x80, 0x54, 0x00, 0x00}; // C = 7; mvn 8 bytes
        branch_back(cpu1, 0x80, loop1);
        std::vector<uint8_t> irq1 = {0x48};
        irq1 += store(NB + B::IPIACK, 0x00);
        irq1 += {0xEE, 0x20, 0x40, 0x68, 0x40}; // inc $4020; pla; rti
        const std::vector<uint8_t> cop1 = {0xEE, 0x22, 0x40, 0x40};
        const std::vector<uint8_t> brk0 = {0xEE, 0x24, 0x40, 0x40};

        std::vector<uint8_t> cpu0 = start_then_on();
        cpu0 += {0x18, 0xFB, 0xC2, 0x30, 0xA2, 0xFF, 0x1F, 0x9A, 0xA0, 0x30, 0x00}; // native; S $1FFF; ldy #48
        const size_t round = cpu0.size();
        cpu0 += {0xA2, 0x64, 0x00, 0xCA, 0xD0, 0xFD, 0xE2, 0x20}; // ldx #100; dex; bne; sep #$20
        cpu0 += store(NB + B::IPI, 0x02);
        cpu0 += {0xC2, 0x20, 0xF8, 0x18, 0xAD, 0x50, 0x40, 0x69, 0x99, 0x09, 0x8D, 0x50, 0x40}; // rep; sed; adc #$0999
        cpu0 += {0x38, 0xE9, 0x23, 0x01, 0x8D, 0x52, 0x40, 0xD8};                         // sec; sbc #$0123; cld
        cpu0 += {0x0C, 0x54, 0x40, 0x1C, 0x56, 0x40, 0x6E, 0x58, 0x40, 0xEE, 0x5A, 0x40}; // tsb; trb; ror; inc
        cpu0 += {0x00, 0x00, 0x88};                                                     // brk #0; dey
        branch_back(cpu0, 0xD0, round);
        cpu0 += {0xDB};
        const Data data = {{0x4020, std::vector<uint8_t>(0x60, 0x11)},
                           {0x0040, {1, 2, 3, 4, 5, 6, 7, 8}},
                           {IRQ1, irq1},
                           {COP1, cop1},
                           {BRK0, brk0},
                           {0x00FFE6, {lo8(BRK0), hi8(BRK0)}},
                           {0x00FFF4, {lo8(COP1), hi8(COP1)}},
                           {0x00FFFE, {lo8(IRQ1), hi8(IRQ1)}}};
        const auto ran = [](Rig &r) {
            const auto byte = [&r](uint32_t a) { return r.peek_physical(a); };
            CHECK(byte(0x4020) != 0x11); // CPU 1 took IPIs,
            CHECK(byte(0x4022) != 0x11); // its COPs,
            CHECK(byte(0x4024) != 0x11); // CPU 0's BRKs,
            CHECK(byte(0x0080) == 1 && byte(0x0087) == 8); // CPU 1's MVN moved
        };
        check_matches_exact(cpu0, cpu1, data, [](Rig &r) { r.run_for(ms(4)); }, ran);
    }
    // (b) Both native, 120 rounds each: decimal 16-bit ADC and SBC to its own words; TSB, TRB, ROR and INC on one
    // shared word; MVN of 16 bytes within its own; PEI, PER and PEA, pulled again; SEP and REP; COP ($FFE4, counted on
    // one shared word by both).
    {
        constexpr uint16_t COP = 0x2E80, SHARED = 0x4070;
        const auto prog = [](std::vector<uint8_t> v, uint16_t own, uint16_t stack) {
            v += {0x18, 0xFB, 0xC2, 0x30, 0xA2, lo8(stack), hi8(stack), 0x9A, 0xA0, 0x78, 0x00}; // S; ldy #120
            const size_t loop = v.size();
            v += {0xF8, 0x18, 0xAD, lo8(own), hi8(own), 0x69, 0x34, 0x12, 0x8D, lo8(own), hi8(own)}; // adc #$1234
            v += {0x38, 0xE9, 0x67, 0x05, 0x8D, lo8(own + 2u), hi8(own + 2u), 0xD8};                // sbc #$0567
            v += {0xA9, 0x01, 0x01, 0x0C, lo8(SHARED), hi8(SHARED), 0xA9, 0x00, 0x01, 0x1C, lo8(SHARED), hi8(SHARED)};
            v += {0x6E, lo8(SHARED), hi8(SHARED), 0xEE, lo8(SHARED), hi8(SHARED)};               // ror; inc
            v += {0x5A, 0xA9, 0x0F, 0x00, 0xA2, lo8(own), hi8(own), 0xA0, lo8(own + 0x20u), hi8(own + 0x20u)};
            v += {0x54, 0x00, 0x00, 0x7A};                                                       // mvn; ply
            v += {0xD4, 0x10, 0x62, 0x00, 0x00, 0xF4, 0x34, 0x12, 0x68, 0x68, 0x68};             // pei; per; pea; pla x3
            v += {0xE2, 0x20, 0xC2, 0x20, 0x02, 0x00, 0x88};                                     // sep; rep; cop; dey
            branch_back(v, 0xD0, loop);
            v += {0xDB};
            return v;
        };
        const std::vector<uint8_t> cop = {0xEE, 0x80, 0x40, 0x40};
        const Data data = {{0x0010, {0x21, 0x43}},
                           {0x4100, std::vector<uint8_t>(0x40, 0x25)},
                           {0x4200, std::vector<uint8_t>(0x40, 0x52)},
                           {SHARED, {0x0F, 0xF0}},
                           {COP, cop},
                           {0x00FFE4, {lo8(COP), hi8(COP)}}};
        const auto ran = [](Rig &r) {
            CHECK(r.peek_physical(0x4080) != 0); // the COPs ran,
            CHECK(r.peek_physical(0x4120) == r.peek_physical(0x4100)); // both MVNs moved
            CHECK(r.peek_physical(0x4220) == r.peek_physical(0x4200));
            CHECK(r.peek_physical(0x4100) != 0x25 && r.peek_physical(0x4200) != 0x52); // the ADCs stored
        };
        check_matches_exact(prog(start_then_on(), 0x4100, 0x1FFF), prog({}, 0x4200, 0x1EFF), data,
                            [](Rig &r) { r.run_for(ms(4)); }, ran);
    }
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

// ---- the lock by bytes (ooe-6502 issue 125; oo-2's hw/design.md, "The lock") -------------------------------------------

namespace
{
    /// Each CPU's locked sequences as the bus shows them (a window: from its first locked data read to its last locked
    /// cycle, by the cycles' order on the bus), and its plain writes.
    class Windows final : public CycleObserver
    {
    public:
        struct Window
        {
            unsigned cpu;
            uint32_t a;           ///< its first read's address: it holds a and a + 1
            uint64_t first, last; ///< places in the stream
            bool waited;          ///< its first read came after wait states (refused, then let through)
        };
        struct Write
        {
            unsigned cpu;
            uint32_t a;
            uint64_t at;
        };
        std::vector<Window> done;
        std::vector<Write> writes;

        void on_cycle(const BusCycle &c) override
        {
            const uint64_t at = n_++;
            const unsigned cpu = (c.status & BusCycle::STATUS_CPU1) ? 1u : 0u;
            const uint32_t addr = static_cast<uint32_t>(c.bank) << 16 | c.addr;
            const bool mlb = (c.status & BusCycle::STATUS_MLB) != 0;
            const bool waited = c.cycle - last_cycle_[cpu] > 1 && seen_[cpu];
            last_cycle_[cpu] = c.cycle;
            seen_[cpu] = true;
            if (open_[cpu] && !mlb)
            {
                open_[cpu] = false;
                done.push_back(cur_[cpu]);
            }
            if (mlb && !c.write && (c.status & BusCycle::STATUS_VDA) && !open_[cpu])
            {
                open_[cpu] = true;
                cur_[cpu] = Window{cpu, addr, at, at, waited};
            }
            if (open_[cpu] && mlb)
                cur_[cpu].last = at;
            if (c.write && !mlb)
                writes.push_back(Write{cpu, addr, at});
        }

        static bool shares(uint32_t a, uint32_t b) { return a == b || a + 1 == b || b + 1 == a; }
        static bool holds(const Window &w, uint32_t r) { return r == w.a || r == w.a + 1; }
        /// Two CPUs' windows overlapping in time on a shared byte.
        unsigned overlaps() const
        {
            unsigned bad = 0;
            for (const Window &x : done)
                for (const Window &y : done)
                    if (x.cpu == 0 && y.cpu == 1 && shares(x.a, y.a) && x.first <= y.last && y.first <= x.last)
                        ++bad;
            return bad;
        }
        /// The other CPU's plain writes inside a window, to a byte it holds.
        unsigned writes_inside() const
        {
            unsigned bad = 0;
            for (const Window &x : done)
                for (const Write &w : writes)
                    if (w.cpu != x.cpu && holds(x, w.a) && x.first <= w.at && w.at <= x.last)
                        ++bad;
            return bad;
        }

    private:
        uint64_t n_{0};
        bool open_[2]{};
        Window cur_[2]{};
        uint64_t last_cycle_[2]{};
        bool seen_[2]{};
    };

    /// Native, M 8 bits, X and Y 16 (DBR `dbr`), then `body` round again without end, `pad` NOPs after it.
    std::vector<uint8_t> forever(const std::vector<uint8_t> &body, unsigned pad, uint8_t dbr = 0)
    {
        std::vector<uint8_t> v = {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20, 0xA9, dbr, 0x48, 0xAB}; // lda #dbr; pha; plb
        const size_t loop = v.size();
        v += body;
        v.insert(v.end(), pad, 0xEA);
        v += {0x80, static_cast<uint8_t>(-static_cast<int>(v.size() + 2 - loop))};
        return v;
    }
    /// CPU 0's `cpu0` and CPU 1's `cpu1` loops (CPU 0's from $2800, once CPU 1 is going, after `before`), run 2 ms on
    /// both pair modes, each run's windows given to `check`.
    void both_modes(const std::vector<uint8_t> &cpu0, const std::vector<uint8_t> &cpu1, const Data &data,
                    const std::function<void(const Windows &)> &check, const std::vector<uint8_t> &before = {})
    {
        constexpr uint16_t AT0 = 0x2800;
        for (const bool exact : {false, true})
        {
            Windows w;
            Data all = data;
            all.push_back({AT0, cpu0});
            std::vector<uint8_t> start = before; // CPU 0's, before it starts CPU 1
            start += start_cpu1(AT0);
            Dual m(start, cpu1, all, &w, exact);
            REQUIRE(m.ok);
            m.rig.run_for(ms(2));
            std::printf("  %s: %zu windows, %zu plain writes\n", exact ? "exact" : "fast", w.done.size(),
                        w.writes.size());
            check(w);
        }
    }
} // namespace

TEST(cpu1_lock_by_address)
{
    // (a) cpu1_inc_lock's programs, with lock=address.
    {
        constexpr uint16_t CPU0_LOOP = 0x2800;
        const std::vector<uint8_t> loop =
            count_loop({0xEE, static_cast<uint8_t>(COUNTER), static_cast<uint8_t>(COUNTER >> 8)});
        const std::vector<uint8_t> loop0 =
            count_loop({0xEA, 0xEE, static_cast<uint8_t>(COUNTER), static_cast<uint8_t>(COUNTER >> 8)});
        Dual m(start_cpu1(CPU0_LOOP), loop, {{COUNTER, {0, 0, 0, 0}}, {CPU0_LOOP, loop0}}, nullptr, false,
               Lock::Address);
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
               lock_of(by_address));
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

    // (c) R124-2: CPU 0 INCs a byte (8 bits) without end; CPU 1 stores to it without end, its loop a NOP longer, so the
    // stores fall at every point of the INC. None lands inside the INC's window: refused until its write.
    constexpr uint32_t X = 0x4300;
    both_modes(forever({0xEE, lo8(X), hi8(X)}, 0), forever({0xA9, 0x55, 0x8D, lo8(X), hi8(X)}, 1), {{X, {0, 0}}},
               [&](const Windows &w) {
                   unsigned stores = 0;
                   for (const Windows::Write &s : w.writes)
                       stores += s.cpu == 1 && s.a == X;
                   CHECK(stores > 0);
                   CHECK_EQ(w.writes_inside(), 0u);
               });
}

TEST(lock_start_refused_on_held_second_byte)
{
    // CPU 0 INCs X (8 bits: it holds X and X + 1); CPU 1 INCs X - 1 (8 bits: its start names X - 1 and X), its loop a
    // NOP longer. Its start waits while X is held, and CPU 0's while X is CPU 1's: the two windows never overlap.
    constexpr uint32_t X = 0x4401;
    both_modes(forever({0xEE, lo8(X), hi8(X)}, 0), forever({0xEE, lo8(X - 1), hi8(X - 1)}, 1), {{X - 1, {0, 0, 0}}},
               [](const Windows &w) {
                   unsigned waited = 0;
                   for (const Windows::Window &x : w.done)
                       waited += x.waited;
                   CHECK(waited > 0); // the starts met
                   CHECK_EQ(w.overlaps(), 0u);
               });
}

TEST(lock_pair_at_page_edge_and_wrap)
{
    // CPU 0's plain writes inside CPU 1's windows on the word at `a`, to `to`.
    const auto inside = [](const Windows &w, uint32_t a, uint32_t to) {
        unsigned n = 0;
        for (const Windows::Window &x : w.done)
            for (const Windows::Write &v : w.writes)
                n += x.cpu == 1 && x.a == a && v.cpu == 0 && v.a == to && x.first <= v.at && v.at <= x.last;
        return n;
    };
    // (a) CPU 1's private page at P = $4800, so its $4800 is $4900 in RAM. CPU 1 INCs the word at $47FF (16 bits)
    // without end: it holds $47FF and its $4800, which is $4900. CPU 0 writes $4800 (a byte CPU 1 doesn't touch) and
    // $4900 (CPU 1's second byte) without end: its writes to $4800 land inside CPU 1's windows, to $4900 never. Fails
    // with the second byte held as $4800 (unswitched): the one inside, the other never.
    {
        std::vector<uint8_t> privpg = store(NB + B::PRIVPGL, 0x49); // A8-A15 $48, bit 0 ON
        privpg += store(NB + B::PRIVPGH, 0x00);
        both_modes(forever({0xA9, 0x11, 0x8D, 0x00, 0x48, 0x8D, 0x00, 0x49}, 0),
                   forever({0xC2, 0x20, 0xEE, 0xFF, 0x47, 0xE2, 0x20}, 1), {{0x47FF, {0}}, {0x4800, {0, 0}}, {0x4900, {0}}},
                   [&](const Windows &w) {
                       CHECK(inside(w, 0x47FF, 0x4800) > 0);
                       CHECK_EQ(inside(w, 0x47FF, 0x4900), 0u);
                   },
                   privpg);
    }
    // (b) CPU 1 INCs the word at $00FFFF (16 bits) without end: it holds $00FFFF, $010000 and the wrap's $000000. CPU 0
    // writes $000000 and $000002 without end: its writes to $000002 land inside CPU 1's windows, to $000000 never. Fails
    // without the wrap's byte.
    both_modes(forever({0xA9, 0x22, 0x8D, 0x00, 0x00, 0x8D, 0x02, 0x00}, 0),
               forever({0xC2, 0x20, 0xEE, 0xFF, 0xFF, 0xE2, 0x20}, 1), {}, [&](const Windows &w) {
                   CHECK(inside(w, 0x00FFFF, 0x000002) > 0);
                   CHECK_EQ(inside(w, 0x00FFFF, 0x000000), 0u);
               });
}

TEST(locked_io_register_is_held)
{
    // DMA channel 0's ADDR byte ($F88000, a register of the CPU card's, I/O): CPU 0 TSBs and TRBs bit 0 there without end,
    // CPU 1 bit 1, its loop a NOP longer. Each CPU's locked cycles wait while the other holds the register: the two
    // windows never overlap.
    using D = DmaController;
    constexpr uint16_t REG = 0x8000 + D::ADDR; // with DBR $F8
    both_modes(forever({0xA9, 0x01, 0x0C, lo8(REG), hi8(REG), 0x1C, lo8(REG), hi8(REG)}, 0, 0xF8),
               forever({0xA9, 0x02, 0x0C, lo8(REG), hi8(REG), 0x1C, lo8(REG), hi8(REG)}, 1, 0xF8), {},
               [](const Windows &w) {
                   unsigned waited = 0;
                   for (const Windows::Window &x : w.done)
                       waited += x.waited && x.a == 0xF80000u + REG;
                   CHECK(waited > 0);
                   CHECK_EQ(w.overlaps(), 0u);
               });
}

TEST(dma_write_waits_only_for_held_bytes)
{
    // A DMA copy of 64 bytes (RAM to RAM) from CPU 0, started after a delay swept over 12 values, beside CPU 1: in WAI;
    // INCing (16 bits) a word outside the copy without end; or INCing a word inside it. The copy ends (its terminal
    // count) at the same cycle beside the INC on other bytes as beside WAI, every delay; beside the INC on its bytes,
    // later at some delay (a write waited for the held word), and never sooner.
    using D = DmaController;
    constexpr uint32_t DMA = 0xF88000, SOURCE = 0x5000, DEST = 0x5100, OTHER = 0x4600, INSIDE = DEST + 0x20;
    const std::vector<uint8_t> wai = {0x78, 0xCB, 0x80, 0xFD};
    const auto inc = [](uint32_t a) {
        return std::vector<uint8_t>{0x18, 0xFB, 0xC2, 0x30, 0xEE, lo8(a), hi8(a), 0x80, 0xFB};
    };
    const auto tc_at = [&](const std::vector<uint8_t> &cpu1, unsigned delay) -> uint64_t {
        std::vector<uint8_t> cpu0 = start_cpu1(0);
        const auto main0 = static_cast<uint16_t>(CPU0_START + cpu0.size());
        cpu0[cpu0.size() - 2] = lo8(main0);
        cpu0[cpu0.size() - 1] = hi8(main0);
        cpu0 += {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20};
        cpu0 += store(DMA + D::CONTROL, 0x71);
        cpu0 += store(DMA + D::CARD, D::CARD_NONE);
        for (unsigned i = 0; i < 3; ++i)
        {
            cpu0 += store(DMA + D::ADDR + i, static_cast<uint8_t>(SOURCE >> 8 * i));
            cpu0 += store(DMA + D::DEST + i, static_cast<uint8_t>(DEST >> 8 * i));
        }
        cpu0 += store(DMA + D::COUNT, 64);
        cpu0 += store(DMA + D::COUNT + 1, 0x00);
        cpu0 += store(DMA + D::MODE, D::MEM_TO_MEM);
        cpu0.insert(cpu0.end(), delay, 0xEA);
        cpu0 += store(DMA + D::CTRL, D::ENABLE | D::REQ);
        cpu0 += {0x80, 0xFE};
        Dual m(cpu0, cpu1, {{SOURCE, std::vector<uint8_t>(64, 0xA5)}, {OTHER, {0, 0}}, {DEST, std::vector<uint8_t>(64, 0)}});
        if (!m.ok)
            return 0;
        const DmaController *dma = m.rig.session().machine().find<DmaController>();
        if (!dma)
            return 0;
        if (!m.rig.run_until([&](const Rig &) { return (dma->peek(D::STATUS) & 1) != 0; }, ms(2), cpu_cycles(1)))
            return 0;
        CHECK_EQ(m.rig.peek_physical(DEST), 0xA5); // the copy made
        return m.rig.cycles();
    };
    bool later = false;
    for (unsigned delay = 0; delay < 12; ++delay)
    {
        const uint64_t alone = tc_at(wai, delay), other = tc_at(inc(OTHER), delay), inside = tc_at(inc(INSIDE), delay);
        REQUIRE(alone != 0);
        CHECK_EQ(other, alone);
        CHECK(inside >= alone);
        later = later || inside > alone;
    }
    CHECK(later);
}

TEST(dma_write_survives_lone_cpu_lock)
{
    // CPU 1 in WAI, so CPU 0 runs alone (straight to the decoder, not through the pair's turns): CPU 0 starts a DMA copy
    // of 64 bytes of $A5 (RAM to RAM), then TSBs $40 into the byte the copy writes last, without end, `pad` NOPs after
    // each, swept over 16 phases. DMA's write waits for each TSB (the MLB rule, a lone core's): the byte ends $E5 every
    // phase. It fails with DMA asking the pair for held bytes when one core runs straight (none are held): the TSB's
    // write lands over DMA's, and the byte is left $40.
    using D = DmaController;
    constexpr uint32_t DMA = 0xF88000, SOURCE = 0x5000, DEST = 0x5100, LAST = DEST + 63;
    const std::vector<uint8_t> wai = {0x78, 0xCB, 0x80, 0xFD};
    for (unsigned pad = 0; pad < 16; ++pad)
    {
        std::vector<uint8_t> cpu0 = start_cpu1(0);
        const auto main0 = static_cast<uint16_t>(CPU0_START + cpu0.size());
        cpu0[cpu0.size() - 2] = lo8(main0);
        cpu0[cpu0.size() - 1] = hi8(main0);
        cpu0 += {0x18, 0xFB, 0xC2, 0x10, 0xE2, 0x20};
        cpu0 += store(DMA + D::CONTROL, 0x71);
        cpu0 += store(DMA + D::CARD, D::CARD_NONE);
        for (unsigned i = 0; i < 3; ++i)
        {
            cpu0 += store(DMA + D::ADDR + i, static_cast<uint8_t>(SOURCE >> 8 * i));
            cpu0 += store(DMA + D::DEST + i, static_cast<uint8_t>(DEST >> 8 * i));
        }
        cpu0 += store(DMA + D::COUNT, 64);
        cpu0 += store(DMA + D::COUNT + 1, 0x00);
        cpu0 += store(DMA + D::MODE, D::MEM_TO_MEM);
        cpu0 += store(DMA + D::CTRL, D::ENABLE | D::REQ);
        const size_t loop = cpu0.size();
        cpu0 += {0xA9, 0x40, 0x0C, lo8(LAST), hi8(LAST)}; // lda #$40; tsb LAST
        cpu0.insert(cpu0.end(), pad, 0xEA);
        cpu0 += {0x80, static_cast<uint8_t>(-static_cast<int>(cpu0.size() + 2 - loop))};
        Dual m(cpu0, wai, {{SOURCE, std::vector<uint8_t>(64, 0xA5)}, {DEST, std::vector<uint8_t>(64, 0)}});
        REQUIRE(m.ok);
        const DmaController *dma = m.rig.session().machine().find<DmaController>();
        REQUIRE(dma != nullptr);
        REQUIRE(m.rig.run_until([&](const Rig &) { return (dma->peek(D::STATUS) & 1) != 0; }, ms(2), cpu_cycles(1)));
        m.rig.run_for(cpu_cycles(200)); // a TSB or more after the copy's last write
        CHECK_EQ(m.rig.peek_physical(DEST), 0xA5);
        CHECK_EQ(m.rig.peek_physical(LAST), 0xE5);
    }
}

// ---- a lock's STZ release against the other CPU's TSB (ooe-6502 issue 125) -------------------------------------------

namespace
{
    enum class Order
    {
        TsbFirst, ///< TSB saw the lock held, then STZ freed it
        StzFirst, ///< STZ freed it, then TSB took it
        Lost,     ///< TSB saw it held, and it is held still: the release written over
        Other,
    };

    struct Release
    {
        Order order{Order::Other};
        long offset{0}; ///< TSB's opcode fetch less STZ's, in cycles
    };

    /// The lock word at $4000, held by CPU 1 ($8002). shape 0: STZ $4000 and TSB $4000 with A $8001, both 16 bits (KLOCK
    /// and KUNLOCK); 1: STZ $4000 16 bits, TSB $4001 8 bits with A $80 (the lock's high byte); 2: STZ $4001 and TSB $4001,
    /// both 8 bits. CPU 0's TSB comes `delay` cycles after its setup; CPU 1's STZ after a fixed 40 NOPs.
    Release release(int shape, int delay, bool exact, bool by_address)
    {
        constexpr uint16_t LOCK = 0x4000, RESULT = 0x4010, DONE1 = 0x4012, RELEASE_AT = 0x2800;
        const uint8_t byte = shape == 0 ? 0x00 : 0x01; // TSB's
        std::vector<uint8_t> cpu1 = {0x18, 0xFB};       // clc; xce
        if (shape == 2)
            cpu1 += {0xC2, 0x10, 0xE2, 0x20}; // rep #$10; sep #$20: A 8 bits
        else
            cpu1 += {0xC2, 0x30}; // rep #$30: A 16 bits
        cpu1.insert(cpu1.end(), 40, 0xEA);
        cpu1 += {0x9C, static_cast<uint8_t>(shape == 2 ? 0x01 : 0x00), static_cast<uint8_t>(LOCK >> 8)}; // stz
        cpu1 += {0x9C, static_cast<uint8_t>(DONE1), static_cast<uint8_t>(DONE1 >> 8), 0xDB}; // stz DONE1 (unlocked); stp
        std::vector<uint8_t> cpu0 = {0x18, 0xFB, 0xC2, 0x30};
        if (shape == 0)
            cpu0 += {0xA9, 0x01, 0x80}; // lda #$8001 (16 bits)
        else
            cpu0 += {0xE2, 0x20, 0xA9, 0x80}; // sep #$20; lda #$80
        cpu0.insert(cpu0.end(), static_cast<size_t>(delay / 2), 0xEA);
        if (delay % 2) // an odd delay: a NOP's 2 cycles for a BRA's 3
        {
            cpu0.pop_back();
            cpu0 += {0x80, 0x00};
        }
        cpu0 += {0x0C, byte, static_cast<uint8_t>(LOCK >> 8)}; // tsb
        const uint8_t r = static_cast<uint8_t>(RESULT), rh = static_cast<uint8_t>(RESULT >> 8);
        if (shape == 0) // the result, 1 held or 2 taken, with A's 16-bit immediates
            cpu0 += {0xF0, 0x07, 0xA9, 0x01, 0x00, 0x8D, r, rh, 0xDB, 0xA9, 0x02, 0x00, 0x8D, r, rh, 0xDB};
        else
            cpu0 += {0xF0, 0x06, 0xA9, 0x01, 0x8D, r, rh, 0xDB, 0xA9, 0x02, 0x8D, r, rh, 0xDB};
        struct Fetches final : CycleObserver
        {
            uint64_t stz{0}, tsb{0};
            void on_cycle(const BusCycle &c) override
            {
                const bool one = (c.status & BusCycle::STATUS_CPU1) != 0;
                if (c.sync && one && c.data == 0x9C && !stz)
                    stz = c.cycle;
                if (c.sync && !one && c.data == 0x0C && !tsb)
                    tsb = c.cycle;
            }
        } fetches;
        Dual m(start_cpu1(RELEASE_AT), cpu1, {{LOCK, {0x02, 0x80}}, {RESULT, {0, 0}}, {DONE1, {0xFF, 0xFF}}, {RELEASE_AT, cpu0}},
               &fetches, exact, lock_of(by_address));
        Release out;
        if (!m.ok)
            return out;
        // Until both are done: CPU 0's result stored, and CPU 1 past its STZ (DONE1 cleared after it).
        m.rig.run_until([&](const Rig &) { return m.word(RESULT) != 0 && m.word(DONE1) != 0xFFFF; }, ms(2), cpu_cycles(500));
        out.offset = static_cast<long>(fetches.tsb) - static_cast<long>(fetches.stz);
        const uint16_t w = m.word(LOCK);
        const bool free = shape == 0 ? w == 0 : (w >> 8) == 0;
        switch (m.word(RESULT))
        {
        case 1:
            out.order = free ? Order::TsbFirst : Order::Lost;
            break;
        case 2:
            out.order = Order::StzFirst;
            break;
        default:
            break;
        }
        return out;
    }
} // namespace

TEST(cpu1_stz_release_against_cpu0_tsb)
{
    for (const bool exact : {false, true})
        for (const bool by_address : {false, true})
            for (int shape = 0; shape < 3; ++shape)
            {
                // Delays from well before the two instructions meet to well after: offsets about -14 to +16.
                std::set<long> offsets;
                bool tsb_first = false, stz_first = false;
                for (int delay = 66; delay <= 96; ++delay)
                {
                    const Release r = release(shape, delay, exact, by_address);
                    offsets.insert(r.offset);
                    if (r.order == Order::Lost || r.order == Order::Other)
                        std::printf("  %s, lock=%s, shape %d, offset %ld: %s\n", exact ? "exact" : "fast",
                                    by_address ? "address" : "card", shape, r.offset,
                                    r.order == Order::Lost ? "the release lost" : "no result");
                    CHECK(r.order != Order::Lost);
                    CHECK(r.order != Order::Other);
                    tsb_first = tsb_first || r.order == Order::TsbFirst;
                    stz_first = stz_first || r.order == Order::StzFirst;
                }
                CHECK(tsb_first); // the sweep spans the window: both orders seen,
                CHECK(stz_first);
                for (long o = -8; o <= 8; ++o) // and every offset where the two instructions' cycles overlap
                    CHECK(offsets.count(o) == 1);
            }
}
