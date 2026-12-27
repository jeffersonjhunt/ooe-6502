#pragma once

/**
 * @file cpu65816.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The WDC W65C816S, native and emulation modes, bus-cycle accurate.
 * @version 0.6.0
 * @date 2026-12-27
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The OO-2's CPU (its kickoff: a W65C816S at 10.23 MHz, native mode, with Apple IIe mode kept as the IIgs keeps
 * it, in emulation mode). A class of its own rather than Cpu6502 grown: the 6502's hot path stays as it is, and
 * the two share only the Bus and the CycleObserver.
 *
 * Every cycle is one bus cycle, made in order at the address the chip drives, and classed by its VDA and VPA
 * pins: an opcode fetch has both, an operand or other program byte VPA, a data byte VDA, and an internal
 * operation neither. A cycle with VDA or VPA reads or writes the bus at A0-A23 with those pins, E and MLB
 * (Bus::read_cycle(), write_cycle(): the north bridge decodes them with the address, and the OO-2's arbiter
 * grants no external master inside MLB); an internal
 * one is Bus::idle(): its address is on the pins but no chip is selected, so a device sees nothing (the decoder
 * still counts the cycle, and offers it to a bus master). A CycleObserver sees all of them, with the bank, the
 * pins (BusCycle::status: VDA, VPA, E, M, X, MLB), SYNC as VDA and VPA, and VPB. Verified cycle by cycle against
 * Tom Harte's SingleStepTests for the 65816 (test_harte65816), native and emulation.
 *
 * Modes. E (emulation) is a bit of its own, swapped with C by XCE. In emulation mode M and X are 1 whatever P
 * says, the stack is page 1, XH = YH = 0, P's bit 5 reads 1 and bit 4 is no live flag (B, in pushed copies only),
 * as on a 65C02. In native mode M (P bit 5) sizes the accumulator and memory operands, X (bit 4) the index
 * registers; setting X clears XH and YH, and B (C's high byte) keeps its value while M is 1.
 *
 * Interrupts are taken between instructions, as Cpu6502's are: the run loop calls irq(), nmi() or abort(). Native
 * mode pushes PBR, PC and P and takes $FFEx's vectors; emulation mode pushes PC and P and takes $FFFx's. WAI and
 * STP idle the clock as on the W65C02S.
 *
 * ABORT as the chip does it (oo-2's hw/design.md, "The 65C816 core's remaining work", item 2; spec batch 6's 9):
 * ABORTB is sampled in every cycle of an instruction (Bus::take_abort(), after each read, write and internal
 * cycle). Pulled in any of them, the instruction still makes all its cycles, so its other writes happen (a 16-bit
 * store whose high byte is refused writes its low byte); at its end its registers are put back as they were before
 * it (PC, P, A, X, Y, S, D, DBR, PBR and E), and the ABORT sequence follows at once: native mode pushes PBR, PC and
 * P, emulation mode PC and P, with that instruction's own address, so RTI runs it again; then $FFE8 or $FFF8.
 * The pin is not sampled for the instruction while an interrupt's own sequence runs (irq(), nmi(): their pushes
 * are to the stack, which no guard refuses). abort() is the pin pulled between instructions, by a host: the next
 * instruction isn't run, and its address is what's pushed. MVN and MVP move a byte an
 * execution and step PC back until the count runs out, so an interrupt comes between bytes and RTI resumes the
 * move.
 *
 * Two cores on one bus (0.4.0, the dual-816 card's CPU 1, ooe-6502 issue 113; CpuPair, cpu_pair.h): set_cpu() names the
 * core, so an observer sees CPU 1's cycles with BusCycle::STATUS_CPU1 (the bus is told by the decoder, not by a pin);
 * idle_to() brings a core that isn't run (waiting, stopped, parked, held in reset) level with the other, its idle
 * cycles counted with no bus cycle. CPU 0 never calls either, so its cycles are as before. 0.5.0 (issue 115):
 * snapshot() and restore(), so CpuPair can run an instruction part way and again from its start, and set_bus(), so CPU 0
 * makes its cycles through the pair's port while a pair interleaves the cores. A core alone uses none of them.
 *
 * 0.6.0 (issue 123, E7's B): the instructions are written once (cpu65816_ops.inc) and compiled twice: as this class's
 * plain functions, and as the coroutines of a private core of CpuPair's (Resumable816, cpu65816_resumable.h, C++20),
 * which pauses before a cycle when the other CPU's comes first and continues from there. That class derives from this
 * one (it is a friend here, so it shares the registers' helpers); nothing of it is in this header, which stays C++17.
 */

