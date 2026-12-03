/**
 * @file oo2_bridge.cpp
 * @brief The OO-2's north bridge, revision 5: its decode and its M1 registers.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "oo2_bridge.h"

namespace ooe::emu
{
    void Oo2Bridge::reset()
    {
        poweron_ = fresh_; // a bridge is new at power-on (the Session builds the machine again)
        fresh_ = false;
        shadow_ = !bootsel_;
        rompg_ = {1, 2, 3};
        romctl_ = 0;
    }

    Route Oo2Bridge::route_long(uint32_t cpu_addr, uint8_t status, bool vector_pull, bool write) const
    {
        (void)status;      // the map is the same in both modes (EMUCTL, which reads E, is M2's)
        (void)vector_pull; // the vectors are bank 0's, as any read: the shadow covers them
        const uint32_t a = cpu_addr & (PHYSICAL_SPACE - 1);
        if (a < TOPMB)
        {
            if (a < BANK && shadow_ && !write) // the boot shadow: bank 0's reads from the fixed page
                return Route{bus_address(Space::Rom, a), true, ROM_READ_WAIT};
            return Route{bus_address(Space::Memory, a), true, 0};
        }
        if (a < IO_BASE) // the aperture: M4's model; until then nothing answers
            return Route{NOWHERE, false, 0};
        if (a < IO_BASE + IO_SIZE)
            return Route{bus_address(Space::Io, a - IO_BASE), true, IO_WAIT};
        if (a < ROM_BASE) // TOPMB_FREE: an idle cycle
            return Route{NOWHERE, false, 0};
        const uint32_t slot = (a - ROM_BASE) / FLASH_PAGE_SIZE; // 0-2 the slots, 3 the fixed page
        const uint32_t page = slot < SLOTS ? rompg_[slot] : 0;
        return Route{bus_address(Space::Rom, page * FLASH_PAGE_SIZE + (a & (FLASH_PAGE_SIZE - 1))), flash_writable(),
                     write ? uint8_t{0} : ROM_READ_WAIT};
    }

    uint8_t Oo2Bridge::peek(uint32_t offset) const
    {
        switch (offset)
        {
        case BOOTCTL:
            return shadow_ ? BOOT_SHADOW : 0;
        case MODE:
            return 0x00; // native: APPLE is later, SNES reserved
        case STATUS:
            return static_cast<uint8_t>(REVISION << 4 | (poweron_ ? STATUS_POWERON : 0) |
                                        (bootsel_ ? STATUS_BOOTSEL : 0));
        case ROMPG0:
        case ROMPG0 + 1:
        case ROMPG0 + 2:
            return rompg_[offset - ROMPG0];
        case ROMCTL:
            return romctl_;
        case ID:
            return ID_V5;
        default:
            return 0xFF; // a free offset, or a register whose model is M2's or later
        }
    }

    void Oo2Bridge::write(uint32_t offset, uint8_t data)
    {
        switch (offset)
        {
        case BOOTCTL:
            if (!(data & BOOT_SHADOW))
                shadow_ = false; // a 1 is ignored: only a reset turns it on
            break;
        case ROMPG0:
        case ROMPG0 + 1:
        case ROMPG0 + 2:
            rompg_[offset - ROMPG0] = static_cast<uint8_t>(data & (FLASH_PAGES - 1));
            break;
        case ROMCTL:
            romctl_ = static_cast<uint8_t>(data & ROM_FLWE);
            break;
        default:
            break; // MODE in M1, the read-only registers, and the free offsets
        }
    }
} // namespace ooe::emu
