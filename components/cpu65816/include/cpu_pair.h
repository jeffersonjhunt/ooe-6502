#pragma once

/**
 * @file cpu_pair.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The dual-816 card's two W65C816S on one bus, interleaved cycle by cycle.
 * @version 0.5.0
 * @date 2026-12-27
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooe-6502 issue 113 (Dual-816 E4) made the pair a whole instruction at a time (the design's option (b)); issue 115
 * (E6), by the same design (the oocs wiki's "dual-816 E1 two cores", its option (a) and section 5.2), interleaves the
 * two cores cycle by cycle, so the reference model's order (oo-2's hw/design.md, "The dual-816 card in the emulator",
 * section 4) holds inside instructions as well as between them. The run loops make a CpuPair only when the machine
 * fits CPU 1 (its second `cpu w65c816s` line, with the switch on); a machine with one CPU steps its core on the
 * decoder as before, and none of this is reached.
 *
 * - **The rule:** the cycle that starts first is made first. CPU 1's cycle n starts 16 master ticks after CPU 0's
 *   (CPU1_TICKS); each core's next cycle is put at its tick on the bus's timeline (Timeline::tick_of(), the picked
 *   speed's), and CPU 0's goes first when it is at or before CPU 1's. Nothing else decides the order, and it depends
 *   only on the two counts and the timeline, so the same input gives the same run.
 * - **A core that pauses inside an instruction** (the design's 5.2, replay to a cycle): each core makes its cycles
 *   through a port of the pair's (a Bus). An instruction starts from a snapshot of the core (Cpu65816::snapshot());
 *   each cycle the port makes on the decoder is logged. When the core's next cycle would start after the other's, the
 *   port answers the rest of the instruction with nothing (no bus cycle, no observer), and the core is put back to its
 *   snapshot. When its turn comes again the instruction is run from the start once more, the logged cycles answered
 *   from the log (no bus cycle, no observer: each cycle reaches the bus and the observers once), and the first new one
 *   made on the bus. An instruction is whole when a run reaches its end: its log is dropped. A core that can be
 *   paused shows the registers and count of its instruction's start (snapshot) until it is whole.
 * - **Only one core running** (the other in WAI or STP, parked, or held in reset): its instructions go straight to the
 *   decoder through its port, whole, with nothing logged, so a machine whose CPU 1 is idle runs nearly as fast as
 *   with one core.
 * - **Section 4's order:** in CPU 0's cycle n its read comes first, then CPU 1's write of cycle n-1 lands, then CPU 0's
 *   write; CPU 1's cycle n comes after. A write of CPU 1's to memory is made on the bus at its cycle (its wait states
 *   and the devices' are its own), and CPU 0's next read of the same place, before it lands, is answered with what
 *   was there before. The write has landed by CPU 0's next cycle or CPU 1's own next.
 * - **The lock** (the card's MLB rule): while one CPU holds the lock, the other's locked cycle or write to memory is
 *   refused and repeats a cycle later (RDY, counted as wait states); with nobody holding it, a CPU that held it last
 *   starts no locked sequence while the other waits for it. A CPU's lock is taken by its first locked cycle and let go
 *   when its last locked write is made (CPU 1's when that write lands): its next cycle is not locked. A DMA controller
 *   keeps each CPU's lock apart and holds its RAM writes for either (DmaController's locked_). An interrupt's entry is
 *   made whole, outside the rule (it is not an instruction; its writes are the stack's).
 * - **The bus follows the core that runs** (Decoder::select_cpu()): its time is that core's count and its pins that
 *   core's last, and the bridge is told (NorthBridge::set_reader()) so that its copies of the registers for each CPU,
 *   the private page and its queue's per-CPU state are that CPU's. The decoder is told before each cycle. A device the core
 *   behind reaches has already been caught up by the core ahead, by at most a cycle (an interrupt's entry, or with
 *   one core running, an instruction), and stays where it is (a device is never moved back).
 * - **A core that can't run isn't stepped:** CPU 1 held in reset (RUN1 clear) or parked (PARK1), and either core in
 *   WAI or STP while the other runs. After each instruction it is brought level with the core that ran
 *   (Cpu65816::idle_to()), its idle cycles counted with no bus cycle. With neither able to run, CPU 0 steps its idle
 *   cycle, so time moves and interrupts are sampled, and CPU 1 follows.
 * - **Interrupts:** each core samples its own /IRQ (Decoder::irq(cpu)) after each of its own instructions, as one CPU
 *   does. A core in WAI is sampled after each of the other's instructions too, and woken when its line is high: brought
 *   level, then its irq(), which ends WAI and takes the interrupt if I is clear. The IPI is a level held until IPIACK,
 *   so one sent just before the WAI is still pending when the WAI begins, and the sample after it wakes the core at
 *   once. Before each sample an alongside DMA controller is caught up to the bus's time (Decoder::catch_up_master()),
 *   so its terminal count is seen. NMI is CPU 0's alone: the run loop's, after finish(0).
 * - **Starting CPU 1** (oo-2's hw/design.md, "Starting CPU 1"): at the first boundary after RUN1 is set, CPU 1 is put
 *   level with CPU 0 and reset; its reset vector fetch is the bridge's START1, which sets SEEN. RUN1 cleared holds it in
 *   reset again from its next cycle boundary (what it made of its instruction stands, the rest is dropped, its lock
 *   freed, so a 16-bit store can be cut between its bytes, as the spec warns); PARK1 stops it at its next instruction
 *   boundary and resumes it where it was. A /RESET of the
 *   machine (reset()) clears CPUCTL, so CPU 1 is held.
 *
 * **0.3.0, the resumable cores** (ooe-6502 issue 123, E7's B: the speed design's option B). With both cores running,
 * each core's instruction runs as a coroutine (Resumable816, cpu65816_resumable.h, private) that pauses before a cycle
 * the rule doesn't let it make yet, and continues from that cycle when its turn comes: each cycle is made once, and
 * nothing is logged or run again. The rule's order and the lock are one function (attempt()) for both ways, so the
 * order is the same by construction. The replay above stays, as the exact mode the tests compare it with
 * (set_exact(), for tests alone: the Session sets it only in the testhooks variant).
 *
 * **0.4.0, the lock by bytes** (ooe-6502 issue 125; oo-2's hw/design.md at oo-2 main 7632b72, "The lock", from oo-2
 * pull request 61): the card's rule, and the default (set_lock_by_address()). The lock bullet above is the first rule,
 * kept as `lock=card`.
 */

