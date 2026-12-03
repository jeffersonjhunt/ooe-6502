/**
 * @file decoder_long.cpp
 * @brief The Decoder's 24-bit accesses, a 65816's (Bus::read_long()).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Bank 0 goes through read(), write() and peek(), the 6502's path; another bank through NorthBridge::route_long().
 * A file of their own so that decoder.cpp, the 6502's hot path, is compiled as it was.
 */

#include "decoder.h"

namespace ooe::emu
{
    namespace
    {
        /// A0-A23 for a bus address: the offset, or in the I/O hole the CPU address (decoder.cpp's).
        uint32_t lines(uint32_t where)
        {
            if (space_of(where) != Space::Io)
                return offset_of(where);
            const uint32_t off = offset_of(where);
            return IO_HOLE + (off >= APPLE_IO ? off - APPLE_IO : off);
        }
    } // namespace

    const Mapping *Decoder::access_long(uint32_t addr, Route &r, bool write)
    {
        granting_ = 0;
        const unsigned stolen = master_ ? master_->take_bus(*this) : 0;
        last_granted_ = granting_;
        r = bridge_->route_long(addr, vector_pull_, write);
        const Mapping *m = find(r.where);
        const unsigned waits = m ? m->wait : 0u;
        now_ += 1 + waits;
        last_wait_ = stolen + waits;
        last_stolen_ = stolen;
        last_ = Access{lines(r.where),
                       space_of(r.where) == Space::Memory ? select(NorthBridge::Master::Cpu, m)
                       : m                                ? m->module
                                                          : NO_MODULE};
        return m;
    }

    uint8_t Decoder::read_long(uint32_t addr)
    {
        if ((addr & 0xFF0000) == 0)
            return read(static_cast<uint16_t>(addr));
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
        if ((addr & 0xFF0000) == 0)
        {
            write(static_cast<uint16_t>(addr), data);
            return;
        }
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
        if ((addr & 0xFF0000) == 0)
            return peek(static_cast<uint16_t>(addr));
        const Route r = bridge_->route_long(addr, false, false);
        const Mapping *m = find(r.where);
        return m ? m->device->peek(device_offset(*m, r.where)) : UNMAPPED_READ;
    }
} // namespace ooe::emu
