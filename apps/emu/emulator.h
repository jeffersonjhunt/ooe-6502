#pragma once

/**
 * @file emulator.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The run loop: keyboard, a slice of cycles, devices, IRQ, screen.
 * @version 0.10.0
 * @date 2026-12-27
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Time is CPU cycles, counted exactly by the core since Phase 4; devices
 * keep it in lockstep through the decoder (Phase 3b). The loop runs whole
 * instructions, checking IRQ after each, until a slice of SLICE_CYCLES has
 * passed, then services the host. With a clock
 * rate it sleeps to keep emulated time level with wall time; it only sleeps
 * once ahead by more than a millisecond, so the host's sleep granularity
 * does not set the speed.
 *
 * The debugger can stop it between any two instructions: a breakpoint
 * (checked before every instruction), Ctrl-], STP, or --halt. While halted
 * the loop reads debugger commands instead of running, and on resuming the
 * clock starts afresh, so time spent at the prompt (or stopped by Ctrl-Z)
 * is not raced back. A breakpoint is checked only before an opcode fetch,
 * not on the idle cycles of WAI or STP. The debugger's steps do the same
 * work after each instruction as running does (after_step()).
 *
 * A Console card (console_card.h) can stop it too: before each instruction
 * the loop asks it (may_run()), so its HALT, a halting breakpoint or a
 * program setting CTRL's HALT lands at the debugger as "panel", and
 * resuming the debugger releases the card. Its /NMI requests are taken
 * after the instruction that made them, and START resets the machine.
 *
 * A host can watch each slice (on_slice()): after every slice that ran, and
 * the screen's update, it is called, and returning false ends the run. The
 * headless options (headless.h) use it to end a run on a condition, to stop
 * at the debugger after a wait, and to feed the USB card scripted input.
 *
 * The loop is written once over either core (BasicEmulator<Cpu>): a
 * Cpu6502 (Emulator, with the Debugger) or the OO-2's Cpu65816
 * (Emulator816, with the Debugger816: its stepping, its register view, its
 * disassembler and breakpoints at 24-bit addresses, PBR:PC).
 *
 * The dual-816 card's CPU 1 (0.9.0, ooe-6502 issue 113; --cpu1): given a CpuPair (set_pair()), a slice runs both
 * cores by its rule (cpu_pair.h), the pair sampling each core's IRQ, and the slice's cycles, the pacing and the
 * debugger's breakpoints are CPU 0's. The Console card halts both; its compare is asked before CPU 0's instructions.
 * The debugger shows and steps CPU 0 alone, as before; a selected CPU is issue 114's (E5). Without a pair the loop
 * is as before. 0.10.0 (issue 115): the pair interleaves the cores cycle by cycle, so the breakpoints and the card's
 * compare are asked while CPU 0 is between instructions and may start one, the step runs until CPU 0's instruction is
 * whole, and an NMI waits for it (CpuPair::finish()).
 */

#include <csignal>
#include <cstdint>
#include <functional>
#include <string>
#include <type_traits>

#include "console_card.h"
#include "cpu6502.h"
#include "cpu65816.h"
#include "cpu_pair.h"
#include "debugger.h"
#include "debugger816.h"
#include "decoder.h"
#include "terminal.h"

namespace ooe::emu
{
    /// Written by main()'s signal handlers. Ctrl-C during a debugger
    /// command (a long step) ends the command, not the app.
    struct RunSignals
    {
        volatile std::sig_atomic_t quit = 0;
        volatile std::sig_atomic_t in_command = 0; ///< the run loop is in Debugger::command()
        volatile std::sig_atomic_t interrupt = 0;  ///< Ctrl-C while in_command
    };

    template <typename Cpu>
    class BasicEmulator
    {
    public:
        /// Cycles between keyboard/screen polls: 64 us at 1 MHz.
        static constexpr unsigned SLICE_CYCLES = 64;
        /// The core's debugger: the 6502's Debugger, or the 65816's Debugger816.
        using CpuDebugger = std::conditional_t<std::is_same_v<Cpu, Cpu6502>, Debugger, Debugger816>;

        /// Borrows everything; main() owns it and outlives run().
        /// `clock_hz` of 0 runs flat out. `card` may be nullptr (no console line).
        BasicEmulator(Cpu &cpu, Decoder &bus, Terminal &terminal, CpuDebugger &debugger, uint32_t clock_hz,
                      ConsoleCard *card = nullptr)
            : cpu_(cpu), bus_(bus), terminal_(terminal), debugger_(debugger), base_hz_(clock_hz),
              clock_hz_(clock_hz), card_(card)
        {
        }

        /// Called when the machine's mode fixes a new clock (Apple II mode),
        /// or gives it back (a hard reset), for the cards.
        void on_clock_change(std::function<void(uint32_t)> f) { clock_changed_ = std::move(f); }
        /// Called after each slice that ran and the screen's update; false ends the run.
        void on_slice(std::function<bool()> f) { slice_ = std::move(f); }
        /// The dual-816 card's two cores, CPU 0 this loop's `cpu` (not owned; nullptr: one CPU). A 65816's only.
        void set_pair(CpuPair *pair) { pair_ = pair; }
        /// Run until Ctrl-C, the debugger's quit, end of input at its
        /// prompt, `signals.quit` becoming true, or on_slice()'s false.
        void run(RunSignals &signals);

    private:
        /// @return false when the key asks to quit
        bool handle_key(uint8_t key);
        /// One slice of SLICE_CYCLES, or less if a breakpoint stops it.
        void run_slice();
        /// The same with the pair: both cores, CPU 0's breakpoints and the card's compare before CPU 0's instructions.
        void run_pair_slice();
        /// The debugger's step with the pair: both cores until CPU 0 has made one instruction (R118-4).
        void step_pair_once();
        /// After every instruction, run or stepped: IRQ (unless the pair sampled it: `irq` false), resets, the card's
        /// NMI and START.
        void after_step(bool irq = true);
        /// The mode's clock if it fixes one, else --clock. @return true if it changed
        bool update_clock();
        bool halted() const { return debugger_.halted(); }
        bool quit_asked() const { return debugger_.quit(); }
        std::string command(const std::string &line) { return debugger_.command(line); }
        /// Where the next opcode is fetched, as the debugger's breakpoints name it: PC, or PBR and PC.
        auto break_pc() const
        {
            if constexpr (std::is_same_v<Cpu, Cpu6502>)
                return cpu_.regs().pc;
            else
                return static_cast<uint32_t>(cpu_.regs().pbr) << 16 | cpu_.regs().pc;
        }

        Cpu &cpu_;
        Decoder &bus_;
        Terminal &terminal_;
        CpuDebugger &debugger_;
        uint32_t base_hz_;  ///< --clock
        uint32_t clock_hz_; ///< what the loop paces by now
        std::function<void(uint32_t)> clock_changed_;
        std::function<bool()> slice_;
        ConsoleCard *card_;
        CpuPair *pair_{nullptr};
        bool stop_reported_{false};
    };

    using Emulator = BasicEmulator<Cpu6502>;
    using Emulator816 = BasicEmulator<Cpu65816>;
} // namespace ooe::emu
