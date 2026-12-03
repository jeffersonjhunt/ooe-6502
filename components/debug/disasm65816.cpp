/**
 * @file disasm65816.cpp
 * @brief The 65816's opcode table, its formatting, and the register view.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * All 256 opcodes are instructions on the 65816. The ALU group and the shifts sit at fixed offsets from a base
 * opcode, as on the 6502 (disasm.cpp), with the 65816's modes added at the offsets it gives them (sr,S at 03,
 * [dp] at 07, long at 0F, (dp) at 12, (sr,S),Y at 13, [dp],Y at 17, long,X at 1F); the rest are listed.
 */

#include "disasm65816.h"

#include <array>
#include <cctype>
#include <cstdio>
#include <utility>

namespace ooe::emu
{
    namespace
    {
        enum class Mode : uint8_t
        {
            None,
            Imp,
            Acc,
            ImmM,       ///< #, one byte or two by M
            ImmX,       ///< #, one byte or two by X
            Imm8,       ///< #, always one byte (REP, SEP)
            Sig,        ///< COP, WDM: a byte, no #
            Dp,
            DpX,
            DpY,
            Abs,
            AbsX,
            AbsY,
            Long,
            LongX,
            DpIndX,     ///< (dp,x)
            DpInd,      ///< (dp)
            DpIndY,     ///< (dp),y
            DpIndLong,  ///< [dp]
            DpIndLongY, ///< [dp],y
            Sr,         ///< sr,s
            SrIndY,     ///< (sr,s),y
            Rel,
            RelLong,    ///< BRL, PER
            AbsInd,     ///< (abs)
            AbsIndX,    ///< (abs,x)
            AbsIndLong, ///< [abs]
            Pea,        ///< PEA's word
            Block,      ///< MVN, MVP: source bank, destination bank
        };

        struct Op
        {
            const char *name{nullptr};
            Mode mode{Mode::None};
        };

        using Table = std::array<Op, 256>;

        unsigned mode_length(Mode m, bool m8, bool x8)
        {
            switch (m)
            {
            case Mode::None:
            case Mode::Imp:
            case Mode::Acc:
                return 1;
            case Mode::ImmM:
                return m8 ? 2 : 3;
            case Mode::ImmX:
                return x8 ? 2 : 3;
            case Mode::Abs:
            case Mode::AbsX:
            case Mode::AbsY:
            case Mode::RelLong:
            case Mode::AbsInd:
            case Mode::AbsIndX:
            case Mode::AbsIndLong:
            case Mode::Pea:
            case Mode::Block:
                return 3;
            case Mode::Long:
            case Mode::LongX:
                return 4;
            default:
                return 2;
            }
        }

