/**
 * @file debugger816.cpp
 * @brief The 65816's debugger commands.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "debugger816.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>

#include "disasm65816.h"

namespace ooe::emu
{
    namespace
    {
        /// Steps up to this many are shown one instruction per line.
        constexpr unsigned SHOW_EACH_STEP = 32;
        /// A step of one CPU by the pair, counted in instructions (turns), not cycles: the CPU asked for runs within
        /// an instruction of the other's, so this only ends a step the rule could never give. A CPU whose count got
        /// far ahead in one cycle (a long DMA take, a slow card's /WAIT) could need more of the other's instructions
        /// than this; the step then ends without it having moved, and the next `s` goes on.
        constexpr unsigned STEP_LIMIT = 64;

        const char HELP[] =
            "r  run                 leave the debugger and run\n"
            "s  step [N]            execute N instructions (default 1)\n"
            "f  fetch ADDR [N]      show N bytes (default 16) as the CPU sees them now; no side effects\n"
            "fp fetch-physical ADDR [N]  the same at a physical address (A0-A23)\n"
            "st store ADDR BYTE...  write bytes as the CPU would (ROM stays read-only)\n"
            "x  regs [R=V ...]      show registers, or set C X Y S D DBR PBR P E PC\n"
            "l  list [ADDR] [N]     disassemble N instructions (default 8) from ADDR (default PBR:PC)\n"
            "b  break [ADDR]        set a breakpoint, or list them\n"
            "d  delete ADDR|all     remove breakpoints\n"
            "t  trace on|off        pause or resume the bus trace\n"
            "   reset               run the CPU's reset sequence (devices keep their state)\n"
            "   cpu [0|1]           with the dual-816 card's CPU 1: show or select the CPU the rest see and step\n"
            "q  quit                end the emulator\n"
            "Addresses are 24 bits: hex ($ optional, up to 6 digits), BB:AAAA, or labels; `$` forces hex.\n"
            "Values are hex; counts decimal.\n";

        std::vector<std::string> words(const std::string &line)
        {
            std::istringstream in(line);
            std::vector<std::string> w;
            for (std::string s; in >> s;)
                w.push_back(s);
            return w;
        }

        /// What follows a line's first word and the one space or tab after it, without the line's end.
        std::string rest_of(const std::string &line)
        {
            size_t at = line.find_first_not_of(" \t");
            at = at == std::string::npos ? line.size() : line.find_first_of(" \t\r\n", at);
            if (at == std::string::npos)
                return "";
            if (line[at] == ' ' || line[at] == '\t')
                ++at;
            std::string rest = line.substr(at);
            while (!rest.empty() && (rest.back() == '\n' || rest.back() == '\r'))
                rest.pop_back();
            return rest;
        }

        bool parse_hex(std::string s, unsigned max, unsigned &value)
        {
            if (!s.empty() && s[0] == '$')
                s.erase(0, 1);
            if (s.empty() || s.size() > 4)
                return false;
            for (const char c : s)
                if (!std::isxdigit(static_cast<unsigned char>(c)))
                    return false;
            value = static_cast<unsigned>(std::strtoul(s.c_str(), nullptr, 16));
            return value <= max;
        }

        bool parse_count(const std::string &s, unsigned &n)
        {
            char *end = nullptr;
            const unsigned long v = std::strtoul(s.c_str(), &end, 10);
            if (s.empty() || *end != '\0' || v == 0 || v > 1'000'000'000ul)
                return false;
            n = static_cast<unsigned>(v);
            return true;
        }

        std::string format(const char *fmt, unsigned a, unsigned b = 0)
        {
            char buf[128];
            std::snprintf(buf, sizeof buf, fmt, a, b);
            return buf;
        }

        /// BB:AAAA, as the status line writes an address.
        std::string long_text(uint32_t a) { return format("%02X:%04X", a >> 16 & 0xFF, a & 0xFFFF); }
    } // namespace

    std::string Debugger816::halt(const std::string &why)
    {
        halted_ = true;
        stop_pc_ = pc();
        return "halted (" + why + ")\n" + status();
    }

    std::string Debugger816::status() const
    {
        const std::string s = status65816(core(), bus_, &symbols_);
        if (!pair_)
            return s;
        // CPU 1 before RUN1, or after a reset: its registers are the ones it had (R120-9).
        const bool held = selected_ == 1 && !pair_->started();
        return "CPU " + std::to_string(selected_) + (held ? " (held in reset, RUN1 clear): " : ": ") + s;
    }

    std::string Debugger816::line_at(uint32_t at, unsigned *length) const
    {
        const Disassembly d = disassemble65816(bus_, at, core().m8(), core().x8(), &symbols_);
        std::string bytes;
        for (unsigned i = 0; i < d.length; ++i) // the bytes wrap within the bank, as the CPU fetches them
            bytes += format("%02X ", bus_.peek_long((at & 0xFF0000) | static_cast<uint16_t>(at + i)));
        if (length)
            *length = d.length;
        bytes.resize(std::max<size_t>(bytes.size(), 12), ' ');
        std::string out = long_text(at) + "  " + bytes + " ";
        if (const std::string *name = symbols_.name_at_long(at))
            out += *name + ": ";
        return out + d.text + "\n";
    }

    std::string Debugger816::step(unsigned count)
    {
        std::string out;
        bus_.host_changed(); // the host's calls since the last run or step: the lines looked at again (issue 126)
        for (unsigned i = 0; i < count; ++i)
        {
            const uint32_t at = pc();
            if (i > 0 && core().state() == Cpu65816::State::Running && breaks_.count(at))
            {
                out += "break at " + long_text(at) + format(" after %u instruction(s)\n", i);
                break;
            }
            if (i > 0 && i % 4096 == 0 && interrupted_ && interrupted_())
            {
                out += format("interrupted after %u instruction(s)\n", i);
                break;
            }
            if (count <= SHOW_EACH_STEP)
                out += line_at(at);
            if (pair_)
            {
                step_pair();
                continue;
            }
            cpu_.step();
            if (after_step_)
                after_step_();
            else if (bus_.irq())
                cpu_.irq();
        }
        bus_.bring_host_fed(); // as the steps leave them, for the host
        stop_pc_ = pc();
        return out + status();
    }

    void Debugger816::step_pair()
    {
        // The pair until the selected CPU has made its instruction, the other running what the rule gives it
        // meanwhile. A CPU that can't run gets one step of the pair: CPU 0 in WAI is brought level by CPU 1's, or makes
        // its own idle cycle (R118-4).
        // Who ran is the Turn step() returns (R120-2), and whether the CPU asked for can run is read on each try:
        // the other's instruction may park it or clear RUN1.
        const unsigned want = selected_;
        for (unsigned tries = 0; tries < STEP_LIMIT; ++tries)
        {
            const bool can = pair_->runnable(want);
            const CpuPair::Turn t = pair_->step();
            pair_->home();
            if (after_pair_)
                after_pair_();
            if (t.cpu == want || !can)
                break;
        }
    }

    std::string Debugger816::fetch(uint32_t addr, unsigned count, bool physical) const
    {
        std::string out;
        for (unsigned row = 0; row < count; row += 16)
        {
            const uint32_t base = (addr + row) & 0xFFFFFF;
            std::string hex, text;
            for (unsigned i = 0; i < 16 && row + i < count; ++i)
            {
                const uint32_t a = (base + i) & 0xFFFFFF;
                const uint8_t v = physical ? bus_.peek_physical(a) : bus_.peek_long(a);
                hex += format("%02X ", v);
                const auto c = static_cast<char>(v & 0x7F);
                text += std::isprint(static_cast<unsigned char>(c)) ? c : '.';
            }
            char buf[128];
            std::snprintf(buf, sizeof buf, "%s  %-48s %s\n", long_text(base).c_str(), hex.c_str(), text.c_str());
            out += buf;
        }
        return out;
    }

    std::string Debugger816::list(uint32_t addr, unsigned count) const
    {
        std::string out;
        for (unsigned i = 0; i < count; ++i)
        {
            unsigned length = 1;
            out += line_at(addr, &length);
            addr = (addr & 0xFF0000) | static_cast<uint16_t>(addr + length); // within the bank, as PC wraps
        }
        return out;
    }

    std::string Debugger816::set_registers(const std::vector<std::string> &settings)
    {
        Registers816 r = core().regs();
        for (const std::string &w : settings)
        {
            const size_t eq = w.find('=');
            std::string name = w.substr(0, eq);
            for (char &c : name)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const std::string value = eq == std::string::npos ? "" : w.substr(eq + 1);
            unsigned v = 0;
            uint32_t addr = 0;
            const bool word = name == "c" || name == "a" || name == "x" || name == "y" || name == "s" || name == "d";
            const bool byte = name == "dbr" || name == "pbr" || name == "p";
            if (name == "pc" && parse_address(value, addr))
            {
                r.pc = static_cast<uint16_t>(addr);
                if (addr > 0xFFFF || value.find(':') != std::string::npos)
                    r.pbr = static_cast<uint8_t>(addr >> 16); // a 24-bit PC: the bank too
            }
            else if (word && parse_hex(value, 0xFFFF, v))
                (name == "x" ? r.x : name == "y" ? r.y : name == "s" ? r.s : name == "d" ? r.d : r.a) =
                    static_cast<uint16_t>(v);
            else if (byte && parse_hex(value, 0xFF, v))
                (name == "dbr" ? r.dbr : name == "pbr" ? r.pbr : r.p) = static_cast<uint8_t>(v);
            else if (name == "e" && (value == "0" || value == "1"))
                r.e = value == "1";
            else
                return "bad register setting '" + w + "' (want e.g. C=1234, P=30, E=0 or PC=FF:1000)\n";
        }
        core().set_regs(r); // the widths as E and P say (emulation mode forces SH, XH and YH)
        return status();
    }

    std::string Debugger816::breakpoints() const
    {
        std::string out;
        for (const uint32_t a : breaks_)
        {
            out += long_text(a);
            if (const std::string *name = symbols_.name_at_long(a))
                out += "  " + *name;
            out += "\n";
        }
        return out.empty() ? "no breakpoints\n" : out;
    }

    std::string Debugger816::command(const std::string &line)
    {
        const std::vector<std::string> w = words(line);
        if (w.empty())
            return "";
        const std::string &cmd = w[0];
        auto arg_address = [&](size_t i, uint32_t &addr) { return i < w.size() && parse_address(w[i], addr); };
        auto arg_count = [&](size_t i, unsigned fallback, unsigned &n) {
            n = fallback;
            return i >= w.size() || parse_count(w[i], n);
        };
        const std::string bad = "bad arguments; 'h' for help\n";

        if (cmd == "h" || cmd == "help" || cmd == "?")
        {
            std::string help = HELP;
            for (const View &v : views_)
                help.insert(help.rfind("q  quit"), v.help);
            return help;
        }
        for (const View &v : views_)
        {
            if (cmd != v.name)
                continue;
            if (v.run_line)
                return v.run_line(rest_of(line));
            if (v.run)
                return v.run(std::vector<std::string>(w.begin() + 1, w.end()));
            return w.size() == 1 ? v.show() : bad;
        }
        if (cmd == "r" || cmd == "run")
        {
            halted_ = false;
            skip_armed_ = core().state() == Cpu65816::State::Running;
            skip_cycles_ = core().cycles();
            return "running\n";
        }
        if (cmd == "q" || cmd == "quit")
        {
            quit_ = true;
            return "";
        }
        if (cmd == "s" || cmd == "step")
        {
            unsigned n = 1;
            return w.size() <= 2 && arg_count(1, 1, n) ? step(n) : bad;
        }
        if (cmd == "x" || cmd == "regs")
            return w.size() == 1 ? status() : set_registers({w.begin() + 1, w.end()});
        if (cmd == "f" || cmd == "fetch" || cmd == "fp" || cmd == "fetch-physical")
        {
            uint32_t addr = 0;
            unsigned n = 16;
            return w.size() <= 3 && arg_address(1, addr) && arg_count(2, 16, n) && n <= 0x10000
                       ? fetch(addr, n, cmd == "fp" || cmd == "fetch-physical")
                       : bad;
        }
        if (cmd == "st" || cmd == "store")
        {
            uint32_t addr = 0;
            if (w.size() < 3 || !arg_address(1, addr))
                return bad;
            std::vector<uint8_t> bytes;
            for (size_t i = 2; i < w.size(); ++i)
            {
                unsigned v = 0;
                if (!parse_hex(w[i], 0xFF, v))
                    return "bad byte '" + w[i] + "'\n";
                bytes.push_back(static_cast<uint8_t>(v));
            }
            const uint8_t pins = static_cast<uint8_t>(BusCycle::STATUS_VDA | (core().emulation() ? BusCycle::STATUS_E : 0));
            for (size_t i = 0; i < bytes.size(); ++i)
                bus_.write_cycle((addr + static_cast<uint32_t>(i)) & 0xFFFFFF, bytes[i], pins);
            bus_.take_abort(); // a guarded store from here is dropped; it aborts no instruction
            return fetch(addr, static_cast<unsigned>(bytes.size()), false);
        }
        if (cmd == "l" || cmd == "list")
        {
            uint32_t addr = pc();
            unsigned n = 8;
            if (w.size() > 3 || (w.size() > 1 && !arg_address(1, addr)) || !arg_count(2, 8, n) || n > 10000)
                return bad;
            return list(addr & 0xFFFFFF, n);
        }
        if (cmd == "b" || cmd == "break")
        {
            if (w.size() == 1)
                return breakpoints();
            uint32_t addr = 0;
            if (w.size() != 2 || !arg_address(1, addr))
                return bad;
            add_breakpoint(addr);
            return "break at " + long_text(addr) + "\n";
        }
        if (cmd == "d" || cmd == "delete")
        {
            if (w.size() == 2 && w[1] == "all")
            {
                breaks_.clear();
                return "no breakpoints\n";
            }
            uint32_t addr = 0;
            if (w.size() != 2 || !arg_address(1, addr))
                return bad;
            if (!breaks_.erase(addr & 0xFFFFFF))
                return "no breakpoint at " + long_text(addr) + "\n";
            return "deleted " + long_text(addr) + "\n";
        }
        if (cmd == "t" || cmd == "trace")
        {
            if (!trace_)
                return "no bus trace (start with --trace FILE)\n";
            if (w.size() == 2 && (w[1] == "on" || w[1] == "off"))
                trace_->set_enabled(w[1] == "on");
            else if (w.size() != 1)
                return bad;
            return std::string("trace ") + (trace_->enabled() ? "on" : "off") + ", " +
                   std::to_string(trace_->lines()) + " cycles written\n";
        }
        if (cmd == "cpu")
        {
            if (!pair_)
                return w.size() == 1 ? "one CPU: CPU 0 (no CPU 1 fitted)\n" : "no CPU 1 fitted (--cpu1)\n";
            if (w.size() == 2 && (w[1] == "0" || w[1] == "1"))
            {
                selected_ = w[1] == "1" ? 1u : 0u;
                stop_pc_ = pc();
            }
            else if (w.size() != 1)
                return bad;
            return status();
        }
        if (cmd == "reset")
        {
            if (pair_)
                pair_->home(); // the reset's cycles are CPU 0's
            bus_.reset();
            cpu_.reset();
            if (pair_)
                pair_->reset(); // CPUCTL cleared: CPU 1 held in reset
            return status();
        }
        return "unknown command '" + cmd + "'; 'h' for help\n";
    }
} // namespace ooe::emu
