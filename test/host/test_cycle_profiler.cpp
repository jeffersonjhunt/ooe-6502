/**
 * @file test_cycle_profiler.cpp
 * @brief The cycle profiler (cycle_profiler.h, docs/PROFILE.md) on a small 65816 ROM whose counts are known.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooe-6502 issue 33's test: a machine of a W65C816S, RAM, an ACIA (the Session's console) and the DMA controller
 * (revision 3, on the plain bus), whose ROM in native mode with 8-bit registers makes a nested call, a call whose
 * callee ends in a tail jump into a shared helper, and a 16-byte memory-to-memory DMA copy whose terminal count
 * interrupts, then stops. Every instruction's cycles are the data sheet's (no wait states on this machine), written
 * beside it in PROGRAM, so each count the profiler gives is known exactly:
 *
 * - the reset's entry: 7 cycles (two, three pushes made as reads, two vector reads); the IRQ's: 8 in native mode
 *   (two, four pushes, two vector reads);
 * - the DMA's: 1 to take the bus and 2 a byte, 33, all on the opcode fetch of the NOP after the write that starts it,
 *   whose own cycles stay 2;
 * - the calls' inclusive cycles, from the callee's first instruction to the end of its return; the tail jump's helper
 *   in its caller's;
 * - the interrupt's: its entry and its handler to the end of its RTI;
 * - interrupts off from the first instruction (a reset sets I) to the one after CLI.
 *
 * The profiler is put on the test API's Rig, and must stay on through power_cycle() and a reload: every count then
 * doubles, then triples. Switching the Session's trace mid-run leaves the profiler's report as it was (R140-2).
 */

#include "harness.h"
#include "scratch.h"

#include "cycle_profiler.h"
#include "ooe/test_api.h"