        Table make_table()
        {
            Table t{};
            auto set = [&t](unsigned op, const char *name, Mode m) { t[op] = Op{name, m}; };

            const std::pair<const char *, unsigned> alu[] = {{"ora", 0x00}, {"and", 0x20}, {"eor", 0x40},
                                                             {"adc", 0x60}, {"sta", 0x80}, {"lda", 0xA0},
                                                             {"cmp", 0xC0}, {"sbc", 0xE0}};
            for (const auto &[name, base] : alu)
            {
                set(base + 0x01, name, Mode::DpIndX);
                set(base + 0x03, name, Mode::Sr);
                set(base + 0x05, name, Mode::Dp);
                set(base + 0x07, name, Mode::DpIndLong);
                if (base != 0x80) // no STA #: $89 is BIT #
                    set(base + 0x09, name, Mode::ImmM);
                set(base + 0x0D, name, Mode::Abs);
                set(base + 0x0F, name, Mode::Long);
                set(base + 0x11, name, Mode::DpIndY);
                set(base + 0x12, name, Mode::DpInd);
                set(base + 0x13, name, Mode::SrIndY);
                set(base + 0x15, name, Mode::DpX);
                set(base + 0x17, name, Mode::DpIndLongY);
                set(base + 0x19, name, Mode::AbsY);
                set(base + 0x1D, name, Mode::AbsX);
                set(base + 0x1F, name, Mode::LongX);
            }
            const std::pair<const char *, unsigned> shift[] = {{"asl", 0x00}, {"rol", 0x20}, {"lsr", 0x40},
                                                               {"ror", 0x60}};
            for (const auto &[name, base] : shift)
            {
                set(base + 0x0A, name, Mode::Acc);
                set(base + 0x06, name, Mode::Dp);
                set(base + 0x16, name, Mode::DpX);
                set(base + 0x0E, name, Mode::Abs);
                set(base + 0x1E, name, Mode::AbsX);
            }
            for (const auto &[name, base] : {std::pair{"dec", 0xC0u}, std::pair{"inc", 0xE0u}})
            {
                set(base + 0x06, name, Mode::Dp);
                set(base + 0x16, name, Mode::DpX);
                set(base + 0x0E, name, Mode::Abs);
                set(base + 0x1E, name, Mode::AbsX);
            }
            set(0x1A, "inc", Mode::Acc);
            set(0x3A, "dec", Mode::Acc);

            const char *branches[] = {"bpl", "bmi", "bvc", "bvs", "bcc", "bcs", "bne", "beq"};
            for (unsigned i = 0; i < 8; ++i)
                set(0x10 + i * 0x20, branches[i], Mode::Rel);
            set(0x80, "bra", Mode::Rel);
            set(0x82, "brl", Mode::RelLong);
            set(0x62, "per", Mode::RelLong);

            set(0x24, "bit", Mode::Dp);
            set(0x2C, "bit", Mode::Abs);
            set(0x34, "bit", Mode::DpX);
            set(0x3C, "bit", Mode::AbsX);
            set(0x89, "bit", Mode::ImmM);
            set(0xE0, "cpx", Mode::ImmX);
            set(0xE4, "cpx", Mode::Dp);
            set(0xEC, "cpx", Mode::Abs);
            set(0xC0, "cpy", Mode::ImmX);
            set(0xC4, "cpy", Mode::Dp);
            set(0xCC, "cpy", Mode::Abs);
            set(0xA2, "ldx", Mode::ImmX);
            set(0xA6, "ldx", Mode::Dp);
            set(0xB6, "ldx", Mode::DpY);
            set(0xAE, "ldx", Mode::Abs);
            set(0xBE, "ldx", Mode::AbsY);
            set(0xA0, "ldy", Mode::ImmX);
            set(0xA4, "ldy", Mode::Dp);
            set(0xB4, "ldy", Mode::DpX);
            set(0xAC, "ldy", Mode::Abs);
            set(0xBC, "ldy", Mode::AbsX);
            set(0x86, "stx", Mode::Dp);
            set(0x96, "stx", Mode::DpY);
            set(0x8E, "stx", Mode::Abs);
            set(0x84, "sty", Mode::Dp);
            set(0x94, "sty", Mode::DpX);
            set(0x8C, "sty", Mode::Abs);
            set(0x64, "stz", Mode::Dp);
            set(0x74, "stz", Mode::DpX);
            set(0x9C, "stz", Mode::Abs);
            set(0x9E, "stz", Mode::AbsX);
            set(0x04, "tsb", Mode::Dp);
            set(0x0C, "tsb", Mode::Abs);
            set(0x14, "trb", Mode::Dp);
            set(0x1C, "trb", Mode::Abs);

            set(0x4C, "jmp", Mode::Abs);
            set(0x6C, "jmp", Mode::AbsInd);
            set(0x7C, "jmp", Mode::AbsIndX);
            set(0x5C, "jml", Mode::Long);
            set(0xDC, "jml", Mode::AbsIndLong);
            set(0x20, "jsr", Mode::Abs);
            set(0xFC, "jsr", Mode::AbsIndX);
            set(0x22, "jsl", Mode::Long);
            set(0x44, "mvp", Mode::Block);
            set(0x54, "mvn", Mode::Block);
            set(0xF4, "pea", Mode::Pea);
            set(0xD4, "pei", Mode::DpInd);
            set(0xC2, "rep", Mode::Imm8);
            set(0xE2, "sep", Mode::Imm8);
            set(0x02, "cop", Mode::Sig);
            set(0x42, "wdm", Mode::Sig);

            const std::pair<unsigned, const char *> implied[] = {
                {0x00, "brk"}, {0x08, "php"}, {0x0B, "phd"}, {0x18, "clc"}, {0x1B, "tcs"}, {0x28, "plp"},
                {0x2B, "pld"}, {0x38, "sec"}, {0x3B, "tsc"}, {0x40, "rti"}, {0x48, "pha"}, {0x4B, "phk"},
                {0x58, "cli"}, {0x5A, "phy"}, {0x5B, "tcd"}, {0x60, "rts"}, {0x68, "pla"}, {0x6B, "rtl"},
                {0x78, "sei"}, {0x7A, "ply"}, {0x7B, "tdc"}, {0x88, "dey"}, {0x8A, "txa"}, {0x8B, "phb"},
                {0x98, "tya"}, {0x9A, "txs"}, {0x9B, "txy"}, {0xA8, "tay"}, {0xAA, "tax"}, {0xAB, "plb"},
                {0xB8, "clv"}, {0xBA, "tsx"}, {0xBB, "tyx"}, {0xC8, "iny"}, {0xCA, "dex"}, {0xCB, "wai"},
                {0xD8, "cld"}, {0xDA, "phx"}, {0xDB, "stp"}, {0xE8, "inx"}, {0xEA, "nop"}, {0xEB, "xba"},
                {0xF8, "sed"}, {0xFA, "plx"}, {0xFB, "xce"}};
            for (const auto &[op, name] : implied)
                set(op, name, Mode::Imp);
            return t;
        }

