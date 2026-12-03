#pragma once

/**
 * @file oo2_bridge.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-2's north bridge, revision 5 (ID $D5): the 16 MB map, the boot shadow and the ROM's pages.
 * @version 0.1.0
 * @date 2026-12-02
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The spec is the oo-2 repository's hw/design.md (main 22ef0ca): "Memory", "The north bridge", "Module decode",
 * "Boot" and "Emulator"; its register map is backplane/bios/backplane.inc's OO-2 part. This is milestone M1's
 * model (hw/design.md, "The order of work"): the decode, the boot shadow, BOOTCTL, ROMPG0-ROMPG2, ROMCTL, MODE
 * (native only), STATUS and the ID byte, and the I/O and ROM wait states. A machine file names it as
 * `northbridge oo2 [bootsel] [rng_chip=...]`, behind a `cpu w65c816s`.
 *
 * The decode (route_long(), every bank of a 65816's 24-bit address, VDA or VPA set; "Module decode"):
 *
 *   $000000-$00FFFF  bank 0: RAM; with the boot shadow on, a read comes from the flash's page 0 (ROM_FIXED's
 *                    bytes, one wait state, opcode fetches and vector pulls included) and a write goes to RAM
 *   $000000-$EFFFFF  RAM, no wait state
 *   $F00000-$F7FFFF  the video card's aperture: nothing answers it yet (M4's model), a read $FF
 *   $F80000-$F8FFFF  I/O (Space::Io, offsets $0000-$FFFF): module A12-A15's 4 KB block, one wait state
 *   $F90000-$FBFFFF  reserved: nothing answers, a read $FF, a write lost, no wait state
 *   $FC0000-$FEFFFF  the ROM's three slots, each the flash page ROMPG0-ROMPG2 names (Space::Rom)
 *   $FF0000-$FFFFFF  the ROM's fixed page: flash page 0
 *
 * A ROM read takes one wait state, a ROM write none (hw/plans/spec.md, batch 6's 7: "one on I/O, on a ROM read
 * and on a flash DMA read"), and reaches the flash only while ROMCTL's FLWE is set; with it clear the write is
 * dropped, so no stray store starts the flash's command sequence. The CPU never reaches the RAM card's top
 * megabyte: that is DMA's, by /TOPRAM (M3).
 *
 * Its registers, the 128 bytes at $F8D000 (module D, its block's first 128 bytes; the rest of the block reads
 * $FF), as backplane.inc names them:
 *
 *   $04 BOOTCTL  bit 0 SHADOW: 1 at every reset (0 with `bootsel`); a write of 0 turns it off from the next
 *                cycle, a write of 1 is ignored; bits 7-1 read 0
 *   $05 MODE     reads $00: native only in M1 (APPLE and Apple IIe mode's map are later); writes ignored
 *   $06 STATUS   bit 0 BOOTSEL, bit 1 POWERON (the last reset was the power-on one), bits 7-4 the revision, 5
 *   $0A-$0C ROMPG0-ROMPG2  bits 4-0 the page slot 0, 1 or 2 shows; reset 1, 2 and 3; bits 7-5 read 0
 *   $0D ROMCTL   bit 0 FLWE: CPU writes to the ROM's region reach the flash; reset 0; bits 7-1 read 0
 *   $7F ID       $D5
 *
 * Every other register of the spec's table (IVBASE, IRQWHO, EMUCTL, the RTC's, IRQL and IRQH, the random
 * source's, the timebase's, MIRCTL, TBDIV) is M2's or later: until its model they read $FF and drop writes, as an
 * unimplemented offset does ("Every other offset in the first 128 bytes is free: it reads $FF and drops
 * writes"). So the ROM sees no interrupt poll, no timebase and no clock yet; the vectored IRQs, EMUCTL with the E
 * pin, and ABORT come with M2.
 *
 * The E pin and VDA/VPA come with every access (the 65816's status, Bus::read_cycle()); M1's decode doesn't
 * depend on them (the map is the same in both modes, hw/design.md "CPU and clocks"), and an internal cycle never
 * reaches route_long() at all. EMUCTL (M2) is where E will matter.
 */