#include <cstdint>
#include <memory>
#include <vector>

#include "cpu65816.h"
#include "decoder.h"

namespace ooe::emu
{
    class CpuPair final : public Decoder::LockHolder
    {
    public:
        static constexpr unsigned CPUS = 2;
        /// CPU 1's cycle n starts this many master ticks after CPU 0's (oo-2's hw/design.md, the reference model).
        static constexpr uint64_t CPU1_TICKS = 16;

        /// One step: the core whose instruction became whole (or that idled) and that instruction's cycles
        /// (Cpu65816::step()'s); an interrupt entry that follows it, on either core, isn't counted here.
        struct Turn
        {
            unsigned cpu{0};
            unsigned cycles{0};
        };

        /// `cpu0` the machine's CPU (not owned) on `bus` (not owned); CPU 1 is a core of this pair's own on the same bus,
        /// held in reset until RUN1. Both must outlive the pair. CPU 0 makes its cycles through the pair's port from
        /// here (Cpu65816::set_bus()); the pair's destructor gives it the bus back.
        CpuPair(Cpu65816 &cpu0, Decoder &bus);
        ~CpuPair() override;
        CpuPair(const CpuPair &) = delete;
        CpuPair &operator=(const CpuPair &) = delete;

        /// CPU `n`'s core: 0 the machine's, 1 the pair's own.
        Cpu65816 &core(unsigned n) { return n == 1 ? cpu1_ : cpu0_; }
        const Cpu65816 &core(unsigned n) const { return n == 1 ? cpu1_ : cpu0_; }
        /// CPU 0's count: the machine's time (its instruction's start while it is part-way through one).
        uint64_t cycles() const { return cpu0_.cycles(); }
        /// CPU 1 is out of reset: RUN1 set and its reset made.
        bool started() const { return started_; }
        /// CPU `n` would be stepped: running (not in WAI or STP), and for CPU 1 started and not parked (parked only
        /// between instructions: one part-way through is finished first).
        bool runnable(unsigned n) const;
        /// CPU 1 can still run, so time must move: runnable, or started, not parked and in WAI, where its tick, an IPI
        /// or a card's interrupt routed to it can wake it (R118-5). With CPU 0 in STP the machine stops only without
        /// this.
        bool cpu1_alive() const;
        /// (0.2.0) CPU `n` is between instructions: not part-way through one, so its registers are its own and its next
        /// step starts an instruction (where a breakpoint on its fetch is asked).
        bool at_boundary(unsigned n) const { return !mid_[n % CPUS] && port_[n % CPUS].log.empty(); }
        /// The core whose next cycle starts first (CPU 0 on a tie, or when neither can run).
        unsigned next() const;
        /// Cycles, on the two cores in the rule's order, until one's instruction is whole (an idle cycle of CPU 0's when
        /// neither can run); then that core's interrupt sampled, and the other's if it is in WAI, as below, and a core
        /// that can't run brought level. The other core may be left part-way through an instruction.
        Turn step();
        /// (0.2.0) CPU `n` part-way through an instruction: its instruction made whole now, on its own, then sampled as
        /// step() does. Before the run loop gives CPU 0 its NMI, so the interrupt comes between instructions.
        void finish(unsigned n);
        /// After a /RESET of the machine (Decoder::reset() or pulse_reset(), which clear CPUCTL): CPU 1 held in reset, the
        /// bus CPU 0's, an instruction either core was part-way through dropped (the reset ends it). The caller resets
        /// CPU 0, after home().
        void reset();
        /// The bus CPU 0's (its time and pins), for what the run loop does between steps with CPU 0 (its NMI, a reset).
        void home();
        /// Watch both cores' cycles (CPU 1's with BusCycle::STATUS_CPU1 set), each cycle once as it reaches the bus.
        /// Not owned; nullptr to stop. (0.2.0: CPU 0's as well, through its port; set it here, not on the core.)
        void set_observer(CycleObserver *observer);
        /// (0.2.0) CPU `cpu` holds the lock: part-way through its locked instruction, by the lock rule (CPU 1's until its
        /// last write lands). The bus asks it (Decoder::set_lock_holder()) for the DMA controller and the external grant,
        /// so a CPU that has stopped (parked, held in reset, in WAI or STP) holds neither.
        bool holds_lock(unsigned cpu) const override { return by_address_ ? held_[cpu % CPUS].n != 0 : holder_ == cpu; }
        /// (0.4.0) The lock by bytes (the default), while both cores run through the pair's turns (admit()): DMA asks
        /// by address (holds_byte()). With one core running (the other in WAI, parked, held in reset or stopped) it
        /// runs straight to the decoder and no bytes are held, so DMA keeps the MLB rule, as with no pair (R128-1).
        bool by_bytes() const override { return by_address_ && interleaving_; }
        /// (0.4.0) Either CPU holds the RAM byte at bus address `where` (DMA's question, the lock by bytes).
        bool holds_byte(uint32_t where) const override
        {
            const uint32_t key = offset_of(where); // memory and the top megabyte's alike: the byte's real address
            return held_[0].has(key) || held_[1].has(key);
        }
        /// (0.3.0) For tests alone: E6's replay (on), or the resumable cores (off, the default), the order and the lock
        /// the same. Taken at the next step with both cores between instructions.
        void set_exact(bool on) { want_exact_ = on; }
        bool exact() const { return exact_; }
        /// (0.4.0) The lock by bytes, oo-2's rule (hw/design.md, "The lock"; the machine file's `cpu w65c816s name=cpu1`
        /// line, `lock=address` or nothing): on, the default; off, the design's first rule (`lock=card`, the bullet
        /// above), for comparing. By bytes:
        ///   - A CPU's locked sequence starts at its first locked data read (MLB, VDA, a read) and holds bytes(a): a and
        ///     a + 1 in 24 bits, each through its private page (Decoder::memory_where_long()), and $000000 too when a is
        ///     $00FFFF, from the start, whatever the width. It ends at its first cycle without MLB, CPU 1's when its last
        ///     write lands (a last write to a card's register frees it at once).
        ///   - A start is refused while a byte of it is held by the other CPU or is CPU 1's pending write (issue 125's
        ///     hole), and then waits for those bytes; and while a byte of it is one the other CPU waits for (the waiter
        ///     goes first), which makes no waiter.
        ///   - The other CPU's RAM writes and locked cycles to a held byte are refused, and wait for it; its plain
        ///     reads, and its plain writes to a card's register (the queue keeps their order), are not.
        ///   - So a CPU inside its sequence never waits, both may hold bytes at once, and no byte is shared.
        ///   - I/O: a locked instruction on a card's register holds its addresses as on RAM.
        ///   - DMA's writes to RAM wait only for a held byte, either byte of a word (by_bytes(), holds_byte(): narrowed
        ///     DMA, the owner, 2026-12-27); its reads never wait. With one CPU (no pair), or one core running, DMA
        ///     keeps the MLB rule: its writes wait for the whole locked instruction. The spec has them wait for CPU 0's
        ///     held bytes alone; only the timing differs (R128-3).
        ///   - Clearing RUN1 empties CPU 1's held and waiting bytes; the external grant waits on holds_lock(), a CPU
        ///     inside a sequence.
        /// The waiter-first line is kept as the spec has it, but the emulator never reaches it: a refused cycle is tried
        /// again at the CPU's next cycle, and a holder can't start again within 3 cycles (its opcode and operand
        /// fetches), so the waiter has always gone first (R128-2).
        /// Held bytes are keyed by their read route. Under the boot shadow (reads from flash, writes to RAM) and
        /// Apple IIe mode's map, a byte's read and write routes can differ, and a hold may then miss the other CPU's
        /// write to it (R128-5): no OODOS code locks there.
        /// The emulator's, not the spec's: the compare is made where the cycle is asked for (admit()), and DMA asks
        /// at its catch-up before each CPU cycle, which is the spec's order to within the cycle. Set before the pair
        /// runs.
        void set_lock_by_address(bool on) { by_address_ = on; }
        bool lock_by_address() const { return by_address_; }

