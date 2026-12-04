/**
 * @file oo2_bridge.cpp
 * @brief The OO-2's north bridge, revision 5: its decode, the vectored IRQs, EMUCTL, Apple IIe mode and its registers.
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
        ivbase_ = IVBASE_RESET;
        emuctl_ = 0; // at every reset: the ROM never runs under IOVIEW, SYSRO or ABORT
        vector_ = static_cast<uint16_t>(ivbase_ + IV_SPURIOUS * IV_ENTRY);
        mode_ = 0; // a hard reset is the one way out of Apple IIe mode
        reset_wanted_ = false;
        apple_io_.reset();
        clock_.reset(); // the timebase, the RTC and the random source as revision 4's: its first is power-on's
    }

    void Oo2Bridge::reset_pulse()
    {
        if (!apple())
        {
            reset(); // native mode's /RESET pulse (Ctrl-Reset): as a hard reset, as before Apple IIe mode
            return;
        }
        // Entering Apple IIe mode, or Ctrl-Reset in it: APPLE survives, the shadow stays off, the rest as a reset.
        shadow_ = false;
        rompg_ = {1, 2, 3};
        romctl_ = 0;
        ivbase_ = IVBASE_RESET;
        emuctl_ = 0;
        vector_ = static_cast<uint16_t>(ivbase_ + IV_SPURIOUS * IV_ENTRY);
        reset_wanted_ = false;
        apple_io_.reset(); // the IIe's switches as its MMU and IOU reset them, and the Disk II's latch
        clock_.reset_pulse(); // MSF, OVR, MSIE, MIRCTL and TBDIV as any reset leaves them; the counter runs on
    }

    std::pair<uint32_t, uint8_t> Oo2Bridge::page_lines(uint32_t offset, bool write) const
    {
        const uint32_t a = 0xC000 + (offset & 0xFFF);
        if (a >= 0xC100) // the slots' ROMs: the image's, a memory read of bank $0E, or the Disk II's at $C600
        {
            if (apple_io_.internal_rom(a))
                return {APPLE_ROM - 0xC000 + a, MODULE};
            return {a, a >= 0xC600 && a < 0xC700 ? DISK2_MODULE : NO_CARD};
        }
        switch ((a >> 4) & 0xF)
        {
        case 0x0: // the keyboard read; the memory and display switches written
            return {a, write ? MODULE : USB_MODULE};
        case 0x1: // the strobe, and the states: bit 7 the bridge's as the byte passes, the rest the USB card's
        case 0x3: // the speaker
        case 0x6: // the buttons and the paddles' timers
        case 0x7: // the paddles' trigger
            return {a, USB_MODULE};
        case 0x5: // the display switches
        case 0x8: // the language card
            return {a, MODULE};
        case 0xE: // slot 6
            return {a, DISK2_MODULE};
        default: // the cassette, the utility strobe, the empty slots: no card
            return {a, NO_CARD};
        }
    }

    Route Oo2Bridge::route_long(uint32_t cpu_addr, uint8_t status, bool vector_pull, bool write) const
    {
#ifdef EMU_FAULT_HOOKS
        // The bank-byte latch's stuck bits: A16-A23 as the latch gives them to the bridge.
        const uint32_t bank = ((cpu_addr >> 16) & faults_.bank_and) | faults_.bank_or;
        cpu_addr = (cpu_addr & 0xFFFFu) | (bank & 0xFFu) << 16;
#endif
        if (mode_ & MODE_APPLE) // Apple IIe mode: A0-A15 alone, the bank from the IIe's switches; no wait state
        {
            const uint32_t a = cpu_addr & (BANK - 1);
            if (a >= 0xC000 && a < 0xD000)
                return Route{bus_address(Space::Io, APPLE_PAGE + a - 0xC000), true, 0};
            const AppleIo::Place p = AppleIo::place(apple_io_.switches(), a, write);
            return Route{bus_address(Space::Memory, p.physical), p.writable, 0};
        }
        const uint32_t a = cpu_addr & (PHYSICAL_SPACE - 1);
        if (a < BANK)
        {
            if (!(status & BusCycle::STATUS_E))
            {
                // Native mode's IRQ vector: the bridge's answer, from the poll it ran in the first cycle.
                if (vector_pull && !write && (a == IRQ_VECTOR || a == IRQ_VECTOR + 1u))
                {
                    Route r{NOWHERE, false, a == IRQ_VECTOR ? IO_WAIT : uint8_t{0}};
                    r.flags = Route::DRIVEN;
                    r.data = static_cast<uint8_t>(a == IRQ_VECTOR ? vector_ : vector_ >> 8);
                    return r;
                }
            }
            else if (emuctl_)
            {
                // EMUCTL, with the E pin high: the OO-1's I/O view, then the system area's guard.
                if ((emuctl_ & EMU_IOVIEW) && a >= OO1_IO && a < OO1_IO + OO1_IO_SIZE)
                {
                    const uint32_t n = (a - OO1_IO) / OO1_IO_BLOCK;
                    return Route{bus_address(Space::Io, n * IO_BLOCK + (a & (OO1_IO_BLOCK - 1))), true, IO_WAIT};
                }
#ifdef EMU_FAULT_HOOKS
                if (write && (emuctl_ & EMU_SYSRO) && a >= BANK0_SYS && !faults_.sysro_dead)
                {
                    Route r{bus_address(Space::Memory, a), false, 0};
                    r.flags = (emuctl_ & EMU_ABORT) && !faults_.abort_dead ? Route::ABORT : uint8_t{0};
                    return r;
                }
#else
                if (write && (emuctl_ & EMU_SYSRO) && a >= BANK0_SYS)
                {
                    Route r{bus_address(Space::Memory, a), false, 0};
                    r.flags = (emuctl_ & EMU_ABORT) ? Route::ABORT : uint8_t{0};
                    return r;
                }
#endif
            }
            if (shadow_ && !write) // the boot shadow: bank 0's reads from the fixed page
                return Route{bus_address(Space::Rom, a), true, ROM_READ_WAIT};
            return Route{bus_address(Space::Memory, a), true, 0};
        }
        if (a < TOPMB)
            return Route{bus_address(Space::Memory, a), true, 0};
        if (a < IO_BASE) // the video card's aperture: one built-in wait state on a read, none on a write
            return Route{bus_address(Space::Memory, a), true, write ? uint8_t{0} : APERTURE_READ_WAIT};
        if (a < IO_BASE + IO_SIZE)
            return Route{bus_address(Space::Io, a - IO_BASE), true, IO_WAIT};
        if (a < ROM_BASE) // TOPMB_FREE: an idle cycle
            return Route{NOWHERE, false, 0};
        const uint32_t slot = (a - ROM_BASE) / FLASH_PAGE_SIZE; // 0-2 the slots, 3 the fixed page
        const uint32_t page = slot < SLOTS ? slot_page(slot) : 0;
        return Route{bus_address(Space::Rom, page * FLASH_PAGE_SIZE + (a & (FLASH_PAGE_SIZE - 1))), flash_writable(),
                     write ? uint8_t{0} : ROM_READ_WAIT};
    }

    Route Oo2Bridge::master_route(uint32_t physical, uint8_t space, bool write) const
    {
        const uint32_t a = physical & (PHYSICAL_SPACE - 1);
        if (space == SPACE_FLASH) // ASPACE's FLASH: any page, by its 21-bit offset; reads only
            return write ? Route{NOWHERE, false, 0}
                         : Route{bus_address(Space::Rom, a & FLASH_MASK), false, FLASH_DMA_WAIT};
        if (a < TOPMB)
            return Route{bus_address(Space::Memory, a), true, 0}; // the RAM bit changes nothing here
        if (space == SPACE_RAM) // /TOPRAM: the RAM card's part, whatever is over it
            return Route{bus_address(Space::TopRam, a), true, 0};
        if (a < IO_BASE) // the aperture, as the CPU reaches it: a read one wait state, a write none
            return Route{bus_address(Space::Memory, a), true, write ? uint8_t{0} : APERTURE_READ_WAIT};
        if (a < ROM_BASE) // the I/O and the reserved range: nothing answers a /MEM-low cycle there
            return Route{NOWHERE, false, 0};
        if (write) // DMA never writes the flash
            return Route{NOWHERE, false, 0};
        const uint32_t slot = (a - ROM_BASE) / FLASH_PAGE_SIZE; // the CPU's view: the slots, then the fixed page
        const uint32_t page = slot < SLOTS ? slot_page(slot) : 0;
        return Route{bus_address(Space::Rom, page * FLASH_PAGE_SIZE + (a & (FLASH_PAGE_SIZE - 1))), false,
                     FLASH_DMA_WAIT};
    }

    Route Oo2Bridge::external_route(uint32_t physical, bool topram, bool write) const
    {
        const uint32_t a = physical & (PHYSICAL_SPACE - 1);
        if (a < TOPMB)
            return Route{bus_address(Space::Memory, a), true, 0};
        if (topram) // /TOPRAM: the RAM card's part, whatever is over it
            return Route{bus_address(Space::TopRam, a), true, 0};
        if (a < IO_BASE) // the aperture: a read one wait state, a write none
            return Route{bus_address(Space::Memory, a), true, write ? uint8_t{0} : APERTURE_READ_WAIT};
        if (a < IO_BASE + IO_SIZE)
        {
            const uint32_t module = (a - IO_BASE) / IO_BLOCK;
            if (module == MODULE || module == DMA_MODULE) // the CPU card's: no backplane cycle reaches them
                return Route{NOWHERE, false, IO_WAIT};
            return Route{bus_address(Space::Io, a - IO_BASE), true, IO_WAIT};
        }
        return Route{NOWHERE, false, 0}; // the reserved range and the flash: nothing answers
    }

    void Oo2Bridge::vector_fetch_long(uint32_t addr, uint8_t status, uint8_t last_write)
    {
        (void)last_write;
        if ((status & BusCycle::STATUS_E) || static_cast<uint16_t>(addr) != IRQ_VECTOR)
            return; // emulation mode's $FFFE is BRK's too: memory's, as stored; the high byte uses this poll
        if (decoder_)
            decoder_->sync(); // the poll cycle: every card as of now
        vector_ = static_cast<uint16_t>(ivbase_ + poll_id() * IV_ENTRY);
    }

    uint16_t Oo2Bridge::poll() const
    {
        uint16_t v = 0xFFFF; // the weak pull-ups: no card
        if (!decoder_)
            return v;
        for (const Mapping &m : decoder_->mappings())
            if (m.irq_wired && m.module < MODULE_IDS && m.device->irq())
                v = static_cast<uint16_t>(v & ~(1u << m.module)); // D(ID) pulled low
#ifdef EMU_FAULT_HOOKS
        v = static_cast<uint16_t>(v & ~faults_.poll_low); // a line stuck low
#endif
        return v;
    }

    uint8_t Oo2Bridge::poll_id() const
    {
        const uint16_t lines = poll();
        for (uint8_t id = 0; id < IV_SPURIOUS; ++id) // the lowest ID first
            if (!(lines & (1u << id)))
                return id;
        return IV_SPURIOUS;
    }

#ifdef EMU_FAULT_HOOKS
    uint8_t Oo2Bridge::clock_fault(uint32_t offset, uint8_t v) const
    {
        if (offset == RTCCTL && faults_.rtc_busy)
            return static_cast<uint8_t>(v | BackplaneBridge::RTC_BUSY);
        if (offset == TBCTL && faults_.timebase == TimebaseFault::MsfNeverSet)
            return static_cast<uint8_t>(v & ~BackplaneBridge::TB_MSF);
        if (faults_.timebase == TimebaseFault::MssNotRestarted && (offset == MSSL || offset == MSSH))
            return static_cast<uint8_t>(offset == MSSL ? mss_ : mss_ >> 8);
        return v;
    }
#endif

    uint8_t Oo2Bridge::read(uint32_t offset)
    {
        if (offset == IRQWHO || offset == IRQL || offset == IRQH)
        {
            if (decoder_)
                decoder_->sync(); // a poll cycle: the cards as of this one
            return peek(offset);
        }
        if (clock_register(offset))
        {
#ifdef EMU_FAULT_HOOKS
            const uint8_t v = clock_.read(offset); // SEC and MS0 latch, RNGDATA gives up its byte
            if (offset == SEC && faults_.timebase == TimebaseFault::MssNotRestarted)
                mss_ = static_cast<uint16_t>((clock_.ms() + 437) % 1000); // latched by SEC, never restarted
            return clock_fault(offset, v);
#else
            return clock_.read(offset); // SEC and MS0 latch, RNGDATA gives up its byte
#endif
        }
        return peek(offset);
    }

    uint8_t Oo2Bridge::peek(uint32_t offset) const
    {
        if (clock_register(offset))
        {
#ifdef EMU_FAULT_HOOKS
            return clock_fault(offset, clock_.peek(offset));
#else
            return clock_.peek(offset);
#endif
        }
        switch (offset)
        {
        case IVBASEL:
            return static_cast<uint8_t>(ivbase_);
        case IVBASEH:
            return static_cast<uint8_t>(ivbase_ >> 8);
        case IRQWHO:
        {
            const uint8_t id = poll_id();
            const uint8_t v = id == IV_SPURIOUS ? static_cast<uint8_t>(IRQWHO_NONE | IV_SPURIOUS) : id;
#ifdef EMU_FAULT_HOOKS
            return static_cast<uint8_t>((v & faults_.irqwho_and) | faults_.irqwho_or);
#else
            return v;
#endif
        }
        case EMUCTL:
            return emuctl_;
        case BOOTCTL:
            return shadow_ ? BOOT_SHADOW : 0;
        case MODE:
            return mode_; // APPLE; SNES reserved, reads 0
        case STATUS:
            return static_cast<uint8_t>(REVISION << 4 | (poweron_ ? STATUS_POWERON : 0) |
                                        (bootsel_ ? STATUS_BOOTSEL : 0));
        case IRQL:
            return static_cast<uint8_t>(poll());
        case IRQH:
            return static_cast<uint8_t>(poll() >> 8);
        case ROMPG0:
        case ROMPG0 + 1:
        case ROMPG0 + 2:
            return slot_page(offset - ROMPG0);
        case ROMCTL:
            return romctl_;
        case ID:
            return ID_V5;
        default:
            return 0xFF; // a free offset, $40-$4F's reserve among them
        }
    }

    void Oo2Bridge::write(uint32_t offset, uint8_t data)
    {
        if (clock_register(offset))
        {
#ifdef EMU_FAULT_HOOKS
            if (offset == TBCTL && faults_.timebase == TimebaseFault::MsfNotClearedBy1)
                data = static_cast<uint8_t>(data & ~BackplaneBridge::TB_MSF);
#endif
            clock_.write(offset, data);
            return;
        }
        switch (offset)
        {
        case IVBASEL:
            ivbase_ = static_cast<uint16_t>((ivbase_ & 0xFF00) | (data & IVBASE_ALIGN));
            break;
        case IVBASEH:
            ivbase_ = static_cast<uint16_t>((ivbase_ & 0x00FF) | data << 8);
            break;
        case EMUCTL:
            emuctl_ = static_cast<uint8_t>(data & (EMU_IOVIEW | EMU_SYSRO | EMU_ABORT));
            break;
        case BOOTCTL:
#ifdef EMU_FAULT_HOOKS
            if (faults_.shadow_stuck)
                break; // SHADOW stuck at 1
#endif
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
        case MODE:
            if ((data & MODE_APPLE) && !apple())
            {
                mode_ |= MODE_APPLE; // the IIe's map from the next cycle, its clock, AMODE
                reset_wanted_ = true; // and the /RESET pulse the switch makes
            }
            break; // a 0 never clears APPLE; SNES's bit 2 is ignored
        default:
            break; // the read-only registers, and the free offsets
        }
    }
} // namespace ooe::emu
