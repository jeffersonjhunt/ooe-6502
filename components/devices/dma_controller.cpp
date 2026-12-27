/**
 * @file dma_controller.cpp
 * @brief The backplane's DMA controller, revisions 3 and 4, with channel 7's internal line (revision 5's own clock is
 *        dma_controller5.cpp's).
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "dma_controller.h"

#include <limits>

namespace ooe::emu
{
    namespace
    {
        constexpr uint32_t ADDR_MASK = PHYSICAL_SPACE - 1; // A0-A23
        constexpr uint8_t XFER = 0x03;
        constexpr uint8_t XFER_RESERVED = 0x03;
        constexpr uint8_t DIR = 0x0C;
        constexpr uint32_t FULL_COUNT = 0x10000; ///< COUNT = 0
        constexpr uint8_t WINDOW = 0x10;         ///< a channel's block, $n0-$nF

        constexpr uint8_t bit(unsigned n) { return static_cast<uint8_t>(1u << n); }
    } // namespace

    void DmaController::reset()
    {
        maybe_armed_ = true;
        ch_ = {};
        for (unsigned n = 0; n < CHANNELS; ++n)
            ch_[n].card = CARD_RESET[n];
        tc_ = 0;
        ien_ = 0;
        req_ = 0;
        control_ = CONTROL_RESET;
        holdoff_ = false;
        holdoff_end_ = 0;
        dreq_went_high_ = false;
        reset5();
#ifdef EMU_FAULT_HOOKS
        stick();
#endif
    }

#ifdef EMU_FAULT_HOOKS
    void DmaController::stick()
    {
        if (faults_.channel >= CHANNELS || faults_.reg > CARD)
            return;
        Channel &c = ch_[faults_.channel];
        const uint8_t was = window(c, faults_.reg);
        const uint8_t v = static_cast<uint8_t>((was & faults_.reg_and) | faults_.reg_or);
        if (v != was)
            write_channel(c, faults_.reg, v); // as if written so (a register written again is stuck again)
    }
#endif

    void DmaController::set_byte(uint32_t &v, unsigned i, uint8_t b)
    {
        v = (v & ~(0xFFu << (8 * i))) | static_cast<uint32_t>(b) << (8 * i);
    }

    uint32_t DmaController::step(uint32_t addr, uint8_t mode, unsigned width)
    {
        if (mode & HOLD)
            return addr;
        return (mode & DEC ? addr - 1 : addr + width) & ADDR_MASK; // DEC never moves a word
    }

    void DmaController::find_mirror(const Decoder &bus)
    {
        mirror_looked_ = true;
        for (const Mapping &m : bus.mappings())
        {
            if (m.module != MIRROR_MODULE || !m.device)
                continue;
            if (auto *source = dynamic_cast<MirrorSource *>(m.device))
            {
                mirror_ = source;
                mirror_device_ = m.device;
                return;
            }
        }
    }

    unsigned DmaController::take_bus(Decoder &bus)
    {
        if (rev5_)
            return turn5(bus, nullptr, nullptr); // an idle cycle (or a 6502's): the CPU needs nothing it holds
        if (!(control_ & MASTER_ENABLE))
            return 0; // nothing sampled, nothing taken: Apple II mode relies on it
        if (!mirror_looked_)
            find_mirror(bus);

        uint8_t started = 0, waiting = 0;
        armed(started, waiting);
        if (!started && !waiting)
            return 0;

        // /DREQ matters only to a channel serving a card; the hold-off, to the poll it holds off.
        const bool poll = waiting && poll_due(bus);
        if (!poll && !started)
            return 0; // card channels only, and no poll to grant one: the bus isn't taken

        const uint64_t first = bus.now();
        unsigned cycles = bus.dma_idle(); // RDY, then BE: one cycle
        uint8_t grant = started;
        if (poll)
        {
            cycles += bus.dma_poll(); // each requesting card pulls its own data line
            grant = static_cast<uint8_t>(grant | (polled(bus) & waiting));
            if (!grant)
            {
                // A request no armed channel serves: give the bus back, and poll again only later.
                hold_off(first);
                return cycles;
            }
        }
        unsigned n = 0; // fixed priority: channel 0 first
        while (!(grant & bit(n)))
            ++n;
        return cycles + (rev4_ ? transfer4(bus, n) : transfer(bus, n));
    }

    void DmaController::armed(uint8_t &started, uint8_t &waiting) const
    {
        // Which armed channels software started, and which wait on a card's request.
        started = 0;
        waiting = 0;
        for (unsigned n = 0; n < CHANNELS; ++n)
        {
            const Channel &c = ch_[n];
            if (!(c.ctrl & ENABLE))
                continue;
#ifdef EMU_FAULT_HOOKS
            if (stalled(n))
                continue; // short of its count: it asks for the bus no more
#endif
            const uint8_t dir = c.mode & DIR;
            if (dir == MEM_TO_MEM)
            {
                if (c.running || (c.ctrl & REQ))
                    started = static_cast<uint8_t>(started | bit(n));
                continue;
            }
            if (dir != TO_MEMORY && dir != TO_CARD)
                continue; // a reserved direction
            const uint8_t xfer = c.mode & XFER;
            if (xfer == XFER_RESERVED)
                continue;
            if (xfer == BLOCK && (c.running || (c.ctrl & REQ)))
                started = static_cast<uint8_t>(started | bit(n));
            else if (n == MIRROR_CHANNEL)
            {
                // The internal line: never /DREQ, never the poll; the bridge's request starts it.
                if (mirror_ && (c.card & CARD_MODULE) == MIRROR_MODULE && mirror_->mirror_request())
                    started = static_cast<uint8_t>(started | bit(n));
            }
            else if ((c.card & CARD_MODULE) != CARD_NONE)
                waiting = static_cast<uint8_t>(waiting | bit(n)); // serves a card: only its request starts it
        }
    }

    bool DmaController::poll_due(Decoder &bus)
    {
        const bool low = bus.dreq();
        if (holdoff_)
        {
            if (bus.now() >= holdoff_end_ || (low && dreq_went_high_))
                holdoff_ = false; // its time is up, or /DREQ went high and low again: a new request
            else if (!low)
                dreq_went_high_ = true;
        }
        return low && !holdoff_;
    }

    uint8_t DmaController::polled(const Decoder &bus)
    {
        req_ = 0;
        for (unsigned n = 0; n < CHANNELS; ++n)
        {
            const uint8_t module = ch_[n].card & CARD_MODULE;
            if (module != CARD_NONE && bus.dreq_from(module))
                req_ = static_cast<uint8_t>(req_ | bit(n));
        }
        return req_;
    }

    void DmaController::hold_off(uint64_t first)
    {
        holdoff_ = true;
        holdoff_end_ = first + HOLD_OFF;
        dreq_went_high_ = false;
    }

    uint32_t DmaController::step_in(uint32_t addr, uint8_t mode, unsigned width, uint8_t space)
    {
        const uint32_t next = step(addr, mode, width);
        if (space != SPACE_FLASH)
            return next;
        return (addr & ~FLASH_MASK & ADDR_MASK) | (next & FLASH_MASK); // it counts within the flash's 21 bits
    }

    // Kept out of take_bus(), so revision 3's transfer() is inlined there as before: with both inlined, the OO-1's
    // splash ran about 3% slower (trace_probe --bench).
    __attribute__((noinline)) unsigned DmaController::transfer4(Decoder &bus, unsigned n)
    {
        // Revision 3's transfer() with each memory cycle routed by its side's space (NorthBridge::master_route()):
        // the RAM under the top megabyte by /TOPRAM, the flash by its offset, and the built-in wait states.
        Channel &c = ch_[n];
        const uint8_t xfer = c.mode & XFER;
        const bool mem_to_mem = (c.mode & DIR) == MEM_TO_MEM;
        const unsigned burst = static_cast<unsigned>((control_ >> 4) & 7);
        const uint32_t limit = xfer == SINGLE && !mem_to_mem ? 1
                               : burst == 7                  ? std::numeric_limits<uint32_t>::max()
                                                             : 1u << burst;
        if (xfer == BLOCK || mem_to_mem)
            c.running = true;
        const uint8_t module = c.card & CARD_MODULE;
        Device *bridge = !mem_to_mem && n == MIRROR_CHANNEL && module == MIRROR_MODULE ? mirror_device_ : nullptr;
        const Mapping *card = mem_to_mem || module == CARD_NONE || bridge ? nullptr : bus.dreq_card(module);
        const bool wide = (c.card & WIDE) && !(c.mode & (DEC | HOLD)) && (!mem_to_mem || !((c.addr ^ c.dest) & 1)) &&
                          !bridge;
#ifdef EMU_FAULT_HOOKS
        const uint8_t ram_mask = faults_.topram_ignored ? static_cast<uint8_t>(~SPACE_RAM) : uint8_t{0xFF};
        const uint8_t aspace = static_cast<uint8_t>(source_space(c.aspace) & ram_mask),
                      dspace = static_cast<uint8_t>(dest_space(c.dspace) & ram_mask);
#else
        const uint8_t aspace = source_space(c.aspace), dspace = dest_space(c.dspace);
#endif

        unsigned cycles = 0;
        for (uint32_t moved = 0; moved < limit; ++moved)
        {
#ifdef EMU_FAULT_HOOKS
            if (stalled(n))
                break; // short of its count: no more transfers, ENABLE still set, no TC
#endif
            if (!c.count)
                c.count = FULL_COUNT;
            const bool word = wide && !(c.addr & 1) && c.count >= 2;
            const unsigned width = word ? 2u : 1u;
            const bool tc = c.count == width;
            if (mem_to_mem)
            {
                const Route from = bus.master_route(c.addr, aspace, false);
                const Route to = bus.master_route(c.dest, dspace, true);
                if (word)
                {
                    uint16_t v = 0;
                    cycles += bus.dma_read_word(from, v);
                    cycles += bus.dma_write_word(to, v);
                }
                else
                {
                    uint8_t v = 0;
                    cycles += bus.dma_read(from, v);
                    cycles += bus.dma_write(to, v);
                }
                c.addr = step_in(c.addr, c.mode, width, aspace);
                c.dest = step_in(c.dest, static_cast<uint8_t>(c.mode & ~HOLD), width, dspace);
            }
            else
            {
                const bool to_memory = (c.mode & DIR) == TO_MEMORY;
                const Route at = bus.master_route(c.addr, aspace, to_memory);
                if (bridge)
                    cycles += bus.dma_fly_by(at, *bridge, to_memory, tc);
                else if (card)
                    cycles += word ? bus.dma_fly_by_word(at, *card, module, to_memory, tc)
                                   : bus.dma_fly_by(at, *card, module, to_memory, tc);
                else if (to_memory) // no card: a floating bus
                    cycles += word ? bus.dma_write_word(at, Decoder::UNMAPPED_WORD)
                                   : bus.dma_write(at, Decoder::UNMAPPED_READ);
                else if (word)
                {
                    uint16_t ignored = 0;
                    cycles += bus.dma_read_word(at, ignored);
                }
                else
                {
                    uint8_t ignored = 0;
                    cycles += bus.dma_read(at, ignored);
                }
                c.addr = step_in(c.addr, c.mode, width, aspace);
            }
            c.count -= width;
            if (tc)
            {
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
                break;
            }
            if (xfer == DEMAND && !mem_to_mem && !(card && card->device->drq()))
                break;
        }
        return cycles;
    }

    unsigned DmaController::transfer(Decoder &bus, unsigned n)
    {
        Channel &c = ch_[n];
        const uint8_t xfer = c.mode & XFER;
        const bool mem_to_mem = (c.mode & DIR) == MEM_TO_MEM;
        const unsigned burst = static_cast<unsigned>((control_ >> 4) & 7);
        const uint32_t limit = xfer == SINGLE && !mem_to_mem ? 1
                               : burst == 7                  ? std::numeric_limits<uint32_t>::max()
                                                             : 1u << burst;
        if (xfer == BLOCK || mem_to_mem)
            c.running = true;
        // The card the channel's MODULE names, on PS0-PS3 for the grant; none: a floating bus.
        const uint8_t module = c.card & CARD_MODULE;
        // Channel 7 on the internal line: the bridge, fly-by, a byte at a time.
        Device *bridge = !mem_to_mem && n == MIRROR_CHANNEL && module == MIRROR_MODULE ? mirror_device_ : nullptr;
        const Mapping *card = mem_to_mem || module == CARD_NONE || bridge ? nullptr : bus.dreq_card(module);
        // WIDE (16-bit transfers): never with DEC or HOLD, and memory to memory only with ADDR and DEST of one
        // parity, so the latch keeps each byte on its lane. Decided each take: software may rewrite them between.
        const bool wide = (c.card & WIDE) && !(c.mode & (DEC | HOLD)) && (!mem_to_mem || !((c.addr ^ c.dest) & 1)) &&
                          !bridge;

        unsigned cycles = 0;
        for (uint32_t moved = 0; moved < limit; ++moved) // BURST counts transfers, a byte or a word
        {
            if (!c.count) // never written since reset, or run out: COUNT 0 is 65,536
                c.count = FULL_COUNT;
            // A word at an even address with two bytes or more left; an odd head or last byte goes as a byte.
            const bool word = wide && !(c.addr & 1) && c.count >= 2;
            const unsigned width = word ? 2u : 1u;
            const bool tc = c.count == width; // the transfer that empties COUNT
            if (mem_to_mem)
            {
                if (word)
                {
                    uint16_t v = 0;
                    cycles += bus.dma_read_word(c.addr, v);
                    cycles += bus.dma_write_word(c.dest, v);
                }
                else
                {
                    uint8_t v = 0;
                    cycles += bus.dma_read(c.addr, v);
                    cycles += bus.dma_write(c.dest, v);
                }
                c.addr = step(c.addr, c.mode, width);
                c.dest = step(c.dest, static_cast<uint8_t>(c.mode & ~HOLD), width); // HOLD is the source's
            }
            else
            {
                const bool to_memory = (c.mode & DIR) == TO_MEMORY;
                if (bridge)
                    cycles += bus.dma_fly_by(c.addr, *bridge, to_memory, tc);
                else if (card)
                    cycles += word ? bus.dma_fly_by_word(c.addr, *card, module, to_memory, tc)
                                   : bus.dma_fly_by(c.addr, *card, module, to_memory, tc);
                else if (to_memory) // no card: a floating bus
                    cycles += word ? bus.dma_write_word(c.addr, Decoder::UNMAPPED_WORD)
                                   : bus.dma_write(c.addr, Decoder::UNMAPPED_READ);
                else if (word)
                {
                    uint16_t ignored = 0;
                    cycles += bus.dma_read_word(c.addr, ignored);
                }
                else
                {
                    uint8_t ignored = 0;
                    cycles += bus.dma_read(c.addr, ignored);
                }
                c.addr = step(c.addr, c.mode, width);
            }
            c.count -= width;
            if (tc)
            {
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
                break;
            }
            // The release rule: in a grant only the card named on PS0-PS3 may hold /DREQ, so this is
            // its request alone, never the line's OR.
            if (xfer == DEMAND && !mem_to_mem && !(card && card->device->drq()))
                break; // the card let go
        }
        return cycles;
    }

    uint8_t DmaController::window(const Channel &c, unsigned reg) const
    {
        switch (reg)
        {
        case ASPACE:
            return rev4_ ? c.aspace : 0xFF;
        case DSPACE:
            return rev4_ ? c.dspace : 0xFF;
        case ADDR:
        case ADDR + 1:
        case ADDR + 2:
            return byte_of(c.addr, reg - ADDR);
        case COUNT:
        case COUNT + 1:
            return byte_of(c.count & 0xFFFF, reg - COUNT);
        case MODE:
            return c.mode;
        case CTRL:
            return c.ctrl;
        case DEST:
        case DEST + 1:
        case DEST + 2:
            return byte_of(c.dest, reg - DEST);
        case CARD:
            return c.card;
        default:
            return 0xFF; // reserved: $0D-$0F (and revision 3's $03 and $0B)
        }
    }

    uint8_t DmaController::peek(uint32_t offset) const
    {
        offset &= 0x7F;
        const unsigned reg = offset & 0x0F;
        if (reg <= CARD)
            return window(ch_[channel_of(offset)], reg);
        switch (offset)
        {
        case STATUS:
            return tc_;
        case REQ_REG:
            return req_;
        case IEN:
            return ien_;
        case ACTIVE:
            return active();
        case CONTROL:
            return control_;
        case ID_REG:
            return rev5_ ? ID_V5 : rev4_ ? ID_V4 : ID;
        default:
            return 0xFF; // ABORT is write-only; the other spare bytes are reserved
        }
    }

    uint8_t DmaController::active() const
    {
        uint8_t a = 0;
        for (unsigned n = 0; n < CHANNELS; ++n)
            if (ch_[n].ctrl & ENABLE)
                a = static_cast<uint8_t>(a | bit(n));
        return a;
    }

    void DmaController::write_channel(Channel &c, unsigned reg, uint8_t data)
    {
        switch (reg)
        {
        case ADDR:
        case ADDR + 1:
        case ADDR + 2:
            set_byte(c.base_addr, reg - ADDR, data);
            c.base_addr &= ADDR_MASK;
            set_byte(c.addr, reg - ADDR, data);
            c.addr &= ADDR_MASK;
            break;
        case COUNT:
        case COUNT + 1:
        {
            uint32_t raw = c.base_count & 0xFFFF;
            set_byte(raw, reg - COUNT, data);
            c.base_count = raw ? raw : FULL_COUNT;
            c.count = c.base_count;
            break;
        }
        case MODE:
            c.mode = static_cast<uint8_t>(data & MODE_BITS); // bit 7 is gone: IEN has the interrupt
            break;
        case CTRL:
            c.ctrl = static_cast<uint8_t>(data & (ENABLE | REQ));
            if (!(c.ctrl & ENABLE))
                c.running = false;
            holdoff_ = false; // a channel newly armed (or changed) is polled for at once
            break;
        case DEST:
        case DEST + 1:
        case DEST + 2:
            set_byte(c.base_dest, reg - DEST, data);
            c.base_dest &= ADDR_MASK;
            set_byte(c.dest, reg - DEST, data);
            c.dest &= ADDR_MASK;
            break;
        case CARD:
            c.card = static_cast<uint8_t>(data & CARD_BITS);
            break;
        case ASPACE:
            if (rev4_)
                c.aspace = static_cast<uint8_t>(data & SPACE_BITS);
            break;
        case DSPACE:
            if (rev4_)
                c.dspace = static_cast<uint8_t>(data & SPACE_BITS);
            break;
        default:
            break; // reserved
        }
    }

    void DmaController::abort(uint8_t channels)
    {
        for (unsigned n = 0; n < CHANNELS; ++n)
        {
            if (channels & bit(n))
            {
                ch_[n].ctrl = static_cast<uint8_t>(ch_[n].ctrl & ~(ENABLE | REQ));
                ch_[n].running = false;
            }
        }
    }

    void DmaController::write(uint32_t offset, uint8_t data)
    {
        wrote_ = true; // revision 5: what this write arms starts after it, at the next turn
        maybe_armed_ = true;
        offset &= 0x7F;
        const unsigned reg = offset & 0x0F;
        if (reg <= CARD)
        {
            write_channel(ch_[channel_of(offset)], reg, data);
#ifdef EMU_FAULT_HOOKS
            stick();
#endif
            return;
        }
        switch (offset)
        {
        case STATUS:
            tc_ = static_cast<uint8_t>(tc_ & ~data);
            break;
        case ABORT:
            abort(data);
            break;
        case IEN:
            ien_ = data;
            break;
        case CONTROL:
            control_ = static_cast<uint8_t>(data & (MASTER_ENABLE | 0x70)); // no SELECT: bits 1-3 and 7 read 0
            break;
        default:
            break; // REQ, ACTIVE and the ID are read-only; the other spare bytes are reserved
        }
    }

    uint8_t DmaController::peek_channel(unsigned n, uint8_t reg) const
    {
        if (n >= CHANNELS || reg >= WINDOW)
            return 0xFF;
        return window(ch_[n], reg); // with no effect
    }

    bool DmaController::irq() const
    {
        return (tc_ & ien_) != 0; // STATUS AND IEN
    }
} // namespace ooe::emu
