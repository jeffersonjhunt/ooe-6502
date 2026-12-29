/**
 * @file decoder.cpp
 * @brief Address decoder implementation.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "decoder.h"

#include <algorithm>
#include <cassert>
#include <functional>

#include "emu_log.h"

namespace ooe::emu
{
    namespace
    {
        [[maybe_unused]] const char *TAG = "decoder";

        /// A0-A23 for a bus address: the offset, or in the I/O hole the CPU address.
        uint32_t lines(uint32_t where)
        {
            if (space_of(where) != Space::Io)
                return offset_of(where);
            const uint32_t off = offset_of(where);
            return IO_HOLE + (off >= APPLE_IO ? off - APPLE_IO : off);
        }
    } // namespace

    NorthBridge Decoder::default_bridge_{};

    Decoder::Decoder(NorthBridge *bridge)
        : bridge_(bridge ? bridge : &default_bridge_), io_(bridge_->io_space())
    {
        dreq_module_.fill(-1);
    }

    void Decoder::set_bridge(NorthBridge *bridge)
    {
        bridge_ = bridge ? bridge : &default_bridge_;
        io_ = bridge_->io_space();
        queue_ = bridge_->backplane();
    }

    void Decoder::reset()
    {
        irq_changed();
        bridge_->reset();
        if (master_)
            master_->reset();
        reset_cards();
        check_clock(); // a hard reset leaves Apple II mode
    }

    void Decoder::pulse_reset()
    {
        irq_changed();
        bridge_->reset_pulse();
        if (master_)
            master_->reset();
        reset_cards();
        check_clock();
    }

    void Decoder::set_cpu_domains(const ClockDomain &own, const std::optional<ClockDomain> &mode)
    {
        own_ = own;
        mode_ = mode;
        retime_cpu();
    }

    void Decoder::set_cpu_rate(uint32_t hz)
    {
        rate_.reset();
        rate_hz_ = hz;
        if (hz && hz != own_.hz().floor())
        {
            // A whole number of ticks a cycle where the rate is one (the page's speeds), else a crystal of its own.
            const timebase::Rational m = timebase::MASTER_HZ;
            const uint64_t ticks = (m.num + m.den * hz / 2) / (m.den * hz);
            if (ticks && m.num / (m.den * ticks) == hz)
                rate_ = ClockDomain::locked(ticks);
            else
                rate_ = ClockDomain::rational({hz, 1});
        }
        retime_cpu();
    }

    void Decoder::retime_cpu()
    {
        const ClockDomain *d = rate_ ? &*rate_ : &own_;
        std::optional<ClockDomain> fixed;
        if (mode_hz_)
        {
            fixed = mode_ ? mode_ : ClockDomain::rational({mode_hz_, 1});
            if (fixed)
                d = &*fixed;
        }
        const ClockDomain &was = timeline_.domain();
        if (d->kind() == was.kind() && d->hz() == was.hz() && d->ticks_per_cycle() == was.ticks_per_cycle())
            return;
        sync(); // every device up to the anchor, at its old time
        timeline_.retime(*d, now_);
    }

    void Decoder::schedule(size_t i)
    {
        Slot &s = slots_[i];
        if (!s.scheduled)
            return;
        const Tick ev = s.device->next_event();
        if (ev == s.event)
            return;
        s.event = ev;
        if (ev != Device::NO_EVENT)
        {
            events_.emplace_back(ev, i);
            std::push_heap(events_.begin(), events_.end(), std::greater<Event>());
        }
    }

    void Decoder::bring_up(const Device &device)
    {
        for (Slot &s : slots_)
        {
            if (s.device == &device)
            {
                bring(s, now_);
                return;
            }
        }
    }

    void Decoder::reschedule(const Device &device)
    {
        irq_changed();
        for (size_t i = 0; i < slots_.size(); ++i)
        {
            if (slots_[i].device == &device)
            {
                schedule(i);
                return;
            }
        }
    }

    void Decoder::reset_cards()
    {
        for (const Slot &s : slots_) // one per device, however many mappings it has
            s.device->bus_reset();
    }

    void Decoder::idle()
    {
        granting_ = 0;
        // The OO-2's arbiter (grant_external(), decoder_long.cpp): an external master first, outside either CPU's lock.
        const unsigned external =
            external_ && !(status_ & BusCycle::STATUS_MLB) && !other_locked() && external_->bus_request() ? grant_external(true) : 0;
        last_wait_ = external + (master_ ? master_->take_bus(*this) : 0);
        last_stolen_ = last_wait_;
        stolen_cycles_ += last_wait_;
        last_granted_ = granting_;
        last_flags_ = queue_ && !bridge_->internal_shown() ? Route::HIDDEN : 0; // revision 6: on the CPU card only
        ++now_;
    }

    void Decoder::catch_up_device(const Device &device)
    {
        for (size_t i = 0; i < slots_.size(); ++i)
        {
            Slot &s = slots_[i];
            if (s.device != &device)
                continue;
            if (now_)
                bring(s, now_ - 1);
            return;
        }
    }

    uint8_t Decoder::select(NorthBridge::Master master, const Mapping *m) const
    {
        const uint8_t ps = bridge_->memory_select(master);
        if (ps != NO_MODULE)
            return ps;
        return m ? m->module : NO_MODULE;
    }

    const Mapping *Decoder::io_mapping_of(const Device &card) const
    {
        for (const Mapping &m : mappings_)
        {
            if (m.device == &card && space_of(m.first) == Space::Io)
                return &m;
        }
        return nullptr;
    }

    const Mapping *Decoder::dma_cycle(uint32_t where, unsigned &cycles, unsigned card_wait)
    {
        const Mapping *m = find(where);
        // /WAIT is one open-drain line: the cycle lasts until the last of those holding it lets go.
        cycles = 1 + std::max(m ? unsigned{m->wait} : 0u, card_wait);
        now_ += cycles;
        if (m)
            catch_up(*m);
        return m;
    }

    void Decoder::dma_seen(uint32_t where, const Mapping *m, bool is_fly_by, uint8_t module, unsigned cycles,
                           uint8_t data, bool write, bool word, uint8_t data_high)
    {
        if (!dma_observer_)
            return; // nothing watching: no need to work out PS0-PS3
        const uint8_t ps = select(NorthBridge::Master::Dma, m);
        // A fly-by's grant names the card, by the channel's MODULE; a bus with no /MEM shows the memory's
        // module, as before.
        if (!is_fly_by || bridge_->memory_select(NorthBridge::Master::Dma) == NO_MODULE)
            module = ps;
        last_ = Access{lines(where), module, word, space_of(where) == Space::TopRam};
        last_wait_ = cycles - 1; // the CPU's access, after these, sets both again
        BusCycle c;
        c.cycle = now_;
        c.addr = static_cast<uint16_t>(where);
        c.data = data;
        c.write = write;
        c.dma = true;
        c.word = word;
        c.data_high = data_high;
        dma_observer_->on_cycle(c);
    }

    unsigned Decoder::dma_idle()
    {
        ++granting_;
        ++now_;
        return 1;
    }

    unsigned Decoder::dma_poll()
    {
        ++granting_; // like the takeover: no observer sees it, and the card lights it as the CPU's
        ++now_;
        catch_up_dreq();
        return 1;
    }

    void Decoder::catch_up_dreq()
    {
        for (const size_t i : dreq_wired_)
            catch_up(mappings_[i]);
    }

    bool Decoder::dreq()
    {
        for (const size_t i : dreq_wired_) // one open-drain line: the first card pulling it is enough
        {
            const Mapping &m = mappings_[i];
            catch_up(m);
            if (m.device->drq())
                return true;
        }
        return false;
    }

    bool Decoder::dreq_from(uint8_t module) const
    {
        const Mapping *m = dreq_card(module);
        return m && m->device->drq();
    }

    const Mapping *Decoder::dreq_card(uint8_t module) const
    {
        if (module >= MODULE_IDS || dreq_module_[module] < 0)
            return nullptr;
        return &mappings_[static_cast<size_t>(dreq_module_[module])];
    }

    unsigned Decoder::dma_read(uint32_t physical, uint8_t &data)
    {
        unsigned cycles = 0;
        const uint32_t where = memory(physical);
        const Mapping *m = dma_cycle(where, cycles);
        data = m ? m->device->read(device_offset(*m, where)) : UNMAPPED_READ;
        accessed(m);
        dma_seen(where, m, false, NO_MODULE, cycles, data, false);
        return cycles;
    }

    unsigned Decoder::dma_write(uint32_t physical, uint8_t data)
    {
        unsigned cycles = 0;
        const uint32_t where = memory(physical);
        const Mapping *m = dma_cycle(where, cycles);
        if (m)
            m->device->write(device_offset(*m, where), data);
        accessed(m);
        dma_seen(where, m, false, NO_MODULE, cycles, data, true);
        return cycles;
    }

    unsigned Decoder::dma_fly_by(uint32_t physical, Device &card, bool to_memory, bool tc)
    {
        const Mapping *cm = io_mapping_of(card); // the card's I/O block: its /WAIT and its module
        return fly_by(physical, card, cm ? cm->wait : 0u, cm ? cm->module : NO_MODULE, to_memory, tc);
    }

    unsigned Decoder::dma_fly_by(uint32_t physical, const Mapping &card, uint8_t module, bool to_memory, bool tc)
    {
        return fly_by(physical, *card.device, card.wait, module, to_memory, tc);
    }

    unsigned Decoder::fly_by(uint32_t physical, Device &card, unsigned card_wait, uint8_t module, bool to_memory,
                             bool tc)
    {
        unsigned cycles = 0;
        const uint32_t where = memory(physical);
        const Mapping *m = dma_cycle(where, cycles, card_wait);
        catch_up_device(card);
        const uint32_t off = m ? device_offset(*m, where) : 0;
        uint8_t v = UNMAPPED_READ;
        if (to_memory)
        {
            v = card.dack_read(tc);
            if (m)
                m->device->write(off, v);
        }
        else
        {
            if (m)
                v = m->device->read(off);
            card.dack_write(v, tc);
        }
        accessed(m);
        reschedule(card);
        dma_seen(where, m, true, module, cycles, v, to_memory);
        return cycles;
    }

    uint16_t Decoder::read_word(const Mapping &m, uint32_t where)
    {
        const uint8_t even = m.device->read(device_offset(m, where));
        // One chip select: the even address's mapping answers both lanes; past its end D8-D15 float.
        const uint8_t odd = where + 1 <= m.last ? m.device->read(device_offset(m, where + 1)) : UNMAPPED_READ;
        return static_cast<uint16_t>(odd << 8 | even);
    }

    void Decoder::write_word(const Mapping &m, uint32_t where, uint16_t data)
    {
        m.device->write(device_offset(m, where), static_cast<uint8_t>(data));
        if (where + 1 <= m.last)
            m.device->write(device_offset(m, where + 1), static_cast<uint8_t>(data >> 8));
    }

    unsigned Decoder::dma_read_word(uint32_t physical, uint16_t &data)
    {
        assert(!(physical & 1)); // a word cycle is at an even address: the controller sees to it
        unsigned cycles = 0;
        const uint32_t where = memory(physical);
        const Mapping *m = dma_cycle(where, cycles);
        data = m ? read_word(*m, where) : UNMAPPED_WORD;
        accessed(m);
        dma_seen(where, m, false, NO_MODULE, cycles, static_cast<uint8_t>(data), false, true,
                 static_cast<uint8_t>(data >> 8));
        return cycles;
    }

    unsigned Decoder::dma_write_word(uint32_t physical, uint16_t data)
    {
        assert(!(physical & 1));
        unsigned cycles = 0;
        const uint32_t where = memory(physical);
        const Mapping *m = dma_cycle(where, cycles);
        if (m)
            write_word(*m, where, data);
        accessed(m);
        dma_seen(where, m, false, NO_MODULE, cycles, static_cast<uint8_t>(data), true, true,
                 static_cast<uint8_t>(data >> 8));
        return cycles;
    }

    unsigned Decoder::dma_fly_by_word(uint32_t physical, Device &card, bool to_memory, bool tc)
    {
        const Mapping *cm = io_mapping_of(card);
        return word_fly_by(physical, card, cm ? cm->wait : 0u, cm ? cm->module : NO_MODULE, to_memory, tc);
    }

    unsigned Decoder::dma_fly_by_word(uint32_t physical, const Mapping &card, uint8_t module, bool to_memory,
                                      bool tc)
    {
        return word_fly_by(physical, *card.device, card.wait, module, to_memory, tc);
    }

    unsigned Decoder::word_fly_by(uint32_t physical, Device &card, unsigned card_wait, uint8_t module,
                                  bool to_memory, bool tc)
    {
        assert(!(physical & 1));
        unsigned cycles = 0;
        const uint32_t where = memory(physical);
        const Mapping *m = dma_cycle(where, cycles, card_wait); // one cycle, one /WAIT stretch for the word
        catch_up_device(card);
        uint16_t v = UNMAPPED_WORD;
        if (to_memory)
        {
            v = card.dack_read_word(tc);
            if (m)
                write_word(*m, where, v);
        }
        else
        {
            if (m)
                v = read_word(*m, where);
            card.dack_write_word(v, tc);
        }
        accessed(m);
        reschedule(card);
        dma_seen(where, m, true, module, cycles, static_cast<uint8_t>(v), to_memory, true,
                 static_cast<uint8_t>(v >> 8));
        return cycles;
    }

    bool Decoder::map(const Mapping &m)
    {
        if (!m.device || m.first > m.last || !mappable(m.first) || space_of(m.first) != space_of(m.last))
            return false;
        const uint32_t top = bus_address(Space::Memory, TOP_MEGABYTE);
        if (m.topram && space_of(m.first) == Space::Memory && m.last >= top)
        {
            // The RAM card's part under the top megabyte: memory below it as any RAM, and its top part only to
            // /TOPRAM, in Space::TopRam at the same offsets, so the device sees the same offsets either way.
            if (m.first < top)
            {
                Mapping below = m;
                below.last = top - 1;
                add(below);
            }
            Mapping hidden = m;
            hidden.first = bus_address(Space::TopRam, offset_of(m.first));
            hidden.last = bus_address(Space::TopRam, offset_of(m.last));
            add(hidden);
            return true;
        }
        add(m);
        return true;
    }

    void Decoder::add(const Mapping &m)
    {
        for (PageRoute &p : page_routes_)
            p.page = ~0u; // a page may now be another mapping's
        mappings_.push_back(m);
        const uint64_t span = uint64_t{m.last} - m.first + 1;
        mirror_.push_back(m.device->size() && span > m.device->size() ? static_cast<uint32_t>(m.device->size()) : 0);
        size_t slot = 0;
        while (slot < slots_.size() && slots_[slot].device != m.device)
            ++slot;
        if (slot == slots_.size())
        {
            const bool timed = m.device->timed(), scheduled = timed && m.device->scheduled();
            slots_.push_back(Slot{m.device, now_, timed, scheduled, Device::NO_EVENT});
            m.device->attach_time(&timeline_, this);
            if (timed)
                timed_.push_back(slot);
            if (timed && !scheduled)
                every_.push_back(slot);
            if (scheduled && m.device->fed_by_host())
                host_fed_.push_back(slot);
            schedule(slot);
        }
        slot_of_.push_back(slot);
        if (m.irq_wired && std::find(irq_wired_.begin(), irq_wired_.end(), m.device) == irq_wired_.end())
            irq_wired_.push_back(m.device);
        if (m.drq == Dreq::Wired)
        {
            const size_t index = mappings_.size() - 1;
            bool seen = false; // a device mapped twice pulls the one line once
            for (const size_t i : dreq_wired_)
                seen = seen || mappings_[i].device == m.device;
            if (!seen)
                dreq_wired_.push_back(index);
            if (m.module < MODULE_IDS && dreq_module_[m.module] < 0)
                dreq_module_[m.module] = static_cast<int>(index); // the first card wired on a module answers it
        }
    }

    uint32_t Decoder::device_offset(const Mapping &m, uint32_t where) const
    {
        irq_changed(); // every access to a device's registers comes through here
        return peek_offset(m, where);
    }

    uint32_t Decoder::peek_offset(const Mapping &m, uint32_t where) const
    {
        const uint32_t off = where - m.first;
        const uint32_t size = mirror_[static_cast<size_t>(&m - mappings_.data())];
        return size ? off % size : off; // a chip decodes its own low lines only
    }

    const Mapping *Decoder::find(uint32_t where) const
    {
        // The last mapping added that holds `where` wins. A plain pointer walk, not reverse iterators: this runs
        // on every bus access, and unoptimised (the sanitizer build, `dev`) each iterator operation is a call with
        // a frame of its own (ooe-6502#91).
        const Mapping *const first = mappings_.data();
        for (const Mapping *m = first + mappings_.size(); m != first;)
        {
            --m;
            if (where >= m->first && where <= m->last)
                return m;
        }
        return nullptr;
    }

    uint32_t Decoder::physical(uint16_t addr, bool vector_pull) const
    {
        return lines(route(addr, vector_pull).where);
    }

    const Mapping *Decoder::decode(uint16_t addr, bool vector_pull) const
    {
        return find(route(addr, vector_pull).where);
    }

    uint8_t Decoder::module_at(uint16_t addr, bool vector_pull) const
    {
        const Route r = route(addr, vector_pull);
        const Mapping *m = find(r.where);
        if (space_of(r.where) == Space::Memory)
            return select(NorthBridge::Master::Cpu, m);
        return m ? m->module : NO_MODULE;
    }

    size_t Decoder::catch_up(const Mapping &m)
    {
        const size_t i = slot_of_[static_cast<size_t>(&m - mappings_.data())];
        if (now_)
            bring(slots_[i], now_ - 1);
        return i;
    }

    const Mapping *Decoder::access(uint16_t addr, Route &r, bool write)
    {
        granting_ = 0;
        const unsigned stolen = master_ ? master_->take_bus(*this) : 0; // RDY: the master goes first
        last_granted_ = granting_;
        if (vector_pull_ && !write)
        {
            irq_changed(); // the bridge's acknowledge
            bridge_->vector_fetch(addr, last_cpu_write_);
        } // VPB: the bridge sees the fetch before it routes it
        r = route(addr, vector_pull_, write);
        const Mapping *m = find(r.where);
        const unsigned waits = m ? m->wait : 0u; // /WAIT, which the north bridge turns into RDY
        now_ += 1 + waits; // the access completes on the last held cycle
        last_wait_ = stolen + waits;
        last_stolen_ = stolen;
        stolen_cycles_ += stolen;
        last_ = Access{lines(r.where),
                       space_of(r.where) == Space::Memory ? select(NorthBridge::Master::Cpu, m)
                       : m                                ? m->module
                                                          : NO_MODULE};
        return m;
    }

    uint8_t Decoder::read(uint16_t addr)
    {
        Route r;
        const Mapping *m = access(addr, r, false);
        if (!m)
        {
            EMU_LOGV(TAG, "%04X -> unmapped", addr);
            return UNMAPPED_READ;
        }
        const size_t slot = catch_up(*m);
        const uint8_t v = m->device->read(device_offset(*m, r.where));
        if (slots_[slot].scheduled)
            schedule(slot);
        EMU_LOGV(TAG, "%04X -> %02X", addr, v);
        return v;
    }

    void Decoder::write(uint16_t addr, uint8_t data)
    {
        last_cpu_write_ = data; // the CPU's own (a bus master's cycles go through dma_*())
        Route r;
        const Mapping *m = access(addr, r, true);
        EMU_LOGV(TAG, "%04X <- %02X%s", addr, data, !m ? " (unmapped)" : r.writable ? "" : " (read-only)");
        if (!m || !r.writable)
            return;
        const size_t slot = catch_up(*m);
        m->device->write(device_offset(*m, r.where), data);
        if (slots_[slot].scheduled)
        {
            schedule(slot);
            check_clock(); // a write to the bridge may change its mode, and the CPU's clock with it
        }
    }

    void Decoder::poke(uint16_t addr, uint8_t data)
    {
        irq_changed();
        const Route r = route(addr, false, true);
        if (const Mapping *m = find(r.where))
            m->device->poke(device_offset(*m, r.where), data);
    }

    uint8_t Decoder::peek_physical(uint32_t physical) const
    {
        const uint32_t where = memory(physical);
        const Mapping *m = find(where);
        return m ? m->device->peek(peek_offset(*m, where)) : UNMAPPED_READ;
    }

    void Decoder::write_physical(uint32_t physical, uint8_t data)
    {
        const uint32_t where = memory(physical);
        if (const Mapping *m = find(where))
            m->device->write(device_offset(*m, where), data);
    }

    uint8_t Decoder::peek_bus(uint32_t physical) const
    {
        const uint32_t where = bus_address(Space::Memory, physical);
        const Mapping *m = find(where);
        return m ? m->device->peek(peek_offset(*m, where)) : UNMAPPED_READ;
    }

    void Decoder::write_bus(uint32_t physical, uint8_t data)
    {
        const uint32_t where = bus_address(Space::Memory, physical);
        if (const Mapping *m = find(where))
            m->device->write(device_offset(*m, where), data);
    }

    uint8_t Decoder::peek(uint16_t addr) const
    {
        const Route r = route(addr);
        const Mapping *m = find(r.where);
        return m ? m->device->peek(peek_offset(*m, r.where)) : UNMAPPED_READ;
    }

    uint8_t Decoder::peek_io(uint16_t offset) const
    {
        const uint32_t where = bus_address(Space::Io, offset);
        const Mapping *m = find(where);
        return m ? m->device->peek(peek_offset(*m, where)) : UNMAPPED_READ;
    }

    void Decoder::sync()
    {
        check_clock();
        for (const size_t i : timed_)
        {
            bring(slots_[i], now_);
            schedule(i);
        }
    }

    void Decoder::select_cpu(unsigned cpu, uint64_t now)
    {
        cpu %= 2;
        if (cpu != cpu_)
        {
            cpu_status_[cpu_] = status_;
            status_ = cpu_status_[cpu];
            cpu_ = cpu;
            bridge_->set_reader(cpu);
        }
        now_ = now;
    }

    // Inlined in both callers, so irq(), once an instruction on every machine, costs what it did as one function.
    [[gnu::always_inline]] inline void Decoder::catch_up_irq()
    {
        check_clock();
        checked_ = std::max(checked_, now_);
        const Tick t = timeline_.tick_of(now_);
        for (const size_t i : every_)
        {
            // Caught up at every check (no events: the sound card's firmware). The kept lines stay unless its
            // interrupt output changed: its catch-up reaches nothing else a line is made from.
            Slot &s = slots_[i];
            if (s.synced < now_)
            {
                if (!irq_keepable())
                {
                    s.device->advance_to(t);
                    s.synced = now_;
                    continue;
                }
                const bool was = s.device->irq();
                s.device->advance_to(t);
                s.synced = now_;
                if (s.device->irq() != was)
                    irq_changed();
            }
        }
        if (!keep_irq_)
        {
            // (issue 126) Not kept (a host that doesn't say when it has had its turn): the cards the host feeds are
            // caught up at every check, as before they were scheduled, so their host's calls are timed as before.
            for (const size_t i : host_fed_)
                bring(slots_[i], now_, t);
        }
        if (!events_.empty())
        {
            due_.clear();
            while (!events_.empty() && events_.front().first <= t)
            {
                std::pop_heap(events_.begin(), events_.end(), std::greater<Event>());
                const Event e = events_.back();
                events_.pop_back();
                Slot &s = slots_[e.second];
                if (s.event != e.first)
                    continue; // moved since: a later entry stands for it
                s.event = Device::NO_EVENT;
                due_.push_back(e.second);
            }
            for (const size_t i : due_) // each once: an event its catch-up leaves due waits for the next check
            {
                bring(slots_[i], now_, t);
                schedule(i);
            }
        }
    }

    bool Decoder::keep_irq(unsigned cpu, bool line)
    {
        // Kept until something changes it (irq_changed()) or the bridge's time does (irq_steady_until()).
        irq_line_[cpu] = line;
        irq_until_[cpu] = queue_ ? bridge_->irq_steady_until(cpu, now_) : UINT64_MAX;
        irq_kept_[cpu] = irq_keepable();
        return line;
    }

    void Decoder::bring_host_fed()
    {
        for (const size_t i : host_fed_)
        {
            bring(slots_[i], checked_);
            schedule(i);
        }
    }

    void Decoder::host_changed()
    {
        irq_changed();
        for (size_t i = 0; i < slots_.size(); ++i)
            schedule(i);
    }

    void Decoder::irq_both(bool &cpu0, bool &cpu1)
    {
        catch_up_irq();
        if (irq_kept_[0] && irq_kept_[1] && now_ < irq_until_[0] && now_ < irq_until_[1])
        {
            cpu0 = irq_line_[0];
            cpu1 = irq_line_[1];
            return;
        }
        if (queue_)
            bridge_->cpu_irqs(now_, cpu0, cpu1);
        else
        {
            cpu0 = false;
            cpu1 = false;
            for (const Device *d : irq_wired_)
                cpu0 = cpu0 || d->irq();
        }
        keep_irq(0, cpu0);
        keep_irq(1, cpu1);
    }

    bool Decoder::irq(unsigned cpu)
    {
        catch_up_irq();
        cpu %= 2;
        if (irq_kept_[cpu] && now_ < irq_until_[cpu])
            return irq_line_[cpu];
        if (queue_) // the OO-2's revision 6: the bridge routes the cards' interrupts, and holds them
            return keep_irq(cpu, bridge_->cpu_irq(cpu, now_));
        if (cpu != 0)
            return keep_irq(cpu, false); // the wires are CPU 0's
        for (const Device *d : irq_wired_)
        {
            if (d->irq())
                return keep_irq(cpu, true);
        }
        return keep_irq(cpu, false);
    }
} // namespace ooe::emu