#include <cstdint>

#include "bus.h"
#include "bus_cycle.h"

namespace ooe::emu
{
    class Resumable816; // CpuPair's resumable core (cpu65816_resumable.h, private: C++20)

    /// The 65816's registers. a, x and y are 16 bits; their high bytes are kept while M or X is 1, as the chip
    /// keeps B (and clears XH and YH).
    struct Registers816
    {
        uint16_t pc{0};
        uint16_t s{0x01FF};
        uint16_t a{0}; ///< C: A in the low byte, B in the high
        uint16_t x{0};
        uint16_t y{0};
        uint16_t d{0};   ///< the direct page
        uint8_t dbr{0};  ///< the data bank
        uint8_t pbr{0};  ///< the program bank
        uint8_t p{0x34}; ///< in emulation mode bit 5 reads 1 and bit 4 is not a live flag
        bool e{true};    ///< emulation mode
    };

    class Cpu65816
    {
    public:
        enum class State
        {
            Running,
            Waiting, ///< after WAI, until an interrupt
            Stopped, ///< after STP, until reset
        };

        static constexpr uint8_t FLAG_C = 0x01;
        static constexpr uint8_t FLAG_Z = 0x02;
        static constexpr uint8_t FLAG_I = 0x04;
        static constexpr uint8_t FLAG_D = 0x08;
        static constexpr uint8_t FLAG_X = 0x10; ///< native: 8-bit X and Y; emulation: B, in pushed copies
        static constexpr uint8_t FLAG_M = 0x20; ///< native: 8-bit A and memory; emulation: reads 1
        static constexpr uint8_t FLAG_V = 0x40;
        static constexpr uint8_t FLAG_N = 0x80;

        // The vectors, in bank 0. Native mode's.
        static constexpr uint16_t COP_VECTOR = 0xFFE4;
        static constexpr uint16_t BRK_VECTOR = 0xFFE6;
        static constexpr uint16_t ABORT_VECTOR = 0xFFE8;
        static constexpr uint16_t NMI_VECTOR = 0xFFEA;
        static constexpr uint16_t IRQ_VECTOR = 0xFFEE;
        // Emulation mode's (BRK shares IRQ's; B in the pushed P tells them apart).
        static constexpr uint16_t EMU_COP_VECTOR = 0xFFF4;
        static constexpr uint16_t EMU_ABORT_VECTOR = 0xFFF8;
        static constexpr uint16_t EMU_NMI_VECTOR = 0xFFFA;
        static constexpr uint16_t RESET_VECTOR = 0xFFFC;
        static constexpr uint16_t EMU_IRQ_VECTOR = 0xFFFE;

        explicit Cpu65816(Bus &bus) : bus_(&bus) {}

        /// The reset sequence: emulation mode, M = X = 1, I set, D cleared, D (the register) = 0, DBR = PBR = 0,
        /// SH = $01, XH = YH = 0; PC from $FFFC. A and the low bytes of S, X and Y are left alone.
        void reset();
        /// One instruction, or one idle cycle while waiting or stopped. @return cycles taken
        unsigned step();
        /// Take an IRQ now unless I is set; ends WAI either way.
        void irq();
        /// Take an NMI now; ends WAI.
        void nmi();
        /// ABORT between instructions: the next instruction isn't run; its address is pushed and the ABORT vector
        /// taken. Ends WAI. (ABORTB pulled during an instruction comes through the bus: Bus::take_abort().)
        void abort();

