/**
 * @file test_harte65816.cpp
 * @brief Tom Harte's SingleStepTests for the 65816 against Cpu65816, bus cycle by bus cycle.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 *   test_harte65816 native       every opcode from native-mode states (harte65816/65816/<op>.n.txt)
 *   test_harte65816 emulation    every opcode from emulation-mode states (<op>.e.txt)
 *   test_harte65816 MODE resumable   the same, each step() made by the dual-816 pair's resumable compilation of the
 *                                    instructions (testing::step_resumable()), paused before every cycle: CTest's
 *                                    harte_resumable_core_MODE (ooe-6502 issue 123). Guards a fault in one opcode's
 *                                    coroutine, on any of the compilers that build it, that the pair's programs miss.
 *
 * Each case is one instruction from a random state in a flat 16 MB of RAM: set the registers and RAM, step()
 * once, then compare the registers (PC, S, C, X, Y, P, DBR, D, PBR, E), the RAM, and every cycle: its address
 * (A0-A23), its direction, its pins (VDA, VPA, VPB, E, M, X, MLB) and its data, except where Harte has none (a read
 * on a cycle with neither VDA nor VPA, which selects nothing). Matching the list matches the cycle count. MVN and
 * MVP run a whole move, as Harte's cases do: step() until PC leaves the instruction.
 *
 * Not built on harness.h, as test_harte isn't: the unit of report is an opcode, and the output a table.
 */

#include "cpu65816.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace ooe::emu;

namespace
{
    constexpr int SKIP = 77;

    // Harte's pins, as tools/fetch_fixtures.py writes them.
    constexpr unsigned P_VDA = 1, P_VPA = 2, P_VPB = 4, P_WRITE = 8, P_E = 16, P_M = 32, P_X = 64, P_MLB = 128;

    struct Cycle
    {
        int32_t addr; ///< -1: none recorded
        int data;     ///< -1: none recorded
        unsigned pins;
    };

    /// 16 MB of RAM, every address one byte, as Harte's environment has.
    class FlatBus16 : public Bus
    {
    public:
        FlatBus16() : mem_(1u << 24, 0) {}
        uint8_t read(uint16_t addr) override { return mem_[addr]; }
        void write(uint16_t addr, uint8_t data) override { write_long(addr, data); }
        uint8_t peek(uint16_t addr) const override { return mem_[addr]; }
        uint8_t read_long(uint32_t addr) override { return mem_[addr & 0xFFFFFF]; }
        void write_long(uint32_t addr, uint8_t data) override
        {
            mem_[addr & 0xFFFFFF] = data;
            touched.push_back(addr & 0xFFFFFF);
        }
        uint8_t peek_long(uint32_t addr) const override { return mem_[addr & 0xFFFFFF]; }
        uint8_t &at(uint32_t addr) { return mem_[addr & 0xFFFFFF]; }
        std::vector<uint32_t> touched;

    private:
        std::vector<uint8_t> mem_;
    };

    /// Every cycle the CPU makes, with its pins in Harte's bits.
    class Recorder : public CycleObserver
    {
    public:
        void on_cycle(const BusCycle &c) override
        {
            unsigned pins = 0;
            if (c.status & BusCycle::STATUS_VDA)
                pins |= P_VDA;
            if (c.status & BusCycle::STATUS_VPA)
                pins |= P_VPA;
            if (c.vector_pull)
                pins |= P_VPB;
            if (c.write)
                pins |= P_WRITE;
            if (c.status & BusCycle::STATUS_E)
                pins |= P_E;
            if (c.status & BusCycle::STATUS_M)
                pins |= P_M;
            if (c.status & BusCycle::STATUS_X)
                pins |= P_X;
            if (c.status & BusCycle::STATUS_MLB)
                pins |= P_MLB;
            log.push_back({static_cast<int32_t>(c.bank) << 16 | c.addr, c.data, pins});
        }
        std::vector<Cycle> log;
    };

    struct State
    {
        Registers816 regs;
        std::vector<std::pair<uint32_t, uint8_t>> ram;
    };

    bool read_state(std::istringstream &in, State &st)
    {
        unsigned pc, s, a, x, y, p, dbr, d, pbr, e, n;
        if (!(in >> pc >> s >> a >> x >> y >> p >> dbr >> d >> pbr >> e >> n))
            return false;
        st.regs.pc = static_cast<uint16_t>(pc);
        st.regs.s = static_cast<uint16_t>(s);
        st.regs.a = static_cast<uint16_t>(a);
        st.regs.x = static_cast<uint16_t>(x);
        st.regs.y = static_cast<uint16_t>(y);
        st.regs.p = static_cast<uint8_t>(p);
        st.regs.dbr = static_cast<uint8_t>(dbr);
        st.regs.d = static_cast<uint16_t>(d);
        st.regs.pbr = static_cast<uint8_t>(pbr);
        st.regs.e = e != 0;
        st.ram.clear();
        for (unsigned i = 0; i < n; ++i)
        {
            unsigned addr, val;
            if (!(in >> addr >> val))
                return false;
            st.ram.emplace_back(addr, static_cast<uint8_t>(val));
        }
        return true;
    }

