#pragma once

/**
 * @file debugger816.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The line-command debugger for a W65C816S: its step, its registers, its disassembly, 24-bit breakpoints.
 * @version 0.2.0
 * @date 2026-12-26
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
 */

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "bus_trace.h"
#include "cpu65816.h"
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
            if (breaks_.empty() || cpu_.state() != Cpu65816::State::Running)
                return false;
            if (skip_armed_)
            {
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
        /// (0.2.0) How a step runs the CPU's one instruction, in place of its step() and on_step()'s: the dual-816
        /// card's pair (ooe-6502 issue 113) runs both cores until CPU 0 has made one, so CPU 1 keeps pace. None:
        /// step().
        void on_run_one(std::function<void()> f) { run_one_ = std::move(f); }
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
        uint32_t pc() const { return static_cast<uint32_t>(cpu_.regs().pbr) << 16 | cpu_.regs().pc; }

    private:
        std::string step(unsigned count);
        std::string fetch(uint32_t addr, unsigned count, bool physical) const;
        std::string list(uint32_t addr, unsigned count) const;
        std::string line_at(uint32_t pc, unsigned *length = nullptr) const;
        std::string set_registers(const std::vector<std::string> &settings);
        std::string breakpoints() const;

        Cpu65816 &cpu_;
        Decoder &bus_;
        const Symbols &symbols_;
        BusTrace *trace_;
        std::set<uint32_t> breaks_;
        bool halted_{false};
        bool quit_{false};
        bool skip_armed_{false}; ///< resumed: don't break at stop_pc_ first
        uint32_t stop_pc_{0};    ///< where it last halted or stepped to
        std::function<void()> after_step_;
        std::function<void()> run_one_; ///< on_run_one()'s, or none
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