        const Registers816 &regs() const { return regs_; }
        /// Every register, for tests and the debugger: the widths follow E and P (in emulation mode SH, XH and
        /// YH are forced as the chip forces them).
        void set_regs(const Registers816 &r);
        uint64_t cycles() const { return cycles_; }
        State state() const { return state_; }
        bool emulation() const { return regs_.e; }
        /// 8-bit accumulator and memory (M, or emulation mode).
        bool m8() const { return regs_.e || (regs_.p & FLAG_M) != 0; }
        /// 8-bit index registers (X, or emulation mode).
        bool x8() const { return regs_.e || (regs_.p & FLAG_X) != 0; }
        /// Watch every cycle (not owned; nullptr to stop).
        void set_observer(CycleObserver *observer) { observer_ = observer; }
        /// The dual-816 card's: this core is CPU `n` (0 or 1); CPU 1's cycles show BusCycle::STATUS_CPU1 to the
        /// observer. Default CPU 0.
        void set_cpu(unsigned n) { cpu_pin_ = n == 1 ? BusCycle::STATUS_CPU1 : uint8_t{0}; }
        /// (0.5.0) The bus the core's cycles go to from now on (not owned): CpuPair's port for CPU 0 while the pair
        /// interleaves the two cores (ooe-6502 issue 115), the machine's bus again after.
        void set_bus(Bus &bus) { bus_ = &bus; }
        /// (0.5.0) Everything a step changes in the core: the registers, the state, the count and the pins it keeps
        /// between cycles. restore() puts a snapshot() back, so an instruction run part way can be run again from
        /// its start (CpuPair's replay; the observer and the bus are not part of it).
        struct Snapshot
        {
            Registers816 regs;
            State state;
            uint64_t cycles;
            bool lock;
            bool vpb;
            bool abort_pin;
        };
        Snapshot snapshot() const { return Snapshot{regs_, state_, cycles_, lock_, vpb_, abort_pin_}; }
        void restore(const Snapshot &s)
        {
            regs_ = s.regs;
            state_ = s.state;
            cycles_ = s.cycles;
            lock_ = s.lock;
            vpb_ = s.vpb;
            abort_pin_ = s.abort_pin;
        }
        /// The count up to `cycle`, as idle cycles no bus sees (a core not run while the other runs). Never back.
        void idle_to(uint64_t cycle)
        {
            if (cycle > cycles_)
                cycles_ = cycle;
        }

    private:
        /// An effective address: A0-A23, and whether its next byte wraps within bank 0 (direct page and stack
        /// operands) or carries on through A0-A23 (the data bank's and long ones).
        struct Ea
        {
            uint32_t addr;
            bool bank0;
        };

        enum class Mode : uint8_t
        {
            Imm,
            Dp,
            DpX,
            DpY,
            Abs,
            AbsX,
            AbsY,
            Long,
            LongX,
            DpIndX,     ///< (dp,X)
            DpInd,      ///< (dp)
            DpIndY,     ///< (dp),Y
            DpIndLong,  ///< [dp]
            DpIndLongY, ///< [dp],Y
            Sr,         ///< sr,S
            SrIndY,     ///< (sr,S),Y
        };

        using Rmw = uint16_t (Cpu65816::*)(uint16_t, bool);

        // Cycles. Each is one clock (plus RDY's wait states).
        uint8_t read(uint32_t addr, uint8_t pins);
        void write(uint32_t addr, uint8_t data, uint8_t pins);
        void io(uint32_t addr); ///< an internal operation: neither VDA nor VPA
        uint8_t fetch();        ///< the next program byte (VPA)
        uint8_t vector_read(uint16_t addr); ///< VDA and VPB, in bank 0
        uint16_t fetch16();
        uint8_t read_data(uint32_t addr) { return read(addr, BusCycle::STATUS_VDA); }
        void write_data(uint32_t addr, uint8_t v) { write(addr, v, BusCycle::STATUS_VDA); }
        uint32_t pc_addr() const { return static_cast<uint32_t>(regs_.pbr) << 16 | regs_.pc; }
        uint32_t prev_pc() const { return static_cast<uint32_t>(regs_.pbr) << 16 | static_cast<uint16_t>(regs_.pc - 1); }
        void implied() { io(pc_addr()); }

