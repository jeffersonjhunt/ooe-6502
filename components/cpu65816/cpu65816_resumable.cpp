/**
 * @file cpu65816_resumable.cpp
 * @brief CpuPair's resumable W65C816S (cpu65816_resumable.h): its cycles, its arena, and the instructions as coroutines.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "cpu65816_resumable.h"

#include <memory>

#include "cpu65816_detail.h"
#include "cpu_pair.h"

namespace ooe::emu
{
    namespace resumable
    {
        namespace
        {
            /// Before each frame: its core (nullptr: from the heap) and its bytes in the arena.
            struct Head
            {
                Resumable816 *owner;
                std::size_t bytes;
            };
            constexpr std::size_t ALIGN = alignof(std::max_align_t);
            constexpr std::size_t HEAD = (sizeof(Head) + ALIGN - 1) / ALIGN * ALIGN;

            /// The core whose instruction runs now: set by begin() and resume(), which are where frames start.
            thread_local Resumable816 *running = nullptr;
        } // namespace

        void *frame_alloc(std::size_t n)
        {
            const std::size_t bytes = HEAD + (n + ALIGN - 1) / ALIGN * ALIGN;
            unsigned char *p = nullptr;
            Resumable816 *const owner = running;
            if (owner && owner->top_ + bytes <= Resumable816::ARENA)
            {
                p = owner->arena_ + owner->top_;
                owner->top_ += bytes;
                new (p) Head{owner, bytes};
            }
            else
            {
                p = static_cast<unsigned char *>(::operator new(HEAD + n)); // deeper than the arena: not on any path today
                new (p) Head{nullptr, 0};
            }
            return p + HEAD;
        }

        void frame_free(void *frame, std::size_t n) noexcept
        {
            (void)n;
            unsigned char *p = static_cast<unsigned char *>(frame) - HEAD;
            const Head h = *reinterpret_cast<Head *>(p);
            if (!h.owner)
            {
                ::operator delete(p);
                return;
            }
            // Frames end in reverse order of their start; the topmost gives its bytes back. (drop() empties the rest.)
            if (p + h.bytes == h.owner->arena_ + h.owner->top_)
                h.owner->top_ -= h.bytes;
        }
    } // namespace resumable

    bool Resumable816::begin(const Cpu65816 &core)
    {
        drop();
        static_cast<Cpu65816 &>(*this) = core; // its registers, count, pins, bus (the pair's port) and observer
        resumable::running = this;
        root_ = instruction();
        root_.handle().resume();
        return root_.handle().done();
    }

    bool Resumable816::resume(uint8_t v)
    {
        Cycle *c = wait_;
        wait_ = nullptr;
        c->value = v;
        made_any_ = true;
        const std::coroutine_handle<> h = std::exchange(waiting_, {});
        resumable::running = this; // its frames from here are its arena's
        h.resume();
        return root_.handle().done();
    }

    unsigned Resumable816::step_paused(Cpu65816 &core)
    {
        if (core.state() != State::Running)
            return core.step();
        const uint64_t start = core.cycles();
        bool whole = begin(core);
        while (!whole)
        {
            // The cycle it paused before, made as Cpu65816's read(), write(), io() and vector_read() make it.
            const Pending q = pending();
            uint8_t v = q.data;
            if (q.vector)
                bus_->vector_pull(true);
            switch (static_cast<CpuPair::Kind>(q.kind))
            {
            case CpuPair::Kind::Read:
                v = bus_->read_cycle(q.addr, q.status);
                break;
            case CpuPair::Kind::Write:
                bus_->write_cycle(q.addr, q.data, q.status);
                break;
            case CpuPair::Kind::Idle:
                bus_->idle();
                break;
            }
            if (q.vector)
                bus_->vector_pull(false);
            whole = resume(v);
        }
        core.restore(snapshot());
        drop();
        return static_cast<unsigned>(core.cycles() - start);
    }

    namespace testing
    {
        unsigned step_resumable(Cpu65816 &core)
        {
            thread_local std::unique_ptr<Resumable816> r; // one arena, kept: begin() takes the core's bus and all
            if (!r)
                r = std::make_unique<Resumable816>(Resumable816::bus_of(core));
            return r->step_paused(core);
        }
    } // namespace testing

    void Resumable816::drop()
    {
        root_ = Co<unsigned>(); // its frames, and those of the calls it was inside
        wait_ = nullptr;
        waiting_ = {};
        made_any_ = false;
        top_ = 0;
    }

    // --- the cycles: Cpu65816::read(), write() and io(), each made by the pair's rule ----------------------------------

    bool Resumable816::start_cycle(Cycle &c)
    {
        ++cycles_;
        // The pins, and what the pair's port is given, as Cpu65816's cycles give them to the bus (an internal cycle:
        // Bus::idle(), no address or pins).
        auto kind = CpuPair::Kind::Idle;
        uint32_t addr = 0;
        uint8_t data = 0, status = 0;
        if (c.op == Op::Read || (c.op == Op::Write && c.pins))
        {
            kind = c.op == Op::Read ? CpuPair::Kind::Read : CpuPair::Kind::Write;
            addr = c.addr;
            data = c.data;
            status = static_cast<uint8_t>(c.pins | (regs_.e ? BusCycle::STATUS_E : 0) | (lock_ ? BusCycle::STATUS_MLB : 0));
        }
        uint8_t v = 0;
        // (issue 130) The lock with nothing to do: the turn and the cycle at once (CpuPair::quick()).
        const CpuPair::Quick q = pair_ ? pair_->quick(k_, kind, addr, data, status, cycles_ - 1, c.vector, v)
                                       : CpuPair::QUICK_NO;
        if (q == CpuPair::QUICK_MADE)
        {
            c.value = v;
            made_any_ = true;
            return true;
        }
        if (q == CpuPair::QUICK_LATER || !pair_ || pair_->later(k_, kind, status, cycles_ - 1) ||
            !pair_->admit(k_, kind, addr, data, status, cycles_ - 1, c.vector, v))
        {
            // The other CPU's cycle first, or the lock: paused before this one.
            c.pending = Pending{static_cast<uint8_t>(kind), addr, data, status, c.vector, cycles_ - 1};
            return false;
        }
        c.value = v;
        made_any_ = true;
        return true;
    }

    uint8_t Resumable816::end_cycle(Cycle &c)
    {
        // The port's answer, as its wait_states() and take_abort() give it (bus_ is the port: begin()). Without a
        // pair, the bus's own.
        CpuPair::Port *const p = pair_ ? &pair_->port_[k_] : nullptr;
        if (p)
        {
            cycles_ += p->waits;
            if (p->abort)
            {
                p->abort = false;
                abort_pin_ = true;
            }
        }
        else
        {
            cycles_ += bus_->wait_states();
            if (bus_->take_abort())
                abort_pin_ = true;
        }
        if (c.vector)
            vpb_ = true; // Cpu65816::vector_read()'s VPB, for its one cycle
        if (observer_)
        {
            const uint8_t mode = static_cast<uint8_t>(BusCycle::STATUS_65816 | cpu_pin_ | (regs_.e ? BusCycle::STATUS_E : 0) |
                                                      (m8() ? BusCycle::STATUS_M : 0) | (x8() ? BusCycle::STATUS_X : 0) |
                                                      (lock_ ? BusCycle::STATUS_MLB : 0));
            BusCycle b{};
            switch (c.op)
            {
            case Op::Read:
                b = BusCycle{cycles_, static_cast<uint16_t>(c.addr), c.value, false, c.pins == (VDA | VPA), vpb_};
                b.status = static_cast<uint8_t>(mode | c.pins);
                break;
            case Op::Write:
                b = BusCycle{cycles_, static_cast<uint16_t>(c.addr), c.data, true, false, vpb_};
                b.status = static_cast<uint8_t>(mode | c.pins);
                break;
            case Op::Io:
                b = BusCycle{cycles_, static_cast<uint16_t>(c.addr), 0, false, false, false};
                b.status = mode;
                break;
            }
            b.bank = static_cast<uint8_t>(c.addr >> 16);
            if (!p)
                observer_->on_cycle(b);
            else if (p->fresh && pair_->observer_)
                pair_->observer_->on_cycle(b); // the port's on_cycle(), without the call through it
        }
        if (c.vector)
            vpb_ = false;
        switch (c.post)
        {
        case NONE:
            break;
        case FETCH:
            ++regs_.pc;
            break;
        case PUSH:
            regs_.s = regs_.e ? static_cast<uint16_t>(0x0100 | lo8(regs_.s - 1u)) : static_cast<uint16_t>(regs_.s - 1);
            break;
        case PUSH_N:
            --regs_.s;
            break;
        }
        return c.value;
    }

    Resumable816::Cycle Resumable816::pull()
    {
        regs_.s = regs_.e ? static_cast<uint16_t>(0x0100 | lo8(regs_.s + 1u)) : static_cast<uint16_t>(regs_.s + 1);
        return read_data(regs_.s);
    }

    Resumable816::Cycle Resumable816::pull_n()
    {
        ++regs_.s;
        return read_data(regs_.s);
    }

    // --- the instructions: cpu65816_ops.inc, as coroutines ----------------------------------------------------------

#define CORE Resumable816
#define CO(...) resumable::Co<__VA_ARGS__>
#define AW(...) (co_await (__VA_ARGS__))
#define RET(...) co_return __VA_ARGS__
#define RETV co_return
#include "cpu65816_ops.inc"
#undef CORE
#undef CO
#undef AW
#undef RET
#undef RETV
} // namespace ooe::emu