        const Table &table()
        {
            static const Table T = make_table();
            return T;
        }

        std::string hex(unsigned v, int digits)
        {
            char b[12];
            std::snprintf(b, sizeof b, "$%0*X", digits, v);
            return b;
        }

        std::string address(unsigned addr, int digits, const Symbols *symbols, bool force_abs = false)
        {
            const std::string prefix = force_abs && addr < 0x100 ? "a:" : "";
            if (symbols)
                if (const std::string *name = symbols->name_at(static_cast<uint16_t>(addr)))
                    return prefix + *name;
            return prefix + hex(addr, digits);
        }

        /// A long operand: its 24-bit label, else hex.
        std::string long_address(unsigned addr, const Symbols *symbols)
        {
            if (symbols)
                if (const std::string *name = symbols->name_at_long(addr))
                    return *name;
            return hex(addr, 6);
        }

        /// A target in the program bank (a branch's, a JMP's or JSR's): its 24-bit label, else address()'s.
        std::string program_address(uint32_t bank, unsigned addr, const Symbols *symbols, bool force_abs = false)
        {
            if (symbols && bank)
                if (const std::string *name = symbols->name_at_long(bank | addr))
                    return (force_abs && addr < 0x100 ? "a:" : "") + *name;
            return address(addr, 4, symbols, force_abs);
        }

        /// The opcodes whose absolute operand is in the program bank: JMP, JSR and their (a,x) forms.
        bool program_bank_operand(uint8_t opcode)
        {
            return opcode == 0x4C || opcode == 0x20 || opcode == 0x7C || opcode == 0xFC;
        }
    } // namespace

    unsigned instruction_length65816(uint8_t opcode, bool m8, bool x8)
    {
        if (opcode == 0x00)
            return 2; // BRK skips its signature byte, as COP does
        return mode_length(table()[opcode].mode, m8, x8);
    }