#include <array>
#include <cstdint>

#include "decoder.h"
#include "device.h"

namespace ooe::emu
{
    class Oo2Bridge : public Device, public NorthBridge
    {
    public:
        // The map (backplane.inc's OO-2 part, oo-2 main 22ef0ca).
        static constexpr uint32_t BANK = 0x10000;
        static constexpr uint32_t TOPMB = 0xF00000;
        static constexpr uint32_t VIDEO_APERTURE = 0xF00000;
        static constexpr uint32_t IO_BASE = 0xF80000;
        static constexpr uint32_t IO_SIZE = 0x10000;
        static constexpr uint32_t IO_BLOCK = 0x1000; ///< a module ID's block
        static constexpr uint32_t TOPMB_FREE = 0xF90000;
        static constexpr uint32_t ROM_BASE = 0xFC0000;
        static constexpr uint32_t ROM_FIXED = 0xFF0000;
        static constexpr uint32_t FLASH_SIZE = 0x200000;
        static constexpr uint32_t FLASH_PAGE_SIZE = 0x10000;
        static constexpr unsigned FLASH_PAGES = FLASH_SIZE / FLASH_PAGE_SIZE;
        static constexpr unsigned SLOTS = 3;

        // Its block: module D, at IO_BASE + $D000.
        static constexpr uint8_t MODULE = 0xD;
        static constexpr uint32_t REGISTERS = MODULE * IO_BLOCK; ///< in Space::Io
        static constexpr uint32_t BOOTCTL = 0x04, MODE = 0x05, STATUS = 0x06, ROMPG0 = 0x0A, ROMCTL = 0x0D, ID = 0x7F;
        static constexpr uint8_t ID_V5 = 0xD5;
        static constexpr uint8_t BOOT_SHADOW = 0x01, STATUS_BOOTSEL = 0x01, STATUS_POWERON = 0x02, ROM_FLWE = 0x01;
        static constexpr uint8_t REVISION = 5;

        // The built-in wait states (hw/design.md, "Wait states and the read budget").
        static constexpr uint8_t IO_WAIT = 1;
        static constexpr uint8_t ROM_READ_WAIT = 1;

        /// `bootsel`: /BOOTSEL held at every reset (the bus spy loaded RAM): the shadow starts off.
        explicit Oo2Bridge(bool bootsel = false) : bootsel_(bootsel), shadow_(!bootsel) {}

        // Device: its 128 bytes of registers.
        size_t size() const override { return 0x80; }
        uint8_t read(uint32_t offset) override { return peek(offset); }
        uint8_t peek(uint32_t offset) const override;
        void write(uint32_t offset, uint8_t data) override;

        // NorthBridge.
        Route route(uint16_t cpu_addr, bool vector_pull, bool write) const override
        {
            return route_long(cpu_addr, 0, vector_pull, write);
        }
        Route route_long(uint32_t cpu_addr, uint8_t status, bool vector_pull, bool write) const override;
        void reset() override;
        uint8_t memory_select(Master master) const override { return master == Master::Cpu ? MODULE : 0x8; }
        IoSpace io_space() const override { return IoSpace{IO_BASE, IO_SIZE, IO_BLOCK}; }
        bool rom_space() const override { return true; }

        /// The boot shadow is on (BOOTCTL's SHADOW).
        bool shadow() const { return shadow_; }
        /// The flash page slot `n` (0-2) shows.
        uint8_t page(unsigned n) const { return rompg_[n % SLOTS]; }
        /// ROMCTL's FLWE.
        bool flash_writable() const { return (romctl_ & ROM_FLWE) != 0; }

    private:
        bool bootsel_;
        bool fresh_{true};     ///< no reset yet: the first is the power-on one
        bool poweron_{true};   ///< STATUS's POWERON: the last reset was the power-on one
        bool shadow_;
        std::array<uint8_t, SLOTS> rompg_{1, 2, 3};
        uint8_t romctl_{0};
    };
} // namespace ooe::emu
