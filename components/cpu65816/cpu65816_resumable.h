#pragma once

/**
 * @file cpu65816_resumable.h
 * @brief CpuPair's resumable W65C816S: the core's instructions as C++20 coroutines that pause before a cycle.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Private to emu_cpu65816 (C++20; the public headers stay C++17). ooe-6502 issue 123, E7's B (the speed design's
 * option B): with both CPUs running, each core's instruction runs as a coroutine. Each of its cycles asks the pair
 * first (CpuPair::attempt(), the rule's order and the lock); when the other CPU's cycle comes first, or the lock
 * refuses it, the core pauses there, and the pair makes that cycle itself when its turn comes and continues the
 * instruction from it. Each cycle is made once, in the order E6's replay makes them (cpu_pair.h): nothing is logged
 * or run again.
 *
 * - **The same instructions:** cpu65816_ops.inc, compiled here as coroutines (cpu65816_resumable.cpp) and in
 *   cpu65816.cpp as Cpu65816's plain functions. This class derives from Cpu65816 and hides the functions that make
 *   cycles with its own; the ones that make none (flags, the ALU's arithmetic) are the base's.
 * - **On a copy:** an instruction starts from a copy of the core's state (begin()) and is copied back when it is whole
 *   (the pair's restore()), so the core shows its instruction's start until then, as under E6.
 * - **The cycles** (read(), write(), io() and those built on them, below) are awaiters, not coroutines: a cycle the
 *   pair makes at once costs no frame. The coroutines' frames come from an arena of the core's own, so nothing is
 *   allocated an instruction.
 */

#include <coroutine>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <new>
#include <type_traits>
#include <utility>

#include "cpu65816.h"

namespace ooe::emu
{
    class CpuPair;

    namespace resumable
    {
        /// A frame's memory: the arena of the core running now (Resumable816::begin() or resume() on this thread),
        /// else the heap. Freed in reverse, so the arena is a stack.
        void *frame_alloc(std::size_t n);
        void frame_free(void *p, std::size_t n) noexcept;

        struct PromiseBase
        {
            std::coroutine_handle<> caller; ///< resumed when this one ends: none for the instruction's own

            std::suspend_always initial_suspend() noexcept { return {}; }
            struct Final
            {
                bool await_ready() noexcept { return false; }
                template <class P>
                std::coroutine_handle<> await_suspend(std::coroutine_handle<P> h) noexcept
                {
                    const std::coroutine_handle<> c = h.promise().caller;
                    return c ? c : std::noop_coroutine();
                }
                void await_resume() noexcept {}
            };
            Final final_suspend() noexcept { return {}; }
            void unhandled_exception() noexcept { std::terminate(); }

            // The usual pair, not one taking the core (GCC 14's -Wmismatched-new-delete takes a coroutine's
            // operator new(size, core&, args...) beside operator delete(void*, size) for a mismatch): the core is the
            // one running (frame_alloc()).
            static void *operator new(std::size_t n) { return frame_alloc(n); }
            static void operator delete(void *p, std::size_t n) noexcept { frame_free(p, n); }
        };

        template <class T>
        struct Promise;

        /// A coroutine of the core's that gives a T (or nothing): started when it is awaited, by its caller.
        template <class T>
        class [[nodiscard]] Co
        {
        public:
            using promise_type = Promise<T>;
            using Handle = std::coroutine_handle<promise_type>;

            Co() = default;
            explicit Co(Handle h) : h_(h) {}
            Co(Co &&o) noexcept : h_(std::exchange(o.h_, {})) {}
            Co &operator=(Co &&o) noexcept
            {
                if (this != &o)
                {
                    if (h_)
                        h_.destroy();
                    h_ = std::exchange(o.h_, {});
                }
                return *this;
            }
            Co(const Co &) = delete;
            Co &operator=(const Co &) = delete;
            ~Co()
            {
                if (h_)
                    h_.destroy();
            }

            bool await_ready() const noexcept { return false; }
            std::coroutine_handle<> await_suspend(std::coroutine_handle<> caller) noexcept
            {
                h_.promise().caller = caller;
                return h_;
            }
            T await_resume() const noexcept
            {
                if constexpr (!std::is_void_v<T>)
                    return h_.promise().value;
            }

