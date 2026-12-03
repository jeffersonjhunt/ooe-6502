/**
 * @file decoder_long.cpp
 * @brief The Decoder's 24-bit accesses, a 65816's (Bus::read_long(), read_cycle()).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Every bank, bank 0 included, goes through NorthBridge::route_long() with the CPU's pins, and takes the bridge's
 * built-in wait states with the card's /WAIT. A file of their own so that decoder.cpp, the 6502's hot path, is
 * compiled as it was.
 */

#include "decoder.h"

namespace ooe::emu
{
    namespace
    {
        /// A0-A23 for a bus address in the OO-1's I/O hole: the CPU address (decoder.cpp's).
        uint32_t hole_lines(uint32_t where)
        {
            const uint32_t off = offset_of(where);
            return IO_HOLE + (off >= APPLE_IO ? off - APPLE_IO : off);
        }

        constexpr uint8_t IDLE_MODULE = 0xF; ///< PS0-PS3's pull-ups: no card selected (the OO-2's ROM and idle cycles)
    } // namespace

    const Mapping *Decoder::access_long(uint32_t addr, Route &r, bool write)
    {
        granting_ = 0;
        const unsigned stolen = master_ ? master_->take_bus(*this) : 0;
        last_granted_ = granting_;
        if (vector_pull_ && !write && (addr & 0xFF0000) == 0)
            bridge_->vector_fetch(static_cast<uint16_t>(addr), last_cpu_write_); // as access() does
        r = bridge_->route_long(addr, status_, vector_pull_, write);
        const Mapping *m = find(r.where);
        const unsigned waits = r.wait + (m ? m->wait : 0u); // the bridge's own, then a card's /WAIT
        now_ += 1 + waits;
        last_wait_ = stolen + waits;
        last_stolen_ = stolen;
        const Space space = space_of(r.where);
        if (space == Space::Memory)
            last_ = Access{offset_of(r.where), select(NorthBridge::Master::Cpu, m)};
        else if (space == Space::Io && io_.block == 0x80) // the OO-1's hole: its lines, as decoder.cpp's
            last_ = Access{hole_lines(r.where), m ? m->module : NO_MODULE};
        else if (space == Space::Io) // the OO-2's: A0-A23 the CPU's, PS0-PS3 A12-A15
            last_ = Access{io_.base + offset_of(r.where), static_cast<uint8_t>(offset_of(r.where) / io_.block)};
        else // the CPU card's flash, or nothing: the backplane idles with the CPU's address on it
            last_ = Access{addr & (PHYSICAL_SPACE - 1), IDLE_MODULE};
        return m;
    }

    uint8_t Decoder::read_long(uint32_t addr)
    {
        Route r;
        const Mapping *m = access_long(addr, r, false);
        if (!m)
            return UNMAPPED_READ;
        const size_t slot = catch_up(*m);
        const uint8_t v = m->device->read(device_offset(*m, r.where));
        if (slots_[slot].scheduled)
            schedule(slot);
        return v;
    }

    void Decoder::write_long(uint32_t addr, uint8_t data)
    {
        last_cpu_write_ = data;
        Route r;
        const Mapping *m = access_long(addr, r, true);
        if (!m || !r.writable)
            return;
        const size_t slot = catch_up(*m);
        m->device->write(device_offset(*m, r.where), data);
        if (slots_[slot].scheduled)
        {
            schedule(slot);
            check_clock();
        }
    }

    uint8_t Decoder::peek_long(uint32_t addr) const
    {
        const Route r = bridge_->route_long(addr, status_, false, false);
        const Mapping *m = find(r.where);
        return m ? m->device->peek(device_offset(*m, r.where)) : UNMAPPED_READ;
    }
} // namespace ooe::emu