    private:
        friend class Resumable816; // its cycles: attempt()
        static constexpr unsigned NOBODY = CPUS;
        static constexpr uint64_t NO_LIMIT = ~uint64_t{0};
        enum class Kind : uint8_t
        {
            Read,
            Write,
            Idle
        };
        /// A cycle a core made on the bus, as the port answered it.
        struct Made
        {
            Kind kind;
            uint8_t data;
            bool abort;
            unsigned waits;
        };
        /// A core's way to the bus: straight to the decoder (between runs, or with the other core not running), or a
        /// run of the core's instruction from its snapshot (replay, then new cycles to the limit, then nothing).
        class Port final : public Bus, public CycleObserver
        {
        public:
            Port(CpuPair &pair, unsigned cpu) : pair_(pair), cpu_(cpu) {}
            uint8_t read(uint16_t addr) override { return pair_.bus_.read(addr); }
            void write(uint16_t addr, uint8_t data) override { pair_.bus_.write(addr, data); }
            uint8_t peek(uint16_t addr) const override { return pair_.bus_.peek(addr); }
            uint8_t read_long(uint32_t addr) override { return pair_.bus_.read_long(addr); }
            void write_long(uint32_t addr, uint8_t data) override { pair_.bus_.write_long(addr, data); }
            uint8_t peek_long(uint32_t addr) const override { return pair_.bus_.peek_long(addr); }
            // Straight to the decoder, inline, when nothing of the pair's is between (one core running).
            uint8_t read_cycle(uint32_t addr, uint8_t status) override
            {
                if (!straight())
                    return pair_.cycle(cpu_, Kind::Read, addr, 0, status);
                const uint8_t v = pair_.bus_.Decoder::read_cycle(addr, status);
                answered();
                return v;
            }
            void write_cycle(uint32_t addr, uint8_t data, uint8_t status) override
            {
                if (!straight())
                {
                    (void)pair_.cycle(cpu_, Kind::Write, addr, data, status);
                    return;
                }
                pair_.bus_.Decoder::write_cycle(addr, data, status);
                answered();
            }
            void idle() override
            {
                if (!straight())
                {
                    (void)pair_.cycle(cpu_, Kind::Idle, 0, 0, 0);
                    return;
                }
                pair_.bus_.Decoder::idle();
                answered();
            }
            void vector_pull(bool active) override { pair_.bus_.vector_pull(active); }
            unsigned wait_states() const override { return waits; }
            bool take_abort() override
            {
                const bool a = abort;
                abort = false;
                return a;
            }
            void on_cycle(const BusCycle &c) override
            {
                if (fresh && pair_.observer_)
                    pair_.observer_->on_cycle(c);
            }