    Disassembly disassemble65816(const Bus &bus, uint32_t pc, bool m8, bool x8, const Symbols *symbols)
    {
        const uint32_t bank = pc & 0xFF0000;
        const auto pc16 = static_cast<uint16_t>(pc);
        auto byte = [&](unsigned k) { return static_cast<unsigned>(bus.peek_long(bank | static_cast<uint16_t>(pc16 + k))); };
        const uint8_t opcode = static_cast<uint8_t>(byte(0));
        const Op &op = table()[opcode];
        const unsigned b1 = byte(1), b2 = byte(2), b3 = byte(3);
        const unsigned word = b1 | b2 << 8, lng = word | b3 << 16;

        Disassembly d;
        d.length = instruction_length65816(opcode, m8, x8);
        const std::string name = op.name;
        auto rel = [&](int offset, unsigned next) {
            return program_address(bank, static_cast<uint16_t>(pc16 + next + static_cast<unsigned>(offset)), symbols);
        };
        switch (op.mode)
        {
        case Mode::None: d.text = ".byte " + hex(opcode, 2); break;
        case Mode::Imp: d.text = name; break;
        case Mode::Acc: d.text = name + " a"; break;
        case Mode::ImmM: d.text = name + " #" + (m8 ? hex(b1, 2) : hex(word, 4)); break;
        case Mode::ImmX: d.text = name + " #" + (x8 ? hex(b1, 2) : hex(word, 4)); break;
        case Mode::Imm8: d.text = name + " #" + hex(b1, 2); break;
        case Mode::Sig: d.text = name + " " + hex(b1, 2); break;
        case Mode::Dp: d.text = name + " " + address(b1, 2, symbols); break;
        case Mode::DpX: d.text = name + " " + address(b1, 2, symbols) + ",x"; break;
        case Mode::DpY: d.text = name + " " + address(b1, 2, symbols) + ",y"; break;
        case Mode::Abs:
            d.text = name + " " +
                     (program_bank_operand(opcode) ? program_address(bank, word, symbols, true)
                                                   : address(word, 4, symbols, true));
            break;
        case Mode::AbsX: d.text = name + " " + address(word, 4, symbols, true) + ",x"; break;
        case Mode::AbsY: d.text = name + " " + address(word, 4, symbols, true) + ",y"; break;
        case Mode::Long: d.text = name + " f:" + long_address(lng, symbols); break;
        case Mode::LongX: d.text = name + " f:" + long_address(lng, symbols) + ",x"; break;
        case Mode::DpIndX: d.text = name + " (" + address(b1, 2, symbols) + ",x)"; break;
        case Mode::DpInd: d.text = name + " (" + address(b1, 2, symbols) + ")"; break;
        case Mode::DpIndY: d.text = name + " (" + address(b1, 2, symbols) + "),y"; break;
        case Mode::DpIndLong: d.text = name + " [" + address(b1, 2, symbols) + "]"; break;
        case Mode::DpIndLongY: d.text = name + " [" + address(b1, 2, symbols) + "],y"; break;
        case Mode::Sr: d.text = name + " " + hex(b1, 2) + ",s"; break;
        case Mode::SrIndY: d.text = name + " (" + hex(b1, 2) + ",s),y"; break;
        case Mode::Rel: d.text = name + " " + rel(static_cast<int8_t>(b1), 2); break;
        case Mode::RelLong: d.text = name + " " + rel(static_cast<int16_t>(word), 3); break;
        case Mode::AbsInd: d.text = name + " (" + address(word, 4, symbols) + ")"; break;
        case Mode::AbsIndX: d.text = name + " (" + program_address(bank, word, symbols) + ",x)"; break;
        case Mode::AbsIndLong: d.text = name + " [" + address(word, 4, symbols) + "]"; break;
        case Mode::Pea: d.text = name + " " + hex(word, 4); break;
        case Mode::Block: d.text = name + " #" + hex(b2, 2) + ",#" + hex(b1, 2); break; // source, destination
        }
        return d;
    }

    std::string status65816(const Cpu65816 &cpu, const Bus &bus, const Symbols *symbols)
    {
        const Registers816 &r = cpu.regs();
        const char *names = r.e ? "NV1BDIZC" : "NVMXDIZC";
        std::string flags;
        for (int bit = 7; bit >= 0; --bit)
        {
            const char c = names[7 - bit];
            if (r.e && bit == 5)
                flags += '1';
            else if (r.e && bit == 4)
                flags += '-'; // B: not a live flag
            else
                flags += (r.p & (1u << bit)) ? c : static_cast<char>(std::tolower(c));
        }
        char buf[200];
        std::snprintf(buf, sizeof buf,
                      "PC=%02X:%04X C=%04X X=%04X Y=%04X S=%04X D=%04X DBR=%02X P=%02X %s E=%d cycles=%llu%s\n",
                      r.pbr, r.pc, r.a, r.x, r.y, r.s, r.d, r.dbr, r.p, flags.c_str(), r.e ? 1 : 0,
                      static_cast<unsigned long long>(cpu.cycles()),
                      cpu.state() == Cpu65816::State::Waiting   ? " (waiting: WAI)"
                      : cpu.state() == Cpu65816::State::Stopped ? " (stopped: STP)"
                                                                : "");
        const uint32_t pc = static_cast<uint32_t>(r.pbr) << 16 | r.pc;
        const Disassembly d = disassemble65816(bus, pc, cpu.m8(), cpu.x8(), symbols);
        std::string bytes;
        for (unsigned i = 0; i < d.length; ++i)
        {
            char b[4];
            std::snprintf(b, sizeof b, "%02X ", bus.peek_long((pc & 0xFF0000) | static_cast<uint16_t>(r.pc + i)));
            bytes += b;
        }
        bytes.resize(12, ' ');
        char line[32];
        std::snprintf(line, sizeof line, "%02X:%04X  ", r.pbr, r.pc);
        return std::string(buf) + line + bytes + " " + d.text + "\n";
    }
} // namespace ooe::emu
