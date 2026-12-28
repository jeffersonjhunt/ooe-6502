/**
 * @file dma_controller5.cpp
 * @brief The DMA controller's revision 5, the dual-816 card's: its transfers run alongside the CPU.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/design.md, "Revision 5: alongside the CPUs", "The RAM on the dual-816 card" (the slots, the reference
 * model and DMA's credit) and "The backplane on the dual-816 card" (a burst up to BURST, then the CPUs). The rules
 * are dma_controller.h's; this file is how the model keeps them.
 *
 * The controller has a clock of its own, clock_, which the CPU's turns (turn5(), before each of the CPU's cycles)
 * bring up to the CPU's now(). Its work in between is done then, in order: the CPU card's RAM by its slots
 * (Decoder::slot_read() and the rest, no time of the CPU's), the backplane by the decoder's dma_*() cycles counted
 * on the controller's clock (Decoder::own_clock()), each starting after what the bridge's queue holds
 * (BackplaneQueue::take()) and keeping it busy to its end (busy_until()). A transfer's cycles are the longer of its
 * backplane or flash cycles and what its RAM accesses take by the credit (spend()). When the CPU's cycle needs the
 * backplane in the middle of a burst, the burst runs to its end first and the queue makes the CPU wait for it; the
 * flash, which isn't the queue's, is kept here.
 *
 * Kept in a file of its own so that dma_controller.cpp, revisions 3 and 4, is compiled as it was.
 */

#include "dma_controller.h"

#include "backplane_queue.h"
#include "bus_cycle.h"
#include "memory_devices.h"

#include <algorithm>
#include <limits>

namespace ooe::emu
{
    namespace
    {
        constexpr uint8_t XFER = 0x03;
        constexpr uint8_t DIR = 0x0C;
        constexpr uint32_t FULL_COUNT = 0x10000; ///< COUNT = 0

        constexpr uint8_t bit(unsigned n) { return static_cast<uint8_t>(1u << n); }
    } // namespace

    void DmaController::reset5()
    {
        take_ = Take{};
        clock_set_ = false;
        credit_ = CREDIT_MAX;
        flash_free_ = 0;
        locked_.fill(false);
        wrote_ = false;
    }

    bool DmaController::is_ram(const Decoder &bus, const Mapping &m)
    {
        const std::vector<Mapping> &maps = bus.mappings();
        if (ram_maps_.size() != maps.size())
        {
            ram_maps_.assign(maps.size(), 0);
            for (size_t i = 0; i < maps.size(); ++i)
                ram_maps_[i] = dynamic_cast<const Ram *>(maps[i].device) != nullptr;
        }
        const auto i = static_cast<size_t>(&m - maps.data());
        return i < ram_maps_.size() && ram_maps_[i];
    }

    DmaController::Side DmaController::side_of(const Decoder &bus, const Route &r, const Mapping *m)
    {
        if (r.driven())
            return Side::Backplane; // the bridge's answer to the interrupt poll, a backplane cycle
        switch (space_of(r.where))
        {
        case Space::Rom:
            return Side::Flash;
        case Space::TopRam:
            return Side::Ram;
        case Space::Memory:
            return m && is_ram(bus, *m) ? Side::Ram : Side::Backplane; // else the aperture, or nothing
        case Space::Io:
            return m && (m->module == MODULE || m->module == MIRROR_MODULE) ? Side::Local : Side::Backplane;
        default:
            return Side::Backplane;
        }
    }

    uint64_t DmaController::bp_take(Decoder &bus, uint64_t at)
    {
        BackplaneQueue *q = bus.backplane();
        return q ? q->take(at, 0) : at; // after what is queued; held until bp_hold()
    }

    void DmaController::bp_hold(Decoder &bus, uint64_t end)
    {
        if (BackplaneQueue *q = bus.backplane())
            q->busy_until(end);
    }

    void DmaController::idle_to(uint64_t until)
    {
        if (until <= clock_)
            return;
        credit_ = static_cast<unsigned>(std::min<uint64_t>(CREDIT_MAX, credit_ + (until - clock_)));
        clock_ = until;
    }

