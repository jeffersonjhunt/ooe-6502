/**
 * @file cycle_profiler.cpp
 * @brief Where a run's CPU cycles go, counted exactly on the bus (docs/PROFILE.md).
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "cycle_profiler.h"

#include "decoder.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <utility>

namespace ooe::emu
{
    namespace
    {
        constexpr uint8_t FLAG_I = 0x04;
        constexpr uint16_t RESET_VECTOR = 0xFFFC;
        /// A reset's cycles before its vector read: two, and three pushes made as reads (both cores).
        constexpr size_t RESET_ENTRY = 5;
        /// An interrupt's cycles before its pushes: two, the opcode fetch that doesn't happen, twice.
        constexpr size_t BEFORE_PUSHES = 2;

        std::string hex6(uint32_t a)
        {
            char b[8];
            std::snprintf(b, sizeof b, "%06X", static_cast<unsigned>(a & 0xFFFFFF));
            return b;
        }
        std::string hex2(uint8_t v)
        {
            char b[4];
            std::snprintf(b, sizeof b, "%02X", static_cast<unsigned>(v));
            return b;
        }
    } // namespace

    CycleProfiler::CycleProfiler() : pages_(size_t{1} << 16) {}

    CycleProfiler::~CycleProfiler() = default;

    void CycleProfiler::attach(const Decoder &bus, const std::string &cpu, ReadCpu read)
    {
        if (bus_)
            detach();
        bus_ = &bus;
        read_ = std::move(read);
        cpu_ = cpu;
        fresh_ = true;
        vectoring_ = false;
        soft_vector_ = false;
        call_pending_ = false;
        flush();
        target_ = Target::Entry; // its reset, first
        ring_n_ = 0;
    }

    void CycleProfiler::attach_cpu1(ReadCpu read)
    {
        if (!bus_)
            return;
        if (!cpu1_)
        {
            cpu1_ = std::make_unique<CycleProfiler>();
            cpu1_->second_ = true;
        }
        cpu1_->attach(*bus_, cpu_, std::move(read));
        cpu1_on_ = true;
    }

    void CycleProfiler::detach()
    {
        if (cpu1_on_)
        {
            cpu1_->detach();
            cpu1_on_ = false;
        }
        if (!bus_)
            return;
        catch_up();
        flush();
        close_all();
        call_pending_ = false;
        target_ = Target::Entry;
        ring_n_ = 0;
        bus_ = nullptr;
        read_ = nullptr;
    }

    void CycleProfiler::on_cycle(const BusCycle &c)
    {
        if (c.dma || c.master || !bus_)
            return; // the bus masters' cycles are counted from the decoder's stolen_cycles()
        const unsigned waits = bus_->wait_states(), stolen = bus_->stolen();
        if ((c.status & BusCycle::STATUS_CPU1) && !second_)
        {
            // CPU 1's: its own count, in its own profile; what was taken inside it isn't CPU 0's.
            last_stolen_ += stolen;
            if (cpu1_on_)
                cpu1_->on_cycle(c);
            return;
        }
        if (cpu1_on_)
            cpu1_->skip_stolen(stolen); // and what was taken inside CPU 0's isn't CPU 1's
        const uint64_t stolen_now = bus_->stolen_cycles();
        uint64_t delta = 0, taken = 0;
        if (fresh_) // a machine's first cycle: its own and what was taken before it
        {
            delta = 1u + waits;
            taken = stolen;
            fresh_ = false;
        }
        else
        {
            delta = c.cycle - last_cycle_;
            taken = stolen_now - last_stolen_;
        }
        last_cycle_ = c.cycle;
        last_stolen_ = stolen_now;
        total_ += delta;
        dma_ += taken;
        const uint64_t own = delta >= taken ? delta - taken : 0;
        const uint64_t access = std::min<uint64_t>(own, 1u + waits - std::min(waits, stolen));
        // Cycles before this access that no observer was told of: a WAI's, the target's until now.
        charge(own - access);

        const uint32_t address = static_cast<uint32_t>(c.bank) << 16 | c.addr;
        if (c.sync)
            begin_instruction(address, c.data, (c.status & BusCycle::STATUS_65816) != 0, total_ - access);
        else if (c.vector_pull && !vectoring_)
            begin_vector(address);
        vectoring_ = c.vector_pull;
        charge(access);
        ring_add(static_cast<uint32_t>(access), c.write);
    }

    void CycleProfiler::catch_up()
    {
        if (!bus_ || fresh_ || !read_)
            return;
        const uint64_t cycles = read_().cycles, stolen_now = bus_->stolen_cycles();
        if (cycles < last_cycle_)
            return;
        const uint64_t delta = cycles - last_cycle_, taken = stolen_now - last_stolen_;
        last_cycle_ = cycles;
        last_stolen_ = stolen_now;
        total_ += delta;
        dma_ += taken;
        charge(delta >= taken ? delta - taken : 0);
    }

    void CycleProfiler::clear()
    {
        close_all();
        call_pending_ = false;
        for (auto &p : pages_)
            p.reset();
        calls_.clear();
        interrupts_.clear();
        active_.clear();
        total_ = dma_ = entry_ = pending_ = 0;
        ring_n_ = 0;
        longest_ = IrqOff{};
        off_since_ = 0;
        if (cpu1_)
            cpu1_->clear();
    }

    void CycleProfiler::skip_stolen(uint64_t n)
    {
        if (!fresh_)
            last_stolen_ += n;
    }

    CycleProfiler::Instruction &CycleProfiler::at(uint32_t address)
    {
        std::unique_ptr<Page> &p = pages_[(address >> 8) & 0xFFFF];
        if (!p)
            p = std::make_unique<Page>();
        return (*p)[address & 0xFF];
    }

    void CycleProfiler::charge(uint64_t n)
    {
        pending_ += n;
        levels_[depth_] += n;
    }

    void CycleProfiler::flush()
    {
        if (target_ == Target::Instruction)
            at(pc_).cycles += pending_;
        else
            entry_ += pending_;
        pending_ = 0;
    }

    void CycleProfiler::ring_add(uint32_t cycles, bool write)
    {
        ring_[ring_n_ % RING] = Cycle{cycles, write};
        ++ring_n_;
    }

    void CycleProfiler::begin_instruction(uint32_t address, uint8_t opcode, bool is65816, uint64_t now)
    {
        flush();
        const CpuState st = read_ ? read_() : CpuState{};
        // Returns: a frame whose callee started with S below S now has had its return address pulled.
        while (!frames_.empty() && frames_.back().s < st.s)
            close_top();
        if (call_pending_)
        {
            call_pending_ = false;
            if (st.s < call_s_) // it pushed: a call made
                push_call(st.s);
        }
        if (!frames_.empty() && frames_.back().to == PENDING)
            resolve(address);
        irq_flag((st.p & FLAG_I) != 0, address, now);

        target_ = Target::Instruction;
        pc_ = address;
        opcode_ = opcode;
        ring_n_ = 0;
        Instruction &i = at(address);
        ++i.executions;
        i.opcode = opcode;
        soft_vector_ = opcode == 0x00 || (is65816 && opcode == 0x02); // BRK, COP: their vector reads are theirs
        if (opcode == 0x20 || opcode == 0x00 || (is65816 && (opcode == 0x22 || opcode == 0xFC || opcode == 0x02)))
        {
            call_pending_ = true;
            call_site_ = address;
            call_s_ = st.s;
        }
    }

    void CycleProfiler::push_call(uint16_t s)
    {
        Frame f;
        f.from = call_site_;
        f.s = s;
        f.depth = depth_;
        f.start = levels_[depth_];
        frames_.push_back(f);
    }

    void CycleProfiler::begin_vector(uint32_t address)
    {
        if (target_ == Target::Instruction && soft_vector_)
        {
            soft_vector_ = false; // a BRK's or COP's own; an NMI after it is the next vector read's
            return;
        }
        const bool reset = (address & 0xFFFF) == RESET_VECTOR;
        // The entry's cycles before this one, taken from the target they were charged to: a reset's five; an
        // interrupt's pushes (the writes just made) and the two cycles before them.
        const size_t seen = std::min(ring_n_, RING);
        size_t writes = 0;
        while (!reset && writes < seen && ring_[(ring_n_ - 1 - writes) % RING].write)
            ++writes;
        const size_t k = std::min(seen, reset ? RESET_ENTRY : writes + BEFORE_PUSHES);
        uint64_t moved = 0;
        for (size_t i = 0; i < k; ++i)
            moved += ring_[(ring_n_ - 1 - i) % RING].cycles;
        moved = std::min(moved, pending_);
        pending_ -= moved;
        levels_[depth_] -= moved;
        flush();
        ring_n_ = 0;
        if (reset)
        {
            close_all(); // a reset ends every call and interrupt where it is
            call_pending_ = false;
            target_ = Target::Entry;
            charge(moved);
            return;
        }
        const CpuState st = read_ ? read_() : CpuState{};
        if (call_pending_) // the call just made is interrupted before its callee's first instruction
        {
            call_pending_ = false;
            push_call(static_cast<uint16_t>(st.s + writes));
        }
        ++depth_;
        if (levels_.size() <= depth_)
            levels_.resize(depth_ + 1, 0);
        Frame f;
        f.interrupt = true;
        f.from = address;
        f.s = st.s;
        f.depth = depth_;
        f.start = levels_[depth_];
        frames_.push_back(f);
        target_ = Target::Entry;
        charge(moved);
    }

    void CycleProfiler::resolve(uint32_t address)
    {
        Frame &f = frames_.back();
        f.to = address;
        if (f.interrupt)
        {
            f.edge = &interrupts_[key(f.from, address)];
            f.counted = true;
        }
        else
        {
            f.edge = &calls_[key(f.from, address)];
            unsigned &open = active_[key(address, f.depth)];
            f.counted = open == 0; // a recursion's cycles are its outermost call's
            ++open;
        }
        ++f.edge->count;
    }

    void CycleProfiler::close_top()
    {
        const Frame f = frames_.back();
        frames_.pop_back();
        if (f.edge && f.counted)
            f.edge->cycles += levels_[f.depth] - f.start;
        if (!f.interrupt && f.to != PENDING)
        {
            const auto it = active_.find(key(f.to, f.depth));
            if (it != active_.end() && --it->second == 0)
                active_.erase(it);
        }
        if (f.interrupt && depth_)
            --depth_;
    }

    void CycleProfiler::close_all()
    {
        while (!frames_.empty())
            close_top();
        depth_ = 0;
    }

    void CycleProfiler::irq_flag(bool set, uint32_t address, uint64_t now)
    {
        if (set && !irq_off_)
        {
            irq_off_ = true;
            off_since_ = now;
            off_from_ = address;
        }
        else if (!set && irq_off_)
        {
            irq_off_ = false;
            if (now - off_since_ > longest_.cycles)
                longest_ = IrqOff{now - off_since_, off_from_, address, false};
        }
    }

    CycleProfiler::IrqOff CycleProfiler::irq_off() const
    {
        if (irq_off_ && total_ - off_since_ > longest_.cycles)
            return IrqOff{total_ - off_since_, off_from_, 0, true};
        return longest_;
    }

    std::unordered_map<uint64_t, CycleProfiler::Edge> CycleProfiler::with_open(bool interrupts) const
    {
        std::unordered_map<uint64_t, Edge> out = interrupts ? interrupts_ : calls_;
        for (const Frame &f : frames_)
            if (f.interrupt == interrupts && f.edge && f.counted)
                out[key(f.from, f.to)].cycles += levels_[f.depth] - f.start;
        return out;
    }

    uint64_t CycleProfiler::interrupt() const
    {
        uint64_t n = 0;
        for (const auto &[k, e] : with_open(true))
            n += e.cycles;
        return n;
    }

    CycleProfiler::Instruction CycleProfiler::instruction(uint32_t address) const
    {
        const std::unique_ptr<Page> &p = pages_[(address >> 8) & 0xFFFF];
        Instruction i = p ? (*p)[address & 0xFF] : Instruction{};
        if (target_ == Target::Instruction && address == pc_)
            i.cycles += pending_;
        return i;
    }

    CycleProfiler::Edge CycleProfiler::call(uint32_t site, uint32_t callee) const
    {
        const auto all = with_open(false);
        const auto it = all.find(key(site, callee));
        return it == all.end() ? Edge{} : it->second;
    }

    CycleProfiler::Edge CycleProfiler::interrupt(uint32_t vector, uint32_t handler) const
    {
        const auto all = with_open(true);
        const auto it = all.find(key(vector, handler));
        return it == all.end() ? Edge{} : it->second;
    }

    void CycleProfiler::write(std::ostream &out)
    {
        catch_up();
        const IrqOff off = irq_off();
        out << "ooe-profile " << FORMAT_VERSION << '\n';
        out << "cpu " << (cpu_.empty() ? std::string("unknown") : cpu_) << '\n';
        out << "total " << total_ << '\n';
        out << "dma " << dma_ << '\n';
        out << "entry " << entry() << '\n';
        out << "interrupt " << interrupt() << '\n';
        if (off.cycles)
            out << "irqoff " << off.cycles << ' ' << hex6(off.from) << ' ' << (off.open ? std::string("-") : hex6(off.to))
                << '\n';
        else
            out << "irqoff 0 - -\n";
        if (cpu1_)
        {
            cpu1_->catch_up();
            out << "cpu1 " << cpu1_->total() << ' ' << cpu1_->dma() << ' ' << cpu1_->entry() << ' '
                << cpu1_->interrupt() << '\n';
        }
        for (size_t page = 0; page < pages_.size(); ++page)
        {
            if (!pages_[page])
                continue;
            for (uint32_t i = 0; i < 256; ++i)
            {
                const uint32_t a = static_cast<uint32_t>(page) << 8 | i;
                const Instruction n = instruction(a);
                if (n.executions || n.cycles)
                    out << "I " << hex6(a) << ' ' << hex2(n.opcode) << ' ' << n.executions << ' ' << n.cycles << '\n';
            }
        }
        for (const bool interrupts : {false, true})
        {
            const auto all = with_open(interrupts);
            std::vector<std::pair<uint64_t, Edge>> sorted(all.begin(), all.end());
            std::sort(sorted.begin(), sorted.end(),
                      [](const auto &a, const auto &b) { return a.first < b.first; });
            for (const auto &[k, e] : sorted)
                out << (interrupts ? "X " : "C ") << hex6(static_cast<uint32_t>(k >> 32)) << ' '
                    << hex6(static_cast<uint32_t>(k)) << ' ' << e.count << ' ' << e.cycles << '\n';
        }
    }

    bool CycleProfiler::write(const std::string &path)
    {
        std::ofstream out(path);
        if (!out)
            return false;
        write(out);
        return static_cast<bool>(out);
    }
} // namespace ooe::emu
