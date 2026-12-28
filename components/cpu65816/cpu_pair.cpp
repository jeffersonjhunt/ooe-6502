/**
 * @file cpu_pair.cpp
 * @brief The dual-816 card's two cores, interleaved cycle by cycle (cpu_pair.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "cpu_pair.h"

#include "cpu65816_resumable.h"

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
        for (unsigned k = 0; k < CPUS; ++k)
            fast_[k] = std::make_unique<Resumable816>(*this, k, port_[k]);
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
        for (unsigned k = 0; k < CPUS; ++k)
            fast_[k]->set_observer(observer ? &port_[k] : nullptr); // an instruction under way sees it from now
    }

    bool CpuPair::runnable(unsigned n) const
    {
        if (n != 1)
            return cpu0_.state() == Cpu65816::State::Running;
        return started_ && (!at_boundary(1) || !(bus_.cpu1_control() & NorthBridge::CPU1_PARK)) &&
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
            return first();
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
            held_[1].n = 0;
        }
    }

    void CpuPair::release(unsigned k)
    {
        if (holder_ != k && !held_[k].n)
            return;
        // CPU 1's, when its last write lands, in CPU 0's next cycle. By bytes, a last write that wasn't to RAM (a card's
        // register: in the queue already) frees its bytes now.
        if (k == 1 && interleaving_ && (!by_address_ || shadow_))
            letting1_ = true;
        else
        {
            if (holder_ == k)
                holder_ = NOBODY;
            held_[k].n = 0;
        }
    }

    uint32_t CpuPair::key(unsigned k, uint32_t addr, uint8_t status, uint64_t at, bool write)
    {
        bus_.select_cpu(k, at);
        const uint32_t w = bus_.memory_where_long(addr & 0xFFFFFFu, status, write);
        return w != Decoder::NOT_MEMORY ? offset_of(w) : (IO_KEY | (addr & 0xFFFFFFu));
    }

    CpuPair::Bytes CpuPair::bytes(unsigned k, uint32_t addr, uint8_t status, uint64_t at)
    {
        // oo-2's bytes(i, a): a and a + 1 in 24 bits, each through CPU k's private page; and $000000 after $00FFFF (a
        // direct-page word's wrap), from the CPU's own address.
        Bytes b;
        addr &= 0xFFFFFFu;
        // By the read route: under the boot shadow and Apple IIe mode's map, reads and writes can go apart (R128-5).
        b.add(key(k, addr, status, at, false));
        b.add(key(k, (addr + 1) & 0xFFFFFFu, status, at, false));
        if (addr == 0x00FFFFu)
            b.add(key(k, 0, status, at, false));
        return b;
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
                shadow_where_ = bus_.memory_where_long(addr, status, true); // the byte it holds (admit())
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
        uint8_t v = 0;
        if (!attempt(k, kind, addr, data, status, p.count, false, v))
        {
            p.stopped = true; // the other core's cycle comes first, or the lock refused it
            return 0;
        }
        p.log.push_back(Made{kind, v, p.abort, p.waits});
        ++p.index;
        p.count += 1 + p.waits;
        return v;
    }

    bool CpuPair::admit(unsigned k, Kind kind, uint32_t addr, uint8_t data, uint8_t status, uint64_t count, bool vector,
                        uint8_t &v)
    {
        Port &p = port_[k];
        // A new cycle (later() has let go of a lock its pins no longer hold: a read's or a write's pins say whether its
        // last locked write was made). An idle cycle carries no pins here (Bus::idle()): inside a read-modify-write it
        // is locked, and it is never refused.
        const bool locked = kind != Kind::Idle && (status & BusCycle::STATUS_MLB) != 0;
        const uint64_t at = count + p.stall;
        const unsigned o = 1 - k;
        // CPU 1's write lands in CPU 0's cycle after its read and before its write.
        if (k == 0 && kind == Kind::Write && (shadow_ || letting1_))
            land1();
        if (k == 1 && (shadow_ || letting1_))
            land1(); // by its own next cycle
        bool refused = false;
        Bytes starts; // the lock by bytes': the bytes this cycle's sequence holds, if it starts one
        if (by_address_)
        {
            // oo-2's allowed(): a sequence starts at its first locked data read; an idle cycle is never compared.
            const bool start = locked && kind == Kind::Read && (status & BusCycle::STATUS_VDA) && !held_[k].n;
            if (start)
            {
                starts = bytes(k, addr, status, at);
                Bytes pending; // CPU 1's write, until it lands (CPU 0's always land in their own cycle)
                if (k == 0 && shadow_)
                    pending.add(offset_of(shadow_where_));
                if (starts.meets(held_[o]) || starts.meets(pending))
                {
                    refused = true;
                    waiting_on_[k] = starts; // a waiter: it goes first at the release
                }
                else if (starts.meets(waiting_on_[o]))
                {
                    // The waiter goes first; this refusal makes no waiter. Never reached in the emulator: the waiter
                    // retries at its next cycle, and the holder can't start again within 3 cycles (R128-2).
                    refused = true;
                    waiting_on_[k].n = 0;
                }
            }
            else if (held_[o].n && kind != Kind::Idle && (locked || kind == Kind::Write))
            {
                // A RAM write or a locked cycle to a byte the other holds (a plain write to a card's register isn't
                // held: it goes to the queue in order).
                const uint32_t r = key(k, addr, status, at, kind == Kind::Write);
                if ((locked || !(r & IO_KEY)) && held_[o].has(r))
                {
                    refused = true;
                    waiting_on_[k] = Bytes{};
                    waiting_on_[k].add(r);
                }
            }
        }
        else if (holder_ == o)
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
        if (!refused && !by_address_ && k == 0 && locked && shadow_)
        {
            // CPU 1's pending write holds its byte until it lands (issue 125, oo-2's corrected rule): CPU 0's locked
            // cycle to it waits a cycle, in which the write lands, so a read-modify-write never reads the old value
            // and writes it back over CPU 1's (a lock's STZ release lost under the other's TSB).
            bus_.select_cpu(0, at);
            refused = bus_.memory_where_long(addr, status, kind == Kind::Write) == shadow_where_;
        }
        if (refused)
        {
            // RDY: the cycle repeats a cycle later, counted as waiting.
            waiting_[k] = true;
            ++p.stall;
            if (k == 0 && (shadow_ || letting1_))
                land1(); // CPU 0's cycle came, held
            return false;
        }
        waiting_[k] = false;
        if (by_address_)
        {
            waiting_on_[k].n = 0;
            if (starts.n)
                held_[k] = starts; // held from the allowed cycle that starts the sequence
        }
        else if (locked && holder_ == NOBODY)
        {
            holder_ = k;
            last_holder_ = k;
        }
        if (vector)
            bus_.vector_pull(true); // VPB for this cycle alone (the replay's core sets it through its port)
        v = make(k, kind, addr, data, status, at);
        if (vector)
            bus_.vector_pull(false);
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
        return true;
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
        p.by_other = false; // the replay's rule is the ticks'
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
        if (holder_ == k || held_[k].n)
            release(k); // its last cycle the locked write: the next instruction's fetch is not locked
        return true;
    }

    bool CpuPair::run_fast(unsigned k, uint64_t limit)
    {
        Port &p = port_[k];
        Resumable816 &r = *fast_[k];
        Cpu65816 &c = core(k);
        // Changed from outside part-way (a reset, the registers set): what it made stands, the rest is dropped, as
        // run()'s. Nothing outside the pair runs inside one step(), so once a step is enough.
        if (r.active() && !checked_[k])
        {
            checked_[k] = true;
            if (!same(c.snapshot(), p.snap))
            {
                if (mid_[k])
                    p.stall = 0;
                drop_fast(k);
            }
        }
        if (!r.active() && c.state() != Cpu65816::State::Running)
        {
            // Changed to WAI or STP from outside: its idle cycle, as run() makes it, by the ticks.
            const uint64_t start = c.cycles();
            const bool idle = run(k, limit != NO_LIMIT && p.by_other ? tick(1 - k, p.other) : limit);
            done_ = Turn{k, static_cast<unsigned>(c.cycles() - start)};
            return idle;
        }
        p.limit = limit;
        if (limit == NO_LIMIT)
            p.by_other = false;
        bool whole = false;
        runner_ = k;
        if (!r.active())
        {
            p.snap = c.snapshot();
            whole = r.begin(c);
        }
        else
        {
            const Resumable816::Pending &q = r.pending();
            uint8_t v = 0;
            // Part-way, its turn is first()'s, by the same rule on the same counts (p.pos and p.other), and later() let
            // go of its lock when it paused: the lock's half alone. Before its first cycle, the whole rule.
            const auto kind = static_cast<Kind>(q.kind);
            if (mid_[k] && p.by_other ? !admit(k, kind, q.addr, q.data, q.status, q.count, q.vector, v)
                                      : !attempt(k, kind, q.addr, q.data, q.status, q.count, q.vector, v))
            {
                p.pos = q.count + p.stall;
                return false;
            }
            whole = r.resume(v);
        }
        port_[0].fresh = port_[1].fresh = false; // each core's made cycles shown (and a handed core's)
        // The chain of hand-overs (hand_over()) ended with core j's coroutine: paused before a cycle, or whole.
        const unsigned j = runner_;
        Resumable816 &rj = *fast_[j];
        if (j != k)
            whole = rj.whole();
        if (!whole)
        {
            // Paused before a cycle: where it starts, for the rule.
            mid_[j] = rj.made_any();
            port_[j].pos = rj.pending().count + port_[j].stall;
            return false;
        }
        Cpu65816 &cj = core(j);
        const uint64_t start = cj.cycles(); // its instruction's start: the core shows it until restored
        cj.restore(rj.snapshot());
        drop_fast(j);
        if (holder_ == j || held_[j].n)
            release(j); // its last cycle the locked write: the next instruction's fetch is not locked
        done_ = Turn{j, static_cast<unsigned>(cj.cycles() - start)};
        return true;
    }

    Resumable816 *CpuPair::hand_over(unsigned k, uint8_t &v)
    {
        // Core k paused for the other's cycle (later()): where its next starts, as run_fast() keeps it.
        if (exact_ || !interleaving_)
            return nullptr;
        Resumable816 &rk = *fast_[k];
        mid_[k] = rk.made_any();
        port_[k].pos = rk.pending().count + port_[k].stall;
        // The fast loop's next turn, made here: the other core part-way through an instruction this step has seen
        // (checked_), CPU 1 still runnable or part-way (the loop's own test), and its cycle first (first()).
        const unsigned o = 1 - k;
        Resumable816 &ro = *fast_[o];
        if (!ro.active() || (o == 1 && !mid_[1] && !runnable(1)) || first() != o)
            return nullptr;
        if (!checked_[o])
        {
            // run_fast()'s check, once a step: changed from outside part-way, the loop drops it.
            checked_[o] = true;
            if (!same(core(o).snapshot(), port_[o].snap))
            {
                checked_[o] = false;
                return nullptr;
            }
        }
        Port &p = port_[o];
        p.by_other = true;
        p.other = pos(k);
        p.limit = 0;
        const Resumable816::Pending &q = ro.pending();
        const auto kind = static_cast<Kind>(q.kind);
        if (mid_[o] ? !admit(o, kind, q.addr, q.data, q.status, q.count, q.vector, v)
                    : !attempt(o, kind, q.addr, q.data, q.status, q.count, q.vector, v))
        {
            p.pos = q.count + p.stall;
            return nullptr;
        }
        runner_ = o; // its made cycle fresh: the core's end_cycle() shows it the observers
        return &ro;
    }

    void CpuPair::drop_fast(unsigned k)
    {
        fast_[k]->drop();
        mid_[k] = false;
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
            drop_fast(1);
            if (holder_ == 1)
                holder_ = NOBODY;
            held_[1].n = 0;
            waiting_on_[1].n = 0;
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
        drop_fast(1);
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
        if (want_exact_ != exact_ && at_boundary(0) && at_boundary(1))
        {
            exact_ = want_exact_; // set_exact(): between instructions, so neither way has one under way
            drop_fast(0);
            drop_fast(1);
        }
        checked_[0] = checked_[1] = false;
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
            if (interleaving_ && !exact_)
            {
                // The resumable cores, in turn, a cycle or more each, until one's instruction is whole. The limit is
                // the other's next cycle, by count where that is the rule (later()). Nothing that runnable() reads
                // changes in here but PARK1, by CPU 0's write, for CPU 1 between instructions: the loop above's check.
                for (n = first();; n = first())
                {
                    Port &p = port_[n];
                    p.by_other = true;
                    p.other = pos(1 - n);
                    if (run_fast(n, 0))
                    {
                        // Its instruction whole, or the other's, handed the turn on the way (hand_over()).
                        boundary(done_.cpu);
                        return done_;
                    }
                    if (!mid_[1] && !runnable(1))
                        break;
                }
                continue;
            }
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
                held_[1 - n].n = 0;
                waiting_on_[0].n = waiting_on_[1].n = 0; // one core: nobody waits on the other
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
            if (run_mode(n, limit))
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
        checked_[0] = checked_[1] = false;
        interleaving_ = false;
        if (shadow_ || letting1_)
            land1();
        if (run_mode(n, NO_LIMIT))
            boundary(n);
    }

    void CpuPair::reset()
    {
        for (Port &p : port_)
        {
            p.log.clear();
            p.stall = 0;
        }
        drop_fast(0);
        drop_fast(1);
        holder_ = last_holder_ = NOBODY;
        held_[0].n = held_[1].n = 0;
        waiting_on_[0].n = waiting_on_[1].n = 0;
        waiting_[0] = waiting_[1] = false;
        shadow_ = letting1_ = false;
        interleaving_ = false;
        home();
        started_ = false; // the /RESET cleared CPUCTL: CPU 1 held in reset
        cpu1_.idle_to(cpu0_.cycles());
    }
} // namespace ooe::emu
