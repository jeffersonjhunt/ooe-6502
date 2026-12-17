#pragma once

/**
 * @file cycle_profiler.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief Where a run's CPU cycles go, counted exactly on the bus: by instruction, call and interrupt.
 * @version 0.1.0
 * @date 2026-12-17
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * A MachineObserver (bus_cycle.h): put it on a Session (Session::set_observer()) or the test API's Rig
 * (Rig::set_observer()), run, then write() the profile, whose format is docs/PROFILE.md's (version 1). It costs the
 * program no cycles: it only watches. oocc's util/profile/ reads the file with the program's symbols.
 *
 *   CycleProfiler profiler;        // before the Rig: it must outlive the machine it watches
 *   Rig rig;
 *   rig.set_observer(&profiler);   // before load(): the reset is counted too
 *   rig.load(machine, rom);
 *   rig.run(cycles);
 *   profiler.write("run.profile");
 *
 * How it counts (docs/PROFILE.md, "What the counts mean"). Each CPU cycle's length is the difference between its
 * BusCycle::cycle and the last one's, so wait states and the cycles a WAI waits are in it; of that, what bus masters
 * took (Decoder::stolen_cycles()'s difference) is DMA's, and the rest the current instruction's, from its opcode fetch
 * (BusCycle::sync) to the next. A hardware interrupt is seen at its first vector read (BusCycle::vector_pull) outside a
 * BRK or COP: its entry is the cycles before that back to the end of the instruction it interrupted, the pushes (the
 * entry's writes) and the two cycles before them, and those move from the instruction to the entry. A reset's vector
 * (FFFC) ends every call and interrupt; its five cycles before the vector are its entry's.
 *
 * Calls (JSR, JSL, JSR (a,X), BRK, COP) and interrupts are frames on one stack, each with the S its callee or handler
 * started with, read from the CPU at that instruction's opcode fetch (MachineObserver::CpuState). A frame ends when an
 * instruction starts with S above its S: its return has pulled the address, however the code got there (a tail jump,
 * a longjmp). Inclusive cycles are counted per interrupt depth: a frame's are its depth's cycles from its start to its
 * end, so the interrupts nested in it, and DMA, are not in them.
 *
 * The counts by address are a two-level table (a page of 256 instructions for each A23-A8 that runs, made when it
 * first does), so an instruction costs an indexed add and a read of S and P; calls and interrupts a hash lookup each.
 * A machine with no profiler pays nothing.
 */

#include "bus_cycle.h"

#include <array>
#include <cstdint>
#include <memory>
#include <ostream>
#include <string>
#include <unordered_map>
#include <vector>

namespace ooe::emu
{
    class CycleProfiler : public MachineObserver
    {
    public:
        static constexpr unsigned FORMAT_VERSION = 1; ///< docs/PROFILE.md's

        /// One instruction's counts (an `I` line).
        struct Instruction
        {
            uint64_t executions{0};
            uint64_t cycles{0};
            uint8_t opcode{0}; ///< the last fetched at its address
        };
        /// Calls from one site to one callee (a `C` line), or interrupts through one vector to one handler (an `X`).
        struct Edge
        {
            uint64_t count{0};
            uint64_t cycles{0}; ///< inclusive, counted once for a recursion
        };
        /// The longest stretch with interrupts off (an `irqoff` line).
        struct IrqOff
        {
            uint64_t cycles{0};
            uint32_t from{0}; ///< the first instruction run with I set
            uint32_t to{0};   ///< the first run with it clear again
            bool open{false}; ///< still set at the end: no `to`
        };

        CycleProfiler();
        ~CycleProfiler() override;
        CycleProfiler(const CycleProfiler &) = delete;
        CycleProfiler &operator=(const CycleProfiler &) = delete;

        void attach(const Decoder &bus, const std::string &cpu, ReadCpu read) override;
        void detach() override;
        void on_cycle(const BusCycle &c) override;

        /// Count the cycles since the last one seen, up to the CPU's count now: those a WAI or STP idled at the end
        /// of a run, no observer told of them (and what DMA took meanwhile). write() does it first.
        void catch_up();
        /// Forget every count (the machine stays attached): a profile from here.
        void clear();
        /// The profile, docs/PROFILE.md's version 1, counted up to now (catch_up()).
        void write(std::ostream &out);
        /// write() to a file. @return false if it can't be written
        bool write(const std::string &path);

