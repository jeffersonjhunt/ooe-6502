/**
 * @file oo2_bridge.cpp
 * @brief The OO-2's north bridge, revision 5: its decode, the vectored IRQs, Apple IIe mode and its registers; 6's and
 *        7's (the multiplier and divider) additions.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "oo2_bridge.h"

namespace ooe::emu
{
    void Oo2Bridge::reset()
    {
        route_changed(); // the shadow, the flash's pages, MONSEL, the private page, Apple IIe mode
        poweron_ = fresh_; // a bridge is new at power-on (the Session builds the machine again)
        fresh_ = false;
        shadow_ = !bootsel_;
        rompg_ = {1, 2, 3};
        romctl_ = 0;
        ivbase_.fill(IVBASE_RESET);
        vector_.fill(static_cast<uint16_t>(IVBASE_RESET + IV_SPURIOUS * IV_ENTRY));
        reset_rev6();
        mode_ = 0; // a hard reset is the one way out of Apple IIe mode
        reset_wanted_ = false;
        apple_io_.reset();
        clock_.reset(); // the timebase, the RTC and the random source as revision 4's: its first is power-on's
#ifdef EMU_FAULT_HOOKS
        raised_ = NOT_RAISED; // /RESET: a raised IRQ's card lets go
#endif
    }

    void Oo2Bridge::reset_pulse()
    {
        route_changed();
        if (!apple())
        {
            reset(); // native mode's /RESET pulse (Ctrl-Reset): as a hard reset, as before Apple IIe mode
            return;
        }
        // Entering Apple IIe mode, or Ctrl-Reset in it: APPLE survives, the shadow stays off, the rest as a reset.
        shadow_ = false;
        rompg_ = {1, 2, 3};
        romctl_ = 0;
        ivbase_.fill(IVBASE_RESET);
        vector_.fill(static_cast<uint16_t>(IVBASE_RESET + IV_SPURIOUS * IV_ENTRY));
        const uint8_t monsel = monsel_; // MONSEL survives, as APPLE does: Apple IIe mode can't reach it to set it
        reset_rev6();                   // Apple IIe mode holds CPU 1 in reset
        monsel_ = monsel;
        reset_wanted_ = false;
#ifdef EMU_FAULT_HOOKS
        raised_ = NOT_RAISED;
#endif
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

    void Oo2Bridge::reset_rev6()
    {
        cpuctl_ = 0; // CPU 1 held in reset
        seen_ = false;
        start1_ = 0;
        ipi_.fill(false);
        route_ = 0; // every ID to CPU 0, as on revision 5
        lock_.fill(FREE);
        monsel_ = MONSEL_NONE;
        privpg_ = 0; // off
        queue_.reset(); // nothing queued, no hold
        live_ = 0;
        live_at_ = 0;
        md_.fill(MulDiv{}); // revision 7: both copies of the unit at the table's values, nothing running
    }

    void Oo2Bridge::rewire() const
    {
        const std::vector<Mapping> &maps = decoder_->mappings();
        wired_.clear();
        dma_wired_.clear();
        for (const Mapping &m : maps)
        {
            if (!m.irq_wired || m.module >= MODULE_IDS)
                continue;
            wired_.push_back(Wired{m.device, m.module});
            if (m.device != this && m.module == DMA_MODULE)
                dma_wired_.push_back(m.device);
        }
        wired_from_ = maps.size();
    }

    bool Oo2Bridge::dma_line() const
    {
        if (!decoder_)
            return false;
        wire();
        for (const Device *d : dma_wired_)
            if (d->irq())
                return true;
        return false;
    }

    void Oo2Bridge::lines_now(uint16_t &cards, uint16_t &own) const
    {
        cards = own = 0;
        if (!decoder_)
            return;
        wire();
        for (const Wired &w : wired_)
        {
            if (w.device == this)
            {
                if (clock_.tick_irq(reader_))
                    own = static_cast<uint16_t>(own | 1u << MODULE);
            }
            else if (w.device->irq())
            {
                if (w.module == DMA_MODULE)
                    own = static_cast<uint16_t>(own | 1u << DMA_MODULE);
                else
                    cards = static_cast<uint16_t>(cards | 1u << w.module);
            }
        }
#ifdef EMU_FAULT_HOOKS
        if (raised_ < IV_SPURIOUS)
            cards = static_cast<uint16_t>(cards | 1u << raised_); // a raised IRQ is a card's
#endif
    }

    uint16_t Oo2Bridge::live(uint64_t cycle) const
    {
        // Polled again in a free backplane cycle, or by the poll after an I/O access made since the last look.
        const uint64_t poll = queue_.last_poll();
        if (cycle >= queue_.free_at() || (poll > live_at_ && poll <= cycle))
        {
            uint16_t own = 0;
            lines_now(live_, own);
            live_at_ = cycle;
        }
        return live_;
    }

    Route Oo2Bridge::mark(Route r, bool write) const
    {
        // MONSEL names this CPU: its RAM and flash cycles are copied to the backplane, the CPU waiting for each.
        const bool watched = monsel_ == MONSEL_CPU0 + reader_;
        if (apple()) // nothing queued: CPU 0's writes copied in their own cycle, its reads with MONSEL 1
        {
            if (space_of(r.where) == Space::Memory && !write && !watched)
                r.flags |= Route::HIDDEN;
            return r;
        }
        if (r.driven()) // the native IRQ vector: from the live poll, no wait unless a poll is due
        {
            r.wait = 0;
            r.flags |= static_cast<uint8_t>(Route::POLL | (watched ? Route::COPY : Route::HIDDEN));
            return r;
        }
        if (r.where == NOWHERE) // the reserved range: nothing answers, and nothing reaches the backplane
        {
            r.flags |= Route::HIDDEN;
            return r;
        }
        const uint32_t off = offset_of(r.where);
        switch (space_of(r.where))
        {
        case Space::Io:
        {
            const uint32_t module = off / IO_BLOCK;
            if (module == MODULE || module == DMA_MODULE) // the CPU card's own: no wait, never on the backplane
            {
                r.wait = 0;
                r.flags |= Route::HIDDEN;
                const uint32_t reg = off % IO_BLOCK;
                if (module == MODULE && (reg == IRQWHO || reg == IRQL || reg == IRQH))
                    r.flags |= Route::POLL;
                else if (module == MODULE && muldiv() && reg >= MD_BLOCK && reg < MD_END)
                    r.flags |= Route::RDY; // the unit's block: held while the reader's operation runs
            }
            else
            {
                r.flags |= Route::BP_IO;
                if (reader_ == 1 && !write)
                    r.wait = static_cast<uint8_t>(r.wait + CPU1_READ_WAIT); // 4 cycles to CPU 0's 2
            }
            return r;
        }
        case Space::Memory:
            if (off >= TOPMB) // the aperture
            {
                r.flags |= Route::BP_APERTURE;
                if (reader_ == 1 && !write)
                    r.wait = static_cast<uint8_t>(r.wait + CPU1_READ_WAIT);
                return r;
            }
            break;
        default:
            break;
        }
        r.flags |= watched ? Route::COPY : Route::HIDDEN; // the CPU card's RAM and flash
        return r;
    }

    Route Oo2Bridge::route_long(uint32_t cpu_addr, uint8_t status, bool vector_pull, bool write) const
    {
        if (revision_ == REVISION)
            return route_v5(cpu_addr, status, vector_pull, write);
        if (reader_ == 1)
        {
            // CPU 1's reset vector: START1, which the FPGA gives in place of a read (SEEN, vector_fetch_long()).
            const uint32_t a = cpu_addr & (PHYSICAL_SPACE - 1);
            if (vector_pull && !write && !apple() && (a == RESET_VECTOR || a == RESET_VECTOR + 1u))
            {
                Route r{NOWHERE, false, 0};
                r.flags = Route::DRIVEN | Route::HIDDEN;
                r.data = static_cast<uint8_t>(a == RESET_VECTOR ? start1_ : start1_ >> 8);
                return r;
            }
            cpu_addr = cpu1_address(a); // the private page: CPU 1's alone
        }
        return mark(route_v5(cpu_addr, status, vector_pull, write), write);
    }

    Route Oo2Bridge::route_v5(uint32_t cpu_addr, uint8_t status, bool vector_pull, bool write) const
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
                    const uint16_t v = vector_[reader_];
                    r.data = static_cast<uint8_t>(a == IRQ_VECTOR ? v : v >> 8);
                    return r;
                }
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
        const bool native = !(status & BusCycle::STATUS_E);
        const auto a = static_cast<uint16_t>(addr);
        if (dual() && reader_ == 1 && a == RESET_VECTOR)
        {
            cpu1_seen(); // CPU 1 fetched its reset vector: START1, route_long()'s
            return;
        }
        if (native && a == IRQ_VECTOR)
        {
            if (decoder_)
            {
                decoder_->sync(); // the poll cycle: every card as of now
                if (dual()) // the live poll, once the poll that is due has been made
                    (void)live(decoder_->now() + queue_.poll_wait(decoder_->now(), reader_));
            }
            vector_[reader_] = static_cast<uint16_t>(ivbase_[reader_] + poll_id() * IV_ENTRY);
        } // emulation mode's $FFFE is BRK's too: memory's, as stored; the high byte uses this poll
#ifdef EMU_FAULT_HOOKS
        if (a == (native ? IRQ_VECTOR : EMU_IRQ_VECTOR))
            raised_ = NOT_RAISED; // the CPU took it: a raised IRQ lets go, after the poll saw it (or didn't)
#endif
    }

    uint16_t Oo2Bridge::poll() const
    {
        uint16_t v = 0xFFFF; // the weak pull-ups: no card
        if (!decoder_)
            return v;
        if (dual()) // the live poll: the cards as last polled, the CPU card's own as they are
        {
            uint16_t cards = 0, own = 0;
            lines_now(cards, own);
            v = static_cast<uint16_t>(~(live(decoder_->now()) | own | (ipi_[reader_] ? 1u << IPI_MODULE : 0u)));
#ifdef EMU_FAULT_HOOKS
            v = static_cast<uint16_t>(v & ~faults_.poll_low);
#endif
            return v;
        }
        for (const Mapping &m : decoder_->mappings())
            if (m.irq_wired && m.module < MODULE_IDS &&
                (m.device == this ? clock_.tick_irq(reader_) : m.device->irq()))
                v = static_cast<uint16_t>(v & ~(1u << m.module)); // D(ID) pulled low (the bridge's: its tick's)
        if (dual() && ipi_[reader_])
            v = static_cast<uint16_t>(v & ~(1u << IPI_MODULE)); // the reader's own IPI
#ifdef EMU_FAULT_HOOKS
        v = static_cast<uint16_t>(v & ~faults_.poll_low); // a line stuck low
        if (raised_ < IV_SPURIOUS)
            v = static_cast<uint16_t>(v & ~(1u << raised_)); // a raised IRQ's ID; a spurious one's none
#endif
        return v;
    }

    uint8_t Oo2Bridge::poll_id() const
    {
        uint16_t lines = poll();
        if (dual()) // only what is sent to the reader: ROUTE's IDs, its IPI and its tick
            for (uint8_t id = 0; id < IV_SPURIOUS; ++id)
                if (id != IPI_MODULE && id != MODULE && target(id) != reader_) // the IPI and the tick: the reader's
                    lines = static_cast<uint16_t>(lines | 1u << id);
        for (uint8_t id = 0; id < IV_SPURIOUS; ++id) // the lowest ID first
            if (!(lines & (1u << id)))
                return id;
        return IV_SPURIOUS;
    }

    bool Oo2Bridge::cpu_irq(unsigned cpu, uint64_t cycle) const
    {
        cpu %= CPUS;
        if (ipi_[cpu] || clock_.tick_irq(cpu)) // the CPU card's own: never held
            return true;
#ifdef EMU_FAULT_HOOKS
        if (cpu == 0 && raised_ == IV_SPURIOUS)
            return true; // a raised IRQ no card answers
#endif
        if (target(DMA_MODULE) == cpu && dma_line())
            return true;
        if (queue_.held(cpu, cycle)) // a poll due after this CPU's I/O access: the cards held off
            return false;
        const uint16_t seen = live(cycle);
        for (uint8_t id = 1; id < MODULE_IDS; ++id)
            if ((seen >> id & 1u) && target(id) == cpu)
                return true;
        return false;
    }

    uint64_t Oo2Bridge::irq_steady_until(unsigned cpu, uint64_t cycle) const
    {
        // cpu_irq()'s answers that time alone moves: the hold's end, and live()'s look again (the backplane free, a
        // poll's end). Each that is still to come bounds it.
        uint64_t until = UINT64_MAX;
        for (const uint64_t at : {queue_.hold_end(cpu), queue_.free_at(), queue_.last_poll()})
            if (at > cycle && at < until)
                until = at;
        return until;
    }

    void Oo2Bridge::cpu_irqs(uint64_t cycle, bool &cpu0, bool &cpu1) const
    {
        // cpu_irq()'s rule for each CPU, the lines looked at once.
        const bool dma = dma_line();
        bool looked = false;
        uint16_t seen = 0;
        bool *const line[CPUS] = {&cpu0, &cpu1};
        for (unsigned cpu = 0; cpu < CPUS; ++cpu)
        {
            bool &l = *line[cpu];
            l = ipi_[cpu] || clock_.tick_irq(cpu) || (dma && target(DMA_MODULE) == cpu);
#ifdef EMU_FAULT_HOOKS
            l = l || (cpu == 0 && raised_ == IV_SPURIOUS);
#endif
            if (l || queue_.held(cpu, cycle))
                continue;
            if (!looked)
            {
                seen = live(cycle);
                looked = true;
            }
            for (uint8_t id = 1; id < MODULE_IDS && !l; ++id)
                l = (seen >> id & 1u) && target(id) == cpu;
        }
    }

    bool Oo2Bridge::backplane_irq() const
    {
        uint16_t cards = 0, own = 0;
        lines_now(cards, own); // the line itself: the cards pulling it now (the CPU card's own aren't on it)
        return cards != 0;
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
        if (offset >= MD_BLOCK)
            return peek(offset); // revision 7's unit: no read side effects; past 128 bytes nothing else
        if (dual() && offset >= LOCK0 && offset < LOCK0 + LOCKS)
        {
            uint8_t &holder = lock_[offset - LOCK0];
            if (holder != FREE)
                return LOCK_HELD; // by the other CPU, or by the reader: it stays held
            holder = static_cast<uint8_t>(reader_);
            return LOCK_TAKEN;
        }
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
        if (offset >= MD_BLOCK)
            return muldiv() && offset < MD_END ? peek_md(offset) : 0xFF;
        if (clock_register(offset))
        {
#ifdef EMU_FAULT_HOOKS
            return clock_fault(offset, clock_.peek(offset));
#else
            return clock_.peek(offset);
#endif
        }
        if (dual() && offset >= CPUID && offset <= PRIVPGH)
            return peek_rev6(offset);
        switch (offset)
        {
        case IVBASEL:
            return static_cast<uint8_t>(ivbase_[reader_]);
        case IVBASEH:
            return static_cast<uint8_t>(ivbase_[reader_] >> 8);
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
        case BOOTCTL:
            return shadow_ ? BOOT_SHADOW : 0;
        case MODE:
            return mode_; // APPLE; SNES reserved, reads 0
        case STATUS:
            return static_cast<uint8_t>(revision_ << 4 | (poweron_ ? STATUS_POWERON : 0) |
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
            return revision_ == REVISION_7 ? ID_V7 : revision_ == REVISION_6 ? ID_V6 : ID_V5;
        default:
            return 0xFF; // a free offset, $40-$4F's reserve among them
        }
    }

    void Oo2Bridge::write(uint32_t offset, uint8_t data)
    {
        if (offset >= MD_BLOCK) // revision 7's unit: no route changes; on 5 and 6 (and past it) a free offset
        {
            if (muldiv() && offset < MD_END)
                write_md(offset, data);
            return;
        }
        route_changed(); // any register: BOOTCTL, ROMPG, ROMCTL, MODE, MONSEL and PRIVPG among them
        if (clock_register(offset))
        {
#ifdef EMU_FAULT_HOOKS
            if (offset == TBCTL && faults_.timebase == TimebaseFault::MsfNotClearedBy1)
                data = static_cast<uint8_t>(data & ~BackplaneBridge::TB_MSF);
#endif
            clock_.write(offset, data);
            return;
        }
        if (dual() && offset >= CPUID && offset <= PRIVPGH)
        {
            write_rev6(offset, data);
            return;
        }
        uint16_t &ivbase = ivbase_[reader_];
        switch (offset)
        {
        case IVBASEL:
            ivbase = static_cast<uint16_t>((ivbase & 0xFF00) | (data & IVBASE_ALIGN));
            break;
        case IVBASEH:
            ivbase = static_cast<uint16_t>((ivbase & 0x00FF) | data << 8);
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

    uint8_t Oo2Bridge::cpuctl() const
    {
        // With no CPU 1 SEEN stays 0. PARKED: the FPGA stops CPU 1 at its next cycle boundary, which it makes
        // itself, socket or none; so with RUN1 and PARK1 set CPU 1 has stopped.
        const bool parked = (cpuctl_ & (CPU_RUN1 | CPU_PARK1)) == (CPU_RUN1 | CPU_PARK1);
        return static_cast<uint8_t>(cpuctl_ | (seen_ ? CPU_SEEN : 0) | (parked ? CPU_PARKED : 0));
    }

    uint8_t Oo2Bridge::peek_rev6(uint32_t offset) const
    {
        switch (offset)
        {
        case CPUID:
            return static_cast<uint8_t>(reader_);
        case CPUCTL:
            return cpuctl();
        case START1L:
            return static_cast<uint8_t>(start1_);
        case START1H:
            return static_cast<uint8_t>(start1_ >> 8);
        case IPI:
            return ipi_[reader_] ? 0x01 : 0x00; // bit 0 the reader's own
        case ROUTEL:
            return static_cast<uint8_t>(route_);
        case ROUTEH:
            return static_cast<uint8_t>(route_ >> 8);
        case LOCK0:
        case LOCK0 + 1:
        case LOCK0 + 2:
        case LOCK0 + 3:
            return lock_[offset - LOCK0] == FREE ? LOCK_TAKEN : LOCK_HELD; // what a read would say, untaken
        case MEMMODEL:
            return MEMMODEL_COHERENT;
        case MONSEL:
            return monsel_;
        case PRIVPGL:
            return static_cast<uint8_t>(privpg_);
        case PRIVPGH:
            return static_cast<uint8_t>(privpg_ >> 8);
        default:
            return 0xFF; // IPIACK: write only
        }
    }

    void Oo2Bridge::write_rev6(uint32_t offset, uint8_t data)
    {
        switch (offset)
        {
        case CPUCTL:
        {
            const uint8_t was = cpuctl_;
            cpuctl_ = static_cast<uint8_t>(data & (CPU_RUN1 | CPU_PARK1));
            if ((cpuctl_ ^ was) & CPU_RUN1)
                seen_ = false; // set: not yet fetched; cleared: CPU 1 in reset
            if (!(cpuctl_ & CPU_RUN1))
                for (uint8_t &holder : lock_)
                    if (holder == 1)
                        holder = FREE; // CPU 1 stopped: its locks freed
            break;
        }
        case START1L:
            start1_ = static_cast<uint16_t>((start1_ & 0xFF00) | data);
            break;
        case START1H:
            start1_ = static_cast<uint16_t>((start1_ & 0x00FF) | data << 8);
            break;
        case IPI:
            for (unsigned n = 0; n < CPUS; ++n)
                if (data >> n & 1)
                    ipi_[n] = true; // pending until that CPU writes IPIACK
            break;
        case IPIACK:
            ipi_[reader_] = false;
            break;
        case ROUTEL:
            route_ = static_cast<uint16_t>((route_ & 0xFF00) | data);
            break;
        case ROUTEH:
            route_ = static_cast<uint16_t>((route_ & 0x00FF) | data << 8);
            break;
        case LOCK0:
        case LOCK0 + 1:
        case LOCK0 + 2:
        case LOCK0 + 3:
            lock_[offset - LOCK0] = FREE; // any write, by either CPU
            break;
        case MONSEL:
            monsel_ = static_cast<uint8_t>(data & MONSEL_BITS);
            break;
        case PRIVPGL:
            privpg_ = static_cast<uint16_t>((privpg_ & 0xFF00) | data);
            break;
        case PRIVPGH:
            privpg_ = static_cast<uint16_t>((privpg_ & 0x00FF) | data << 8);
            break;
        default:
            break; // CPUID, MEMMODEL: read only
        }
    }

    uint8_t Oo2Bridge::peek_md(uint32_t offset) const
    {
        const MulDiv &md = md_[reader_];
        if (offset < MDB)
            return md.a[offset - MDA];
        if (offset < MDB + MDB_BYTES)
            return md.b[offset - MDB];
        if (offset >= MDP && offset < MDP + MDP_BYTES)
            return md.result[offset - MDP];
        if (offset == MDCTL)
            return md.ctl;
        if (offset == MDST)
            return md.st;
        return 0xFF; // $118-$11F free, $132-$17F reserved
    }

    void Oo2Bridge::write_md(uint32_t offset, uint8_t data)
    {
        MulDiv &md = md_[reader_];
        if (offset < MDB)
            md.a[offset - MDA] = data;
        else if (offset < MDB + MDB_BYTES)
        {
            md.b[offset - MDB] = data;
            const unsigned bytes = 2u << (md.ctl & MD_WIDTH); // N / 8: 2, 4 or 8
            if (offset == MDB + bytes - 1)
                start_md(); // B's high byte at the width: the last operand's last byte
        }
        else if (offset == MDCTL)
        {
            const uint8_t width = (data & MD_WIDTH) == MD_WIDTH ? static_cast<uint8_t>(md.ctl & MD_WIDTH)
                                                                : static_cast<uint8_t>(data & MD_WIDTH);
            md.ctl = static_cast<uint8_t>((data & MD_DIV) | width); // 3 reserved: the width as it was
        }
        // The results and MDST are read only; the free and reserved bytes drop writes.
    }

    void Oo2Bridge::start_md()
    {
        __extension__ typedef unsigned __int128 U128; // the operands' and the product's width (-Wpedantic)
        MulDiv &md = md_[reader_];
        const unsigned n = 16u << (md.ctl & MD_WIDTH); // N: 16, 32 or 64
        const U128 mask_n = (U128{1} << n) - 1;
        const U128 mask_2n = n == 64 ? ~U128{0} : (U128{1} << (2 * n)) - 1;
        U128 a = 0;
        for (unsigned i = MDA_BYTES; i-- > 0;)
            a = a << 8 | md.a[i];
        uint64_t b64 = 0;
        for (unsigned i = MDB_BYTES; i-- > 0;)
            b64 = b64 << 8 | md.b[i];
        const U128 b = U128{b64} & mask_n;
        U128 low = 0, high = 0; // the result's two halves: $120-$127, $128-$12F
        md.st = 0;
        unsigned ticks = MD_MUL_TICKS;
        if (!(md.ctl & MD_DIV))
        {
            const U128 p = (a & mask_n) * b; // exact: 2N bits, at most 128
            low = static_cast<uint64_t>(p);
            high = p >> 64;
        }
        else
        {
            ticks = 1 + n; // the check, then a quotient bit a tick
            const U128 dividend = a & mask_2n;
            U128 q = 0, rem = 0;
            if (b == 0)
            {
                md.st = MD_DZ;
                q = mask_n;
                rem = a & mask_n;
            }
            else if ((dividend >> n) >= b)
            {
                md.st = MD_OVF;
                q = mask_n;
            }
            else
            {
                q = dividend / b;
                rem = dividend % b;
            }
            low = q;
            high = rem;
        }
        for (unsigned i = 0; i < MDP_BYTES / 2; ++i)
        {
            md.result[i] = static_cast<uint8_t>(low >> (8 * i));
            md.result[MDP_BYTES / 2 + i] = static_cast<uint8_t>(high >> (8 * i));
        }
        // RDY: the CPU's cycles to its block wait until the end, counted from the end of this write's cycle.
        const uint64_t end = decoder_ ? decoder_->now() : 0;
        md.done = end + (ticks + MD_TICKS_PER_CYCLE - 1) / MD_TICKS_PER_CYCLE;
    }
} // namespace ooe::emu
