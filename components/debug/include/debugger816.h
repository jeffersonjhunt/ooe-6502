#pragma once

/**
 * @file debugger816.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The line-command debugger for a W65C816S: its step, its registers, its disassembly, 24-bit breakpoints.
 * @version 0.3.1
 * @date 2026-12-27
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The OO-2's M2 (oo-2's hw/design.md, "The 65C816 core's remaining work", item 3). The 6502's Debugger
 * (debugger.h), with the same commands and the same contract for the run loop (check() before each
 * instruction, halt(), on_step(), the views), for a Cpu65816:
 *
 *   r  run                 leave the debugger
 *   s  step [N]            N instructions, default 1; up to 32 each shown before it runs
 *   f  fetch ADDR [N]      N bytes from ADDR, default 16, as the CPU sees them now (the bridge's map)
 *   fp fetch-physical ADDR [N]  the same at a physical address (A0-A23, the CPU card's view)
 *   st store ADDR BYTE...  write as the CPU would (a bus cycle each, through the bridge's map)
 *   x  regs [R=V ...]      show, or set C (or A) X Y S D DBR PBR P E and PC (a 24-bit PC sets PBR too)
 *   l  list [ADDR] [N]     disassemble N (default 8) from ADDR (default PBR:PC), at the CPU's M and X
 *   b  break [ADDR]        set a breakpoint, or list them
 *   d  delete ADDR|all     remove breakpoints
 *   t  trace on|off        pause or resume the bus trace
 *      reset               the reset sequence
 *   q  quit                end the emulator
 *
 * Addresses are A0-A23: a label (from an ld65 -Ln file's 24-bit addresses, symbols.h), hex of up to six digits
 * with or without `$`, or `BB:AAAA` as the status line writes the PC (resolve_long()). Values are hex, counts
 * decimal. A breakpoint is at a 24-bit address: it stops before the opcode fetch at PBR:PC. The disassembler
 * (disasm65816.h) shows the instruction at PC with the CPU's own widths, and `l` lists on at the widths the CPU
 * has now (a REP or SEP in the list doesn't change them).
 *
 * The dual-816 card's CPU 1 (0.3.0, ooe-6502 issue 114; the oocs wiki's "dual-816 E1 two cores", 3.8): given the pair
 * (set_pair()), `cpu 0|1` selects a CPU, which the prompt names (prompt()). The views (registers, the listing at PC,
 * the register edits) and the breakpoints are the selected CPU's, and a step runs the pair until the selected CPU has
 * made its instruction, the other running what the pair's rule gives it meanwhile, so stepping doesn't change the
 * run. A selected CPU that can't run (held in reset, parked, in WAI or STP) gets one step of the pair. Memory is read
 * as CPU 0 sees it (CPU 1's private page isn't shown as CPU 1's). Without a pair it is as before.
 */

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "bus_trace.h"
#include "cpu65816.h"
#include "cpu_pair.h"
#include "decoder.h"
#include "symbols.h"

namespace ooe::emu
{
    class Debugger816
    {
    public:
        /// Borrows everything. `trace` may be nullptr (no --trace).
        Debugger816(Cpu65816 &cpu, Decoder &bus, const Symbols &symbols, BusTrace *trace = nullptr)
            : cpu_(cpu), bus_(bus), symbols_(symbols), trace_(trace)
        {
        }

        /// Execute one command line. @return the text to show, each line ending in '\n'
        std::string command(const std::string &line);
        /// Stop running and say why. @return the status to show
        std::string halt(const std::string &why);
        bool halted() const { return halted_; }
        bool quit() const { return quit_; }

        /// For the run loop, before each step: true if the CPU is about to fetch an opcode at a breakpoint
        /// (`pc`: PBR and PC, A0-A23), and the debugger is now halted. As Debugger::check(): not while it idles
        /// in WAI or STP, and not first after a resume where it halted.
        bool check(uint32_t pc)
        {
            if (breaks_.empty() || core().state() != Cpu65816::State::Running)
                return false;
            if (skip_armed_)
            {
                // Kept until the CPU has left the place it halted (R122-4): with two cores, a step can end with only the
                // other's instruction made, and this one asked again at the same boundary.
                if (pc == stop_pc_ && core().cycles() == skip_cycles_)
                    return false;
                skip_armed_ = false;
                if (pc == stop_pc_)
                    return false;
            }
            if (!breaks_.count(pc))
                return false;
            halted_ = true;
            stop_pc_ = pc;
            return true;
        }
        bool any_breakpoints() const { return !breaks_.empty(); }