    uint64_t DmaController::spend(unsigned k, uint64_t busy)
    {
        // The reference model: each cycle the credit goes up by one, to two, and DMA spends it on a free slot. Here
        // a free slot is always there for it (CPU 1 is not fitted), so the credit alone sets the pace.
        const unsigned first = std::min(credit_ + 1, CREDIT_MAX);
        uint64_t need = std::max<uint64_t>(busy, 1);
        if (k)
            need = std::max<uint64_t>(need, k <= first ? 1 : 1 + (k - first));
        const uint64_t avail = first + (need - 1);
        credit_ = static_cast<unsigned>(std::min<uint64_t>(CREDIT_MAX, avail - std::min<uint64_t>(avail, k)));
        clock_ += need;
        return need;
    }

    uint32_t DmaController::burst_limit(const Channel &c) const
    {
        const bool mem_to_mem = (c.mode & DIR) == MEM_TO_MEM;
        const unsigned burst = static_cast<unsigned>((control_ >> 4) & 7);
        return (c.mode & XFER) == SINGLE && !mem_to_mem ? 1
               : burst == 7                             ? std::numeric_limits<uint32_t>::max()
                                                        : 1u << burst;
    }

    void DmaController::terminal(unsigned n)
    {
        Channel &c = ch_[n];
        tc_ = static_cast<uint8_t>(tc_ | bit(n));
        c.ctrl = static_cast<uint8_t>(c.ctrl & ~REQ);
        c.running = false;
        if (c.mode & AUTO)
        {
            c.addr = c.base_addr;
            c.dest = c.base_dest;
            c.count = c.base_count;
        }
        else
            c.ctrl = static_cast<uint8_t>(c.ctrl & ~ENABLE);
    }

    void DmaController::holds5(Decoder &bus, unsigned n, bool &backplane, bool &flash)
    {
        const Channel &c = ch_[n];
        const uint8_t aspace = source_space(c.aspace), dspace = dest_space(c.dspace);
        const bool mem_to_mem = (c.mode & DIR) == MEM_TO_MEM;
        const Route from = bus.master_route(c.addr, aspace, !mem_to_mem && (c.mode & DIR) == TO_MEMORY);
        const Side a = side_of(bus, from, bus.mapping_of(from));
        flash = a == Side::Flash;
        if (mem_to_mem)
        {
            const Route to = bus.master_route(c.dest, dspace, true);
            backplane = a == Side::Backplane || side_of(bus, to, bus.mapping_of(to)) == Side::Backplane;
        }
        else if (n == MIRROR_CHANNEL && (c.card & CARD_MODULE) == MIRROR_MODULE && mirror_device_)
            backplane = a == Side::Backplane; // the bridge is the CPU card's: only an aperture ADDR is the backplane's
        else
            backplane = true; // a fly-by: the card is on the backplane
    }

    bool DmaController::start5(Decoder &bus)
    {
        uint8_t started = 0, waiting = 0;
        armed(started, waiting);
        if (!started && !waiting)
        {
            // No channel enabled: none can be armed before a register write (write(), set_faults()). An enabled one
            // can start with no write: a card's /DREQ, or the bridge's request on the mirror's line.
            bool enabled = false;
            for (const Channel &c : ch_)
                enabled = enabled || (c.ctrl & ENABLE);
            if (!enabled)
                maybe_armed_ = false;
            return false;
        }

        bus.own_clock(clock_); // /DREQ and the hold-off as of the controller's clock
        const bool poll = waiting && poll_due(bus);
        bus.own_clock_end();
        if (!poll && !started)
            return false;

        uint8_t grant = started;
        if (poll)
        {
            // The takeover cycle and the poll, on the backplane after whatever used it last.
            const uint64_t at = bp_take(bus, clock_);
            idle_to(at);
            // The decoder's dma_idle() and dma_poll() count their cycles as taken from the CPU, which they aren't
            // here: the same two cycles on the controller's clock, the cards on /DREQ caught up to the poll.
            bus.own_clock(at + 2);
            (void)bus.dreq();
            grant = static_cast<uint8_t>(grant | (polled(bus) & waiting));
            bus.own_clock_end();
            spend(0, 2);
            bp_hold(bus, clock_);
            if (!grant)
            {
                hold_off(at); // a request no armed channel serves
                return true;
            }
        }
        unsigned n = 0; // fixed priority: channel 0 first
        while (!(grant & bit(n)))
            ++n;
        Channel &c = ch_[n];
        bool backplane = false, flash = false;
        holds5(bus, n, backplane, flash);
        if (backplane && !poll)
        {
            // A take started by software that needs the backplane takes it, as revision 4's: the takeover cycle.
            idle_to(bp_take(bus, clock_));
            spend(0, 1);
            bp_hold(bus, clock_);
        }
        if ((c.mode & XFER) == BLOCK || (c.mode & DIR) == MEM_TO_MEM)
            c.running = true;
        take_ = Take{true, static_cast<uint8_t>(n), backplane || poll, flash, burst_limit(c), false};
        return true;
    }

