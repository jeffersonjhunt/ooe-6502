/**
 * @file test_disasm.cpp
 * @brief The disassembler against two independent oracles: the core and ca65.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Lengths are checked against what the core actually does: step each
 * opcode once and see how far PC moved. Text is checked by round trip:
 * disassemble every opcode of a model, hand the lines to ca65, and require
 * the very same bytes back. A wrong mnemonic or addressing mode assembles
 * to a different opcode, and a wrong length shifts everything after it, so
 * either fails here. The round trip runs twice, once with operands whose
 * absolute form is above $FF and once with $00xx operands and a backward
 * branch, which is what the `a:` prefix is for, and a third time for a
 * backward BBR/BBS.
 *
 * The 65816's disassembler (disasm65816.h) the same way, at each of the four widths M and X give: lengths against
 * Cpu65816, and the round trip through ca65's `.p816` with `.a8`/`.a16` and `.i8`/`.i16`.
 *
 * ca65 and ld65 are oocc's, at tools/oocc.pin (tools/oocc.sh builds them; ooe-6502 issue 135). Without them the
 * round trip is reported as skipped rather than passed.
 */

#include "harness.h"
#include "test_support.h"

#include "cpu65816.h"
#include "disasm.h"
#include "disasm65816.h"
#include "symbols.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    constexpr Cpu6502::Model MODELS[] = {Cpu6502::Model::Nmos6502, Cpu6502::Model::W65C02S};

    const char *model_name(Cpu6502::Model m) { return m == Cpu6502::Model::W65C02S ? "w65c02s" : "6502"; }

    /// Opcodes that put something other than "next instruction" in PC.
    bool changes_flow(Cpu6502::Model m, uint8_t op)
    {
        switch (op)
        {
        case 0x00: case 0x20: case 0x40: case 0x4C: case 0x60: case 0x6C:
            return true;
        case 0x80: case 0x7C:
            return m == Cpu6502::Model::W65C02S;
        default:
            break;
        }
        if ((op & 0x1F) == 0x10) // the eight conditional branches
            return true;
        return m == Cpu6502::Model::W65C02S && (op & 0x0F) == 0x0F; // BBR/BBS
    }

    int round_trip_skips = 0;

