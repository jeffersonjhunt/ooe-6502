/**
 * @file cpu_pair.cpp
 * @brief The dual-816 card's two cores, interleaved cycle by cycle (cpu_pair.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "cpu_pair.h"

namespace ooe::emu
{
    namespace
    {
        bool same(const Cpu65816::Snapshot &a, const Cpu65816::Snapshot &b)
        {
            const Registers816 &x = a.regs, &y = b.regs;
            return a.cycles == b.cycles && a.state == b.state && x.pc == y.pc && x.s == y.s && x.a == y.a &&
                   x.x == y.x && x.y == y.y && x.d == y.d && x.dbr == y.dbr && x.pbr == y.pbr && x.p == y.p &&
                   x.e == y.e && a.lock == b.lock && a.vpb == b.vpb && a.abort_pin == b.abort_pin;
        }
    } // namespace

    CpuPair::CpuPair(Cpu65816 &cpu0, Decoder &bus)
        : cpu0_(cpu0), bus_(bus), cpu1_(bus), port_{Port(*this, 0), Port(*this, 1)}
    {
        cpu0_.set_bus(port_[0]);
        cpu1_.set_bus(port_[1]);
        cpu1_.set_cpu(1);
        cpu1_.idle_to(cpu0_.cycles());
        bus_.set_lock_holder(this);
    }

    CpuPair::~CpuPair()
    {
        bus_.set_lock_holder(nullptr);
        cpu0_.set_bus(bus_);
        cpu0_.set_observer(observer_);
    }

    void CpuPair::set_observer(CycleObserver *observer)
    {
        observer_ = observer;
        cpu0_.set_observer(observer ? &port_[0] : nullptr);
        cpu1_.set_observer(observer ? &port_[1] : nullptr);
    }

    bool CpuPair::runnable(unsigned n) const
    {
        if (n != 1)
            return cpu0_.state() == Cpu65816::State::Running;
        return started_ && (!(bus_.cpu1_control() & NorthBridge::CPU1_PARK) || !at_boundary(1)) &&
               cpu1_.state() == Cpu65816::State::Running;
    }

    bool CpuPair::cpu1_alive() const
    {
        return runnable(1) || (started_ && !(bus_.cpu1_control() & NorthBridge::CPU1_PARK) &&
                               cpu1_.state() == Cpu65816::State::Waiting);
    }

    uint64_t CpuPair::tick(unsigned k, uint64_t n) const
    {
        return bus_.timeline().tick_of(n) + (k == 1 ? CPU1_TICKS : 0);
    }

    unsigned CpuPair::next() const
    {
        const bool r0 = runnable(0), r1 = runnable(1);
        // The cycle that starts first, on the timeline at the picked speed (R118-9), CPU 0's on a tie.
        if (r0 && r1)
            return tick(0, pos(0)) <= tick(1, pos(1)) ? 0u : 1u;
        return r1 && !r0 ? 1u : 0u; // neither: CPU 0's idle cycle moves time
    }

    void CpuPair::select(unsigned n)
    {
        if (bus_.cpu() != n)
            bus_.select_cpu(n, pos(n));
    }

    void CpuPair::home() { select(0); }

    void CpuPair::level(unsigned k, unsigned n)
    {
        if (!runnable(k))
            core(k).idle_to(core(n).cycles());
    }

    void CpuPair::land1()
    {
        shadow_ = false;
        if (letting1_)
        {
            letting1_ = false;
            if (holder_ == 1)
                holder_ = NOBODY;
        }
    }

    void CpuPair::release(unsigned k)
    {
        if (holder_ != k)
            return;
        if (k == 1 && interleaving_)
            letting1_ = true; // free when its last write lands, in CPU 0's next cycle
        else
            holder_ = NOBODY;
    }

    // The decoder's calls are named (bus_.Decoder::...), not virtual: the pair always has a Decoder.

    uint8_t CpuPair::make(unsigned k, Kind kind, uint32_t addr, uint8_t data, uint8_t status, uint64_t at)
    {
        bus_.select_cpu(k, at);
        uint8_t v = data;
        switch (kind)
        {
        case Kind::Read:
            v = bus_.Decoder::read_cycle(addr, status);
            break;
        case Kind::Write:
            if (k == 1 && interleaving_ && bus_.memory_write_long(addr, status))
            {
                // Section 4: it lands after CPU 0's next read, which reads what was there.
                shadow_old_ = bus_.peek_long(addr);
                bus_.Decoder::write_cycle(addr, data, status);
                shadow_ = true;
                shadow_physical_ = bus_.last_access().physical;
                shadow_module_ = bus_.last_access().module;
                return v;
            }
            bus_.Decoder::write_cycle(addr, data, status);
            break;
        case Kind::Idle:
            bus_.Decoder::idle();
            break;
        }
        return v;
    }

    uint8_t CpuPair::cycle(unsigned k, Kind kind, uint32_t addr, uint8_t data, uint8_t status)
    {
        Port &p = port_[k];
        if (!p.running)
        {
            // Straight to the decoder: the other core isn't running, or between steps (a reset, an NMI, an
            // interrupt's entry). CPU 1's last write has landed by any cycle of CPU 0's.
            if (k == 0 && (shadow_ || letting1_))
                land1();
            if (bus_.cpu() != k)
                bus_.select_cpu(k, core(k).cycles() - 1); // the core counts the cycle before it makes it
            uint8_t v = data;
            switch (kind)
            {
            case Kind::Read:
                v = bus_.Decoder::read_cycle(addr, status);
                break;
            case Kind::Write:
                bus_.Decoder::write_cycle(addr, data, status);
                break;
            case Kind::Idle:
                bus_.Decoder::idle();
                break;
            }
            p.waits = bus_.Decoder::wait_states();
            p.abort = bus_.Decoder::take_abort();
            p.fresh = true;
            return v;
        }
        p.fresh = false;
        p.abort = false;
        p.waits = 0;
        if (p.stopped)
            return 0; // the rest of a stopped run: nothing reaches the bus, and the core is put back
        if (p.index < p.log.size())
        {
            const Made &m = p.log[p.index++];
            p.waits = m.waits;
            p.abort = m.abort;
            p.count += 1 + m.waits;
            return m.data;
        }
        // A new cycle. A read's or a write's pins say whether the lock this core holds is let go: its last locked write
        // was made. An idle cycle carries no pins here (Bus::idle()): inside a read-modify-write it is locked, and it
        // is never refused.
        const bool locked = kind != Kind::Idle && (status & BusCycle::STATUS_MLB) != 0;
        if (holder_ == k && !locked && kind != Kind::Idle)
            release(k);
        const uint64_t at = p.count + p.stall;
        const uint64_t t = tick(k, at);
        if (k == 0 ? t > p.limit : t >= p.limit)
        {
            p.stopped = true; // the other core's cycle comes first
            return 0;
        }
        const unsigned o = 1 - k;
        // CPU 1's write lands in CPU 0's cycle after its read and before its write.
        if (k == 0 && kind == Kind::Write && (shadow_ || letting1_))
            land1();
        if (k == 1 && (shadow_ || letting1_))
            land1(); // by its own next cycle
        bool refused = false;
        if (holder_ == o)
        {
            if (locked)
                refused = true;
            else if (kind == Kind::Write)
            {
                bus_.select_cpu(k, at);
                refused = bus_.memory_write_long(addr, status);
            }
        }
        else if (holder_ == NOBODY && locked && last_holder_ == k && waiting_[o])
            refused = true; // fair: the other waited for it
        if (refused)
        {
            // RDY: the cycle repeats a cycle later, counted as waiting.
            waiting_[k] = true;
            ++p.stall;
            p.stopped = true;
            if (k == 0 && (shadow_ || letting1_))
                land1(); // CPU 0's cycle came, held
            return 0;
        }
        waiting_[k] = false;
        if (locked && holder_ == NOBODY)
        {
            holder_ = k;
            last_holder_ = k;
        }
        uint8_t v = make(k, kind, addr, data, status, at);
        if (k == 0 && kind == Kind::Read && shadow_ && bus_.last_access().physical == shadow_physical_ &&
            bus_.last_access().module == shadow_module_)
            v = shadow_old_; // CPU 1's write hadn't landed
        if (k == 0 && (shadow_ || letting1_))
            land1();
        const unsigned waits = bus_.Decoder::wait_states() + p.stall;
        p.stall = 0;
        p.waits = waits;
        p.abort = bus_.Decoder::take_abort();
        p.fresh = true;
        p.log.push_back(Made{kind, v, p.abort, waits});
        ++p.index;
        p.count += 1 + waits;
        return v;
    }

    bool CpuPair::run(unsigned k, uint64_t limit)
    {
        Port &p = port_[k];
        Cpu65816 &c = core(k);
        if (!p.log.empty() && !same(c.snapshot(), p.snap))
        {
            // Changed from outside part-way (a reset, the registers set): what it made stands, the rest is dropped.
            p.log.clear();
            p.stall = 0;
        }
        if (p.log.empty())
            p.snap = c.snapshot();
        p.running = true;
        p.stopped = false;
        p.limit = limit;
        p.index = 0;
        p.count = p.snap.cycles;
        c.step();
        p.running = false;
        p.fresh = false;
        if (p.stopped)
        {
            p.pos = p.count + p.stall;
            c.restore(p.snap);
            return false;
        }
        p.log.clear();
        if (holder_ == k)
            release(k); // its last cycle the locked write: the next instruction's fetch is not locked
        return true;
    }

    void CpuPair::follow_run1()
    {
        if (!(bus_.cpu1_control() & NorthBridge::CPU1_RUN))
        {
            if (!started_)
                return;
            // Held in reset from its next cycle boundary (R122-5): what it made of an instruction stands, the rest is
            // dropped, its last write landed and its lock freed, so neither CPU 0 nor DMA waits on it (R122-1).
            if (shadow_ || letting1_)
                land1();
            port_[1].log.clear();
            port_[1].stall = 0;
            if (holder_ == 1)
                holder_ = NOBODY;
            waiting_[1] = false;
            started_ = false;
            return;
        }
        if (started_)
            return;
        // RUN1 set: CPU 1 out of reset, level with CPU 0; its reset vector is START1 (the bridge's, which sets SEEN).
        started_ = true;
        port_[1].log.clear();
        port_[1].stall = 0;
        cpu1_.idle_to(cpu0_.cycles());
        select(1);
        cpu1_.reset();
    }

    void CpuPair::boundary(unsigned n)
    {
        bus_.select_cpu(n, core(n).cycles());
        // Each core's /IRQ after its own instruction, as one CPU's run loop samples it; DMA first, for its count.
        bus_.catch_up_master();
        const unsigned k = 1 - n;
        // The other, not stepped, woken from WAI by its line, sampled with this core's at this instruction's end, the
        // devices caught up once for both (R118-1). Parked or held in reset, it isn't woken; it is brought level.
        const bool wakeable = (k == 0 || started_) && !(k == 1 && (bus_.cpu1_control() & NorthBridge::CPU1_PARK)) &&
                              core(k).state() == Cpu65816::State::Waiting;
        bool line_n = false, line_k = false;
        if (wakeable)
        {
            bool l0 = false, l1 = false;
            bus_.irq_both(l0, l1);
            line_n = n == 0 ? l0 : l1;
            line_k = n == 0 ? l1 : l0;
        }
        else
            line_n = bus_.irq(n);
        if (line_n)
            core(n).irq();
        if (line_k)
        {
            core(k).idle_to(core(n).cycles());
            select(k);
            core(k).irq();
        }
        else
            level(k, n);
        follow_run1();
    }

    CpuPair::Turn CpuPair::step()
    {
        follow_run1();
        for (;;)
        {
            const bool r0 = runnable(0), r1 = runnable(1);
            if (!r0 && !r1)
            {
                interleaving_ = false;
                select(0);
                Turn t{0, cpu0_.step()}; // CPU 0's idle cycle moves time
                boundary(0);
                return t;
            }
            interleaving_ = r0 && r1;
            unsigned n = r0 ? 0u : 1u;
            uint64_t limit = NO_LIMIT;
            if (interleaving_)
            {
                n = next();
                limit = tick(1 - n, pos(1 - n));
            }
            else
            {
                if (shadow_ || letting1_)
                    land1(); // CPU 0's cycles come on, idle
                if (holder_ != NOBODY && holder_ != n)
                    holder_ = NOBODY; // its holder is between instructions now
                if (at_boundary(n))
                {
                    // One core running: its instruction whole, straight to the decoder.
                    select(n);
                    Turn t{n, core(n).step()};
                    boundary(n);
                    return t;
                }
            }
            const uint64_t start = port_[n].log.empty() ? core(n).cycles() : port_[n].snap.cycles;
            if (run(n, limit))
            {
                Turn t{n, static_cast<unsigned>(core(n).cycles() - start)};
                boundary(n);
                return t;
            }
        }
    }

    void CpuPair::finish(unsigned n)
    {
        n %= CPUS;
        if (at_boundary(n))
            return;
        interleaving_ = false;
        if (shadow_ || letting1_)
            land1();
        if (run(n, NO_LIMIT))
            boundary(n);
    }

    void CpuPair::reset()
    {
        for (Port &p : port_)
        {
            p.log.clear();
            p.stall = 0;
        }
        holder_ = last_holder_ = NOBODY;
        waiting_[0] = waiting_[1] = false;
        shadow_ = letting1_ = false;
        interleaving_ = false;
        home();
        started_ = false; // the /RESET cleared CPUCTL: CPU 1 held in reset
        cpu1_.idle_to(cpu0_.cycles());
    }
} // namespace ooe::emu