    bool DmaController::step5(Decoder &bus, bool locked)
    {
        const unsigned n = take_.n;
        Channel &c = ch_[n];
        if (!(c.ctrl & ENABLE))
        {
            take_.on = false; // aborted, or turned off, between transfers
            return true;
        }
#ifdef EMU_FAULT_HOOKS
        if (stalled(n))
        {
            take_.on = false; // short of its count: no more transfers, ENABLE still set, no TC
            return true;
        }
#endif
        const uint8_t xfer = c.mode & XFER;
        const bool mem_to_mem = (c.mode & DIR) == MEM_TO_MEM;
        const bool to_memory = (c.mode & DIR) == TO_MEMORY;
        const uint8_t module = c.card & CARD_MODULE;
        Device *bridge = !mem_to_mem && n == MIRROR_CHANNEL && module == MIRROR_MODULE ? mirror_device_ : nullptr;
        const Mapping *card = mem_to_mem || module == CARD_NONE || bridge ? nullptr : bus.dreq_card(module);
        // WIDE's rule, as revision 4's; the mirror always goes as words (its two word writes).
        const bool wide = (bridge || (c.card & WIDE)) && !(c.mode & (DEC | HOLD)) &&
                          (!mem_to_mem || !((c.addr ^ c.dest) & 1));
#ifdef EMU_FAULT_HOOKS
        const uint8_t ram_mask = faults_.topram_ignored ? static_cast<uint8_t>(~SPACE_RAM) : uint8_t{0xFF};
        const uint8_t aspace = static_cast<uint8_t>(source_space(c.aspace) & ram_mask),
                      dspace = static_cast<uint8_t>(dest_space(c.dspace) & ram_mask);
#else
        const uint8_t aspace = source_space(c.aspace), dspace = dest_space(c.dspace);
#endif
        if (!c.count)
            c.count = FULL_COUNT;
        const bool word = wide && !(c.addr & 1) && c.count >= 2;
        const unsigned width = word ? 2u : 1u;
        const bool tc = c.count == width;

        unsigned k = 0;     // RAM accesses, by the credit
        bool on_bp = false; // the transfer has backplane cycles
        bool on_flash = false;
        uint64_t start = clock_, cursor = clock_; // its cycles elsewhere run from start to cursor
        if (mem_to_mem)
        {
            const Route from = bus.master_route(c.addr, aspace, false);
            const Route to = bus.master_route(c.dest, dspace, true);
            const Side sf = side_of(bus, from, bus.mapping_of(from)), st = side_of(bus, to, bus.mapping_of(to));
            if (st == Side::Ram && write_held(bus, locked, to, word))
                return false; // DMA's writes to RAM wait for the lock
            on_bp = sf == Side::Backplane || st == Side::Backplane;
            on_flash = sf == Side::Flash;
            if (on_bp)
                start = bp_take(bus, start);
            if (on_flash)
                start = std::max(start, flash_free_);
            idle_to(start);
            cursor = start;
            uint16_t v = 0;
            if (sf == Side::Backplane)
            {
                bus.own_clock(cursor);
                if (word)
                    bus.dma_read_word(from, v);
                else
                {
                    uint8_t b = 0;
                    bus.dma_read(from, b);
                    v = b;
                }
                cursor = bus.own_clock_end();
            }
            else
            {
                v = word ? bus.slot_read_word(from) : bus.slot_read(from);
                if (sf == Side::Flash)
                    cursor += 1u + from.wait; // the flash's own wait state, on the local bus
                else
                    ++k;
            }
            if (st == Side::Backplane)
            {
                bus.own_clock(cursor);
                if (word)
                    bus.dma_write_word(to, v);
                else
                    bus.dma_write(to, static_cast<uint8_t>(v));
                cursor = bus.own_clock_end();
            }
            else
            {
                if (word)
                    bus.slot_write_word(to, v);
                else
                    bus.slot_write(to, static_cast<uint8_t>(v));
                ++k;
            }
            c.addr = step_in(c.addr, c.mode, width, aspace);
            c.dest = step_in(c.dest, static_cast<uint8_t>(c.mode & ~HOLD), width, dspace);
        }
        else if (bridge)
        {
            // The mirror: the bridge's bytes, inside the CPU card, written as words.
            const Route at = bus.master_route(c.addr, aspace, true);
            const Side sa = side_of(bus, at, bus.mapping_of(at));
            if (sa == Side::Ram && write_held(bus, locked, at, word))
                return false;
            on_bp = sa == Side::Backplane;
            if (on_bp)
                start = bp_take(bus, start);
            idle_to(start);
            cursor = start;
            bus.own_clock(start);
            bus.bring_up(*bridge);
            const uint8_t lo = bridge->dack_read(tc && !word);
            const uint16_t v = word ? static_cast<uint16_t>(bridge->dack_read(tc) << 8 | lo) : uint16_t{lo};
            bus.reschedule(*bridge);
            if (on_bp)
            {
                if (word)
                    bus.dma_write_word(at, v);
                else
                    bus.dma_write(at, lo);
                cursor = bus.own_clock_end();
            }
            else
            {
                bus.own_clock_end();
                if (word)
                    bus.slot_write_word(at, v);
                else
                    bus.slot_write(at, lo);
                ++k;
            }
            c.addr = step_in(c.addr, c.mode, width, aspace);
        }
        else
        {
            // A fly-by: the card's backplane cycle, its memory side answered in it.
            const Route at = bus.master_route(c.addr, aspace, to_memory);
            const Side sa = side_of(bus, at, bus.mapping_of(at));
            if (to_memory && sa == Side::Ram && write_held(bus, locked, at, word))
                return false;
            on_bp = true;
            on_flash = sa == Side::Flash;
            start = bp_take(bus, start);
            if (on_flash)
                start = std::max(start, flash_free_);
            idle_to(start);
            bus.own_clock(start);
            if (card)
            {
                if (word)
                    bus.dma_fly_by_word(at, *card, module, to_memory, tc);
                else
                    bus.dma_fly_by(at, *card, module, to_memory, tc);
            }
            else if (to_memory) // no card: a floating bus
            {
                if (word)
                    bus.dma_write_word(at, Decoder::UNMAPPED_WORD);
                else
                    bus.dma_write(at, Decoder::UNMAPPED_READ);
            }
            else if (word)
            {
                uint16_t ignored = 0;
                bus.dma_read_word(at, ignored);
            }
            else
            {
                uint8_t ignored = 0;
                bus.dma_read(at, ignored);
            }
            cursor = bus.own_clock_end();
            if (sa == Side::Ram)
                ++k;
            c.addr = step_in(c.addr, c.mode, width, aspace);
        }
        spend(k, cursor - start);
        if (on_bp)
            bp_hold(bus, clock_);
        if (on_flash)
            flash_free_ = std::max(flash_free_, clock_);
        take_.between = false;

        c.count -= width;
        if (tc)
        {
            terminal(n);
            take_.on = false;
            return true;
        }
        // The release rule, as revision 4's: only the card named on PS0-PS3 counts.
        if (xfer == DEMAND && !mem_to_mem && !(card && card->device->drq()))
        {
            take_.on = false;
            return true;
        }
        if (--take_.left == 0)
        {
            // A burst done. A take on the backplane goes on after the CPUs' turn, with no new takeover or poll; a
            // take off it (RAM to RAM, the mirror) and a single transfer end, and the channels are arbitrated again.
            if (take_.backplane && (xfer != SINGLE || mem_to_mem))
            {
                take_.left = burst_limit(c);
                take_.between = true;
            }
            else
                take_.on = false;
        }
        return true;
    }