            bool straight() const
            {
                return !running && !pair_.shadow_ && !pair_.letting1_ && pair_.bus_.cpu() == cpu_;
            }
            void answered()
            {
                waits = pair_.bus_.Decoder::wait_states();
                abort = pair_.bus_.Decoder::take_abort();
                fresh = true;
            }

            // The answer to the core's latest cycle.
            unsigned waits{0};
            bool abort{false};
            bool fresh{false}; ///< it reached the bus now: the observers see it

            // A run (CpuPair::run()).
            bool running{false};
            bool stopped{false};      ///< past the limit, or refused: the rest answered with nothing
            uint64_t limit{NO_LIMIT}; ///< the tick a new cycle must start before (CPU 0: at or before)
            bool by_other{false};     ///< (0.3.0) the resumable cores': the limit is the other core's next cycle, at
            uint64_t other{0};        ///< count `other` (attempt() compares counts where that is the same rule)
            size_t index{0};          ///< the next cycle's place in the log
            uint64_t count{0};        ///< the count before the next cycle
            unsigned stall{0};        ///< cycles refused by the lock before the next new cycle (RDY)
            uint64_t pos{0};          ///< part-way: where its next cycle starts (its count)
            Cpu65816::Snapshot snap{};
            std::vector<Made> log; ///< the instruction's cycles made so far; empty between instructions

