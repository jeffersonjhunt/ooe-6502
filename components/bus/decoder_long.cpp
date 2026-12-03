/**
 * @file decoder_long.cpp
 * @brief The Decoder's 24-bit accesses, a 65816's (Bus::read_long(), read_cycle()).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Every bank, bank 0 included, goes through NorthBridge::route_long() with the CPU's pins, and takes the bridge's
 * built-in wait states with the card's /WAIT; a read the bridge answers itself (Route::driven), and a write it
 * drops with ABORTB (Route::abort). A file of their own so that decoder.cpp, the 6502's hot path, is
 * compiled as it was. A bus master's routed cycles (DMA revision 4's spaces, NorthBridge::master_route()) and
 * /TOPRAM's reach for tools are here too, for the same reason: the OO-1's DMA cycles stay decoder.cpp's.
 */

#include "decoder.h"

#include <algorithm>
#include <cassert>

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

    Access Decoder::lines_long(uint32_t addr, const Route &r, const Mapping *m) const
    {
        const Space space = space_of(r.where);
        if (r.driven()) // the bridge's own answer (the interrupt poll): its ID on PS0-PS3
            return Access{addr & (PHYSICAL_SPACE - 1), bridge_->memory_select(NorthBridge::Master::Cpu)};
        if (space == Space::Memory)
            return Access{offset_of(r.where), select(NorthBridge::Master::Cpu, m)};
        if (space == Space::Io && io_.block == 0x80) // the OO-1's hole: its lines, as decoder.cpp's
            return Access{hole_lines(r.where), m ? m->module : NO_MODULE};
        if (space == Space::Io) // the OO-2's: A0-A23 the CPU's, PS0-PS3 A12-A15
            return Access{io_.base + offset_of(r.where), static_cast<uint8_t>(offset_of(r.where) / io_.block)};
        // the CPU card's flash, or nothing: the backplane idles with the CPU's address on it
        return Access{addr & (PHYSICAL_SPACE - 1), IDLE_MODULE};
    }

    Access Decoder::lines_long(uint32_t addr) const
    {
        const Route r = bridge_->route_long(addr, status_, false, false);
        return lines_long(addr, r, find(r.where));
    }

    const Mapping *Decoder::access_long(uint32_t addr, Route &r, bool write)
    {
        granting_ = 0;
        const unsigned stolen = master_ ? master_->take_bus(*this) : 0;
        last_granted_ = granting_;
        if (vector_pull_ && !write && (addr & 0xFF0000) == 0)
            bridge_->vector_fetch_long(addr, status_, last_cpu_write_); // as access() does, with the pins
        r = bridge_->route_long(addr, status_, vector_pull_, write);
        const Mapping *m = r.driven() ? nullptr : find(r.where);
        const unsigned waits = r.wait + (m ? m->wait : 0u); // the bridge's own, then a card's /WAIT
        now_ += 1 + waits;
        last_wait_ = stolen + waits;
        last_stolen_ = stolen;
        last_ = lines_long(addr, r, m);
        return m;
    }

    uint8_t Decoder::read_long(uint32_t addr)
    {
        Route r;
        const Mapping *m = access_long(addr, r, false);
        if (r.driven())
            return r.data;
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
        {
            abort_ = abort_ || r.abort(); // a write the bridge drops and answers with ABORTB
            return;
        }
        const size_t slot = catch_up(*m);
        m->device->write(device_offset(*m, r.where), data);
        if (slots_[slot].scheduled)
        {
            schedule(slot);
            check_clock();
        }
    }

    uint8_t Decoder::peek_physical(uint32_t physical, bool topram) const
    {
        physical &= PHYSICAL_SPACE - 1;
        if (!topram || physical < TOP_MEGABYTE)
            return peek_physical(physical);
        const Mapping *m = find(bus_address(Space::TopRam, physical));
        return m ? m->device->peek(device_offset(*m, bus_address(Space::TopRam, physical))) : UNMAPPED_READ;
    }

    void Decoder::write_physical(uint32_t physical, uint8_t data, bool topram)
    {
        physical &= PHYSICAL_SPACE - 1;
        if (!topram || physical < TOP_MEGABYTE)
        {
            write_physical(physical, data);
            return;
        }
        const uint32_t where = bus_address(Space::TopRam, physical);
        if (const Mapping *m = find(where))
            m->device->write(device_offset(*m, where), data);
    }

    const Mapping *Decoder::dma_cycle(const Route &r, unsigned &cycles, unsigned card_wait)
    {
        const Mapping *m = find(r.where);
        // The bridge's built-in wait states, then /WAIT (one open-drain line: the longer of those holding it).
        cycles = 1u + r.wait + std::max(m ? unsigned{m->wait} : 0u, card_wait);
        now_ += cycles;
        if (m)
            catch_up(*m);
        return m;
    }

    unsigned Decoder::dma_read(const Route &r, uint8_t &data)
    {
        unsigned cycles = 0;
        const Mapping *m = dma_cycle(r, cycles);
        data = m ? m->device->read(device_offset(*m, r.where)) : UNMAPPED_READ;
        accessed(m);
        dma_seen(r.where, m, false, NO_MODULE, cycles, data, false);
        return cycles;
    }

    unsigned Decoder::dma_write(const Route &r, uint8_t data)
    {
        unsigned cycles = 0;
        const Mapping *m = dma_cycle(r, cycles);
        if (m && r.writable)
            m->device->write(device_offset(*m, r.where), data);
        accessed(m);
        dma_seen(r.where, m, false, NO_MODULE, cycles, data, true);
        return cycles;
    }

    unsigned Decoder::dma_read_word(const Route &r, uint16_t &data)
    {
        assert(!(r.where & 1));
        unsigned cycles = 0;
        const Mapping *m = dma_cycle(r, cycles);
        data = m ? read_word(*m, r.where) : UNMAPPED_WORD;
        accessed(m);
        dma_seen(r.where, m, false, NO_MODULE, cycles, static_cast<uint8_t>(data), false, true,
                 static_cast<uint8_t>(data >> 8));
        return cycles;
    }

    unsigned Decoder::dma_write_word(const Route &r, uint16_t data)
    {
        assert(!(r.where & 1));
        unsigned cycles = 0;
        const Mapping *m = dma_cycle(r, cycles);
        if (m && r.writable)
            write_word(*m, r.where, data);
        accessed(m);
        dma_seen(r.where, m, false, NO_MODULE, cycles, static_cast<uint8_t>(data), true, true,
                 static_cast<uint8_t>(data >> 8));
        return cycles;
    }

    unsigned Decoder::dma_fly_by(const Route &r, const Mapping &card, uint8_t module, bool to_memory, bool tc)
    {
        return routed_fly_by(r, *card.device, card.wait, module, to_memory, tc, false);
    }

    unsigned Decoder::dma_fly_by(const Route &r, Device &card, bool to_memory, bool tc)
    {
        const Mapping *cm = io_mapping_of(card); // the card's I/O block: its /WAIT and its module
        return routed_fly_by(r, card, cm ? cm->wait : 0u, cm ? cm->module : NO_MODULE, to_memory, tc, false);
    }

    unsigned Decoder::dma_fly_by_word(const Route &r, const Mapping &card, uint8_t module, bool to_memory, bool tc)
    {
        return routed_fly_by(r, *card.device, card.wait, module, to_memory, tc, true);
    }

    unsigned Decoder::routed_fly_by(const Route &r, Device &card, unsigned card_wait, uint8_t module, bool to_memory,
                                    bool tc, bool word)
    {
        assert(!word || !(r.where & 1));
        unsigned cycles = 0;
        const Mapping *m = dma_cycle(r, cycles, card_wait); // one cycle, one /WAIT stretch, a byte or a word
        catch_up_device(card);
        uint16_t v = word ? UNMAPPED_WORD : UNMAPPED_READ;
        if (to_memory)
        {
            v = word ? card.dack_read_word(tc) : card.dack_read(tc);
            if (m && r.writable) // a write the route refuses (the flash) is lost on the bus
            {
                if (word)
                    write_word(*m, r.where, v);
                else
                    m->device->write(device_offset(*m, r.where), static_cast<uint8_t>(v));
            }
        }
        else
        {
            if (m)
                v = word ? read_word(*m, r.where) : m->device->read(device_offset(*m, r.where));
            if (word)
                card.dack_write_word(v, tc);
            else
                card.dack_write(static_cast<uint8_t>(v), tc);
        }
        accessed(m);
        reschedule(card);
        dma_seen(r.where, m, true, module, cycles, static_cast<uint8_t>(v), to_memory, word,
                 static_cast<uint8_t>(v >> 8));
        return cycles;
    }

    uint8_t Decoder::peek_long(uint32_t addr) const
    {
        const Route r = bridge_->route_long(addr, status_, false, false);
        const Mapping *m = find(r.where);
        return m ? m->device->peek(device_offset(*m, r.where)) : UNMAPPED_READ;
    }
} // namespace ooe::emu