#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    ScratchDir scratch("test_cycle_profiler");

    constexpr uint16_t DMA = 0x8100; // channel 0's block, and the controller's registers
    constexpr uint32_t OUTER = 0xF100, INNER = 0xF110, TAIL = 0xF120, SHARED = 0xF130, HANDLER = 0xF140;
    constexpr uint32_t IRQ_VECTOR = 0x00FFEE; // native mode's
    constexpr uint64_t RESET_ENTRY = 7, IRQ_ENTRY = 8, DMA_CYCLES = 1 + 2 * 16;

    /// One instruction: where, its bytes, its cycles (8-bit A and index registers but at F002-F007, native mode),
    /// and how many times it runs.
    struct Op
    {
        uint32_t at;
        std::vector<uint8_t> bytes;
        uint64_t cycles;
        uint64_t runs{1};
    };

    const std::vector<Op> PROGRAM = {
        // reset
        {0xF000, {0x18}, 2},             // CLC
        {0xF001, {0xFB}, 2},             // XCE              native
        {0xF002, {0xC2, 0x10}, 3},       // REP #$10         16-bit index
        {0xF004, {0xA2, 0xFF, 0x01}, 3}, // LDX #$01FF
        {0xF007, {0x9A}, 2},             // TXS
        {0xF008, {0xE2, 0x30}, 3},       // SEP #$30         8-bit A and index
        {0xF00A, {0x20, 0x00, 0xF1}, 6}, // JSR OUTER        a nested call
        {0xF00D, {0x20, 0x20, 0xF1}, 6}, // JSR TAIL         a tail jump
        {0xF010, {0xA9, 0x71}, 2},       // LDA #$71
        {0xF012, {0x8D, 0x7E, 0x81}, 4}, // STA CONTROL      on, no burst limit
        {0xF015, {0xA9, 0x01}, 2},       // LDA #$01
        {0xF017, {0x8D, 0x1D, 0x81}, 4}, // STA IEN          channel 0's terminal count interrupts
        {0xF01A, {0xA9, 0x00}, 2},       // LDA #$00
        {0xF01C, {0x8D, 0x00, 0x81}, 4}, // STA ADDR
        {0xF01F, {0x8D, 0x02, 0x81}, 4}, // STA ADDR+2
        {0xF022, {0x8D, 0x08, 0x81}, 4}, // STA DEST
        {0xF025, {0x8D, 0x0A, 0x81}, 4}, // STA DEST+2
        {0xF028, {0x8D, 0x05, 0x81}, 4}, // STA COUNT+1
        {0xF02B, {0xA9, 0x10}, 2},       // LDA #$10
        {0xF02D, {0x8D, 0x01, 0x81}, 4}, // STA ADDR+1       from $001000
        {0xF030, {0x8D, 0x04, 0x81}, 4}, // STA COUNT        16 bytes
        {0xF033, {0xA9, 0x20}, 2},       // LDA #$20
        {0xF035, {0x8D, 0x09, 0x81}, 4}, // STA DEST+1       to $002000
        {0xF038, {0xA9, 0x08}, 2},       // LDA #$08
        {0xF03A, {0x8D, 0x06, 0x81}, 4}, // STA MODE         memory to memory
        {0xF03D, {0x58}, 2},             // CLI
        {0xF03E, {0xA9, 0x03}, 2},       // LDA #$03
        {0xF040, {0x8D, 0x07, 0x81}, 4}, // STA CTRL         ENABLE + REQ: the copy starts
        {0xF043, {0xEA}, 2},             // NOP              the DMA takes the bus first; the IRQ after it
        {0xF044, {0xEA}, 2},             // NOP
        {0xF045, {0xDB}, 3},             // STP
        // OUTER: calls INNER
        {OUTER + 0, {0xEA}, 2},             // NOP
        {OUTER + 1, {0x20, 0x10, 0xF1}, 6}, // JSR INNER
        {OUTER + 4, {0xEA}, 2},             // NOP
        {OUTER + 5, {0x60}, 6},             // RTS
        // INNER
        {INNER + 0, {0xEA}, 2}, // NOP
        {INNER + 1, {0x60}, 6}, // RTS
        // TAIL: jumps to SHARED, whose RTS returns from TAIL
        {TAIL + 0, {0xEA}, 2},             // NOP
        {TAIL + 1, {0x4C, 0x30, 0xF1}, 3}, // JMP SHARED
        {SHARED + 0, {0xEA}, 2},           // NOP
        {SHARED + 1, {0x60}, 6},           // RTS
        // HANDLER: the DMA's terminal count acknowledged
        {HANDLER + 0, {0x48}, 3},             // PHA
        {HANDLER + 1, {0xA9, 0x01}, 2},       // LDA #$01
        {HANDLER + 3, {0x8D, 0x0D, 0x81}, 4}, // STA STATUS       channel 0's bit written clears it
        {HANDLER + 6, {0x68}, 4},             // PLA
        {HANDLER + 7, {0x40}, 7},             // RTI              native: P, PC and PB
    };

    uint64_t cycles_of(uint32_t first, uint32_t last) // PROGRAM's from `first` to `last`, both included
    {
        uint64_t n = 0;
        for (const Op &op : PROGRAM)
            if (op.at >= first && op.at <= last)
                n += op.cycles * op.runs;
        return n;
    }

    /// The machine file and its ROM, in the scratch directory. @return the machine file's path
    std::string machine()
    {
        std::vector<uint8_t> rom(0x1000, 0xFF); // F000-FFFF
        for (const Op &op : PROGRAM)
            for (size_t i = 0; i < op.bytes.size(); ++i)
                rom[op.at - 0xF000 + i] = op.bytes[i];
        const auto vector = [&rom](uint32_t at, uint32_t to) {
            rom[at - 0xF000] = static_cast<uint8_t>(to);
            rom[at - 0xF000 + 1] = static_cast<uint8_t>(to >> 8);
        };
        vector(0xFFFC, 0xF000);     // RESET
        vector(IRQ_VECTOR, HANDLER); // native IRQ
        std::ofstream(scratch.file("profile.rom"), std::ios::binary)
            .write(reinterpret_cast<const char *>(rom.data()), static_cast<std::streamsize>(rom.size()));
        const std::string path = scratch.file("profile.machine");
        std::ofstream(path) << "cpu      w65c816s\n"
                               "clock    master  hz=6300000000/22\n"
                               "clock    cpu     ticks=28\n"
                               "ram      0000-7FFF\n"
                               "acia6551 8000-8003  name=terminal\n"
                               "dma      8100-817F  name=dma  irq\n"
                               "rom      F000-FFFF  profile.rom\n";
        return path;
    }

    /// The profile's lines by kind and first fields ("I 00F043"), each the rest of its line.
    std::map<std::string, std::string> lines(CycleProfiler &p)
    {
        std::ostringstream out;
        p.write(out);
        std::map<std::string, std::string> m;
        std::istringstream in(out.str());
        for (std::string line; std::getline(in, line);)
        {
            std::istringstream f(line);
            std::string kind, a, b;
            f >> kind >> a;
            if (kind == "C" || kind == "X")
                f >> b;
            const std::string k = kind + (kind == "I" || kind == "C" || kind == "X" ? " " + a : "") +
                                  (b.empty() ? "" : " " + b);
            std::string rest;
            std::getline(f, rest);
            m[k] = (kind == "I" || kind == "C" || kind == "X") ? rest.substr(rest.empty() ? 0 : 1)
                                                                 : a + rest;
        }
        return m;
    }

    /// Every count, `n` runs of the program (n machines, each run to its STP).
    void check_counts(const CycleProfiler &p, uint64_t n)
    {
        const uint64_t instructions = cycles_of(0xF000, 0xFFFF);
        CHECK_EQ(p.dma(), n * DMA_CYCLES);
        CHECK_EQ(p.entry(), n * (RESET_ENTRY + IRQ_ENTRY));
        CHECK_EQ(p.total(), n * (RESET_ENTRY + IRQ_ENTRY + DMA_CYCLES + instructions));
        for (const Op &op : PROGRAM)
        {
            const CycleProfiler::Instruction i = p.instruction(op.at);
            if (i.executions != n * op.runs || i.cycles != n * op.runs * op.cycles)
                std::printf("  %06X: %llu runs, %llu cycles\n", static_cast<unsigned>(op.at),
                            static_cast<unsigned long long>(i.executions), static_cast<unsigned long long>(i.cycles));
            CHECK_EQ(i.executions, n * op.runs);
            CHECK_EQ(i.cycles, n * op.runs * op.cycles);
            CHECK_EQ(i.opcode, op.bytes[0]);
        }
        const CycleProfiler::Edge outer = p.call(0xF00A, OUTER), inner = p.call(OUTER + 1, INNER),
                                  tail = p.call(0xF00D, TAIL), irq = p.interrupt(IRQ_VECTOR, HANDLER);
        CHECK_EQ(outer.count, n);
        CHECK_EQ(outer.cycles, n * cycles_of(OUTER, INNER + 0xF)); // with INNER's
        CHECK_EQ(inner.count, n);
        CHECK_EQ(inner.cycles, n * cycles_of(INNER, INNER + 0xF));
        CHECK_EQ(tail.count, n);
        CHECK_EQ(tail.cycles, n * cycles_of(TAIL, SHARED + 0xF)); // the helper's are TAIL's: one call
        CHECK_EQ(p.call(TAIL + 1, SHARED).count, 0u);              // a jump is no call
        CHECK_EQ(irq.count, n);
        CHECK_EQ(irq.cycles, n * (IRQ_ENTRY + cycles_of(HANDLER, HANDLER + 0xF)));
        CHECK_EQ(p.interrupt(), irq.cycles);
        // Interrupts off from F000 to the instruction after CLI: longer than the handler's.
        const CycleProfiler::IrqOff off = p.irq_off();
        CHECK_EQ(off.cycles, cycles_of(0xF000, 0xF03D) + cycles_of(OUTER, SHARED + 0xF));
        CHECK_EQ(off.from, 0xF000u);
        CHECK_EQ(off.to, 0xF03Eu);
        CHECK(!off.open);
    }
} // namespace

