#pragma once

/**
 * @file ooe/fault_devices.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The test API's faults for the diagnostics' suites: overlays mapped over a built machine's own devices.
 * @version 0.8.0
 * @date 2026-12-03
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * A fault is either a hook inside a model, compiled only into the testhooks variant (EMU_FAULT_HOOKS: the flash's,
 * the sound card's, the OO-2's north bridge's, DMA's, the protocol base's and the SD card's), or an overlay: a
 * Device mapped over the machine's own after it is built, the bus's later mapping winning, for the CPU's cycles and
 * DMA's alike. This header holds the overlays (oo-2's hw/design.md, "Fault injection for the diagnostics": they
 * move into the test API, additively, so the ROM suites reach them). The Rig (ooe/test_api.h, 0.8.0) applies and
 * clears both kinds by name; a suite may use these itself.
 *
 * The OO-1's, moved here from test/host's fault_devices.h (which now includes this) as they were (FaultyMemory
 * came from feat/diag-d2's test_oodos_diag.cpp, 4fdc4f2, for DIAG.COM's tests, and serves the ROM's diagnostics,
 * test_bios_diag): FaultyMemory and its fault_over(), fault_redirect() and fault_at() over a 16 KB block of
 * physical memory; FloatingMemory and float_over() (the W65C02S's last fetched byte); BridgeFault (revision 3's
 * timebase) and SerialFault (COM2's receiver, bit 3), and the sound card's hooks by name. SerialFault gains an
 * `active` flag (0.8.0), true as it always was. Addresses are physical as the CPU card reaches them
 * (Decoder::redirect()) when the machine has the video card: bank 8 is then the aperture at $E00000 (AP8 set from
 * reset), so a fault there is the aperture's. With no card bank 8 is RAM (the BIOS clears AP8; step B7, proposed),
 * and `ram` asks for the RAM card's bank 8 whatever is fitted: the diagnostics clear AP8 and test it (b7-plan.md,
 * question 6).
 *
 * The OO-2's (0.8.0), the OO-1's widened: 24-bit, any size of block, in any space a mapping may have (Memory,
 * Io, or Rom, the flash's 21-bit offsets), each forwarding to whatever was mapped under it when it went on
 * (Under), the timed devices caught up first and rescheduled after, and each with an `active` flag: false, it is
 * the bus it covers again (a mapping isn't taken off, so a cleared fault stays mapped, passing everything through).
 *
 *   BitFault       bytes read (v AND read_and) OR read_or, written (d AND write_and) OR write_or: a bad cell, a
 *                  data line stuck on a RAM part, a flash page's byte, an I/O register's bit (stages 1-6, 12-13)
 *   WordLaneFault  on a word cycle only (DMA's WIDE), D8-D15 (the odd byte) read and written (v AND and_mask) OR
 *                  or_mask; a byte cycle, the CPU's or DMA's, as it was (stage 3). A word cycle is told by its two
 *                  accesses, even then odd, in one bus cycle (Decoder::read_word(): Decoder::now() unchanged)
 *   AddressFault   an address in the block reaches (a AND and_mask) OR or_mask, and two lines shorted read as
 *                  their AND (wired-AND), reads and writes alike: a line stuck or shorted (stages 4-6); an address
 *                  at or past $F00000 reaches the RAM card's top part, the RAM under the top megabyte, as the card
 *                  decodes it
 *   FloatingBus    nothing answers: a read gives the last byte the 65816 fetched (the instruction's last, its
 *                  program bank's PC - 1), a write goes nowhere: a RAM part not answering (stages 4-6), an ID
 *                  byte read twice disagreeing (stages 12-13)
 */