        /// What the run loop does after each instruction, so a step does the same.
        void on_step(std::function<void()> f) { after_step_ = std::move(f); }
        /// (0.3.0) The dual-816 card's two cores (not owned; nullptr: one CPU, as before), CPU 0 the debugger's `cpu`:
        /// a step runs the pair (CpuPair::step(), then home()), and `after` after each of its steps, in place of
        /// on_step()'s (the run loop's resets, NMI and START: the pair samples the IRQs).
        void set_pair(CpuPair *pair, std::function<void()> after = {})
        {
            pair_ = pair;
            after_pair_ = std::move(after);
            if (!pair_)
                selected_ = 0;
        }
        /// (0.3.0) The CPU the views show and a step steps: 0, or 1 after `cpu 1` with a pair.
        unsigned selected() const { return selected_; }
        /// (0.3.0) The prompt: "debug> ", or with a pair the selected CPU's, "debug cpu1> ".
        std::string prompt() const { return pair_ ? "debug cpu" + std::to_string(selected_) + "> " : "debug> "; }
        /// Polled during a long step: true (Ctrl-C) cuts it short.
        void on_interrupt(std::function<bool()> f) { interrupted_ = std::move(f); }
        /// A command `name` showing what `show` returns; `help` its line in the help, ending in '\n'.
        void add_view(std::string name, std::string help, std::function<std::string()> show)
        {
            views_.push_back(View{std::move(name), std::move(help), std::move(show), nullptr, nullptr});
        }
        /// A command `name` given the words after it.
        void add_command(std::string name, std::string help,
                         std::function<std::string(const std::vector<std::string> &args)> run)
        {
            views_.push_back(View{std::move(name), std::move(help), nullptr, std::move(run), nullptr});
        }
        /// A command `name` given the rest of its line as typed (Debugger::add_line_command()).
        void add_line_command(std::string name, std::string help, std::function<std::string(const std::string &rest)> run)
        {
            views_.push_back(View{std::move(name), std::move(help), nullptr, nullptr, std::move(run)});
        }

        /// Registers, flags and the next instruction (status65816()).
        std::string status() const;
        /// A 24-bit address: a label, hex, or BB:AAAA (resolve_long()).
        bool parse_address(const std::string &s, uint32_t &addr) const { return resolve_long(symbols_, s, addr); }
        /// @return whether it is new
        bool add_breakpoint(uint32_t addr) { return breaks_.insert(addr & 0xFFFFFF).second; }
        /// PBR and PC: where the next opcode is fetched.
        uint32_t pc() const { return static_cast<uint32_t>(core().regs().pbr) << 16 | core().regs().pc; }
        /// The selected CPU's core.
        Cpu65816 &core() { return pair_ ? pair_->core(selected_) : cpu_; }
        const Cpu65816 &core() const { return pair_ ? pair_->core(selected_) : cpu_; }

    private:
        std::string step(unsigned count);
        std::string fetch(uint32_t addr, unsigned count, bool physical) const;
        std::string list(uint32_t addr, unsigned count) const;
        std::string line_at(uint32_t pc, unsigned *length = nullptr) const;
        std::string set_registers(const std::vector<std::string> &settings);
        std::string breakpoints() const;
        /// One instruction of the selected CPU's, by the pair: see set_pair().
        void step_pair();

        Cpu65816 &cpu_;
        Decoder &bus_;
        const Symbols &symbols_;
        BusTrace *trace_;
        std::set<uint32_t> breaks_;
        bool halted_{false};
        bool quit_{false};
        bool skip_armed_{false}; ///< resumed: don't break at stop_pc_ first
        uint32_t stop_pc_{0};    ///< where it last halted or stepped to
        uint64_t skip_cycles_{0}; ///< the CPU's count when resumed: skip_armed_ holds while it is still there
        std::function<void()> after_step_;
        CpuPair *pair_{nullptr};          ///< set_pair()'s, or none
        std::function<void()> after_pair_; ///< set_pair()'s
        unsigned selected_{0};             ///< `cpu`'s
        std::function<bool()> interrupted_;
        struct View
        {
            std::string name, help;
            std::function<std::string()> show;
            std::function<std::string(const std::vector<std::string> &)> run;
            std::function<std::string(const std::string &)> run_line;
        };
        std::vector<View> views_;
    };
} // namespace ooe::emu