    bool read_cycles(std::istringstream &in, std::vector<Cycle> &out)
    {
        unsigned n;
        if (!(in >> n))
            return false;
        out.clear();
        for (unsigned i = 0; i < n; ++i)
        {
            unsigned pins;
            int addr, val;
            if (!(in >> addr >> val >> pins))
                return false;
            out.push_back({addr, val, pins});
        }
        return true;
    }

    std::string pin_text(unsigned pins)
    {
        std::string s = "--------";
        if (pins & P_VDA)
            s[0] = 'd';
        if (pins & P_VPA)
            s[1] = 'p';
        if (pins & P_VPB)
            s[2] = 'v';
        s[3] = (pins & P_WRITE) ? 'w' : 'r';
        if (pins & P_E)
            s[4] = 'e';
        if (pins & P_M)
            s[5] = 'm';
        if (pins & P_X)
            s[6] = 'x';
        if (pins & P_MLB)
            s[7] = 'l';
        return s;
    }

    std::string show(const std::vector<Cycle> &v, size_t k)
    {
        if (k >= v.size())
            return "nothing";
        char b[64];
        char a[16] = "------", d[16] = "--";
        if (v[k].addr >= 0)
            std::snprintf(a, sizeof a, "%06X", static_cast<unsigned>(v[k].addr) & 0xFFFFFFu);
        if (v[k].data >= 0)
            std::snprintf(d, sizeof d, "%02X", static_cast<unsigned>(v[k].data) & 0xFFu);
        std::snprintf(b, sizeof b, "%s=%s %s", a, d, pin_text(v[k].pins).c_str());
        return b;
    }

    bool same(const Cycle &got, const Cycle &want)
    {
        return (want.addr < 0 || got.addr == want.addr) && got.pins == want.pins && (want.data < 0 || got.data == want.data);
    }

    /// Run one case; on a mismatch, describe the first difference in `why`.
    bool resumable = false; ///< argv's `resumable`

    unsigned step(Cpu65816 &c) { return resumable ? testing::step_resumable(c) : c.step(); }

    bool run_case(FlatBus16 &bus, const State &init, const State &want, const std::vector<Cycle> &cycles,
                  std::string &why)
    {
        Recorder rec;
        Cpu65816 c(bus);
        c.set_regs(init.regs);
        c.set_observer(&rec);
        for (const auto &[addr, val] : init.ram)
            bus.at(addr) = val;
        bus.touched.clear();

        const uint8_t op = bus.at(static_cast<uint32_t>(init.regs.pbr) << 16 | init.regs.pc);
        uint64_t took = step(c);
        if (op == 0x44 || op == 0x54) // a block move: to the end, as Harte's case runs it
            for (int i = 0; i < 70000 && c.regs().pc == init.regs.pc && c.regs().pbr == init.regs.pbr; ++i)
                took += step(c);
        if (op == 0xCB || op == 0xDB)
        {
            // WAI and STP: Harte's cases end with a cycle of the chip waiting, no address and no pins; here that is
            // step()'s idle cycle, which no observer sees (as Cpu6502's).
            took += step(c);
            rec.log.push_back({-1, -1, 0});
        }

        char buf[200];
        for (size_t i = 0; i < cycles.size() || i < rec.log.size(); ++i)
        {
            if (i < cycles.size() && i < rec.log.size() && same(rec.log[i], cycles[i]))
                continue;
            std::snprintf(buf, sizeof buf, "cycle %zu: got %s want %s (%zu cycles, want %zu)", i + 1,
                          show(rec.log, i).c_str(), show(cycles, i).c_str(), rec.log.size(), cycles.size());
            why = buf;
            return false;
        }
        if (took != cycles.size())
        {
            std::snprintf(buf, sizeof buf, "step() returned %llu, made %zu cycles",
                          static_cast<unsigned long long>(took), cycles.size());
            why = buf;
            return false;
        }

        const Registers816 &r = c.regs();
        auto reg = [&](const char *name, unsigned got, unsigned exp) {
            if (got == exp)
                return true;
            std::snprintf(buf, sizeof buf, "%s got %04X want %04X", name, got, exp);
            why = buf;
            return false;
        };
        const Registers816 &w = want.regs;
        if (!reg("PC", r.pc, w.pc) || !reg("PBR", r.pbr, w.pbr) || !reg("E", r.e, w.e) || !reg("P", r.p, w.p) ||
            !reg("C", r.a, w.a) || !reg("X", r.x, w.x) || !reg("Y", r.y, w.y) || !reg("S", r.s, w.s) ||
            !reg("D", r.d, w.d) || !reg("DBR", r.dbr, w.dbr))
            return false;
        for (const auto &[addr, val] : want.ram)
        {
            if (bus.at(addr) != val)
            {
                std::snprintf(buf, sizeof buf, "RAM[%06X] got %02X want %02X", addr, bus.at(addr), val);
                why = buf;
                return false;
            }
        }
        return true;
    }