#if defined(EMU_CA65) && defined(EMU_LD65)
    /// ld65's command for BASE.o: one segment, CODE, from $1000 into BASE.bin. oocc's ld65 has no built-in
    /// config for the target none, so the test writes its own beside the object, as BASE.cfg.
    std::string link_command(const std::string &base)
    {
        std::ofstream(base + ".cfg") << "MEMORY { M: start = $1000, size = $F000, file = %O; }\n"
                                        "SEGMENTS { CODE: load = M, type = rw; }\n";
        return std::string(EMU_LD65 " -C ") + base + ".cfg -o " + base + ".bin " + base + ".o";
    }

    /// Disassemble every opcode with operand bytes b1 b2, reassemble, compare.
    void round_trip(Cpu6502::Model model, uint8_t b1, uint8_t b2)
    {
        constexpr uint16_t ORG = 0x1000;
        FlatBus bus;
        std::vector<uint8_t> want;
        std::string source = std::string(".setcpu \"") +
                             (model == Cpu6502::Model::W65C02S ? "W65C02" : "6502") + "\"\n.org $1000\n";
        uint16_t pc = ORG;
        for (unsigned op = 0; op < 256; ++op)
        {
            const uint8_t bytes[3] = {static_cast<uint8_t>(op), b1, b2};
            for (int i = 0; i < 3; ++i)
                bus.at(static_cast<uint16_t>(pc + i)) = bytes[i];
            const Disassembly d = disassemble(model, bus, pc);
            source += d.text + "\n";
            if (op == 0x00)
                source += ".byte $" + std::string(1, "0123456789ABCDEF"[b1 >> 4]) +
                          "0123456789ABCDEF"[b1 & 15] + "\n"; // BRK's signature byte
            want.insert(want.end(), bytes, bytes + d.length);
            pc = static_cast<uint16_t>(pc + d.length);
        }

        const std::string base = std::string(EMU_TEST_TMP "/disasm_") + model_name(model);
        std::ofstream(base + ".s") << source;
        const std::string cmd = std::string(EMU_CA65 " -o ") + base + ".o " + base + ".s && " + link_command(base);
        CHECK_EQ(std::system(cmd.c_str()), 0);
        std::ifstream in(base + ".bin", std::ios::binary);
        const std::vector<uint8_t> got((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK_EQ(got.size(), want.size());

        // Report the first difference by the line that produced it.
        size_t at = 0;
        while (at < got.size() && at < want.size() && got[at] == want[at])
            ++at;
        if (at < want.size() || at < got.size())
        {
            std::printf("  %s, operands %02X %02X: first difference at byte %zu (see %s.s)\n", model_name(model), b1,
                        b2, at, base.c_str());
            CHECK(false);
        }
    }
#endif
} // namespace

namespace
{
    constexpr bool WIDTHS[4][2] = {{true, true}, {true, false}, {false, true}, {false, false}}; // M 8-bit, X 8-bit

    /// 16 MB of RAM for the 65816.
    class LongBus : public Bus
    {
    public:
        LongBus() : mem_(1u << 24, 0) {}
        uint8_t read(uint16_t addr) override { return mem_[addr]; }
        void write(uint16_t addr, uint8_t data) override { mem_[addr] = data; }
        uint8_t peek(uint16_t addr) const override { return mem_[addr]; }
        uint8_t read_long(uint32_t addr) override { return mem_[addr & 0xFFFFFF]; }
        void write_long(uint32_t addr, uint8_t data) override { mem_[addr & 0xFFFFFF] = data; }
        uint8_t peek_long(uint32_t addr) const override { return mem_[addr & 0xFFFFFF]; }
        uint8_t &at(uint32_t addr) { return mem_[addr & 0xFFFFFF]; }

    private:
        std::vector<uint8_t> mem_;
    };

    /// The 65816's opcodes that put something other than "next instruction" in PC.
    bool changes_flow65816(uint8_t op)
    {
        switch (op)
        {
        case 0x00: case 0x02: case 0x20: case 0x22: case 0x40: case 0x4C: case 0x5C: case 0x60: case 0x6B:
        case 0x6C: case 0x7C: case 0x80: case 0x82: case 0xDC: case 0xFC:
            return true;
        default:
            return (op & 0x1F) == 0x10; // the eight conditional branches
        }
    }

    void round_trip65816(bool m8, bool x8, uint8_t b1, uint8_t b2, uint8_t b3)
    {
        constexpr uint16_t ORG = 0x1000;
        LongBus bus;
        std::vector<uint8_t> want;
        std::string source = std::string(".p816\n") + (m8 ? ".a8\n" : ".a16\n") + (x8 ? ".i8\n" : ".i16\n") +
                             ".org $1000\n";
        uint16_t pc = ORG;
        for (unsigned op = 0; op < 256; ++op)
        {
            const uint8_t bytes[4] = {static_cast<uint8_t>(op), b1, b2, b3};
            for (int i = 0; i < 4; ++i)
                bus.at(static_cast<uint16_t>(pc + i)) = bytes[i];
            const Disassembly d = disassemble65816(bus, pc, m8, x8);
            source += d.text + "\n";
            if (op == 0x00)
                source += ".byte $" + std::string(1, "0123456789ABCDEF"[b1 >> 4]) + "0123456789ABCDEF"[b1 & 15] +
                          "\n"; // BRK's signature byte
            want.insert(want.end(), bytes, bytes + d.length);
            pc = static_cast<uint16_t>(pc + d.length);
        }
#if defined(EMU_CA65) && defined(EMU_LD65)
        const std::string base = std::string(EMU_TEST_TMP "/disasm_65816_") + (m8 ? "m8" : "m16") + (x8 ? "x8" : "x16");
        std::ofstream(base + ".s") << source;
        const std::string cmd = std::string(EMU_CA65 " -o ") + base + ".o " + base + ".s && " + link_command(base);
        CHECK_EQ(std::system(cmd.c_str()), 0);
        std::ifstream in(base + ".bin", std::ios::binary);
        const std::vector<uint8_t> got((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK_EQ(got.size(), want.size());
        size_t at = 0;
        while (at < got.size() && at < want.size() && got[at] == want[at])
            ++at;
        if (at < want.size() || at < got.size())
        {
            std::printf("  65816 %s %s, operands %02X %02X %02X: first difference at byte %zu (see %s.s)\n",
                        m8 ? "a8" : "a16", x8 ? "i8" : "i16", b1, b2, b3, at, base.c_str());
            CHECK(false);
        }
#else
        (void)want;
#endif
    }
} // namespace

TEST(lengths65816_match_how_far_the_core_moves_pc)
{
    int checked = 0;
    for (const auto &w : WIDTHS)
    {
        for (unsigned op = 0; op < 256; ++op)
        {
            if (changes_flow65816(static_cast<uint8_t>(op)))
                continue;
            LongBus bus;
            bus.at(0x050400) = static_cast<uint8_t>(op);
            Cpu65816 c(bus);
            Registers816 r;
            r.e = false;
            r.pbr = 0x05;
            r.pc = 0x0400;
            r.s = 0x1FF0;
            r.a = 0; // MVN and MVP: one byte, then done
            r.p = static_cast<uint8_t>((w[0] ? Cpu65816::FLAG_M : 0) | (w[1] ? Cpu65816::FLAG_X : 0));
            c.set_regs(r);
            c.step();
            const unsigned moved = static_cast<uint16_t>(c.regs().pc - 0x0400);
            const unsigned length = instruction_length65816(static_cast<uint8_t>(op), w[0], w[1]);
            if (moved != length)
                std::printf("  65816 m8=%d x8=%d %02X: core moves PC %u, disassembler says %u\n", w[0], w[1], op,
                            moved, length);
            CHECK_EQ(moved, length);
            ++checked;
        }
    }
    CHECK(checked > 900); // four widths, all but the jumps and branches
}

TEST(formats65816)
{
    LongBus bus;
    auto text = [&](std::initializer_list<uint8_t> bytes, bool m8 = true, bool x8 = true) {
        uint32_t a = 0x120300;
        for (const uint8_t b : bytes)
            bus.at(a++) = b;
        return disassemble65816(bus, 0x120300, m8, x8).text;
    };
    CHECK_EQ(text({0xA9, 0x34, 0x12}), std::string("lda #$34"));
    CHECK_EQ(text({0xA9, 0x34, 0x12}, false), std::string("lda #$1234"));
    CHECK_EQ(disassemble65816(bus, 0x120300, false, true).length, 3u);
    CHECK_EQ(text({0xA2, 0x34, 0x12}, false, false), std::string("ldx #$1234"));
    CHECK_EQ(text({0xAF, 0x56, 0x34, 0x12}), std::string("lda f:$123456"));
    CHECK_EQ(text({0xB7, 0x12}), std::string("lda [$12],y"));
    CHECK_EQ(text({0xB3, 0x05}), std::string("lda ($05,s),y"));
    CHECK_EQ(text({0x54, 0x7E, 0x01}), std::string("mvn #$01,#$7E")); // source, destination
    CHECK_EQ(text({0x82, 0xFD, 0xFF}), std::string("brl $0300"));   // within the bank
    CHECK_EQ(text({0xC2, 0x30}, false, false), std::string("rep #$30"));
    CHECK_EQ(text({0xDC, 0x00, 0x80}), std::string("jml [$8000]"));

    // The register view: native mode's M and X, and the instruction at PC.
    bus.at(0x120300) = 0xEA;
    Cpu65816 c(bus);
    Registers816 r;
    r.e = false;
    r.pbr = 0x12;
    r.pc = 0x0300;
    r.a = 0x4142;
    r.p = Cpu65816::FLAG_X;
    c.set_regs(r);
    const std::string s = status65816(c, bus);
    CHECK(s.find("PC=12:0300 C=4142") != std::string::npos);
    CHECK(s.find("nvmXdizc E=0") != std::string::npos);
    CHECK(s.find("12:0300  EA") != std::string::npos);
    CHECK(s.find(" nop\n") != std::string::npos);
}

TEST(reassembles65816_to_the_same_bytes)
{
#if defined(EMU_CA65) && defined(EMU_LD65)
    for (const auto &w : WIDTHS)
    {
        round_trip65816(w[0], w[1], 0x12, 0x34, 0x56); // absolute operands above $FF, forward branches
        round_trip65816(w[0], w[1], 0x80, 0x00, 0x00); // $00xx absolute and long operands, backward branches
    }
#else
    std::printf("  SKIPPED: no ca65/ld65, 65816 round trip not run\n");
    ++round_trip_skips;
#endif
}

TEST(instruction_counts)
{
    int nmos = 0, wdc = 0;
    for (unsigned op = 0; op < 256; ++op)
    {
        nmos += is_instruction(Cpu6502::Model::Nmos6502, static_cast<uint8_t>(op));
        wdc += is_instruction(Cpu6502::Model::W65C02S, static_cast<uint8_t>(op));
    }
    CHECK_EQ(nmos, 151);
    CHECK_EQ(wdc, 212);
    CHECK(!is_instruction(Cpu6502::Model::Nmos6502, 0x80)); // BRA is WDC only
    CHECK(is_instruction(Cpu6502::Model::W65C02S, 0x80));
}

TEST(lengths_match_how_far_the_core_moves_pc)
{
    int checked = 0;
    for (const Cpu6502::Model model : MODELS)
    {
        for (unsigned op = 0; op < 256; ++op)
        {
            if (changes_flow(model, static_cast<uint8_t>(op)))
                continue;
            FlatBus bus;
            bus.at(0x0400) = static_cast<uint8_t>(op);
            Cpu6502 c(bus, model);
            c.set_regs(Registers{0x0400, 0xFF, 0, 0, 0, Cpu6502::FLAG_U});
            c.step();
            const unsigned moved = static_cast<uint16_t>(c.regs().pc - 0x0400);
            const unsigned length = instruction_length(model, static_cast<uint8_t>(op));
            if (moved != length)
                std::printf("  %s %02X: core moves PC %u, disassembler says %u\n", model_name(model), op, moved,
                            length);
            CHECK_EQ(moved, length);
            ++checked;
        }
    }
    CHECK(checked > 400); // both models, all but the jumps and branches
}

TEST(formats)
{
    FlatBus bus;
    auto text = [&](std::initializer_list<uint8_t> bytes, Cpu6502::Model m = Cpu6502::Model::W65C02S,
                    const Symbols *sym = nullptr) {
        uint16_t a = 0x0300;
        for (const uint8_t b : bytes)
            bus.at(a++) = b;
        return disassemble(m, bus, 0x0300, sym).text;
    };
    CHECK_EQ(text({0xB1, 0x12}), std::string("lda ($12),y"));
    CHECK_EQ(text({0xAD, 0x12, 0x00}), std::string("lda a:$0012"));
    CHECK_EQ(text({0xD0, 0xFE}), std::string("bne $0300"));
    CHECK_EQ(text({0x8F, 0x34, 0x02}), std::string("bbs0 $34,$0305"));
    CHECK_EQ(text({0x5C, 0x34, 0x12}), std::string(".byte $5C,$34,$12"));
    CHECK_EQ(disassemble(Cpu6502::Model::W65C02S, bus, 0x0300).length, 3u);
    CHECK_EQ(text({0x6C, 0x80, 0x00}), std::string("jmp ($0080)")); // no a: on indirect JMP
    // NMOS undocumented: bytes as the core runs them, and what it does with them.
    CHECK_EQ(text({0x80, 0x00}, Cpu6502::Model::Nmos6502), std::string(".byte $80,$00 ; nop #$00"));
    CHECK_EQ(text({0xA7, 0x12}, Cpu6502::Model::Nmos6502), std::string(".byte $A7,$12 ; lax $12"));
    CHECK_EQ(text({0x9F, 0x00, 0xD4}, Cpu6502::Model::Nmos6502), std::string(".byte $9F,$00,$D4 ; sha $D400,y"));
    CHECK_EQ(text({0x02, 0xEA}, Cpu6502::Model::Nmos6502), std::string(".byte $02")); // a jam
    CHECK_EQ(text({0xA7, 0x12}, Cpu6502::Model::W65C02S), std::string("smb2 $12"));

    Symbols sym;
    sym.add("ECHO", 0xFFEF);
    sym.add("PTR", 0x0012);
    CHECK_EQ(text({0x20, 0xEF, 0xFF}, Cpu6502::Model::W65C02S, &sym), std::string("jsr ECHO"));
    CHECK_EQ(text({0xB1, 0x12}, Cpu6502::Model::W65C02S, &sym), std::string("lda (PTR),y"));
    CHECK_EQ(text({0xAD, 0x12, 0x00}, Cpu6502::Model::W65C02S, &sym), std::string("lda a:PTR"));
}

TEST(reassembles_to_the_same_bytes)
{
#if defined(EMU_CA65) && defined(EMU_LD65)
    for (const Cpu6502::Model model : MODELS)
    {
        round_trip(model, 0x12, 0x34); // absolute operands above $FF, forward branches
        round_trip(model, 0x80, 0x00); // $00xx absolute operands, backward branches
        round_trip(model, 0x12, 0xF0); // backward BBR/BBS
    }
#else
    std::printf("  SKIPPED: no ca65/ld65, round trip not run\n");
    ++round_trip_skips;
#endif
}

int main()
{
    const int rc = run_all();
    return rc == 0 && round_trip_skips ? SKIP : rc;
}
