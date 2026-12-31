/**
 * @file dp_card.cpp
 * @brief The OO-2's device protocol's base (dp_card.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "dp_card.h"

#include "crc32.h"

#include <algorithm>
#include <cstring>

namespace ooe::emu
{
    namespace
    {
        constexpr uint32_t round4(uint32_t n) { return (n + 3u) & ~3u; }
        uint32_t get32(const uint8_t *p)
        {
            return static_cast<uint32_t>(p[0] | p[1] << 8 | p[2] << 16) | static_cast<uint32_t>(p[3]) << 24;
        }
        uint16_t get16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
        constexpr uint32_t FW_HEADER = 32;
    } // namespace

    DpCard::DpCard(const Identity &identity)
        : id_(identity), mem_(static_cast<size_t>(identity.memsize) * 0x10000u, 0)
    {
        fw_.slots[0] = FwSlot{SLOT_GOOD, id_.fw_major, id_.fw_minor, id_.fw_build, true};
        restart(true);
    }

    // ---- the registers ----------------------------------------------------------------------------------

    uint8_t DpCard::isr() const
    {
        uint8_t v = edges_;
        if (evt_head_ != evt_tail_)
            v |= dp::IRQ_EVT;
        if (own_irq())
            v |= dp::IRQ_OWN;
        return v;
    }

    bool DpCard::irq() const
    {
#ifdef EMU_FAULT_HOOKS
        if (irq_dead_)
            return false;
#endif
        return (isr() & ien_) != 0 || own_irq();
    }

    uint8_t DpCard::status() const
    {
        uint8_t v = 0;
        if (ready_)
            v |= dp::ST_READY;
        if (evt_head_ != evt_tail_)
            v |= dp::ST_EVT;
        if (transfer_open())
        {
            v |= dp::ST_XFER;
            if (xfer_.left)
                v |= dp::ST_DATA;
        }
        for (const Pending &p : waiting_)
            if (p.lost)
                v |= dp::ST_EVLOST;
        if (cmderr_)
            v |= dp::ST_CMDERR;
        if (flash_at_ != NO_EVENT)
            v |= dp::ST_FWBUSY;
        if (irq())
            v |= dp::ST_IRQ;
        return v;
    }

    uint8_t DpCard::proto_peek(uint32_t o) const
    {
        const FwSlot &run = fw_running_slot();
        switch (o)
        {
        case dp::MAGIC:
            return 0x44;
        case dp::MAGIC + 1:
            return 0x50;
        case dp::VERSION:
            return dp::VERSION_1;
        case dp::CLASS:
            return id_.cls;
        case dp::VENDOR:
            return static_cast<uint8_t>(id_.vendor);
        case dp::VENDOR + 1:
            return static_cast<uint8_t>(id_.vendor >> 8);
        case dp::DEVICE:
            return static_cast<uint8_t>(id_.device);
        case dp::DEVICE + 1:
            return static_cast<uint8_t>(id_.device >> 8);
        case dp::HWREV:
            return id_.hwrev;
        case dp::QUEUES:
            return 0x01;
        case dp::FWVER:
            return run.major;
        case dp::FWVER + 1:
            return run.minor;
        case dp::FWBUILD:
            return static_cast<uint8_t>(run.build);
        case dp::FWBUILD + 1:
            return static_cast<uint8_t>(run.build >> 8);
        case dp::FWSLOT:
            return fwslot();
        case dp::MEMSIZE:
            return static_cast<uint8_t>(id_.memsize);
        case dp::MEMSIZE + 1:
            return static_cast<uint8_t>(id_.memsize >> 8);
        case dp::TIME:
            return static_cast<uint8_t>(ms());
        case dp::TIME + 1:
        case dp::TIME + 2:
        case dp::TIME + 3:
            return static_cast<uint8_t>(latch_time_ >> (8 * (o - dp::TIME)));
        case dp::CTRL:
            return ctrl_ & dp::CTRL_DRQ; // the strobes read 0
        case dp::STATUS:
            return status();
        case dp::ERROR:
            return error_;
        case dp::IEN:
            return ien_;
        case dp::ISR:
            return isr();
        case dp::XDIR:
            return xfer_.dir;
        case dp::XTAG:
            return transfer_open() ? xfer_.tag : 0;
        case dp::XLEFT:
            return static_cast<uint8_t>(xfer_.left);
        case dp::XLEFT + 1:
        case dp::XLEFT + 2:
        case dp::XLEFT + 3:
            return static_cast<uint8_t>(latch_xleft_ >> (8 * (o - dp::XLEFT)));
        case dp::DATA:
        case dp::DATA + 1:
            return 0xFF; // a peek moves nothing
        case dp::CMDHEAD:
            return static_cast<uint8_t>(cmd_head_);
        case dp::CMDHEAD + 1:
            return static_cast<uint8_t>(cmd_head_ >> 8);
        case dp::CMDTAIL:
            return static_cast<uint8_t>(cmd_tail_);
        case dp::CMDTAIL + 1:
            return latch_tail_hi_;
        case dp::EVTHEAD:
            return static_cast<uint8_t>(evt_head_);
        case dp::EVTHEAD + 1:
            return latch_head_hi_;
        case dp::EVTTAIL:
            return static_cast<uint8_t>(evt_tail_);
        case dp::EVTTAIL + 1:
            return static_cast<uint8_t>(evt_tail_ >> 8);
        default:
            if (o >= dp::FEATURES && o < dp::FEATURES + 8)
                return id_.features[o - dp::FEATURES];
            return 0; // reserved
        }
    }

    uint8_t DpCard::peek(uint32_t offset) const
    {
        offset &= dp::BLOCK - 1;
        if (offset < dp::OWN_SIZE)
            return own_peek(offset);
        if (offset < dp::REGS_END)
        {
#ifdef EMU_FAULT_HOOKS
            if (offset == reg_fault_)
                return static_cast<uint8_t>((proto_peek(offset) & reg_and_) | reg_or_);
#endif
            return proto_peek(offset);
        }
        if (offset < dp::CMDRING)
            return 0;
        if (offset < dp::EVTRING)
            return cmd_[offset - dp::CMDRING];
        return evt_[offset - dp::EVTRING];
    }

    uint8_t DpCard::read(uint32_t offset)
    {
        offset &= dp::BLOCK - 1;
        if (offset < dp::OWN_SIZE)
            return own_read(offset);
        switch (offset)
        {
        case dp::TIME:
            latch_time_ = ms();
            return static_cast<uint8_t>(latch_time_);
        case dp::XLEFT:
            latch_xleft_ = xfer_.left;
            return static_cast<uint8_t>(latch_xleft_);
        case dp::CMDTAIL:
            latch_tail_hi_ = static_cast<uint8_t>(cmd_tail_ >> 8);
            return static_cast<uint8_t>(cmd_tail_);
        case dp::EVTHEAD:
            latch_head_hi_ = static_cast<uint8_t>(evt_head_ >> 8);
            return static_cast<uint8_t>(evt_head_);
        case dp::DATA:
        case dp::DATA + 1:
            return data_out();
        default:
            return peek(offset);
        }
    }

    void DpCard::write(uint32_t offset, uint8_t data)
    {
        offset &= dp::BLOCK - 1;
        if (offset < dp::OWN_SIZE)
            own_write(offset, data);
        else if (offset < dp::REGS_END)
            proto_write(offset, data);
        else if (offset >= dp::CMDRING && offset < dp::EVTRING)
            cmd_[offset - dp::CMDRING] = data;
        // reserved and the event ring: ignored
    }

    void DpCard::proto_write(uint32_t o, uint8_t data)
    {
        switch (o)
        {
        case dp::CTRL:
            ctrl_write(data);
            break;
        case dp::IEN:
            ien_ = data & (dp::IRQ_EVT | dp::IRQ_XDONE | dp::IRQ_CMDROOM | dp::IRQ_READY | dp::IRQ_CMDERR | dp::IRQ_OWN);
            break;
        case dp::ISR:
            edges_ &= static_cast<uint8_t>(~(data & 0x1E));
            break;
        case dp::DATA:
        case dp::DATA + 1:
            data_in(data);
            break;
        case dp::CMDHEAD:
            head_lo_ = data;
            break;
        case dp::CMDHEAD + 1:
        {
            const uint32_t v = head_lo_ | uint32_t{data} << 8;
            if (cmderr_)
                break;
            if (v >= dp::CMD_SIZE || (v & 3))
            {
                ring_error();
                break;
            }
            cmd_head_ = static_cast<uint16_t>(v);
            pump(); // the doorbell
            break;
        }
        case dp::EVTTAIL:
            tail_lo_ = data;
            break;
        case dp::EVTTAIL + 1:
        {
            const uint32_t v = (tail_lo_ | uint32_t{data} << 8) & (dp::EVT_SIZE - 1) & ~3u;
            evt_tail_ = static_cast<uint16_t>(v);
            flush();
            pump();
            break;
        }
        default:
            break; // read-only or reserved
        }
    }

    void DpCard::ctrl_write(uint8_t data)
    {
        ctrl_ = data & dp::CTRL_DRQ;
        if (data & dp::CTRL_RESET)
        {
            reset_card();
            return;
        }
        if (data & dp::CTRL_FWRESTART)
        {
            restart(false);
            return;
        }
        if ((data & dp::CTRL_XABORT) && transfer_open())
            close_transfer(dp::E_ABORTED);
    }

    void DpCard::bus_reset() { reset_card(); }

    // ---- the firmware's slots --------------------------------------------------------------------------

    const DpCard::FwSlot &DpCard::fw_running_slot() const { return fw_.slots[running_ & 1]; }

    uint8_t DpCard::fwslot() const
    {
        uint8_t v = running_ & 1;
        if (fw_.boot != running_)
            v |= dp::FW_PENDING;
        if (fellback_)
            v |= dp::FW_FELLBACK;
        return v;
    }

    void DpCard::come_up()
    {
        // The image marked to boot: kept if it comes up, or the other booted and it marked bad.
        const uint8_t b = fw_.boot & 1, other = b ^ 1;
        FwSlot &s = fw_.slots[b];
        fellback_ = false;
        if (s.state == SLOT_GOOD || (s.state == SLOT_TRIAL && s.comes_up))
        {
            s.state = SLOT_GOOD;
            running_ = b;
        }
        else
        {
            if (s.state == SLOT_TRIAL)
                s.state = SLOT_BAD;
            fw_.boot = other;
            running_ = other;
            fellback_ = true;
        }
        booted_ = true;
#ifdef EMU_FAULT_HOOKS
        if (never_ready_)
            return;
#endif
        ready_ = true;
        edges_ |= dp::IRQ_READY;
    }

    void DpCard::finish_flash()
    {
        flash_at_ = NO_EVENT;
        fw_.slots[flash_slot_index_] = flash_slot_;
        fw_.boot = flash_slot_index_;
        Pending p;
        p.kind = dp::EV_FWRESULT;
        p.tag = flash_tag_;
        p.status = 0;
        p.stamp = ms();
        p.data = {flash_slot_.major, flash_slot_.minor, static_cast<uint8_t>(flash_slot_.build),
                  static_cast<uint8_t>(flash_slot_.build >> 8)};
        post(std::move(p));
    }

    void DpCard::commit_image()
    {
        // Check what came: its header's magic, vendor, device, lengths and both CRCs.
        const uint8_t *h = image_.data();
        const size_t n = image_.size();
        bool ok = n >= FW_HEADER && h[0] == 'O' && h[1] == 'O' && h[2] == 'F' && h[3] == 'W' &&
                  get16(h + 4) == id_.vendor && get16(h + 6) == id_.device && h[8] == 1 &&
                  Crc32::of(h, 28) == get32(h + 28);
        if (ok)
        {
            const uint32_t body = get32(h + 16);
            ok = static_cast<size_t>(body) + FW_HEADER == n && Crc32::of(h + FW_HEADER, body) == get32(h + 20);
        }
        if (!ok)
        {
            Pending p;
            p.kind = dp::EV_FWRESULT;
            p.tag = flash_tag_;
            p.status = dp::E_FIRMWARE;
            p.stamp = ms();
            p.data = {0, 0, 0, 0};
            post(std::move(p));
            return;
        }
        flash_slot_ = FwSlot{SLOT_TRIAL, h[10], h[11], get16(h + 12), true};
        flash_slot_index_ = static_cast<uint8_t>((running_ & 1) ^ 1);
        flash_at_ = MS.time_of(MS.cycles_at(now_) + FLASH_MS);
    }

    // ---- reset, restart ----------------------------------------------------------------------------------

    void DpCard::reset_card()
    {
        abandon_transfer();
        cmd_head_ = cmd_tail_ = evt_head_ = evt_tail_ = 0;
        head_lo_ = tail_lo_ = 0;
        latch_tail_hi_ = latch_head_hi_ = 0;
        cmd_.fill(0);
        evt_.fill(0);
        waiting_.clear();
        cmderr_ = false;
        error_ = 0;
        ctrl_ = ien_ = edges_ = 0;
        mask_ = 0xFFFF;
        class_stop();
        class_reset();
    }

    void DpCard::restart(bool power)
    {
        reset_card();
        free_all();
        held_.clear();
        used_.clear();
        std::fill(mem_.begin(), mem_.end(), uint8_t{0});
        class_empty();
        image_.clear();
        image_whole_ = false;
        flash_at_ = NO_EVENT; // an update not yet written is dropped
        ready_ = false;
        booted_ = false;
        if (power)
            now_ = 0;
        ready_at_ = MS.time_of(MS.cycles_at(now_) + STARTUP_MS);
        reschedule();
    }

    // ---- time ------------------------------------------------------------------------------------------

    DpCard::Tick DpCard::base_next() const
    {
        Tick n = flash_at_;
        if (!booted_)
            n = std::min(n, ready_at_);
        return n;
    }

    DpCard::Tick DpCard::next_event() const { return std::min(base_next(), class_next_event()); }

    void DpCard::advance_to(Tick t)
    {
        for (;;)
        {
            const Tick b = base_next(), c = class_next_event();
            const Tick n = std::min(b, c);
            if (n == NO_EVENT || n > t)
                break;
            if (n > now_)
                now_ = n;
            if (b == n)
            {
                if (!booted_ && ready_at_ == n)
                {
                    come_up();
                    pump();
                }
                if (flash_at_ == n)
                    finish_flash();
            }
            else
                class_advance(n);
        }
        if (t > now_)
            now_ = t;
        class_advance(t);
    }

    // ---- the event ring --------------------------------------------------------------------------------

    uint32_t DpCard::evt_free() const
    {
        return dp::EVT_SIZE - ((evt_head_ - evt_tail_) & (dp::EVT_SIZE - 1)) - 4;
    }

    bool DpCard::evt_fits(size_t bytes) const
    {
        const uint32_t rec = round4(static_cast<uint32_t>(bytes));
        const uint32_t room = evt_free();
        if (evt_head_ + rec > dp::EVT_SIZE)
            return dp::EVT_SIZE - evt_head_ + rec <= room;
        return rec <= room;
    }

    void DpCard::evt_put(const Pending &p)
    {
        const uint32_t len = static_cast<uint32_t>(p.lost ? 2 : p.data.size());
        const uint32_t rec = round4(dp::ER_HDR + len);
        if (evt_head_ + rec > dp::EVT_SIZE)
        {
            evt_[evt_head_] = dp::WRAP;
            evt_head_ = 0;
        }
        uint8_t *r = &evt_[evt_head_];
        std::memset(r, 0, rec);
        r[0] = p.kind;
        r[1] = static_cast<uint8_t>(len);
        r[2] = p.tag;
        r[3] = p.status;
        r[4] = static_cast<uint8_t>(p.stamp);
        r[5] = static_cast<uint8_t>(p.stamp >> 8);
        r[6] = static_cast<uint8_t>(p.stamp >> 16);
        r[7] = static_cast<uint8_t>(p.stamp >> 24);
        if (p.lost)
        {
            r[8] = static_cast<uint8_t>(p.count);
            r[9] = static_cast<uint8_t>(p.count >> 8);
        }
        else if (len)
            std::memcpy(r + dp::ER_HDR, p.data.data(), len);
        evt_head_ = static_cast<uint16_t>((evt_head_ + rec) & (dp::EVT_SIZE - 1));
    }

    void DpCard::flush()
    {
        while (!waiting_.empty())
        {
            const Pending &p = waiting_.front();
            if (!evt_fits(dp::ER_HDR + (p.lost ? 2 : p.data.size())))
                break;
            evt_put(p);
            waiting_.pop_front();
        }
    }

    void DpCard::post(Pending p)
    {
        if (deferring_)
        {
            deferred_.push_back(Deferred{std::move(p), false});
            return;
        }
        waiting_.push_back(std::move(p));
        flush();
    }

    void DpCard::post_class_event(uint8_t kind, uint8_t tag, uint8_t status_v, const std::vector<uint8_t> &payload)
    {
        if (deferring_) // a command's own events follow its reply
        {
            Pending p;
            p.kind = kind;
            p.tag = tag;
            p.status = status_v;
            p.stamp = ms();
            p.data = payload;
            deferred_.push_back(Deferred{std::move(p), true});
            return;
        }
        if (kind >= 0x20 && !((mask_ >> (kind >> 4)) & 1))
        {
            ++masked_;
            return; // left out by EVENTS: counted, not queued
        }
        if (!waiting_.empty() || !evt_fits(dp::ER_HDR + payload.size()))
        {
            // Dropped: counted, and a LOST in its place when room comes.
            if (waiting_.empty() || !waiting_.back().lost)
            {
                Pending l;
                l.kind = dp::EV_LOST;
                l.lost = true;
                waiting_.push_back(l);
            }
            Pending &l = waiting_.back();
            if (l.count < 0xFFFF)
                ++l.count;
            l.stamp = ms();
            return;
        }
        Pending p;
        p.kind = kind;
        p.tag = tag;
        p.status = status_v;
        p.stamp = ms();
        p.data = payload;
        evt_put(p);
    }

    // ---- the command ring ------------------------------------------------------------------------------

    void DpCard::ring_error()
    {
        cmderr_ = true;
        error_ = dp::E_RING;
        edges_ |= dp::IRQ_CMDERR;
    }

    int DpCard::protocol_args(uint8_t op) const
    {
        switch (op)
        {
        case dp::NOP:
        case dp::IDENTIFY:
        case dp::STOP:
        case dp::FREEALL:
        case dp::FW_COMMIT:
        case dp::MEM_INFO:
            return 0;
        case dp::EVENTS:
        case dp::MEM_FREE:
        case dp::MEM_HOST:
        case dp::MEM_UNMAP:
            return 2;
        case dp::SELFTEST:
        case dp::FW_BEGIN:
            return 4;
        case dp::MEM_ALLOC:
            return 8;
        case dp::CHECKSUM:
        case dp::MEM_WRITE:
        case dp::MEM_READ:
            return 10;
        case dp::MEM_FILL:
            return 13;
        case dp::MEM_COPY:
            return 16;
        default:
            return -1;
        }
    }

    unsigned DpCard::results_of(const Command &c) const
    {
        switch (c.op)
        {
        case dp::IDENTIFY:
            return dp::IDENT_LEN;
        case dp::SELFTEST:
        case dp::CHECKSUM:
            return 8;
        case dp::MEM_ALLOC:
            return 4;
        case dp::MEM_INFO:
            return 16;
        case dp::MEM_HOST:
            return 7;
        default:
            return c.op >= 0x20 ? class_results(c.op) : 0;
        }
    }

    void DpCard::names(const Command &c, std::vector<uint16_t> &out) const
    {
        switch (c.op)
        {
        case dp::CHECKSUM:
        case dp::MEM_FREE:
        case dp::MEM_WRITE:
        case dp::MEM_READ:
        case dp::MEM_FILL:
        case dp::MEM_HOST:
        case dp::MEM_UNMAP:
            out.push_back(c.u16(0));
            break;
        case dp::MEM_COPY:
            out.push_back(c.u16(0));
            out.push_back(c.u16(6));
            break;
        default:
            if (c.op >= 0x20 && c.op < 0xF0)
                class_names(c, out);
            break;
        }
    }

    void DpCard::pump()
    {
        if (pumping_)
            return; // a command's own effects (a transfer closed inside it) come back here
        pumping_ = true;
        while (!cmderr_ && cmd_tail_ != cmd_head_)
        {
            uint32_t t = cmd_tail_;
            if (cmd_[t] == dp::WRAP)
            {
                t = 0;
                if (t == cmd_head_)
                {
                    cmd_tail_ = 0;
                    break;
                }
            }
            const uint32_t avail = cmd_head_ >= t ? cmd_head_ - t : dp::CMD_SIZE - t;
            if (avail < dp::CR_HDR)
            {
                ring_error();
                break;
            }
            Command c;
            c.op = cmd_[t];
            c.len = cmd_[t + 1];
            c.tag = cmd_[t + 2];
            c.flags = cmd_[t + 3];
            const uint32_t rec = round4(dp::CR_HDR + c.len);
            if (c.len > dp::ARGS_MAX || rec > avail)
            {
                ring_error();
                break;
            }
            std::memcpy(c.args.data(), &cmd_[t + dp::CR_HDR], c.len);

            // What it waits for: room for its reply, the open transfer.
            if (!waiting_.empty() || !evt_fits(dp::ER_HDR + results_of(c)))
                break;
            if (transfer_open())
            {
                bool wait = (c.flags & dp::CF_FENCE) || c.op == dp::MEM_WRITE || c.op == dp::MEM_READ ||
                            c.op == dp::FW_BEGIN || (c.op >= 0x20 && c.op < 0xF0 && class_opens(c.op));
                std::vector<uint16_t> named;
                names(c, named);
                for (uint16_t h : named)
                    wait = wait || (xfer_.handle && h == xfer_.handle);
                if (wait)
                    break;
            }
            const uint32_t before = (cmd_head_ - cmd_tail_) & (dp::CMD_SIZE - 1);
            Reply r;
            Outcome o = Outcome::Done;
            deferring_ = true;
            if (!ready_)
                r.status = dp::E_NOTREADY;
            else
                execute(c, r, o);
            deferring_ = false;
            std::vector<Deferred> after;
            after.swap(deferred_);
            if (o == Outcome::Wait)
            {
                for (Deferred &d : after) // a waiting command posts nothing it needs its reply before
                    d.cls ? post_class_event(d.p.kind, d.p.tag, d.p.status, d.p.data) : post(std::move(d.p));
                break;
            }
            cmd_tail_ = static_cast<uint16_t>((t + rec) & (dp::CMD_SIZE - 1));
            // CMDROOM: taken when the ring was too full for the longest record.
            if (dp::CMD_SIZE - before - 4 < dp::REC_MAX)
                edges_ |= dp::IRQ_CMDROOM;
            if (r.status || !(c.flags & dp::CF_QUIET))
            {
                Pending p;
                p.kind = dp::EV_REPLY;
                p.tag = c.tag;
                p.status = r.status;
                p.stamp = ms();
                if (!r.status || (c.op >= 0x20 && c.op < 0xF0 && class_results_with_error(c.op)))
                    p.data = std::move(r.data);
                p.data.resize(std::min<size_t>(p.data.size(), dp::PAYLOAD_MAX));
                evt_put(p); // its room was kept
            }
            for (Deferred &d : after) // what the command caused, after its reply
                d.cls ? post_class_event(d.p.kind, d.p.tag, d.p.status, d.p.data) : post(std::move(d.p));
        }
        pumping_ = false;
    }

    bool DpCard::execute(const Command &c, Reply &r, Outcome &o)
    {
        const int known = c.op < 0x20 ? protocol_args(c.op) : c.op < 0xF0 ? class_args(c.op) : -1;
        if (known < 0)
        {
            r.status = dp::E_UNKNOWN;
            return false;
        }
        if (c.len > known)
        {
            r.status = dp::E_LENGTH;
            return false;
        }
        // Naming a handle the host holds hands it back to the card.
        std::vector<uint16_t> named;
        names(c, named);
        for (uint16_t h : named)
            if (Handle *p = find_handle(h))
                p->held = false;
        o = c.op < 0x20 ? protocol_command(c, r) : class_command(c, r);
        stick_cell(); // a command that wrote card memory (a fill, a copy) wrote the bad cell too
        return true;
    }

    DpCard::Outcome DpCard::protocol_command(const Command &c, Reply &r)
    {
        using namespace dp;
        switch (c.op)
        {
        case NOP:
            break;
        case IDENTIFY:
        {
            std::array<uint8_t, IDENT_LEN> b{};
            const FwSlot &run = fw_running_slot(), &other = fw_.slots[(running_ & 1) ^ 1];
            b[0] = static_cast<uint8_t>(id_.vendor);
            b[1] = static_cast<uint8_t>(id_.vendor >> 8);
            b[2] = static_cast<uint8_t>(id_.device);
            b[3] = static_cast<uint8_t>(id_.device >> 8);
            b[4] = id_.cls;
            b[5] = id_.hwrev;
            b[6] = VERSION_1;
            b[7] = 0x01;
            b[8] = run.major;
            b[9] = run.minor;
            b[10] = static_cast<uint8_t>(run.build);
            b[11] = static_cast<uint8_t>(run.build >> 8);
            b[12] = fwslot();
            b[13] = other.state;
            b[14] = other.major;
            b[15] = other.minor;
            const uint32_t memsize = id_.memsize;
            b[16] = static_cast<uint8_t>(memsize);
            b[17] = static_cast<uint8_t>(memsize >> 8);
            std::copy(id_.features.begin(), id_.features.end(), b.begin() + 20);
            const uint32_t fr = free_bytes();
            for (unsigned i = 0; i < 4; ++i)
                b[28 + i] = static_cast<uint8_t>(fr >> (8 * i));
            for (size_t i = 0; i < id_.name.size() && i < 24; ++i)
                b[32 + i] = static_cast<uint8_t>(id_.name[i]);
            // +56-63 the serial: the emulator's card has none (0)
#ifdef EMU_FAULT_HOOKS
            if (ident_index_ < b.size())
                b[ident_index_] = static_cast<uint8_t>(b[ident_index_] ^ ident_xor_);
#endif
            r.data.assign(b.begin(), b.end());
            break;
        }
        case STOP:
            if (transfer_open())
                close_transfer(E_ABORTED);
            class_stop();
            break;
        case FREEALL:
            if (transfer_open())
                close_transfer(E_ABORTED);
            class_stop();
            if (class_stopping())
                return Outcome::Wait; // the class's work still runs on memory it names: free once it stops
            class_free_all();
            free_all();
            break;
        case EVENTS:
            mask_ = c.u16(0);
            break;
        case SELFTEST:
        {
            const uint32_t tested = class_selftest(c.u32(0)) & c.u32(0);
            uint32_t failed = 0;
#ifdef EMU_FAULT_HOOKS
            failed = tested & faults_;
#endif
            r.u32(tested);
            r.u32(failed);
            break;
        }
        case CHECKSUM:
        {
            const Handle *h = find_handle(c.u16(0));
            if (!h)
            {
                r.status = E_HANDLE;
                break;
            }
            const uint32_t off = c.u32(2);
            uint32_t len = c.u32(6);
            if (off > h->size)
            {
                r.status = E_RANGE;
                break;
            }
            if (!len)
            {
                const uint32_t whole = std::min(class_extent(c.u16(0), h->size), h->size);
                len = off < whole ? whole - off : 0;
            }
            if (!in_range(*h, off, len))
            {
                r.status = E_RANGE;
                break;
            }
            r.u32(Crc32::of(mem_.data() + h->addr + off, len));
            r.u32(len);
            break;
        }
        case FW_BEGIN:
        {
            if (!(id_.features[0] & F_FWUPDATE))
            {
                r.status = E_UNKNOWN;
                break;
            }
            if (flash_at_ != NO_EVENT)
            {
                r.status = E_BUSY;
                break;
            }
            const uint32_t n = c.u32(0);
            if (n < FW_HEADER || n > FW_MAX)
            {
                r.status = E_PARAM;
                break;
            }
            image_.assign(n, 0);
            image_whole_ = false;
            Transfer &x = xfer_;
            x = Transfer{};
            x.dir = X_IN;
            x.tag = c.tag;
            x.op = c.op;
            x.left = n;
            x.firmware = true;
            break;
        }
        case FW_COMMIT:
            if (!(id_.features[0] & F_FWUPDATE))
            {
                r.status = E_UNKNOWN;
                break;
            }
            if (flash_at_ != NO_EVENT)
            {
                r.status = E_BUSY;
                break;
            }
            if (!image_whole_)
            {
                r.status = E_STATE;
                break;
            }
            flash_tag_ = c.tag;
            commit_image();
            image_.clear();
            image_whole_ = false;
            break;
        case MEM_ALLOC:
        {
            Handle *h = nullptr;
            if ((r.status = class_alloc_refused(c.u16(0))) != 0)
                break;
            r.status = allocate(c.u16(0), c.u32(2), c.args[6], h);
            if (!r.status)
                r.u32(h->size);
            break;
        }
        case MEM_FREE:
            if (!find_handle(c.u16(0)))
                r.status = E_HANDLE;
            else if ((r.status = class_free_refused(c.u16(0))) == 0)
                free_handle(c.u16(0));
            break;
        case MEM_INFO:
        {
            const uint32_t total = static_cast<uint32_t>(mem_.size()) - id_.reserved;
            r.u32(total);
            r.u32(free_bytes());
            r.u32(largest_hole());
            r.u16(static_cast<uint32_t>(handles_.size()));
            r.u16(0xFFFF);
            break;
        }
        case MEM_WRITE:
        case MEM_READ:
        {
            if (c.op == MEM_READ && !(id_.features[0] & F_READ))
            {
                r.status = E_UNKNOWN;
                break;
            }
            const Handle *h = find_handle(c.u16(0));
            if (!h)
            {
                r.status = E_HANDLE;
                break;
            }
            const uint32_t off = c.u32(2), len = c.u32(6);
            if (!len)
            {
                r.status = E_PARAM;
                break;
            }
            if (c.op == MEM_WRITE)
                if (const uint8_t refused = class_write_refused(c.u16(0)))
                {
                    r.status = refused;
                    break;
                }
            if (!in_range(*h, off, len))
            {
                r.status = E_RANGE;
                break;
            }
            open_transfer(c, c.op == MEM_WRITE ? X_IN : X_OUT, {Span{h->addr + off, len}}, c.u16(0));
            break;
        }
        case MEM_COPY:
        {
            const Handle *s = find_handle(c.u16(0)), *d = find_handle(c.u16(6));
            if (!s || !d)
            {
                r.status = E_HANDLE;
                break;
            }
            if (const uint8_t refused = class_write_refused(c.u16(6)))
            {
                r.status = refused;
                break;
            }
            const uint32_t so = c.u32(2), dof = c.u32(8), len = c.u32(12);
            if (!in_range(*s, so, len) || !in_range(*d, dof, len))
            {
                r.status = E_RANGE;
                break;
            }
            std::memmove(mem_.data() + d->addr + dof, mem_.data() + s->addr + so, len);
            break;
        }
        case MEM_FILL:
        {
            const Handle *h = find_handle(c.u16(0));
            if (!h)
            {
                r.status = E_HANDLE;
                break;
            }
            if (const uint8_t refused = class_write_refused(c.u16(0)))
            {
                r.status = refused;
                break;
            }
            const uint32_t off = c.u32(2), len = c.u32(6);
            const uint8_t unit = c.args[10];
            if ((unit != 1 && unit != 2) || (unit == 2 && (len & 1)))
            {
                r.status = E_PARAM;
                break;
            }
            if (!in_range(*h, off, len))
            {
                r.status = E_RANGE;
                break;
            }
            uint8_t *p = mem_.data() + h->addr + off;
            for (uint32_t i = 0; i < len; ++i)
                p[i] = unit == 1 ? c.args[11] : c.args[11 + (i & 1)];
            break;
        }
        case MEM_HOST:
        {
            if (!id_.run_size)
            {
                r.status = E_UNKNOWN;
                break;
            }
            Handle *h = find_handle(c.u16(0));
            if (!h)
            {
                r.status = E_HANDLE;
                break;
            }
            const uint32_t run_end = id_.run_base + id_.run_size;
            // BANK (oo-2 issue 36): only at a 64 KB boundary of the run, never elsewhere.
            const uint32_t align = h->bank ? BANK_SIZE : 1;
            if (h->addr < id_.run_base || h->addr + h->size > run_end || aperture_offset(h->addr) % align)
            {
                uint32_t at = 0;
                if (!find_hole(id_.run_base, run_end, h->size, at, align))
                {
                    r.status = E_APERTURE;
                    break;
                }
                move_handle(*h, at);
            }
            h->held = true;
            const uint32_t a = id_.aperture_at + aperture_offset(h->addr);
            r.u8(static_cast<uint8_t>(a));
            r.u8(static_cast<uint8_t>(a >> 8));
            r.u8(static_cast<uint8_t>(a >> 16));
            r.u32(h->size);
            break;
        }
        case MEM_UNMAP:
        {
            if (!id_.run_size)
            {
                r.status = E_UNKNOWN;
                break;
            }
            Handle *h = find_handle(c.u16(0));
            if (!h)
            {
                r.status = E_HANDLE;
                break;
            }
            h->held = false;
            // Out of the run if there is room elsewhere, so the run's room is the host's again.
            const uint32_t run_end = id_.run_base + id_.run_size, limit = static_cast<uint32_t>(mem_.size()) - id_.reserved;
            uint32_t at = 0;
            if (h->addr >= id_.run_base && h->addr < run_end && find_hole(run_end, limit, h->size, at))
                move_handle(*h, at);
            break;
        }
        default:
            r.status = E_UNKNOWN;
            break;
        }
        return Outcome::Done;
    }

    // ---- transfers -------------------------------------------------------------------------------------

    void DpCard::open_transfer(const Command &c, uint8_t dir, std::vector<Span> spans, uint16_t h)
    {
        Transfer &x = xfer_;
        x = Transfer{};
        x.dir = dir;
        x.tag = c.tag;
        x.op = c.op;
        x.handle = h;
        x.spans = std::move(spans);
        for (const Span &s : x.spans)
            x.left += s.len;
        while (x.span < x.spans.size() && !x.spans[x.span].len)
            ++x.span;
        if (!x.left)
            close_transfer(0);
    }

    void DpCard::open_transfer_into(const Command &c, std::vector<uint8_t> &into)
    {
        Transfer &x = xfer_;
        x = Transfer{};
        x.dir = dp::X_IN;
        x.tag = c.tag;
        x.op = c.op;
        x.into = &into;
        x.left = static_cast<uint32_t>(into.size());
        if (!x.left)
            close_transfer(0);
    }

    void DpCard::transfer_byte_done()
    {
        Transfer &x = xfer_;
        --x.left;
        ++x.moved;
        if (!x.firmware && !x.into)
        {
            ++x.at;
            while (x.span < x.spans.size() && x.at >= x.spans[x.span].len)
            {
                ++x.span;
                x.at = 0;
            }
        }
        if (!x.left)
        {
            edges_ |= dp::IRQ_XDONE;
            close_transfer(0);
        }
    }

    void DpCard::data_in(uint8_t b)
    {
        Transfer &x = xfer_;
        if (x.dir != dp::X_IN || !x.left)
            return; // dropped
        if (x.firmware)
            image_[x.moved] = b;
        else if (x.into)
            (*x.into)[x.moved] = b;
        else
        {
            const uint32_t a = x.spans[x.span].addr + x.at;
            if (a < mem_.size())
                mem_[a] = b;
            stick_cell();
        }
        transfer_byte_done();
    }

    uint8_t DpCard::data_out()
    {
        Transfer &x = xfer_;
        if (x.dir != dp::X_OUT || !x.left)
            return 0xFF;
        const uint32_t a = x.spans[x.span].addr + x.at;
        const uint8_t b = a < mem_.size() ? mem_[a] : 0xFF;
        transfer_byte_done();
        return b;
    }

    void DpCard::close_transfer(uint8_t st)
    {
        const Transfer x = xfer_;
        xfer_ = Transfer{};
        std::vector<uint8_t> more;
        if (x.firmware)
        {
            image_whole_ = st == 0;
            if (st)
                image_.clear();
        }
        else if (x.op >= 0x20)
        {
            class_transfer_result(x.op, x.handle, st, more);
            class_transfer_done(x.op, x.handle, st);
        }
        Pending p;
        p.kind = dp::EV_XFERDONE;
        p.tag = x.tag;
        p.status = st;
        p.stamp = ms();
        p.data = {static_cast<uint8_t>(x.moved), static_cast<uint8_t>(x.moved >> 8), static_cast<uint8_t>(x.moved >> 16),
                  static_cast<uint8_t>(x.moved >> 24)};
        p.data.insert(p.data.end(), more.begin(), more.end());
        post(std::move(p));
        pump(); // what waited for it
    }

    void DpCard::abandon_transfer()
    {
        if (xfer_.firmware)
            image_.clear();
        xfer_ = Transfer{};
    }

    bool DpCard::drq() const
    {
        return (ctrl_ & dp::CTRL_DRQ) && transfer_open() && xfer_.left;
    }

    uint8_t DpCard::dack_read(bool tc)
    {
        (void)tc;
        return data_out();
    }

    void DpCard::dack_write(uint8_t data, bool tc)
    {
        (void)tc;
        data_in(data);
    }

    uint16_t DpCard::dack_read_word(bool tc)
    {
        (void)tc;
        if (!(id_.features[0] & dp::F_WIDE))
            return static_cast<uint16_t>(0xFF00u | data_out());
        const uint8_t lo = data_out();
        const uint8_t hi = data_out();
        return static_cast<uint16_t>(lo | hi << 8);
    }

    void DpCard::dack_write_word(uint16_t data, bool tc)
    {
        (void)tc;
        data_in(static_cast<uint8_t>(data));
        if (id_.features[0] & dp::F_WIDE)
            data_in(static_cast<uint8_t>(data >> 8));
    }

    // ---- card memory -----------------------------------------------------------------------------------

    DpCard::Handle *DpCard::find_handle(uint16_t h)
    {
        auto it = handles_.find(h);
        return it == handles_.end() ? nullptr : &it->second;
    }

    const DpCard::Handle *DpCard::handle(uint16_t h) const
    {
        auto it = handles_.find(h);
        return it == handles_.end() ? nullptr : &it->second;
    }

    bool DpCard::find_hole(uint32_t lo, uint32_t hi, uint32_t size, uint32_t &at, uint32_t align) const
    {
        auto up = [lo, align](uint64_t x) { return lo + ((x - lo + align - 1) & ~uint64_t{align - 1}); };
        uint64_t cur = up(lo);
        for (const auto &[a, n] : used_)
        {
            if (a + n <= cur)
                continue;
            if (a >= hi)
                break;
            if (a >= cur && a - cur >= size)
            {
                at = static_cast<uint32_t>(cur);
                return true;
            }
            cur = up(std::max<uint64_t>(cur, uint64_t{a} + n));
        }
        if (cur < hi && hi - cur >= size)
        {
            at = static_cast<uint32_t>(cur);
            return true;
        }
        return false;
    }

    uint8_t DpCard::allocate(uint16_t h, uint32_t size, uint8_t flags, Handle *&out)
    {
        if (!h || handles_.count(h))
            return dp::E_HANDLE;
        if (!size || size > mem_.size())
            return dp::E_PARAM;
        const bool bank = id_.bank && (flags & dp::MA_BANK); // BANK, where the class takes it, implies MAPPABLE
        if (bank)
            flags |= dp::MA_MAPPABLE;
        if ((flags & dp::MA_MAPPABLE) && !id_.run_size)
            return dp::E_PARAM;
        size = (size + id_.unit - 1) & ~(id_.unit - 1);
        const uint32_t limit = static_cast<uint32_t>(mem_.size()) - id_.reserved;
        const uint32_t run_lo = id_.run_base, run_hi = id_.run_base + id_.run_size;
        uint32_t at = 0;
        bool found;
        if (bank) // at a bank's start in the run if one has room, else outside it, never in the run's other room
            found = find_hole(run_lo, run_hi, size, at, BANK_SIZE) ||
                    (run_hi < limit && find_hole(run_hi, limit, size, at)) || find_hole(0, limit, size, at);
        else if (flags & dp::MA_MAPPABLE) // in the run if it has room, else anywhere (MEM_HOST moves it)
            found = find_hole(run_lo, run_hi, size, at) || find_hole(0, limit, size, at);
        else // outside the run first, keeping it for surfaces
            found = (run_hi < limit && find_hole(run_hi, limit, size, at)) || find_hole(0, limit, size, at);
        if (!found)
            return dp::E_MEMORY;
        Handle n;
        n.addr = at;
        n.size = size;
        n.mappable = flags & dp::MA_MAPPABLE;
        n.bank = bank;
        used_[at] = size;
        if (flags & dp::MA_CLEAR)
            std::fill_n(mem_.data() + at, size, uint8_t{0});
        out = &(handles_[h] = n);
        return 0;
    }

    void DpCard::free_extent(uint32_t addr, uint32_t size)
    {
        if (class_holds(addr, size))
            held_[addr] = size; // still shown: kept until the class lets go
        else
            used_.erase(addr);
    }

    void DpCard::move_handle(Handle &h, uint32_t to)
    {
        std::memmove(mem_.data() + to, mem_.data() + h.addr, h.size);
        used_[to] = h.size;
        free_extent(h.addr, h.size);
        h.addr = to;
    }

    void DpCard::free_handle(uint16_t h)
    {
        auto it = handles_.find(h);
        if (it == handles_.end())
            return;
        class_free(h);
        it = handles_.find(h); // the class may have let go of others
        if (it == handles_.end())
            return;
        free_extent(it->second.addr, it->second.size);
        handles_.erase(it);
    }

    void DpCard::free_all()
    {
        std::vector<uint16_t> names;
        for (const auto &[n, h] : handles_)
            names.push_back(n);
        for (const uint16_t n : names)
            class_free(n);
        for (auto &[n, h] : handles_)
            free_extent(h.addr, h.size);
        handles_.clear();
    }

    void DpCard::release_held()
    {
        for (auto it = held_.begin(); it != held_.end();)
        {
            if (!class_holds(it->first, it->second))
            {
                used_.erase(it->first);
                it = held_.erase(it);
            }
            else
                ++it;
        }
    }

    uint32_t DpCard::free_bytes() const
    {
        uint32_t used = 0;
        for (const auto &[a, n] : used_)
            used += n;
        const uint32_t total = static_cast<uint32_t>(mem_.size()) - id_.reserved;
        return used >= total ? 0 : total - used;
    }

    uint32_t DpCard::largest_hole() const
    {
        const uint32_t limit = static_cast<uint32_t>(mem_.size()) - id_.reserved;
        uint32_t best = 0, cur = 0;
        for (const auto &[a, n] : used_)
        {
            if (a > cur)
                best = std::max(best, a - cur);
            cur = std::max(cur, a + n);
        }
        if (limit > cur)
            best = std::max(best, limit - cur);
        return best;
    }

    std::vector<uint8_t> DpCard::handle_read(uint16_t h, uint32_t offset, size_t n) const
    {
        const Handle *p = handle(h);
        if (!p || !in_range(*p, offset, static_cast<uint32_t>(n)))
            return {};
        const uint8_t *from = mem_.data() + p->addr + offset;
        return std::vector<uint8_t>(from, from + n);
    }

    bool DpCard::handle_write(uint16_t h, uint32_t offset, const std::vector<uint8_t> &bytes)
    {
        const Handle *p = handle(h);
        if (!p || !in_range(*p, offset, static_cast<uint32_t>(bytes.size())))
            return false;
        std::copy(bytes.begin(), bytes.end(), mem_.data() + p->addr + offset);
        stick_cell();
        return true;
    }

    // ---- the host's side, for tests ----------------------------------------------------------------------

    bool DpCard::host_send(const std::vector<uint8_t> &record)
    {
        catch_up_self();
        if (record.size() < dp::CR_HDR || record[1] > dp::ARGS_MAX || record.size() > dp::CR_HDR + record[1])
            return false;
        const uint32_t rec = round4(dp::CR_HDR + record[1]);
        const uint32_t room = dp::CMD_SIZE - ((cmd_head_ - cmd_tail_) & (dp::CMD_SIZE - 1)) - 4;
        uint32_t head = cmd_head_;
        const bool wrap = head + rec > dp::CMD_SIZE;
        if ((wrap ? dp::CMD_SIZE - head + rec : rec) > room)
            return false;
        if (wrap)
        {
            cmd_[head] = dp::WRAP;
            head = 0;
        }
        std::fill_n(cmd_.data() + head, rec, uint8_t{0});
        std::copy(record.begin(), record.end(), cmd_.data() + head);
        head = (head + rec) & (dp::CMD_SIZE - 1);
        write(dp::CMDHEAD, static_cast<uint8_t>(head));
        write(dp::CMDHEAD + 1, static_cast<uint8_t>(head >> 8));
        reschedule();
        return true;
    }

    bool DpCard::host_command(uint8_t op, uint8_t tag, const std::vector<uint8_t> &args, uint8_t flags)
    {
        if (args.size() > dp::ARGS_MAX)
            return false;
        std::vector<uint8_t> r{op, static_cast<uint8_t>(args.size()), tag, flags};
        r.insert(r.end(), args.begin(), args.end());
        return host_send(r);
    }

    std::vector<DpCard::Event> DpCard::host_events()
    {
        catch_up_self();
        std::vector<Event> out;
        uint32_t t = evt_tail_;
        while (t != evt_head_)
        {
            if (evt_[t] == dp::WRAP)
            {
                t = 0;
                continue;
            }
            const uint8_t *r = &evt_[t];
            Event e;
            e.kind = r[0];
            e.tag = r[2];
            e.status = r[3];
            e.stamp = get32(r + 4);
            e.data.assign(r + dp::ER_HDR, r + dp::ER_HDR + r[1]);
            out.push_back(std::move(e));
            t = (t + round4(dp::ER_HDR + r[1])) & (dp::EVT_SIZE - 1);
        }
        write(dp::EVTTAIL, static_cast<uint8_t>(t));
        write(dp::EVTTAIL + 1, static_cast<uint8_t>(t >> 8));
        reschedule();
        return out;
    }
} // namespace ooe::emu
