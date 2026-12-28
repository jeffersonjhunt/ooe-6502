/**
 * @file emulator.cpp
 * @brief Run loop implementation.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "emulator.h"

#include <chrono>
#include <thread>

#include "emu_log.h"
#include "pacing.h"

namespace ooe::emu
{
    namespace
    {
        const char *TAG = "emulator";

        constexpr uint8_t CTRL_C = 0x03;
    } // namespace

    template <typename Cpu>
    void BasicEmulator<Cpu>::run(RunSignals &signals)
    {
        using clock = std::chrono::steady_clock;
        const volatile std::sig_atomic_t &quit = signals.quit;
        debugger_.on_step([this] { after_step(); });
        bus_.set_keep_irq(true); // this loop says when the host has had its turn (host_changed(), bring_host_fed())
        if constexpr (std::is_same_v<Cpu, Cpu65816>)
            if (pair_)
                debugger_.set_pair(pair_, [this] { after_step(false); }); // its step, of the selected CPU
        debugger_.on_interrupt([&signals] { return signals.quit != 0 || signals.interrupt != 0; });

        // Paced from (start, start_cycles), re-based whenever the rate changes
        // or running resumes; the totals are only for the log.
        auto start = clock::now();
        uint64_t start_cycles = cpu_.cycles();
        double run_secs = 0; // excluding time halted
        uint64_t run_cycles = 0;
        auto add_stretch = [&] {
            run_secs += std::chrono::duration<double>(clock::now() - start).count();
            run_cycles += cpu_.cycles() - start_cycles;
        };
        auto rebase = [&] {
            start = clock::now();
            start_cycles = cpu_.cycles();
        };

        while (!quit && !quit_asked())
        {
            if (halted())
            {
                std::string line;
                if (!terminal_.read_line(prompt().c_str(), line, signals.quit))
                    break; // end of input, or a signal: either way, done
                signals.interrupt = 0;
                signals.in_command = 1;
                bus_.bring_host_fed();
                const std::string out = command(line); // a step's IRQ checks come after what it changed
                bus_.host_changed();
                signals.in_command = 0;
                terminal_.write(out);
                terminal_.update_screen();
                update_clock(); // a step can enter Apple II mode, a reset leave it
                if (!halted())
                {
                    if (card_)
                        card_->resume(); // if the card stopped it, it lets go too
                    rebase(); // the clock restarts on resume
                }
                continue;
            }

            if (!handle_key(terminal_.poll_key()))
                break;
            if (!halted())
            {
                bus_.host_changed(); // the keys, the script's input, the debugger's commands since the last slice
                if (pair_)
                    run_pair_slice(); // the dual-816 card's two cores
                else
                    run_slice();
                bus_.bring_host_fed(); // as the slice leaves them, for what the host does next
            }
            terminal_.update_screen();
            if (slice_ && !slice_())
                break;
            const bool new_rate = update_clock();
            if (Terminal::resumed() || new_rate)
            {
                add_stretch();
                rebase(); // pace from here, at the new rate, or not racing back a stop
            }

            if (halted())
            {
                add_stretch();
                continue;
            }

            if (clock_hz_ > 0)
            {
                const auto due = start + cycles_to_time(cpu_.cycles() - start_cycles, clock_hz_);
                if (due - clock::now() > std::chrono::milliseconds(1))
                    std::this_thread::sleep_until(due);
            }
        }
        if (!halted())
            add_stretch();
        debugger_.on_step(nullptr); // it outlives this loop
        debugger_.on_interrupt(nullptr);
        EMU_LOGI(TAG, "%llu cycles in %.2f s running (%.3f MHz)", static_cast<unsigned long long>(run_cycles),
                 run_secs, run_secs > 0 ? static_cast<double>(run_cycles) / run_secs / 1e6 : 0.0);
    }

    template <typename Cpu>
    bool BasicEmulator<Cpu>::update_clock()
    {
        const uint32_t fixed = bus_.clock_hz(); // Apple II mode: the clock card's
        const uint32_t hz = fixed ? fixed : base_hz_;
        if (hz == clock_hz_)
            return false;
        EMU_LOGI(TAG, "clock %u Hz", hz);
        clock_hz_ = hz;
        if (clock_changed_)
            clock_changed_(hz);
        return true;
    }

    template <typename Cpu>
    void BasicEmulator<Cpu>::run_pair_slice()
    {
        if constexpr (std::is_same_v<Cpu, Cpu65816>)
        {
            const uint64_t start = cpu_.cycles();
            while (cpu_.cycles() - start < SLICE_CYCLES)
            {
                if (cpu_.state() == Cpu::State::Stopped && !pair_->cpu1_alive())
                    break; // CPU 0 stopped, CPU 1 neither running nor able to wake: reported below
                const unsigned n = pair_->next();
                // The debugger's breakpoints are its selected CPU's; the card's compare sees MONSEL's CPU's fetches
                // (CPU 0's while it names none), asked with the bus that CPU's (ooe-6502 issue 114). Each is asked
                // while that CPU is between instructions and may start one in this step (the cores interleave, issue
                // 115), with its own PC.
                const unsigned s = debugger_.selected();
                const Registers816 &rs = pair_->core(s).regs();
                if (pair_->at_boundary(s) && (n == s || pair_->runnable(s)) &&
                    debugger_.check(static_cast<uint32_t>(rs.pbr) << 16 | rs.pc))
                {
                    terminal_.write("\n" + debugger_.halt("break"));
                    break;
                }
                const unsigned w = watched_cpu();
                const Registers816 &rw = pair_->core(w).regs();
                const uint32_t pc = static_cast<uint32_t>(rw.pbr) << 16 | rw.pc;
                const bool watched = pair_->at_boundary(w) && (n == w || pair_->runnable(w));
                // Asked again where it let that CPU through, before the CPU has moved (the step made only the other's
                // instruction), the answer stands, so the card's one-shot skip is used by the instruction it is for
                // (R122-4).
                const bool again = watched && w == let_cpu_ && pair_->core(w).cycles() == let_cycles_ && pc == let_pc_;
                if (card_ && !again && (watched || card_->halted()))
                {
                    if (w == 1 && watched)
                        bus_.select_cpu(1, pair_->core(1).cycles()); // between its instructions: its own count
                    let_cpu_ = CpuPair::CPUS;
                    if (!card_->may_run_long(pc))
                    {
                        pair_->home();
                        terminal_.write("\n" + debugger_.halt("panel"));
                        break;
                    }
                    if (watched)
                    {
                        let_cpu_ = w;
                        let_cycles_ = pair_->core(w).cycles();
                        let_pc_ = pc;
                    }
                }
                pair_->step();
                pair_->home(); // the rest, and the debugger, are CPU 0's
                after_step(false);
            }
            // STP on CPU 0 with CPU 1 not running stops the clock, as run_slice() says.
            const bool stopped = cpu_.state() == Cpu::State::Stopped && !pair_->cpu1_alive();
            if (stopped && !stop_reported_ && !halted())
            {
                stop_reported_ = true;
                terminal_.write("\n" + debugger_.halt("STP"));
            }
            else if (!stopped)
                stop_reported_ = false;
        }
    }

    template <typename Cpu>
    void BasicEmulator<Cpu>::run_slice()
    {
        unsigned ran = 0;
        while (ran < SLICE_CYCLES)
        {
            if (debugger_.check(break_pc()))
            {
                terminal_.write("\n" + debugger_.halt("break"));
                break;
            }
            bool may_run = true;
            if constexpr (std::is_same_v<Cpu, Cpu6502>)
                may_run = !card_ || card_->may_run(cpu_.regs().pc);
            else
                may_run = !card_ || card_->may_run_long(break_pc()); // PBR and PC: the OO-2's card compares 24 bits
            if (!may_run)
            {
                terminal_.write("\n" + debugger_.halt("panel"));
                break;
            }
            ran += cpu_.step();
            after_step();
        }

        // STP stops the clock for good; say so once rather than idle silently.
        if (cpu_.state() == Cpu::State::Stopped && !stop_reported_ && !halted())
        {
            stop_reported_ = true;
            terminal_.write("\n" + debugger_.halt("STP"));
        }
        else if (cpu_.state() != Cpu::State::Stopped)
            stop_reported_ = false;
    }

    template <typename Cpu>
    void BasicEmulator<Cpu>::after_step(bool irq)
    {
        // Level-sensitive, sampled after every instruction (devices keep
        // time in lockstep, so a timer fires at the right instruction).
        // irq() does nothing while I is set, except end a WAI.
        if (irq && bus_.irq())
            cpu_.irq();
        if (bus_.take_reset()) // the north bridge entering Apple II mode
        {
            bus_.pulse_reset();
            cpu_.reset();
            if (pair_)
                pair_->reset(); // CPUCTL cleared: CPU 1 held in reset
        }
        if (card_ && card_->take_nmi())
        {
            if constexpr (std::is_same_v<Cpu, Cpu65816>)
                if (pair_)
                    pair_->finish(0); // between CPU 0's instructions
            cpu_.nmi();
        }
        if (card_ && card_->take_start())
        {
            bus_.reset(); // START: the hard reset, through the north bridge
            cpu_.reset();
            if (pair_)
                pair_->reset();
        }
    }

    template <typename Cpu>
    bool BasicEmulator<Cpu>::handle_key(uint8_t key)
    {
        if (key == 0)
            return true;
        EMU_LOGD(TAG, "key %02X", key);
        if (key == Terminal::DEBUG_KEY)
        {
            terminal_.write("\n" + debugger_.halt("Ctrl-]"));
            return true;
        }
        // Only reached with ISIG off; normally Ctrl-C arrives as SIGINT.
        return key != CTRL_C;
    }

    template class BasicEmulator<Cpu6502>;
    template class BasicEmulator<Cpu65816>;
} // namespace ooe::emu