            Handle handle() const { return h_; }
            explicit operator bool() const { return static_cast<bool>(h_); }

        private:
            Handle h_{};
        };

        template <class T>
        struct Promise : PromiseBase
        {
            T value{};
            Co<T> get_return_object() { return Co<T>(Co<T>::Handle::from_promise(*this)); }
            void return_value(T v) noexcept { value = std::move(v); }
        };
        template <>
        struct Promise<void> : PromiseBase
        {
            Co<void> get_return_object() { return Co<void>(Co<void>::Handle::from_promise(*this)); }
            void return_void() noexcept {}
        };
    } // namespace resumable

    class Resumable816 final : public Cpu65816
    {
    public:
        template <class T>
        using Co = resumable::Co<T>;

        /// CPU `k`'s, for `pair`, on `bus` (replaced by the core's at each begin()).
        Resumable816(CpuPair &pair, unsigned k, Bus &bus) : Cpu65816(bus), pair_(&pair), k_(k) {}
        /// With no pair, for testing::step_resumable(): it pauses before every cycle, and step_paused() makes each.
        explicit Resumable816(Bus &bus) : Cpu65816(bus), pair_(nullptr), k_(0) {}
        Resumable816(const Resumable816 &) = delete;
        Resumable816 &operator=(const Resumable816 &) = delete;
        /// Its frames freed here, while the arena they are in still lives (members end in reverse: root_ after it).
        ~Resumable816() { drop(); }
        /// A core's bus (testing::step_resumable()'s).
        static Bus &bus_of(Cpu65816 &core) { return *core.bus_; }

        /// (Without a pair.) `core`'s next instruction run as the coroutines, paused before each of its cycles and
        /// resumed with the cycle made on the core's bus; then `core` given the result. A core not running: its
        /// step(). @return the cycles, as Cpu65816::step()'s
        unsigned step_paused(Cpu65816 &core);

        /// An instruction is under way (begun, not yet whole or dropped).
        bool active() const { return static_cast<bool>(root_); }
        /// One of its cycles has been made.
        bool made_any() const { return made_any_; }
        /// The instruction from `core`'s state (a Running core): run until it is whole or a cycle can't be made now.
        /// @return whole
        bool begin(const Cpu65816 &core);
        /// The cycle it paused before (its count, for the rule; the pair makes it with attempt()).
        struct Pending
        {
            uint8_t kind; ///< CpuPair::Kind's
            uint32_t addr;
            uint8_t data;
            uint8_t status;
            bool vector;
            uint64_t count; ///< the count before it
        };
        const Pending &pending() const { return wait_->pending; }
        /// The pair made the cycle it paused before, which read `v`: run on until whole or paused again. @return whole
        bool resume(uint8_t v);
        /// (issue 126) The pair made the cycle it paused before, `v` its data: the coroutine to go on with, for a
        /// hand-over (resume()'s first half).
        std::coroutine_handle<> give(uint8_t v);
        /// The instruction begun has come whole (and not yet been dropped).
        bool whole() const { return root_ && root_.handle().done(); }
        /// The instruction dropped (a reset, a change from outside): nothing of it is kept here.
        void drop();

        /// The arena (frame_alloc()).
        static constexpr std::size_t ARENA = 64 * 1024;

    private:
        friend void *resumable::frame_alloc(std::size_t);
        friend void resumable::frame_free(void *, std::size_t) noexcept;

        enum Post : uint8_t
        {
            NONE,
            FETCH,  ///< PC on a byte
            PUSH,   ///< S down a byte, in page 1 in emulation mode
            PUSH_N, ///< S down a byte, through the 16 bits
        };
        enum class Op : uint8_t
        {
            Read,
            Write, ///< with no pins, an internal cycle (Cpu65816::write()'s)
            Io,
        };

        /// One cycle, as Cpu65816::read(), write() and io() make it, awaited: made at once when the pair says so, else
        /// paused before.
        struct Cycle
        {
            Resumable816 &r;
            uint32_t addr;
            uint8_t data;
            uint8_t pins;
            Op op;
            Post post{NONE};
            bool vector{false};
            uint8_t value{0};
            Pending pending{};

