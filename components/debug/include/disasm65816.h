#pragma once

/**
 * @file disasm65816.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The W65C816S's instructions to ca65 source, and its registers as the debugger shows them.
 * @version 0.2.0
 * @date 2026-12-03
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * disasm.h's rules, for the 65816 (ca65's `.p816`): the text reassembles to the same bytes, which test_disasm
 * checks for every opcode at each width. An instruction's length depends on M and X (an immediate operand is one
 * byte or two), so the caller says which widths apply: the CPU's own (Cpu65816::m8(), x8()) for the instruction at
 * PC. The text doesn't carry the width: ca65 takes it from `.a8`/`.a16` and `.i8`/`.i16`. Operands are forced
 * where ca65 would pick another size: `a:` on an absolute operand below $0100, `f:` on a long one. MVN and MVP are
 * written as banks, source first, as WDC writes them (`mvn #$01,#$02`; the bytes are the destination's first).
 *
 * Addresses are A0-A23: `pc` is the program bank's (bits 16-23) and the PC; the bytes after an opcode wrap within
 * the bank, as the CPU fetches them. Bytes are read with Bus::peek_long(), so nothing is disturbed.
 *
 * With symbols, a long operand (JML, JSL, a long load or store) and a target in the program bank (a branch, a JMP
 * or JSR, absolute or (a,x)) name their 24-bit labels (Symbols::name_at_long()); another absolute operand is in
 * the data bank, which the disassembler doesn't know, so it names bank 0's label, as for a 6502. Debugger816
 * (debugger816.h) shows its step and its listing with it.
 */

#include <cstdint>
#include <string>

#include "bus.h"
#include "cpu65816.h"
#include "disasm.h"
#include "symbols.h"

namespace ooe::emu
{
    /// Disassemble the 65816 instruction at `pc` (A0-A23) with the widths given. `symbols` may be nullptr.
    Disassembly disassemble65816(const Bus &bus, uint32_t pc, bool m8, bool x8, const Symbols *symbols = nullptr);

    /// The instruction's length in bytes, 1-4, at the widths given.
    unsigned instruction_length65816(uint8_t opcode, bool m8, bool x8);

    /// The registers, as the debugger's status line shows them, then the instruction at PC:
    ///
    ///   PC=12:3456 C=0041 X=0002 Y=0000 S=01FB D=0000 DBR=00 P=30 nvMXdizc E=0 cycles=123
    ///   12:3456  A9 41     lda #$41
    ///
    /// P's letters are native mode's (M and X) or, in emulation mode, a 65C02's (bit 5 1, B not a live bit).
    std::string status65816(const Cpu65816 &cpu, const Bus &bus, const Symbols *symbols = nullptr);
} // namespace ooe::emu