    void DmaController::run5(Decoder &bus, uint64_t until, bool locked)
    {
        bus.irq_changed(); // work under way: its line, and the cards' it serves, may change (issue 126)
        while (clock_ < until)
        {
            if (!take_.on)
            {
                const uint64_t before = clock_;
                if (!(control_ & MASTER_ENABLE) || !start5(bus))
                    break;
                if (!take_.on && clock_ == before)
                    break; // nothing granted, no time taken
                continue;
            }
            if (!step5(bus, locked))
                break; // blocked by the lock until the CPU's next turn
        }
        idle_to(until);
    }

    void DmaController::finish_burst5(Decoder &bus, bool locked)
    {
        while (take_.on && !take_.between)
            if (!step5(bus, locked))
                return;
    }

    bool DmaController::advance5(Decoder &bus, uint64_t until, bool locked)
    {
        if (!clock_set_ || (!take_.on && !(control_ & MASTER_ENABLE)))
        {
            // Off, and nothing under way (Apple IIe mode relies on it): no work, the credit full.
            clock_set_ = true;
            clock_ = std::max(clock_, until);
            credit_ = CREDIT_MAX;
            return false;
        }
        if (!mirror_looked_)
            find_mirror(bus);
        if (wrote_ && !take_.on)
            idle_to(until); // a take the write armed asks the queue after the write's cycle, not during it
        wrote_ = false;
        if (!take_.on && !maybe_armed_)
        {
            idle_to(until); // run5()'s answer with no channel armed (issue 123's C3): time passes, nothing taken
            return true;
        }
        run5(bus, until, locked);
        return true;
    }