            bool await_ready() { return r.start_cycle(*this); }
            std::coroutine_handle<> await_suspend(std::coroutine_handle<> h) noexcept
            {
                r.wait_ = this;
                r.waiting_ = h;
                return r.after_pause(); // (issue 126) the other core's coroutine, handed the turn, or back to the pair
            }
            uint8_t await_resume() { return r.end_cycle(*this); }
        };
        bool start_cycle(Cycle &c);
        uint8_t end_cycle(Cycle &c);
        /// Paused: what runs next. Paused for the other core's turn, that core's coroutine if the pair hands it
        /// over (CpuPair::hand_over()); else none, back to begin()'s or resume()'s caller.
        std::coroutine_handle<> after_pause() noexcept;

        // The cycles, hiding Cpu65816's.
        Cycle read(uint32_t addr, uint8_t pins) { return Cycle{*this, addr, 0, pins, Op::Read}; }
        Cycle write(uint32_t addr, uint8_t data, uint8_t pins) { return Cycle{*this, addr, data, pins, Op::Write}; }
        Cycle io(uint32_t addr) { return Cycle{*this, addr, 0, 0, Op::Io}; }
        Cycle fetch() { return Cycle{*this, pc_addr(), 0, BusCycle::STATUS_VPA, Op::Read, FETCH}; }
        Cycle vector_read(uint16_t addr) { return Cycle{*this, addr, 0, BusCycle::STATUS_VDA, Op::Read, NONE, true}; }
        Cycle read_data(uint32_t addr) { return read(addr, BusCycle::STATUS_VDA); }
        Cycle write_data(uint32_t addr, uint8_t v) { return write(addr, v, BusCycle::STATUS_VDA); }
        Cycle implied() { return io(pc_addr()); }
        Cycle push(uint8_t v) { return Cycle{*this, regs_.s, v, BusCycle::STATUS_VDA, Op::Write, PUSH}; }
        Cycle push_n(uint8_t v) { return Cycle{*this, regs_.s, v, BusCycle::STATUS_VDA, Op::Write, PUSH_N}; }
        Cycle pull();
        Cycle pull_n();

        // cpu65816_ops.inc's, as coroutines.
        Co<unsigned> instruction();
        Co<uint16_t> fetch16();
        Co<void> push16(uint16_t v, bool n);
        Co<uint16_t> pull16(bool n);
        Co<void> abort();
        Co<void> interrupt(uint16_t native_vector, uint16_t emu_vector, uint8_t pushed_p);
        Co<void> software_interrupt(uint16_t native_vector, uint16_t emu_vector);
        Co<void> dl_penalty();
        Co<Ea> ea(Mode m, bool write, bool wide_index_extra = true);
        Co<uint16_t> read_m(Ea e, bool wide);
        Co<void> write_m(Ea e, uint16_t v, bool wide);
        Co<uint16_t> operand(Mode m, bool wide);
        Co<void> alu(unsigned group, Mode m);
        Co<void> bit(Mode m);
        Co<void> load_index(bool is_x, Mode m);
        Co<void> store(Mode m, uint16_t v, bool wide);
        Co<void> rmw(Mode m, Rmw op);
        Co<void> rmw_acc(Rmw op);
        Co<void> branch(bool taken);
        Co<void> block_move(int step);
        Co<void> execute(uint8_t op);

        CpuPair *pair_; ///< nullptr: no pair (step_paused())
        unsigned k_;
        Co<unsigned> root_;                 ///< the instruction under way
        Cycle *wait_{nullptr};              ///< the cycle it paused before
        std::coroutine_handle<> waiting_{}; ///< and the coroutine that awaits it
        bool made_any_{false};
        bool by_turn_{false}; ///< its pause: for the other core's cycle (later()), not the lock's refusal
        std::size_t top_{0}; ///< the arena's used bytes
        alignas(std::max_align_t) unsigned char arena_[ARENA];
    };
} // namespace ooe::emu
