#pragma once

/**
 * @file cpu_pair.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The dual-816 card's two W65C816S on one bus, a whole instruction at a time.
 * @version 0.1.0
 * @date 2026-12-26
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooe-6502 issue 113 (Dual-816 E4), by the design of issue 110 (E1, the oocs wiki's "dual-816 E1 two cores"), its
 * option (b), the owner's Q2: whole instructions, the reference model's order holding between instructions, not inside
 * them (oo-2's hw/design.md, "The dual-816 card in the emulator"; cycle by cycle is issue 115's). The run loops make a
 * CpuPair only when the machine fits CPU 1 (its second `cpu w65c816s` line, with the switch on); a machine with one CPU
 * steps its core as before, and none of this is reached.
 *
 * - **The rule:** the instruction that starts first runs first. CPU 1's cycle n starts 16 master ticks after CPU 0's
 *   (CPU1_TICKS), so CPU 0 runs when the tick its next cycle starts at is at or before CPU 1's: on the OO-2's 28 ticks
 *   a cycle, when its count is at or below CPU 1's, a tie going to CPU 0. Nothing else decides the order, and it
 *   depends only on the two counts, so the same input gives the same run, and a run split into budgets anywhere picks
 *   the same instructions.
 * - **The bus follows the core that runs** (Decoder::select_cpu()): its time is that core's count and its pins that
 *   core's last, and the bridge is told (NorthBridge::set_reader()) so that its copies of the registers for each CPU,
 *   the private page and its queue's per-CPU state are that CPU's. A device the core behind reaches has already been
 *   caught up by the core ahead, by at most one instruction, and stays where it is (a device is never moved back).
 * - **A core that can't run isn't stepped:** CPU 1 held in reset (RUN1 clear) or parked (PARK1), and either core in
 *   WAI or STP while the other runs. After each instruction it is brought level with the core that ran
 *   (Cpu65816::idle_to()), its idle cycles counted with no bus cycle. With neither able to run, CPU 0 steps its idle
 *   cycle, so time moves and interrupts are sampled, and CPU 1 follows.
 * - **Interrupts:** each core samples its own /IRQ (Decoder::irq(cpu)) after each of its own instructions, as one CPU
 *   does. A core in WAI is sampled after each of the other's instructions too, and woken when its line is high: brought
 *   level, then its irq(), which ends WAI and takes the interrupt if I is clear. The IPI is a level held until IPIACK,
 *   so one sent just before the WAI is still pending when the WAI begins, and the sample after it wakes the core at
 *   once. Before each sample an alongside DMA controller is caught up to the bus's time (Decoder::catch_up_master()),
 *   so its terminal count is seen. NMI is CPU 0's alone: the run loop's.
 * - **Starting CPU 1** (oo-2's hw/design.md, "Starting CPU 1"): at the first boundary after RUN1 is set, CPU 1 is put
 *   level with CPU 0 and reset; its reset vector fetch is the bridge's START1, which sets SEEN. RUN1 cleared holds it in
 *   reset again from its next boundary; PARK1 stops it at its next boundary and resumes it where it was. A /RESET of the
 *   machine (reset()) clears CPUCTL, so CPU 1 is held.
 * - **The lock:** an instruction runs whole, so no cycle of the other CPU falls inside a read-modify-write's MLB and the
 *   lock's rule holds by construction; the DMA controller keeps each CPU's MLB apart (DmaController's locked_).
 */

#include <cstdint>

#include "cpu65816.h"
#include "decoder.h"

namespace ooe::emu
{
    class CpuPair
    {
    public:
        static constexpr unsigned CPUS = 2;
        /// CPU 1's cycle n starts this many master ticks after CPU 0's (oo-2's hw/design.md, the reference model).
        static constexpr uint64_t CPU1_TICKS = 16;

        /// One step: the core that ran (or idled) and the cycles of that instruction (Cpu65816::step()'s); an
        /// interrupt entry that follows it, on either core, isn't counted here.
        struct Turn
        {
            unsigned cpu{0};
            unsigned cycles{0};
        };

        /// `cpu0` the machine's CPU (not owned) on `bus` (not owned); CPU 1 is a core of this pair's own on the same bus,
        /// held in reset until RUN1. Both must outlive the pair.
        CpuPair(Cpu65816 &cpu0, Decoder &bus);
        CpuPair(const CpuPair &) = delete;
        CpuPair &operator=(const CpuPair &) = delete;

        /// CPU `n`'s core: 0 the machine's, 1 the pair's own.
        Cpu65816 &core(unsigned n) { return n == 1 ? cpu1_ : cpu0_; }
        const Cpu65816 &core(unsigned n) const { return n == 1 ? cpu1_ : cpu0_; }
        /// CPU 0's count: the machine's time.
        uint64_t cycles() const { return cpu0_.cycles(); }
        /// CPU 1 is out of reset: RUN1 set and its reset made.
        bool started() const { return started_; }
        /// CPU `n` would be stepped: running (not in WAI or STP), and for CPU 1 started and not parked.
        bool runnable(unsigned n) const;
        /// CPU 1 can still run, so time must move: runnable, or started, not parked and in WAI, where its tick, an IPI
        /// or a card's interrupt routed to it can wake it (R118-5). With CPU 0 in STP the machine stops only without
        /// this.
        bool cpu1_alive() const;
        /// The core step() runs next.
        unsigned next() const;
        /// One instruction on the core the rule picks (an idle cycle of CPU 0's when neither can run), then each core's
        /// interrupt sampled as above and the other brought level.
        Turn step();
        /// After a /RESET of the machine (Decoder::reset() or pulse_reset(), which clear CPUCTL): CPU 1 held in reset, the
        /// bus CPU 0's. The caller resets CPU 0, after home().
        void reset();
        /// The bus CPU 0's (its time and pins), for what the run loop does between steps with CPU 0 (its NMI, a reset).
        void home() { select(0); }
        /// Watch CPU 1's cycles (BusCycle::STATUS_CPU1 set) as CPU 0's are watched. Not owned; nullptr to stop.
        void set_observer(CycleObserver *observer) { cpu1_.set_observer(observer); }

    private:
        void select(unsigned n);
        /// RUN1 as the bridge holds it: CPU 1 started at its first boundary after RUN1 is set, held when it is clear.
        void follow_run1();
        /// CPU `k`, not stepped, brought level with CPU `n`, which was.
        void level(unsigned k, unsigned n);

        Cpu65816 &cpu0_;
        Decoder &bus_;
        Cpu65816 cpu1_;
        bool started_{false};
    };
} // namespace ooe::emu