    void clear(FlatBus16 &bus, const State &a, const State &b)
    {
        for (const auto &[addr, val] : a.ram)
            bus.at(addr) = 0;
        for (const auto &[addr, val] : b.ram)
            bus.at(addr) = 0;
        for (const uint32_t addr : bus.touched)
            bus.at(addr) = 0;
        bus.touched.clear();
    }
} // namespace

int main(int argc, char **argv)
{
    if ((argc != 2 && argc != 3) || (std::strcmp(argv[1], "native") != 0 && std::strcmp(argv[1], "emulation") != 0) ||
        (argc == 3 && std::strcmp(argv[2], "resumable") != 0))
    {
        std::printf("usage: test_harte65816 native|emulation [resumable]\n");
        return 2;
    }
    resumable = argc == 3;
    const char mode = argv[1][0] == 'n' ? 'n' : 'e';

    const std::string dir = EMU_FIXTURE_DIR "/harte65816/65816";
    std::ifstream source(dir + "/SOURCE");
    if (!source)
    {
        std::printf("SKIP: %s not found (run tools/fetch_fixtures.py)\n", dir.c_str());
        return SKIP;
    }
    std::string format;
    std::getline(source, format);
    if (format != "format 2")
    {
        std::printf("FAIL: %s is '%s', want 'format 2' (re-run tools/fetch_fixtures.py)\n", dir.c_str(),
                    format.c_str());
        return 1;
    }

    // HARTE_VERBOSE=1 lists every failing case, not just the first per opcode.
    const bool verbose = std::getenv("HARTE_VERBOSE") != nullptr;

    FlatBus16 bus;
    int opcodes = 0, failed_opcodes = 0;
    long cases = 0, failed_cases = 0;

    for (unsigned op = 0; op < 256; ++op)
    {
        char name[16];
        std::snprintf(name, sizeof name, "/%02x.%c.txt", op, mode);
        std::ifstream in(dir + name);
        if (!in)
            continue;

        ++opcodes;
        long n = 0, bad = 0;
        std::string line, first_case, first_why;
        std::vector<Cycle> cycles;
        while (std::getline(in, line))
        {
            if (line.empty())
                continue;
            std::istringstream ls(line);
            State init, want;
            const char *part = !read_state(ls, init) ? "initial state"
                               : !read_state(ls, want)  ? "final state"
                               : !read_cycles(ls, cycles) ? "cycles"
                                                          : nullptr;
            if (part)
            {
                std::printf("FAIL: malformed line %ld in %s%s (its %s)\n", n + 1, dir.c_str(), name, part);
                return 1;
            }
            ++n;
            std::string why;
            if (!run_case(bus, init, want, cycles, why))
            {
                char at[96];
                std::snprintf(at, sizeof at, "case %ld (pc=%02X:%04X p=%02X d=%04X x=%04X)", n, init.regs.pbr,
                              init.regs.pc, init.regs.p, init.regs.d, init.regs.x);
                if (verbose)
                    std::printf("  %02X.%c %s: %s\n", op, mode, at, why.c_str());
                if (bad++ == 0)
                {
                    first_case = at;
                    first_why = why;
                }
            }
            clear(bus, init, want);
        }
        if (n == 0)
        {
            std::printf("FAIL: %s%s has no cases\n", dir.c_str(), name);
            return 1;
        }
        cases += n;
        failed_cases += bad;
        if (bad)
        {
            ++failed_opcodes;
            std::printf("NOT OK %02X.%c  %4ld/%ld failed  first: %s: %s\n", op, mode, bad, n, first_case.c_str(),
                        first_why.c_str());
        }
    }

    // Zero examined is a failure, not a pass; so is a partial set.
    if (opcodes != 256)
    {
        std::printf("FAIL: %s has %d opcode files for %s, expected 256 (re-run tools/fetch_fixtures.py)\n",
                    dir.c_str(), opcodes, argv[1]);
        return 1;
    }
    std::printf("\n65816 %s%s: %d opcodes, %ld cases: %d opcode(s) / %ld case(s) failed\n", argv[1],
                resumable ? " (resumable)" : "", opcodes, cases, failed_opcodes, failed_cases);
    return failed_opcodes == 0 ? 0 : 1;
}