        // The stack: wrapping in page 1 in emulation mode (the 6502's opcodes), or through the whole 16-bit S
        // (the 65816's own, whose SH is put back to $01 after: new_stack_done()).
        void push(uint8_t v);
        uint8_t pull();
        void push_n(uint8_t v);
        uint8_t pull_n();
        void new_stack_done();
        void push16(uint16_t v, bool n);
        uint16_t pull16(bool n);

        // Direct page: the 6502's modes wrap in the page in emulation mode with DL = 0; dp_n() never does.
        uint32_t dp(unsigned offset) const;
        uint32_t dp_n(unsigned offset) const { return static_cast<uint16_t>(regs_.d + offset); }
        void dl_penalty();

        Ea ea(Mode m, bool write, bool wide_index_extra = true);
        static uint32_t next(Ea e) { return e.bank0 ? static_cast<uint16_t>(e.addr + 1) : (e.addr + 1) & 0xFFFFFF; }
        uint16_t read_m(Ea e, bool wide);
        void write_m(Ea e, uint16_t v, bool wide);
        uint16_t operand(Mode m, bool wide); ///< immediate or memory, for the ALU

        bool flag(uint8_t f) const { return (regs_.p & f) != 0; }
        void set_flag(uint8_t f, bool on);
        void set_nz(uint16_t v, bool wide);
        void set_p(uint8_t v); ///< P from PLP, RTI, REP, SEP: the widths' side effects
        void set_x(uint16_t v) { regs_.x = x8() ? static_cast<uint16_t>(v & 0xFF) : v; }
        void set_y(uint16_t v) { regs_.y = x8() ? static_cast<uint16_t>(v & 0xFF) : v; }
        void set_a(uint16_t v, bool wide);

        // Operations.
        void alu(unsigned group, Mode m);
        void adc(uint16_t v, bool wide);
        void sbc(uint16_t v, bool wide);
        void compare(uint16_t reg, uint16_t v, bool wide);
        void bit(Mode m);
        void load_index(bool is_x, Mode m);
        void store(Mode m, uint16_t v, bool wide);
        void rmw(Mode m, Rmw op);
        void rmw_acc(Rmw op);
        uint16_t asl(uint16_t v, bool wide);
        uint16_t lsr(uint16_t v, bool wide);
        uint16_t rol(uint16_t v, bool wide);
        uint16_t ror(uint16_t v, bool wide);
        uint16_t inc(uint16_t v, bool wide);
        uint16_t dec(uint16_t v, bool wide);
        uint16_t tsb(uint16_t v, bool wide);
        uint16_t trb(uint16_t v, bool wide);
        void branch(bool taken);
        void block_move(int step);
        void software_interrupt(uint16_t native_vector, uint16_t emu_vector);
        void interrupt(uint16_t native_vector, uint16_t emu_vector, uint8_t pushed_p);
        uint8_t hardware_p() const; ///< P as IRQ, NMI and ABORT push it: in emulation mode B clear
        void transfer_flags_x(uint16_t v) { set_nz(v, !x8()); }

        void execute(uint8_t opcode);
        unsigned instruction(); ///< step() past WAI and STP: one instruction, an ABORT after it if ABORTB was pulled

        friend class Resumable816;

        Bus *bus_; ///< not owned; set_bus() moves it
        Registers816 regs_{};
        State state_{State::Running};
        uint64_t cycles_{0};
        CycleObserver *observer_{nullptr};
        bool lock_{false}; ///< MLB: a read-modify-write's cycles
        bool vpb_{false};  ///< VPB: a vector's bytes
        bool abort_pin_{false}; ///< ABORTB was pulled in a cycle of the instruction under way
        uint8_t cpu_pin_{0};    ///< set_cpu()'s: BusCycle::STATUS_CPU1 on CPU 1, for the observer
    };
    namespace testing
    {
        /// (0.6.0, for tests: test_harte65816's harte_resumable_core.) `core`'s next instruction run by the dual-816
        /// pair's resumable compilation of the instructions (CpuPair's, cpu65816_ops.inc as coroutines), paused before
        /// every cycle and resumed with the cycle made on the core's bus, so each opcode is checked as the pair runs it.
        /// The core's registers, count, pins and observer are as step() leaves them. @return step()'s
        unsigned step_resumable(Cpu65816 &core);
    } // namespace testing
} // namespace ooe::emu
