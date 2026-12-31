/**
 * @file decoder_long.cpp
 * @brief The Decoder's 24-bit accesses, a 65816's (Bus::read_long(), read_cycle()).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Every bank, bank 0 included, goes through NorthBridge::route_long() with the CPU's pins, and takes the bridge's
 * built-in wait states with the card's /WAIT; a read the bridge answers itself (Route::driven), and a write it
 * drops with ABORTB (Route::abort). A file of their own so that decoder.cpp, the 6502's hot path, is
 * compiled as it was. A bus master's routed cycles (DMA revision 4's spaces, NorthBridge::master_route()) and
 * /TOPRAM's reach for tools are here too, for the same reason: the OO-1's DMA cycles stay decoder.cpp's. So is the
 * OO-2's external grant (grant_external()), which only a 65816's cycles make, and DMA revision 5's turn
 * (BusMaster::share_bus()) and slots (slot_read() and the rest), which only the dual-816 card's 65816 has.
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

    Access Decoder::lines_long(uint32_t addr, const Route &r, const Mapping *m, bool write) const
    {
        const Space space = space_of(r.where);
        if (r.driven()) // the bridge's own answer (the interrupt poll): its ID on PS0-PS3
            return Access{addr & (PHYSICAL_SPACE - 1), bridge_->memory_select(NorthBridge::Master::Cpu)};
        if (space == Space::Memory)
            return Access{offset_of(r.where), select(NorthBridge::Master::Cpu, m)};
        if (space == Space::Io && io_.block == 0x80) // the OO-1's hole: its lines, as decoder.cpp's
            return Access{hole_lines(r.where), m ? m->module : NO_MODULE};
        if (space == Space::Io && offset_of(r.where) >= io_.size) // past the blocks: Apple IIe mode's $C000 page
        {
            const auto [physical, module] = bridge_->page_lines(offset_of(r.where) - io_.size, write);
            return Access{physical, module};
        }
        if (space == Space::Io) // the OO-2's: A0-A23 the CPU's, PS0-PS3 A12-A15
            return Access{io_.base + offset_of(r.where), static_cast<uint8_t>(offset_of(r.where) / io_.block)};
        // the CPU card's flash, or nothing: the backplane idles with the CPU's address on it
        return Access{addr & (PHYSICAL_SPACE - 1), IDLE_MODULE};
    }

    bool Decoder::memory_write_long(uint32_t addr, uint8_t status) const
    {
        const Route r = bridge_->route_long(addr, status, false, true);
        if (r.driven() || (r.flags & Route::BP_APERTURE))
            return false;
        const Space space = space_of(r.where);
        return (space == Space::Memory || space == Space::TopRam) && find(r.where) != nullptr;
    }

    uint32_t Decoder::memory_where_long(uint32_t addr, uint8_t status, bool write) const
    {
        const Route r = bridge_->route_long(addr, status, false, write);
        if (r.driven() || (r.flags & Route::BP_APERTURE))
            return NOT_MEMORY;
        const Space space = space_of(r.where);
        if ((space == Space::Memory || space == Space::TopRam) && find(r.where) != nullptr)
            return r.where;
        return NOT_MEMORY;
    }

    Access Decoder::lines_long(uint32_t addr) const
    {
        const Route r = bridge_->route_long(addr, status_, false, false);
        return lines_long(addr, r, find(r.where));
    }

    bool Decoder::page_whole(const Mapping *m, uint32_t base) const
    {
        if (!m || m->first > base || m->last < base + 0xFF)
            return false;
        const Mapping *const end = mappings_.data() + mappings_.size();
        for (const Mapping *later = m + 1; later != end; ++later)
            if (later->first <= base + 0xFF && later->last >= base)
                return false;
        return true;
    }

    const Decoder::PageRoute *Decoder::route_page(uint32_t addr, bool write, Route &r, const Mapping *&m)
    {
        if (vector_pull_ || !bridge_->route_cacheable())
        {
            r = bridge_->route_long(addr, status_, vector_pull_, write);
            m = r.driven() ? nullptr : find(r.where);
            return nullptr;
        }
        const uint32_t page = (addr >> 8) & 0xFFFF;
        const uint8_t low = static_cast<uint8_t>(addr);
        PageRoute &p = page_routes_[((cpu_ & 1u) * 2 + (write ? 1u : 0u)) * PAGE_ROUTES + (page & (PAGE_ROUTES - 1))];
        if (p.page == page && p.generation == bridge_->route_generation())
        {
            r = p.route;
            r.where += low;
            m = p.mapping;
            return &p;
        }
        r = bridge_->route_long(addr, status_, false, write);
        m = r.driven() ? nullptr : find(r.where);
        // Kept only where every byte of the page goes the same way: memory or flash, one mapping over all of it.
        const Space space = space_of(r.where);
        const uint32_t base = r.where - low;
        if (!r.driven() && (space == Space::Memory || space == Space::Rom) && page_whole(m, base))
        {
            p.page = page;
            p.generation = bridge_->route_generation();
            p.mapping = m;
            p.route = r;
            p.route.where = base;
            const Access a = lines_long(addr & ~0xFFu, p.route, m, write);
            p.memory = space == Space::Memory;
            p.lines = p.memory ? a.physical : 0;
            p.module = a.module;
            // Plain RAM, untimed and with nothing scheduled, the page's bytes one run of the device's own.
            p.bytes = nullptr;
            const Slot &s = slots_[slot_of_[static_cast<size_t>(m - mappings_.data())]];
            if (uint8_t *const d = m->device->direct(); d && !s.timed && !s.scheduled)
            {
                const uint32_t first = device_offset(*m, base);
                if (device_offset(*m, base + 0xFF) == first + 0xFF && first + 0xFFu < m->device->size())
                    p.bytes = d + first;
            }
        }
        return nullptr;
    }

    const Mapping *Decoder::access_long(uint32_t addr, Route &r, bool write)
    {
        granting_ = 0;
        unsigned stolen = 0;
        // The arbiter: an external master asking by RDY first, outside either CPU's lock; then the DMA controller.
        if (external_ && !(status_ & BusCycle::STATUS_MLB) && !other_locked() && external_->bus_request())
            stolen = grant_external(true);
        if (master_ && !alongside_)
            stolen += master_->take_bus(*this);
        last_granted_ = granting_;
        if (vector_pull_ && !write && (addr & 0xFF0000) == 0)
        {
            irq_changed(); // the bridge's acknowledge
            bridge_->vector_fetch_long(addr, status_, last_cpu_write_); // as access() does, with the pins
        }
        const Mapping *m = nullptr;
        const PageRoute *const page = route_page(addr, write, r, m);
        last_page_ = page;
        // DMA revision 5: offered the routed cycle; it runs a burst under way to its end, and the queue below makes
        // the CPU wait for it.
        if (alongside_)
        {
            const unsigned held = master_->share_bus(*this, r, m);
            now_ += held; // RDY low for them
            stolen += held;
        }
        const unsigned card_wait = m ? m->wait : 0u;
        // The bridge's own, then a card's /WAIT; on revision 6 a backplane cycle's go through its queue.
        unsigned waits = queue_ && (r.flags & Route::QUEUED) ? queued_waits(r, card_wait, write)
                                                             : r.wait + card_wait;
        if (r.flags & Route::RDY) [[unlikely]] // the bridge's RDY hold: revision 7's unit, its operation running
            waits += bridge_->rdy_wait(now_, cpu_);
        last_flags_ = r.flags;
        now_ += 1 + waits;
        last_wait_ = stolen + waits;
        last_stolen_ = stolen;
        stolen_cycles_ += stolen;
        last_ = page ? Access{page->memory ? page->lines + (addr & 0xFFu) : addr & (PHYSICAL_SPACE - 1), page->module}
                     : lines_long(addr, r, m, write);
        return m;
    }

    unsigned Decoder::queued_waits(const Route &r, unsigned card_wait, bool write)
    {
        const unsigned cpu = cpu_; // the CPU making the cycle: 0, or CPU 1 (select_cpu())
        const uint64_t n = now_;
        unsigned w = 0;
        if (r.flags & Route::POLL) // the live poll: no cycle of its own, but what is queued and a poll due first
            w += queue_->poll_wait(n, cpu);
        const unsigned cost = 1u + r.wait + card_wait; // the card's cycle, as the backplane carries it
        if (r.flags & Route::BP_IO)
        {
            // /IRQ low during the access, before it can clear a card: a card pulling it, or a poll still due (on the
            // board the write that clears a card may not have reached it, so /IRQ is low there still).
            const bool low = bridge_->backplane_irq() || queue_->held(cpu, n);
            w += write ? queue_->io_write(n + w, cost, cpu, low) : queue_->io_read(n + w, cost, cpu, low);
        }
        else if (r.flags & Route::BP_APERTURE)
            w += write ? queue_->aperture_write(n + w, offset_of(r.where), cost, cpu)
                       : queue_->aperture_read(n + w, cost);
        else
            w += r.wait + card_wait; // the CPU card's own: RAM, flash, the bridge's answer
        if (r.flags & Route::COPY) // MONSEL's copy, after the cycle: the CPU's next waits for it
            w += queue_->copy(n, 1u + w, cpu);
        return w;
    }

    uint8_t Decoder::read_long(uint32_t addr)
    {
        Route r;
        const Mapping *m = access_long(addr, r, false);
        if (r.driven())
            return r.data;
        if (!m)
            return UNMAPPED_READ;
        if (last_page_ && last_page_->bytes)
            return last_page_->bytes[addr & 0xFFu]; // plain RAM, in place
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
        if (last_page_ && last_page_->bytes)
        {
            last_page_->bytes[addr & 0xFFu] = data; // plain RAM, in place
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

    unsigned Decoder::grant_external(bool timed)
    {
        if (!external_ || external_held_)
            return 0;
        irq_changed(); // the external master's cycles, and its card's state
        const uint64_t start = now_;
        if (queue_ && timed && queue_->free_at() > now_)
            now_ = queue_->free_at(); // revision 6: the queue drains before the grant (hw/design.md, proposed S1)
        external_held_ = true;
        external_timed_ = timed;
        ++external_grants_;
        const uint8_t self = bridge_->memory_select(NorthBridge::Master::External);
        const uint8_t id = self == NO_MODULE ? IDLE_MODULE : self; // PS0-PS3 0xE on the OO-2
        external_seen(BusCycle::MASTER_GRANT, 0, id, 1, UNMAPPED_READ, false); // /MEM high, /DMA and /IACK low
        external_seen(BusCycle::MASTER_TAKE, 0, id, 1, UNMAPPED_READ, false);  // BE low: /MEM and /OE high
        external_->use_bus(*this);
        external_seen(BusCycle::MASTER_IDLE, 0, IDLE_MODULE, 1, UNMAPPED_READ, false); // everything inactive
        external_held_ = false; // BE, then RDY, let go
        external_timed_ = true;
        if (queue_)
            queue_->busy_until(now_); // its cycles were the backplane's
        const unsigned cycles = static_cast<unsigned>(now_ - start);
        granting_ += cycles; // the CPU's held cycles, which the DMA observer never saw
        return cycles;
    }

    uint8_t Decoder::external_cycle(uint32_t physical, bool topram, bool write, uint8_t data)
    {
        physical &= PHYSICAL_SPACE - 1;
        const Route r = bridge_->external_route(physical, topram, write);
        const Mapping *m = find(r.where);
        const unsigned cycles = 1u + r.wait + (m ? unsigned{m->wait} : 0u);
        if (external_timed_)
            now_ += cycles;
        if (m)
            catch_up(*m);
        uint8_t v = data;
        if (write)
        {
            if (m && r.writable)
                m->device->write(device_offset(*m, r.where), data);
        }
        else
            v = m ? m->device->read(device_offset(*m, r.where)) : UNMAPPED_READ;
        accessed(m);
        // PS0-PS3: an I/O cycle's from A12-A15 (/MEM high), whoever answers; any other is a memory cycle, the
        // master's own ID on them.
        uint8_t module = bridge_->memory_select(NorthBridge::Master::External);
        if (!(topram && physical >= TOP_MEGABYTE) && io_.block != 0x80 && physical >= io_.base &&
            physical - io_.base < io_.size)
            module = static_cast<uint8_t>((physical - io_.base) / io_.block);
        else if (module == NO_MODULE)
            module = m ? m->module : NO_MODULE; // a bus with no /MEM: the mapping's
        external_seen(BusCycle::MASTER_ACCESS, physical, module, 0, v, write,
                      topram && physical >= TOP_MEGABYTE);
        return v;
    }

    void Decoder::external_seen(uint8_t kind, uint32_t physical, uint8_t module, unsigned cycles, uint8_t data,
                                bool write, bool topram)
    {
        if (external_timed_)
            now_ += cycles;
        last_ = Access{physical, module, false, topram}; // what the Console card's CPLD sees, watched or not (R140-1)
        if (!grant_observer_)
            return;
        BusCycle c;
        c.cycle = now_;
        c.addr = static_cast<uint16_t>(physical);
        c.bank = static_cast<uint8_t>(physical >> 16);
        c.data = data;
        c.write = write;
        c.dma = kind != BusCycle::MASTER_GRANT; // BE low from the take on
        c.master = kind;
        grant_observer_->on_cycle(c);
    }

    uint8_t Decoder::peek_physical(uint32_t physical, bool topram) const
    {
        physical &= PHYSICAL_SPACE - 1;
        if (!topram || physical < TOP_MEGABYTE)
            return peek_physical(physical);
        const Mapping *m = find(bus_address(Space::TopRam, physical));
        return m ? m->device->peek(peek_offset(*m, bus_address(Space::TopRam, physical))) : UNMAPPED_READ;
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

    uint8_t Decoder::slot_read(const Route &r)
    {
        const Mapping *m = mapping_of(r);
        return m ? m->device->read(device_offset(*m, r.where)) : UNMAPPED_READ;
    }

    void Decoder::slot_write(const Route &r, uint8_t data)
    {
        const Mapping *m = mapping_of(r);
        if (m && r.writable)
            m->device->write(device_offset(*m, r.where), data);
    }

    uint16_t Decoder::slot_read_word(const Route &r)
    {
        assert(!(r.where & 1));
        const Mapping *m = mapping_of(r);
        return m ? read_word(*m, r.where) : UNMAPPED_WORD;
    }

    void Decoder::slot_write_word(const Route &r, uint16_t data)
    {
        assert(!(r.where & 1));
        const Mapping *m = mapping_of(r);
        if (m && r.writable)
            write_word(*m, r.where, data);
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
        return m ? m->device->peek(peek_offset(*m, r.where)) : UNMAPPED_READ;
    }
} // namespace ooe::emu
