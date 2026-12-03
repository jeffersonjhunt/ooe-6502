#pragma once

/**
 * @file bus.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief What the CPU sees: a 64 KB address space of reads and writes.
 * @version 0.7.0
 * @date 2026-12-03
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * peek() is a read without side effects, for the debugger (Phase 5).
 *
 * Two write paths, because the CPU is not the only thing that writes:
 *
 * - write() is a CPU store and obeys the memory map. ROM ignores it, and a
 *   6821's status flags cannot be stored to.
 * - poke() is the device or loader side. A ROM has to get its contents and
 *   a keyboard has to raise key-ready, both of which a CPU store must not do.
 *
 * Phase 3 (docs/EMULATOR_PLAN.md) puts an address decoder and devices
 * behind this interface; the CPU will not change.
 *
 * A W65C816S drives A0-A23 (its bank byte on the data lines, latched): it
 * calls the `_long` forms, with the bank in bits 16-23. Their defaults drop
 * A16-A23, as a bus that decodes only A0-A15 would, so a 64 KB bus needs
 * nothing new; the Decoder routes them (decoder.h). A 65816 cycle with
 * neither VDA nor VPA selects nothing: it is an idle(), not an access.
 *
 * A 65816 makes each access through read_cycle() and write_cycle(), which carry the pins a north bridge
 * decodes with the address (BusCycle::STATUS_VDA, STATUS_VPA and STATUS_E): VDA and VPA say what the cycle
 * is, so a bridge's built-in wait states fall only on the cycles that have them, and E says the CPU is in
 * emulation mode. Their defaults are read_long() and write_long(), so a bus that doesn't care (a test's flat
 * memory) overrides only those.
 */

#include <cstdint>

namespace ooe::emu
{
    class Bus
    {
    public:
        virtual ~Bus() = default;

        virtual uint8_t read(uint16_t addr) = 0;
        virtual void write(uint16_t addr, uint8_t data) = 0;
        /// Device/loader-side write; defaults to write() for a plain bus.
        virtual void poke(uint16_t addr, uint8_t data) { write(addr, data); }
        /// What a read would return, without its side effects: the debugger
        /// and disassembler look at memory this way, so dumping a 6821 does
        /// not eat a keystroke.
        virtual uint8_t peek(uint16_t addr) const = 0;
        /// A CPU cycle with no access (WAI, STP), so a bus that keeps time
        /// by counting accesses (Decoder) stays level with the CPU.
        virtual void idle() {}
        /// The VPB pin: true while the CPU reads a reset or interrupt
        /// vector. The backplane's north bridge maps those reads through
        /// its VEC register (hw/design.md).
        virtual void vector_pull(bool active) { (void)active; }
        /// RDY: how many extra cycles the last read() or write() was held
        /// for wait states. The CPU counts them as clock cycles; the access
        /// itself happened once.
        virtual unsigned wait_states() const { return 0; }
        // Last, so the 6502's calls keep their places in the table.
        /// A 65816's read, write and peek at A0-A23 (bits 16-23 the bank). Default: A16-A23 not decoded.
        virtual uint8_t read_long(uint32_t addr) { return read(static_cast<uint16_t>(addr)); }
        virtual void write_long(uint32_t addr, uint8_t data) { write(static_cast<uint16_t>(addr), data); }
        virtual uint8_t peek_long(uint32_t addr) const { return peek(static_cast<uint16_t>(addr)); }
        /// A 65816's read or write with its pins (`status`: BusCycle::STATUS_VDA, STATUS_VPA, STATUS_E). Default:
        /// read_long() and write_long(), the pins not decoded.
        virtual uint8_t read_cycle(uint32_t addr, uint8_t status)
        {
            (void)status;
            return read_long(addr);
        }
        virtual void write_cycle(uint32_t addr, uint8_t data, uint8_t status)
        {
            (void)status;
            write_long(addr, data);
        }
        /// ABORTB: true if it was pulled low in the cycle just made (read_cycle(), write_cycle() or idle()),
        /// and taken: the next call says only of the next cycle. Default: never.
        virtual bool take_abort() { return false; }
    };
} // namespace ooe::emu