        // ---- the counts, as write() gives them (catch_up() first for a run's last idle cycles) ------------------
        uint64_t total() const { return total_; }
        uint64_t dma() const { return dma_; }
        /// The interrupts' and resets' entries.
        uint64_t entry() const { return entry_ + (target_ == Target::Entry ? pending_ : 0); }
        /// The interrupts' inclusive cycles, their entries included: the `X` lines' sum.
        uint64_t interrupt() const;
        /// The instruction at `address` (A23-A0): zeros if it never ran.
        Instruction instruction(uint32_t address) const;
        /// Calls from `site` to `callee`.
        Edge call(uint32_t site, uint32_t callee) const;
        /// Interrupts through `vector` (its low byte's address) to `handler`.
        Edge interrupt(uint32_t vector, uint32_t handler) const;
        IrqOff irq_off() const;

    private:
        static constexpr uint32_t PENDING = 0xFFFFFFFF; ///< a frame's callee or handler, not run yet
        static constexpr size_t RING = 16;               ///< the current target's last cycles, for an entry to take

        enum class Target : uint8_t
        {
            Instruction, ///< pc_'s
            Entry,       ///< an interrupt's or a reset's entry (and a machine's first cycles, its reset's)
        };
        struct Frame
        {
            bool interrupt{false};
            uint32_t from{0};          ///< a call's site, an interrupt's vector
            uint32_t to{PENDING};      ///< the callee, the handler
            uint16_t s{0};             ///< S as the callee or handler started
            unsigned depth{0};         ///< the interrupt depth whose cycles it counts
            uint64_t start{0};         ///< levels_[depth] at its start
            bool counted{false};       ///< its cycles go in its Edge (not inside another of the same callee)
            Edge *edge{nullptr};       ///< once `to` is known
        };
        struct Cycle
        {
            uint32_t cycles{0};
            bool write{false};
        };
        using Page = std::array<Instruction, 256>;

        Instruction &at(uint32_t address);
        void begin_instruction(uint32_t address, uint8_t opcode, bool is65816, uint64_t now);
        void begin_vector(uint32_t address);
        /// A call frame for the call instruction just ended, its callee starting with S `s`.
        void push_call(uint16_t s);
        /// The calls' or the interrupts' counts with the open frames' cycles so far added.
        std::unordered_map<uint64_t, Edge> with_open(bool interrupts) const;
        /// The current target's cycles to its count.
        void flush();
        /// `n` cycles to the current target and depth.
        void charge(uint64_t n);
        /// The top frame's callee or handler is `address`: counted from now.
        void resolve(uint32_t address);
        void close_top();
        /// Every frame, as a reset or a new machine ends them.
        void close_all();
        void ring_add(uint32_t cycles, bool write);
        void irq_flag(bool set, uint32_t address, uint64_t now);
        static uint64_t key(uint32_t a, uint32_t b) { return static_cast<uint64_t>(a) << 32 | b; }

        const Decoder *bus_{nullptr};
        ReadCpu read_;
        std::string cpu_;
        bool fresh_{true}; ///< no cycle of this machine seen yet
        uint64_t last_cycle_{0};
        uint64_t last_stolen_{0};

        uint64_t total_{0}, dma_{0}, entry_{0};
        Target target_{Target::Entry};
        uint32_t pc_{0};
        uint8_t opcode_{0};
        bool soft_vector_{false}; ///< the current instruction is a BRK or COP: its vector read is its own
        bool vectoring_{false};   ///< the last cycle read a vector
        uint64_t pending_{0};     ///< the current target's cycles, not yet in its count
        std::array<Cycle, RING> ring_{};
        size_t ring_n_{0};

        std::vector<std::unique_ptr<Page>> pages_; ///< by A23-A8
        std::unordered_map<uint64_t, Edge> calls_, interrupts_;
        std::unordered_map<uint64_t, unsigned> active_; ///< callee and depth: calls of it open there
        std::vector<Frame> frames_;
        std::vector<uint64_t> levels_{0}; ///< cycles counted at each interrupt depth
        unsigned depth_{0};
        bool call_pending_{false}; ///< the instruction now is a call: its frame starts after it
        uint32_t call_site_{0};
        uint16_t call_s_{0};

        bool irq_off_{false};
        uint64_t off_since_{0};
        uint32_t off_from_{0};
        IrqOff longest_{};
    };
} // namespace ooe::emu