TEST(a_small_rom_s_counts_are_exact_and_survive_a_power_cycle_and_a_reload)
{
    const std::string file = machine();
    CycleProfiler profiler;
    Rig rig;
    rig.set_observer(&profiler); // before the load: the first machine's reset is counted too
    REQUIRE(rig.load(file));
    const Rig::RunResult r = rig.run(10000);
    REQUIRE(r.why == Session::Stop::Stopped);
    CHECK_EQ(rig.peek(0x2000), rig.peek(0x1000)); // the copy was made
    check_counts(profiler, 1);

    // The file: its header, and the lines adding up to its total.
    const std::map<std::string, std::string> m = lines(profiler);
    CHECK(m.count("ooe-profile") && m.at("ooe-profile") == "1");
    CHECK(m.count("cpu") && m.at("cpu") == "w65c816s");
    CHECK(m.count("C 00F00A 00F100") && m.at("C 00F00A 00F100") == "1 " + std::to_string(cycles_of(OUTER, INNER + 0xF)));
    CHECK(m.count("X 00FFEE 00F140") && m.at("X 00FFEE 00F140") == "1 28");
    CHECK(m.count("I 00F043") && m.at("I 00F043") == "EA 1 2");
    CHECK(m.count("irqoff") && m.at("irqoff").rfind(" 00F000 00F03E") != std::string::npos);
    uint64_t sum = 0;
    for (const auto &[k, v] : m)
        if (k[0] == 'I' && k[1] == ' ')
        {
            std::istringstream f(v);
            std::string op;
            uint64_t runs = 0, cycles = 0;
            f >> op >> runs >> cycles;
            sum += cycles;
        }
    CHECK_EQ(sum + profiler.entry() + profiler.dma(), profiler.total());
    CHECK(m.count("total") && m.at("total") == std::to_string(profiler.total()));

    // Through a power cycle, then a reload: the same machine again, counted on top.
    REQUIRE(rig.power_cycle());
    REQUIRE(rig.run(10000).why == Session::Stop::Stopped);
    check_counts(profiler, 2);
    REQUIRE(rig.load(file));
    REQUIRE(rig.run(10000).why == Session::Stop::Stopped);
    check_counts(profiler, 3);

    // Taken off, it counts nothing more.
    rig.set_observer(nullptr);
    REQUIRE(rig.power_cycle());
    REQUIRE(rig.run(10000).why == Session::Stop::Stopped); // the program run to its STP, unseen
    check_counts(profiler, 3);
}

TEST(profiler_report_is_the_same_with_the_trace_toggled_mid_run)
{
    // (R140-2) Switching the Session's trace wires its ring onto the CPU's observers or off them; it must leave a
    // caller's profiler attached, its open calls, interrupt and interrupts-off span as they were. The program run 10
    // cycles at a time, the trace switched at each stop (inside the calls, the DMA's setup and the handler), against
    // the same steps that never switch it: the same report, line for line.
    const std::string file = machine();
    const auto report = [&file](bool toggle) {
        CycleProfiler profiler;
        Rig rig;
        rig.set_observer(&profiler);
        if (!rig.load(file))
            return std::string("no machine");
        bool on = false;
        for (unsigned i = 0; i < 1000; ++i)
        {
            if (rig.run(10).why == Session::Stop::Stopped)
            {
                std::ostringstream out;
                profiler.write(out);
                return out.str();
            }
            if (toggle)
                rig.session().set_trace(on = !on);
        }
        return std::string("no STP");
    };
    const std::string plain = report(false), toggled = report(true);
    CHECK(plain.find("total") != std::string::npos);
    CHECK(toggled == plain);
}

int main()
{
    return run_all();
}