    void DmaController::catch_up(Decoder &bus, uint64_t until)
    {
        if (rev5_)
            (void)advance5(bus, until, locked_[bus.cpu() % locked_.size()] || other_locked(bus));
    }

    bool DmaController::write_held(const Decoder &bus, bool locked, const Route &to, bool word)
    {
        // The lock by bytes (oo-2's hw/design.md, "The lock": narrowed DMA, the owner, 2026-12-27): only a write to a
        // byte a CPU holds, either byte of a word, waits. Else the first rule's: any write while a CPU holds the lock.
        const Decoder::LockHolder *h = bus.lock_holder();
        if (h && h->by_bytes())
            return h->holds_byte(to.where) || (word && h->holds_byte(to.where + 1));
        return locked;
    }

    bool DmaController::other_locked(const Decoder &bus)
    {
        // The other CPU's latest cycle was locked, and the pair says it still holds the lock (R122-1): a CPU stopped
        // just after a read-modify-write (PARK1, RUN1 cleared, WAI, STP) made its locked write last, and holds nothing.
        const unsigned other = (bus.cpu() + 1) % 2u;
        bool &theirs = locked_[other];
        if (theirs && bus.lock_holder() && !bus.lock_holder()->holds_lock(other))
            theirs = false;
        return theirs;
    }

    unsigned DmaController::turn5(Decoder &bus, const Route *cycle, const Mapping *m)
    {
        const uint64_t t = bus.now();
        const size_t cpu = bus.cpu() % locked_.size();
        bool &mine = locked_[cpu]; // the CPU making this cycle's
        // Its cycles since its last turn locked if the last one began so, or the other CPU's lock held: with the cores
        // interleaved cycle by cycle (ooe-6502 issue 115) the other may be part-way through its locked instruction, and
        // either CPU's lock holds DMA's RAM writes. With one CPU the other's is never set.
        const bool locked = mine || other_locked(bus);
        mine = (bus.cpu_status() & BusCycle::STATUS_MLB) != 0;
        if (!advance5(bus, t, locked))
            return 0;
        if (!cycle)
            return 0; // an idle cycle needs nothing
        // A backplane cycle (revision 6's route flags: a card's register, the aperture, MONSEL's copy), or a read of
        // the live poll, which makes no backplane cycle but waits for what is queued, during a burst: the burst runs to
        // its end first, and the bridge's queue, which the burst has marked busy, makes the CPU wait for it
        // (Decoder::queued_waits()), so it waits once.
        if (cycle->flags & (Route::BP_IO | Route::BP_APERTURE | Route::POLL | Route::COPY))
        {
            if (take_.on && !take_.between && take_.backplane)
                finish_burst5(bus, locked);
            if (space_of(cycle->where) != Space::Rom)
                return 0; // a COPY-flagged flash read (MONSEL) still keeps the flash's rule, below
        }
        if (space_of(cycle->where) != Space::Rom)
            return 0; // the RAM, and the CPU card's own blocks: never a wait
        // The flash, on the FPGA's local bus, isn't the queue's: one user at a time, kept here.
        if (take_.on && !take_.between && take_.flash)
            finish_burst5(bus, locked);
        const unsigned held = flash_free_ > t ? static_cast<unsigned>(flash_free_ - t) : 0u;
        flash_free_ = std::max(flash_free_, t + held + 1u + cycle->wait + (m ? m->wait : 0u));
        return held;
    }
} // namespace ooe::emu