        private:
            CpuPair &pair_;
            unsigned cpu_;
        };

        /// A cycle of core `k`'s, by its port's mode.
        uint8_t cycle(unsigned k, Kind kind, uint32_t addr, uint8_t data, uint8_t status);
        /// (0.3.0) The rule for a new cycle of CPU `k`'s, both ways' (the replay's and the resumable cores'): at count
        /// `count` (plus the cycles the lock has refused it), made on the decoder if it starts before the port's limit
        /// and the lock lets it, with VPB for `vector`. @return made, `v` its data
        bool attempt(unsigned k, Kind kind, uint32_t addr, uint8_t data, uint8_t status, uint64_t count, bool vector,
                     uint8_t &v)
        {
            return !later(k, kind, status, count) && admit(k, kind, addr, data, status, count, vector, v);
        }
        /// attempt()'s first half: the lock this core holds let go by a cycle that isn't locked, then whether the
        /// other core's cycle comes first (the port's limit). Inline: the resumable core asks it before every cycle.
        bool later(unsigned k, Kind kind, uint8_t status, uint64_t count)
        {
            if (kind != Kind::Idle && !(status & BusCycle::STATUS_MLB) && (holder_ == k || held_[k].n))
                release(k);
            const Port &p = port_[k];
            const uint64_t at = count + p.stall;
            if (p.by_other)
            {
                if (by_counts(at, p.other))
                    return k == 0 ? at > p.other : at >= p.other; // the rule below, by counts (by_counts())
                return k == 0 ? tick(0, at) > tick(1, p.other) : tick(1, at) >= tick(0, p.other);
            }
            const uint64_t t = tick(k, at);
            return k == 0 ? t > p.limit : t >= p.limit;
        }
        /// (0.5.0, issue 130) A new cycle of the resumable core's, by the quick way when the lock has nothing to do:
        /// by bytes, nothing held, waited for or landing, no locked pins and no vector pull, and not a write of
        /// CPU 1's while both run (it lands late: make()). Then later()'s rule and the cycle made as admit() would
        /// make it, without its tests. QUICK_NO: not quiet, the whole rule (later(), admit()); QUICK_LATER: the
        /// other's cycle first; QUICK_MADE: made, `v` its data.
        enum Quick : uint8_t
        {
            QUICK_NO,
            QUICK_LATER,
            QUICK_MADE,
        };
        /// quick()'s test: the lock has nothing to do with this cycle.
        bool quiet(unsigned k, Kind kind, uint8_t status, bool vector) const
        {
            return by_address_ && !vector && !(status & BusCycle::STATUS_MLB) && !shadow_ && !letting1_ &&
                   holder_ == NOBODY && !(held_[0].n | held_[1].n | waiting_on_[0].n | waiting_on_[1].n) &&
                   !(k == 1 && kind == Kind::Write && interleaving_);
        }
        Quick quick(unsigned k, Kind kind, uint32_t addr, uint8_t data, uint8_t status, uint64_t count, bool vector,
                    uint8_t &v)
        {
            // The turn first (later()'s rule): most cycles of two busy CPUs wait for the other's. later() would let
            // go of a lock this core holds: that is the whole rule's to do.
            Port &p = port_[k];
            const uint64_t at = count + p.stall;
            bool after = false;
            if (p.by_other)
                after = by_counts(at, p.other) ? (k == 0 ? at > p.other : at >= p.other)
                                               : (k == 0 ? tick(0, at) > tick(1, p.other) : tick(1, at) >= tick(0, p.other));
            else
                after = k == 0 ? tick(0, at) > p.limit : tick(1, at) >= p.limit;
            if (after)
                return holder_ == k || held_[k].n ? QUICK_NO : QUICK_LATER;
            if (!quiet(k, kind, status, vector))
                return QUICK_NO;
            v = made(k, kind, addr, data, status, at);
            return QUICK_MADE;
        }
        /// admit()'s, quiet() (nothing refused, held or landing): the cycle made at count `at`, its waits and abort.
        uint8_t made(unsigned k, Kind kind, uint32_t addr, uint8_t data, uint8_t status, uint64_t at)
        {
            Port &p = port_[k];
            uint8_t v = data;
            waiting_[k] = false;
            bus_.select_cpu(k, at);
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
            p.waits = bus_.Decoder::wait_states() + p.stall;
            p.stall = 0;
            p.abort = bus_.Decoder::take_abort();
            p.fresh = true;
            return v;
        }
        /// attempt()'s second half, its turn come: the lock's refusal, else the cycle made.
        bool admit(unsigned k, Kind kind, uint32_t addr, uint8_t data, uint8_t status, uint64_t count, bool vector,
                   uint8_t &v);
        /// The cycle made on the decoder, CPU `k`'s, at count `at`.
        uint8_t make(unsigned k, Kind kind, uint32_t addr, uint8_t data, uint8_t status, uint64_t at);
        /// CPU `k`'s instruction run from its snapshot to `limit`: true when it is whole.
        bool run(unsigned k, uint64_t limit);
        /// (0.3.0) The same by the resumable core: begun or continued from its paused cycle. True when it is whole.
        bool run_fast(unsigned k, uint64_t limit);
        bool run_mode(unsigned k, uint64_t limit) { return exact_ ? run(k, limit) : run_fast(k, limit); }
        /// CPU `k`'s instruction under way by the resumable core dropped (a reset, RUN1 cleared, a mode change).
        void drop_fast(unsigned k);
        /// After CPU `n`'s instruction is whole (or its idle cycle): its interrupt, the other's wake, levelling, RUN1.
        void boundary(unsigned n);
        /// CPU 1's last write has landed: its old value no longer answers CPU 0, and a lock it was letting go is free.
        void land1();
        /// CPU `k`'s lock let go (CPU 1's when its last write lands, with CPU 0 interleaved).
        void release(unsigned k);
        /// The tick CPU `k`'s cycle at count `n` starts at.
        uint64_t tick(unsigned k, uint64_t n) const;
        /// (0.3.0) The rule's order by the counts alone: CPU 0's cycle at count `a` starts at or before CPU 1's at `b`
        /// exactly when a <= b, if both are at or after the timeline's anchor and every cycle there is longer than
        /// CPU1_TICKS. (a <= b: tick_of(a) <= tick_of(b); a > b: tick_of(a) >= tick_of(b) + CPU1_TICKS + 1.)
        bool by_counts(uint64_t a, uint64_t b) const
        {
            const Timeline &t = bus_.timeline();
            return t.shortest() > CPU1_TICKS && a >= t.anchor() && b >= t.anchor();
        }
        /// (0.3.0) Of two running cores, the one whose cycle starts first (CPU 0's on a tie): next()'s rule.
        unsigned first() const
        {
            const uint64_t a = pos(0), b = pos(1);
            if (!exact_ && by_counts(a, b))
                return a <= b ? 0u : 1u; // the same order, without the ticks (by_counts())
            return tick(0, a) <= tick(1, b) ? 0u : 1u;
        }
        /// Where CPU `k`'s next cycle is: its count, or part-way through an instruction where its run stopped.
        uint64_t pos(unsigned k) const { return at_boundary(k) ? core(k).cycles() : port_[k].pos; }
        void select(unsigned n);
        /// RUN1 as the bridge holds it: CPU 1 started at its first boundary after RUN1 is set, held when it is clear.
        void follow_run1();
        /// CPU `k`, not stepped, brought level with CPU `n`, which was.
        void level(unsigned k, unsigned n);