#include "backplane_bridge.h"
#include "cpu6502.h"
#include "cpu65816.h"
#include "decoder.h"
#include "machine.h"
#include "serial_card.h"
#include "sound_card3.h"
#include "video_card.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace ooe::test
{
    // ---- the OO-1's (test/host's fault_devices.h, moved) -------------------------------------------------------

    /// A bad cell or a bad address line, over a 16 KB block of physical memory: every access goes to the
    /// device that was there, but the byte at `bad` reads as (byte AND `and_mask`) OR `or_mask`, and an
    /// offset in the block with any of `alias_mask`'s bits set goes to the offset without them (an address
    /// line stuck at 0, so two cells answer as one).
    struct FaultyMemory : ooe::emu::Device
    {
        ooe::emu::Device *under{nullptr};
        uint32_t first{0}, under_first{0}, bad{0xFFFFFFFF};
        uint8_t and_mask{0xFF}, or_mask{0};
        uint32_t alias_mask{0};
        size_t size() const override { return 0x4000; }
        uint32_t at(uint32_t offset) const
        {
            return static_cast<uint32_t>((first + (offset & ~alias_mask) - under_first) % under->size());
        }
        uint8_t read(uint32_t offset) override { return fault(offset, under->read(at(offset))); }
        uint8_t peek(uint32_t offset) const override { return fault(offset, under->peek(at(offset))); }
        void write(uint32_t offset, uint8_t data) override { under->write(at(offset), data); }
        uint8_t fault(uint32_t offset, uint8_t v) const
        {
            return first + offset == bad ? static_cast<uint8_t>((v & and_mask) | or_mask) : v;
        }
    };

    /// Where a fault at physical `a` goes: the CPU card's redirect (bank 8 to the aperture) where the machine has a
    /// video card, unless `ram`; else `a` itself, the RAM card's.
    inline uint32_t fault_address(ooe::emu::Machine &m, uint32_t a, bool ram)
    {
        return ram || !m.find<ooe::emu::VideoCard>() ? a : m.bus().redirect(a);
    }

    /// `f` over the 16 KB block holding physical `block_addr`, on whatever is mapped there now (`ram`: bank 8's
    /// RAM, never the aperture). @return whether it could be mapped
    inline bool fault_over(ooe::emu::Machine &m, FaultyMemory &f, uint32_t block_addr, bool ram = false)
    {
        using namespace ooe::emu;
        const uint32_t lo = fault_address(m, block_addr, ram) & ~0x3FFFu, hi = lo + 0x3FFF;
        f.bad = f.bad == 0xFFFFFFFF ? f.bad : fault_address(m, f.bad, ram);
        const auto &maps = m.bus().mappings();
        const Mapping *found = nullptr;
        for (auto it = maps.rbegin(); it != maps.rend() && !found; ++it)
            if (it->first <= bus_address(Space::Memory, lo) && it->last >= bus_address(Space::Memory, hi))
                found = &*it;
        if (!found)
            return false;
        f.under = found->device;
        f.under_first = offset_of(found->first);
        f.first = lo;
        Mapping n = *found;
        n.first = bus_address(Space::Memory, lo);
        n.last = bus_address(Space::Memory, hi);
        n.device = &f;
        return m.bus().map(n);
    }

    /// One block answering as another (a block address line stuck, or a decoder fault): `f` mapped over the
    /// 16 KB block at physical `from` forwards every access to the block at `to`, whatever device holds it
    /// (`ram`: bank 8's RAM, never the aperture).
    inline bool fault_redirect(ooe::emu::Machine &m, FaultyMemory &f, uint32_t from, uint32_t to, bool ram = false)
    {
        using namespace ooe::emu;
        to = fault_address(m, to, ram);
        from = fault_address(m, from, ram);
        const uint32_t lo = to & ~0x3FFFu, hi = lo + 0x3FFF;
        const auto &maps = m.bus().mappings();
        const Mapping *found = nullptr;
        for (auto it = maps.rbegin(); it != maps.rend() && !found; ++it)
            if (it->first <= bus_address(Space::Memory, lo) && it->last >= bus_address(Space::Memory, hi))
                found = &*it;
        if (!found)
            return false;
        f.under = found->device;
        f.under_first = offset_of(found->first);
        f.first = lo; // at() is then `to`'s offset in its device
        Mapping n = *found;
        n.first = bus_address(Space::Memory, from & ~0x3FFFu);
        n.last = bus_address(Space::Memory, (from & ~0x3FFFu) + 0x3FFF);
        n.device = &f;
        return m.bus().map(n);
    }

    /// An empty slot's floating bus over memory, as far as a read goes: the last byte the CPU fetched, the
    /// instruction's last byte (an absolute load's high address byte; an indexed one that crosses a page
    /// re-reads it on the W65C02S), as test_oodos_sysinfo's FloatingBus answers for an I/O block (CC5). Writes
    /// go nowhere.
    struct FloatingMemory : ooe::emu::Device
    {
        ooe::emu::Cpu6502 *cpu{nullptr};
        ooe::emu::Decoder *bus{nullptr};
        size_t bytes{0x40000};
        size_t size() const override { return bytes; }
        uint8_t read(uint32_t) override { return peek(0); }
        uint8_t peek(uint32_t) const override { return bus->peek(static_cast<uint16_t>(cpu->regs().pc - 1)); }
        void write(uint32_t, uint8_t) override {}
    };
    /// `f` over physical `first` to `first` + f.bytes - 1, where no module answers (a RAM line left out).
    inline bool float_over(ooe::emu::Machine &m, ooe::emu::Cpu6502 &cpu, FloatingMemory &f, uint32_t first)
    {
        using namespace ooe::emu;
        f.cpu = &cpu;
        f.bus = &m.bus();
        Mapping n;
        n.first = bus_address(Space::Memory, first);
        n.last = bus_address(Space::Memory, first + static_cast<uint32_t>(f.bytes) - 1);
        n.device = &f;
        return m.bus().map(n);
    }

    /// A stuck bit: the byte at physical `bad` reads (byte AND `and_mask`) OR `or_mask` (`ram`: as fault_over()).
    inline bool fault_at(ooe::emu::Machine &m, FaultyMemory &f, uint32_t bad, uint8_t and_mask, uint8_t or_mask,
                         bool ram = false)
    {
        f.bad = bad;
        f.and_mask = and_mask;
        f.or_mask = or_mask;
        return fault_over(m, f, bad, ram);
    }

    /// A north bridge revision 3 whose timebase is wrong in one way, for NB10 (hw/design.md, "The north bridge, revision 3"): mapped
    /// over the bridge's registers ($C680-$C6FF) after the machine is built, it passes every access through to the
    /// bridge (caught up to the cycle first: the bridge is timed and this isn't) but for its fault. Its IRQ is the
    /// bridge's own mapping's, which stays.
    /// - MssNotRestarted: MSS as the free-running millisecond count modulo 1,000, latched by SEC as the bridge's is,
    ///   never restarted by the DS3231's second. The chip's second starts at a phase of its own against the count
    ///   (437 ms here: the emulated chip, set at power-on, would otherwise start on a millisecond of the count's).
    /// - MsfNotClearedBy1: a 1 written to TBCTL's MSF leaves it set (OVR and MSIE as written).
    /// - HoleIgnoresRo: a write to HOLE loses its RO bit, so the hole takes writes whatever RO says.
    /// - MsfNeverSet: TBCTL reads with MSF clear, whatever the timebase does (a wait for MSF runs out: its time-out
    ///   is timed, test_bios_diag's MSFW case).
    struct BridgeFault : ooe::emu::Device
    {
        enum class Kind
        {
            MssNotRestarted,
            MsfNotClearedBy1,
            HoleIgnoresRo,
            MsfNeverSet,
        };
        ooe::emu::BackplaneBridge *bridge{nullptr};
        ooe::emu::Decoder *bus{nullptr};
        Kind kind{Kind::MssNotRestarted};
        uint16_t mss{0};

        size_t size() const override { return 0x80; }
        uint8_t read(uint32_t offset) override
        {
            bus->sync();
            const uint8_t v = bridge->read(offset);
            if (kind == Kind::MssNotRestarted)
            {
                if (offset == ooe::emu::BackplaneBridge::SEC)
                    mss = static_cast<uint16_t>((bridge->ms() + 437) % 1000);
                if (offset == ooe::emu::BackplaneBridge::MSSL)
                    return static_cast<uint8_t>(mss);
                if (offset == ooe::emu::BackplaneBridge::MSSH)
                    return static_cast<uint8_t>(mss >> 8);
            }
            if (kind == Kind::MsfNeverSet && offset == ooe::emu::BackplaneBridge::TBCTL)
                return static_cast<uint8_t>(v & ~ooe::emu::BackplaneBridge::TB_MSF);
            return v;
        }
        uint8_t peek(uint32_t offset) const override { return bridge->peek(offset); }
        void write(uint32_t offset, uint8_t data) override
        {
            bus->sync();
            if (kind == Kind::MsfNotClearedBy1 && offset == ooe::emu::BackplaneBridge::TBCTL)
                data = static_cast<uint8_t>(data & ~ooe::emu::BackplaneBridge::TB_MSF);
            if (kind == Kind::HoleIgnoresRo && offset == ooe::emu::BackplaneBridge::HOLE)
                data = static_cast<uint8_t>(data & ~ooe::emu::BackplaneBridge::HOLE_RO);
            bridge->write(offset, data);
        }
    };

    /// `f` over machine `m`'s north bridge registers, as fault `kind`. @return whether it could be mapped
    inline bool bridge_fault(ooe::emu::Machine &m, BridgeFault &f, BridgeFault::Kind kind)
    {
        f.bridge = m.find<ooe::emu::BackplaneBridge>();
        f.bus = &m.bus();
        f.kind = kind;
        if (!f.bridge)
            return false;
        m.bus().map(ooe::emu::Mapping{ooe::emu::bus_address(ooe::emu::Space::Io, ooe::emu::BackplaneBridge::REGISTERS),
                                      ooe::emu::bus_address(ooe::emu::Space::Io, ooe::emu::BackplaneBridge::REGISTERS + 0x7F),
                                      &f, ooe::emu::BackplaneBridge::MODULE});
        return true;
    }

    /// The serial card's fault, for stage 12's SR4: COM2's receiver loses bit 3, every byte RBR gives reading with
    /// it clear (the divisor latch, under DLAB, as it is). Over COM2's eight registers, the card's /WAIT kept;
    /// everything else of the card's is its own.
    struct SerialFault : ooe::emu::Device
    {
        ooe::emu::SerialCard *card{nullptr};
        ooe::emu::Decoder *bus{nullptr};
        bool active{true}; ///< (test API 0.8.0) false: COM2 as it is, the fault taken off

        size_t size() const override { return 8; }
        uint8_t read(uint32_t offset) override
        {
            bus->sync();
            uint8_t v = card->read(ooe::emu::SerialCard::COM2 + offset);
            if (active && offset == ooe::emu::UartChannel::RBR &&
                !(card->com(1).lcr() & ooe::emu::UartChannel::LCR_DLAB))
                v = static_cast<uint8_t>(v & ~0x08);
            return v;
        }
        uint8_t peek(uint32_t offset) const override { return card->peek(ooe::emu::SerialCard::COM2 + offset); }
        void write(uint32_t offset, uint8_t data) override
        {
            bus->sync();
            card->write(ooe::emu::SerialCard::COM2 + offset, data);
        }
    };

    /// `f` over machine `m`'s serial card's COM2. @return whether there is a card
    inline bool serial_fault(ooe::emu::Machine &m, SerialFault &f)
    {
        f.card = m.find<ooe::emu::SerialCard>();
        f.bus = &m.bus();
        if (!f.card)
            return false;
        m.bus().map(ooe::emu::Mapping{ooe::emu::bus_address(ooe::emu::Space::Io, 0x308),
                                      ooe::emu::bus_address(ooe::emu::Space::Io, 0x30F), &f,
                                      ooe::emu::SerialCard::MODULE, false, ooe::emu::SerialCard::WAIT});
        return true;
    }

    /// The sound card's faults (revision 3, the device), for stage 10: through the card's and its firmware's own
    /// test hooks (sound_card3.h, sound_fw.h), on machine `m`'s card. Each @return whether it has one.
    /// - never_ready: the firmware starts again and never comes up (READY stays clear).
    /// - selftest_bit: SELFTEST finds `parts` failing (its bits: 0 the store, 1 wave RAM, 2 the SIDs, 3 the codec's
    ///   loop).
    /// - dma_drops_a_byte: the `n`th byte DMA brings to DATA from now is lost on its way in.
    /// - dma_corrupts_a_byte: the `n`th byte DMA brings to DATA from now arrives with every bit flipped.
    /// - irq_dead: the card's interrupt line never pulls, whatever ISR and IEN say.
    inline bool never_ready(ooe::emu::Machine &m)
    {
        ooe::emu::SoundCard3 *c = m.find<ooe::emu::SoundCard3>();
        if (!c)
            return false;
        c->firmware().set_startup_ms(3600 * 1000); // an hour: past any test
        c->firmware().restart();
        return true;
    }
    inline bool selftest_bit(ooe::emu::Machine &m, uint8_t parts)
    {
        ooe::emu::SoundCard3 *c = m.find<ooe::emu::SoundCard3>();
        if (c)
            c->firmware().set_faults(parts);
        return c != nullptr;
    }
    inline bool dma_drops_a_byte(ooe::emu::Machine &m, uint64_t n)
    {
        ooe::emu::SoundCard3 *c = m.find<ooe::emu::SoundCard3>();
        if (c)
            c->set_dma_drop(n);
        return c != nullptr;
    }
    inline bool dma_corrupts_a_byte(ooe::emu::Machine &m, uint64_t n)
    {
        ooe::emu::SoundCard3 *c = m.find<ooe::emu::SoundCard3>();
        if (c)
            c->set_dma_corrupt(n);
        return c != nullptr;
    }
    inline bool irq_dead(ooe::emu::Machine &m)
    {
        ooe::emu::SoundCard3 *c = m.find<ooe::emu::SoundCard3>();
        if (c)
            c->set_irq_dead(true);
        return c != nullptr;
    }

    // ---- the OO-2's (test API 0.8.0): 24-bit, any size, any space ---------------------------------------------

    /// What an overlay covers: the mappings of its space (and the RAM under the top megabyte, Space::TopRam) as they
    /// were when it went on, the later winning, as the decoder finds them.
    class Under
    {
    public:
        void take(const ooe::emu::Decoder &bus)
        {
            maps_.clear();
            for (const ooe::emu::Mapping &m : bus.mappings())
                maps_.push_back(m);
        }
        /// The device answering bus address `where`, and its offset (a mapping larger than its device mirrors it,
        /// as the decoder's do), or nullptr.
        ooe::emu::Device *at(uint32_t where, uint32_t &offset) const
        {
            for (auto it = maps_.rbegin(); it != maps_.rend(); ++it)
            {
                if (where < it->first || where > it->last)
                    continue;
                offset = ooe::emu::offset_of(where) - ooe::emu::offset_of(it->first);
                const size_t size = it->device->size();
                if (size && offset >= size)
                    offset = static_cast<uint32_t>(offset % size);
                return it->device;
            }
            return nullptr;
        }
        /// The mapping answering `where`, for the overlay's own (its module and /WAIT), or nullptr.
        const ooe::emu::Mapping *mapping(uint32_t where) const
        {
            for (auto it = maps_.rbegin(); it != maps_.rend(); ++it)
                if (where >= it->first && where <= it->last)
                    return &*it;
            return nullptr;
        }

    private:
        std::vector<ooe::emu::Mapping> maps_;
    };

    /// The OO-2's overlays' common part: a block of `bytes` at bus address `first`, over what was there (Under),
    /// passing a cycle through with the device caught up as the decoder would (Scheduler::bring_up(), reschedule()).
    struct Overlay : ooe::emu::Device
    {
        ooe::emu::Decoder *bus{nullptr};
        Under under;
        uint32_t first{0};   ///< bus address (Space in bits 24-26)
        uint32_t bytes{0};
        bool active{true};   ///< false: the bus it covers, as it was

        size_t size() const override { return bytes; }
        uint8_t read(uint32_t offset) override { return pass_read(first + offset); }
        uint8_t peek(uint32_t offset) const override { return pass_peek(first + offset); }
        void write(uint32_t offset, uint8_t data) override { pass_write(first + offset, data); }
        void poke(uint32_t offset, uint8_t data) override { pass_poke(first + offset, data); }

    protected:
        uint8_t pass_read(uint32_t where)
        {
            uint32_t o = 0;
            ooe::emu::Device *d = under.at(where, o);
            if (!d)
                return ooe::emu::Decoder::UNMAPPED_READ;
            if (d->timed())
                bus->bring_up(*d);
            const uint8_t v = d->read(o);
            if (d->scheduled())
                bus->reschedule(*d);
            return v;
        }
        uint8_t pass_peek(uint32_t where) const
        {
            uint32_t o = 0;
            const ooe::emu::Device *d = under.at(where, o);
            return d ? d->peek(o) : ooe::emu::Decoder::UNMAPPED_READ;
        }
        void pass_write(uint32_t where, uint8_t data)
        {
            uint32_t o = 0;
            ooe::emu::Device *d = under.at(where, o);
            if (!d)
                return;
            if (d->timed())
                bus->bring_up(*d);
            d->write(o, data);
            if (d->scheduled())
                bus->reschedule(*d);
        }
        void pass_poke(uint32_t where, uint8_t data)
        {
            uint32_t o = 0;
            if (ooe::emu::Device *d = under.at(where, o))
                d->poke(o, data);
        }
    };

    /// `f` (its `bytes` set) over bus address `first` on machine `m`'s bus, over what is there now: its module and
    /// /WAIT the mapping's at `first` (an I/O register keeps its card's wait states), never wired to /IRQ or /DREQ
    /// (the device under it still is). @return whether it could be mapped
    inline bool overlay_over(ooe::emu::Machine &m, Overlay &f, uint32_t first)
    {
        using namespace ooe::emu;
        f.bus = &m.bus();
        f.under.take(m.bus());
        f.first = first;
        if (!f.bytes)
            return false;
        Mapping n;
        n.first = first;
        n.last = first + f.bytes - 1;
        n.device = &f;
        if (const Mapping *under = f.under.mapping(first))
        {
            n.module = under->module;
            n.wait = under->wait;
        }
        return m.bus().map(n);
    }

    /// Bytes with stuck bits: a read (v AND read_and) OR read_or, a write (d AND write_and) OR write_or.
    struct BitFault : Overlay
    {
        uint8_t read_and{0xFF}, read_or{0}, write_and{0xFF}, write_or{0};
        uint8_t read(uint32_t offset) override { return bits(pass_read(first + offset)); }
        uint8_t peek(uint32_t offset) const override { return bits(pass_peek(first + offset)); }
        void write(uint32_t offset, uint8_t data) override
        {
            pass_write(first + offset, active ? static_cast<uint8_t>((data & write_and) | write_or) : data);
        }
        uint8_t bits(uint8_t v) const { return active ? static_cast<uint8_t>((v & read_and) | read_or) : v; }
    };

    /// D8-D15 wrong on a word cycle only (a bus master's WIDE): the odd byte of a word read or written
    /// (v AND and_mask) OR or_mask. A word cycle is its two accesses, even then odd, in one bus cycle (the decoder's
    /// read_word() and write_word() reach the even address's mapping for both lanes, with now() unchanged between
    /// them); any other access is a byte cycle's and passes as it was. `first` and `bytes` even.
    struct WordLaneFault : Overlay
    {
        uint8_t and_mask{0xFF}, or_mask{0};
        uint8_t read(uint32_t offset) override
        {
            const uint8_t v = pass_read(first + offset);
            return word_odd(offset, read_even_, read_at_) ? lane(v) : v;
        }
        void write(uint32_t offset, uint8_t data) override
        {
            pass_write(first + offset, word_odd(offset, write_even_, write_at_) ? lane(data) : data);
        }

    private:
        uint8_t lane(uint8_t v) const { return static_cast<uint8_t>((v & and_mask) | or_mask); }
        /// An odd byte in the same bus cycle as the even one before it: a word's high lane. An even offset is noted.
        bool word_odd(uint32_t offset, uint32_t &even, uint64_t &at) const
        {
            const uint64_t now = bus->now();
            if (!(offset & 1))
            {
                even = offset;
                at = now;
                return false;
            }
            const bool word = active && even + 1 == offset && at == now;
            even = UINT32_MAX;
            return word;
        }
        mutable uint32_t read_even_{UINT32_MAX}, write_even_{UINT32_MAX};
        mutable uint64_t read_at_{0}, write_at_{0};
    };

    /// Address lines stuck or shorted: an address `a` in the block reaches (a AND and_mask) OR or_mask, then each
    /// shorted pair of lines reads as their AND (wired-AND), reads and writes alike. On the RAM card: a target at or
    /// past $F00000 is the RAM under the top megabyte (Space::TopRam), as the card decodes it.
    struct AddressFault : Overlay
    {
        uint32_t and_mask{0xFFFFFF}, or_mask{0};
        std::vector<std::pair<unsigned, unsigned>> shorts; ///< pairs of lines, A0-A23

        uint8_t read(uint32_t offset) override { return pass_read(target(first + offset)); }
        uint8_t peek(uint32_t offset) const override { return pass_peek(target(first + offset)); }
        void write(uint32_t offset, uint8_t data) override { pass_write(target(first + offset), data); }
        void poke(uint32_t offset, uint8_t data) override { pass_poke(target(first + offset), data); }

        /// Where bus address `where` goes.
        uint32_t target(uint32_t where) const
        {
            using namespace ooe::emu;
            if (!active)
                return where;
            uint32_t a = (offset_of(where) & and_mask) | or_mask;
            for (const auto &s : shorts)
            {
                const uint32_t both = (a >> s.first) & (a >> s.second) & 1u;
                a = (a & ~(1u << s.first) & ~(1u << s.second)) | both << s.first | both << s.second;
            }
            a &= PHYSICAL_SPACE - 1;
            const Space space = space_of(where);
            if (space == Space::Memory && a >= TOP_MEGABYTE)
                return bus_address(Space::TopRam, a);
            return bus_address(space, a);
        }
    };

    /// A floating bus where nothing answers: a read gives the last byte the 65816 fetched, its program bank's PC - 1
    /// (an absolute or long load's last operand byte; peek_long(), the CPU's view), a write goes nowhere.
    struct FloatingBus : Overlay
    {
        const ooe::emu::Registers816 *regs{nullptr};
        uint8_t read(uint32_t offset) override { return active ? last_fetched() : pass_read(first + offset); }
        uint8_t peek(uint32_t offset) const override { return active ? last_fetched() : pass_peek(first + offset); }
        void write(uint32_t offset, uint8_t data) override
        {
            if (!active)
                pass_write(first + offset, data);
        }
        void poke(uint32_t offset, uint8_t data) override
        {
            if (!active)
                pass_poke(first + offset, data);
        }
        uint8_t last_fetched() const
        {
            const uint32_t at = static_cast<uint32_t>(regs->pbr) << 16 | static_cast<uint16_t>(regs->pc - 1);
            return bus->peek_long(at);
        }
    };

    /// `f` over machine `m`'s serial card's COM2, wherever its block is (the OO-2's at $F86000 too): its module and
    /// /WAIT kept. @return whether there is a card
    inline bool serial_fault_on(ooe::emu::Machine &m, SerialFault &f)
    {
        using namespace ooe::emu;
        f.card = m.find<SerialCard>();
        f.bus = &m.bus();
        if (!f.card)
            return false;
        for (const Mapping &c : m.bus().mappings())
        {
            if (c.device != f.card || space_of(c.first) != Space::Io)
                continue;
            Mapping n = c;
            n.first = c.first + SerialCard::COM2;
            n.last = n.first + 7;
            n.device = &f;
            n.irq_wired = false;
            n.drq = Dreq::None;
            return m.bus().map(n);
        }
        return false;
    }
} // namespace ooe::test