        Cpu65816 &cpu0_;
        Decoder &bus_;
        Cpu65816 cpu1_;
        Port port_[CPUS];
        std::unique_ptr<Resumable816> fast_[CPUS]; ///< (0.3.0) each core's resumable twin
        bool mid_[CPUS]{};                         ///< its instruction under way, a cycle of it made
        bool exact_{false};                        ///< E6's replay (set_exact())
        bool want_exact_{false};
        CycleObserver *observer_{nullptr};
        bool started_{false};
        bool interleaving_{false}; ///< both cores running: a run stops at the other's next cycle
        // The lock (the card's MLB rule).
        unsigned holder_{NOBODY};
        /// (0.4.0) The lock by bytes (set_lock_by_address(), the default): a set of bytes by key (key()), at most a
        /// sequence's three: bytes(a). holder_ stays NOBODY then.
        struct Bytes
        {
            static constexpr unsigned MAX = 3; ///< a, a + 1, and $000000 after $00FFFF
            uint32_t key[MAX]{};
            unsigned n{0};
            bool has(uint32_t k) const
            {
                for (unsigned i = 0; i < n; ++i)
                    if (key[i] == k)
                        return true;
                return false;
            }
            bool meets(const Bytes &o) const
            {
                for (unsigned i = 0; i < n; ++i)
                    if (o.has(key[i]))
                        return true;
                return false;
            }
            void add(uint32_t k)
            {
                if (n < MAX && !has(k))
                    key[n++] = k;
            }
        };
        /// A byte's key: a RAM byte's real address (Decoder::memory_where_long(), after CPU `k`'s private page, the top
        /// megabyte's as memory's), else an I/O or other address's own, tagged apart (IO_KEY).
        static constexpr uint32_t IO_KEY = 1u << 24;
        uint32_t key(unsigned k, uint32_t addr, uint8_t status, uint64_t at, bool write);
        /// bytes(k, a): the bytes a sequence of CPU `k`'s that starts at its own address `a` holds.
        Bytes bytes(unsigned k, uint32_t addr, uint8_t status, uint64_t at);
        Bytes held_[CPUS];    ///< (0.4.0) each CPU's held bytes, from its sequence's start to its end
        Bytes waiting_on_[CPUS]; ///< (0.4.0) the bytes a CPU refused by a hold or a pending write waits for
        bool by_address_{true};
        uint32_t shadow_where_{0}; ///< (0.3.0) the memory CPU 1's pending write reaches (shadow_), held until it lands
        unsigned last_holder_{NOBODY};
        bool waiting_[CPUS]{}; ///< refused by the lock, to repeat
        bool checked_[CPUS]{}; ///< (0.3.0) the resumable core's instruction checked against its core in this step()
        bool letting1_{false}; ///< CPU 1's lock is let go when its last write lands
        // CPU 1's last write to memory, until it lands: CPU 0's read of the same place before then reads `old`.
        bool shadow_{false};
        uint32_t shadow_physical_{0};
        uint8_t shadow_module_{0};
        uint8_t shadow_old_{0};
    };
} // namespace ooe::emu
